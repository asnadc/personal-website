# asnadc.com

**Single-file personal landing page and procedural Amiga-inspired demoscene engine**, written in freestanding C99, compiled to WebAssembly 1.0 MVP, and live at **[asnadc.com](https://asnadc.com)**.

## Concept

This project rejects bloated frontend toolchains and runtime dependencies in favor of low-level software rendering and raw web standards. The entire visual engine is written in freestanding C99, compiled to a tiny WebAssembly binary, and inlined into a single self-contained `index.html` designed for plain static FTP hosting.

## Technical Stack

* **Engine:** Freestanding C99 (`-ffreestanding -fno-builtin -nostdlib`, zero `libc`/`libm` dependencies)
* **Compilation Target:** WebAssembly 1.0 MVP (`wasm32`, `-mcpu=mvp`) for broad cross-browser compatibility without special HTTP headers (`COOP`/`COEP`)
* **Graphics:** `320×180` RGBA software framebuffer in linear memory, upscaled via Canvas 2D (`image-rendering: pixelated`)
* **Packaging:** Base64-inlined Wasm embedded directly into `index.html` (immune to missing `.wasm` MIME types on minimal FTP hosts; works offline via `file://`)
* **Assets:** URL-encoded inline SVG favicon and native system fonts
* **External Dependencies:** None

## Implementation Details

### Software Rasterizer (`demo.c`)
All visuals are computed per-pixel on the CPU into a static RGBA framebuffer (`uint32_t fb[W * H]`), avoiding GPU driver inconsistencies while maintaining an authentic retro-demoscene aesthetic.
* **Continuous Multi-Biome Journey:** A smooth 45-second loop without hard cuts or harsh flashing, morphing seamlessly across three landscapes:
  * **Twilight Valley:** Amiga metallic Copperbars, 3D starfield, curving perspective road, parallax mountains, procedural pine trees, and gliding birds.
  * **Sunset Coast:** Sliced retro sunset disk, shimmering ocean with sun reflection and shoreline foam on the right, and arched coastal palm trees on the left.
  * **Aurora Alpine:** Flowing Aurora Borealis curtains, snow-capped peaks, frosted pines, and gentle drifting snowfall.
* **Atmosphere & Craft:** Rear third-person hover-glider with banking tilt, ground shadow, twin ion thrusters, and aerodynamic wingtip contrails, paired with two-layer stratified parallax clouds, occasional shooting stars, 4×4 Bayer ordered dithering, and subtle scanlines.
* **Deterministic Math:** Custom O(1) trigonometric approximations and integer hashing with no external math library.

### Micro-Loader & Runtime (`template.html`)
JavaScript is strictly limited to a minimal static display driver that maps the Wasm linear memory to an `ImageData` buffer.
* **Early Bailout:** Bot detection (`navigator.userAgent`), `prefers-reduced-motion`, and `WebAssembly` support are checked *before* decoding or instantiating the binary.
* **Graceful Fallback:** Crawlers, reduced-motion users, and no-JS environments receive an instant static CSS gradient background and fully readable HTML with zero layout shift.
* **Resource Management:** Pauses `requestAnimationFrame` on `visibilitychange` and clamps frame delta-time (`dt <= 0.1s`) so switching tabs never causes animation jumps or background CPU usage.

## Project Structure

```text
.
├── demo.c          # Freestanding C99 procedural demoscene engine
├── template.html   # Page markup, CSS, and static Wasm display driver
├── build.sh        # Compiles demo.c -> demo.wasm and embeds it into index.html
├── index.html      # Self-contained build artifact (ready for FTP upload)
├── robots.txt      # Crawler rules
├── LICENSE         # MIT License
└── README.md
```

## Build & Usage

### Requirements
* A Linux / POSIX environment with `clang`, `lld`, `base64`, and `sed` installed.

### Build
```bash
chmod +x build.sh
./build.sh
```

### Deploy / Run
* **Local:** Open `index.html` directly in any browser (`file://` works out of the box).
* **FTP Hosting:** Upload `index.html`, `robots.txt`, and `LICENSE` to your web root. That's it.

## License

Distributed under the MIT License, see [LICENSE](LICENSE) for more information.