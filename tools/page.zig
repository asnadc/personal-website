//! Typed Zig HTML page generator for asnadc.com.
//! Structural, tested HTML/CSS/Wasm-bridge generation with direct Base64 streaming.

const std = @import("std");

const license_text = @embedFile("license");

fn extractLicenseYear(text: []const u8) ?[4]u8 {
    const marker = "Copyright (c) ";
    const idx = std.mem.find(u8, text, marker) orelse return null;
    const start = idx + marker.len;
    if (start + 4 > text.len) return null;
    const digits = text[start .. start + 4];
    if (digits[0] < '1' or digits[0] > '9') return null;
    for (digits[1..]) |c| {
        if (c < '0' or c > '9') return null;
    }
    if (start + 4 < text.len and !std.ascii.isWhitespace(text[start + 4])) return null;
    return digits[0..4].*;
}

/// Fallback copyright year extracted at comptime directly from `LICENSE`.
pub const fallback_year: [4]u8 = extractLicenseYear(license_text) orelse
    @compileError("LICENSE must contain 'Copyright (c) YYYY '");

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
    std.debug.assert(profile_links.len > 0);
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
    \\#y:not(:empty)::before {
    \\content: " ";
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
    \\if (
    \\/bot|lighthouse|crawl|spider/i.test(navigator.userAgent) ||
    \\typeof WebAssembly !== "object"
    \\)
    \\return;
    \\const rm = matchMedia("(prefers-reduced-motion: reduce)");
    \\const canvas = document.getElementById("screen");
    \\if (!canvas) return;
    \\let booted = false;
    \\let start = () => {};
    \\let stop = () => {};
    \\const boot = async () => {
    \\if (booted || rm.matches) return;
    \\booted = true;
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
    \\start = () => {
    \\if (!raf && !document.hidden && !rm.matches)
    \\raf = requestAnimationFrame(frame);
    \\};
    \\stop = () => {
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
    \\start();
    \\} catch {
    \\canvas.style.display = "none";
    \\}
    \\};
    \\if (rm.addEventListener)
    \\rm.addEventListener("change", () =>
    \\rm.matches ? stop() : booted ? start() : boot(),
    \\);
    \\boot();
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
) std.mem.Allocator.Error![]u8 {
    const b64_len = std.base64.standard.Encoder.calcSize(wasm_bytes.len);

    var out: std.ArrayList(u8) = .empty;
    errdefer out.deinit(alloc);
    const base_overhead = css_styles.len + js_bridge_prefix.len + js_bridge_suffix.len + 2048;
    try out.ensureTotalCapacity(alloc, base_overhead + b64_len);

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

    try out.appendSlice(alloc, "</p>\n<footer class=\"copyright\">©<time id=\"y\"></time> ");
    try appendHtmlEscaped(alloc, &out, site_meta.copyright_holder);
    try out.appendSlice(alloc, "</footer>\n</main>\n<script>\n(() => {\nconst y = document.getElementById(\"y\");\nconst fy = ");
    try out.appendSlice(alloc, &fallback_year);
    try out.appendSlice(alloc, ";\nconst cy = new Date().getFullYear();\nif (y) y.textContent = cy >= fy ? cy : fy;\n");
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

test "extractLicenseYear parses copyright notice and rejects malformed text" {
    const parsed_full = extractLicenseYear("MIT License\n\nCopyright (c) 1999 Example\n") orelse return error.ExpectedYear;
    try std.testing.expectEqualStrings("1999", &parsed_full);

    const parsed_eof = extractLicenseYear("Copyright (c) 1999") orelse return error.ExpectedYear;
    try std.testing.expectEqualStrings("1999", &parsed_eof);

    const parsed_lf = extractLicenseYear("Copyright (c) 1999\n") orelse return error.ExpectedYear;
    try std.testing.expectEqualStrings("1999", &parsed_lf);

    const parsed_crlf = extractLicenseYear("Copyright (c) 1999\r\n") orelse return error.ExpectedYear;
    try std.testing.expectEqualStrings("1999", &parsed_crlf);

    try std.testing.expectEqual(@as(?[4]u8, null), extractLicenseYear("Copyright (c) 199a Example"));
    try std.testing.expectEqual(@as(?[4]u8, null), extractLicenseYear("Copyright (c) 0999 Example"));
    try std.testing.expectEqual(@as(?[4]u8, null), extractLicenseYear("Copyright (c) 19999 Example"));
    try std.testing.expectEqual(@as(?[4]u8, null), extractLicenseYear("No copyright notice here"));

    const parsed_live = extractLicenseYear(license_text) orelse return error.ExpectedYear;
    try std.testing.expectEqualStrings(&fallback_year, &parsed_live);
}

test "appendHtmlEscaped escapes special HTML characters" {
    const alloc = std.testing.allocator;
    var out: std.ArrayList(u8) = .empty;
    defer out.deinit(alloc);

    try appendHtmlEscaped(alloc, &out, "A & <B> \"C\" • ©");
    try std.testing.expectEqualStrings("A &amp; &lt;B&gt; &quot;C&quot; • ©", out.items);
}

fn expectContainsFmt(
    alloc: std.mem.Allocator,
    haystack: []const u8,
    comptime fmt: []const u8,
    args: anytype,
) !void {
    const needle = try alloc.print(fmt, args);
    defer alloc.free(needle);
    try std.testing.expect(std.mem.find(u8, haystack, needle) != null);
}

test "renderHtml emits complete semantic page, metadata, links, and round-trip Base64 Wasm" {
    const alloc = std.testing.allocator;
    const sample_wasm = [_]u8{ 0x00, 'a', 's', 'm', 0x01, 0x00, 0x00, 0x00, 0xDE, 0xAD, 0xBE, 0xEF };

    const html = try renderHtml(alloc, &sample_wasm);
    defer alloc.free(html);

    // Document framing & language
    const expected_head = try alloc.print("<!doctype html>\n<html lang=\"{s}\">\n", .{site_meta.lang});
    defer alloc.free(expected_head);
    try std.testing.expect(std.mem.startsWith(u8, html, expected_head));
    try std.testing.expect(std.mem.endsWith(u8, html, "</html>\n"));

    // SEO, OpenGraph & inline SVG favicon anchored to site_meta (SSOT)
    try expectContainsFmt(alloc, html, "<title>{s}</title>", .{site_meta.title});
    try expectContainsFmt(alloc, html, "<meta name=\"description\" content=\"{s}\" />", .{site_meta.description});
    try expectContainsFmt(alloc, html, "<link rel=\"canonical\" href=\"{s}\" />", .{site_meta.canonical_url});
    try expectContainsFmt(alloc, html, "<meta property=\"og:type\" content=\"{s}\" />", .{site_meta.og_type});
    try expectContainsFmt(alloc, html, "<meta property=\"og:description\" content=\"{s}\" />", .{site_meta.og_description});
    try expectContainsFmt(alloc, html, "<meta property=\"og:locale\" content=\"{s}\" />", .{site_meta.og_locale});
    try expectContainsFmt(alloc, html, "<link rel=\"icon\" href=\"{s}\" type=\"image/svg+xml\" />", .{site_meta.favicon_href});

    // Canvas, heading, every profile link, and year-free footer markup with comptime JS fallback
    try std.testing.expect(std.mem.find(u8, html, "<canvas id=\"screen\" width=\"320\" height=\"180\" aria-hidden=\"true\"></canvas>") != null);
    try expectContainsFmt(alloc, html, "<h1>{s}</h1>", .{site_meta.heading});
    for (profile_links) |link| {
        try expectContainsFmt(
            alloc,
            html,
            "<a href=\"{s}\" rel=\"me\" title=\"{s}\">{s}</a>",
            .{ link.href, link.title, link.label },
        );
    }
    try expectContainsFmt(
        alloc,
        html,
        "<footer class=\"copyright\">©<time id=\"y\"></time> {s}</footer>",
        .{site_meta.copyright_holder},
    );
    try std.testing.expect(std.mem.find(u8, html, "#y:not(:empty)::before") != null);
    try expectContainsFmt(alloc, html, "const fy = {s};", .{&fallback_year});
    try std.testing.expect(std.mem.find(u8, html, "if (y) y.textContent = cy >= fy ? cy : fy;") != null);

    // Accessibility & lazy reduced-motion dynamic listener
    try std.testing.expect(std.mem.find(u8, html, "@media (prefers-reduced-motion: reduce)") != null);
    try std.testing.expect(std.mem.find(u8, html, "const boot = async () => {") != null);
    try std.testing.expect(std.mem.find(u8, html, "rm.addEventListener(\"change\"") != null);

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
}
