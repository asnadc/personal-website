# asnadc.com

**Single-file personal landing page and procedural Amiga-inspired demoscene engine** written in freestanding **Zig**, compiled directly to WebAssembly Core 1.0 with zero external dependencies, and live at **[asnadc.com](https://asnadc.com)**.

## Overview

This project replaces heavy frontend toolchains with low-level software rendering and raw web standards. Every part of the codebase — rendering engine, viewport sizing, frame pacing, input physics, Wasm ABI auditing, copyright year resolution, and typed HTML/CSS/Wasm-bridge generation — is written in zero-dependency **Zig** (`wasm32-freestanding` + host `std.Io`). No Emscripten, WASI, Binaryen, shell scripts, or external libraries are used; the build emits a single self-contained `index.html` that works on any static host and offline via `file://`.

## Controls

| Action | Desktop | Mobile | Effect |
| :--- | :--- | :--- | :--- |
| **Steer** | Drag horizontally or hold `ArrowLeft` / `ArrowRight` | Drag horizontally | Shifts laterally and smoothly banks the hover-glider |
| **Boost** | Drag up or hold `ArrowUp` | Drag up | Accelerates up to `1.90×`, pushes craft forward, ignites ion plumes, stretches contrails & star streaks |
| **Brake** | Drag down or hold `ArrowDown` | Drag down | Decelerates down to `0.45×`, eases craft back, dims thrusters, lights wing-edge airbrakes |
| **Release** | Release pointer or keys | Lift finger | Smoothly recenters steering and returns to `1.0×` cruise speed |

## At a Glance

| Component | Details |
| :--- | :--- |
| **Wasm Binary** | `24.702 B` (`24.12 KiB`) — `wasm32-freestanding` Core 1.0 (`mvp` + `nontrapping_fptoint`), `ReleaseSmall`, full LTO, `--gc-sections`, `--strip`, omitted frame pointers |
| **Memory & ABI** | `5` fixed linear memory pages (`320 KiB`), `16 KiB` `--stack-first` stack (`stack_size = 16384`), `.bss` static storage, `0` imports, `6` exact exports (`memory`, `get_fb`, `resize`, `on_ptr`, `on_key`, `tick`) |
| **Graphics** | Adaptive RGBA software framebuffer (`320×180` on 16:9+, aspect-matched ~`57.6k` px on narrow/portrait within a `65,536`-px static buffer), zero-copy blit to opaque Canvas 2D (`{ alpha: false }`, `image-rendering: pixelated`), live `prefers-reduced-motion` pause/resume |
| **Bundle Output** | `39.887 B` (`38.95 KiB`) self-contained repo-root `index.html` (no `zig-out/` duplicates, inline Base64 Wasm immune to missing `.wasm` MIME types, inline SVG favicon, native system fonts) |
| **Dependencies** | None (`build.zig.zon` has `.dependencies = .{}`) |

## Architecture & Verification

* **Freestanding Engine (`src/`):** Zero libc/WASI/dynamic allocation; `comptime` proofs and `bayer_half` LUT; `bitpack struct(u32)` ABGR (`@backingInt`/`@fromBackingInt`); contiguous `.rodata` palettes indexed by `enum(u8)`; zero-spill `inline fn` descriptor forwarding; `comptime`-unrolled 11-layer Painter's Algorithm pipeline (`inline for`); native 1-byte Wasm MVP `@sqrt`/`@floor`/`@abs`; minimal `@trap()` panic handler (`std.debug.FullPanic`).
* **Unified Packaging (`build.zig` + `tools/`):** Compiles `demo.wasm` inside `.zig-cache/`, enforces strict ABI & `--stack-first` invariants (0 imports, 6 exports, 5 memory pages, active-only `Data` segments with `offset >= 16384`, single mutable `Global[0] == 16384`), resolves the copyright year deterministically (`-Dyear=YYYY` → `SOURCE_DATE_EPOCH` → host UTC clock, plus a monotonic `<time id="y">` runtime guard), and streams Base64 directly into `./index.html`.
* **Test & Fuzz Suite (`tests/` + `tools/`):**
  * **Multi-mode matrix (`Debug`, `ReleaseSafe`, `ReleaseFast`):** 25+ `comptime` math/layout proofs, shared Zig SoA reflection float-finiteness audits (`tests/helpers.zig`), 21 layer checkpoints (11 Sunset Coast + 10 Aurora Alpine), 12 full golden frames (including portrait `390×844` and shooting star), and a 150-tick interactive simulation.
  * **Host toolchain unit tests:** Wasm ABI auditor (`tools/package.zig`), typed HTML generator & Base64 round-trip (`tools/page.zig`), and Gregorian copyright year resolution (`tools/year.zig`).
  * **Coverage-guided fuzzing (`std.testing.fuzz` + `std.testing.Smith` in `ReleaseSafe`):** 3 targets covering `resize`, hostile `NaN`/`±Inf` engine input & rendering, and malformed Wasm binaries / page rendering / epoch math.

## Project Structure

```text
.
├── build.zig                # Unified build graph (build, check, audit, emit-wasm, test-all, fuzz, fmt-check)
├── build.zig.zon            # Package manifest (zero external dependencies)
├── src/
│   ├── root.zig             # Pure freestanding engine module root
│   ├── config.zig           # Constants and comptime endianness/layout invariants
│   ├── math.zig             # Comptime/runtime trig, native @sqrt/@floor, hashing, interpolation
│   ├── color.zig            # bitpack struct(u32) ABGR, Bayer + bayer_half, scanlines, RGB types
│   ├── fb.zig               # Decoupled .bss framebuffer, portrait resize & hysteresis, clipping
│   ├── input.zig            # <= 60 Hz pacing, finite-checked pointer drag, keyboard smoothing
│   ├── scene.zig            # Biome cycle weights (Valley -> Coast -> Alpine) and FrameCtx
│   ├── engine.zig           # Engine & OwnedEngine (zero global state, initInPlace)
│   ├── wasm_entry.zig       # 5-export C-ABI Wasm entry, .bss storage, @trap() panic handler
│   └── layers/              # Comptime-unrolled 11-layer pipeline (pipeline, sky, terrain, urban, entities)
├── tests/
│   ├── helpers.zig          # Shared Zig SoA comptime reflection float-finiteness auditor
│   ├── golden_tests.zig     # Comptime proofs, reflection audits, 21+12+150-tick bit-exact suite
│   └── fuzz_tests.zig       # Coverage-guided fuzz targets (resize, engine, wasm/page/year)
├── tools/
│   ├── package.zig          # Wasm Core 1.0 ABI auditor and CLI packager/checker
│   ├── page.zig             # Typed Zig HTML/CSS/Wasm-bridge generator with direct Base64 streaming
│   └── year.zig             # Deterministic copyright year resolution (-Dyear, SOURCE_DATE_EPOCH, UTC)
├── index.html               # Single self-contained build artifact
├── robots.txt               # Crawler rules
├── LICENSE                  # MIT License
└── README.md
```

## Build & Usage

**Requirement:** **Zig** (`0.18.0-dev.2060+`, see `minimum_zig_version` in `build.zig.zon`) — single standalone binary, no other tools required.

| Command | Purpose |
| :--- | :--- |
| `zig build` | Compile `demo.wasm`, audit ABI, and update repo-root `index.html` (no `zig-out/`) |
| `zig build -Dyear=2027` | Reproducible build with explicit copyright year (also honors `SOURCE_DATE_EPOCH`) |
| `zig build check` | Verify repo-root `index.html` matches the audited build byte-for-byte |
| `zig build audit` | Print detailed Wasm ABI & section size breakdown without writing files |
| `zig build test-all` | Run full test matrix (`Debug`, `ReleaseSafe`, `ReleaseFast`, tools, fuzz smoke) |
| `zig build fmt-check` | Verify official Zig formatting across all `.zig` / `.zon` files |
| `zig build fuzz --fuzz=50000` | Run `ReleaseSafe` coverage-guided fuzzing (filter with `-Dfuzz-filter=resize\|engine\|wasm`) |
| `zig build emit-wasm` | Opt-in: export raw `demo.wasm` to `zig-out/demo.wasm` for manual inspection |

**Run:** Open `index.html` directly in any browser (`file://` works out of the box), or serve `index.html`, `robots.txt`, and `LICENSE` from any static web root.

## License

Distributed under the MIT License — see [LICENSE](LICENSE).
