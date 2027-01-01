//! Copyright year resolution: `--year=YYYY` -> `SOURCE_DATE_EPOCH` -> host UTC clock.

const std = @import("std");

pub const origin: u16 = 2026;
pub const max: u16 = 9999;

/// UTC Unix timestamps bracketing `[origin, max]` (`2026-01-01T00:00:00Z` .. `9999-12-31T23:59:59Z`).
const origin_epoch_sec: i64 = 1_767_225_600;
const max_epoch_sec: i64 = 253_402_300_799;

pub const Error = error{
    InvalidYear,
    InvalidEpoch,
    YearOutOfRange,
};

pub fn validate(y: u16) Error!u16 {
    if (y < origin or y > max) return error.YearOutOfRange;
    return y;
}

/// Parse a strict 4-digit ASCII copyright year within `[origin, max]`.
pub fn parse(text: []const u8) Error!u16 {
    if (text.len != 4) return error.InvalidYear;
    for (text) |c| {
        if (c < '0' or c > '9') return error.InvalidYear;
    }
    const y = std.fmt.parseUnsigned(u16, text, 10) catch return error.InvalidYear;
    return validate(y);
}

/// Convert UTC Unix epoch seconds to a copyright year within `[origin, max]`.
pub fn fromEpochSeconds(secs: i64) Error!u16 {
    if (secs < 0) return error.InvalidEpoch;
    if (secs < origin_epoch_sec or secs > max_epoch_sec) return error.YearOutOfRange;
    const es: std.time.epoch.EpochSeconds = .{ .secs = @intCast(secs) };
    return validate(es.getEpochDay().calculateYearDay().year);
}

fn parseEpoch(text: []const u8) Error!i64 {
    if (text.len == 0) return error.InvalidEpoch;
    for (text) |c| {
        if (c < '0' or c > '9') return error.InvalidEpoch;
    }
    return std.fmt.parseInt(i64, text, 10) catch return error.InvalidEpoch;
}

/// Resolve copyright year by precedence: `cli_year` -> `source_date_epoch` -> `fallback_secs`.
pub fn resolve(cli_year: ?[]const u8, source_date_epoch: ?[]const u8, fallback_secs: i64) Error!u16 {
    if (cli_year) |raw| return parse(raw);
    if (source_date_epoch) |raw| {
        if (raw.len > 0) return fromEpochSeconds(try parseEpoch(raw));
    }
    return fromEpochSeconds(fallback_secs);
}

/// Read the host wall clock in UTC Unix epoch seconds.
pub fn currentEpochSeconds(io: std.Io) i64 {
    const ts = std.Io.Clock.real.now(io);
    return std.math.cast(i64, @divFloor(ts.nanoseconds, std.time.ns_per_s)) orelse -1;
}

// ============================================================================
// Unit tests
// ============================================================================

test "fromEpochSeconds enforces [origin, max] bounds without overflow" {
    const next_year_sec = origin_epoch_sec + 365 * std.time.s_per_day;

    try std.testing.expectEqual(origin, try fromEpochSeconds(origin_epoch_sec));
    try std.testing.expectEqual(origin + 1, try fromEpochSeconds(next_year_sec));
    try std.testing.expectEqual(max, try fromEpochSeconds(max_epoch_sec));

    try std.testing.expectError(error.InvalidEpoch, fromEpochSeconds(-1));
    try std.testing.expectError(error.InvalidEpoch, fromEpochSeconds(std.math.minInt(i64)));
    try std.testing.expectError(error.YearOutOfRange, fromEpochSeconds(origin_epoch_sec - 1));
    try std.testing.expectError(error.YearOutOfRange, fromEpochSeconds(max_epoch_sec + 1));
    try std.testing.expectError(error.YearOutOfRange, fromEpochSeconds(std.math.maxInt(i64)));
}

test "parse and resolve enforce strict format, bounds, and precedence" {
    var origin_buf: [4]u8 = undefined;
    var below_buf: [4]u8 = undefined;
    var max_buf: [4]u8 = undefined;
    const origin_str = std.fmt.bufPrint(&origin_buf, "{d}", .{origin}) catch unreachable;
    const below_str = std.fmt.bufPrint(&below_buf, "{d}", .{origin - 1}) catch unreachable;
    const max_str = std.fmt.bufPrint(&max_buf, "{d}", .{max}) catch unreachable;

    try std.testing.expectEqual(origin, try parse(origin_str));
    try std.testing.expectEqual(max, try parse(max_str));
    try std.testing.expectError(error.YearOutOfRange, parse(below_str));
    try std.testing.expectError(error.InvalidYear, parse("202"));
    try std.testing.expectError(error.InvalidYear, parse("20260"));
    try std.testing.expectError(error.InvalidYear, parse("202a"));
    try std.testing.expectError(error.InvalidYear, parse(" 2026"));

    var sde_buf: [16]u8 = undefined;
    const origin_sde = std.fmt.bufPrint(&sde_buf, "{d}", .{origin_epoch_sec}) catch unreachable;
    const next_year_sec = origin_epoch_sec + 365 * std.time.s_per_day;

    try std.testing.expectEqual(max, try resolve(max_str, origin_sde, next_year_sec));
    try std.testing.expectEqual(origin, try resolve(null, origin_sde, next_year_sec));
    try std.testing.expectEqual(origin + 1, try resolve(null, "", next_year_sec));
    try std.testing.expectEqual(origin + 1, try resolve(null, null, next_year_sec));
    try std.testing.expectError(error.YearOutOfRange, resolve(null, null, 0));
    try std.testing.expectError(error.InvalidEpoch, resolve(null, "invalid", next_year_sec));
}
