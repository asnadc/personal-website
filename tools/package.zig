//! Zero-dependency Wasm Core 1.0 binary ABI auditor and HTML packager.
//! Enforces: 0 Imports, exact 6 Exports, fixed linear memory page count,
//! and stack-first memory layout (bounded stack below all active Data segments),
//! then renders the self-contained index.html directly via `tools/page.zig`.
//!
//! Usage:
//!   package <demo.wasm> <out.html>
//!   package --audit-only <demo.wasm>
//!   package --check <demo.wasm> <existing.html>

const std = @import("std");
pub const page = @import("page.zig");

pub const expected_stack_size: i32 = 16 * 1024;
pub const expected_mem_pages: u32 = 5;

pub const AuditStats = struct {
    total_bytes: usize,
    func_count: u32,
    mem_pages: u32,
    stack_ptr: i32,
    min_data_offset: ?i32,
    code_bytes: u32,
    data_bytes: u32,
    data_segments: u32,
    table_bytes: u32,
    custom_bytes: u32,
    export_count: u32,
};

pub const AuditError = error{
    TooSmall,
    InvalidMagicOrVersion,
    UlebTooWide,
    UlebOverflow,
    TruncatedUleb,
    TruncatedSection,
    UnexpectedImportSection,
    DuplicateFunctionSection,
    UnexpectedMemoryCount,
    TruncatedMemorySection,
    UnsupportedMemoryFlags,
    UnexpectedMemoryPages,
    TruncatedGlobalSection,
    TrailingGlobalBytes,
    InvalidStackPointerGlobal,
    TruncatedDataSection,
    UnsupportedDataSegmentMode,
    DataOverlapsStack,
    TruncatedExportName,
    TruncatedExportDesc,
    DuplicateExport,
    TrailingExportBytes,
    ExportCountMismatch,
    MissingExport,
    ExportKindMismatch,
};

pub const ExpectedExport = struct {
    name: []const u8,
    kind: u8,
};

pub const expected_exports = [_]ExpectedExport{
    .{ .name = "memory", .kind = 2 },
    .{ .name = "get_fb", .kind = 0 },
    .{ .name = "resize", .kind = 0 },
    .{ .name = "on_ptr", .kind = 0 },
    .{ .name = "on_key", .kind = 0 },
    .{ .name = "tick", .kind = 0 },
};

pub const CliMode = enum {
    build,
    audit_only,
    check,
};

pub const CliArgs = struct {
    mode: CliMode,
    wasm_path: []const u8,
    html_path: ?[]const u8,
};

pub fn parseCliArgs(args: []const []const u8) error{InvalidUsage}!CliArgs {
    if (args.len < 2) return error.InvalidUsage;

    var mode: CliMode = .build;
    var pos: [2][]const u8 = undefined;
    var pos_len: usize = 0;

    for (args[1..]) |arg| {
        if (std.mem.eql(u8, arg, "--audit-only")) {
            if (mode != .build) return error.InvalidUsage;
            mode = .audit_only;
        } else if (std.mem.eql(u8, arg, "--check")) {
            if (mode != .build) return error.InvalidUsage;
            mode = .check;
        } else if (std.mem.startsWith(u8, arg, "--")) {
            return error.InvalidUsage;
        } else {
            if (pos_len >= pos.len) return error.InvalidUsage;
            pos[pos_len] = arg;
            pos_len += 1;
        }
    }

    switch (mode) {
        .audit_only => {
            if (pos_len != 1) return error.InvalidUsage;
            return .{ .mode = .audit_only, .wasm_path = pos[0], .html_path = null };
        },
        .build, .check => {
            if (pos_len != 2) return error.InvalidUsage;
            return .{ .mode = mode, .wasm_path = pos[0], .html_path = pos[1] };
        },
    }
}

const Cursor = struct {
    bytes: []const u8,
    pos: usize = 0,

    fn readByte(self: *Cursor, limit: usize) ?u8 {
        if (self.pos >= limit) return null;
        const b = self.bytes[self.pos];
        self.pos += 1;
        return b;
    }

    fn readUleb32(self: *Cursor, limit: usize) AuditError!u32 {
        var result: u32 = 0;
        var shift: u6 = 0;
        var count: u8 = 0;
        while (self.pos < limit) {
            const b = self.bytes[self.pos];
            self.pos += 1;
            count += 1;
            if (count > 5) return error.UlebTooWide;
            if (count == 5 and b >= 16) return error.UlebOverflow;
            result |= @as(u32, b & 0x7F) << @intCast(shift);
            if ((b & 0x80) == 0) return result;
            shift += 7;
        }
        return error.TruncatedUleb;
    }

    fn readSleb32(self: *Cursor, limit: usize) AuditError!i32 {
        var result: u32 = 0;
        var shift: u6 = 0;
        var count: u8 = 0;
        while (self.pos < limit) {
            const b = self.bytes[self.pos];
            self.pos += 1;
            count += 1;
            if (count > 5) return error.UlebTooWide;
            if (count == 5) {
                if ((b & 0x80) != 0) return error.UlebTooWide;
                const sign_bits = b & 0x78;
                if (sign_bits != 0 and sign_bits != 0x78) return error.UlebOverflow;
            }
            if (shift < 32) {
                result |= @as(u32, b & 0x7F) << @intCast(shift);
            }
            shift += 7;
            if ((b & 0x80) == 0) {
                if (shift < 32 and (b & 0x40) != 0) {
                    result |= ~@as(u32, 0) << @intCast(shift);
                }
                return @bitCast(result);
            }
        }
        return error.TruncatedUleb;
    }

    fn readI32ConstExpr(self: *Cursor, limit: usize) AuditError!i32 {
        const op = self.readByte(limit) orelse return error.TruncatedSection;
        if (op != 0x41) return error.InvalidStackPointerGlobal;
        const val = try self.readSleb32(limit);
        const end_op = self.readByte(limit) orelse return error.TruncatedSection;
        if (end_op != 0x0B) return error.InvalidStackPointerGlobal;
        return val;
    }
};

/// Verify every binary ABI & memory-safety invariant of the freestanding Wasm module.
pub fn auditWasm(bytes: []const u8) AuditError!AuditStats {
    if (bytes.len < 8) return error.TooSmall;
    const magic = [8]u8{ 0x00, 'a', 's', 'm', 0x01, 0x00, 0x00, 0x00 };
    if (!std.mem.eql(u8, bytes[0..8], &magic)) return error.InvalidMagicOrVersion;

    var cur: Cursor = .{ .bytes = bytes, .pos = 8 };
    var stats: AuditStats = .{
        .total_bytes = bytes.len,
        .func_count = 0,
        .mem_pages = 0,
        .stack_ptr = 0,
        .min_data_offset = null,
        .code_bytes = 0,
        .data_bytes = 0,
        .data_segments = 0,
        .table_bytes = 0,
        .custom_bytes = 0,
        .export_count = 0,
    };

    var func_seen = false;
    var mem_seen: u32 = 0;
    var stack_global_seen = false;
    var found_mask: u8 = 0;

    while (cur.pos < bytes.len) {
        const sid = cur.readByte(bytes.len) orelse return error.TruncatedSection;
        const slen = try cur.readUleb32(bytes.len);
        const sec_end = std.math.add(usize, cur.pos, slen) catch return error.TruncatedSection;
        if (sec_end > bytes.len) return error.TruncatedSection;

        switch (sid) {
            0 => stats.custom_bytes += slen,
            2 => return error.UnexpectedImportSection,
            3 => {
                if (func_seen) return error.DuplicateFunctionSection;
                const fc = try cur.readUleb32(sec_end);
                for (0..fc) |_| {
                    _ = try cur.readUleb32(sec_end);
                }
                if (cur.pos != sec_end) return error.TruncatedSection;
                stats.func_count = fc;
                func_seen = true;
            },
            4 => stats.table_bytes += slen,
            5 => {
                const mem_cnt = try cur.readUleb32(sec_end);
                if (mem_cnt != 1) return error.UnexpectedMemoryCount;
                const flags = cur.readByte(sec_end) orelse return error.TruncatedMemorySection;
                if (flags != 0 and flags != 1) return error.UnsupportedMemoryFlags;
                stats.mem_pages = try cur.readUleb32(sec_end);
                if (flags == 1) {
                    const max_pages = try cur.readUleb32(sec_end);
                    if (max_pages != expected_mem_pages) return error.UnexpectedMemoryPages;
                }
                if (cur.pos != sec_end) return error.TruncatedMemorySection;
                mem_seen += 1;
            },
            6 => {
                if (stack_global_seen) return error.InvalidStackPointerGlobal;
                const gcnt = try cur.readUleb32(sec_end);
                if (gcnt != 1) return error.InvalidStackPointerGlobal;
                const valtype = cur.readByte(sec_end) orelse return error.TruncatedGlobalSection;
                const mut_flag = cur.readByte(sec_end) orelse return error.TruncatedGlobalSection;
                if (valtype != 0x7F or mut_flag != 0x01) return error.InvalidStackPointerGlobal;
                stats.stack_ptr = try cur.readI32ConstExpr(sec_end);
                if (cur.pos != sec_end) return error.TrailingGlobalBytes;
                stack_global_seen = true;
            },
            7 => {
                const cnt = try cur.readUleb32(sec_end);
                for (0..cnt) |_| {
                    const nl = try cur.readUleb32(sec_end);
                    const name_end = std.math.add(usize, cur.pos, nl) catch return error.TruncatedExportName;
                    if (name_end > sec_end) return error.TruncatedExportName;
                    const name = bytes[cur.pos..name_end];
                    cur.pos = name_end;

                    const kind = cur.readByte(sec_end) orelse return error.TruncatedExportDesc;
                    _ = try cur.readUleb32(sec_end);

                    var matched = false;
                    for (expected_exports, 0..) |exp, idx| {
                        if (std.mem.eql(u8, name, exp.name)) {
                            const bit: u8 = @as(u8, 1) << @intCast(idx);
                            if ((found_mask & bit) != 0) return error.DuplicateExport;
                            if (kind != exp.kind) return error.ExportKindMismatch;
                            found_mask |= bit;
                            matched = true;
                            break;
                        }
                    }
                    if (!matched) return error.ExportCountMismatch;
                    stats.export_count += 1;
                }
                if (cur.pos != sec_end) return error.TrailingExportBytes;
            },
            10 => stats.code_bytes += slen,
            11 => {
                const seg_cnt = try cur.readUleb32(sec_end);
                stats.data_segments = std.math.add(u32, stats.data_segments, seg_cnt) catch return error.TruncatedDataSection;
                stats.data_bytes += slen;
                for (0..seg_cnt) |_| {
                    const mode = try cur.readUleb32(sec_end);
                    if (mode != 0) return error.UnsupportedDataSegmentMode;
                    const offset = try cur.readI32ConstExpr(sec_end);
                    if (stats.min_data_offset == null or offset < stats.min_data_offset.?) {
                        stats.min_data_offset = offset;
                    }
                    const dlen = try cur.readUleb32(sec_end);
                    const d_end = std.math.add(usize, cur.pos, dlen) catch return error.TruncatedDataSection;
                    if (d_end > sec_end) return error.TruncatedDataSection;
                    cur.pos = d_end;
                }
                if (cur.pos != sec_end) return error.TruncatedDataSection;
            },
            else => {},
        }

        cur.pos = sec_end;
    }

    const full_mask: u8 = (@as(u8, 1) << expected_exports.len) - 1;
    if (stats.export_count != expected_exports.len) return error.ExportCountMismatch;
    if (found_mask != full_mask) return error.MissingExport;
    if (mem_seen != 1 or stats.mem_pages != expected_mem_pages) return error.UnexpectedMemoryPages;
    if (!stack_global_seen or stats.stack_ptr != expected_stack_size) return error.InvalidStackPointerGlobal;
    if (stats.min_data_offset) |min_off| {
        if (min_off < stats.stack_ptr) return error.DataOverlapsStack;
    }

    return stats;
}

pub fn formatAuditReport(alloc: std.mem.Allocator, stats: AuditStats) ![]u8 {
    const kib = @as(f64, @floatFromInt(stats.total_bytes)) / 1024.0;
    if (stats.min_data_offset) |min_off| {
        return alloc.print(
            "Wasm audit OK: {d} B ({d:.2} KiB), {d} funcs, Code={d} B, Data={d} B ({d} segs, off>={d}), stack={d} B, Table={d} B, Custom={d} B, mem={d} pages\n",
            .{
                stats.total_bytes,
                kib,
                stats.func_count,
                stats.code_bytes,
                stats.data_bytes,
                stats.data_segments,
                min_off,
                stats.stack_ptr,
                stats.table_bytes,
                stats.custom_bytes,
                stats.mem_pages,
            },
        );
    }
    return alloc.print(
        "Wasm audit OK: {d} B ({d:.2} KiB), {d} funcs, Code={d} B, Data={d} B (0 segs), stack={d} B, Table={d} B, Custom={d} B, mem={d} pages\n",
        .{
            stats.total_bytes,
            kib,
            stats.func_count,
            stats.code_bytes,
            stats.data_bytes,
            stats.stack_ptr,
            stats.table_bytes,
            stats.custom_bytes,
            stats.mem_pages,
        },
    );
}

fn readFileBounded(io: std.Io, alloc: std.mem.Allocator, path: []const u8, max_bytes: usize) ![]const u8 {
    const buf = try alloc.alloc(u8, max_bytes + 1);
    const data = try std.Io.Dir.cwd().readFile(io, path, buf);
    if (data.len > max_bytes) return error.FileTooLarge;
    return data;
}

pub fn main(init: std.process.Init) !void {
    const io = init.io;
    const arena = init.arena.allocator();

    var args_iter = try init.minimal.args.iterateAllocator(arena);
    var argv: std.ArrayList([]const u8) = .empty;
    while (args_iter.next()) |arg| {
        try argv.append(arena, arg);
    }

    const cli = try parseCliArgs(argv.items);
    const wasm_bytes = try readFileBounded(io, arena, cli.wasm_path, 512 * 1024);
    const stats = try auditWasm(wasm_bytes);

    if (cli.mode == .audit_only) {
        const report = try formatAuditReport(arena, stats);
        var out_buf: [512]u8 = undefined;
        var w = std.Io.File.stdout().writer(io, &out_buf);
        const stdout = &w.interface;
        try stdout.writeAll(report);
        try stdout.flush();
        return;
    }

    const html_path = cli.html_path.?;
    const html_bytes = try page.renderHtml(arena, wasm_bytes);

    if (cli.mode == .check) {
        const existing_html = try readFileBounded(io, arena, html_path, 1024 * 1024);
        if (!std.mem.eql(u8, existing_html, html_bytes)) {
            var err_w = std.Io.File.stderr().writer(io, &.{});
            err_w.interface.print(
                "error: {s} is out of date (disk={d} B, expected={d} B). Run `zig build` to update it.\n",
                .{ html_path, existing_html.len, html_bytes.len },
            ) catch {};
            return error.BundleOutOfDate;
        }
        return;
    }

    try std.Io.Dir.cwd().writeFile(io, .{ .sub_path = html_path, .data = html_bytes });
}

// ============================================================================
// Unit tests for Wasm ABI auditor, CLI argument parsing, and HTML packager
// ============================================================================

fn appendSection(alloc: std.mem.Allocator, out: *std.ArrayList(u8), id: u8, payload: []const u8) !void {
    try out.append(alloc, id);
    std.debug.assert(payload.len < 128);
    try out.append(alloc, @intCast(payload.len));
    try out.appendSlice(alloc, payload);
}

const SyntheticOpts = struct {
    mem_pages: u8 = @intCast(expected_mem_pages),
    mem_max_pages: ?u8 = null,
    include_import: bool = false,
    duplicate_func_section: bool = false,
    truncated_func_section: bool = false,
    extra_export: bool = false,
    bad_stack_ptr: bool = false,
    extra_global: bool = false,
    trailing_global_bytes: bool = false,
    duplicate_global: bool = false,
    omit_data: bool = false,
    data_in_stack: bool = false,
    passive_then_bad_data: bool = false,
};

fn buildSyntheticWasm(alloc: std.mem.Allocator, opts: SyntheticOpts) ![]u8 {
    var buf: std.ArrayList(u8) = .empty;
    errdefer buf.deinit(alloc);
    try buf.appendSlice(alloc, &.{ 0x00, 'a', 's', 'm', 0x01, 0x00, 0x00, 0x00 });

    if (opts.include_import) {
        try appendSection(alloc, &buf, 2, &.{ 0x01, 0x01, 'e', 0x01, 'f', 0x00, 0x00 });
    }
    // Function section: 5 functions
    if (opts.truncated_func_section) {
        try appendSection(alloc, &buf, 3, &.{ 0x05, 0x00, 0x00 });
    } else {
        try appendSection(alloc, &buf, 3, &.{ 0x05, 0x00, 0x00, 0x00, 0x00, 0x00 });
    }
    if (opts.duplicate_func_section) {
        try appendSection(alloc, &buf, 3, &.{ 0x01, 0x00 });
    }
    // Memory section: 1 memory, min=mem_pages, optional max=mem_max_pages
    if (opts.mem_max_pages) |max_p| {
        try appendSection(alloc, &buf, 5, &.{ 0x01, 0x01, opts.mem_pages, max_p });
    } else {
        try appendSection(alloc, &buf, 5, &.{ 0x01, 0x00, opts.mem_pages });
    }
    // Global section: 1 mutable i32 = expected_stack_size (or variants for rejection tests)
    if (opts.bad_stack_ptr) {
        try appendSection(alloc, &buf, 6, &.{ 0x01, 0x7F, 0x01, 0x41, 0x80, 0x40, 0x0B });
    } else if (opts.extra_global) {
        try appendSection(alloc, &buf, 6, &.{ 0x02, 0x7F, 0x01, 0x41, 0x80, 0x80, 0x01, 0x0B, 0x7F, 0x00, 0x41, 0x00, 0x0B });
    } else if (opts.trailing_global_bytes) {
        try appendSection(alloc, &buf, 6, &.{ 0x01, 0x7F, 0x01, 0x41, 0x80, 0x80, 0x01, 0x0B, 0xFF });
    } else {
        try appendSection(alloc, &buf, 6, &.{ 0x01, 0x7F, 0x01, 0x41, 0x80, 0x80, 0x01, 0x0B });
    }
    if (opts.duplicate_global) {
        try appendSection(alloc, &buf, 6, &.{ 0x01, 0x7F, 0x01, 0x41, 0x80, 0x80, 0x01, 0x0B });
    }

    // Export section
    var exp: std.ArrayList(u8) = .empty;
    defer exp.deinit(alloc);
    const count: u8 = if (opts.extra_export) expected_exports.len + 1 else expected_exports.len;
    try exp.append(alloc, count);
    for (expected_exports, 0..) |e, idx| {
        try exp.append(alloc, @intCast(e.name.len));
        try exp.appendSlice(alloc, e.name);
        try exp.append(alloc, e.kind);
        try exp.append(alloc, @intCast(idx));
    }
    if (opts.extra_export) {
        try exp.append(alloc, 3);
        try exp.appendSlice(alloc, "foo");
        try exp.append(alloc, 0);
        try exp.append(alloc, 9);
    }
    try appendSection(alloc, &buf, 7, exp.items);

    // Code & Data sections (Data starts at expected_stack_size unless testing violations)
    try appendSection(alloc, &buf, 10, &.{ 0x05, 0x02, 0x00, 0x0B });
    if (!opts.omit_data) {
        if (opts.passive_then_bad_data) {
            const passive_and_bad = [_]u8{ 0x02, 0x01, 0x01, 0x2A, 0x00, 0x41, 0x80, 0x08, 0x0B, 0x01, 0x2A };
            try appendSection(alloc, &buf, 11, &passive_and_bad);
        } else if (opts.data_in_stack) {
            try appendSection(alloc, &buf, 11, &.{ 0x01, 0x00, 0x41, 0x80, 0x08, 0x0B, 0x01, 0x2A });
        } else {
            try appendSection(alloc, &buf, 11, &.{ 0x01, 0x00, 0x41, 0x80, 0x80, 0x01, 0x0B, 0x01, 0x2A });
        }
    }
    return buf.toOwnedSlice(alloc);
}

test "auditWasm accepts valid stack-first ABI and rejects violations" {
    const alloc = std.testing.allocator;

    const valid = try buildSyntheticWasm(alloc, .{});
    defer alloc.free(valid);
    const stats = try auditWasm(valid);
    try std.testing.expectEqual(@as(u32, 5), stats.func_count);
    try std.testing.expectEqual(expected_mem_pages, stats.mem_pages);
    try std.testing.expectEqual(expected_stack_size, stats.stack_ptr);
    try std.testing.expectEqual(@as(?i32, expected_stack_size), stats.min_data_offset);
    try std.testing.expectEqual(@as(u32, expected_exports.len), stats.export_count);
    try std.testing.expectEqual(@as(u32, 1), stats.data_segments);
    try std.testing.expectEqual(@as(u32, 0), stats.table_bytes);
    try std.testing.expectEqual(@as(u32, 0), stats.custom_bytes);

    const report_with_data = try formatAuditReport(alloc, stats);
    defer alloc.free(report_with_data);
    var off_buf: [32]u8 = undefined;
    const expected_off = try std.fmt.bufPrint(&off_buf, "1 segs, off>={d}", .{expected_stack_size});
    try std.testing.expect(std.mem.find(u8, report_with_data, expected_off) != null);

    const valid_no_data = try buildSyntheticWasm(alloc, .{ .omit_data = true });
    defer alloc.free(valid_no_data);
    const no_data_stats = try auditWasm(valid_no_data);
    try std.testing.expectEqual(@as(u32, 0), no_data_stats.data_segments);
    try std.testing.expectEqual(@as(?i32, null), no_data_stats.min_data_offset);

    const report_no_data = try formatAuditReport(alloc, no_data_stats);
    defer alloc.free(report_no_data);
    try std.testing.expect(std.mem.find(u8, report_no_data, "Data=0 B (0 segs),") != null);

    const valid_pages: u8 = @intCast(expected_mem_pages);
    const bounded_ok = try buildSyntheticWasm(alloc, .{ .mem_max_pages = valid_pages });
    defer alloc.free(bounded_ok);
    try std.testing.expectEqual(expected_mem_pages, (try auditWasm(bounded_ok)).mem_pages);

    const RejectionCase = struct {
        opts: SyntheticOpts,
        expected: AuditError,
    };
    const rejections = [_]RejectionCase{
        .{ .opts = .{ .include_import = true }, .expected = error.UnexpectedImportSection },
        .{ .opts = .{ .duplicate_func_section = true }, .expected = error.DuplicateFunctionSection },
        .{ .opts = .{ .truncated_func_section = true }, .expected = error.TruncatedUleb },
        .{ .opts = .{ .mem_pages = valid_pages + 1 }, .expected = error.UnexpectedMemoryPages },
        .{ .opts = .{ .mem_max_pages = valid_pages + 1 }, .expected = error.UnexpectedMemoryPages },
        .{ .opts = .{ .extra_export = true }, .expected = error.ExportCountMismatch },
        .{ .opts = .{ .bad_stack_ptr = true }, .expected = error.InvalidStackPointerGlobal },
        .{ .opts = .{ .extra_global = true }, .expected = error.InvalidStackPointerGlobal },
        .{ .opts = .{ .trailing_global_bytes = true }, .expected = error.TrailingGlobalBytes },
        .{ .opts = .{ .duplicate_global = true }, .expected = error.InvalidStackPointerGlobal },
        .{ .opts = .{ .data_in_stack = true }, .expected = error.DataOverlapsStack },
        .{ .opts = .{ .passive_then_bad_data = true }, .expected = error.UnsupportedDataSegmentMode },
    };
    for (rejections) |tc| {
        const bad = try buildSyntheticWasm(alloc, tc.opts);
        defer alloc.free(bad);
        try std.testing.expectError(tc.expected, auditWasm(bad));
    }

    try std.testing.expectError(error.TooSmall, auditWasm("abc"));
    try std.testing.expectError(error.InvalidMagicOrVersion, auditWasm("notwasm!"));
    try std.testing.expectError(error.TruncatedSection, auditWasm(valid[0 .. valid.len - 2]));
}

test "parseCliArgs validates modes, positional counts, and conflicting flags" {
    const build_cli = try parseCliArgs(&.{ "package", "demo.wasm", "index.html" });
    try std.testing.expectEqual(CliMode.build, build_cli.mode);
    try std.testing.expectEqualStrings("demo.wasm", build_cli.wasm_path);
    try std.testing.expectEqualStrings("index.html", build_cli.html_path.?);

    const audit_cli = try parseCliArgs(&.{ "package", "--audit-only", "demo.wasm" });
    try std.testing.expectEqual(CliMode.audit_only, audit_cli.mode);
    try std.testing.expectEqualStrings("demo.wasm", audit_cli.wasm_path);
    try std.testing.expectEqual(@as(?[]const u8, null), audit_cli.html_path);

    const check_cli = try parseCliArgs(&.{ "package", "--check", "demo.wasm", "index.html" });
    try std.testing.expectEqual(CliMode.check, check_cli.mode);
    try std.testing.expectEqualStrings("demo.wasm", check_cli.wasm_path);
    try std.testing.expectEqualStrings("index.html", check_cli.html_path.?);

    const bad_cases = [_][]const []const u8{
        &.{"package"},
        &.{ "package", "demo.wasm" },
        &.{ "package", "demo.wasm", "index.html", "extra" },
        &.{ "package", "--audit-only" },
        &.{ "package", "--audit-only", "demo.wasm", "index.html" },
        &.{ "package", "--check", "demo.wasm" },
        &.{ "package", "--audit-only", "--check", "demo.wasm" },
        &.{ "package", "--unknown", "demo.wasm", "index.html" },
    };
    for (bad_cases) |argv| {
        try std.testing.expectError(error.InvalidUsage, parseCliArgs(argv));
    }
}

test {
    _ = page;
}
