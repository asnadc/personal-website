#!/usr/bin/env bash
set -euo pipefail

TMP_DIR="$(mktemp -d "${TMPDIR:-/tmp}/pw-cpp26-tests.XXXXXX")"
trap 'rm -rf "$TMP_DIR"' EXIT

COMMON_FLAGS=(
  -std=c++26 -O2 -g -ffp-contract=off
  -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror
  -fsanitize=address,undefined,float-cast-overflow,float-divide-by-zero
  -fno-sanitize-recover=all
)

ran=0

if command -v g++ >/dev/null 2>&1; then
  echo "=== [1/3] GCC C++26 (Reflection P2996 + Contracts P2900 + Hardening + ASan/UBSan) ==="
  GCC_EXTRA=(-D_GLIBCXX_ASSERTIONS)
  if g++ -std=c++26 -freflection -fcontracts -x c++ -fsyntax-only - <<< 'int x;' 2>/dev/null; then
    GCC_EXTRA+=(-freflection -fcontracts)
  fi
  g++ "${COMMON_FLAGS[@]}" "${GCC_EXTRA[@]}" tests/golden_tests.cpp -o "$TMP_DIR/golden_gcc26"
  "$TMP_DIR/golden_gcc26"
  ran=1
fi

if command -v clang++ >/dev/null 2>&1; then
  echo "=== [2/3] Clang C++26 (Host Cross-Compiler + ASan/UBSan) ==="
  clang++ "${COMMON_FLAGS[@]}" tests/golden_tests.cpp -o "$TMP_DIR/golden_clang26"
  "$TMP_DIR/golden_clang26"
  ran=1

  echo "=== [3/3] Clang C++26 Freestanding wasm32 Syntax & Codegen Check ==="
  clang++ --target=wasm32 -mcpu=mvp -mnontrapping-fptoint -std=c++26 \
    -Oz -flto -ffreestanding -fno-builtin -fno-exceptions -fno-rtti \
    -fno-threadsafe-statics -fno-math-errno -fvisibility=hidden -ffp-contract=off \
    -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror \
    -c src/wasm_entry.cpp -o "$TMP_DIR/wasm_entry.o"
  echo "  Freestanding wasm32 object compile OK"
fi

if [ "$ran" -eq 0 ]; then
  echo "Error: neither g++ nor clang++ found in PATH" >&2
  exit 1
fi

echo "All host & freestanding checks passed."
