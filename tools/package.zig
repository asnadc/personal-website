//! Zero-dependency Wasm Core 1.0 binary ABI auditor and HTML packager.
//! Replaces bash + od + awk + base64 from v3.0.0 with a tested, cross-platform Zig tool.
//!
//! Usage:
//!   package <demo.wasm> <template.html> <out.html> <out.audit.txt>
//!   package --audit-only <demo.wasm>

const std = @import("std");

pub const AuditStats = struct {
    total_bytes: usize,
    func_count: u32,
    mem_pages: u32,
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
};

/// Verify every binary ABI invariant of the freestanding Wasm module before embedding.
pub fn auditWasm(bytes: []const u8) AuditError!AuditStats {
    if (bytes.len < 8) return error.TooSmall;
    const magic = [8]u8{ 0x00, 'a', 's', 'm', 0x01, 0x00, 0x00, 0x00 };
    if (!std.mem.eql(u8, bytes[0..8], &magic)) return error.InvalidMagicOrVersion;

    var cur: Cursor = .{ .bytes = bytes, .pos = 8 };
    var stats: AuditStats = .{
        .total_bytes = bytes.len,
        .func_count = 0,
        .mem_pages = 0,
        .code_bytes = 0,
        .data_bytes = 0,
        .data_segments = 0,
        .table_bytes = 0,
        .custom_bytes = 0,
        .export_count = 0,
    };

    var mem_seen: u32 = 0;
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
                    _ = try cur.readUleb32(sec_end);
                }
                mem_seen += 1;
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
                stats.data_segments = try cur.readUleb32(sec_end);
                stats.data_bytes += slen;
            },
            else => {},
        }

        cur.pos = sec_end;
    }

    const full_mask: u8 = (@as(u8, 1) << expected_exports.len) - 1;
    if (stats.export_count != expected_exports.len) return error.ExportCountMismatch;
    if (found_mask != full_mask) return error.MissingExport;
    if (mem_seen != 1 or stats.mem_pages != 5) return error.UnexpectedMemoryPages;

    return stats;
}

pub const PackageError = error{
    PlaceholderNotFound,
    MultiplePlaceholders,
    OutOfMemory,
};

fn trimAsciiLine(line: []const u8) []const u8 {
    return std.mem.trim(u8, line, " \t\r\x0b\x0c");
}

/// Base64-encode the verified .wasm binary and inject it into template.html,
/// trimming leading/trailing whitespace and empty lines (matching v3.0.0 output format).
pub fn packageHtml(
    alloc: std.mem.Allocator,
    wasm_bytes: []const u8,
    template_html: []const u8,
) PackageError![]u8 {
    const b64_len = std.base64.standard.Encoder.calcSize(wasm_bytes.len);
    const b64 = try alloc.alloc(u8, b64_len);
    defer alloc.free(b64);
    _ = std.base64.standard.Encoder.encode(b64, wasm_bytes);

    var out: std.ArrayList(u8) = .empty;
    errdefer out.deinit(alloc);
    try out.ensureTotalCapacity(alloc, template_html.len + b64_len);

    const placeholder = "__WASM_B64__";
    var found: usize = 0;

    var lines = std.mem.splitScalar(u8, template_html, '\n');
    while (lines.next()) |raw_line| {
        const line = trimAsciiLine(raw_line);
        if (line.len == 0) continue;

        if (std.mem.find(u8, line, placeholder)) |idx| {
            // Reject multiple placeholders on the same line as well.
            if (std.mem.find(u8, line[idx + placeholder.len ..], placeholder) != null) {
                return error.MultiplePlaceholders;
            }
            found += 1;
            if (found > 1) return error.MultiplePlaceholders;
            try out.appendSlice(alloc, line[0..idx]);
            try out.appendSlice(alloc, b64);
            try out.appendSlice(alloc, line[idx + placeholder.len ..]);
        } else {
            try out.appendSlice(alloc, line);
        }
        try out.append(alloc, '\n');
    }

    if (found == 0) return error.PlaceholderNotFound;
    return out.toOwnedSlice(alloc);
}

pub fn formatAuditReport(alloc: std.mem.Allocator, stats: AuditStats, html_bytes: ?usize) ![]u8 {
    const kib = @as(f64, @floatFromInt(stats.total_bytes)) / 1024.0;
    if (html_bytes) |hb| {
        const hkib = @as(f64, @floatFromInt(hb)) / 1024.0;
        return alloc.print(
            "Wasm audit OK: {d} B ({d:.2} KiB), {d} funcs, Code={d} B, Data={d} B ({d} segs), Table={d} B, Custom={d} B, mem={d} pages\n" ++
                "HTML bundle OK: {d} B ({d:.2} KiB)\n",
            .{
                stats.total_bytes,
                kib,
                stats.func_count,
                stats.code_bytes,
                stats.data_bytes,
                stats.data_segments,
                stats.table_bytes,
                stats.custom_bytes,
                stats.mem_pages,
                hb,
                hkib,
            },
        );
    }
    return alloc.print(
        "Wasm audit OK: {d} B ({d:.2} KiB), {d} funcs, Code={d} B, Data={d} B ({d} segs), Table={d} B, Custom={d} B, mem={d} pages\n",
        .{
            stats.total_bytes,
            kib,
            stats.func_count,
            stats.code_bytes,
            stats.data_bytes,
            stats.data_segments,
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

    const args = argv.items;
    const audit_only = (args.len == 3 and std.mem.eql(u8, args[1], "--audit-only"));
    if (!audit_only and args.len != 5) {
        return error.InvalidUsage;
    }

    const wasm_path = if (audit_only) args[2] else args[1];
    const max_wasm = 512 * 1024;
    const wasm_buf = try arena.alloc(u8, max_wasm);
    const wasm_bytes = try std.Io.Dir.cwd().readFile(io, wasm_path, wasm_buf);

    const stats = try auditWasm(wasm_bytes);

    if (audit_only) {
        const report = try formatAuditReport(arena, stats, null);
        var out_buf: [512]u8 = undefined;
        var w = std.Io.File.stdout().writer(io, &out_buf);
        const stdout = &w.interface;
        try stdout.writeAll(report);
        try stdout.flush();
        return;
    }

    const template_path = args[2];
    const out_html_path = args[3];
    const out_audit_path = args[4];

    const max_tpl = 256 * 1024;
    const tpl_buf = try arena.alloc(u8, max_tpl);
    const template_html = try std.Io.Dir.cwd().readFile(io, template_path, tpl_buf);

    const html_bytes = try packageHtml(arena, wasm_bytes, template_html);
    try std.Io.Dir.cwd().writeFile(io, .{ .sub_path = out_html_path, .data = html_bytes });

    const report = try formatAuditReport(arena, stats, html_bytes.len);
    try std.Io.Dir.cwd().writeFile(io, .{ .sub_path = out_audit_path, .data = report });
}

// ============================================================================
// Unit tests for Wasm ABI auditor and HTML packager
// ============================================================================

fn appendSection(alloc: std.mem.Allocator, out: *std.ArrayList(u8), id: u8, payload: []const u8) !void {
    try out.append(alloc, id);
    // Encode single-byte length (all synthetic test sections < 128 B).
    std.debug.assert(payload.len < 128);
    try out.append(alloc, @intCast(payload.len));
    try out.appendSlice(alloc, payload);
}

fn buildSyntheticValidWasm(alloc: std.mem.Allocator, mem_pages: u8, include_import: bool, extra_export: bool) ![]u8 {
    var buf: std.ArrayList(u8) = .empty;
    errdefer buf.deinit(alloc);
    try buf.appendSlice(alloc, &.{ 0x00, 'a', 's', 'm', 0x01, 0x00, 0x00, 0x00 });

    if (include_import) {
        try appendSection(alloc, &buf, 2, &.{ 0x01, 0x01, 'e', 0x01, 'f', 0x00, 0x00 });
    }
    // Function section: 5 functions
    try appendSection(alloc, &buf, 3, &.{ 0x05, 0x00, 0x00, 0x00, 0x00, 0x00 });
    // Memory section: 1 memory, flags=0, min=mem_pages
    try appendSection(alloc, &buf, 5, &.{ 0x01, 0x00, mem_pages });

    // Export section
    var exp: std.ArrayList(u8) = .empty;
    defer exp.deinit(alloc);
    const count: u8 = if (extra_export) expected_exports.len + 1 else expected_exports.len;
    try exp.append(alloc, count);
    for (expected_exports, 0..) |e, idx| {
        try exp.append(alloc, @intCast(e.name.len));
        try exp.appendSlice(alloc, e.name);
        try exp.append(alloc, e.kind);
        try exp.append(alloc, @intCast(idx));
    }
    if (extra_export) {
        try exp.append(alloc, 3);
        try exp.appendSlice(alloc, "foo");
        try exp.append(alloc, 0);
        try exp.append(alloc, 9);
    }
    try appendSection(alloc, &buf, 7, exp.items);

    // Code & Data sections
    try appendSection(alloc, &buf, 10, &.{ 0x05, 0x02, 0x00, 0x0B });
    try appendSection(alloc, &buf, 11, &.{ 0x01, 0x00, 0x41, 0x00, 0x0B, 0x01, 0x2A });
    return buf.toOwnedSlice(alloc);
}

test "auditWasm accepts valid freestanding ABI and rejects violations" {
    const alloc = std.testing.allocator;

    const valid = try buildSyntheticValidWasm(alloc, 5, false, false);
    defer alloc.free(valid);
    const stats = try auditWasm(valid);
    try std.testing.expectEqual(@as(u32, 5), stats.func_count);
    try std.testing.expectEqual(@as(u32, 5), stats.mem_pages);
    try std.testing.expectEqual(@as(u32, 6), stats.export_count);
    try std.testing.expectEqual(@as(u32, 1), stats.data_segments);
    try std.testing.expectEqual(@as(u32, 0), stats.table_bytes);
    try std.testing.expectEqual(@as(u32, 0), stats.custom_bytes);

    const with_import = try buildSyntheticValidWasm(alloc, 5, true, false);
    defer alloc.free(with_import);
    try std.testing.expectError(error.UnexpectedImportSection, auditWasm(with_import));

    const wrong_pages = try buildSyntheticValidWasm(alloc, 6, false, false);
    defer alloc.free(wrong_pages);
    try std.testing.expectError(error.UnexpectedMemoryPages, auditWasm(wrong_pages));

    const extra_exp = try buildSyntheticValidWasm(alloc, 5, false, true);
    defer alloc.free(extra_exp);
    try std.testing.expectError(error.ExportCountMismatch, auditWasm(extra_exp));

    try std.testing.expectError(error.TooSmall, auditWasm("abc"));
    try std.testing.expectError(error.InvalidMagicOrVersion, auditWasm("notwasm!"));
    try std.testing.expectError(error.TruncatedSection, auditWasm(valid[0 .. valid.len - 2]));
}

test "packageHtml trims lines, injects base64 once, and rejects bad placeholders" {
    const alloc = std.testing.allocator;
    const sample_wasm = [_]u8{ 0x00, 'a', 's', 'm' };
    const tpl = "  <!doctype html>\r\n\r\n   <script>atob(\"__WASM_B64__\")</script>  \n  \t \n</html>\n";
    const out = try packageHtml(alloc, &sample_wasm, tpl);
    defer alloc.free(out);

    try std.testing.expectEqualStrings(
        "<!doctype html>\n<script>atob(\"AGFzbQ==\")</script>\n</html>\n",
        out,
    );

    try std.testing.expectError(error.PlaceholderNotFound, packageHtml(alloc, &sample_wasm, "<html></html>\n"));
    try std.testing.expectError(
        error.MultiplePlaceholders,
        packageHtml(alloc, &sample_wasm, "__WASM_B64__\n__WASM_B64__\n"),
    );
    try std.testing.expectError(
        error.MultiplePlaceholders,
        packageHtml(alloc, &sample_wasm, "__WASM_B64__ __WASM_B64__\n"),
    );
}
