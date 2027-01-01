//! Shared test utilities for host verification and fuzzing suites.

const pw = @import("pw");

/// Zig 0.18 SoA reflection auditor: recursively verifies every `f32` field is finite
/// and returns the total number of audited float fields.
pub fn auditFiniteFloats(obj: anytype) !usize {
    const T = @TypeOf(obj);
    const info = @typeInfo(T).@"struct";
    var float_fields: usize = 0;

    inline for (info.field_names, info.field_types) |field_name, FieldT| {
        if (FieldT == f32) {
            if (!pw.math.isFinite(@field(obj, field_name))) {
                return error.NonFiniteFloatField;
            }
            float_fields += 1;
        } else if (@typeInfo(FieldT) == .@"struct") {
            float_fields += try auditFiniteFloats(@field(obj, field_name));
        }
    }
    return float_fields;
}
