#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
XWIN="/run/media/elywright/My cool disk/vodka-build/xwin/xwin"
OUT="$ROOT/build"
mkdir -p "$OUT"

clang++ --target=x86_64-pc-windows-msvc \
  -O2 -std=c++20 -fms-extensions -fms-compatibility -fms-compatibility-version=19.38 \
  -Wno-ignored-attributes -Wno-pragma-pack \
  -isystem "$XWIN/crt/include" \
  -isystem "$XWIN/sdk/include/ucrt" \
  -isystem "$XWIN/sdk/include/um" \
  -isystem "$XWIN/sdk/include/shared" \
  -c "$ROOT/src/voptimize.cpp" -o "$OUT/voptimize.obj"

lld-link /DLL /MACHINE:X64 /OPT:REF /OPT:ICF \
  /LIBPATH:"$XWIN/crt/lib/x86_64" \
  /LIBPATH:"$XWIN/sdk/lib/ucrt/x86_64" \
  /LIBPATH:"$XWIN/sdk/lib/um/x86_64" \
  /OUT:"$OUT/VOptimize.asi" \
  "$OUT/voptimize.obj" \
  kernel32.lib user32.lib libcmt.lib libucrt.lib libvcruntime.lib

ls -lh "$OUT/VOptimize.asi"
