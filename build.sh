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

# Verify binary ABI invariants before embedding into index.html using pure
# POSIX utilities (od + awk, compatible with gawk, mawk, and BSD/macOS awk).
LC_ALL=C od -An -tu1 -v "$TMP_WASM" | LC_ALL=C awk '
  function die(msg) {
    print "Error: " msg > "/dev/stderr"
    exit 1
  }

  function uleb32(limit,    r, mult, cnt, b) {
    r = 0
    mult = 1
    cnt = 0
    while (pos < limit) {
      b = bytes[pos++]
      cnt++
      if (cnt > 5) die("ULEB128 exceeds 32-bit width")
      if (cnt == 5 && b >= 16) die("ULEB128 overflows uint32")
      if (b < 128) {
        r += b * mult
        return r
      }
      r += (b - 128) * mult
      mult *= 128
    }
    die("truncated ULEB128 in Wasm binary")
  }

  {
    for (i = 1; i <= NF; i++) {
      bytes[++n] = $i + 0
    }
  }

  END {
    if (n < 8) die("file too small to be a valid Wasm module")
    if (bytes[1] != 0   || bytes[2] != 97  || bytes[3] != 115 || bytes[4] != 109 ||
        bytes[5] != 1   || bytes[6] != 0   || bytes[7] != 0   || bytes[8] != 0) {
      die("invalid Wasm magic/version header")
    }

    pos = 9
    end_eof = n + 1
    nfunc = 0
    mem_seen = 0
    mem_pages = 0
    code_bytes = 0
    data_bytes = 0
    exp_total = 0

    while (pos < end_eof) {
      sid = bytes[pos++]
      slen = uleb32(end_eof)
      sec_end = pos + slen
      if (sec_end > end_eof) die("truncated Wasm section (id=" sid ")")

      if (sid == 2) {
        die("unexpected Wasm Import section in freestanding binary")
      } else if (sid == 3) {
        nfunc = uleb32(sec_end)
      } else if (sid == 5) {
        mem_cnt = uleb32(sec_end)
        if (mem_cnt != 1) die("expected 1 linear memory, got " mem_cnt)
        if (pos >= sec_end) die("truncated Wasm Memory section")
        flags = bytes[pos++]
        if (flags != 0 && flags != 1) die("unsupported Wasm Memory limits flags: " flags)
        mem_pages = uleb32(sec_end)
        if (flags == 1) uleb32(sec_end)
        mem_seen++
      } else if (sid == 7) {
        cnt = uleb32(sec_end)
        for (j = 0; j < cnt; j++) {
          nl = uleb32(sec_end)
          if (pos + nl > sec_end) die("truncated Wasm export name")
          nm = ""
          for (k = 0; k < nl; k++) {
            nm = nm sprintf("%c", bytes[pos++])
          }
          if (pos >= sec_end) die("truncated Wasm export descriptor")
          kind = bytes[pos++]
          uleb32(sec_end)
          if (nm in exports) die("duplicate Wasm export: " nm)
          exports[nm] = kind
          exp_total++
        }
        if (pos != sec_end) die("trailing bytes in Wasm Export section")
      } else if (sid == 10) {
        code_bytes += slen
      } else if (sid == 11) {
        data_bytes += slen
      }

      pos = sec_end
    }

    expected["memory"] = 2
    expected["get_fb"] = 0
    expected["resize"] = 0
    expected["on_ptr"] = 0
    expected["on_key"] = 0
    expected["tick"]   = 0
    expected_count = 6

    if (exp_total != expected_count) {
      die("export count mismatch: got " exp_total ", expected " expected_count)
    }
    for (nm in expected) {
      if (!(nm in exports)) die("missing required Wasm export: " nm)
      if (exports[nm] != expected[nm]) {
        die("export kind mismatch for " nm ": got " exports[nm] ", expected " expected[nm])
      }
    }
    if (mem_seen != 1 || mem_pages != 5) {
      die("expected 1 memory with 5 linear pages (320 KiB), got count=" mem_seen " pages=" mem_pages)
    }

    printf "Wasm audit OK: %d B (%.2f KiB), %d funcs, Code=%d B, Data=%d B, mem=%d pages\n", \
           n, n / 1024.0, nfunc, code_bytes, data_bytes, mem_pages
  }
'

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
