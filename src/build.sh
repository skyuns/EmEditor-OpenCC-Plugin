#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

echo "=== Packing built-in OpenCC dictionaries (OZ01 raw DEFLATE) ==="
python3 pack_dicts.py

build_one() {
    local MODE="$1"
    local OUT_DLL="$2"
    local RES_FILE="${OUT_DLL%.dll}.res"

    echo "=== Building ${OUT_DLL} (${MODE}) ==="
    x86_64-w64-mingw32-windres --codepage=65001 -D"${MODE}" OpenCC_Plugin.rc -O coff -o "${RES_FILE}"
    x86_64-w64-mingw32-g++ \
        -O3 -std=c++17 -Wall -Wextra -D"${MODE}" \
        -shared -mwindows -static -static-libgcc -static-libstdc++ \
        -Wl,--enable-stdcall-fixup -Wl,--kill-at -Wl,--gc-sections -s \
        OpenCC_Plugin.cpp "${RES_FILE}" exports.def \
        -o "../${OUT_DLL}" \
        -luser32 -lkernel32 -ladvapi32
    rm -f "${RES_FILE}"
    ls -lh "../${OUT_DLL}"
    echo "--- DLL Dependencies (${OUT_DLL}) ---"
    x86_64-w64-mingw32-objdump -p "../${OUT_DLL}" | grep "DLL Name:"
    echo "--- Export Table (${OUT_DLL}) ---"
    x86_64-w64-mingw32-objdump -p "../${OUT_DLL}" | awk '/\[Ordinal\/Name Pointer\] Table/,/^$/'
}

build_one "OPENCC_MODE_T2S" "OpenCC_T2S.dll"
build_one "OPENCC_MODE_S2T" "OpenCC_S2T.dll"
