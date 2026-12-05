# asnadc.com

**Single-file personal landing page and procedural demoscene engine**, powered by freestanding C99 compiled to WebAssembly 1.0 MVP, live at **[asnadc.com](https://asnadc.com)**.

## Concept

This project rejects bloated frontend toolchains and runtime dependencies in favor of low-level software rendering and raw web standards. The entire visual engine is written in freestanding C99, compiled to a tiny WebAssembly binary, and inlined into a single self-contained `index.html` ready for plain FTP deployment.

## Technical Stack

* **Engine:** Freestanding C99 (`-nostdlib`, zero `libc`/`libm` dependencies)
* **Compilation Target:** WebAssembly 1.0 MVP (`wasm32`, `-mcpu=mvp`) for maximum cross-browser compatibility without special HTTP headers (`COOP`/`COEP`)
* **Graphics:** `320×180` RGBA software framebuffer in linear memory, upscaled via Canvas 2D (`image-rendering: pixelated`)
* **Packaging:** Base64-inlined Wasm inside a single `index.html` (zero MIME-type issues on minimal FTP hosts; works offline via `file://`)
* **Assets:** URL-encoded inline SVG favicon and native system fonts
* **External Dependencies:** None

## Implementation Details

### Software Rasterizer (`demo.c`)
All visuals are computed per-pixel directly on the CPU into a static RGBA framebuffer (`uint32_t fb[W * H]`), avoiding GPU driver inconsistencies while keeping the binary footprint around 1 KB.
* **Deterministic Math:** Custom O(1) trigonometric approximations with no external math library.
* **Modular Architecture:** Designed to grow into a multi-act choreographed demo with timeline control, transitions, and procedural effects.

### Micro-Loader & Runtime (`template.html`)
JavaScript is strictly limited to a minimal ~20-line static display driver that maps the Wasm linear memory to an `ImageData` buffer.
* **Early Bailout:** Bot detection (`navigator.userAgent`), `prefers-reduced-motion`, and `WebAssembly` support are checked *before* decoding or instantiating the binary.
* **Graceful Fallback:** Crawlers, reduced-motion users, and no-JS environments receive an instant static CSS gradient background and fully readable HTML with zero layout shift.
* **Resource Management:** Pauses `requestAnimationFrame` on `visibilitychange` and clamps frame delta-time (`dt <= 0.1s`) so switching tabs never causes animation jumps or background CPU usage.

## Project Structure

```text
.
├── demo.c          # Freestanding C99 demoscene engine
├── template.html   # Page markup, CSS, and static Wasm display driver
├── build.sh        # Compiles demo.c -> demo.wasm and embeds it into index.html
├── index.html      # Self-contained build artifact (ready for FTP upload)
├── robots.txt      # Crawler rules
├── LICENSE         # MIT License
└── README.md
```

## Build & Usage

### Requirements
* `clang` and `lld` (on Arch / EndeavourOS: `sudo pacman -S clang lld`)

### Build
```bash
chmod +x build.sh
./build.sh
```

### Deploy / Run
* **Local:** Open `index.html` directly in any browser (`file://` works out of the box).
* **FTP Hosting:** Upload `index.html` and `robots.txt` to your web root. That's it.

## License

Distributed under the MIT License, see [LICENSE](LICENSE) for more information.