# asnadc.com

**Single-file personal landing page and procedural Amiga-inspired demoscene engine**, written in freestanding `#![no_std]` Rust, compiled to WebAssembly with zero dependencies, and live at **[asnadc.com](https://asnadc.com)**.

## Concept

This project rejects bloated frontend toolchains and runtime dependencies in favor of low-level software rendering and raw web standards. The entire visual engine, viewport sizing, frame pacing, and input physics are written in zero-dependency `#![no_std]` Rust (Edition 2024), compiled directly to WebAssembly Core 1.0 without `wasm-bindgen` or external crates, and inlined into a single self-contained `index.html` designed for plain static hosting.

## Controls

| Action | Desktop (Mouse / Keyboard) | Mobile (Touch) | Effect on Hover-Glider |
| :--- | :--- | :--- | :--- |
| **Steer Left / Right** | Click & drag horizontally, or hold `ArrowLeft` / `ArrowRight` | Drag horizontally | Shifts lateral position and banks the wings smoothly into the turn |
| **Accelerate (Boost)** | Click & drag up, or hold `ArrowUp` | Drag up | Increases travel speed up to `1.90×`, pushes the craft slightly forward, ignites tapered ion afterburner plumes, and lengthens contrails & starfield streaks |
| **Decelerate (Brake)** | Click & drag down, or hold `ArrowDown` | Drag down | Slows travel speed down to `0.45×`, eases the craft back, dims thrusters, and lights subtle wing-edge airbrake accents |
| **Release** | Release pointer or keys | Lift finger | Smoothly recenters steering and returns throttle to `1.0×` cruise speed |

## Technical Stack

* **Engine:** Freestanding `#![no_std]` Rust (Edition 2024, zero crates, zero `libm`, zero `wasm-bindgen`, panic-free release paths with zero `unreachable` traps or formatting strings in the compiled binary)
* **Compilation Target:** WebAssembly Core 1.0 (`wasm32v1-none` with `+nontrapping-fptoint`), size-optimized with `opt-level = "z"`, fat LTO, single codegen unit, `panic = "abort"`, `--gc-sections`, `--strip-all`, a bounded 16 KB stack placed before static data (`--stack-first`, `-zstack-size=16384`), BSS-placed static framebuffer, compact `u8` `.rodata` palettes, and optional `wasm-opt` (`--mvp-features --enable-nontrapping-float-to-int --converge`) post-processing
* **Graphics:** Adaptive RGBA software framebuffer in static linear memory (`320×180` on widescreen 16:9+, dynamically matched to the viewport aspect ratio near a `57.6k`-pixel budget on narrower/portrait screens within a `65,536`-pixel static buffer), blitted zero-copy to an opaque Canvas 2D (`{ alpha: false }`, `image-rendering: pixelated`)
* **Verification:** Host test suite (`cargo test`) covering math primitives, viewport resize/hysteresis, input physics, and bit-exact golden-frame hashes across all biomes and control states
* **Packaging:** Portable Base64-inlined Wasm assembled, stream-injected, validated, and atomically written into a self-contained `index.html` via `awk` with trimmed indentation (immune to missing `.wasm` MIME types on minimal static hosts; works offline via `file://`)
* **Assets:** URL-encoded inline SVG favicon and native system fonts
* **External Dependencies:** None

## Project Structure

```text
.
├── Cargo.toml           # Crate manifest, release size profile, and lints
├── Cargo.lock           # Reproducible build lockfile (zero external dependencies)
├── .cargo/config.toml   # wasm32v1-none target features and linker flags
├── src/
│   ├── lib.rs           # C-ABI Wasm exports, BSS engine state, and panic handler
│   ├── math.rs          # Freestanding trigonometry, sqrt, hashing, and interpolation
│   ├── color.rs         # ABGR packing, 4x4 Bayer dithering, scanlines, and blending
│   ├── fb.rs            # Static framebuffer, portrait scaling, and clipping primitives
│   ├── input.rs         # Frame pacing, pointer drag, and keyboard smoothing physics
│   ├── scene.rs         # Biome cycle weights and immutable per-frame render context
│   └── layers/
│       ├── mod.rs       # 11-layer Painter's Algorithm pipeline and golden-frame tests
│       ├── sky.rs       # Sky gradient, copperbars, stars, aurora, sun, and clouds
│       ├── terrain.rs   # Parallax mountains and perspective street/ocean ground
│       ├── urban.rs     # Multi-tier kitbashed urban blocks, domes, crowns, skybridges
│       └── entities.rs  # Articulated bird flock, alpine snow, and hover-glider
├── template.html        # Page markup, CSS, and minimal Wasm DOM bridge
├── build.sh             # Builds wasm32v1-none -> demo.wasm and embeds into index.html
├── index.html           # Self-contained build artifact
├── robots.txt           # Crawler rules
├── LICENSE              # MIT License
└── README.md
```

## Build & Usage

### Requirements

* Rust `1.100+` with the `wasm32v1-none` target (`rustup target add wasm32v1-none`)
* A Linux / Unix environment with `bash`, `base64`, and `awk`
* Optional: `wasm-opt` (Binaryen) for additional WebAssembly size reduction

### Test & Build

```bash
cargo test
cargo clippy --all-targets -- -D warnings
cargo clippy --target wasm32v1-none -- -D warnings
chmod +x build.sh
./build.sh
```

### Run

Open `index.html` directly in any browser (`file://` works out of the box), or serve `index.html`, `robots.txt`, and `LICENSE` from any static web root.

## License

Distributed under the MIT License, see [LICENSE](LICENSE) for more information.