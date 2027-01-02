# asnadc.com

**Single-file personal landing page and procedural Amiga-inspired demoscene engine** written in freestanding **Zig**, compiled directly to WebAssembly Core 1.0 with zero external dependencies, and live at **[asnadc.com](https://asnadc.com)**.

## Overview

This project replaces heavy frontend toolchains with low-level software rendering and raw web standards. Every part of the codebase — rendering engine, viewport sizing, frame pacing, input physics, Wasm ABI auditing, and typed HTML/CSS/Wasm-bridge generation — is written in zero-dependency **Zig** (`wasm32-freestanding` + host `std.Io`). No Emscripten, WASI, Binaryen, shell scripts, or external libraries are used; the build emits a single self-contained `index.html` that works on any static host and offline via `file://`.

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
| **Wasm Binary** | `wasm32-freestanding` Core 1.0 (`mvp` + `nontrapping_fptoint`), `ReleaseSmall`, full LTO, `--gc-sections`, `--strip`, omitted frame pointers (inspect live breakdown via `zig build audit`) |
| **Memory & ABI** | Fixed linear memory (`5` Wasm pages), bounded `--stack-first` stack, `.bss` static storage, `0` imports, `6` exact exports (`memory`, `get_fb`, `resize`, `on_ptr`, `on_key`, `tick`) |
| **Graphics** | Adaptive RGBA software framebuffer (`320×180` on 16:9+, aspect-matched ~`57.6k` px on narrow/portrait within a `65,536`-px static buffer), zero-copy blit to opaque Canvas 2D (`{ alpha: false }`, `image-rendering: pixelated`), lazy `prefers-reduced-motion` boot and live pause/resume |
| **Bundle Output** | Single self-contained repo-root `index.html` (no `zig-out/` duplicates, inline Base64 Wasm immune to missing `.wasm` MIME types, inline SVG favicon, native system fonts) |
| **Dependencies** | None (`build.zig.zon` has `.dependencies = .{}`) |

## Architecture & Verification

* **Freestanding Engine (`src/`):** Zero libc/WASI/dynamic allocation; `comptime` proofs and `bayer_half` LUT; `bitpack struct(u32)` ABGR (`@backingInt`/`@fromBackingInt`); contiguous `.rodata` palettes indexed by `enum(u8)`; zero-spill `inline fn` descriptor forwarding; `comptime`-unrolled 11-layer Painter's Algorithm pipeline (`inline for`); native Wasm MVP `@sqrt`/`@floor`/`@abs`; minimal `@trap()` panic handler (`std.debug.FullPanic`).
* **Unified Packaging (`build.zig` + `tools/`):** Compiles `demo.wasm` inside `.zig-cache/`, enforces strict ABI & `--stack-first` invariants (0 imports, 6 exports, fixed memory page count, single stack-pointer global, validated `Function` section, active-only `Data` segments placed above the stack pointer), extracts the fallback copyright year from `LICENSE` at `comptime` (paired with a live `<time id="y">` runtime update and zero hardcoded years in the HTML markup), and streams Base64 directly into `./index.html`.
* **Test & Fuzz Suite (`tests/` + `tools/`):**
  * **Multi-mode matrix (`Debug`, `ReleaseSafe`, `ReleaseFast`):** `comptime` math/layout proofs, float-boundary unit tests, shared Zig SoA reflection float-finiteness audits (`tests/helpers.zig`), layer-by-layer checkpoints (Sunset Coast and Aurora Alpine), full golden frames (including portrait `390×844` and shooting star), and a 150-tick interactive simulation.
  * **Host toolchain unit tests:** Wasm ABI auditor (`tools/package.zig`) and typed HTML generator, `LICENSE` year extraction, & Base64 round-trip (`tools/page.zig`).
  * **Coverage-guided fuzzing (`std.testing.fuzz` + `std.testing.Smith` in `ReleaseSafe`):** 3 targets covering `resize`, hostile `NaN`/`±Inf` engine input & rendering, and malformed Wasm binaries / page rendering.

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
│   ├── golden_tests.zig     # Comptime proofs, unit tests, reflection audits, and bit-exact golden suite
│   └── fuzz_tests.zig       # Coverage-guided fuzz targets (resize, engine, wasm/page)
├── tools/
│   ├── package.zig          # Wasm Core 1.0 ABI auditor and CLI packager/checker
│   └── page.zig             # Typed Zig HTML/CSS/Wasm-bridge generator with comptime LICENSE fallback & Base64 streaming
├── index.html               # Single self-contained build artifact
├── robots.txt               # Crawler rules
├── LICENSE                  # MIT License
└── README.md
```

## Build & Usage

**Requirement:** **Zig** (see `minimum_zig_version` in `build.zig.zon`) — single standalone binary, no other tools required.

| Command | Purpose |
| :--- | :--- |
| `zig build` | Compile `demo.wasm`, audit ABI, and update repo-root `index.html` (no `zig-out/`) |
| `zig build check` | Verify repo-root `index.html` matches the audited build byte-for-byte |
| `zig build audit` | Print detailed Wasm ABI & section size breakdown without writing files |
| `zig build test-all` | Run full test matrix (`Debug`, `ReleaseSafe`, `ReleaseFast`, tools, fuzz smoke) |
| `zig build fmt-check` | Verify official Zig formatting across all `.zig` / `.zon` files |
| `zig build fuzz --fuzz=50000` | Run `ReleaseSafe` coverage-guided fuzzing (filter with `-Dfuzz-filter=resize\|engine\|wasm`) |
| `zig build emit-wasm` | Opt-in: export raw `demo.wasm` to `zig-out/demo.wasm` for manual inspection |

**Run:** Open `index.html` directly in any browser (`file://` works out of the box), or serve `index.html`, `robots.txt`, and `LICENSE` from any static web root.

## License

Distributed under the MIT License — see [LICENSE](LICENSE).
