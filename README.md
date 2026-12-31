# asnadc.com

**Single-file personal landing page and procedural Amiga-inspired demoscene engine**, written in freestanding **Zig**, compiled directly to WebAssembly Core 1.0 with zero external dependencies, and live at **[asnadc.com](https://asnadc.com)**.

## Concept

This project rejects bloated frontend toolchains and runtime dependencies in favor of low-level software rendering and raw web standards. The entire visual engine, viewport sizing, frame pacing, input physics, Wasm ABI verification, and HTML packaging are written in zero-dependency **Zig** (`wasm32-freestanding` for the engine, native `std.Io` for the host packager), compiled directly to WebAssembly Core 1.0 without Emscripten, WASI, Binaryen, shell scripts, or external libraries, and inlined into a single self-contained `index.html` designed for plain static hosting.

## Controls

| Action | Desktop (Mouse / Keyboard) | Mobile (Touch) | Effect on Hover-Glider |
| :--- | :--- | :--- | :--- |
| **Steer Left / Right** | Click & drag horizontally, or hold `ArrowLeft` / `ArrowRight` | Drag horizontally | Shifts lateral position and banks the wings smoothly into the turn |
| **Accelerate (Boost)** | Click & drag up, or hold `ArrowUp` | Drag up | Increases travel speed up to `1.90×`, pushes the craft slightly forward, ignites tapered ion afterburner plumes, and lengthens contrails & starfield streaks |
| **Decelerate (Brake)** | Click & drag down, or hold `ArrowDown` | Drag down | Slows travel speed down to `0.45×`, eases the craft back, dims thrusters, and lights subtle wing-edge airbrake accents |
| **Release** | Release pointer or keys | Lift finger | Smoothly recenters steering and returns throttle to `1.0×` cruise speed |

## Technical Stack

* **Engine:** Freestanding **Zig** (zero external dependencies, zero libc/WASI runtime in the Wasm binary, zero dynamic allocation) leveraging `comptime` proofs and `comptime`-derived tables (`bayer_half`), `bitpack struct(u32)` ABGR packing with `@backingInt`/`@fromBackingInt`, contiguous `.rodata` palettes indexed by `enum(u8)`, zero-spill `inline fn` descriptor forwarding, `comptime`-unrolled 11-layer pipeline (`inline for`), native 1-byte Wasm MVP `@sqrt`/`@floor`/`@abs`, and a minimal `@trap()` panic handler (`std.debug.FullPanic`)
* **Compilation Target:** WebAssembly Core 1.0 (`wasm32-freestanding`, `mvp` + `nontrapping_fptoint`), size-optimized in `ReleaseSmall` with full LTO, `--gc-sections`, `--strip`, omitted frame pointers, a bounded 16 KiB `--stack-first` stack (`stack_size = 16384`), and decoupled `.bss` static storage (`24.702 B` / `24.12 KiB` Wasm binary, `5` fixed linear memory pages = `320 KiB`, `0` imports, `6` exact exports)
* **Graphics:** Adaptive RGBA software framebuffer in static linear memory (`320×180` on widescreen 16:9+, dynamically matched to the viewport aspect ratio near a `57.6k`-pixel budget on narrower/portrait screens within a `65,536`-pixel static buffer), blitted zero-copy to an opaque Canvas 2D (`{ alpha: false }`, `image-rendering: pixelated`)
* **Verification:** Native Zig test and fuzzing suite (`zig build test-all`, `zig build fuzz`, `zig build fmt-check`) running across `Debug`, `ReleaseSafe`, and `ReleaseFast`:
  * 25+ `comptime` bit-exact mathematical & layout proofs and Zig SoA reflection audits (`@typeInfo(T).@"struct".field_names`, `.field_types`, `Enum.field_names`)
  * 21 layer-by-layer checkpoints (11 Sunset Coast + 10 Aurora Alpine), 12 full golden frames (including portrait `390×844` and shooting star), and a 150-tick interactive simulation
  * Unit tests for the Wasm ABI auditor and HTML packager (`tools/package.zig`)
  * 3 native coverage-guided fuzz targets (`std.testing.fuzz` + `std.testing.Smith`) in `ReleaseSafe` covering `resize`, hostile `NaN`/`±Inf` input & rendering finiteness, and malformed binary/HTML streams
* **Packaging:** Self-contained Zig build pipeline (`build.zig` + `tools/package.zig`) that compiles `demo.wasm`, audits all binary ABI & `--stack-first` invariants (0 imports, 6 exact exports, 5 linear memory pages, `Global[0] == 16384`, `min_data_offset >= 16384`), Base64-encodes the verified module, and injects it into `template.html` to produce a single `39.601 B` (`38.67 KiB`) `index.html` (works offline via `file://`, immune to missing `.wasm` MIME types)
* **Assets:** URL-encoded inline SVG favicon and native system fonts
* **External Dependencies:** None (`build.zig.zon` has `.dependencies = .{}`)

## Project Structure

```text
.
├── build.zig                # Unified Zig build graph (wasm, audit, update, test, test-all, fuzz, fmt-check)
├── build.zig.zon            # Package manifest (zero external dependencies)
├── src/
│   ├── root.zig             # Pure freestanding engine module root
│   ├── config.zig           # World constants and comptime endianness/layout invariants
│   ├── math.zig             # Comptime/runtime trigonometry, native @sqrt/@floor, hashing, interpolation
│   ├── color.zig            # bitpack struct(u32) ABGR, Bayer + comptime bayer_half, scanlines, RGB types
│   ├── fb.zig               # Decoupled .bss framebuffer, portrait resize & hysteresis, clipping
│   ├── input.zig            # Frame pacing (<= 60 Hz), finite-checked pointer drag, keyboard smoothing
│   ├── scene.zig            # Biome cycle weights (Valley -> Coast -> Alpine) and FrameCtx
│   ├── engine.zig           # Engine & OwnedEngine (zero global state, initInPlace)
│   ├── wasm_entry.zig       # 5-export C-ABI Wasm entry point, .bss storage, minimal @trap() panic
│   └── layers/
│       ├── pipeline.zig     # Comptime-unrolled 11-layer Painter's Algorithm pipeline
│       ├── sky.zig          # Sky gradient, copperbars, stars, aurora, sunset sun, and clouds
│       ├── terrain.zig      # Parallax mountains and perspective street/ocean ground
│       ├── urban.zig        # Multi-tier kitbashed urban blocks, domes, crowns, skybridges
│       └── entities.zig     # Articulated bird flock, alpine snow, and hover-glider
├── tests/
│   ├── golden_tests.zig     # Comptime proofs, SoA reflection audits, 21+12+150-tick bit-exact tests
│   └── fuzz_tests.zig       # Native coverage-guided fuzz targets (resize, input/render, ABI/HTML parser)
├── tools/
│   └── package.zig          # Zero-dependency Wasm Core 1.0 ABI auditor & Base64 HTML packager
├── template.html            # Page markup, CSS, and minimal Wasm DOM bridge
├── index.html               # Self-contained build artifact
├── robots.txt               # Crawler rules
├── LICENSE                  # MIT License
└── README.md
```

## Build & Usage

### Requirements

* **Zig** (`0.18.0-dev.2060+`, see `minimum_zig_version` in `build.zig.zon`) — single standalone binary, no other tools or dependencies required

### Test, Fuzz & Build

```bash
# Run full test matrix (Debug + ReleaseSafe + ReleaseFast golden tests, packager tests, fuzz smoke)
zig build test-all

# Verify official Zig formatting
zig build fmt-check

# Run coverage-guided fuzzing in ReleaseSafe (optionally filter by resize, engine, or wasm)
zig build fuzz --fuzz=50000
zig build fuzz -Dfuzz-filter=engine --fuzz=50000
zig build fuzz -Dfuzz-filter=wasm --fuzz=50000

# Build zig-out/demo.wasm + zig-out/index.html and print the ABI audit report
zig build
zig build audit

# Build, audit, and update repo-root index.html
zig build update
```

### Run

Open `index.html` directly in any browser (`file://` works out of the box), or serve `index.html`, `robots.txt`, and `LICENSE` from any static web root.

## License

Distributed under the MIT License, see [LICENSE](LICENSE) for more information.