// ============================================================================
// TinyInflate.hpp — Minimal Zero-Dependency RFC 1951 Inflater + CRC-32 (C++17)
//
// Format "OZ01" (.zdict):
//   [0..3]   Magic "OZ01"
//   [4..7]   uint32_t LE uncompressed byte length
//   [8..11]  uint32_t LE IEEE 802.3 CRC-32 of uncompressed data
//   [12..]   Raw DEFLATE stream (zlib wbits=-15)
//
// Safety guarantees:
//   - Zero raw malloc/new (stack arrays + std::vector/std::string RAII only)
//   - Strict bounds checking on every input bit/byte, Huffman table, RLE, and LZ77 copy
//   - Rejects truncated streams, invalid symbols, oversubscribed trees, bad distances,
//     oversized outputs (maxSize cap), and CRC-32 / size mismatches
// ============================================================================
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace opencc_ee {

// Standard IEEE 802.3 CRC-32 (polynomial 0xEDB88320)
inline uint32_t Crc32(const uint8_t* data, size_t len) {
    static const std::array<uint32_t, 256> kTable = []() {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) {
                c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            }
            t[i] = c;
        }
        return t;
    }();

    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc = kTable[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
    }
    return crc ^ 0xFFFFFFFFu;
}

namespace tiny_inflate_detail {

static constexpr unsigned kMaxBits = 15;
static constexpr unsigned kFastBits = 10;
static constexpr unsigned kFastSize = 1u << kFastBits;
static constexpr unsigned kFastMask = kFastSize - 1u;

struct BitReader {
    const uint8_t* data;
    size_t len;
    size_t pos;
    uint64_t bitBuf;
    unsigned bitCount;

    BitReader(const uint8_t* d, size_t l)
        : data(d), len(l), pos(0), bitBuf(0), bitCount(0) {}

    inline void Refill() {
        while (bitCount <= 56 && pos < len) {
            bitBuf |= static_cast<uint64_t>(data[pos++]) << bitCount;
            bitCount += 8;
        }
    }

    inline bool ReadBits(unsigned n, uint32_t& out) {
        if (n == 0) {
            out = 0;
            return true;
        }
        if (bitCount < n) {
            Refill();
            if (bitCount < n) return false;
        }
        out = static_cast<uint32_t>(bitBuf & ((1ULL << n) - 1ULL));
        bitBuf >>= n;
        bitCount -= n;
        return true;
    }

    inline void AlignToByte() {
        unsigned drop = bitCount & 7u;
        bitBuf >>= drop;
        bitCount -= drop;
    }

    inline bool ReadBytes(uint8_t* dst, size_t n) {
        // Consume any whole bytes already sitting in bitBuf first
        while (n > 0 && bitCount >= 8) {
            *dst++ = static_cast<uint8_t>(bitBuf & 0xFFu);
            bitBuf >>= 8;
            bitCount -= 8;
            --n;
        }
        if (n == 0) return true;
        if (n > len - pos) return false;
        std::memcpy(dst, data + pos, n);
        pos += n;
        return true;
    }

    inline bool AppendRawBytes(std::string& out, size_t n, size_t maxSize) {
        if (n > maxSize - out.size()) return false;
        size_t oldSize = out.size();
        out.resize(oldSize + n);
        uint8_t* dst = reinterpret_cast<uint8_t*>(&out[oldSize]);
        if (!ReadBytes(dst, n)) {
            out.resize(oldSize);
            return false;
        }
        return true;
    }
};

struct HuffTable {
    // Fast lookup entry: low 9 bits = symbol, bits 9..13 = code length (0 = invalid)
    std::array<uint16_t, kFastSize> fast{};
    std::array<uint16_t, kMaxBits + 1> count{};
    std::array<uint16_t, kMaxBits + 1> firstCode{};
    std::array<uint16_t, kMaxBits + 1> firstSym{};
    std::vector<uint16_t> symbols;
    unsigned maxLen = 0;

    static inline uint32_t ReverseBits(uint32_t code, unsigned n) {
        uint32_t r = 0;
        for (unsigned i = 0; i < n; ++i) {
            r = (r << 1) | (code & 1u);
            code >>= 1;
        }
        return r;
    }

    bool Build(const uint8_t* lengths, size_t numSyms) {
        fast.fill(0);
        count.fill(0);
        firstCode.fill(0);
        firstSym.fill(0);
        maxLen = 0;

        for (size_t i = 0; i < numSyms; ++i) {
            if (lengths[i] > kMaxBits) return false;
            if (lengths[i] > 0) {
                ++count[lengths[i]];
                if (lengths[i] > maxLen) maxLen = lengths[i];
            }
        }

        if (maxLen == 0) {
            // Empty tree is invalid for lit/len; allowed only when caller handles it (e.g. empty dist)
            symbols.clear();
            return true;
        }

        // Verify tree is not oversubscribed (allow incomplete single-symbol distance trees)
        int32_t left = 1;
        for (unsigned bits = 1; bits <= kMaxBits; ++bits) {
            left <<= 1;
            left -= static_cast<int32_t>(count[bits]);
            if (left < 0) return false;
        }

        std::array<uint16_t, kMaxBits + 1> nextCode{};
        uint16_t code = 0;
        uint16_t symOffset = 0;
        for (unsigned bits = 1; bits <= kMaxBits; ++bits) {
            code = static_cast<uint16_t>((code + count[bits - 1]) << 1);
            nextCode[bits] = code;
            firstCode[bits] = code;
            firstSym[bits] = symOffset;
            symOffset = static_cast<uint16_t>(symOffset + count[bits]);
        }

        symbols.assign(symOffset, 0);
        for (size_t sym = 0; sym < numSyms; ++sym) {
            unsigned len = lengths[sym];
            if (len == 0) continue;
            uint16_t c = nextCode[len]++;
            uint16_t idx = static_cast<uint16_t>(firstSym[len] + (c - firstCode[len]));
            symbols[idx] = static_cast<uint16_t>(sym);

            if (len <= kFastBits) {
                uint32_t rev = ReverseBits(c, len);
                uint16_t entry = static_cast<uint16_t>((len << 9) | static_cast<uint16_t>(sym));
                uint32_t step = 1u << len;
                for (uint32_t slot = rev; slot < kFastSize; slot += step) {
                    fast[slot] = entry;
                }
            }
        }
        return true;
    }

    inline bool Decode(BitReader& br, uint32_t& outSym) const {
        if (maxLen == 0) return false;
        if (br.bitCount < kMaxBits) br.Refill();
        if (br.bitCount == 0) return false;

        uint32_t peek = static_cast<uint32_t>(br.bitBuf & kFastMask);
        uint16_t entry = fast[peek];
        if (entry != 0) {
            unsigned len = (entry >> 9) & 0x1Fu;
            if (len <= br.bitCount) {
                br.bitBuf >>= len;
                br.bitCount -= len;
                outSym = entry & 0x1FFu;
                return true;
            }
            return false; // truncated stream
        }

        // Slow canonical fallback for codes of length 11..15 (LSB-first stream)
        uint32_t code = 0;
        for (unsigned len = 1; len <= maxLen; ++len) {
            if (br.bitCount == 0) {
                br.Refill();
                if (br.bitCount == 0) return false;
            }
            code = (code << 1) | static_cast<uint32_t>(br.bitBuf & 1ULL);
            br.bitBuf >>= 1;
            --br.bitCount;
            uint32_t cnt = count[len];
            uint32_t fc = firstCode[len];
            if (code >= fc && (code - fc) < cnt) {
                outSym = symbols[firstSym[len] + (code - fc)];
                return true;
            }
        }
        return false;
    }
};

} // namespace tiny_inflate_detail

inline bool InflateRawDeflate(const uint8_t* src,
                              size_t srcLen,
                              std::string& out,
                              size_t expectedSize,
                              size_t maxSize = 64u * 1024u * 1024u) {
    using namespace tiny_inflate_detail;

    out.clear();
    if (expectedSize > maxSize) return false;
    if (!src && srcLen > 0) return false;
    if (expectedSize > 0) out.reserve(expectedSize);

    static const uint16_t kLenBase[29] = {
        3, 4, 5, 6, 7, 8, 9, 10,
        11, 13, 15, 17, 19, 23, 27, 31,
        35, 43, 51, 59, 67, 83, 99, 115,
        131, 163, 195, 227, 258
    };
    static const uint8_t kLenExtra[29] = {
        0, 0, 0, 0, 0, 0, 0, 0,
        1, 1, 1, 1, 2, 2, 2, 2,
        3, 3, 3, 3, 4, 4, 4, 4,
        5, 5, 5, 5, 0
    };
    static const uint16_t kDistBase[30] = {
        1, 2, 3, 4, 5, 7, 9, 13,
        17, 25, 33, 49, 65, 97, 129, 193,
        257, 385, 513, 769, 1025, 1537, 2049, 3073,
        4097, 6145, 8193, 12289, 16385, 24577
    };
    static const uint8_t kDistExtra[30] = {
        0, 0, 0, 0, 1, 1, 2, 2,
        3, 3, 4, 4, 5, 5, 6, 6,
        7, 7, 8, 8, 9, 9, 10, 10,
        11, 11, 12, 12, 13, 13
    };
    static const uint8_t kCodeLenOrder[19] = {
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
    };

    BitReader br(src, srcLen);
    HuffTable litTable;
    HuffTable distTable;
    HuffTable codeLenTable;

    uint32_t bfinal = 0;
    do {
        uint32_t btype = 0;
        if (!br.ReadBits(1, bfinal) || !br.ReadBits(2, btype)) return false;

        if (btype == 0) {
            // Stored (uncompressed) block
            br.AlignToByte();
            uint8_t hdr[4] = {};
            if (!br.ReadBytes(hdr, 4)) return false;
            uint32_t blockLen = static_cast<uint32_t>(hdr[0]) | (static_cast<uint32_t>(hdr[1]) << 8);
            uint32_t blockNLen = static_cast<uint32_t>(hdr[2]) | (static_cast<uint32_t>(hdr[3]) << 8);
            if (blockLen != ((~blockNLen) & 0xFFFFu)) return false;
            if (!br.AppendRawBytes(out, blockLen, maxSize)) return false;
            continue;
        }

        if (btype == 1) {
            // Fixed Huffman codes (RFC 1951 Section 3.2.6)
            uint8_t litLens[288];
            for (int i = 0; i <= 143; ++i) litLens[i] = 8;
            for (int i = 144; i <= 255; ++i) litLens[i] = 9;
            for (int i = 256; i <= 279; ++i) litLens[i] = 7;
            for (int i = 280; i <= 287; ++i) litLens[i] = 8;
            uint8_t distLens[32];
            for (int i = 0; i < 32; ++i) distLens[i] = 5;
            if (!litTable.Build(litLens, 288) || !distTable.Build(distLens, 32)) return false;
        } else if (btype == 2) {
            // Dynamic Huffman codes (RFC 1951 Section 3.2.7)
            uint32_t hlitRaw = 0, hdistRaw = 0, hclenRaw = 0;
            if (!br.ReadBits(5, hlitRaw) || !br.ReadBits(5, hdistRaw) || !br.ReadBits(4, hclenRaw)) {
                return false;
            }
            size_t hlit = static_cast<size_t>(hlitRaw) + 257u;
            size_t hdist = static_cast<size_t>(hdistRaw) + 1u;
            size_t hclen = static_cast<size_t>(hclenRaw) + 4u;
            if (hlit > 286u || hdist > 30u || hclen > 19u) return false;

            uint8_t clLens[19] = {};
            for (size_t i = 0; i < hclen; ++i) {
                uint32_t v = 0;
                if (!br.ReadBits(3, v)) return false;
                clLens[kCodeLenOrder[i]] = static_cast<uint8_t>(v);
            }
            if (!codeLenTable.Build(clLens, 19) || codeLenTable.maxLen == 0) return false;

            size_t totalCodes = hlit + hdist;
            uint8_t lengths[286 + 30] = {};
            size_t idx = 0;
            while (idx < totalCodes) {
                uint32_t sym = 0;
                if (!codeLenTable.Decode(br, sym)) return false;
                if (sym < 16u) {
                    lengths[idx++] = static_cast<uint8_t>(sym);
                } else {
                    uint32_t extra = 0;
                    uint8_t val = 0;
                    size_t repeat = 0;
                    if (sym == 16u) {
                        if (idx == 0) return false;
                        if (!br.ReadBits(2, extra)) return false;
                        val = lengths[idx - 1];
                        repeat = static_cast<size_t>(extra) + 3u;
                    } else if (sym == 17u) {
                        if (!br.ReadBits(3, extra)) return false;
                        val = 0;
                        repeat = static_cast<size_t>(extra) + 3u;
                    } else if (sym == 18u) {
                        if (!br.ReadBits(7, extra)) return false;
                        val = 0;
                        repeat = static_cast<size_t>(extra) + 11u;
                    } else {
                        return false;
                    }
                    if (repeat > totalCodes - idx) return false;
                    for (size_t k = 0; k < repeat; ++k) lengths[idx++] = val;
                }
            }
            if (lengths[256] == 0) return false; // End-of-block symbol must be present
            if (!litTable.Build(lengths, hlit) || litTable.maxLen == 0) return false;
            if (!distTable.Build(lengths + hlit, hdist)) return false;
        } else {
            return false; // BTYPE == 3 is reserved/invalid
        }

        // Decode Huffman symbol stream
        while (true) {
            uint32_t sym = 0;
            if (!litTable.Decode(br, sym)) return false;
            if (sym < 256u) {
                if (out.size() >= maxSize) return false;
                out.push_back(static_cast<char>(sym));
            } else if (sym == 256u) {
                break; // End of block
            } else {
                if (sym > 285u) return false; // 286..287 are invalid in RFC 1951
                unsigned lenIdx = sym - 257u;
                uint32_t lenExtra = 0;
                if (!br.ReadBits(kLenExtra[lenIdx], lenExtra)) return false;
                size_t matchLen = static_cast<size_t>(kLenBase[lenIdx]) + static_cast<size_t>(lenExtra);

                uint32_t distSym = 0;
                if (!distTable.Decode(br, distSym)) return false;
                if (distSym >= 30u) return false; // 30..31 are invalid in RFC 1951
                uint32_t distExtra = 0;
                if (!br.ReadBits(kDistExtra[distSym], distExtra)) return false;
                size_t dist = static_cast<size_t>(kDistBase[distSym]) + static_cast<size_t>(distExtra);

                if (dist == 0 || dist > out.size()) return false;
                if (matchLen > maxSize - out.size()) return false;

                size_t srcPos = out.size() - dist;
                size_t dstPos = out.size();
                out.resize(dstPos + matchLen);
                // Byte-by-byte copy handles overlapping matches (dist < matchLen) cleanly with zero UB
                for (size_t k = 0; k < matchLen; ++k) {
                    out[dstPos + k] = out[srcPos + k];
                }
            }
        }
    } while (bfinal == 0);

    return true;
}

inline bool DecompressZDict(const char* data, size_t len, std::string& out,
                            size_t maxSize = 64u * 1024u * 1024u) {
    out.clear();
    if (!data || len == 0) return true;

    // Raw uncompressed fallback (useful when passing plain UTF-8 .txt buffers directly in tests)
    if (len < 12 || std::memcmp(data, "OZ01", 4) != 0) {
        if (len > maxSize) return false;
        out.assign(data, len);
        return true;
    }

    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(data);
    auto readU32LE = [](const uint8_t* p) -> uint32_t {
        return static_cast<uint32_t>(p[0]) |
               (static_cast<uint32_t>(p[1]) << 8) |
               (static_cast<uint32_t>(p[2]) << 16) |
               (static_cast<uint32_t>(p[3]) << 24);
    };

    uint32_t origSize = readU32LE(bytes + 4);
    uint32_t storedCrc = readU32LE(bytes + 8);
    if (origSize > maxSize) return false;

    if (!InflateRawDeflate(bytes + 12, len - 12, out, origSize, maxSize)) {
        out.clear();
        return false;
    }
    if (out.size() != origSize) {
        out.clear();
        return false;
    }
    uint32_t actualCrc = Crc32(reinterpret_cast<const uint8_t*>(out.data()), out.size());
    if (actualCrc != storedCrc) {
        out.clear();
        return false;
    }
    return true;
}

} // namespace opencc_ee
