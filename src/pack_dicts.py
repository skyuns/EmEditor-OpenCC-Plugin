#!/usr/bin/env python3
"""Compress built-in OpenCC .txt dictionaries into OZ01 raw-DEFLATE .zdict files."""
import os
import struct
import zlib

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
DICT_DIR = os.path.normpath(os.path.join(SCRIPT_DIR, "..", "dict_builtin"))
OUT_DIR = os.path.join(SCRIPT_DIR, "gen_dicts")

DICTS = [
    "TSPhrases.txt",
    "TSCharacters.txt",
    "STPhrases.txt",
    "STPhrases_GeneratedFromRegionalPhrases.txt",
    "STCharacters.txt",
    "TWVariants.txt",
    "TWVariantsPhrases.txt",
    "TWVariantsRevPhrases.txt",
    "TWPhrases.txt",
    "TWPhrasesRev.txt",
]


def pack_file(src_path: str, dst_path: str) -> tuple[int, int]:
    with open(src_path, "rb") as f:
        raw = f.read()
    crc = zlib.crc32(raw) & 0xFFFFFFFF
    comp = zlib.compressobj(level=9, method=zlib.DEFLATED, wbits=-15)
    payload = comp.compress(raw) + comp.flush()
    header = b"OZ01" + struct.pack("<II", len(raw), crc)
    with open(dst_path, "wb") as f:
        f.write(header)
        f.write(payload)
    return len(raw), len(header) + len(payload)


def main() -> None:
    os.makedirs(OUT_DIR, exist_ok=True)
    total_raw = 0
    total_packed = 0
    for fn in DICTS:
        src = os.path.join(DICT_DIR, fn)
        stem = os.path.splitext(fn)[0]
        dst = os.path.join(OUT_DIR, stem + ".zdict")
        raw_sz, packed_sz = pack_file(src, dst)
        total_raw += raw_sz
        total_packed += packed_sz
        ratio = (packed_sz * 100.0 / raw_sz) if raw_sz else 0.0
        print(f"  {fn:28s} {raw_sz:>9,} -> {packed_sz:>9,} bytes ({ratio:5.1f}%)")
    total_ratio = (total_packed * 100.0 / total_raw) if total_raw else 0.0
    print(f"TOTAL: {total_raw:,} -> {total_packed:,} bytes ({total_ratio:.1f}%)")


if __name__ == "__main__":
    main()
