#!/usr/bin/env bash
set -euo pipefail

clang --target=wasm32 -mcpu=mvp -O3 -flto -ffreestanding -fno-builtin -nostdlib \
  -Wl,--no-entry \
  -Wl,--export=get_fb \
  -Wl,--export=render \
  -Wl,--lto-O3 \
  -Wl,--strip-all \
  -o demo.wasm demo.c

B64=$(base64 -w 0 demo.wasm)
sed "s|__WASM_B64__|${B64}|" template.html > index.html

echo "Build OK:"
ls -lh demo.wasm index.html