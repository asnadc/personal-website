#!/usr/bin/env bash
set -euo pipefail

TARGET="${TARGET:-wasm32v1-none}"
CRATE_NAME="${CRATE_NAME:-asnadc_demo}"
TARGET_DIR="${CARGO_TARGET_DIR:-target}"
CARGO_WASM="${TARGET_DIR}/${TARGET}/release/${CRATE_NAME}.wasm"
OUT_WASM="${OUT_WASM:-demo.wasm}"
TEMPLATE_HTML="${TEMPLATE_HTML:-template.html}"
OUT_HTML="${OUT_HTML:-index.html}"

TMP_WASM="$(mktemp "${OUT_WASM}.tmp.XXXXXX")"
TMP_OPT="$(mktemp "${OUT_WASM}.opt.XXXXXX")"
TMP_B64="$(mktemp "${TMPDIR:-/tmp}/wasm.b64.XXXXXX")"
TMP_HTML="$(mktemp "${OUT_HTML}.tmp.XXXXXX")"
trap 'rm -f "$TMP_WASM" "$TMP_OPT" "$TMP_B64" "$TMP_HTML"' EXIT

# Build freestanding no_std Rust engine to WebAssembly Core 1.0 (MVP +
# nontrapping-fptoint, bounded 16 KB stack before static data, LTO + strip).
cargo build --release --target "$TARGET"
cp -f "$CARGO_WASM" "$TMP_WASM"

if command -v wasm-opt >/dev/null 2>&1; then
  wasm-opt -Oz --mvp-features --enable-nontrapping-float-to-int \
    --strip-debug --strip-producers --vacuum --converge \
    "$TMP_WASM" -o "$TMP_OPT"
  mv -f "$TMP_OPT" "$TMP_WASM"
fi

# Portable Base64 encoding (compatible with GNU and BSD base64)
base64 < "$TMP_WASM" > "$TMP_B64"

# Stream-inject Base64 without hitting sed/ARG_MAX limits, while trimming
# leading/trailing whitespace. Assumes template.html has no <pre> blocks or
# multiline JS template literals.
awk -v b64_file="$TMP_B64" '
  BEGIN {
    failed = 0
    found = 0
    b64 = ""
    while ((getline line < b64_file) > 0) {
      gsub(/\r/, "", line)
      b64 = b64 line
    }
    close(b64_file)
    if (b64 == "") {
      print "Error: failed to read Base64 payload" > "/dev/stderr"
      failed = 1
      exit 1
    }
  }
  {
    sub(/^[[:space:]]+/, "")
    sub(/[[:space:]]+$/, "")
    if ($0 == "") next
    idx = index($0, "__WASM_B64__")
    if (idx > 0) {
      $0 = substr($0, 1, idx - 1) b64 substr($0, idx + 12)
      found++
    }
    print
  }
  END {
    if (!failed && found != 1) {
      print "Error: expected 1 __WASM_B64__ placeholder, found " found > "/dev/stderr"
      exit 1
    }
  }
' "$TEMPLATE_HTML" > "$TMP_HTML"

chmod 0644 "$TMP_WASM" "$TMP_HTML"
mv -f "$TMP_WASM" "$OUT_WASM"
mv -f "$TMP_HTML" "$OUT_HTML"

echo "Build OK:"
ls -lh "$OUT_WASM" "$OUT_HTML"