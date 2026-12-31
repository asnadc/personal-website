# asnadc.com

**Single-file personal landing page and procedural Amiga-inspired demoscene engine**, written in freestanding **C++26**, compiled directly to WebAssembly Core 1.0 with zero dependencies, and live at **[asnadc.com](https://asnadc.com)**.

## Concept

This project rejects bloated frontend toolchains and runtime dependencies in favor of low-level software rendering and raw web standards. The entire visual engine, viewport sizing, frame pacing, and input physics are written in zero-dependency freestanding **C++26** (`-ffreestanding -fno-exceptions -fno-rtti -nostdlib`), compiled directly to WebAssembly Core 1.0 without Emscripten, WASI, or external libraries, and inlined into a single self-contained `index.html` designed for plain static hosting.

## Controls

| Action | Desktop (Mouse / Keyboard) | Mobile (Touch) | Effect on Hover-Glider |
| :--- | :--- | :--- | :--- |
| **Steer Left / Right** | Click & drag horizontally, or hold `ArrowLeft` / `ArrowRight` | Drag horizontally | Shifts lateral position and banks the wings smoothly into the turn |
| **Accelerate (Boost)** | Click & drag up, or hold `ArrowUp` | Drag up | Increases travel speed up to `1.90×`, pushes the craft slightly forward, ignites tapered ion afterburner plumes, and lengthens contrails & starfield streaks |
| **Decelerate (Brake)** | Click & drag down, or hold `ArrowDown` | Drag down | Slows travel speed down to `0.45×`, eases the craft back, dims thrusters, and lights subtle wing-edge airbrake accents |
| **Release** | Release pointer or keys | Lift finger | Smoothly recenters steering and returns throttle to `1.0×` cruise speed |

## Technical Stack

* **Engine:** Freestanding **C++26** (zero external libraries, zero STL/libc runtime in the Wasm binary, zero dynamic allocation) leveraging `constinit` valid-from-birth state, `constexpr` math with `if consteval` + native `f32.sqrt`, multidimensional `operator[y, x]` framebuffer indexing, zero-spill designated-initializer descriptors, C++26 Contracts (`P2900`), and C++26 deleted-with-reason APIs (`P2573R2`)
* **Compilation Target:** WebAssembly Core 1.0 (`wasm32` `-mcpu=mvp -mnontrapping-fptoint`), size-optimized with Clang `-Oz -flto -fno-math-errno -fvisibility=hidden`, `--gc-sections`, `--lto-O2`, `--strip-all`, a bounded 16 KB stack placed before static data (`--stack-first`, `-z stack-size=16384`), `.bss`-placed static framebuffer and simulation state, compact `uint8_t` `.rodata` palettes, and optional `wasm-opt` (`--mvp-features --enable-nontrapping-float-to-int --converge`) post-processing
* **Graphics:** Adaptive RGBA software framebuffer in static linear memory (`320×180` on widescreen 16:9+, dynamically matched to the viewport aspect ratio near a `57.6k`-pixel budget on narrower/portrait screens within a `65,536`-pixel static buffer), blitted zero-copy to an opaque Canvas 2D (`{ alpha: false }`, `image-rendering: pixelated`)
* **Verification:** Dual-compiler host test suite (`./test.sh`) running under GCC 16 (`-std=c++26 -freflection -fcontracts`, STL hardening `_GLIBCXX_ASSERTIONS`, Static Reflection `P2996` enum/field audits, Saturation Arithmetic `P4052R0` cross-checks, ASan + UBSan) and Clang 23 (`-std=c++26`, ASan + UBSan), verifying compile-time `static_assert` proofs, 21 layer-by-layer checkpoints, 12 bit-exact golden frames, and a 150-tick interactive simulation
* **Packaging:** Portable Base64-inlined Wasm verified by an automated pure-POSIX binary ABI audit (`od` + `awk`), stream-injected, validated, and atomically written into a self-contained `index.html` via `awk` with trimmed indentation (immune to missing `.wasm` MIME types on minimal static hosts; works offline via `file://`)
* **Assets:** URL-encoded inline SVG favicon and native system fonts
* **External Dependencies:** None

## Project Structure

```text
.
├── src/
│   ├── config.hpp           # Freestanding constants, C++26 feature bridges, endianness static_asserts
│   ├── math.hpp             # Constexpr trigonometry, if consteval sqrt_f, hashing, interpolation
│   ├── color.hpp            # ABGR packing, single 4x4 Bayer table, scanlines, Rgb/ColorF value types
│   ├── fb.hpp               # Decoupled .bss framebuffer, [y, x] indexing, portrait resize & clipping
│   ├── input.hpp            # Frame pacing, finite-checked pointer drag, keyboard smoothing physics
│   ├── scene.hpp            # Biome cycle weights and immutable constexpr FrameCtx
│   ├── engine.hpp           # Engine & OwnedEngine wrappers (zero global state)
│   ├── wasm_entry.cpp       # 5-export C-ABI Wasm entry point and freestanding memory primitives
│   └── layers/
│       ├── pipeline.hpp     # 11-layer Painter's Algorithm pipeline
│       ├── sky.hpp          # Sky gradient, copperbars, stars, aurora, sun, and clouds
│       ├── terrain.hpp      # Parallax mountains and perspective street/ocean ground
│       ├── urban.hpp        # Multi-tier kitbashed urban blocks, domes, crowns, skybridges
│       └── entities.hpp     # Articulated bird flock, alpine snow, and hover-glider
├── tests/
│   └── golden_tests.cpp     # Compile-time proofs, Reflection/Contracts checks, 21+12+150-tick bit-exact tests
├── template.html            # Page markup, CSS, and minimal Wasm DOM bridge
├── build.sh                 # Builds C++26 -> demo.wasm, audits ABI (POSIX od/awk), and embeds into index.html
├── test.sh                  # Runs GCC 16 + Clang 23 C++26 host & freestanding verification suites
├── index.html               # Self-contained build artifact
├── robots.txt               # Crawler rules
├── LICENSE                  # MIT License
└── README.md
```

## Build & Usage

### Requirements

* `clang++` (Clang 23+ with `wasm32` backend) and `wasm-ld` (LLD) to build `demo.wasm`
* `g++` (GCC 16+) recommended for full C++26 Static Reflection (`-freflection`) and Contracts (`-fcontracts`) host tests
* A Linux / Unix environment with standard POSIX utilities (`bash`, `od`, `base64`, `awk`)
* Optional: `wasm-opt` (Binaryen) for additional WebAssembly size reduction

### Test & Build

```bash
chmod +x test.sh build.sh
./test.sh
./build.sh
```

### Run

Open `index.html` directly in any browser (`file://` works out of the box), or serve `index.html`, `robots.txt`, and `LICENSE` from any static web root.

## License

Distributed under the MIT License, see [LICENSE](LICENSE) for more information.