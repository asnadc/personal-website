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

## Implementation Details

### Software Rasterizer & Simulation (`demo.c`)
All visuals, viewport sizing, frame pacing, timing, and steering physics are computed in C into a static RGBA framebuffer (`uint32_t fb[MAX_PIXELS]`) through a modular per-frame pipeline (`FrameCtx`), avoiding GPU driver inconsistencies while maintaining an authentic retro-demoscene aesthetic.
* **Continuous Multi-Scene Journey:** A smooth 45-second loop without hard cuts or harsh flashing, morphing seamlessly across three landscapes:
  * **Twilight Valley:** Amiga metallic Copperbars, 3D starfield, curving perspective highway, parallax mountains, gliding birds, and a multi-tier cityscape on a synchronized street grid.
  * **Sunset Coast:** Multi-stop retro sunset disk with scan-slices and horizon glare, warm-accented terraced buildings and avenues on the left, and shimmering ocean with sun reflection and shoreline foam on the right.
  * **Aurora Alpine:** Flowing Aurora Borealis curtains, snow-capped peaks, frosted research towers and A-frame complexes linked by enclosed skybridges over service tracks, and gentle drifting snowfall.
* **Procedural Multi-Tier Urbanism & Street Grid:** Roadside structures span three lateral depth tiers rendered outer-to-inner for natural occlusion without a Z-buffer, grouped into scene-locked districts (Downtown, Civic Campus, Industrial). Parametric kitbashing combines tapered two-face 3D prisms (including angled rooflines with matching edge/snow highlights), geodesic domes, elevated skybridges, rooftop crowns (spires, twin masts, helipad decks), local-space facade styles, and contact shadows, all aligned to parallel avenues and district cross-streets via shared perspective constants.
* **Atmosphere & Craft:** Rear third-person hover-glider with banking tilt, ground shadow, twin ion thrusters (with tapered afterburner plumes under boost and subtle wing-edge airbrake accents under braking), and speed-reactive aerodynamic wingtip contrails, paired with two-layer stratified parallax clouds, occasional shooting stars, 4×4 Bayer ordered dithering, and subtle scanlines.
* **Adaptive Aspect Framing:** Renders at `320×180` on 16:9+ widescreen displays and dynamically adapts the logical framebuffer dimensions on narrower or portrait viewports while holding the pixel budget near `57.6k` pixels with isotropic perspective scaling. Built-in resize hysteresis absorbs minor mobile browser chrome height changes without reallocating the canvas.
* **Interactive Physics:** Handles 2D relative drag controls (horizontal steering and vertical boost/brake throttle with a vertical deadzone on desktop mouse drag or mobile touch drag) alongside gradual `ArrowLeft`/`ArrowRight` steering and `ArrowUp`/`ArrowDown` throttle directly in WebAssembly. Both axes smoothly recenter on release, while an integrated spatial journey clock (`journey_t`) keeps road curves, urban blocks, starfield streaks, and scene transitions synchronized across speed changes (`0.45×` to `1.90×`).
* **Deterministic Math & CPU Efficiency:** Custom O(1) trigonometric approximations, freestanding square root, and integer hashing with no external math library, paired with hoisted loop invariants, incremental ground stepping, direct pointer-walk vertical spans, overdraw-free mountain rendering, NaN-safe timing/input guards, bounded long-session time wrapping, and C-driven `<= 60 Hz` frame pacing for high-refresh-rate mobile displays.

### Thin DOM Bridge (`template.html`)
JavaScript is kept to the strict browser-API minimum: decoding the Wasm module, mapping linear memory to an `ImageData` buffer, forwarding raw DOM events, and driving `requestAnimationFrame`.
* **Early Bailout:** Bot detection (`navigator.userAgent`), `prefers-reduced-motion`, and `WebAssembly` support are checked *before* decoding or instantiating the binary.
* **Graceful Fallback:** Crawlers, reduced-motion users, no-JS environments, and failed Wasm/Canvas initializations silently hide the canvas and fall back to an instant static CSS gradient background and fully readable HTML with zero layout shift.
* **Resource Management:** Opaque Canvas 2D (`{ alpha: false }`) avoids redundant compositor alpha blending, `ctx.putImageData` is skipped whenever C-driven pacing throttles high-refresh-rate ticks, deterministic `start`/`stop` lifecycle tied to `visibilitychange` prevents background CPU usage and resets active inputs, and frame delta-time clamping (`dt <= 0.1s` in C) avoids animation jumps after switching tabs.
* **Accessibility & Semantics:** Decorative canvas, overlay, and separators are hidden from assistive technologies (`aria-hidden="true"`), `touch-action: pinch-zoom` and `overscroll-behavior: none` preserve accessible pinch-to-zoom while preventing accidental mobile pull-to-refresh during vertical drag, links provide high-contrast `:focus-visible` keyboard outlines, and official profile links carry `rel="me"`.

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