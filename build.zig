//! Build graph for asnadc.com v4.0.0 (Zig 0.18, zero external dependencies).
//!
//! Main commands:
//!   zig build [-Dyear=YYYY]       -> compiles demo.wasm, audits ABI, updates repo-root index.html (no zig-out/)
//!   zig build check [-Dyear=YYYY] -> verifies repo-root index.html matches the audited build byte-for-byte
//!   zig build audit               -> compiles demo.wasm and prints detailed Wasm ABI & size breakdown
//!   zig build emit-wasm           -> exports raw demo.wasm to zig-out/demo.wasm for manual inspection
//!   zig build test                -> runs bit-exact golden tests, packager/year tests, and fuzz smoke tests
//!   zig build test-all            -> runs golden tests across Debug + ReleaseSafe + ReleaseFast + packager + fuzz smoke tests
//!   zig build fuzz [-Dfuzz-filter=resize|engine|wasm] --fuzz=50000 -> coverage-guided fuzzing
//!   zig build fmt-check           -> verifies Zig formatting across build.zig, src/, tests/, and tools/
//!   zig build -Dbackend=llvm|self_hosted|auto [-Dlto=full|thin|none] audit -> benchmark codegen/LTO

const std = @import("std");

const WasmBackend = enum {
    llvm,
    self_hosted,
    auto,
};

const LtoOption = enum {
    full,
    thin,
    none,
};

pub fn build(b: *std.Build) void {
    const host_target = b.standardTargetOptions(.{});
    const host_optimize = b.standardOptimizeOption(.{});

    const wasm_backend = b.option(
        WasmBackend,
        "backend",
        "Wasm codegen backend: llvm (default), self_hosted, or auto",
    ) orelse .llvm;

    const wasm_optimize = b.option(
        std.builtin.Optimize,
        "wasm-optimize",
        "Optimize mode for wasm32-freestanding binary (default: small)",
    ) orelse .small;

    const wasm_lto_opt = b.option(
        LtoOption,
        "lto",
        "LTO mode for -Dbackend=llvm wasm32 builds: full (default), thin, or none",
    );
    if (wasm_backend != .llvm and wasm_lto_opt != null) {
        @panic("-Dlto is only supported with -Dbackend=llvm");
    }
    const wasm_lto = wasm_lto_opt orelse .full;

    const copyright_year = b.option(
        []const u8,
        "year",
        "Optional 4-digit copyright year override (default: SOURCE_DATE_EPOCH or current UTC year)",
    );

    const fuzz_optimize = b.option(
        std.builtin.Optimize,
        "fuzz-optimize",
        "Optimize mode for fuzz target (default: safe)",
    ) orelse .safe;

    const fuzz_filter = b.option(
        []const u8,
        "fuzz-filter",
        "Optional test name filter for `zig build fuzz` (e.g. resize, engine, wasm)",
    );

    // ------------------------------------------------------------------------
    // 1. Freestanding WebAssembly Core 1.0 target (MVP + nontrapping-fptoint)
    // ------------------------------------------------------------------------
    const wasm_target = b.resolveTargetQuery(.{
        .cpu_arch = .wasm32,
        .os_tag = .freestanding,
        .cpu_model = .{ .explicit = &std.Target.wasm.cpu.mvp },
        .cpu_features_add = std.Target.wasm.featureSet(&.{.nontrapping_fptoint}),
    });

    const is_release_wasm = (wasm_optimize == .small or wasm_optimize == .fast);
    const wasm_mod = b.createModule(.{
        .root_source_file = b.path("src/wasm_entry.zig"),
        .target = wasm_target,
        .optimize = wasm_optimize,
        .strip = is_release_wasm,
        .single_threaded = true,
        .omit_frame_pointer = is_release_wasm,
    });

    const use_llvm: ?bool = switch (wasm_backend) {
        .llvm => true,
        .self_hosted => false,
        .auto => null,
    };

    const wasm_exe = b.addExecutable(.{
        .name = "demo",
        .root_module = wasm_mod,
        .use_llvm = use_llvm,
    });
    wasm_exe.entry = .disabled;
    wasm_exe.rdynamic = true;
    wasm_exe.stack_size = 16 * 1024;
    wasm_exe.import_memory = false;
    wasm_exe.link_gc_sections = true;
    if (wasm_backend == .llvm) {
        wasm_exe.lto = switch (wasm_lto) {
            .full => .full,
            .thin => .thin,
            .none => .none,
        };
    }

    const wasm_bin = wasm_exe.getEmittedBin();

    // ------------------------------------------------------------------------
    // 2. Zero-dependency host ABI auditor & HTML packager (tools/package.zig)
    // ------------------------------------------------------------------------
    const pkg_mod = b.createModule(.{
        .root_source_file = b.path("tools/package.zig"),
        .target = host_target,
        .optimize = .safe,
    });
    const pkg_exe = b.addExecutable(.{
        .name = "package",
        .root_module = pkg_mod,
    });

    // Default `zig build` step: audits demo.wasm ABI and updates repo-root index.html directly.
    // Intermediate artifacts stay inside .zig-cache/ so no duplicate files are emitted in zig-out/.
    const pkg_run = b.addRunArtifact(pkg_exe);
    if (copyright_year) |y| {
        pkg_run.addArg(b.fmt("--year={s}", .{y}));
    } else {
        // Without an explicit -Dyear, re-evaluate host clock / SOURCE_DATE_EPOCH on each build.
        pkg_run.has_side_effects = true;
    }
    pkg_run.addFileArg(wasm_bin);
    pkg_run.addFileArg(b.path("template.html"));
    const gen_html = pkg_run.addOutputFileArg("index.html");

    const update_files = b.addUpdateSourceFiles();
    update_files.addCopyFileToSource(gen_html, "index.html");
    b.getInstallStep().dependOn(&update_files.step);

    // Explicit `zig build check` step: verifies repo-root index.html matches the audited build byte-for-byte.
    const check_run = b.addRunArtifact(pkg_exe);
    check_run.addArg("--check");
    if (copyright_year) |y| {
        check_run.addArg(b.fmt("--year={s}", .{y}));
    } else {
        check_run.has_side_effects = true;
    }
    check_run.addFileArg(wasm_bin);
    check_run.addFileArg(b.path("template.html"));
    check_run.addFileArg(b.path("index.html"));
    const check_step = b.step("check", "Verify repo-root index.html matches the audited build byte-for-byte");
    check_step.dependOn(&check_run.step);

    // Explicit `zig build audit` step: always prints binary size & ABI breakdown to stdout.
    const audit_run = b.addRunArtifact(pkg_exe);
    audit_run.addArg("--audit-only");
    audit_run.addFileArg(wasm_bin);
    audit_run.has_side_effects = true;
    const audit_step = b.step("audit", "Audit demo.wasm ABI invariants and print size breakdown");
    audit_step.dependOn(&audit_run.step);

    // Opt-in `zig build emit-wasm` step: exports raw demo.wasm into zig-out/demo.wasm for manual inspection.
    const emit_wasm = b.addInstallFile(wasm_bin, "demo.wasm");
    const emit_wasm_step = b.step("emit-wasm", "Export raw demo.wasm into zig-out/demo.wasm for manual inspection");
    emit_wasm_step.dependOn(&emit_wasm.step);

    // ------------------------------------------------------------------------
    // 3. Host test suites (golden bit-exact tests + packager + fuzz targets)
    // ------------------------------------------------------------------------
    const test_step = b.step("test", "Run golden bit-exact engine tests, packager tests, and fuzz smoke tests");
    const run_golden = addGoldenTests(b, host_target, host_optimize);
    test_step.dependOn(&run_golden.step);

    const pkg_tests = b.addTest(.{
        .root_module = b.createModule(.{
            .root_source_file = b.path("tools/package.zig"),
            .target = host_target,
            .optimize = host_optimize,
        }),
    });
    const run_pkg_tests = b.addRunArtifact(pkg_tests);
    test_step.dependOn(&run_pkg_tests.step);

    const run_fuzz_smoke = addFuzzTests(b, host_target, fuzz_optimize, &.{});
    test_step.dependOn(&run_fuzz_smoke.step);

    // Dedicated fuzz step: run with `zig build fuzz [-Dfuzz-filter=...] --fuzz=50000`.
    const fuzz_filters: []const []const u8 = if (fuzz_filter) |f| &.{f} else &.{};
    const run_fuzz = if (fuzz_filter != null)
        addFuzzTests(b, host_target, fuzz_optimize, fuzz_filters)
    else
        run_fuzz_smoke;
    const fuzz_step = b.step("fuzz", "Run coverage-guided fuzz tests (use with --fuzz=50000)");
    fuzz_step.dependOn(&run_fuzz.step);

    // `zig build test-all`: full matrix across Debug, ReleaseSafe, and ReleaseFast + packager + fuzz smoke.
    const test_all_step = b.step("test-all", "Run golden tests in Debug, ReleaseSafe, and ReleaseFast + packager & fuzz smoke tests");
    inline for ([_]std.builtin.Optimize{ .debug, .safe, .fast }) |opt| {
        const run_mode = addGoldenTests(b, host_target, opt);
        test_all_step.dependOn(&run_mode.step);
    }
    test_all_step.dependOn(&run_pkg_tests.step);
    test_all_step.dependOn(&run_fuzz_smoke.step);

    // ------------------------------------------------------------------------
    // 4. Formatting verification (`zig build fmt-check`)
    // ------------------------------------------------------------------------
    const fmt_check = b.addFmt(.{
        .paths = &.{
            b.path("build.zig"),
            b.path("build.zig.zon"),
            b.path("src"),
            b.path("tests"),
            b.path("tools"),
        },
        .check = true,
    });
    const fmt_step = b.step("fmt-check", "Check Zig source formatting across the repository");
    fmt_step.dependOn(&fmt_check.step);
}

fn addGoldenTests(
    b: *std.Build,
    target: std.Build.ResolvedTarget,
    optimize: std.builtin.Optimize,
) *std.Build.Step.Run {
    const pw_mod = b.createModule(.{
        .root_source_file = b.path("src/root.zig"),
        .target = target,
        .optimize = optimize,
    });
    const test_mod = b.createModule(.{
        .root_source_file = b.path("tests/golden_tests.zig"),
        .target = target,
        .optimize = optimize,
        .imports = &.{
            .{ .name = "pw", .module = pw_mod },
        },
    });
    const exe_tests = b.addTest(.{
        .root_module = test_mod,
    });
    return b.addRunArtifact(exe_tests);
}

fn addFuzzTests(
    b: *std.Build,
    target: std.Build.ResolvedTarget,
    optimize: std.builtin.Optimize,
    filters: []const []const u8,
) *std.Build.Step.Run {
    const pw_mod = b.createModule(.{
        .root_source_file = b.path("src/root.zig"),
        .target = target,
        .optimize = optimize,
    });
    const pkg_mod = b.createModule(.{
        .root_source_file = b.path("tools/package.zig"),
        .target = target,
        .optimize = optimize,
    });
    const fuzz_mod = b.createModule(.{
        .root_source_file = b.path("tests/fuzz_tests.zig"),
        .target = target,
        .optimize = optimize,
        .imports = &.{
            .{ .name = "pw", .module = pw_mod },
            .{ .name = "pkg", .module = pkg_mod },
        },
    });
    const fuzz_tests = b.addTest(.{
        .root_module = fuzz_mod,
        .filters = filters,
    });
    return b.addRunArtifact(fuzz_tests);
}
