# asnadc.com

**Single-file personal landing page and procedural Amiga-inspired demoscene engine**, written in freestanding C99, compiled to WebAssembly 1.0 MVP, and live at **[asnadc.com](https://asnadc.com)**.

## Concept

This project rejects bloated frontend toolchains and runtime dependencies in favor of low-level software rendering and raw web standards. The entire visual engine, viewport sizing, and input physics are written in freestanding C99, compiled to a minimal WebAssembly binary, and inlined into a single self-contained `index.html` designed for plain static hosting.

## Technical Stack

* **Engine:** Freestanding C99 (`-std=c99 -ffreestanding -fno-builtin -nostdlib`, zero `libc`/`libm` dependencies)
* **Compilation Target:** WebAssembly 1.0 MVP (`wasm32`, `-mcpu=mvp`), size-optimized with `-Oz`, LTO, `--gc-sections`, and optional `wasm-opt` (`--mvp-features`) post-processing
* **Graphics:** Adaptive RGBA software framebuffer in static linear memory (`320×180` on widescreen 16:9+, dynamically matched to the viewport aspect ratio on narrower/portrait screens), upscaled via Canvas 2D (`image-rendering: pixelated`)
* **Packaging:** Portable single-line Base64-inlined Wasm stream-injected and validated into a self-contained `index.html` via `awk` with trimmed indentation (immune to missing `.wasm` MIME types on minimal static hosts; works offline via `file://`)
* **Assets:** URL-encoded inline SVG favicon and native system fonts
* **External Dependencies:** None

## Implementation Details

### Software Rasterizer & Simulation (`demo.c`)
All visuals, viewport sizing, timing, and steering physics are computed in C into a static RGBA framebuffer (`uint32_t fb[MAX_PIXELS]`) through a modular per-frame pipeline (`FrameCtx`), avoiding GPU driver inconsistencies while maintaining an authentic retro-demoscene aesthetic.
* **Continuous Multi-Biome Journey:** A smooth 45-second loop without hard cuts or harsh flashing, morphing seamlessly across three landscapes:
  * **Twilight Valley:** Amiga metallic Copperbars, 3D starfield, curving perspective highway, parallax mountains, gliding birds, and a multi-tier cityscape on a synchronized street grid.
  * **Sunset Coast:** Multi-stop retro sunset disk with scan-slices and horizon glare, warm-accented terraced buildings and avenues on the left, and shimmering ocean with sun reflection and shoreline foam on the right.
  * **Aurora Alpine:** Flowing Aurora Borealis curtains, snow-capped peaks, frosted research towers and A-frame complexes linked by enclosed skybridges over service tracks, and gentle drifting snowfall.
* **Procedural Multi-Tier Urbanism & Street Grid:** Roadside structures span three lateral depth tiers rendered outer-to-inner for natural occlusion without a Z-buffer, grouped into biome-locked districts (Downtown, Civic Campus, Industrial). Parametric kitbashing combines tapered two-face 3D prisms, geodesic domes, elevated skybridges, rooftop crowns (spires, twin masts, helipad decks), local-space facade styles, and contact shadows, all aligned to parallel avenues and district cross-streets in the ground pass.
* **Atmosphere & Craft:** Rear third-person hover-glider with banking tilt, ground shadow, twin ion thrusters, and aerodynamic wingtip contrails, paired with two-layer stratified parallax clouds, occasional shooting stars, 4×4 Bayer ordered dithering, and subtle scanlines.
* **Adaptive Aspect Framing:** Renders at `320×180` on 16:9+ widescreen displays and dynamically adapts the logical framebuffer dimensions on narrower or portrait viewports with isotropic perspective scaling, preserving natural road, building, horizon, and hover-glider proportions without cropping or distortion.
* **Interactive Physics:** Handles relative horizontal drag steering (mouse click-and-drag on desktop or touch drag on mobile) and gradual `ArrowLeft`/`ArrowRight` keyboard steering directly in WebAssembly, automatically recentering on release.
* **Deterministic Math & CPU Efficiency:** Custom O(1) trigonometric approximations, freestanding square root, and integer hashing with no external math library, paired with hoisted loop invariants, bounded vertical spans, and overdraw-free mountain rendering.

### Thin DOM Bridge (`template.html`)
JavaScript is kept to the strict browser-API minimum: decoding the Wasm module, mapping linear memory to an `ImageData` buffer, forwarding raw DOM events, and driving `requestAnimationFrame`.
* **Early Bailout:** Bot detection (`navigator.userAgent`), `prefers-reduced-motion`, and `WebAssembly` support are checked *before* decoding or instantiating the binary.
* **Graceful Fallback:** Crawlers, reduced-motion users, no-JS environments, and failed Wasm/Canvas initializations silently fall back to an instant static CSS gradient background and fully readable HTML with zero layout shift.
* **Resource Management:** Deterministic `start`/`stop` lifecycle tied to `visibilitychange` prevents duplicate animation loops and background CPU usage, while frame delta-time clamping (`dt <= 0.1s` in C) avoids animation jumps after switching tabs.
* **Accessibility & Semantics:** Decorative canvas, overlay, and separators are hidden from assistive technologies (`aria-hidden="true"`), links provide high-contrast `:focus-visible` keyboard outlines, and official profile links carry `rel="me"`.

## Project Structure

```text
.
├── demo.c          # Freestanding C99 procedural engine, sizing, and input physics
├── template.html   # Page markup, CSS, and minimal Wasm DOM bridge
├── build.sh        # Compiles demo.c -> demo.wasm and embeds it into index.html
├── index.html      # Self-contained build artifact
├── robots.txt      # Crawler rules
├── LICENSE         # MIT License
└── README.md
```

## Build & Usage

### Requirements
* A Linux / Unix environment with `clang` (with `wasm32` target support), `lld`, `base64`, and `awk` installed.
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