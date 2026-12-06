#!/usr/bin/env bash
set -euo pipefail

SRC_C="${SRC_C:-demo.c}"
OUT_WASM="${OUT_WASM:-demo.wasm}"
TEMPLATE_HTML="${TEMPLATE_HTML:-template.html}"
OUT_HTML="${OUT_HTML:-index.html}"

TMP_WASM="$(mktemp)"
TMP_B64="$(mktemp)"
TMP_HTML="$(mktemp)"
trap 'rm -f "$TMP_WASM" "$TMP_B64" "$TMP_HTML"' EXIT

clang --target=wasm32 -mcpu=mvp -std=c99 -Oz -flto \
  -ffreestanding -fno-builtin -nostdlib \
  -ffunction-sections -fdata-sections \
  -Wall -Wextra -Werror -Wpedantic \
  -Wl,--no-entry \
  -Wl,--export=get_fb \
  -Wl,--export=resize \
  -Wl,--export=on_ptr \
  -Wl,--export=on_key \
  -Wl,--export=tick \
  -Wl,--gc-sections \
  -Wl,--lto-O3 \
  -Wl,--strip-all \
  -o "$OUT_WASM" "$SRC_C"

if command -v wasm-opt >/dev/null 2>&1; then
  wasm-opt -Oz --mvp-features --strip-debug --strip-producers --vacuum \
    "$OUT_WASM" -o "$TMP_WASM"
  cat "$TMP_WASM" > "$OUT_WASM"
fi

# Portable single-line Base64 encoding (compatible with GNU and BSD base64)
base64 < "$OUT_WASM" | tr -d '\r\n' > "$TMP_B64"

# Stream-inject Base64 without hitting sed/ARG_MAX limits, while trimming leading/trailing indentation
awk -v b64_file="$TMP_B64" '
  BEGIN {
    failed = 0
    found = 0
    if ((getline b64 < b64_file) <= 0 || b64 == "") {
      print "Error: failed to read Base64 payload" > "/dev/stderr"
      failed = 1
      exit 1
    }
    close(b64_file)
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

cat "$TMP_HTML" > "$OUT_HTML"

echo "Build OK:"
ls -lh "$OUT_WASM" "$OUT_HTML"