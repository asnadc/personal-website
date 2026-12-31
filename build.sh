#!/usr/bin/env bash
set -euo pipefail

CXX="${CXX:-clang++}"
SRC_CPP="${SRC_CPP:-src/wasm_entry.cpp}"
OUT_WASM="${OUT_WASM:-demo.wasm}"
TEMPLATE_HTML="${TEMPLATE_HTML:-template.html}"
OUT_HTML="${OUT_HTML:-index.html}"

TMP_WASM="$(mktemp "${OUT_WASM}.tmp.XXXXXX")"
TMP_OPT="$(mktemp "${OUT_WASM}.opt.XXXXXX")"
TMP_B64="$(mktemp "${TMPDIR:-/tmp}/wasm.b64.XXXXXX")"
TMP_HTML="$(mktemp "${OUT_HTML}.tmp.XXXXXX")"
trap 'rm -f "$TMP_WASM" "$TMP_OPT" "$TMP_B64" "$TMP_HTML"' EXIT

# Build freestanding C++26 engine directly to WebAssembly Core 1.0 (MVP +
# nontrapping-fptoint, bounded 16 KB stack before static data, LTO + strip).
# -fno-math-errno lowers __builtin_sqrtf to the 1-byte Wasm MVP f32.sqrt opcode.
# --lto-O2 preserves -Oz minsize attributes instead of oversized full inlining.
"$CXX" --target=wasm32 -mcpu=mvp -mnontrapping-fptoint -std=c++26 \
  -Oz -flto -ffreestanding -fno-builtin -fno-exceptions -fno-rtti \
  -fno-threadsafe-statics -fno-math-errno -fvisibility=hidden -ffp-contract=off \
  -ffunction-sections -fdata-sections -nostdlib \
  -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror \
  -Wl,--no-entry \
  -Wl,--stack-first \
  -Wl,-z,stack-size=16384 \
  -Wl,--export=get_fb \
  -Wl,--export=resize \
  -Wl,--export=on_ptr \
  -Wl,--export=on_key \
  -Wl,--export=tick \
  -Wl,--gc-sections \
  -Wl,--lto-O2 \
  -Wl,--strip-all \
  -o "$TMP_WASM" "$SRC_CPP"

if command -v wasm-opt >/dev/null 2>&1; then
  wasm-opt -Oz --mvp-features --enable-nontrapping-float-to-int \
    --strip-debug --strip-producers --vacuum --converge \
    "$TMP_WASM" -o "$TMP_OPT"
  mv -f "$TMP_OPT" "$TMP_WASM"
fi

# Verify binary ABI invariants before embedding into index.html
if command -v python3 >/dev/null 2>&1; then
  python3 - "$TMP_WASM" << 'PYEOF'
import sys
from pathlib import Path

SEC = {0:"Custom",1:"Type",2:"Import",3:"Function",4:"Table",5:"Memory",
       6:"Global",7:"Export",8:"Start",9:"Element",10:"Code",11:"Data"}

def leb(d, p):
    r, s = 0, 0
    while True:
        b = d[p]; p += 1
        r |= (b & 0x7F) << s
        if not (b & 0x80):
            return r, p
        s += 7

d = Path(sys.argv[1]).read_bytes()
assert d[:8] == b"\x00asm\x01\x00\x00\x00", "Invalid Wasm magic/version"
pos, secs, exports, nfunc, mem_pages = 8, {}, [], 0, 0
while pos < len(d):
    sid = d[pos]; pos += 1
    slen, pos = leb(d, pos)
    body = d[pos:pos+slen]; pos += slen
    name = SEC.get(sid, f"S{sid}")
    secs[name] = secs.get(name, 0) + slen
    if sid == 2:
        raise SystemExit("Error: unexpected Wasm Import section in freestanding binary")
    elif sid == 3:
        nfunc, _ = leb(body, 0)
    elif sid == 5:
        _, p = leb(body, 0)
        p += 1  # flags
        mem_pages, _ = leb(body, p)
    elif sid == 7:
        cnt, p = leb(body, 0)
        for _ in range(cnt):
            nl, p = leb(body, p)
            nm = body[p:p+nl].decode(); p += nl + 1
            _, p = leb(body, p)
            exports.append(nm)

expected = {"memory", "get_fb", "resize", "on_ptr", "on_key", "tick"}
if set(exports) != expected:
    raise SystemExit(f"Error: export mismatch: got {exports}, expected {sorted(expected)}")
if mem_pages != 5:
    raise SystemExit(f"Error: expected 5 linear memory pages (320 KiB), got {mem_pages}")

print(f"Wasm audit OK: {len(d)} B ({len(d)/1024:.2f} KiB), {nfunc} funcs, "
      f"Code={secs.get('Code',0)} B, Data={secs.get('Data',0)} B, mem={mem_pages} pages")
PYEOF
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
wc -c "$OUT_WASM" "$OUT_HTML"