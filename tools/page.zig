//! Typed Zig HTML page generator for asnadc.com.
//! Replaces template.html and placeholder string substitution with structural,
//! tested HTML/CSS/Wasm-bridge generation and direct Base64 streaming.

const std = @import("std");
const year = @import("year.zig");

pub const RenderError = error{
    YearOutOfRange,
    OutOfMemory,
};

pub const SeparatorKind = enum {
    none,
    pipe,
    slash,
};

pub const ProfileLink = struct {
    href: []const u8,
    title: []const u8,
    label: []const u8,
    sep_after: SeparatorKind,
};

pub const SiteMeta = struct {
    lang: []const u8,
    title: []const u8,
    description: []const u8,
    canonical_url: []const u8,
    og_type: []const u8,
    og_description: []const u8,
    og_locale: []const u8,
    favicon_href: []const u8,
    heading: []const u8,
    copyright_holder: []const u8,
};

pub const site_meta: SiteMeta = .{
    .lang = "en",
    .title = "asnadc | Andrea Sacco | dev",
    .description = "Digital Hub of Andrea Sacco • Software Developer. Connect via official profiles: asnadc on { GitHub or Codeberg or M0 } and andreasaccodev on LinkedIn.",
    .canonical_url = "https://asnadc.com",
    .og_type = "website",
    .og_description = "Digital Hub of Andrea Sacco • Software Developer.",
    .og_locale = "en_US",
    .favicon_href = "data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 64 64'%3E%3Cdefs%3E%3ClinearGradient id='g' x1='0%25' y1='0%25' x2='100%25' y2='100%25'%3E%3Cstop offset='0%25' style='stop-color:%2300f2ff'/%3E%3Cstop offset='100%25' style='stop-color:%230066ff'/%3E%3C/linearGradient%3E%3C/defs%3E%3Crect width='64' height='64' fill='url(%23g)' rx='12'/%3E%3C/svg%3E",
    .heading = "Andrea Sacco",
    .copyright_holder = "Andrea Sacco (asnadc)",
};

pub const profile_links = [_]ProfileLink{
    .{
        .href = "https://github.com/asnadc",
        .title = "GitHub profile",
        .label = "asnadc",
        .sep_after = .pipe,
    },
    .{
        .href = "https://linkedin.com/in/andreasaccodev",
        .title = "LinkedIn profile",
        .label = "andreasaccodev",
        .sep_after = .pipe,
    },
    .{
        .href = "https://codeberg.org/asnadc/.profile/src/branch/main",
        .title = "English profile on Codeberg",
        .label = "EN",
        .sep_after = .slash,
    },
    .{
        .href = "https://codeberg.org/asnadc/.profile/src/branch/italian",
        .title = "Italian profile on Codeberg",
        .label = "IT",
        .sep_after = .pipe,
    },
    .{
        .href = "https://macchinazero.com/u/asnadc",
        .title = "macchinazero profile",
        .label = "M0",
        .sep_after = .none,
    },
};

comptime {
    std.debug.assert(site_meta.lang.len > 0);
    std.debug.assert(site_meta.title.len > 0);
    std.debug.assert(site_meta.description.len > 0);
    std.debug.assert(std.mem.startsWith(u8, site_meta.canonical_url, "https://"));
    std.debug.assert(std.mem.startsWith(u8, site_meta.favicon_href, "data:image/svg+xml,"));
    std.debug.assert(profile_links.len == 5);
    for (profile_links, 0..) |link, i| {
        std.debug.assert(std.mem.startsWith(u8, link.href, "https://"));
        std.debug.assert(link.title.len > 0);
        std.debug.assert(link.label.len > 0);
        if (i + 1 == profile_links.len) {
            std.debug.assert(link.sep_after == .none);
        }
    }
}

const css_styles =
    \\:root {
    \\--bg-fallback: #000d33;
    \\--overlay-color: rgba(0, 6, 24, 0.35);
    \\--text-main: #fff;
    \\}
    \\html {
    \\height: 100%;
    \\margin: 0;
    \\padding: 0;
    \\}
    \\body {
    \\min-height: 100%;
    \\margin: 0;
    \\padding: 0;
    \\font-family:
    \\system-ui,
    \\-apple-system,
    \\"Segoe UI",
    \\Roboto,
    \\"Helvetica Neue",
    \\"Noto Sans",
    \\"Liberation Sans",
    \\Arial,
    \\sans-serif;
    \\display: flex;
    \\align-items: center;
    \\justify-content: center;
    \\text-align: center;
    \\color: var(--text-main);
    \\background: radial-gradient(circle at 50% 40%, #048, var(--bg-fallback));
    \\-webkit-font-smoothing: antialiased;
    \\-moz-osx-font-smoothing: grayscale;
    \\touch-action: pinch-zoom;
    \\overscroll-behavior: none;
    \\}
    \\#screen {
    \\position: fixed;
    \\inset: 0;
    \\width: 100%;
    \\height: 100%;
    \\object-fit: cover;
    \\image-rendering: pixelated;
    \\z-index: -2;
    \\display: block;
    \\}
    \\.overlay {
    \\position: fixed;
    \\inset: 0;
    \\background-color: var(--overlay-color);
    \\z-index: -1;
    \\}
    \\main {
    \\position: relative;
    \\z-index: 1;
    \\padding: 1.5rem;
    \\max-width: 800px;
    \\animation: fadeIn 0.8s ease-out;
    \\}
    \\h1 {
    \\font-weight: 700;
    \\margin: 0 0 0.5rem;
    \\font-size: 2.5rem;
    \\letter-spacing: -0.03em;
    \\text-shadow: 0 2px 6px rgba(0, 0, 0, 0.4);
    \\}
    \\p {
    \\font-size: 1.1rem;
    \\margin: 0;
    \\opacity: 0.95;
    \\text-shadow: 0 1px 3px rgba(0, 0, 0, 0.4);
    \\}
    \\a {
    \\color: inherit;
    \\text-decoration: none;
    \\border-bottom: 1px solid rgba(255, 255, 255, 0.4);
    \\transition:
    \\border-bottom-color 0.2s ease,
    \\opacity 0.2s ease;
    \\padding-bottom: 2px;
    \\}
    \\a:hover {
    \\border-bottom-color: var(--text-main);
    \\opacity: 1;
    \\}
    \\a:focus-visible {
    \\outline: 2px solid var(--text-main);
    \\outline-offset: 4px;
    \\border-radius: 2px;
    \\}
    \\.separator {
    \\margin: 0 0.5rem;
    \\opacity: 0.6;
    \\}
    \\.copyright {
    \\margin-top: 2rem;
    \\font-size: 0.85rem;
    \\opacity: 0.7;
    \\}
    \\@keyframes fadeIn {
    \\from {
    \\opacity: 0;
    \\transform: translateY(10px);
    \\}
    \\to {
    \\opacity: 1;
    \\transform: translateY(0);
    \\}
    \\}
    \\@media (max-width: 600px) {
    \\h1 {
    \\font-size: 2rem;
    \\}
    \\p {
    \\font-size: 1rem;
    \\}
    \\}
    \\@media (prefers-reduced-motion: reduce) {
    \\main {
    \\animation: none;
    \\}
    \\}
;

const js_bridge_prefix =
    \\(async () => {
    \\const y = document.getElementById("y");
    \\const cy = new Date().getFullYear();
    \\if (y && cy > +y.textContent) y.textContent = cy;
    \\if (
    \\/bot|lighthouse|crawl|spider/i.test(navigator.userAgent) ||
    \\typeof WebAssembly !== "object"
    \\)
    \\return;
    \\const rm = matchMedia("(prefers-reduced-motion: reduce)");
    \\if (rm.matches) return;
    \\const canvas = document.getElementById("screen");
    \\if (!canvas) return;
    \\try {
    \\const bytes = Uint8Array.from(atob("
;

const js_bridge_suffix =
    \\"), (c) =>
    \\c.charCodeAt(0),
    \\);
    \\const { instance } = await WebAssembly.instantiate(bytes);
    \\const { memory, get_fb, resize, on_ptr, on_key, tick } =
    \\instance.exports;
    \\const ctx = canvas.getContext("2d", { alpha: false });
    \\if (!ctx) return;
    \\const fbPtr = get_fb();
    \\let img = null;
    \\let raf = 0;
    \\let last = 0;
    \\const sync = () => {
    \\const p = resize(innerWidth || 1, innerHeight || 1);
    \\const w = p >>> 16;
    \\const h = p & 0xffff;
    \\if (img && w === canvas.width && h === canvas.height) return;
    \\canvas.width = w;
    \\canvas.height = h;
    \\img = new ImageData(
    \\new Uint8ClampedArray(memory.buffer, fbPtr, w * h * 4),
    \\w,
    \\h,
    \\);
    \\};
    \\const end = (e) => on_ptr(2, e.pointerId, 0, 0, 0, 0);
    \\const key = (e, down) => {
    \\if (down && (e.altKey || e.ctrlKey || e.metaKey)) return;
    \\if (e.key === "ArrowLeft") on_key(-1, down);
    \\else if (e.key === "ArrowRight") on_key(1, down);
    \\else if (e.key === "ArrowUp") {
    \\if (down) e.preventDefault();
    \\on_key(2, down);
    \\} else if (e.key === "ArrowDown") {
    \\if (down) e.preventDefault();
    \\on_key(-2, down);
    \\}
    \\};
    \\const frame = (now) => {
    \\raf = 0;
    \\if (document.hidden || rm.matches) return;
    \\if (tick(last ? (now - last) * 0.001 : 0))
    \\ctx.putImageData(img, 0, 0);
    \\last = now;
    \\raf = requestAnimationFrame(frame);
    \\};
    \\const start = () => {
    \\if (!raf && !document.hidden && !rm.matches)
    \\raf = requestAnimationFrame(frame);
    \\};
    \\const stop = () => {
    \\cancelAnimationFrame(raf);
    \\raf = last = 0;
    \\on_key(0, 0);
    \\};
    \\sync();
    \\addEventListener("resize", sync, { passive: true });
    \\addEventListener("pointerdown", (e) => {
    \\const m = e.pointerType === "mouse";
    \\if (m && e.button !== 0) return;
    \\if (e.target && e.target.closest && e.target.closest(m ? "main" : "a"))
    \\return;
    \\if (m) e.preventDefault();
    \\on_ptr(0, e.pointerId, e.clientX, e.clientY, innerWidth, innerHeight);
    \\});
    \\addEventListener(
    \\"pointermove",
    \\(e) => {
    \\if (e.pointerType === "mouse" && (e.buttons & 1) === 0)
    \\return end(e);
    \\on_ptr(1, e.pointerId, e.clientX, e.clientY, innerWidth, innerHeight);
    \\},
    \\{ passive: true },
    \\);
    \\addEventListener("pointerup", end, { passive: true });
    \\addEventListener("pointercancel", end, { passive: true });
    \\addEventListener("keydown", (e) => key(e, 1));
    \\addEventListener("keyup", (e) => key(e, 0));
    \\addEventListener("blur", () => on_key(0, 0));
    \\document.addEventListener("visibilitychange", () =>
    \\document.hidden ? stop() : start(),
    \\);
    \\if (rm.addEventListener)
    \\rm.addEventListener("change", () => (rm.matches ? stop() : start()));
    \\start();
    \\} catch {
    \\canvas.style.display = "none";
    \\}
    \\})();
;

/// Append HTML-escaped text/attribute content (`&`, `<`, `>`, `"`).
pub fn appendHtmlEscaped(alloc: std.mem.Allocator, out: *std.ArrayList(u8), text: []const u8) !void {
    for (text) |c| {
        switch (c) {
            '&' => try out.appendSlice(alloc, "&amp;"),
            '<' => try out.appendSlice(alloc, "&lt;"),
            '>' => try out.appendSlice(alloc, "&gt;"),
            '"' => try out.appendSlice(alloc, "&quot;"),
            else => try out.append(alloc, c),
        }
    }
}

/// Render the complete self-contained `index.html` directly from typed Zig data,
/// Base64-streaming `wasm_bytes` inline without any external template file or placeholder.
pub fn renderHtml(
    alloc: std.mem.Allocator,
    wasm_bytes: []const u8,
    copyright_year: u16,
) RenderError![]u8 {
    const valid_year = year.validateYear(copyright_year) catch return error.YearOutOfRange;
    var year_buf: [4]u8 = undefined;
    const year_str = std.fmt.bufPrint(&year_buf, "{d}", .{valid_year}) catch unreachable;

    const b64_len = std.base64.standard.Encoder.calcSize(wasm_bytes.len);

    var out: std.ArrayList(u8) = .empty;
    errdefer out.deinit(alloc);
    try out.ensureTotalCapacity(alloc, 8192 + b64_len);

    try out.appendSlice(alloc, "<!doctype html>\n<html lang=\"");
    try appendHtmlEscaped(alloc, &out, site_meta.lang);
    try out.appendSlice(alloc, "\">\n<head>\n<meta charset=\"UTF-8\" />\n<title>");
    try appendHtmlEscaped(alloc, &out, site_meta.title);
    try out.appendSlice(alloc, "</title>\n<meta name=\"description\" content=\"");
    try appendHtmlEscaped(alloc, &out, site_meta.description);
    try out.appendSlice(alloc, "\" />\n<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\" />\n<link rel=\"canonical\" href=\"");
    try appendHtmlEscaped(alloc, &out, site_meta.canonical_url);
    try out.appendSlice(alloc, "\" />\n<meta property=\"og:type\" content=\"");
    try appendHtmlEscaped(alloc, &out, site_meta.og_type);
    try out.appendSlice(alloc, "\" />\n<meta property=\"og:url\" content=\"");
    try appendHtmlEscaped(alloc, &out, site_meta.canonical_url);
    try out.appendSlice(alloc, "\" />\n<meta property=\"og:title\" content=\"");
    try appendHtmlEscaped(alloc, &out, site_meta.title);
    try out.appendSlice(alloc, "\" />\n<meta property=\"og:description\" content=\"");
    try appendHtmlEscaped(alloc, &out, site_meta.og_description);
    try out.appendSlice(alloc, "\" />\n<meta property=\"og:locale\" content=\"");
    try appendHtmlEscaped(alloc, &out, site_meta.og_locale);
    try out.appendSlice(alloc, "\" />\n<link rel=\"icon\" href=\"");
    try appendHtmlEscaped(alloc, &out, site_meta.favicon_href);
    try out.appendSlice(alloc, "\" type=\"image/svg+xml\" />\n<style>\n");
    try out.appendSlice(alloc, css_styles);
    try out.appendSlice(alloc, "\n</style>\n</head>\n<body>\n<canvas id=\"screen\" width=\"320\" height=\"180\" aria-hidden=\"true\"></canvas>\n<div class=\"overlay\" aria-hidden=\"true\"></div>\n<main>\n<h1>");
    try appendHtmlEscaped(alloc, &out, site_meta.heading);
    try out.appendSlice(alloc, "</h1>\n<p>\n");

    for (profile_links) |link| {
        try out.appendSlice(alloc, "<a href=\"");
        try appendHtmlEscaped(alloc, &out, link.href);
        try out.appendSlice(alloc, "\" rel=\"me\" title=\"");
        try appendHtmlEscaped(alloc, &out, link.title);
        try out.appendSlice(alloc, "\">");
        try appendHtmlEscaped(alloc, &out, link.label);
        try out.appendSlice(alloc, "</a>\n");
        switch (link.sep_after) {
            .none => {},
            .pipe => try out.appendSlice(alloc, "<span class=\"separator\" aria-hidden=\"true\">|</span>\n"),
            .slash => try out.appendSlice(alloc, "/\n"),
        }
    }

    try out.appendSlice(alloc, "</p>\n<footer class=\"copyright\">© <time id=\"y\">");
    try out.appendSlice(alloc, year_str);
    try out.appendSlice(alloc, "</time> ");
    try appendHtmlEscaped(alloc, &out, site_meta.copyright_holder);
    try out.appendSlice(alloc, "</footer>\n</main>\n<script>\n");
    try out.appendSlice(alloc, js_bridge_prefix);

    try out.ensureUnusedCapacity(alloc, b64_len);
    const b64_dest = out.unusedCapacitySlice()[0..b64_len];
    _ = std.base64.standard.Encoder.encode(b64_dest, wasm_bytes);
    out.items.len += b64_len;

    try out.appendSlice(alloc, js_bridge_suffix);
    try out.appendSlice(alloc, "\n</script>\n</body>\n</html>\n");

    return out.toOwnedSlice(alloc);
}

// ============================================================================
// Unit tests
// ============================================================================

test "appendHtmlEscaped escapes special HTML characters" {
    const alloc = std.testing.allocator;
    var out: std.ArrayList(u8) = .empty;
    defer out.deinit(alloc);

    try appendHtmlEscaped(alloc, &out, "A & <B> \"C\" • ©");
    try std.testing.expectEqualStrings("A &amp; &lt;B&gt; &quot;C&quot; • ©", out.items);
}

test "renderHtml emits complete semantic page, metadata, links, and round-trip Base64 Wasm" {
    const alloc = std.testing.allocator;
    const sample_wasm = [_]u8{ 0x00, 'a', 's', 'm', 0x01, 0x00, 0x00, 0x00, 0xDE, 0xAD, 0xBE, 0xEF };

    const html = try renderHtml(alloc, &sample_wasm, 2027);
    defer alloc.free(html);

    // Document framing & language
    try std.testing.expect(std.mem.startsWith(u8, html, "<!doctype html>\n<html lang=\"en\">\n"));
    try std.testing.expect(std.mem.endsWith(u8, html, "</html>\n"));

    // SEO, OpenGraph & inline SVG favicon
    try std.testing.expect(std.mem.find(u8, html, "<title>asnadc | Andrea Sacco | dev</title>") != null);
    try std.testing.expect(std.mem.find(u8, html, site_meta.description) != null);
    try std.testing.expect(std.mem.find(u8, html, "<link rel=\"canonical\" href=\"https://asnadc.com\" />") != null);
    try std.testing.expect(std.mem.find(u8, html, "<meta property=\"og:type\" content=\"website\" />") != null);
    try std.testing.expect(std.mem.find(u8, html, "<meta property=\"og:locale\" content=\"en_US\" />") != null);
    try std.testing.expect(std.mem.find(u8, html, site_meta.favicon_href) != null);

    // Canvas, heading, every profile link, and semantic copyright footer
    try std.testing.expect(std.mem.find(u8, html, "<canvas id=\"screen\" width=\"320\" height=\"180\" aria-hidden=\"true\"></canvas>") != null);
    try std.testing.expect(std.mem.find(u8, html, "<h1>Andrea Sacco</h1>") != null);
    for (profile_links) |link| {
        try std.testing.expect(std.mem.find(u8, html, link.href) != null);
        try std.testing.expect(std.mem.find(u8, html, link.title) != null);
        try std.testing.expect(std.mem.find(u8, html, link.label) != null);
    }
    try std.testing.expect(std.mem.find(u8, html, "<footer class=\"copyright\">© <time id=\"y\">2027</time> Andrea Sacco (asnadc)</footer>") != null);

    // Accessibility & reduced-motion dynamic listener
    try std.testing.expect(std.mem.find(u8, html, "@media (prefers-reduced-motion: reduce)") != null);
    try std.testing.expect(std.mem.find(u8, html, "rm.addEventListener(\"change\"") != null);

    // No legacy placeholder tokens anywhere
    try std.testing.expect(std.mem.find(u8, html, "__WASM_B64__") == null);
    try std.testing.expect(std.mem.find(u8, html, "__COPYRIGHT_YEAR__") == null);

    // Round-trip decode of embedded Base64 payload
    const marker = "atob(\"";
    const start_idx = (std.mem.find(u8, html, marker) orelse return error.MissingBase64) + marker.len;
    const rel_end = std.mem.findScalar(u8, html[start_idx..], '"') orelse return error.MissingBase64End;
    const b64_slice = html[start_idx .. start_idx + rel_end];

    const decoded_len = try std.base64.standard.Decoder.calcSizeForSlice(b64_slice);
    const decoded = try alloc.alloc(u8, decoded_len);
    defer alloc.free(decoded);
    try std.base64.standard.Decoder.decode(decoded, b64_slice);
    try std.testing.expectEqualSlices(u8, &sample_wasm, decoded);

    // Reject invalid years cleanly
    try std.testing.expectError(error.YearOutOfRange, renderHtml(alloc, &sample_wasm, 2025));
    try std.testing.expectError(error.YearOutOfRange, renderHtml(alloc, &sample_wasm, 0));
    try std.testing.expectError(error.YearOutOfRange, renderHtml(alloc, &sample_wasm, 10_000));
}
