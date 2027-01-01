//! Deterministic copyright year resolution for build-time HTML packaging.
//!
//! Priority order:
//!   1. Explicit CLI override (`--year=YYYY` / `zig build -Dyear=YYYY`)
//!   2. `SOURCE_DATE_EPOCH` environment variable (Reproducible Builds standard)
//!   3. Current host UTC clock (`std.Io.Clock.real.now(io)`)

const std = @import("std");

pub const min_year: u16 = 2026;
pub const max_year: u16 = 9999;

pub const YearError = error{
    InvalidYear,
    InvalidEpochSeconds,
    YearOutOfRange,
};

/// Validate that a copyright year falls within `[min_year, max_year]`.
pub fn validateYear(year: u16) YearError!u16 {
    if (year < min_year or year > max_year) return error.YearOutOfRange;
    return year;
}

/// Parse a strict 4-digit ASCII copyright year (e.g. "2027").
pub fn parseYear(text: []const u8) YearError!u16 {
    if (text.len != 4) return error.InvalidYear;
    for (text) |c| {
        if (c < '0' or c > '9') return error.InvalidYear;
    }
    const parsed = std.fmt.parseUnsigned(u16, text, 10) catch return error.InvalidYear;
    return validateYear(parsed);
}

/// Parse a non-negative base-10 Unix epoch timestamp (used for `SOURCE_DATE_EPOCH`).
pub fn parseEpochSeconds(text: []const u8) YearError!i64 {
    if (text.len == 0) return error.InvalidEpochSeconds;
    for (text) |c| {
        if (c < '0' or c > '9') return error.InvalidEpochSeconds;
    }
    return std.fmt.parseInt(i64, text, 10) catch return error.InvalidEpochSeconds;
}

/// Convert UTC Unix epoch seconds (`>= 0`) to a proleptic Gregorian calendar year (`1970..9999`).
/// Uses Howard Hinnant's exact O(1) civil-from-days integer arithmetic.
pub fn utcYearFromEpochSeconds(epoch_seconds: i64) YearError!u16 {
    if (epoch_seconds < 0) return error.InvalidEpochSeconds;
    const days: i64 = @divFloor(epoch_seconds, 86_400);
    const z: i64 = days + 719_468;
    const era: i64 = @divFloor(if (z >= 0) z else z - 146_096, 146_097);
    const doe: u64 = @intCast(z - era * 146_097);
    const yoe: u64 = (doe - doe / 1460 + doe / 36_524 - doe / 146_096) / 365;
    const y: i64 = @as(i64, @intCast(yoe)) + era * 400;
    const doy: u64 = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const mp: u64 = (5 * doy + 2) / 153;
    const m: u64 = if (mp < 10) mp + 3 else mp - 9;
    const year: i64 = y + @as(i64, @intFromBool(m <= 2));
    if (year < 1970 or year > max_year) return error.YearOutOfRange;
    return @intCast(year);
}

/// Resolve the build-time copyright year following strict precedence:
/// `cli_year` -> `source_date_epoch` -> `fallback_epoch_seconds`.
pub fn resolveCopyrightYear(
    cli_year: ?[]const u8,
    source_date_epoch: ?[]const u8,
    fallback_epoch_seconds: i64,
) YearError!u16 {
    if (cli_year) |raw_year| {
        return parseYear(raw_year);
    }
    if (source_date_epoch) |raw_epoch| {
        if (raw_epoch.len > 0) {
            const sec = try parseEpochSeconds(raw_epoch);
            return validateYear(try utcYearFromEpochSeconds(sec));
        }
    }
    return validateYear(try utcYearFromEpochSeconds(fallback_epoch_seconds));
}

/// Read the host wall clock in UTC Unix epoch seconds via `std.Io.Clock.real`.
pub fn currentEpochSeconds(io: std.Io) i64 {
    const ts = std.Io.Clock.real.now(io);
    const sec_i96 = @divFloor(ts.nanoseconds, std.time.ns_per_s);
    return std.math.cast(i64, sec_i96) orelse -1;
}

// ============================================================================
// Unit tests
// ============================================================================

test "utcYearFromEpochSeconds matches exact Gregorian boundaries and leap years" {
    try std.testing.expectEqual(@as(u16, 1970), try utcYearFromEpochSeconds(0));
    try std.testing.expectEqual(@as(u16, 1999), try utcYearFromEpochSeconds(946_684_799));
    try std.testing.expectEqual(@as(u16, 2000), try utcYearFromEpochSeconds(946_684_800));
    try std.testing.expectEqual(@as(u16, 2000), try utcYearFromEpochSeconds(951_825_600));
    try std.testing.expectEqual(@as(u16, 2025), try utcYearFromEpochSeconds(1_767_225_599));
    try std.testing.expectEqual(@as(u16, 2026), try utcYearFromEpochSeconds(1_767_225_600));
    try std.testing.expectEqual(@as(u16, 2026), try utcYearFromEpochSeconds(1_798_761_599));
    try std.testing.expectEqual(@as(u16, 2027), try utcYearFromEpochSeconds(1_798_761_600));
    try std.testing.expectEqual(@as(u16, 2028), try utcYearFromEpochSeconds(1_835_481_599));
    try std.testing.expectEqual(@as(u16, 2028), try utcYearFromEpochSeconds(1_835_481_600));
    try std.testing.expectEqual(@as(u16, 2100), try utcYearFromEpochSeconds(4_107_542_399));
    try std.testing.expectEqual(@as(u16, 2100), try utcYearFromEpochSeconds(4_107_542_400));
    try std.testing.expectEqual(@as(u16, 2400), try utcYearFromEpochSeconds(13_574_606_400));
    try std.testing.expectEqual(@as(u16, 9999), try utcYearFromEpochSeconds(253_402_300_799));

    try std.testing.expectError(error.InvalidEpochSeconds, utcYearFromEpochSeconds(-1));
    try std.testing.expectError(error.InvalidEpochSeconds, utcYearFromEpochSeconds(std.math.minInt(i64)));
    try std.testing.expectError(error.YearOutOfRange, utcYearFromEpochSeconds(253_402_300_800));
    try std.testing.expectError(error.YearOutOfRange, utcYearFromEpochSeconds(std.math.maxInt(i64)));
}

test "parseYear and resolveCopyrightYear enforce precedence and bounds" {
    try std.testing.expectEqual(@as(u16, 2026), try parseYear("2026"));
    try std.testing.expectEqual(@as(u16, 2027), try parseYear("2027"));
    try std.testing.expectEqual(@as(u16, 9999), try parseYear("9999"));

    try std.testing.expectError(error.YearOutOfRange, parseYear("2025"));
    try std.testing.expectError(error.InvalidYear, parseYear("202"));
    try std.testing.expectError(error.InvalidYear, parseYear("20270"));
    try std.testing.expectError(error.InvalidYear, parseYear("202a"));
    try std.testing.expectError(error.InvalidYear, parseYear(" 2027"));

    // 1. CLI --year wins over SOURCE_DATE_EPOCH and fallback clock
    try std.testing.expectEqual(
        @as(u16, 2030),
        try resolveCopyrightYear("2030", "1767225600", 1_798_761_600),
    );
    // 2. SOURCE_DATE_EPOCH wins over fallback clock
    try std.testing.expectEqual(
        @as(u16, 2026),
        try resolveCopyrightYear(null, "1767225600", 1_798_761_600),
    );
    // 3. Empty SOURCE_DATE_EPOCH falls back to host clock
    try std.testing.expectEqual(
        @as(u16, 2027),
        try resolveCopyrightYear(null, "", 1_798_761_600),
    );
    // 4. Host clock fallback rejects pre-2026 and negative timestamps
    try std.testing.expectEqual(
        @as(u16, 2027),
        try resolveCopyrightYear(null, null, 1_798_761_600),
    );
    try std.testing.expectError(
        error.YearOutOfRange,
        resolveCopyrightYear(null, null, 0),
    );
    try std.testing.expectError(
        error.InvalidEpochSeconds,
        resolveCopyrightYear(null, "not-a-number", 1_798_761_600),
    );
}
