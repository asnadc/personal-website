//! Zero-dependency Wasm Core 1.0 binary ABI auditor and HTML packager.
//! Replaces bash + od + awk + base64 from v3.0.0 with a tested, cross-platform Zig tool.
//! Enforces: 0 Imports, exact 6 Exports, 5 fixed linear memory pages (320 KiB),
//! and stack-first memory layout (16 KiB stack below all active Data segments).
//!
//! Usage:
//!   package [--year=YYYY] <demo.wasm> <template.html> <out.html>
//!   package --audit-only <demo.wasm>
//!   package --check [--year=YYYY] <demo.wasm> <template.html> <existing.html>

const std = @import("std");
pub const year = @import("year.zig");

pub const expected_stack_size: i32 = 16 * 1024;
pub const expected_mem_pages: u32 = 5;

pub const AuditStats = struct {
    total_bytes: usize,
    func_count: u32,
    mem_pages: u32,
    stack_ptr: i32,
    min_data_offset: i32,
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
    UnexpectedMemoryCount,
    TruncatedMemorySection,
    UnsupportedMemoryFlags,
    UnexpectedMemoryPages,
    TruncatedGlobalSection,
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

const ExpectedExport = struct {
    name: []const u8,
    kind: u8,
};

const expected_exports = [_]ExpectedExport{
    .{ .name = "memory", .kind = 2 },
    .{ .name = "get_fb", .kind = 0 },
    .{ .name = "resize", .kind = 0 },
    .{ .name = "on_ptr", .kind = 0 },
    .{ .name = "on_key", .kind = 0 },
    .{ .name = "tick", .kind = 0 },
};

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
        .min_data_offset = std.math.maxInt(i32),
        .code_bytes = 0,
        .data_bytes = 0,
        .data_segments = 0,
        .table_bytes = 0,
        .custom_bytes = 0,
        .export_count = 0,
    };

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
            3 => stats.func_count = try cur.readUleb32(sec_end),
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
                if (gcnt < 1) return error.InvalidStackPointerGlobal;
                const valtype = cur.readByte(sec_end) orelse return error.TruncatedGlobalSection;
                const mut_flag = cur.readByte(sec_end) orelse return error.TruncatedGlobalSection;
                if (valtype != 0x7F or mut_flag != 0x01) return error.InvalidStackPointerGlobal;
                stats.stack_ptr = try cur.readI32ConstExpr(sec_end);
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
                    if (offset < stats.min_data_offset) {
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
    if (stats.data_segments > 0 and stats.min_data_offset < stats.stack_ptr) return error.DataOverlapsStack;

    return stats;
}

pub const PackageError = error{
    PlaceholderNotFound,
    MultiplePlaceholders,
    YearPlaceholderNotFound,
    MultipleYearPlaceholders,
    YearOutOfRange,
    OutOfMemory,
};

pub const CheckError = error{
    BundleOutOfDate,
};

/// Verify that an existing packaged HTML bundle on disk matches the freshly built output byte-for-byte.
pub fn verifyBundleMatches(existing_html: []const u8, expected_html: []const u8) CheckError!void {
    if (!std.mem.eql(u8, existing_html, expected_html)) {
        return error.BundleOutOfDate;
    }
}

fn trimAsciiLine(line: []const u8) []const u8 {
    return std.mem.trim(u8, line, " \t\r\x0b\x0c");
}

fn appendWithSingleReplace(
    alloc: std.mem.Allocator,
    out: *std.ArrayList(u8),
    segment: []const u8,
    needle: []const u8,
    replacement: []const u8,
    found_count: *usize,
    comptime multiple_err: anytype,
) !void {
    if (std.mem.find(u8, segment, needle)) |idx| {
        if (std.mem.find(u8, segment[idx + needle.len ..], needle) != null) {
            return multiple_err;
        }
        found_count.* += 1;
        if (found_count.* > 1) return multiple_err;
        try out.appendSlice(alloc, segment[0..idx]);
        try out.appendSlice(alloc, replacement);
        try out.appendSlice(alloc, segment[idx + needle.len ..]);
    } else {
        try out.appendSlice(alloc, segment);
    }
}

/// Base64-encode the verified .wasm binary and inject both `__WASM_B64__` and `__COPYRIGHT_YEAR__`
/// into template.html, trimming leading/trailing whitespace and empty lines.
pub fn packageHtml(
    alloc: std.mem.Allocator,
    wasm_bytes: []const u8,
    template_html: []const u8,
    copyright_year: u16,
) PackageError![]u8 {
    const valid_year = year.validateYear(copyright_year) catch return error.YearOutOfRange;
    var year_buf: [4]u8 = undefined;
    const year_str = std.fmt.bufPrint(&year_buf, "{d}", .{valid_year}) catch unreachable;

    const b64_len = std.base64.standard.Encoder.calcSize(wasm_bytes.len);
    const b64 = try alloc.alloc(u8, b64_len);
    defer alloc.free(b64);
    _ = std.base64.standard.Encoder.encode(b64, wasm_bytes);

    var out: std.ArrayList(u8) = .empty;
    errdefer out.deinit(alloc);
    try out.ensureTotalCapacity(alloc, template_html.len + b64_len);

    const wasm_ph = "__WASM_B64__";
    const year_ph = "__COPYRIGHT_YEAR__";
    var wasm_found: usize = 0;
    var year_found: usize = 0;

    var lines = std.mem.splitScalar(u8, template_html, '\n');
    while (lines.next()) |raw_line| {
        const line = trimAsciiLine(raw_line);
        if (line.len == 0) continue;

        if (std.mem.find(u8, line, wasm_ph)) |idx| {
            if (std.mem.find(u8, line[idx + wasm_ph.len ..], wasm_ph) != null) {
                return error.MultiplePlaceholders;
            }
            wasm_found += 1;
            if (wasm_found > 1) return error.MultiplePlaceholders;
            try appendWithSingleReplace(alloc, &out, line[0..idx], year_ph, year_str, &year_found, error.MultipleYearPlaceholders);
            try out.appendSlice(alloc, b64);
            try appendWithSingleReplace(alloc, &out, line[idx + wasm_ph.len ..], year_ph, year_str, &year_found, error.MultipleYearPlaceholders);
        } else {
            try appendWithSingleReplace(alloc, &out, line, year_ph, year_str, &year_found, error.MultipleYearPlaceholders);
        }
        try out.append(alloc, '\n');
    }

    if (wasm_found == 0) return error.PlaceholderNotFound;
    if (year_found == 0) return error.YearPlaceholderNotFound;
    return out.toOwnedSlice(alloc);
}

pub fn formatAuditReport(alloc: std.mem.Allocator, stats: AuditStats, html_bytes: ?usize) ![]u8 {
    const kib = @as(f64, @floatFromInt(stats.total_bytes)) / 1024.0;
    if (html_bytes) |hb| {
        const hkib = @as(f64, @floatFromInt(hb)) / 1024.0;
        return alloc.print(
            "Wasm audit OK: {d} B ({d:.2} KiB), {d} funcs, Code={d} B, Data={d} B ({d} segs, off>={d}), stack={d} B, Table={d} B, Custom={d} B, mem={d} pages\n" ++
                "HTML bundle OK: {d} B ({d:.2} KiB)\n",
            .{
                stats.total_bytes,
                kib,
                stats.func_count,
                stats.code_bytes,
                stats.data_bytes,
                stats.data_segments,
                stats.min_data_offset,
                stats.stack_ptr,
                stats.table_bytes,
                stats.custom_bytes,
                stats.mem_pages,
                hb,
                hkib,
            },
        );
    }
    return alloc.print(
        "Wasm audit OK: {d} B ({d:.2} KiB), {d} funcs, Code={d} B, Data={d} B ({d} segs, off>={d}), stack={d} B, Table={d} B, Custom={d} B, mem={d} pages\n",
        .{
            stats.total_bytes,
            kib,
            stats.func_count,
            stats.code_bytes,
            stats.data_bytes,
            stats.data_segments,
            stats.min_data_offset,
            stats.stack_ptr,
            stats.table_bytes,
            stats.custom_bytes,
            stats.mem_pages,
        },
    );
}

pub fn main(init: std.process.Init) !void {
    const io = init.io;
    const arena = init.arena.allocator();

    var args_iter = try init.minimal.args.iterateAllocator(arena);
    var argv: std.ArrayList([]const u8) = .empty;
    while (args_iter.next()) |arg| {
        try argv.append(arena, arg);
    }

    const Mode = enum { build, audit_only, check };
    var mode: Mode = .build;
    var cli_year: ?[]const u8 = null;
    var pos_args: std.ArrayList([]const u8) = .empty;

    for (argv.items[1..]) |arg| {
        if (std.mem.eql(u8, arg, "--audit-only")) {
            if (mode != .build) return error.InvalidUsage;
            mode = .audit_only;
        } else if (std.mem.eql(u8, arg, "--check")) {
            if (mode != .build) return error.InvalidUsage;
            mode = .check;
        } else if (std.mem.startsWith(u8, arg, "--year=")) {
            if (cli_year != null) return error.InvalidUsage;
            cli_year = arg["--year=".len..];
        } else if (std.mem.startsWith(u8, arg, "--")) {
            return error.InvalidUsage;
        } else {
            try pos_args.append(arena, arg);
        }
    }

    const positional = pos_args.items;
    switch (mode) {
        .audit_only => if (positional.len != 1 or cli_year != null) return error.InvalidUsage,
        .build, .check => if (positional.len != 3) return error.InvalidUsage,
    }

    const wasm_path = positional[0];
    const max_wasm = 512 * 1024;
    const wasm_buf = try arena.alloc(u8, max_wasm);
    const wasm_bytes = try std.Io.Dir.cwd().readFile(io, wasm_path, wasm_buf);

    const stats = try auditWasm(wasm_bytes);

    if (mode == .audit_only) {
        const report = try formatAuditReport(arena, stats, null);
        var out_buf: [512]u8 = undefined;
        var w = std.Io.File.stdout().writer(io, &out_buf);
        const stdout = &w.interface;
        try stdout.writeAll(report);
        try stdout.flush();
        return;
    }

    const sde = init.environ_map.get("SOURCE_DATE_EPOCH");
    const now_sec: i64 = if (cli_year == null and (sde == null or sde.?.len == 0))
        year.currentEpochSeconds(io)
    else
        0;
    const copyright_year = try year.resolveCopyrightYear(cli_year, sde, now_sec);

    const template_path = positional[1];
    const html_path = positional[2];

    const max_tpl = 256 * 1024;
    const tpl_buf = try arena.alloc(u8, max_tpl);
    const template_html = try std.Io.Dir.cwd().readFile(io, template_path, tpl_buf);

    const html_bytes = try packageHtml(arena, wasm_bytes, template_html, copyright_year);

    if (mode == .check) {
        const max_html = 1024 * 1024;
        const existing_buf = try arena.alloc(u8, max_html);
        const existing_html = try std.Io.Dir.cwd().readFile(io, html_path, existing_buf);
        verifyBundleMatches(existing_html, html_bytes) catch |err| {
            var err_w = std.Io.File.stderr().writer(io, &.{});
            err_w.interface.print(
                "error: {s} is out of date (disk={d} B, expected={d} B, year={d}). Run `zig build` to update it.\n",
                .{ html_path, existing_html.len, html_bytes.len, copyright_year },
            ) catch {};
            return err;
        };
        return;
    }

    try std.Io.Dir.cwd().writeFile(io, .{ .sub_path = html_path, .data = html_bytes });
}

// ============================================================================
// Unit tests for Wasm ABI auditor and HTML packager
// ============================================================================

fn appendSection(alloc: std.mem.Allocator, out: *std.ArrayList(u8), id: u8, payload: []const u8) !void {
    try out.append(alloc, id);
    std.debug.assert(payload.len < 128);
    try out.append(alloc, @intCast(payload.len));
    try out.appendSlice(alloc, payload);
}

const SyntheticOpts = struct {
    mem_pages: u8 = 5,
    mem_max_pages: ?u8 = null,
    include_import: bool = false,
    extra_export: bool = false,
    bad_stack_ptr: bool = false,
    duplicate_global: bool = false,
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
    try appendSection(alloc, &buf, 3, &.{ 0x05, 0x00, 0x00, 0x00, 0x00, 0x00 });
    // Memory section: 1 memory, min=mem_pages, optional max=mem_max_pages
    if (opts.mem_max_pages) |max_p| {
        try appendSection(alloc, &buf, 5, &.{ 0x01, 0x01, opts.mem_pages, max_p });
    } else {
        try appendSection(alloc, &buf, 5, &.{ 0x01, 0x00, opts.mem_pages });
    }
    // Global section: 1 mutable i32 = 16384 (or 8192 if bad_stack_ptr)
    if (opts.bad_stack_ptr) {
        try appendSection(alloc, &buf, 6, &.{ 0x01, 0x7F, 0x01, 0x41, 0x80, 0x40, 0x0B });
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

    // Code & Data sections (Data starts at 16384 unless testing violations)
    try appendSection(alloc, &buf, 10, &.{ 0x05, 0x02, 0x00, 0x0B });
    if (opts.passive_then_bad_data) {
        const passive_and_bad = [_]u8{ 0x02, 0x01, 0x01, 0x2A, 0x00, 0x41, 0x80, 0x08, 0x0B, 0x01, 0x2A };
        try appendSection(alloc, &buf, 11, &passive_and_bad);
    } else if (opts.data_in_stack) {
        try appendSection(alloc, &buf, 11, &.{ 0x01, 0x00, 0x41, 0x80, 0x08, 0x0B, 0x01, 0x2A });
    } else {
        try appendSection(alloc, &buf, 11, &.{ 0x01, 0x00, 0x41, 0x80, 0x80, 0x01, 0x0B, 0x01, 0x2A });
    }
    return buf.toOwnedSlice(alloc);
}

test "auditWasm accepts valid stack-first ABI and rejects violations" {
    const alloc = std.testing.allocator;

    const valid = try buildSyntheticWasm(alloc, .{});
    defer alloc.free(valid);
    const stats = try auditWasm(valid);
    try std.testing.expectEqual(@as(u32, 5), stats.func_count);
    try std.testing.expectEqual(@as(u32, 5), stats.mem_pages);
    try std.testing.expectEqual(expected_stack_size, stats.stack_ptr);
    try std.testing.expectEqual(expected_stack_size, stats.min_data_offset);
    try std.testing.expectEqual(@as(u32, 6), stats.export_count);
    try std.testing.expectEqual(@as(u32, 1), stats.data_segments);
    try std.testing.expectEqual(@as(u32, 0), stats.table_bytes);
    try std.testing.expectEqual(@as(u32, 0), stats.custom_bytes);

    const with_import = try buildSyntheticWasm(alloc, .{ .include_import = true });
    defer alloc.free(with_import);
    try std.testing.expectError(error.UnexpectedImportSection, auditWasm(with_import));

    const wrong_pages = try buildSyntheticWasm(alloc, .{ .mem_pages = 6 });
    defer alloc.free(wrong_pages);
    try std.testing.expectError(error.UnexpectedMemoryPages, auditWasm(wrong_pages));

    const extra_exp = try buildSyntheticWasm(alloc, .{ .extra_export = true });
    defer alloc.free(extra_exp);
    try std.testing.expectError(error.ExportCountMismatch, auditWasm(extra_exp));

    const bad_stack = try buildSyntheticWasm(alloc, .{ .bad_stack_ptr = true });
    defer alloc.free(bad_stack);
    try std.testing.expectError(error.InvalidStackPointerGlobal, auditWasm(bad_stack));

    const bad_data = try buildSyntheticWasm(alloc, .{ .data_in_stack = true });
    defer alloc.free(bad_data);
    try std.testing.expectError(error.DataOverlapsStack, auditWasm(bad_data));

    const bounded_ok = try buildSyntheticWasm(alloc, .{ .mem_max_pages = 5 });
    defer alloc.free(bounded_ok);
    try std.testing.expectEqual(@as(u32, 5), (try auditWasm(bounded_ok)).mem_pages);

    const bounded_bad = try buildSyntheticWasm(alloc, .{ .mem_max_pages = 6 });
    defer alloc.free(bounded_bad);
    try std.testing.expectError(error.UnexpectedMemoryPages, auditWasm(bounded_bad));

    const dup_global = try buildSyntheticWasm(alloc, .{ .duplicate_global = true });
    defer alloc.free(dup_global);
    try std.testing.expectError(error.InvalidStackPointerGlobal, auditWasm(dup_global));

    const passive_bypass = try buildSyntheticWasm(alloc, .{ .passive_then_bad_data = true });
    defer alloc.free(passive_bypass);
    try std.testing.expectError(error.UnsupportedDataSegmentMode, auditWasm(passive_bypass));

    try std.testing.expectError(error.TooSmall, auditWasm("abc"));
    try std.testing.expectError(error.InvalidMagicOrVersion, auditWasm("notwasm!"));
    try std.testing.expectError(error.TruncatedSection, auditWasm(valid[0 .. valid.len - 2]));
}

test "packageHtml trims lines, injects base64 and copyright year once, and rejects bad placeholders" {
    const alloc = std.testing.allocator;
    const sample_wasm = [_]u8{ 0x00, 'a', 's', 'm' };
    const tpl = "  <!doctype html>\r\n\r\n   <footer>__COPYRIGHT_YEAR__</footer>\n   <script>atob(\"__WASM_B64__\")</script>  \n  \t \n</html>\n";
    const out = try packageHtml(alloc, &sample_wasm, tpl, 2027);
    defer alloc.free(out);

    try std.testing.expectEqualStrings(
        "<!doctype html>\n<footer>2027</footer>\n<script>atob(\"AGFzbQ==\")</script>\n</html>\n",
        out,
    );

    try std.testing.expectError(error.PlaceholderNotFound, packageHtml(alloc, &sample_wasm, "__COPYRIGHT_YEAR__\n", 2027));
    try std.testing.expectError(error.YearPlaceholderNotFound, packageHtml(alloc, &sample_wasm, "__WASM_B64__\n", 2027));
    try std.testing.expectError(error.YearOutOfRange, packageHtml(alloc, &sample_wasm, tpl, 2025));
    try std.testing.expectError(
        error.MultiplePlaceholders,
        packageHtml(alloc, &sample_wasm, "__COPYRIGHT_YEAR__\n__WASM_B64__\n__WASM_B64__\n", 2027),
    );
    try std.testing.expectError(
        error.MultiplePlaceholders,
        packageHtml(alloc, &sample_wasm, "__COPYRIGHT_YEAR__ __WASM_B64__ __WASM_B64__\n", 2027),
    );
    try std.testing.expectError(
        error.MultipleYearPlaceholders,
        packageHtml(alloc, &sample_wasm, "__COPYRIGHT_YEAR__ __COPYRIGHT_YEAR__\n__WASM_B64__\n", 2027),
    );
}

test "verifyBundleMatches detects drift byte-for-byte" {
    try verifyBundleMatches("<html>ok</html>\n", "<html>ok</html>\n");
    try std.testing.expectError(
        error.BundleOutOfDate,
        verifyBundleMatches("<html>old</html>\n", "<html>new</html>\n"),
    );
    try std.testing.expectError(
        error.BundleOutOfDate,
        verifyBundleMatches("<html>ok</html>", "<html>ok</html>\n"),
    );
}

test {
    _ = year;
}
