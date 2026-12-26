#!/usr/bin/env bash
# Cross-compile PurePaste for Windows x64 (single exe, static, stripped).
# Uses mingw-w64 if available, otherwise the bundled Zig toolchain
# (zig cc -target x86_64-windows-gnu) under tools/.
set -euo pipefail
cd "$(dirname "$0")"

OUT="${1:-PurePaste-2.2.1.exe}"
python3 make_icon.py

if command -v x86_64-w64-mingw32-gcc >/dev/null 2>&1; then
    x86_64-w64-mingw32-windres app.rc -O coff -o app_res.o
    x86_64-w64-mingw32-gcc -O2 -s -static -mwindows \
        -finput-charset=UTF-8 -fwide-exec-charset=UTF-16LE \
        -Wall -Wextra \
        main.c app_res.o -o "$OUT" -lshell32 -ladvapi32 -lgdi32 -luser32 -lcomctl32 -lgdiplus
else
    ZIG="$(ls -d tools/zig-*/zig 2>/dev/null | head -1)"
    if [ -z "$ZIG" ]; then
        echo "No mingw-w64 and no Zig toolchain found under tools/." >&2
        echo "Download Zig from https://ziglang.org/download/ into tools/." >&2
        exit 1
    fi
    "$ZIG" rc /fo app_res.res app.rc
    "$ZIG" cc -target x86_64-windows-gnu -O2 -s -Wl,--subsystem,windows \
        -Wall -Wextra \
        main.c app_res.res -o "$OUT" -lshell32 -ladvapi32 -lgdi32 -luser32 -lcomctl32 -lgdiplus
fi
echo "built: $OUT ($(stat -c%s "$OUT") bytes)"
file "$OUT"
