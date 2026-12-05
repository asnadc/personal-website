#!/usr/bin/env bash
set -euo pipefail

SRC_C="${SRC_C:-demo.c}"
OUT_WASM="${OUT_WASM:-demo.wasm}"
TEMPLATE_HTML="${TEMPLATE_HTML:-template.html}"
OUT_HTML="${OUT_HTML:-index.html}"

TMP_B64="$(mktemp)"
trap 'rm -f "$TMP_B64"' EXIT

clang --target=wasm32 -mcpu=mvp -Oz -flto \
  -ffreestanding -fno-builtin -nostdlib \
  -ffunction-sections -fdata-sections \
  -Wall -Wextra -Werror \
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
  wasm-opt -Oz --strip-debug --strip-producers --vacuum "$OUT_WASM" -o "$OUT_WASM"
fi

# Portable POSIX Base64 encoding without GNU-specific -w 0
base64 < "$OUT_WASM" | tr -d '\r\n' > "$TMP_B64"

# Stream-inject Base64 without hitting sed/ARG_MAX limits, while trimming leading/trailing indentation
awk -v b64_file="$TMP_B64" '
  BEGIN {
    getline b64 < b64_file
    close(b64_file)
  }
  {
    sub(/^[[:space:]]+/, "")
    sub(/[[:space:]]+$/, "")
    if ($0 == "") next
    idx = index($0, "__WASM_B64__")
    if (idx > 0) {
      $0 = substr($0, 1, idx - 1) b64 substr($0, idx + 12)
    }
    print
  }
' "$TEMPLATE_HTML" > "$OUT_HTML"

echo "Build OK:"
ls -lh "$OUT_WASM" "$OUT_HTML"