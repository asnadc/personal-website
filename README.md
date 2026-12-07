# asnadc.com

**Single-file personal landing page and procedural Amiga-inspired demoscene engine**, written in freestanding C99, compiled to WebAssembly, and live at **[asnadc.com](https://asnadc.com)**.

## Concept

This project rejects bloated frontend toolchains and runtime dependencies in favor of low-level software rendering and raw web standards. The entire visual engine, viewport sizing, frame pacing, and input physics are written in freestanding C99, compiled to a minimal WebAssembly binary, and inlined into a single self-contained `index.html` designed for plain static hosting.

## Controls

| Action | Desktop (Mouse / Keyboard) | Mobile (Touch) | Effect on Hover-Glider |
| :--- | :--- | :--- | :--- |
| **Steer Left / Right** | Click & drag horizontally, or hold `ArrowLeft` / `ArrowRight` | Drag horizontally | Shifts lateral position and banks the wings smoothly into the turn |
| **Accelerate (Boost)** | Click & drag up, or hold `ArrowUp` | Drag up | Increases travel speed up to `1.90×`, pushes the craft slightly forward, ignites tapered ion afterburner plumes, and lengthens contrails & starfield streaks |
| **Decelerate (Brake)** | Click & drag down, or hold `ArrowDown` | Drag down | Slows travel speed down to `0.45×`, eases the craft back, dims thrusters, and lights subtle wing-edge airbrake accents |
| **Release** | Release pointer or keys | Lift finger | Smoothly recenters steering and returns throttle to `1.0×` cruise speed |

## Technical Stack

* **Engine:** Freestanding C99 (`-std=c99 -ffreestanding -fno-builtin -nostdlib`, zero `libc`/`libm` dependencies)
* **Compilation Target:** WebAssembly (`wasm32`, `-mcpu=mvp -mnontrapping-fptoint`), size-optimized with `-Oz`, LTO (`--lto-O2`), `--gc-sections`, a bounded stack placed before static data (`--stack-first`, `stack-size=16384`), and optional `wasm-opt` (`--mvp-features --enable-nontrapping-float-to-int --converge`) post-processing
* **Graphics:** Adaptive RGBA software framebuffer in static linear memory (`320×180` on widescreen 16:9+, dynamically matched to the viewport aspect ratio near a `57.6k`-pixel budget on narrower/portrait screens within a `65,536`-pixel static buffer), blitted to an opaque Canvas 2D (`{ alpha: false }`, `image-rendering: pixelated`)
* **Packaging:** Portable Base64-inlined Wasm assembled, stream-injected, validated, and atomically written into a self-contained `index.html` via `awk` with trimmed indentation (immune to missing `.wasm` MIME types on minimal static hosts; works offline via `file://`)
* **Assets:** URL-encoded inline SVG favicon and native system fonts
* **External Dependencies:** None

## Project Structure

```text
.
├── demo.c          # Freestanding C99 procedural engine, sizing, pacing, and input physics
├── template.html   # Page markup, CSS, and minimal Wasm DOM bridge
├── build.sh        # Compiles demo.c -> demo.wasm and embeds it into index.html
├── index.html      # Self-contained build artifact
├── robots.txt      # Crawler rules
├── LICENSE         # MIT License
└── README.md
```

## Build & Usage

### Requirements
* A Linux / Unix environment with `bash`, `clang` (with `wasm32` target support), `lld`, `base64`, and `awk` installed.
* Optional: `wasm-opt` (Binaryen) for additional WebAssembly size reduction.

### Build
```bash
chmod +x build.sh
./build.sh
```

### Run
Open `index.html` directly in any browser (`file://` works out of the box), or serve `index.html`, `robots.txt`, and `LICENSE` from any static web root.

## License

Distributed under the MIT License, see [LICENSE](LICENSE) for more information.
