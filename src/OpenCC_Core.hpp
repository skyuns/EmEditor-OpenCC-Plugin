// ============================================================================
// OpenCC_Core.hpp — Minimal High-Speed Multi-Threaded OpenCC Engine (C++17)
//
// Aligned with official BYVoid/OpenCC (commit 553a897):
//   - Single-pass pre-merged conversion tables (S2TW / TW2S / S2T / T2S)
//   - Two-stage per-segment alignment for s2twp_jieba / tw2sp_jieba when enabled
//   - Compact O(1) CJK Compatibility Ideographs table (Compat_Table.hpp)
//     with optional dictionary/CJK_Compatibility_Ideographs.txt override
//   - Official standard Jieba segmentation (pure cppjieba log(freq/sum),
//     median_weight default for user.dict.utf8, 4-state HMM Viterbi)
//   - Optional Macro Logic mode (Mode 2): ContextLogic / PhraseLogic / VisionLogic
//     + built-in Macro Block B/E ported from BoostCVT_Core.hpp
//   - Portable Win32 CreateThread (MSVC + MinGW-w64) / Linux std::thread
// ============================================================================
#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <exception>
#include <fstream>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <list>
#include <unordered_set>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/stat.h>
#include <thread>
#endif

#include "Compat_Table.hpp"

namespace opencc_ee {

// ============================================================================
// 1. Portable Thread Execution (Zero libwinpthread dependency on Windows)
// ============================================================================
inline void ParallelFor(int count, int maxThreads, const std::function<void(int)>& fn) {
    if (count <= 0) return;
    if (count == 1 || maxThreads <= 1) {
        for (int i = 0; i < count; ++i) fn(i);
        return;
    }
    int workers = (count < maxThreads) ? count : maxThreads;
    std::mutex errMutex;
    std::exception_ptr firstErr;
    std::atomic<bool> failed{false};
    auto recordErr = [&](std::exception_ptr ep) {
        failed.store(true, std::memory_order_release);
        std::lock_guard<std::mutex> lk(errMutex);
        if (!firstErr) firstErr = std::move(ep);
    };
#ifdef _WIN32
    struct TaskCtx {
        const std::function<void(int)>* fn;
        std::atomic<int> nextIdx{0};
        int count;
        std::atomic<bool>* failed;
        std::mutex* errMutex;
        std::exception_ptr* firstErr;
        static DWORD WINAPI Run(LPVOID param) {
            TaskCtx* c = static_cast<TaskCtx*>(param);
            try {
                while (!c->failed->load(std::memory_order_acquire)) {
                    int idx = c->nextIdx.fetch_add(1, std::memory_order_relaxed);
                    if (idx >= c->count) break;
                    (*c->fn)(idx);
                }
            } catch (...) {
                c->failed->store(true, std::memory_order_release);
                std::lock_guard<std::mutex> lk(*c->errMutex);
                if (!*c->firstErr) *c->firstErr = std::current_exception();
            }
            return 0;
        }
    };
    TaskCtx ctx;
    ctx.fn = &fn;
    ctx.count = count;
    ctx.failed = &failed;
    ctx.errMutex = &errMutex;
    ctx.firstErr = &firstErr;

    std::vector<HANDLE> handles;
    handles.reserve(static_cast<size_t>(workers - 1));
    for (int w = 1; w < workers; ++w) {
        HANDLE h = CreateThread(nullptr, 0, &TaskCtx::Run, &ctx, 0, nullptr);
        if (h) handles.push_back(h);
    }
    TaskCtx::Run(&ctx);
    if (!handles.empty()) {
        WaitForMultipleObjects(static_cast<DWORD>(handles.size()), handles.data(), TRUE, INFINITE);
        for (HANDLE h : handles) CloseHandle(h);
    }
    (void)recordErr;
#else
    std::atomic<int> nextIdx{0};
    auto workerFn = [&]() {
        try {
            while (!failed.load(std::memory_order_acquire)) {
                int idx = nextIdx.fetch_add(1, std::memory_order_relaxed);
                if (idx >= count) break;
                fn(idx);
            }
        } catch (...) {
            recordErr(std::current_exception());
        }
    };
    std::vector<std::thread> threads;
    threads.reserve(static_cast<size_t>(workers - 1));
    try {
        for (int w = 1; w < workers; ++w) threads.emplace_back(workerFn);
    } catch (...) {
        recordErr(std::current_exception());
    }
    workerFn();
    for (auto& t : threads) {
        if (t.joinable()) t.join();
    }
#endif
    if (firstErr) std::rethrow_exception(firstErr);
}

inline void ParallelWorkers(int workers, const std::function<void(int)>& fn) {
    if (workers <= 1) {
        fn(0);
        return;
    }
    std::mutex errMutex;
    std::exception_ptr firstErr;
    auto recordErr = [&](std::exception_ptr ep) {
        std::lock_guard<std::mutex> lk(errMutex);
        if (!firstErr) firstErr = std::move(ep);
    };
#ifdef _WIN32
    struct WorkerArg {
        const std::function<void(int)>* fn;
        int id;
        std::mutex* errMutex;
        std::exception_ptr* firstErr;
        static DWORD WINAPI Run(LPVOID p) {
            WorkerArg* a = static_cast<WorkerArg*>(p);
            try {
                (*a->fn)(a->id);
            } catch (...) {
                std::lock_guard<std::mutex> lk(*a->errMutex);
                if (!*a->firstErr) *a->firstErr = std::current_exception();
            }
            return 0;
        }
    };
    std::vector<WorkerArg> args(static_cast<size_t>(workers));
    std::vector<HANDLE> handles;
    handles.reserve(static_cast<size_t>(workers - 1));
    for (int w = 1; w < workers; ++w) {
        args[w].fn = &fn;
        args[w].id = w;
        args[w].errMutex = &errMutex;
        args[w].firstErr = &firstErr;
        HANDLE h = CreateThread(nullptr, 0, &WorkerArg::Run, &args[w], 0, nullptr);
        if (h) handles.push_back(h);
        else {
            // Fallback: run inline on caller if OS refused thread creation
            args[w].errMutex = &errMutex;
            args[w].firstErr = &firstErr;
            WorkerArg::Run(&args[w]);
        }
    }
    args[0].fn = &fn;
    args[0].id = 0;
    args[0].errMutex = &errMutex;
    args[0].firstErr = &firstErr;
    WorkerArg::Run(&args[0]);
    if (!handles.empty()) {
        WaitForMultipleObjects(static_cast<DWORD>(handles.size()), handles.data(), TRUE, INFINITE);
        for (HANDLE h : handles) CloseHandle(h);
    }
    (void)recordErr;
#else
    std::vector<std::thread> threads;
    threads.reserve(static_cast<size_t>(workers - 1));
    int spawned = 1;
    try {
        for (; spawned < workers; ++spawned) {
            int wid = spawned;
            threads.emplace_back([&, wid]() {
                try {
                    fn(wid);
                } catch (...) {
                    recordErr(std::current_exception());
                }
            });
        }
    } catch (...) {
        recordErr(std::current_exception());
    }
    try {
        fn(0);
    } catch (...) {
        recordErr(std::current_exception());
    }
    for (auto& t : threads) {
        if (t.joinable()) t.join();
    }
#endif
    if (firstErr) std::rethrow_exception(firstErr);
}

// ============================================================================
// 2. UTF-8 <-> UTF-16LE (char16_t) & String Helpers
// ============================================================================
inline std::u16string Utf8ToUtf16(const char* data, size_t len) {
    std::u16string out;
    if (!data || len == 0) return out;
    size_t i = 0;
    // Strip UTF-8 BOM if present
    if (len >= 3 &&
        static_cast<unsigned char>(data[0]) == 0xEF &&
        static_cast<unsigned char>(data[1]) == 0xBB &&
        static_cast<unsigned char>(data[2]) == 0xBF) {
        i = 3;
    }
    out.reserve(len - i);
    while (i < len) {
        unsigned char c = static_cast<unsigned char>(data[i]);
        uint32_t cp = 0;
        size_t adv = 1;
        if (c < 0x80) {
            cp = c;
            adv = 1;
        } else if ((c & 0xE0) == 0xC0 && i + 1 < len) {
            cp = ((c & 0x1Fu) << 6) | (static_cast<unsigned char>(data[i + 1]) & 0x3Fu);
            adv = 2;
        } else if ((c & 0xF0) == 0xE0 && i + 2 < len) {
            cp = ((c & 0x0Fu) << 12) |
                 ((static_cast<unsigned char>(data[i + 1]) & 0x3Fu) << 6) |
                 (static_cast<unsigned char>(data[i + 2]) & 0x3Fu);
            adv = 3;
        } else if ((c & 0xF8) == 0xF0 && i + 3 < len) {
            cp = ((c & 0x07u) << 18) |
                 ((static_cast<unsigned char>(data[i + 1]) & 0x3Fu) << 12) |
                 ((static_cast<unsigned char>(data[i + 2]) & 0x3Fu) << 6) |
                 (static_cast<unsigned char>(data[i + 3]) & 0x3Fu);
            adv = 4;
        } else {
            cp = 0xFFFD;
            adv = 1;
        }
        i += adv;
        if (cp <= 0xFFFF) {
            out.push_back(static_cast<char16_t>(cp));
        } else if (cp <= 0x10FFFF) {
            uint32_t v = cp - 0x10000;
            out.push_back(static_cast<char16_t>(0xD800 + (v >> 10)));
            out.push_back(static_cast<char16_t>(0xDC00 + (v & 0x3FF)));
        } else {
            out.push_back(static_cast<char16_t>(0xFFFD));
        }
    }
    return out;
}

inline std::u16string Utf8ToUtf16(const std::string& s) {
    return Utf8ToUtf16(s.data(), s.size());
}

// Strict UTF-8 -> UTF-16 for EXTERNAL dictionary files. Returns false (and
// clears out) on any invalid sequence: stray/invalid continuation bytes,
// overlong encodings, UTF-8-encoded surrogates (CESU-8), code points above
// U+10FFFF, or a truncated final sequence. A leading UTF-8 BOM is allowed.
inline bool Utf8ToUtf16Strict(const char* data, size_t len, std::u16string& out) {
    out.clear();
    if (len == 0) return true;
    if (!data) return false;
    size_t i = 0;
    if (len >= 3 &&
        static_cast<unsigned char>(data[0]) == 0xEF &&
        static_cast<unsigned char>(data[1]) == 0xBB &&
        static_cast<unsigned char>(data[2]) == 0xBF) {
        i = 3;
    }
    out.reserve(len - i);
    auto cont = [&](size_t k) -> int {
        if (k >= len) return -1;
        unsigned char c = static_cast<unsigned char>(data[k]);
        return (c >= 0x80 && c <= 0xBF) ? static_cast<int>(c & 0x3F) : -1;
    };
    while (i < len) {
        unsigned char c = static_cast<unsigned char>(data[i]);
        uint32_t cp = 0;
        size_t adv = 0;
        if (c < 0x80) {
            cp = c; adv = 1;
        } else if (c >= 0xC2 && c <= 0xDF) {
            int c1 = cont(i + 1);
            if (c1 < 0) { out.clear(); return false; }
            cp = (static_cast<uint32_t>(c & 0x1F) << 6) | static_cast<uint32_t>(c1);
            adv = 2;
        } else if (c >= 0xE0 && c <= 0xEF) {
            int c1 = cont(i + 1), c2 = cont(i + 2);
            if (c1 < 0 || c2 < 0) { out.clear(); return false; }
            cp = (static_cast<uint32_t>(c & 0x0F) << 12) |
                 (static_cast<uint32_t>(c1) << 6) | static_cast<uint32_t>(c2);
            // Overlong (< U+0800) and surrogates U+D800..U+DFFF are invalid.
            if (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF)) { out.clear(); return false; }
            adv = 3;
        } else if (c >= 0xF0 && c <= 0xF4) {
            int c1 = cont(i + 1), c2 = cont(i + 2), c3 = cont(i + 3);
            if (c1 < 0 || c2 < 0 || c3 < 0) { out.clear(); return false; }
            cp = (static_cast<uint32_t>(c & 0x07) << 18) |
                 (static_cast<uint32_t>(c1) << 12) |
                 (static_cast<uint32_t>(c2) << 6) | static_cast<uint32_t>(c3);
            if (cp < 0x10000 || cp > 0x10FFFF) { out.clear(); return false; }
            adv = 4;
        } else {
            // 0x80..0xC1 (stray continuation / overlong lead) and 0xF5..0xFF.
            out.clear();
            return false;
        }
        i += adv;
        if (cp <= 0xFFFF) {
            out.push_back(static_cast<char16_t>(cp));
        } else {
            uint32_t v = cp - 0x10000;
            out.push_back(static_cast<char16_t>(0xD800 + (v >> 10)));
            out.push_back(static_cast<char16_t>(0xDC00 + (v & 0x3FF)));
        }
    }
    return true;
}

inline std::string Utf16ToUtf8(const char16_t* data, size_t len) {
    std::string out;
    out.reserve(len * 2);
    size_t i = 0;
    while (i < len) {
        uint32_t cp = data[i];
        if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < len) {
            uint32_t lo = data[i + 1];
            if (lo >= 0xDC00 && lo <= 0xDFFF) {
                cp = 0x10000 + (((cp - 0xD800) << 10) | (lo - 0xDC00));
                ++i;
            }
        }
        ++i;
        if (cp < 0x80) {
            out.push_back(static_cast<char>(cp));
        } else if (cp < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }
    return out;
}

inline bool IsWs(char16_t c) {
    return c == u' ' || c == u'\t' || c == u'\r' || c == u'\n';
}

inline std::u16string TrimUtf16(const std::u16string& s) {
    size_t a = 0, b = s.size();
    while (a < b && IsWs(s[a])) ++a;
    while (b > a && IsWs(s[b - 1])) --b;
    return (a == 0 && b == s.size()) ? s : s.substr(a, b - a);
}

inline void AppendCodePointU16(std::u16string& out, uint32_t cp) {
    if (cp <= 0xFFFF) {
        out.push_back(static_cast<char16_t>(cp));
    } else if (cp <= 0x10FFFF) {
        uint32_t v = cp - 0x10000;
        out.push_back(static_cast<char16_t>(0xD800 + (v >> 10)));
        out.push_back(static_cast<char16_t>(0xDC00 + (v & 0x3FF)));
    }
}

inline void AppendCodePointU16(std::vector<char16_t>& out, uint32_t cp) {
    if (cp <= 0xFFFF) {
        out.push_back(static_cast<char16_t>(cp));
    } else if (cp <= 0x10FFFF) {
        uint32_t v = cp - 0x10000;
        out.push_back(static_cast<char16_t>(0xD800 + (v >> 10)));
        out.push_back(static_cast<char16_t>(0xDC00 + (v & 0x3FF)));
    }
}

inline bool ParseAsciiDouble(const char16_t* p, size_t n, double& outVal) {
    if (n == 0) return false;
    char buf[64];
    if (n >= sizeof(buf)) return false;
    for (size_t i = 0; i < n; ++i) {
        char16_t c = p[i];
        if (c > 127) return false;
        buf[i] = static_cast<char>(c);
    }
    buf[n] = '\0';
    char* end = nullptr;
    double v = std::strtod(buf, &end);
    if (end == buf) return false;
    outVal = v;
    return true;
}

inline std::u16string JoinPath(const std::u16string& dir, const std::u16string& name) {
    if (dir.empty()) return name;
    char16_t last = dir.back();
    if (last == u'\\' || last == u'/') return dir + name;
#ifdef _WIN32
    return dir + u"\\" + name;
#else
    return dir + u"/" + name;
#endif
}

inline bool FileExistsAndTime(const std::u16string& path, uint64_t& outMtime) {
    outMtime = 0;
#ifdef _WIN32
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (!GetFileAttributesExW(reinterpret_cast<LPCWSTR>(path.c_str()), GetFileExInfoStandard, &fad)) {
        return false;
    }
    if (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return false;
    ULARGE_INTEGER uli;
    uli.LowPart = fad.ftLastWriteTime.dwLowDateTime;
    uli.HighPart = fad.ftLastWriteTime.dwHighDateTime;
    outMtime = uli.QuadPart;
    return true;
#else
    std::string p8 = Utf16ToUtf8(path.data(), path.size());
    struct stat st;
    if (stat(p8.c_str(), &st) != 0) return false;
    if (!S_ISREG(st.st_mode)) return false;
    outMtime = static_cast<uint64_t>(st.st_mtime) * 1000000000ULL +
               static_cast<uint64_t>(st.st_mtim.tv_nsec);
    return true;
#endif
}

// Reads an external dictionary file with strict UTF-8 validation.
// Returns false when the file cannot be read OR is not valid UTF-8;
// *outInvalidUtf8 (when given) is set true only for the format error,
// so callers can forbid conversion instead of silently using garbled data.
inline bool ReadUtf8FileToUtf16Strict(const std::u16string& path, std::u16string& out,
                                      bool* outInvalidUtf8 = nullptr) {
    out.clear();
    if (outInvalidUtf8) *outInvalidUtf8 = false;
#ifdef _WIN32
    HANDLE h = CreateFileW(reinterpret_cast<LPCWSTR>(path.c_str()), GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz;
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart < 0) {
        CloseHandle(h);
        return false;
    }
    size_t byteLen = static_cast<size_t>(sz.QuadPart);
    std::string raw(byteLen, '\0');
    size_t totalRead = 0;
    while (totalRead < byteLen) {
        DWORD chunk = static_cast<DWORD>(std::min<size_t>(byteLen - totalRead, 64 * 1024 * 1024));
        DWORD got = 0;
        if (!ReadFile(h, &raw[totalRead], chunk, &got, nullptr) || got == 0) break;
        totalRead += got;
    }
    CloseHandle(h);
    if (!Utf8ToUtf16Strict(raw.data(), totalRead, out)) {
        if (outInvalidUtf8) *outInvalidUtf8 = true;
        return false;
    }
    return true;
#else
    std::string p8 = Utf16ToUtf8(path.data(), path.size());
    std::ifstream ifs(p8, std::ios::binary | std::ios::ate);
    if (!ifs) return false;
    std::streamsize sz = ifs.tellg();
    if (sz < 0) return false;
    ifs.seekg(0, std::ios::beg);
    std::string raw(static_cast<size_t>(sz), '\0');
    if (sz > 0) ifs.read(&raw[0], sz);
    if (!Utf8ToUtf16Strict(raw.data(), raw.size(), out)) {
        if (outInvalidUtf8) *outInvalidUtf8 = true;
        return false;
    }
    return true;
#endif
}

// ============================================================================
// 3. Arena-Allocated Trie Node (Cache-Friendly, Zero Per-Node Destructor Overhead)
// ============================================================================
struct TrieNode;

struct ChildEntry {
    char16_t key = 0;
    TrieNode* node = nullptr;
};

struct ResolvedEntry {
    const char16_t* ptr = nullptr;
    uint32_t len = 0;
    uint32_t replCount = 0;
};

struct TrieNode {
    const char16_t* valuePtr = nullptr;    // 8 (off 0)
    uint64_t fastMask1 = 0;                // 8 (off 8)
    uint64_t fastMask2 = 0;                // 8 (off 16)
    double logFreq = -18.0;                // 8 (off 24)
    double macroJiebaScore = -18.0;        // 8 (off 32)
    union {
        TrieNode* singleNode;
        ChildEntry* ptr;
    };                                     // 8 (off 40)
    uint32_t count = 0;                    // 4 (off 48)
    uint32_t resolvedIdx = 0;              // 4 (off 52)
    uint16_t valueLen = 0;                 // 2 (off 56)
    uint16_t segFlags = 0;                 // 2 (off 58)
    char16_t singleKey = 0;                // 2 (off 60)
    uint8_t mode = 0;                      // 1 (off 62)
    uint8_t hashLog2 : 5;                  // 1 (off 63)
    uint8_t isJiebaWord : 1;
    uint8_t _padBits : 2;

    TrieNode() : singleNode(nullptr), hashLog2(0), isJiebaWord(0), _padBits(0) {}
    inline uint32_t HashCap() const { return hashLog2 ? (1u << hashLog2) : 0u; }
    inline bool HasValue() const { return valuePtr != nullptr; }
    inline bool HasChildren() const { return mode != 0; }

    inline TrieNode* FindChild(char16_t key) const {
        if (mode == 3) {
            uint32_t mask = (1u << hashLog2) - 1u;
            const ChildEntry* tbl = ptr;
            uint32_t slot = (static_cast<uint32_t>(key) ^ (static_cast<uint32_t>(key) >> 7)) & mask;
            while (true) {
                TrieNode* n = tbl[slot].node;
                if (!n) return nullptr;
                if (tbl[slot].key == key) return n;
                slot = (slot + 1) & mask;
            }
        }
        if (mode == 1) return (singleKey == key) ? singleNode : nullptr;
        if (mode == 2) {
            const ChildEntry* tbl = ptr;
            uint32_t cnt = count;
            if (tbl[0].key == key) return tbl[0].node;
            if (cnt > 1 && tbl[1].key == key) return tbl[1].node;
            if (cnt > 2 && tbl[2].key == key) return tbl[2].node;
            if (cnt > 3 && tbl[3].key == key) return tbl[3].node;
        }
        return nullptr;
    }

    inline void UpdateMask(char16_t ch) {
        fastMask1 |= (1ULL << (ch & 63));
        fastMask2 |= (1ULL << ((ch >> 6) & 63));
    }
};
static_assert(sizeof(TrieNode) == 64, "TrieNode must fit in exactly one 64-byte cache line");

class TrieArena {
public:
    static constexpr size_t kNodeSlabSize  = 8192;
    static constexpr size_t kEntrySlabSize = 16384;
    static constexpr size_t kCharSlabSize  = 65536;

    TrieArena() = default;
    TrieArena(const TrieArena&) = delete;
    TrieArena& operator=(const TrieArena&) = delete;
    TrieArena(TrieArena&&) = default;
    TrieArena& operator=(TrieArena&&) = default;

    TrieNode* AllocNode() {
        if (nodeSlabs_.empty() || nodeUsed_ >= kNodeSlabSize) {
            nodeSlabs_.emplace_back(new TrieNode[kNodeSlabSize]());
            nodeUsed_ = 0;
        }
        return &nodeSlabs_.back()[nodeUsed_++];
    }

    const char16_t* StoreString(const std::u16string& s) {
        if (s.empty()) return u"";
        size_t need = s.size() + 1;
        char16_t* dst = nullptr;
        if (need > kCharSlabSize) {
            largeCharBlocks_.emplace_back(new char16_t[need]);
            dst = largeCharBlocks_.back().get();
        } else {
            if (charSlabs_.empty() || need > kCharSlabSize - charUsed_) {
                charSlabs_.emplace_back(new char16_t[kCharSlabSize]);
                charUsed_ = 0;
            }
            dst = charSlabs_.back().get() + charUsed_;
            charUsed_ += need;
        }
        std::memcpy(dst, s.data(), s.size() * sizeof(char16_t));
        dst[s.size()] = 0;
        return dst;
    }

    ChildEntry* AllocEntries(size_t n) {
        if (n == 0) return nullptr;
        if (n > kEntrySlabSize) {
            largeEntryBlocks_.emplace_back(new ChildEntry[n]());
            return largeEntryBlocks_.back().get();
        }
        if (entrySlabs_.empty() || n > kEntrySlabSize - entryUsed_) {
            entrySlabs_.emplace_back(new ChildEntry[kEntrySlabSize]());
            entryUsed_ = 0;
        }
        ChildEntry* ptr = entrySlabs_.back().get() + entryUsed_;
        entryUsed_ += n;
        return ptr;
    }

    TrieNode* GetOrAddChild(TrieNode* parent, char16_t key) {
        parent->UpdateMask(key);
        if (parent->mode == 3) {
            uint32_t cap = parent->HashCap();
            uint32_t mask = cap - 1u;
            ChildEntry* tbl = parent->ptr;
            uint32_t slot = (static_cast<uint32_t>(key) ^ (static_cast<uint32_t>(key) >> 7)) & mask;
            while (true) {
                TrieNode* n = tbl[slot].node;
                if (!n) {
                    if (cap < 131072u &&
                        static_cast<uint64_t>(parent->count + 1u) * 4ULL >=
                            static_cast<uint64_t>(cap) * 3ULL) {
                        uint32_t newCap = cap * 2u;
                        ChildEntry* newTbl = AllocEntries(newCap);
                        uint32_t newMask = newCap - 1u;
                        for (uint32_t i = 0; i < cap; ++i) {
                            if (tbl[i].node) InsertHash(newTbl, newMask, tbl[i].key, tbl[i].node);
                        }
                        TrieNode* created = AllocNode();
                        InsertHash(newTbl, newMask, key, created);
                        parent->ptr = newTbl;
                        parent->hashLog2 = static_cast<uint8_t>(parent->hashLog2 + 1);
                        parent->count++;
                        return created;
                    }
                    TrieNode* created = AllocNode();
                    tbl[slot].key = key;
                    tbl[slot].node = created;
                    parent->count++;
                    return created;
                }
                if (tbl[slot].key == key) return n;
                slot = (slot + 1) & mask;
            }
        }
        if (parent->mode == 0) {
            TrieNode* created = AllocNode();
            parent->mode = 1;
            parent->count = 1;
            parent->singleKey = key;
            parent->singleNode = created;
            return created;
        }
        if (parent->mode == 1) {
            if (parent->singleKey == key) return parent->singleNode;
            ChildEntry* arr = AllocEntries(4);
            arr[0] = { parent->singleKey, parent->singleNode };
            TrieNode* created = AllocNode();
            arr[1] = { key, created };
            parent->mode = 2;
            parent->count = 2;
            parent->singleKey = 0;
            parent->singleNode = nullptr;
            parent->ptr = arr;
            return created;
        }
        // mode == 2
        ChildEntry* arr = parent->ptr;
        uint32_t cnt = parent->count;
        for (uint32_t i = 0; i < cnt; ++i) {
            if (arr[i].key == key) return arr[i].node;
        }
        if (cnt < 4) {
            TrieNode* created = AllocNode();
            arr[cnt] = { key, created };
            parent->count = cnt + 1;
            return created;
        }
        uint32_t cap = 8;
        ChildEntry* tbl = AllocEntries(cap);
        uint32_t mask = cap - 1;
        for (uint32_t i = 0; i < 4; ++i) InsertHash(tbl, mask, arr[i].key, arr[i].node);
        TrieNode* created = AllocNode();
        InsertHash(tbl, mask, key, created);
        parent->mode = 3;
        parent->hashLog2 = 3; // cap == 8
        parent->count = 5;
        parent->ptr = tbl;
        return created;
    }

private:
    static void InsertHash(ChildEntry* tbl, uint32_t mask, char16_t key, TrieNode* node) {
        uint32_t slot = (static_cast<uint32_t>(key) ^ (static_cast<uint32_t>(key) >> 7)) & mask;
        while (tbl[slot].node) slot = (slot + 1) & mask;
        tbl[slot].key = key;
        tbl[slot].node = node;
    }

    std::vector<std::unique_ptr<TrieNode[]>> nodeSlabs_;
    size_t nodeUsed_ = 0;

    std::vector<std::unique_ptr<ChildEntry[]>> entrySlabs_;
    std::vector<std::unique_ptr<ChildEntry[]>> largeEntryBlocks_;
    size_t entryUsed_ = 0;

    std::vector<std::unique_ptr<char16_t[]>> charSlabs_;
    std::vector<std::unique_ptr<char16_t[]>> largeCharBlocks_;
    size_t charUsed_ = 0;
};

// ============================================================================
// 4. HMM Model (Official Standard 4-State B=0, M=1, E=2, S=3)
// ============================================================================
struct HmmModel {
    double startP[4];
    double transP[16];
    std::vector<double> emitP[4];

    HmmModel() {
        for (int s = 0; s < 4; ++s) {
            startP[s] = -3.14e100;
            emitP[s].assign(65536, -3.14e100);
        }
        for (int i = 0; i < 16; ++i) transP[i] = -3.14e100;
    }
};

// ============================================================================
// 4b. Macro Logic Rule Extractor & Data Structures (ported from BoostCVT_Core.hpp)
// ============================================================================
class JseeStructureExtractor {
public:
    explicit JseeStructureExtractor(const std::u16string& text) : src_(text) {
        IndexConstants();
    }

    bool TryGetConstString(const std::u16string& name, std::u16string& value) const {
        auto it = values_.find(name);
        if (it == values_.end()) return false;
        size_t p = it->second;
        if (p >= src_.size() || (src_[p] != u'"' && src_[p] != u'\'')) return false;
        size_t end = SkipQuoted(p);
        if (end <= p + 1 || src_[end - 1] != src_[p]) return false;
        value = src_.substr(p + 1, end - p - 2);
        return true;
    }

    bool TryGetConstObjectBody(const std::u16string& name, std::u16string& body) const {
        auto it = values_.find(name);
        if (it == values_.end()) return false;
        size_t p = it->second;
        if (p >= src_.size() || src_[p] != u'{') return false;
        size_t end = MatchPair(p, u'{', u'}');
        if (end == std::u16string::npos) return false;
        body = src_.substr(p + 1, end - p - 1);
        return true;
    }

    bool TryGetConstSetBody(const std::u16string& name, std::u16string& body) const {
        auto it = values_.find(name);
        if (it == values_.end()) return false;
        size_t p = it->second;
        if (p + 3 > src_.size() || src_.compare(p, 3, u"new") != 0) return false;
        p = SkipTrivia(p + 3);
        if (p + 3 > src_.size() || src_.compare(p, 3, u"Set") != 0) return false;
        p = SkipTrivia(p + 3);
        if (p >= src_.size() || src_[p] != u'(') return false;
        p = SkipTrivia(p + 1);
        if (p >= src_.size() || src_[p] != u'[') return false;
        size_t end = MatchPair(p, u'[', u']');
        if (end == std::u16string::npos) return false;
        body = src_.substr(p + 1, end - p - 1);
        return true;
    }

private:
    const std::u16string& src_;
    std::unordered_map<std::u16string, size_t> values_;

    static bool IsIdStart(char16_t c) {
        return (c >= u'A' && c <= u'Z') || (c >= u'a' && c <= u'z') || c == u'_' || c == u'$';
    }
    static bool IsIdChar(char16_t c) {
        return IsIdStart(c) || (c >= u'0' && c <= u'9');
    }

    size_t SkipQuoted(size_t p) const {
        char16_t quote = src_[p++];
        size_t len = src_.size();
        bool escaped = false;
        while (p < len) {
            char16_t c = src_[p++];
            if (escaped) escaped = false;
            else if (c == u'\\') escaped = true;
            else if (c == quote) return p;
        }
        return len;
    }

    size_t SkipTrivia(size_t p) const {
        size_t len = src_.size();
        while (p < len) {
            if (IsWs(src_[p])) { ++p; continue; }
            if (p + 1 < len && src_[p] == u'/') {
                if (src_[p + 1] == u'/') {
                    p += 2;
                    while (p < len && src_[p] != u'\r' && src_[p] != u'\n') ++p;
                    continue;
                }
                if (src_[p + 1] == u'*') {
                    p += 2;
                    while (p + 1 < len && !(src_[p] == u'*' && src_[p + 1] == u'/')) ++p;
                    if (p + 1 < len) p += 2;
                    continue;
                }
            }
            break;
        }
        return p;
    }

    size_t MatchPair(size_t open, char16_t left, char16_t right) const {
        size_t len = src_.size();
        if (open >= len || src_[open] != left) return std::u16string::npos;
        int depth = 0;
        for (size_t p = open; p < len; ++p) {
            char16_t c = src_[p];
            if (c == u'"' || c == u'\'' || c == u'`') {
                size_t endQ = SkipQuoted(p);
                p = (endQ > 0) ? (endQ - 1) : len;
                continue;
            }
            if (p + 1 < len && c == u'/' && src_[p + 1] == u'/') {
                p += 2;
                while (p < len && src_[p] != u'\r' && src_[p] != u'\n') ++p;
                continue;
            }
            if (p + 1 < len && c == u'/' && src_[p + 1] == u'*') {
                p += 2;
                while (p + 1 < len && !(src_[p] == u'*' && src_[p + 1] == u'/')) ++p;
                if (p + 1 < len) ++p;
                continue;
            }
            if (c == left) ++depth;
            else if (c == right && --depth == 0) return p;
        }
        return std::u16string::npos;
    }

    void IndexConstants() {
        size_t p = 0, len = src_.size();
        while (p < len) {
            char16_t c = src_[p];
            if (c == u'"' || c == u'\'' || c == u'`') { p = SkipQuoted(p); continue; }
            if (p + 1 < len && c == u'/' && src_[p + 1] == u'/') {
                p += 2;
                while (p < len && src_[p] != u'\r' && src_[p] != u'\n') ++p;
                continue;
            }
            if (p + 1 < len && c == u'/' && src_[p + 1] == u'*') {
                p += 2;
                while (p + 1 < len && !(src_[p] == u'*' && src_[p + 1] == u'/')) ++p;
                if (p + 1 < len) p += 2;
                continue;
            }
            if (!IsIdStart(c)) { ++p; continue; }
            size_t tokStart = p++;
            while (p < len && IsIdChar(src_[p])) ++p;
            if (p - tokStart != 5 || src_.compare(tokStart, 5, u"const") != 0) continue;

            p = SkipTrivia(p);
            if (p >= len || !IsIdStart(src_[p])) continue;
            size_t nameStart = p++;
            while (p < len && IsIdChar(src_[p])) ++p;
            std::u16string name = src_.substr(nameStart, p - nameStart);
            p = SkipTrivia(p);
            if (p >= len || src_[p] != u'=') continue;
            p = SkipTrivia(p + 1);
            if (p < len && values_.find(name) == values_.end()) {
                values_.emplace(std::move(name), p);
            }
        }
    }
};

struct ContextCondition {
    int offset = 0;
    bool isExclude = false;
    bool isSn2 = false;
    bool isSingleChar = false;
    char16_t singleChar = 0;
    uint64_t mask1 = 0;
    uint64_t mask2 = 0;
    std::u16string charSet;
    std::vector<uint32_t> hashTable;
    uint32_t hashMask = 0;

    void Compile() {
        if (isSn2 || charSet.empty()) return;
        if (charSet.size() == 1) {
            isSingleChar = true;
            singleChar = charSet[0];
            mask1 = 1ULL << (singleChar & 63);
            mask2 = 1ULL << ((singleChar >> 6) & 63);
            return;
        }
        uint64_t m1 = 0, m2 = 0;
        for (char16_t ch : charSet) {
            m1 |= 1ULL << (ch & 63);
            m2 |= 1ULL << ((ch >> 6) & 63);
        }
        mask1 = m1;
        mask2 = m2;
        if (charSet.size() > 8) {
            size_t sz = 16;
            size_t minSz = charSet.size() * 2;
            while (sz < minSz) sz <<= 1;
            hashTable.assign(sz, 0);
            hashMask = static_cast<uint32_t>(sz - 1);
            for (char16_t ch : charSet) {
                uint32_t val = static_cast<uint32_t>(ch) + 1;
                uint32_t slot = (static_cast<uint32_t>(ch) ^ (static_cast<uint32_t>(ch) >> 6)) & hashMask;
                while (hashTable[slot] != 0 && hashTable[slot] != val) {
                    slot = (slot + 1) & hashMask;
                }
                hashTable[slot] = val;
            }
        }
    }
};

struct ContextRule {
    std::vector<ContextCondition> conds;
    std::u16string target;
};

struct PhraseRule {
    std::u16string key;
    std::u16string target;
    std::vector<std::u16string> leftAtInc, leftContainsInc;
    std::vector<std::u16string> leftAtExc, leftContainsExc;
    std::vector<std::u16string> rightAtInc, rightContainsInc;
    std::vector<std::u16string> rightAtExc, rightContainsExc;
    int includeRuleCount = 0;
    int windowSize = 6;
    int punctMode = 1; // 1 = cross barriers, 0 = stop at barriers
    int lenThreshold = 4;
};

// ============================================================================
// 5. Engine Inputs & Config
// ============================================================================
struct BuiltinDicts {
    const char* phrases = "";
    size_t phrasesLen = 0;
    const char* chars = "";
    size_t charsLen = 0;
    const char* twVariants = "";
    size_t twVariantsLen = 0;
    const char* twVariantsPhrases = "";    // S2T -> TWVariantsPhrases.txt
    size_t twVariantsPhrasesLen = 0;
    const char* twVariantsRevPhrases = ""; // T2S -> TWVariantsRevPhrases.txt
    size_t twVariantsRevPhrasesLen = 0;
    const char* regionalPhrases = "";      // S2T -> STPhrases_GeneratedFromRegionalPhrases.txt
    size_t regionalPhrasesLen = 0;
    const char* twPhrases = "";            // S2T -> TWPhrases.txt (for Shift / s2twp)
    size_t twPhrasesLen = 0;
    const char* twPhrasesRev = "";         // T2S -> TWPhrasesRev.txt (for Shift / tw2sp)
    size_t twPhrasesRevLen = 0;
    const char* macroLogic = "";           // S2T/T2S -> Macro_*_Logic.txt (for Macro Logic mode)
    size_t macroLogicLen = 0;
    const char* macroBlockB = "";          // S2T -> Macro_S2T_BlockB.txt (incl. 卷积->捲積)
    size_t macroBlockBLen = 0;
    const char* macroBlockE = "";          // S2T/T2S -> Macro_*_BlockE.txt
    size_t macroBlockELen = 0;
    const char* macroTwpBlockB = "";       // S2T -> Macro_S2TWP_BlockB.txt (銀行內存)
    size_t macroTwpBlockBLen = 0;
};

struct EngineConfig {
    bool isT2S = true;            // true = TW2S/T2S, false = S2TW/S2T
    bool isAlt = false;           // Alt: skip TWVariants & regional phrases (priority over Shift)
    bool twPhrases = false;       // Shift (when !isAlt): enable regional vocabulary (S2TWP / TW2SP)
    bool useCustomDict = false;   // Properties checkbox (default false): load custom phrase/exception files
    bool wantJieba = false;       // Ctrl: enable Jieba if dictionary/dict.txt.big or jieba.dict.utf8 exists
    bool preferBigJieba = false;  // T2S Properties checkbox (default false = jieba.dict.utf8 first; true = dict.txt.big first)
    bool charactersExt = false;   // handle # @tofu-risk: candidates in TSCharacters.txt (official default: false)
    bool normalizeCompat = true;  // CJK Compatibility Ideographs normalization (official default: true)
    bool alignOfficial = true;    // Mode 0 (default): replicate official OpenCC behaviour
    bool macroLogic = false;      // Mode 2: enable Macro ContextLogic/PhraseLogic/VisionLogic + built-in B/E
                                  //         (implies alignOfficial = false and built-in B/E enabled)
    int threadCount = 4;
    std::u16string dictDir;
    uint64_t dllMtime = 0;
    BuiltinDicts builtin;

    std::string BuildKey() const {
        return std::string(isT2S ? "T2S" : "S2T") +
               (isAlt ? "|A1" : "|A0") +
               ((twPhrases && !isAlt) ? "|P1" : "|P0") +
               (useCustomDict ? "|U1" : "|U0") +
               (wantJieba ? "|J1" : "|J0") +
               ((wantJieba && isT2S && preferBigJieba) ? "|B1" : "|B0") +
               ((isT2S && charactersExt) ? "|E1" : "|E0") +
               (normalizeCompat ? "|C1" : "|C0") +
               (alignOfficial ? "|O1" : "|O0") +
               (macroLogic ? "|M1" : "|M0") +
               "|" + Utf16ToUtf8(dictDir.data(), dictDir.size());
    }
};

// Lightweight RAII UTF-16 buffer that avoids single-threaded zero-fill on allocation
struct U16Buffer {
    std::unique_ptr<char16_t[]> ptr_;
    size_t size_ = 0;

    void resize_uninit(size_t n) {
        if (n != size_) {
            ptr_.reset(n ? new char16_t[n] : nullptr);
            size_ = n;
        }
    }
    char16_t* data() noexcept { return ptr_.get(); }
    const char16_t* data() const noexcept { return ptr_.get(); }
    size_t size() const noexcept { return size_; }
    bool empty() const noexcept { return size_ == 0; }
    char16_t& operator[](size_t i) noexcept { return ptr_[i]; }
    const char16_t& operator[](size_t i) const noexcept { return ptr_[i]; }
    void swap(U16Buffer& o) noexcept {
        ptr_.swap(o.ptr_);
        std::swap(size_, o.size_);
    }
};

struct ConvertResult {
    U16Buffer output; // NUL-terminated UTF-16LE buffer (uninitialized before worker writes)
    size_t outLen = 0;
    int64_t replaceCount = 0;
};

// ============================================================================
// 6. Compiled Single-Pass OpenCC Engine
// ============================================================================
class CompiledEngine {
public:
    bool effectiveJieba = false;
    bool jiebaDictMissing = false; // Ctrl requested Jieba but dict missing/unreadable/empty
    std::u16string dictFormatErrorFile; // external dict that is not valid UTF-8 (Build fails)
    bool usedBigJieba = false;
    bool effectiveTwVariants = false;
    bool effectiveTwPhrases = false;
    bool effectiveCustomDict = false;
    bool effectiveMacroLogic = false;
    size_t twoStageRiskWords = 0;
    std::vector<std::pair<std::u16string, uint64_t>> watchedFiles;

    static constexpr int32_t FAST_CHANGED_BIT       = 0x00010000;
    static constexpr int32_t FAST_COMPAT_FLAG       = 0x00020000; // exact sentinel (never bitmask with FAST_MASK_IDX!)
    static constexpr int32_t FAST_FULL_COMPLEX_BIT  = 0x40000000;
    static constexpr int32_t FAST_TRIE_ONLY_BIT     = static_cast<int32_t>(0x80000000);
    static constexpr int32_t FAST_COMPLEX_FLAG      = FAST_TRIE_ONLY_BIT | FAST_FULL_COMPLEX_BIT;
    static constexpr int32_t FAST_MASK_IDX_SHIFT    = 17;
    static constexpr int32_t FAST_MASK_IDX_MASK     = 0x1FFF; // up to 8191 mask entries

    bool AreWatchedFilesFresh() const {
        for (const auto& wf : watchedFiles) {
            uint64_t curMt = 0;
            bool exists = FileExistsAndTime(wf.first, curMt);
            if (wf.second == 0) {
                if (exists) return false;
            } else {
                if (!exists || curMt != wf.second) return false;
            }
        }
        return true;
    }

    bool Build(const EngineConfig& inCfg, std::string& outError) {
        cfg_ = inCfg;
        if (cfg_.macroLogic) {
            // Mode 2 (Macro Logic) runs on the non-aligned Plugin Standard base
            // so none of the 4 official-align quirks fire.
            cfg_.alignOfficial = false;
        }
        effectiveMacroLogic = cfg_.macroLogic;
        macroCtxEnabled_ = false;
        macroCtxLogicEnabled_ = false;
        macroVisionEnabled_ = false;
        hasVisionAnchors_ = false;
        contextRules_.clear();
        hasContextLogic_.clear();
        sn2Set_.clear();
        sn2FirstMask1_ = 0;
        sn2FirstMask2_ = 0;
        phraseRules_.clear();
        hasPhraseLogicStart_.clear();
        maxPhraseThreshold_.clear();
        isBarrierSymbol_.clear();
        isAnchorStart_.clear();

        watchedFiles.clear();
        dictFormatErrorFile.clear();
        jiebaDictMissing = false;

        // External dictionary reader: a format error is fatal (recorded in
        // dictFormatErrorFile); a plain read failure just returns false.
        auto readExternalStrict = [&](const std::u16string& path,
                                      const std::u16string& fileName,
                                      std::u16string& out) -> bool {
            bool invalid = false;
            bool ok = ReadUtf8FileToUtf16Strict(path, out, &invalid);
            if (!ok && invalid && dictFormatErrorFile.empty()) {
                dictFormatErrorFile = fileName;
            }
            return ok;
        };
        auto failOnFormatError = [&](std::string& err) -> bool {
            if (dictFormatErrorFile.empty()) return false;
            err = "INVALID_UTF8:" +
                  Utf16ToUtf8(dictFormatErrorFile.data(), dictFormatErrorFile.size());
            return true;
        };
        const bool enableTwPhrases = (!cfg_.isAlt && cfg_.twPhrases);
        effectiveTwVariants = !cfg_.isAlt;
        effectiveTwPhrases = enableTwPhrases;
        effectiveCustomDict = false;

        // 1. Build CJK Compatibility Ideographs table (compact O(1) array + optional external override)
        compatBmp_.assign(65536, 0u);
        compatP2_.assign(1024, 0u);
        hasCompatP2_ = false;
        if (cfg_.normalizeCompat) {
            for (size_t i = 0; i < opencc_compat::kBmpCompat_LEN; ++i) {
                uint32_t v = opencc_compat::kBmpCompat[i];
                if (v) compatBmp_[opencc_compat::kBmpCompat_BASE + i] = v;
            }
            for (size_t i = 0; i < opencc_compat::kP2Compat_LEN; ++i) {
                uint32_t v = opencc_compat::kP2Compat[i];
                if (v) {
                    compatP2_[i] = v;
                    hasCompatP2_ = true;
                }
            }
            if (!cfg_.dictDir.empty()) {
                std::u16string compatExtPath = JoinPath(cfg_.dictDir, u"CJK_Compatibility_Ideographs.txt");
                uint64_t mt = 0;
                bool exists = FileExistsAndTime(compatExtPath, mt);
                watchedFiles.emplace_back(compatExtPath, exists ? mt : 0);
                if (exists) {
                    std::u16string rawCompat;
                    if (readExternalStrict(compatExtPath, u"CJK_Compatibility_Ideographs.txt", rawCompat)) {
                        ParseCompatOverride(rawCompat);
                    }
                }
            }
        }

        if (failOnFormatError(outError)) return false;

        // Helper: load official baseline dict (external overrides ONLY if mtime > dllMtime)
        auto loadOfficial = [&](const std::u16string& fileName, const char* builtinPtr, size_t builtinLen) -> std::u16string {
            if (!cfg_.dictDir.empty() && !fileName.empty()) {
                std::u16string p = JoinPath(cfg_.dictDir, fileName);
                uint64_t mt = 0;
                bool exists = FileExistsAndTime(p, mt);
                watchedFiles.emplace_back(p, exists ? mt : 0);
                if (exists && (cfg_.dllMtime == 0 || mt > cfg_.dllMtime)) {
                    std::u16string ext;
                    if (readExternalStrict(p, fileName, ext)) return ext;
                }
            }
            if (builtinPtr && builtinLen > 0) {
                return Utf8ToUtf16(builtinPtr, builtinLen);
            }
            return u"";
        };

        // Helper: load custom-only file (only probed/loaded when useCustomDict is enabled!)
        auto loadCustom = [&](const std::u16string& fileName) -> std::u16string {
            if (!cfg_.useCustomDict || cfg_.dictDir.empty() || fileName.empty()) return u"";
            std::u16string p = JoinPath(cfg_.dictDir, fileName);
            uint64_t mt = 0;
            bool exists = FileExistsAndTime(p, mt);
            watchedFiles.emplace_back(p, exists ? mt : 0);
            if (exists) {
                std::u16string ext;
                if (readExternalStrict(p, fileName, ext)) return ext;
            }
            return u"";
        };

        const std::u16string rawPhrases = loadOfficial(
            cfg_.isT2S ? u"TSPhrases.txt" : u"STPhrases.txt",
            cfg_.builtin.phrases, cfg_.builtin.phrasesLen);
        const std::u16string rawRegionalPhrases = !cfg_.isT2S
            ? loadOfficial(u"STPhrases_GeneratedFromRegionalPhrases.txt",
                           cfg_.builtin.regionalPhrases, cfg_.builtin.regionalPhrasesLen)
            : u"";
        const std::u16string rawChars = loadOfficial(
            cfg_.isT2S ? u"TSCharacters.txt" : u"STCharacters.txt",
            cfg_.builtin.chars, cfg_.builtin.charsLen);
        const std::u16string rawTwVar = !cfg_.isAlt
            ? loadOfficial(u"TWVariants.txt", cfg_.builtin.twVariants, cfg_.builtin.twVariantsLen)
            : u"";
        const std::u16string rawTwVarPhrases = (!cfg_.isAlt && !cfg_.isT2S)
            ? loadOfficial(u"TWVariantsPhrases.txt", cfg_.builtin.twVariantsPhrases, cfg_.builtin.twVariantsPhrasesLen)
            : u"";
        const std::u16string rawTwVarRevPhrases = (!cfg_.isAlt && cfg_.isT2S)
            ? loadOfficial(u"TWVariantsRevPhrases.txt", cfg_.builtin.twVariantsRevPhrases, cfg_.builtin.twVariantsRevPhrasesLen)
            : u"";
        const std::u16string rawTwPhrases = (enableTwPhrases && !cfg_.isT2S)
            ? loadOfficial(u"TWPhrases.txt", cfg_.builtin.twPhrases, cfg_.builtin.twPhrasesLen)
            : u"";
        const std::u16string rawTwPhrasesRev = (enableTwPhrases && cfg_.isT2S)
            ? loadOfficial(u"TWPhrasesRev.txt", cfg_.builtin.twPhrasesRev, cfg_.builtin.twPhrasesRevLen)
            : u"";

        const std::u16string rawExtPhraseExp = loadCustom(
            cfg_.isT2S ? u"T2SrawPhraseExpandedData.txt" : u"S2TrawPhraseExpandedData.txt");
        const std::u16string rawExtException = loadCustom(
            cfg_.isT2S ? u"T2SrawExceptionData.txt" : u"S2TrawExceptionData.txt");
        effectiveCustomDict = (cfg_.useCustomDict && (!rawExtPhraseExp.empty() || !rawExtException.empty()));

        std::u16string rawPhraseExp = rawExtPhraseExp;
        std::u16string rawException = rawExtException;
        if (cfg_.macroLogic) {
            if (cfg_.builtin.macroBlockB && cfg_.builtin.macroBlockBLen > 0) {
                if (!rawPhraseExp.empty()) rawPhraseExp.push_back(u'\n');
                rawPhraseExp += Utf8ToUtf16(cfg_.builtin.macroBlockB, cfg_.builtin.macroBlockBLen);
            }
            if (cfg_.builtin.macroBlockE && cfg_.builtin.macroBlockELen > 0) {
                if (!rawException.empty()) rawException.push_back(u'\n');
                rawException += Utf8ToUtf16(cfg_.builtin.macroBlockE, cfg_.builtin.macroBlockELen);
            }
        }

        // Any external dictionary that would take effect but is not valid
        // UTF-8 forbids the whole conversion (never fall back silently).
        if (failOnFormatError(outError)) return false;

        if (rawPhrases.empty() && rawChars.empty()) {
            outError = "OpenCC built-in dictionary data is empty.";
            return false;
        }

        // 2. Parse custom exception overrides (first priority)
        std::unordered_map<std::u16string, std::u16string> exceptionMap;
        if (!rawException.empty()) {
            ParseSimpleDict(rawException, false, exceptionMap);
            if (cfg_.macroLogic) {
                // Mirror BoostCVT_Core.hpp: lock target spelling v -> v as well
                // so already-Traditional protected words (e.g. 茶裏王) are preserved.
                std::vector<std::u16string> lockVals;
                lockVals.reserve(exceptionMap.size());
                for (const auto& kv : exceptionMap) lockVals.push_back(kv.second);
                for (const auto& v : lockVals) exceptionMap.emplace(v, v);
            }
        }

        // 3. Build single-pass merged finalDict
        // Multi-char identity entries (key.size() >= 2 && val == key) MUST stay in the Trie
        // as shield phrases so FMM cannot split them and over-convert substrings (e.g. 一出生).
        auto shouldKeep = [](const std::u16string& k, const std::u16string& v) -> bool {
            return (k.size() >= 2) || (v != k);
        };

        std::unordered_map<std::u16string, std::u16string> finalDict;
        finalDict.reserve(65536);
        // TW-spelled keys derived from baseTS phrases (T2S only); flagged for
        // the align-official protection guard after the Trie is built.
        std::unordered_set<std::u16string> derivedKeys;
        const bool wantTwoStageJieba = (cfg_.alignOfficial && cfg_.wantJieba && !cfg_.isAlt && enableTwPhrases);
        std::unordered_map<std::u16string, std::u16string> twoStage1Map;
        std::unordered_map<std::u16string, std::u16string> twoStage2Map;

        if (!cfg_.isT2S) {
            // ================= S2TW / S2T (Single-Pass Pre-Merge) =================
            // Stage A: parse S -> T base mappings (expanded (Block B) > STPhrases > Regional > chars)
            std::unordered_map<std::u16string, std::u16string> baseST;
            baseST.reserve(65536);
            if (!rawPhraseExp.empty()) ParseBaseDict(rawPhraseExp, false, baseST);
            ParseBaseDict(rawPhrases, false, baseST);
            if (!rawRegionalPhrases.empty()) ParseBaseDict(rawRegionalPhrases, false, baseST);
            ParseBaseDict(rawChars, false, baseST);

            if (!cfg_.isAlt) {
                // Stage B: parse T -> TW variants (priority: TWPhrases > TWVariantsPhrases > TWVariants)
                std::unordered_map<char16_t, std::u16string> twCharMap;
                std::unordered_map<std::u16string, std::u16string> twPhraseMap;

                if (cfg_.macroLogic && enableTwPhrases &&
                    cfg_.builtin.macroTwpBlockB && cfg_.builtin.macroTwpBlockBLen > 0) {
                    std::u16string rawMacroTwpB = Utf8ToUtf16(
                        cfg_.builtin.macroTwpBlockB, cfg_.builtin.macroTwpBlockBLen);
                    ParseBaseDict(rawMacroTwpB, false, twPhraseMap);
                }

                if (enableTwPhrases && !rawTwPhrases.empty()) {
                    std::unordered_map<std::u16string, std::u16string> twRegMap;
                    ParseBaseDict(rawTwPhrases, false, twRegMap);
                    for (const auto& kv : twRegMap) {
                        if (kv.first.size() == 1) {
                            twCharMap[kv.first[0]] = kv.second;
                        } else if (!kv.first.empty()) {
                            twPhraseMap.emplace(kv.first, kv.second);
                        }
                    }
                }
                ParseBaseDict(rawTwVarPhrases, false, twPhraseMap);
                std::unordered_map<char16_t, char16_t> twVar1to1;
                ParseCharMap1to1(rawTwVar, false, twVar1to1);
                for (const auto& kv : twVar1to1) {
                    twCharMap.emplace(kv.first, std::u16string(1, kv.second));
                }

                // Build quick lookup for applying T -> TW onto every S -> T target string
                std::unordered_map<char16_t, std::vector<std::pair<std::u16string, std::u16string>>> twPhraseByFirst;
                for (const auto& kv : twPhraseMap) {
                    if (!kv.first.empty()) twPhraseByFirst[kv.first[0]].emplace_back(kv.first, kv.second);
                }
                for (auto& kv : twPhraseByFirst) {
                    std::sort(kv.second.begin(), kv.second.end(),
                              [](const auto& a, const auto& b) { return a.first.size() > b.first.size(); });
                }

                auto applyT2TW = [&](const std::u16string& tStr) -> std::u16string {
                    std::u16string out;
                    out.reserve(tStr.size());
                    size_t i = 0;
                    while (i < tStr.size()) {
                        char16_t ch = tStr[i];
                        bool matched = false;
                        auto pit = twPhraseByFirst.find(ch);
                        if (pit != twPhraseByFirst.end()) {
                            for (const auto& rule : pit->second) {
                                size_t rl = rule.first.size();
                                if (i + rl <= tStr.size() &&
                                    std::memcmp(tStr.data() + i, rule.first.data(), rl * sizeof(char16_t)) == 0) {
                                    out += rule.second;
                                    i += rl;
                                    matched = true;
                                    break;
                                }
                            }
                        }
                        if (!matched) {
                            auto cit = twCharMap.find(ch);
                            if (cit != twCharMap.end()) out += cit->second;
                            else out.push_back(ch);
                            ++i;
                        }
                    }
                    return out;
                };

                // Compose S -> T -> TW into finalDict directly (applying custom exceptions last!)
                for (const auto& kv : baseST) {
                    auto ex = exceptionMap.find(kv.first);
                    if (ex != exceptionMap.end()) {
                        if (shouldKeep(kv.first, ex->second)) finalDict.emplace(kv.first, ex->second);
                    } else {
                        std::u16string twTarget = applyT2TW(kv.second);
                        if (shouldKeep(kv.first, twTarget)) finalDict.emplace(kv.first, std::move(twTarget));
                    }
                }
                // Also include standalone T -> TW/TWP entries not already in baseST
                for (const auto& kv : twPhraseMap) {
                    if (finalDict.find(kv.first) == finalDict.end()) {
                        auto ex = exceptionMap.find(kv.first);
                        if (ex != exceptionMap.end()) {
                            if (shouldKeep(kv.first, ex->second)) finalDict.emplace(kv.first, ex->second);
                        } else if (shouldKeep(kv.first, kv.second)) {
                            finalDict.emplace(kv.first, kv.second);
                        }
                    }
                }
                // Project (TWPhrases + TWVariantsPhrases) back to Simplified spellings so single-pass
                // S2TW / S2TWP matches official two-stage pipelines (e.g. U盘 -> 隨身碟, 扑棱 -> 撲棱).
                if (!twPhraseMap.empty()) {
                    std::unordered_map<char16_t, std::vector<char16_t>> t2sChars;
                    std::unordered_map<char16_t, std::vector<std::pair<std::u16string, std::u16string>>> stPhraseByFirst;
                    std::unordered_map<char16_t, std::u16string> stCharMap;
                    for (const auto& kv : baseST) {
                        if (kv.first.size() == 1) {
                            stCharMap[kv.first[0]] = kv.second;
                            if (kv.second.size() == 1 && kv.first[0] != kv.second[0]) {
                                t2sChars[kv.second[0]].push_back(kv.first[0]);
                            }
                        } else if (!kv.first.empty()) {
                            stPhraseByFirst[kv.first[0]].emplace_back(kv.first, kv.second);
                        }
                    }
                    for (auto& kv : stPhraseByFirst) {
                        std::sort(kv.second.begin(), kv.second.end(),
                                  [](const auto& a, const auto& b) { return a.first.size() > b.first.size(); });
                    }
                    auto applyS2T = [&](const std::u16string& sStr) -> std::u16string {
                        std::u16string out;
                        out.reserve(sStr.size());
                        size_t i = 0;
                        while (i < sStr.size()) {
                            char16_t ch = sStr[i];
                            bool matched = false;
                            auto pit = stPhraseByFirst.find(ch);
                            if (pit != stPhraseByFirst.end()) {
                                for (const auto& rule : pit->second) {
                                    size_t rl = rule.first.size();
                                    if (i + rl <= sStr.size() &&
                                        std::memcmp(sStr.data() + i, rule.first.data(), rl * sizeof(char16_t)) == 0) {
                                        out += rule.second;
                                        i += rl;
                                        matched = true;
                                        break;
                                    }
                                }
                            }
                            if (!matched) {
                                auto cit = stCharMap.find(ch);
                                if (cit != stCharMap.end()) out += cit->second;
                                else out.push_back(ch);
                                ++i;
                            }
                        }
                        return out;
                    };

                    constexpr size_t kMaxProjCandidates = 64;
                    for (const auto& kv : twPhraseMap) {
                        if (kv.first.size() < 2) continue;
                        std::vector<std::u16string> cands;
                        cands.push_back(u"");
                        for (char16_t ch : kv.first) {
                            auto it = t2sChars.find(ch);
                            if (it == t2sChars.end() || it->second.empty()) {
                                for (auto& c : cands) c.push_back(ch);
                            } else {
                                std::vector<std::u16string> next;
                                next.reserve(std::min<size_t>(kMaxProjCandidates, cands.size() * (it->second.size() + 1)));
                                for (const auto& c : cands) {
                                    if (next.size() >= kMaxProjCandidates) break;
                                    next.push_back(c + ch);
                                    for (char16_t alt : it->second) {
                                        if (next.size() >= kMaxProjCandidates) break;
                                        next.push_back(c + alt);
                                    }
                                }
                                cands.swap(next);
                            }
                        }
                        for (const auto& sc : cands) {
                            if (sc == kv.first) continue;
                            if (finalDict.find(sc) != finalDict.end()) continue;
                            if (applyS2T(sc) == kv.first) {
                                auto ex = exceptionMap.find(sc);
                                if (ex != exceptionMap.end()) {
                                    if (shouldKeep(sc, ex->second)) finalDict.emplace(sc, ex->second);
                                } else if (shouldKeep(sc, kv.second)) {
                                    finalDict.emplace(sc, kv.second);
                                }
                            }
                        }
                    }
                }
                for (const auto& kv : twCharMap) {
                    std::u16string k(1, kv.first);
                    if (finalDict.find(k) == finalDict.end()) {
                        auto ex = exceptionMap.find(k);
                        if (ex != exceptionMap.end()) {
                            if (ex->second != k) finalDict.emplace(std::move(k), ex->second);
                        } else if (kv.second != k) {
                            finalDict.emplace(std::move(k), kv.second);
                        }
                    }
                }
                if (wantTwoStageJieba) {
                    twoStage1Map.swap(baseST);
                    twoStage2Map.reserve(twPhraseMap.size() + twCharMap.size());
                    for (const auto& kv : twPhraseMap) {
                        if (shouldKeep(kv.first, kv.second)) twoStage2Map.emplace(kv.first, kv.second);
                    }
                    for (const auto& kv : twCharMap) {
                        std::u16string k(1, kv.first);
                        if (kv.second != k) twoStage2Map.emplace(std::move(k), kv.second);
                    }
                }
            } else {
                // Pure S2T (Alt pressed)
                for (const auto& kv : baseST) {
                    auto ex = exceptionMap.find(kv.first);
                    if (ex != exceptionMap.end()) {
                        if (shouldKeep(kv.first, ex->second)) finalDict.emplace(kv.first, ex->second);
                    } else if (shouldKeep(kv.first, kv.second)) {
                        finalDict.emplace(kv.first, kv.second);
                    }
                }
            }
            // Any exception entries whose keys weren't in base dicts
            for (const auto& kv : exceptionMap) {
                if (finalDict.find(kv.first) == finalDict.end() && shouldKeep(kv.first, kv.second)) {
                    finalDict.emplace(kv.first, kv.second);
                }
            }
        } else {
            // ================= TW2S / T2S (Single-Pass Pre-Merge) =================
            // Stage A: parse T -> S base mappings (expanded (Block B) > TSPhrases > chars)
            std::unordered_map<std::u16string, std::u16string> baseTS;
            baseTS.reserve(16384);
            if (!rawPhraseExp.empty()) ParseBaseDict(rawPhraseExp, false, baseTS);
            ParseBaseDict(rawPhrases, false, baseTS);
            ParseBaseDict(rawChars, cfg_.charactersExt, baseTS);

            // Helper: apply T -> S (using baseTS + exceptionMap) onto a Traditional phrase
            std::unordered_map<char16_t, std::vector<std::pair<std::u16string, std::u16string>>> tsPhraseByFirst;
            std::unordered_map<char16_t, std::u16string> tsCharMap;
            for (const auto& kv : baseTS) {
                if (kv.first.size() == 1) {
                    tsCharMap[kv.first[0]] = kv.second;
                } else if (!kv.first.empty()) {
                    tsPhraseByFirst[kv.first[0]].emplace_back(kv.first, kv.second);
                }
            }
            for (auto& kv : tsPhraseByFirst) {
                std::sort(kv.second.begin(), kv.second.end(),
                          [](const auto& a, const auto& b) { return a.first.size() > b.first.size(); });
            }

            auto applyT2S = [&](const std::u16string& tStr) -> std::u16string {
                std::u16string out;
                out.reserve(tStr.size());
                size_t i = 0;
                while (i < tStr.size()) {
                    char16_t ch = tStr[i];
                    bool matched = false;
                    auto pit = tsPhraseByFirst.find(ch);
                    if (pit != tsPhraseByFirst.end()) {
                        for (const auto& rule : pit->second) {
                            size_t rl = rule.first.size();
                            if (i + rl <= tStr.size() &&
                                std::memcmp(tStr.data() + i, rule.first.data(), rl * sizeof(char16_t)) == 0) {
                                out += rule.second;
                                i += rl;
                                matched = true;
                                break;
                            }
                        }
                    }
                    if (!matched) {
                        auto cit = tsCharMap.find(ch);
                        out += (cit != tsCharMap.end()) ? cit->second : std::u16string(1, ch);
                        ++i;
                    }
                }
                return out;
            };

            // Stage 1 (when !isAlt): TWPhrasesRev (if Shift) > TWVariantsRevPhrases
            // runs BEFORE Stage 2 baseTS (matching official tw2sp.json / tw2s.json!).
            std::unordered_map<char16_t, char16_t> twRevChar;
            if (!cfg_.isAlt) {
                ParseCharMap1to1(rawTwVar, true, twRevChar);
                if (enableTwPhrases && !rawTwPhrasesRev.empty()) {
                    std::unordered_map<std::u16string, std::u16string> twRevRegMap;
                    ParseBaseDict(rawTwPhrasesRev, false, twRevRegMap);
                    for (const auto& kv : twRevRegMap) {
                        if (wantTwoStageJieba && shouldKeep(kv.first, kv.second)) {
                            twoStage1Map.emplace(kv.first, kv.second);
                        }
                        if (finalDict.find(kv.first) != finalDict.end()) continue;
                        auto ex = exceptionMap.find(kv.first);
                        if (ex != exceptionMap.end()) {
                            if (shouldKeep(kv.first, ex->second)) finalDict.emplace(kv.first, ex->second);
                        } else {
                            std::u16string sTarget = applyT2S(kv.second);
                            if (shouldKeep(kv.first, sTarget)) finalDict.emplace(kv.first, std::move(sTarget));
                        }
                    }
                }
                std::unordered_map<std::u16string, std::u16string> twRevPhrases;
                ParseBaseDict(rawTwVarRevPhrases, false, twRevPhrases);
                for (const auto& kv : twRevPhrases) {
                    if (wantTwoStageJieba && shouldKeep(kv.first, kv.second)) {
                        twoStage1Map.emplace(kv.first, kv.second);
                    }
                    if (finalDict.find(kv.first) != finalDict.end()) continue;
                    auto ex = exceptionMap.find(kv.first);
                    if (ex != exceptionMap.end()) {
                        if (shouldKeep(kv.first, ex->second)) finalDict.emplace(kv.first, ex->second);
                    } else {
                        std::u16string sTarget = applyT2S(kv.second);
                        if (shouldKeep(kv.first, sTarget)) finalDict.emplace(kv.first, std::move(sTarget));
                    }
                }
            }

            // Stage 1b (when !isAlt): TWVariantsRev single chars (tw -> t -> S)
            // MUST run BEFORE Stage 2 baseTS (matching official tw2s.json / tw2sp.json:
            // e.g. 鯰 -> 鮎 -> 鲇, 顎 -> 齶 -> 腭 instead of baseTS 鲶 / 颚).
            if (!cfg_.isAlt) {
                for (const auto& kv : twRevChar) {
                    std::u16string twKey(1, kv.first);
                    if (wantTwoStageJieba && kv.second != kv.first) {
                        twoStage1Map.emplace(twKey, std::u16string(1, kv.second));
                    }
                    if (finalDict.find(twKey) != finalDict.end()) continue;
                    auto ex = exceptionMap.find(twKey);
                    if (ex != exceptionMap.end()) {
                        if (ex->second != twKey) finalDict.emplace(std::move(twKey), ex->second);
                    } else {
                        std::u16string tVal(1, kv.second);
                        std::u16string sTarget = applyT2S(tVal);
                        if (sTarget != twKey) finalDict.emplace(std::move(twKey), std::move(sTarget));
                    }
                }
            }

            // Stage 2: Add base T -> S (applying exceptions, skipping keys already set by Stage 1)
            for (const auto& kv : baseTS) {
                if (finalDict.find(kv.first) != finalDict.end()) continue;
                auto ex = exceptionMap.find(kv.first);
                if (ex != exceptionMap.end()) {
                    if (shouldKeep(kv.first, ex->second)) finalDict.emplace(kv.first, ex->second);
                } else if (shouldKeep(kv.first, kv.second)) {
                    finalDict.emplace(kv.first, kv.second);
                }
            }
            if (!cfg_.isAlt) {
                // Phrase keys in baseTS containing any T char with a TW variant -> also add TW-spelled key!
                std::unordered_map<char16_t, char16_t> twFwdChar;
                ParseCharMap1to1(rawTwVar, false, twFwdChar);
                for (const auto& kv : baseTS) {
                    if (kv.first.size() < 2) continue;
                    bool hasTwVariant = false;
                    std::u16string twKey = kv.first;
                    for (size_t i = 0; i < twKey.size(); ++i) {
                        auto it = twFwdChar.find(twKey[i]);
                        if (it != twFwdChar.end() && it->second != twKey[i]) {
                            twKey[i] = it->second;
                            hasTwVariant = true;
                        }
                    }
                    if (hasTwVariant && finalDict.find(twKey) == finalDict.end()) {
                        auto ex = exceptionMap.find(twKey);
                        if (ex != exceptionMap.end()) {
                            if (shouldKeep(twKey, ex->second)) finalDict.emplace(std::move(twKey), ex->second);
                        } else if (shouldKeep(twKey, kv.second)) {
                            derivedKeys.insert(twKey);
                            finalDict.emplace(std::move(twKey), kv.second);
                        }
                    }
                }
            }
            if (wantTwoStageJieba) {
                twoStage2Map.swap(baseTS);
            }
            for (const auto& kv : exceptionMap) {
                if (finalDict.find(kv.first) == finalDict.end() && shouldKeep(kv.first, kv.second)) {
                    finalDict.emplace(kv.first, kv.second);
                }
            }
        }

        // 4. Check external Jieba dictionary availability (NEVER bundled in DLL!)
        std::u16string rawJieba, rawUserDict, rawHmm;
        effectiveJieba = false;
        usedBigJieba = false;
        if (cfg_.wantJieba && !cfg_.dictDir.empty()) {
            std::u16string pBig = JoinPath(cfg_.dictDir, u"dict.txt.big");
            std::u16string pSmall = JoinPath(cfg_.dictDir, u"jieba.dict.utf8");
            uint64_t mtBig = 0, mtSmall = 0;
            bool hasBig = FileExistsAndTime(pBig, mtBig);
            bool hasSmall = FileExistsAndTime(pSmall, mtSmall);
            watchedFiles.emplace_back(pBig, hasBig ? mtBig : 0);
            watchedFiles.emplace_back(pSmall, hasSmall ? mtSmall : 0);

            std::u16string chosenPath;
            bool choseBig = false;
            if (cfg_.isT2S && cfg_.preferBigJieba) {
                if (hasBig) { chosenPath = pBig; choseBig = true; }
                else if (hasSmall) { chosenPath = pSmall; choseBig = false; }
            } else {
                if (hasSmall) { chosenPath = pSmall; choseBig = false; }
                else if (hasBig) { chosenPath = pBig; choseBig = true; }
            }
            const std::u16string chosenName = choseBig ? u"dict.txt.big" : u"jieba.dict.utf8";
            if (!chosenPath.empty() && readExternalStrict(chosenPath, chosenName, rawJieba) && !rawJieba.empty()) {
                effectiveJieba = true;
                usedBigJieba = choseBig;
                std::u16string pUser = JoinPath(cfg_.dictDir, u"user.dict.utf8");
                std::u16string pHmm = JoinPath(cfg_.dictDir, u"hmm_model.utf8");
                uint64_t mtU = 0, mtH = 0;
                bool hasU = FileExistsAndTime(pUser, mtU);
                bool hasH = FileExistsAndTime(pHmm, mtH);
                watchedFiles.emplace_back(pUser, hasU ? mtU : 0);
                watchedFiles.emplace_back(pHmm, hasH ? mtH : 0);
                if (hasU) readExternalStrict(pUser, u"user.dict.utf8", rawUserDict);
                if (hasH) readExternalStrict(pHmm, u"hmm_model.utf8", rawHmm);
            }
        }

        if (failOnFormatError(outError)) return false;

        // 4b. Macro Logic (Mode 2): extract ContextLogicAnchors early and suppress them
        //     from finalDict (matching BoostCVT_Core.hpp parseMainData) so single-char
        //     ContextLogic rules evaluate dynamically instead of rigid phrase mappings.
        std::unordered_set<std::u16string> macroVisionAnchors;
        std::unordered_set<std::u16string> macroVisionVocabs;
        std::unordered_set<std::u16string> macroCtxAnchors;
        std::u16string rawMacroLogic;
        if (cfg_.macroLogic && cfg_.builtin.macroLogic && cfg_.builtin.macroLogicLen > 0) {
            rawMacroLogic = Utf8ToUtf16(cfg_.builtin.macroLogic, cfg_.builtin.macroLogicLen);
            JseeStructureExtractor extractor(rawMacroLogic);
            ExtractMacroSet(extractor, u"VisionAnchors", macroVisionAnchors);
            ExtractMacroSet(extractor, u"VisionVocabs", macroVisionVocabs);
            ExtractMacroSet(extractor, u"ContextLogicAnchors", macroCtxAnchors);
            for (const auto& ca : macroCtxAnchors) {
                finalDict.erase(ca);
            }
        }

        // 5. Build main OpenCC Trie
        mainArena_.reset(new TrieArena());
        rootNodes_.assign(65536, nullptr);
        resolvedTable_.clear();
        asciiSkipMask_[0] = asciiSkipMask_[1] = 0;
        jiebaMultiAsciiMask_[0] = jiebaMultiAsciiMask_[1] = 0;
        hasCrossCheck_ = false;
        for (const auto& kv : finalDict) {
            AddOpenccWord(kv.first, kv.second);
        }

        // 5a. Align-official derived-key guard (T2S, !isAlt): a derived
        // TW-spelled key (e.g. 藉著 from 藉着) must not swallow the head of a
        // TWVariantsRevPhrases protection phrase that starts inside the key
        // and extends past it (e.g. 著書 in 藉著書本), matching the official
        // two-stage chain where the protection phrase wins first.
        hasDerivedGuard_ = false;
        protectArena_.reset();
        protectRoots_.clear();
        if (cfg_.alignOfficial && cfg_.isT2S && !cfg_.isAlt && !derivedKeys.empty() &&
            !rawTwVarRevPhrases.empty()) {
            std::unordered_map<std::u16string, std::u16string> protectMap;
            ParseBaseDict(rawTwVarRevPhrases, false, protectMap);
            protectArena_.reset(new TrieArena());
            protectRoots_.assign(65536, nullptr);
            for (const auto& kv : protectMap) {
                const std::u16string& k = kv.first;
                if (k.size() < 2) continue;
                TrieNode* node = protectRoots_[k[0]];
                if (!node) {
                    node = protectArena_->AllocNode();
                    protectRoots_[k[0]] = node;
                }
                for (size_t i = 1; i < k.size(); ++i) {
                    node->segFlags |= PROTECT_PREFIX_BIT;
                    node = protectArena_->GetOrAddChild(node, k[i]);
                }
                node->segFlags |= PROTECT_WORD_BIT;
            }
            for (const auto& dk : derivedKeys) {
                TrieNode* node = rootNodes_[dk[0]];
                for (size_t i = 1; node && i < dk.size(); ++i) {
                    node = node->FindChild(dk[i]);
                }
                if (node && node->HasValue()) {
                    node->segFlags |= DERIVED_KEY_BIT;
                    hasDerivedGuard_ = true;
                }
            }
            if (!hasDerivedGuard_) {
                protectArena_.reset();
                protectRoots_.clear();
            }
        }

        // 5b. Option D: Exact mmseg boundary guard for non-Jieba !isAlt modes
        //     (s2tw / s2twp / tw2s / tw2sp) — matches official OpenCC two-stage mmseg.
        if (!cfg_.isAlt && !effectiveJieba) {
            std::unordered_set<std::u16string> segWordSet;
            segWordSet.reserve(cfg_.isT2S ? 1024 : 65536);
            auto collectDictKeys = [](const std::u16string& data, std::unordered_set<std::u16string>& out) {
                size_t pos = 0, len = data.size();
                while (pos < len) {
                    size_t nl = data.find(u'\n', pos);
                    if (nl == std::u16string::npos) nl = len;
                    size_t ce = nl;
                    if (ce > pos && data[ce - 1] == u'\r') --ce;
                    size_t a = pos;
                    while (a < ce && (data[a] == u' ' || data[a] == u'\t')) ++a;
                    if (a < ce && data[a] != u'#') {
                        size_t tab = data.find(u'\t', pos);
                        if (tab != std::u16string::npos && tab < ce) {
                            std::u16string k = TrimUtf16(data.substr(pos, tab - pos));
                            if (!k.empty()) out.insert(std::move(k));
                        }
                    }
                    pos = (nl < len) ? (nl + 1) : len;
                }
            };
            collectDictKeys(rawPhrases, segWordSet);
            if (!cfg_.isT2S && !rawRegionalPhrases.empty()) {
                collectDictKeys(rawRegionalPhrases, segWordSet);
            }

            // Mark SEG_WORD and SEG_PREFIX directly on the main Trie
            for (const auto& sk : segWordSet) {
                char16_t fc = sk[0];
                TrieNode* node = rootNodes_[fc];
                if (!node) {
                    node = mainArena_->AllocNode();
                    rootNodes_[fc] = node;
                }
                for (size_t i = 1; i < sk.size(); ++i) {
                    node->segFlags |= SEG_PREFIX_BIT;
                    node = mainArena_->GetOrAddChild(node, sk[i]);
                }
                node->segFlags |= SEG_WORD_BIT;
            }

            // Never guard custom Block B / Block E overrides
            std::unordered_set<std::u16string> phraseExpSet;
            if (!rawPhraseExp.empty()) {
                collectDictKeys(rawPhraseExp, phraseExpSet);
            }

            // Exact build-time pre-filter: mark CROSS_CHECK ONLY if a SEG_WORD can
            // start at some offset j in [0, key.size()-1] (including a SEG_WORD that
            // extends past the end of key, e.g. 低级 vs 级别!).
            auto canBeSplitBySeg = [&](const std::u16string& key) -> bool {
                const size_t kl = key.size();
                for (size_t j = 0; j < kl; ++j) {
                    TrieNode* curr = rootNodes_[key[j]];
                    if (!curr) continue;
                    if (curr->segFlags & SEG_WORD_BIT) return true;
                    size_t p = j + 1;
                    while (p < kl) {
                        if ((curr->segFlags & SEG_PREFIX_BIT) == 0) break;
                        curr = curr->FindChild(key[p]);
                        if (!curr) break;
                        if (curr->segFlags & SEG_WORD_BIT) return true;
                        ++p;
                    }
                    if (curr && p == kl && (curr->segFlags & SEG_PREFIX_BIT)) return true;
                }
                return false;
            };

            for (const auto& kv : finalDict) {
                if (kv.first.size() < 2) continue;
                if (segWordSet.count(kv.first)) continue;
                if (exceptionMap.count(kv.first)) continue;
                if (phraseExpSet.count(kv.first)) continue;
                if (!canBeSplitBySeg(kv.first)) continue;

                TrieNode* node = rootNodes_[kv.first[0]];
                for (size_t i = 1; node && i < kv.first.size(); ++i) {
                    node = node->FindChild(kv.first[i]);
                }
                if (node) {
                    node->segFlags |= CROSS_CHECK_BIT;
                    hasCrossCheck_ = true;
                }
            }
        }

        // 5c. Macro Logic (Mode 2): compile ContextLogic / PhraseLogic rules
        //     BEFORE BuildFlatTables() so every logic trigger char is kicked out of fastTable_.
        if (cfg_.macroLogic && !rawMacroLogic.empty()) {
            JseeStructureExtractor extractor(rawMacroLogic);

            std::unordered_map<char16_t, char16_t> macroTwVarMap;
            if (!cfg_.isT2S && !cfg_.isAlt && !rawTwVar.empty()) {
                ParseCharMap1to1(rawTwVar, false, macroTwVarMap);
            }
            auto applyMacroTW = [&](const std::u16string& str) -> std::u16string {
                if (macroTwVarMap.empty() || str.empty()) return str;
                bool changed = false;
                for (char16_t c : str) {
                    if (macroTwVarMap.find(c) != macroTwVarMap.end()) { changed = true; break; }
                }
                if (!changed) return str;
                std::u16string res = str;
                for (char16_t& c : res) {
                    auto it = macroTwVarMap.find(c);
                    if (it != macroTwVarMap.end()) c = it->second;
                }
                return res;
            };

            contextRules_.assign(65536, {});
            hasContextLogic_.assign(65536, 0);
            bool hasCompiledCtx = false;
            CompileContextLogic(extractor, applyMacroTW, hasCompiledCtx);

            phraseRules_.assign(65536, {});
            hasPhraseLogicStart_.assign(65536, 0);
            maxPhraseThreshold_.assign(65536, 0);
            isBarrierSymbol_.assign(65536, 0);
            LoadPhraseLogic(extractor, applyMacroTW);

            macroCtxEnabled_ = true;
            macroCtxLogicEnabled_ = hasCompiledCtx;
            hasVisionAnchors_ = !macroVisionAnchors.empty();
            macroVisionEnabled_ = (!cfg_.isT2S && hasVisionAnchors_);
        }

        // 6. Build L2 flat table + L1 compact lookahead masks BEFORE injecting Jieba/anchor words!
        BuildFlatTables();

        // 6b. Inject Macro Vision / Context anchor markers into Trie AFTER BuildFlatTables()
        //     without setting valuePtr/valueLen so they never pollute OpenCC conversions or masks.
        if (cfg_.macroLogic &&
            (!macroVisionAnchors.empty() || !macroVisionVocabs.empty() || !macroCtxAnchors.empty())) {
            isAnchorStart_.assign(65536, 0);
            for (const auto& s : macroVisionAnchors) {
                if (!s.empty()) {
                    isAnchorStart_[s[0]] = 1;
                    AddAnchorFlag(s, VISION_ANCHOR_BIT);
                }
            }
            for (const auto& s : macroVisionVocabs) {
                if (!s.empty()) {
                    isAnchorStart_[s[0]] = 1;
                    AddAnchorFlag(s, VISION_VOCAB_BIT);
                }
            }
            for (const auto& s : macroCtxAnchors) {
                if (!s.empty()) {
                    isAnchorStart_[s[0]] = 1;
                    AddAnchorFlag(s, CTX_ANCHOR_BIT);
                }
            }
        }

        // 7. Load official standard cppjieba dictionary + UserDict + HMM (if active)
        if (effectiveJieba) {
            LoadOfficialJieba(rawJieba, rawUserDict, rawHmm);
            // Ensure ASCII-prefixed multi-char OpenCC phrases (e.g. B超, U盘, SQL注入, A肝, BMW集團)
            // are preserved as single tokens by Jieba DP instead of split across ASCII boundaries.
            // Align-official: skip the injection -- official cppjieba has no such
            // words, so e.g. A型肝炎 splits A/型/肝炎 and stays unconverted, as official.
            if (!cfg_.alignOfficial) for (const auto& kv : finalDict) {
                if (kv.first.size() < 2 || kv.first[0] >= FAST_SKIP_LIMIT) continue;
                TrieNode* node = rootNodes_[kv.first[0]];
                for (size_t i = 1; node && i < kv.first.size(); ++i) {
                    node = node->FindChild(kv.first[i]);
                }
                if (!node || !node->isJiebaWord) {
                    AddJiebaWord(kv.first.data(), kv.first.size(), jiebaMinWeight_);
                }
            }
            if (cfg_.macroLogic) {
                PrecomputeMacroJiebaScores();
            }
        }

        // Finalise ASCII fast-skip mask now that every Jieba word (base,
        // user dict, ASCII-prefixed OpenCC phrases) is in the Trie.
        asciiSkipMask_[0] = asciiSkipMask_[1] = 0;
        if (effectiveJieba) {
            for (int c = 0; c < 128; ++c) {
                bool inMulti = ((jiebaMultiAsciiMask_[c >> 6] >> (c & 63)) & 1ULL) != 0;
                if (!inMulti && fastTable_[c] == c) {
                    asciiSkipMask_[c >> 6] |= (1ULL << (c & 63));
                }
            }
        }

        // 8. Build exact two-stage per-segment tables for s2twp_jieba / tw2sp_jieba
        //    only when alignOfficial is ON and Jieba actually loaded.
        twoStageJiebaEnabled_ = (wantTwoStageJieba && effectiveJieba);
        stage1_.Clear();
        stage2_.Clear();
        exStage_.Clear();
        std::memset(twoStageFirstBits_, 0, sizeof(twoStageFirstBits_));
        std::memset(twoStageSecondBits_, 0, sizeof(twoStageSecondBits_));
        std::memset(twoStageForceBits_, 0, sizeof(twoStageForceBits_));
        hasTwoStageForce_ = false;
        if (twoStageJiebaEnabled_) {
            BuildStageTable(twoStage1Map, stage1_);
            BuildStageTable(twoStage2Map, stage2_);
            if (!exceptionMap.empty()) {
                BuildStageTable(exceptionMap, exStage_);
            }

            uint64_t s2FirstChars[1024] = {};
            uint64_t s2NonFirstChars[1024] = {};
            std::unordered_set<std::u16string> s2Prefixes;
            size_t maxS2PrefLen = 0;

            for (const auto& kv : twoStage2Map) {
                const std::u16string& k = kv.first;
                if (k.size() < 2) continue;
                char16_t c0 = k[0];
                s2FirstChars[c0 >> 6] |= (1ULL << (c0 & 63));
                twoStageFirstBits_[c0 >> 6] |= (1ULL << (c0 & 63));
                for (size_t idx = 1; idx < k.size(); ++idx) {
                    char16_t ci = k[idx];
                    s2NonFirstChars[ci >> 6] |= (1ULL << (ci & 63));
                    twoStageSecondBits_[ci >> 6] |= (1ULL << (ci & 63));
                    s2Prefixes.insert(k.substr(0, idx));
                    if (idx > maxS2PrefLen) maxS2PrefLen = idx;
                }
            }

            for (const auto& kv : twoStage1Map) {
                const std::u16string& k = kv.first;
                const std::u16string& v = kv.second;
                if (k.empty()) continue;
                char16_t k0 = k[0];
                if (k.size() == 1) {
                    if (v.size() >= 2) {
                        twoStageForceBits_[k0 >> 6] |= (1ULL << (k0 & 63));
                        hasTwoStageForce_ = true;
                    }
                    for (char16_t ch : v) {
                        if ((s2FirstChars[ch >> 6] >> (ch & 63)) & 1ULL) {
                            twoStageFirstBits_[k0 >> 6] |= (1ULL << (k0 & 63));
                        }
                        if ((s2NonFirstChars[ch >> 6] >> (ch & 63)) & 1ULL) {
                            twoStageSecondBits_[k0 >> 6] |= (1ULL << (k0 & 63));
                        }
                    }
                } else {
                    size_t maxL = std::min(v.size(), maxS2PrefLen);
                    for (size_t l = 1; l <= maxL; ++l) {
                        if (s2Prefixes.count(v.substr(v.size() - l, l)) != 0) {
                            twoStageFirstBits_[k0 >> 6] |= (1ULL << (k0 & 63));
                            break;
                        }
                    }
                    if (!v.empty()) {
                        char16_t v0 = v[0];
                        if ((s2NonFirstChars[v0 >> 6] >> (v0 & 63)) & 1ULL) {
                            twoStageSecondBits_[k0 >> 6] |= (1ULL << (k0 & 63));
                        }
                    }
                }
            }

            if (!exceptionMap.empty()) {
                for (const auto& kv : exceptionMap) {
                    if (!kv.first.empty()) {
                        char16_t k0 = kv.first[0];
                        twoStageForceBits_[k0 >> 6] |= (1ULL << (k0 & 63));
                        hasTwoStageForce_ = true;
                    }
                }
            }
            MarkTwoStageRiskJiebaWords();
        }

        jiebaDictMissing = (cfg_.wantJieba && !effectiveJieba);
        return true;
    }

    // ------------------------------------------------------------------------
    // Convert UTF-16LE buffer in parallel (Single-Pass, Zero Clipboard, Zero GC)
    // ------------------------------------------------------------------------
    ConvertResult ConvertBuffer(const char16_t* inputBuf, size_t totalLen, int threadCount) const {
        ConvertResult res;
        if (!inputBuf || totalLen == 0) {
            res.output.resize_uninit(1);
            res.output[0] = 0;
            return res;
        }
        if (threadCount < 1) threadCount = 1;

        const size_t targetChunkSize = !effectiveJieba ? 262144 : 65536;
        std::vector<size_t> cuts;
        cuts.reserve((totalLen / targetChunkSize) + 4);
        cuts.push_back(0);
        size_t expectedPos = 0;

        while (expectedPos + targetChunkSize < totalLen) {
            size_t searchStart = expectedPos + targetChunkSize;
            size_t searchEnd = std::min(totalLen, searchStart + targetChunkSize * 3);
            size_t safeCut = std::u16string::npos;
            for (size_t p = searchStart; p < searchEnd; ++p) {
                if (inputBuf[p] == u'\n') { safeCut = p; break; }
            }
            if (safeCut != std::u16string::npos) {
                cuts.push_back(safeCut + 1);
                expectedPos = safeCut + 1;
            } else {
                // Avoid splitting surrogate pairs!
                size_t cutPos = expectedPos + targetChunkSize;
                if (cutPos < totalLen && inputBuf[cutPos] >= 0xDC00 && inputBuf[cutPos] <= 0xDFFF &&
                    inputBuf[cutPos - 1] >= 0xD800 && inputBuf[cutPos - 1] <= 0xDBFF) {
                    ++cutPos;
                }
                cuts.push_back(cutPos);
                expectedPos = cutPos;
            }
        }
        cuts.push_back(totalLen);

        int totalChunks = static_cast<int>(cuts.size()) - 1;
        int workers = std::min(threadCount, totalChunks);

        res.output.resize_uninit(totalLen + 1);
        char16_t* dstBase = res.output.data();

        std::vector<int64_t> chunkCounts(static_cast<size_t>(totalChunks), 0);
        std::vector<uint8_t> hasOverflow(static_cast<size_t>(totalChunks), 0);
        std::vector<std::vector<char16_t>> overflowChunks(static_cast<size_t>(totalChunks));
        std::atomic<int> anyOverflow{0};

        ParallelFor(workers, workers, [&](int workerId) {
            ThreadWorkspace ws;
            for (int t = workerId; t < totalChunks; t += workers) {
                size_t sOff = cuts[t];
                size_t cLen = cuts[t + 1] - sOff;
                if (cLen == 0) continue;

                int64_t localCount = 0;
                bool useOverflow = false;
                if (!effectiveJieba) {
                    ConvertChunkFMM(inputBuf, totalLen, sOff, cLen, dstBase + sOff, ws, localCount, useOverflow);
                } else {
                    ConvertChunkJieba(inputBuf, totalLen, sOff, cLen, dstBase + sOff, ws, localCount, useOverflow);
                }
                chunkCounts[t] = localCount;
                if (useOverflow) {
                    hasOverflow[t] = 1;
                    overflowChunks[t].swap(ws.sb);
                    anyOverflow.store(1, std::memory_order_relaxed);
                }
            }
        });

        int64_t totalCount = 0;
        for (int t = 0; t < totalChunks; ++t) totalCount += chunkCounts[t];
        res.replaceCount = totalCount;

        if (anyOverflow.load(std::memory_order_relaxed) == 0) {
            res.outLen = totalLen;
            res.output[totalLen] = 0;
            return res;
        }

        // Rare case: at least one micro-chunk changed UTF-16 length (BMP <-> surrogate pair)
        std::vector<size_t> outOffsets(static_cast<size_t>(totalChunks) + 1, 0);
        for (int t = 0; t < totalChunks; ++t) {
            size_t clen = hasOverflow[t] ? overflowChunks[t].size() : (cuts[t + 1] - cuts[t]);
            outOffsets[t + 1] = outOffsets[t] + clen;
        }
        size_t finalLen = outOffsets[totalChunks];
        U16Buffer assembled;
        assembled.resize_uninit(finalLen + 1);
        char16_t* asmBase = assembled.data();

        ParallelFor(totalChunks, workers, [&](int t) {
            size_t dstOff = outOffsets[t];
            if (hasOverflow[t]) {
                if (!overflowChunks[t].empty()) {
                    std::memcpy(asmBase + dstOff, overflowChunks[t].data(),
                                overflowChunks[t].size() * sizeof(char16_t));
                }
            } else {
                size_t srcOff = cuts[t];
                size_t clen = cuts[t + 1] - srcOff;
                if (clen > 0) {
                    std::memcpy(asmBase + dstOff, dstBase + srcOff, clen * sizeof(char16_t));
                }
            }
        });
        assembled[finalLen] = 0;
        res.output.swap(assembled);
        res.outLen = finalLen;
        return res;
    }

    // ------------------------------------------------------------------------
    // Jieba segmentation display: same DAG/DP + HMM routing as the Jieba
    // conversion path, but returns the original text with "/" after every
    // segment (macro-version behaviour; no conversion is applied).
    // Caller guarantees effectiveJieba and a short input (<=200 chars).
    // ------------------------------------------------------------------------
    std::u16string SegmentJieba(const char16_t* inputBuf, size_t totalLen, int64_t* outSegCount = nullptr) const {
        if (outSegCount) *outSegCount = 0;
        std::u16string out;
        if (!inputBuf || totalLen == 0 || !effectiveJieba) return out;

        ThreadWorkspace ws;
        const char16_t* localInput = inputBuf;
        size_t len = totalLen;
        int64_t compatCnt = 0;
        if (NormalizeCompatChunk(inputBuf, totalLen, ws.compatBuf, compatCnt)) {
            localInput = ws.compatBuf.data();
            len = ws.compatBuf.size();
        }

        ws.EnsureJieba(len);
        double* routeScore = ws.routeScore.data();
        uint16_t* routeLen = ws.routeLen.data();
        TrieNode** routeNode = ws.routeNode.data();
        TrieNode* const* roots = rootNodes_.data();

        routeScore[len] = 0.0;
        routeLen[len] = 0;
        routeNode[len] = nullptr;

        for (size_t idx = len; idx-- > 0;) {
            char16_t fc = localInput[idx];
            if (IsAsciiSkip(fc)) {
                double rs = routeScore[idx + 1];
                routeScore[idx] = rs;
                routeLen[idx] = 1;
                routeNode[idx] = nullptr;
                while (idx > 0 && IsAsciiSkip(localInput[idx - 1])) {
                    --idx;
                    routeScore[idx] = rs;
                    routeLen[idx] = 1;
                    routeNode[idx] = nullptr;
                }
                continue;
            }
            if (idx + 1 < len && fc >= 0xD800 && fc <= 0xDBFF) {
                char16_t lc = localInput[idx + 1];
                if (lc >= 0xDC00 && lc <= 0xDFFF) {
                    TrieNode* highNode = roots[fc];
                    TrieNode* pairNode = highNode ? highNode->FindChild(lc) : nullptr;
                    if (!pairNode) {
                        routeScore[idx] = (cfg_.macroLogic ? -18.0 : jiebaMinWeight_) + routeScore[idx + 2];
                        routeLen[idx] = 2;
                        routeNode[idx] = nullptr;
                        continue;
                    }
                    double singleW = cfg_.macroLogic ? pairNode->macroJiebaScore
                        : (pairNode->isJiebaWord ? pairNode->logFreq : jiebaMinWeight_);
                    double bestScore = singleW + routeScore[idx + 2];
                    uint16_t bestLen = 2;
                    TrieNode* bestNode = pairNode;
                    if (pairNode->fastMask1 != 0 && idx + 2 < len) {
                        TrieNode* curr = pairNode;
                        size_t j = idx + 2;
                        while (j < len && curr->fastMask1 != 0 && (j + 1 - idx) <= 65535) {
                            char16_t nc = localInput[j];
                            if ((curr->fastMask1 & (1ULL << (nc & 63))) == 0 ||
                                (curr->fastMask2 & (1ULL << ((nc >> 6) & 63))) == 0) break;
                            TrieNode* nxt = curr->FindChild(nc);
                            if (!nxt) break;
                            curr = nxt;
                            bool isValid = cfg_.macroLogic ? ((curr->segFlags & MACRO_VALID_WORD_BIT) != 0) : curr->isJiebaWord;
                            if (isValid) {
                                double sc = (cfg_.macroLogic ? curr->macroJiebaScore : curr->logFreq) + routeScore[j + 1];
                                if (sc > bestScore) {
                                    bestScore = sc;
                                    bestLen = static_cast<uint16_t>(j + 1 - idx);
                                    bestNode = curr;
                                }
                            }
                            ++j;
                        }
                    }
                    routeScore[idx] = bestScore;
                    routeLen[idx] = bestLen;
                    routeNode[idx] = bestNode;
                    continue;
                }
            }
            TrieNode* node = roots[fc];
            if (!node) {
                routeScore[idx] = (cfg_.macroLogic ? -18.0 : jiebaMinWeight_) + routeScore[idx + 1];
                routeLen[idx] = 1;
                routeNode[idx] = nullptr;
                continue;
            }
            double singleW = cfg_.macroLogic ? node->macroJiebaScore
                : (node->isJiebaWord ? node->logFreq : jiebaMinWeight_);
            double bestScore = singleW + routeScore[idx + 1];
            uint16_t bestLen = 1;
            TrieNode* bestNode = node;
            if (node->fastMask1 != 0 && idx + 1 < len) {
                TrieNode* curr = node;
                size_t j = idx + 1;
                while (j < len && curr->fastMask1 != 0 && (j + 1 - idx) <= 65535) {
                    char16_t nc = localInput[j];
                    if ((curr->fastMask1 & (1ULL << (nc & 63))) == 0 ||
                        (curr->fastMask2 & (1ULL << ((nc >> 6) & 63))) == 0) break;
                    TrieNode* nxt = curr->FindChild(nc);
                    if (!nxt) break;
                    curr = nxt;
                    bool isValid = cfg_.macroLogic ? ((curr->segFlags & MACRO_VALID_WORD_BIT) != 0) : curr->isJiebaWord;
                    if (isValid) {
                        double sc = (cfg_.macroLogic ? curr->macroJiebaScore : curr->logFreq) + routeScore[j + 1];
                        if (sc > bestScore) {
                            bestScore = sc;
                            bestLen = static_cast<uint16_t>(j + 1 - idx);
                            bestNode = curr;
                        }
                    }
                    ++j;
                }
            }
            routeScore[idx] = bestScore;
            routeLen[idx] = bestLen;
            routeNode[idx] = bestNode;
        }

        // HMM Viterbi on consecutive OOV single CJK characters (same as conversion)
        if (hmm_) {
            size_t ptr = 0;
            while (ptr < len) {
                if (IsAsciiSkip(localInput[ptr])) {
                    while (ptr < len && IsAsciiSkip(localInput[ptr])) ++ptr;
                    continue;
                }
                size_t wL = routeLen[ptr];
                if (wL == 0) wL = 1;
                size_t nxt = ptr + wL;
                if (IsHmmUnit(localInput, len, ptr, wL, routeNode[ptr])) {
                    size_t endPtr = nxt;
                    bool hasAstral = (wL == 2);
                    size_t runeCount = 1;
                    while (endPtr < len) {
                        size_t w2 = routeLen[endPtr];
                        if (w2 == 0) w2 = 1;
                        if (IsHmmUnit(localInput, len, endPtr, w2, routeNode[endPtr])) {
                            if (w2 == 2) hasAstral = true;
                            endPtr += w2;
                            ++runeCount;
                        } else break;
                    }
                    if (runeCount > 1 && (!cfg_.macroLogic || runeCount <= 50)) {
                        RunViterbi(hmm_.get(), ws, localInput, ptr, endPtr - ptr, hasAstral);
                    }
                    ptr = endPtr;
                } else {
                    ptr = nxt;
                }
            }
        }

        out.reserve(len + len / 2 + 1);
        int64_t segCount = 0;
        size_t i = 0;
        while (i < len) {
            size_t segLen;
            if (IsAsciiSkip(localInput[i])) {
                // Guaranteed-boundary ASCII (never inside a Jieba word):
                // group the run as one display segment, macro-version style.
                size_t j = i;
                while (j < len && IsAsciiSkip(localInput[j])) ++j;
                segLen = j - i;
            } else {
                // Follow the actual route, incl. ASCII-prefixed segments
                // (e.g. A型肝炎 when align-official is off).
                segLen = routeLen[i];
                if (segLen == 0) segLen = 1;
                if (i + segLen > len) segLen = len - i;
            }
            out.append(localInput + i, segLen);
            out.push_back(u'/');
            ++segCount;
            i += segLen;
        }
        if (outSegCount) *outSegCount = segCount;
        return out;
    }

private:
    EngineConfig cfg_;
    std::unique_ptr<TrieArena> mainArena_;
    std::vector<TrieNode*> rootNodes_;
    std::vector<ResolvedEntry> resolvedTable_;

    std::vector<uint32_t> compatBmp_;
    std::vector<uint32_t> compatP2_;
    bool hasCompatP2_ = false;
    // 128-bit ASCII fast-skip mask (replaces the old hasLowRoot_ boolean,
    // which any ASCII-prefixed dictionary word disabled entirely).
    // A bit is set only when the ASCII char (a) never appears in any
    // multi-char Jieba word in the Trie, so no segment can start at, end
    // at, or cross it, and (b) converts to itself (fastTable_[c] == c).
    // Such chars are segment boundaries by construction: DP score is a
    // constant offset, HMM never includes ASCII, and Stage-2 output is
    // the input char, so the fast paths below are exact.
    uint64_t asciiSkipMask_[2] = {0, 0};
    uint64_t jiebaMultiAsciiMask_[2] = {0, 0}; // ASCII chars in multi-char Jieba words
    bool IsAsciiSkip(char16_t c) const {
        return c < 128 && ((asciiSkipMask_[c >> 6] >> (c & 63)) & 1ULL) != 0;
    }
    bool hasCrossCheck_ = false;
    bool hasDerivedGuard_ = false;
    std::unique_ptr<TrieArena> protectArena_;
    std::vector<TrieNode*> protectRoots_;

    static constexpr uint16_t SEG_WORD_BIT         = 0x0001;
    static constexpr uint16_t CROSS_CHECK_BIT      = 0x0002;
    static constexpr uint16_t SEG_PREFIX_BIT       = 0x0004;
    static constexpr uint16_t DERIVED_KEY_BIT      = 0x0008;
    static constexpr uint16_t PROTECT_WORD_BIT     = 0x0010;
    static constexpr uint16_t PROTECT_PREFIX_BIT   = 0x0020;
    static constexpr uint16_t TWO_STAGE_RISK_BIT   = 0x0040;
    static constexpr uint16_t VISION_ANCHOR_BIT    = 0x0100;
    static constexpr uint16_t VISION_VOCAB_BIT     = 0x0200;
    static constexpr uint16_t CTX_ANCHOR_BIT       = 0x0400;
    static constexpr uint16_t MACRO_VALID_WORD_BIT = 0x0800;
static constexpr uint16_t JIEBA_RES_READY_BIT  = 0x1000;
static constexpr uint16_t JIEBA_RES_CHANGED_BIT = 0x2000;

    // Macro Logic (Mode 2) runtime state
    bool macroCtxEnabled_ = false;
    bool macroCtxLogicEnabled_ = false;
    bool macroVisionEnabled_ = false;
    bool hasVisionAnchors_ = false;
    std::vector<std::vector<ContextRule>> contextRules_;
    std::vector<uint8_t> hasContextLogic_;
    std::unordered_set<uint32_t> sn2Set_;
    uint64_t sn2FirstMask1_ = 0;
    uint64_t sn2FirstMask2_ = 0;
    std::vector<std::vector<PhraseRule>> phraseRules_;
    std::vector<uint8_t> hasPhraseLogicStart_;
    std::vector<int> maxPhraseThreshold_;
    std::vector<uint8_t> isBarrierSymbol_;
    std::vector<uint8_t> isAnchorStart_;

    static void SplitSpacesU16(const std::u16string& s, size_t start, size_t end,
                               std::vector<std::u16string>& out) {
        out.clear();
        size_t p = start;
        while (p < end) {
            while (p < end && IsWs(s[p])) ++p;
            if (p >= end) break;
            size_t tokStart = p;
            while (p < end && !IsWs(s[p])) ++p;
            out.push_back(s.substr(tokStart, p - tokStart));
        }
    }

    static bool ParseAsciiIntU16(const std::u16string& s, int& outVal) {
        std::u16string t = TrimUtf16(s);
        if (t.empty()) return false;
        size_t p = 0;
        bool neg = false;
        if (t[p] == u'-') { neg = true; ++p; }
        else if (t[p] == u'+') { ++p; }
        if (p >= t.size()) return false;
        int64_t val = 0;
        for (; p < t.size(); ++p) {
            if (t[p] < u'0' || t[p] > u'9') return false;
            val = val * 10 + (t[p] - u'0');
        }
        outVal = static_cast<int>(neg ? -val : val);
        return true;
    }

    static void ReplaceAllU16(std::u16string& s, const std::u16string& from, const std::u16string& to) {
        if (from.empty()) return;
        size_t pos = 0;
        while ((pos = s.find(from, pos)) != std::u16string::npos) {
            s.replace(pos, from.size(), to);
            pos += to.size();
        }
    }

    static void ExtractMacroSet(const JseeStructureExtractor& extractor, const std::u16string& name,
                                std::unordered_set<std::u16string>& out) {
        std::u16string body;
        if (!extractor.TryGetConstSetBody(name, body)) return;
        size_t p = 0, len = body.size();
        while (p < len) {
            char16_t c = body[p];
            if (c == u'"' || c == u'\'') {
                char16_t q = c;
                size_t start = ++p;
                while (p < len && body[p] != q) ++p;
                if (p > start) out.insert(body.substr(start, p - start));
                if (p < len) ++p;
            } else {
                ++p;
            }
        }
    }

    void CompileContextLogic(const JseeStructureExtractor& extractor,
                             const std::function<std::u16string(const std::u16string&)>& applyTWVariants,
                             bool& outHasCompiled) {
        outHasCompiled = false;
        std::u16string mVal, sn2Val, ctxBody;
        extractor.TryGetConstString(u"m", mVal);
        extractor.TryGetConstString(u"sn2", sn2Val);
        if (!sn2Val.empty()) {
            size_t p = 0, len = sn2Val.size();
            while (p < len) {
                size_t bar = sn2Val.find(u'|', p);
                if (bar == std::u16string::npos) bar = len;
                if (bar - p == 2) {
                    char16_t c0 = sn2Val[p], c1 = sn2Val[p + 1];
                    sn2Set_.insert((static_cast<uint32_t>(c0) << 16) | static_cast<uint32_t>(c1));
                    sn2FirstMask1_ |= 1ULL << (c0 & 63);
                    sn2FirstMask2_ |= 1ULL << ((c0 >> 6) & 63);
                }
                p = (bar < len) ? (bar + 1) : len;
            }
        }
        if (!extractor.TryGetConstObjectBody(u"ContextLogicData", ctxBody)) return;

        size_t p = 0, len = ctxBody.size();
        while (p < len) {
            while (p < len && (IsWs(ctxBody[p]) || ctxBody[p] == u',')) ++p;
            if (p >= len) break;
            if (p + 1 < len && ctxBody[p] == u'/' && ctxBody[p + 1] == u'/') {
                while (p < len && ctxBody[p] != u'\n') ++p;
                continue;
            }
            if (p + 1 < len && ctxBody[p] == u'/' && ctxBody[p + 1] == u'*') {
                p += 2;
                while (p + 1 < len && !(ctxBody[p] == u'*' && ctxBody[p + 1] == u'/')) ++p;
                if (p + 1 < len) p += 2;
                continue;
            }

            std::u16string idStr;
            if (ctxBody[p] == u'"' || ctxBody[p] == u'\'') {
                char16_t q = ctxBody[p++];
                size_t s = p;
                while (p < len && ctxBody[p] != q) ++p;
                idStr = ctxBody.substr(s, p - s);
                if (p < len) ++p;
            } else {
                size_t s = p;
                while (p < len && !IsWs(ctxBody[p]) && ctxBody[p] != u':') ++p;
                idStr = ctxBody.substr(s, p - s);
            }

            while (p < len && IsWs(ctxBody[p])) ++p;
            if (p >= len || ctxBody[p] != u':') { ++p; continue; }
            ++p;
            while (p < len && IsWs(ctxBody[p])) ++p;
            if (p >= len || ctxBody[p] != u'[') continue;
            ++p;

            char16_t anchorChar = 0;
            if (idStr.size() > 2 && idStr[0] == u'0' && (idStr[1] == u'x' || idStr[1] == u'X')) {
                uint32_t hexv = 0;
                for (size_t hi = 2; hi < idStr.size(); ++hi) {
                    char16_t hc = idStr[hi];
                    hexv <<= 4;
                    if (hc >= u'0' && hc <= u'9') hexv |= static_cast<uint32_t>(hc - u'0');
                    else if (hc >= u'A' && hc <= u'F') hexv |= static_cast<uint32_t>(hc - u'A' + 10);
                    else if (hc >= u'a' && hc <= u'f') hexv |= static_cast<uint32_t>(hc - u'a' + 10);
                }
                anchorChar = static_cast<char16_t>(hexv);
            } else if (!idStr.empty()) {
                anchorChar = idStr[0];
            }

            std::vector<ContextRule> orderedRules;
            while (p < len && ctxBody[p] != u']') {
                if (p + 1 < len && ctxBody[p] == u'/' && ctxBody[p + 1] == u'/') {
                    while (p < len && ctxBody[p] != u'\n') ++p;
                    continue;
                }
                if (ctxBody[p] == u'"' || ctxBody[p] == u'\'') {
                    char16_t q = ctxBody[p++];
                    size_t rs = p;
                    while (p < len && ctxBody[p] != q) ++p;
                    std::u16string line = TrimUtf16(ctxBody.substr(rs, p - rs));
                    if (p < len) ++p;

                    size_t arrow = line.find(u"=>");
                    if (arrow == std::u16string::npos) continue;
                    std::u16string condPart = TrimUtf16(line.substr(0, arrow));
                    std::u16string targetPart = TrimUtf16(line.substr(arrow + 2));

                    ContextRule rule;
                    rule.target = applyTWVariants(targetPart);
                    if (condPart.size() >= 7 && condPart.compare(0, 7, u"default") == 0) {
                        orderedRules.push_back(std::move(rule));
                        continue;
                    }

                    std::vector<std::u16string> tokens;
                    SplitSpacesU16(condPart, 0, condPart.size(), tokens);
                    for (auto& temp : tokens) {
                        ContextCondition cond;
                        if (!temp.empty() && temp[0] == u'!') {
                            cond.isExclude = true;
                            temp.erase(temp.begin());
                        }
                        size_t colon = temp.find(u':');
                        if (colon == std::u16string::npos) continue;
                        std::u16string offStr = TrimUtf16(temp.substr(0, colon));
                        cond.charSet = TrimUtf16(temp.substr(colon + 1));
                        ParseAsciiIntU16(offStr, cond.offset);
                        if (cond.charSet == u"@sn2") {
                            cond.isSn2 = true;
                        } else {
                            ReplaceAllU16(cond.charSet, u"@m", mVal);
                            ReplaceAllU16(cond.charSet, u"@s", u" \r\n");
                        }
                        cond.Compile();
                        rule.conds.push_back(std::move(cond));
                    }

                    if (rule.conds.size() > 1) {
                        std::sort(rule.conds.begin(), rule.conds.end(), [](const ContextCondition& a, const ContextCondition& b) {
                            if (a.isExclude != b.isExclude) return !a.isExclude;
                            size_t la = a.isSn2 ? 100 : a.charSet.size();
                            size_t lb = b.isSn2 ? 100 : b.charSet.size();
                            return la < lb;
                        });
                    }
                    orderedRules.push_back(std::move(rule));
                } else {
                    ++p;
                }
            }
            if (p < len && ctxBody[p] == u']') ++p;

            if (!orderedRules.empty() && anchorChar != 0) {
                contextRules_[anchorChar] = std::move(orderedRules);
                hasContextLogic_[anchorChar] = 1;
                outHasCompiled = true;
            }
        }
    }

    void LoadPhraseLogic(const JseeStructureExtractor& extractor,
                         const std::function<std::u16string(const std::u16string&)>& applyTWVariants) {
        const std::u16string barriers = u"\u3002.\uFF0C,\uFF01!\uFF1F?\uFF1B;\u2026\n\r";
        for (char16_t b : barriers) isBarrierSymbol_[b] = 1;

        std::u16string body;
        if (!extractor.TryGetConstObjectBody(u"PhraseLogic", body)) return;

        size_t p = 0, len = body.size();
        while (p < len) {
            while (p < len && (IsWs(body[p]) || body[p] == u',')) ++p;
            if (p >= len) break;
            if (p + 1 < len && body[p] == u'/' && body[p + 1] == u'/') {
                while (p < len && body[p] != u'\n') ++p;
                continue;
            }
            if (p + 1 < len && body[p] == u'/' && body[p + 1] == u'*') {
                p += 2;
                while (p + 1 < len && !(body[p] == u'*' && body[p + 1] == u'/')) ++p;
                if (p + 1 < len) p += 2;
                continue;
            }
            if (body[p] != u'"') { ++p; continue; }
            size_t ks = ++p;
            while (p < len && body[p] != u'"') ++p;
            std::u16string k = body.substr(ks, p - ks);
            if (p < len) ++p;

            while (p < len && IsWs(body[p])) ++p;
            if (p >= len || body[p] != u':') continue;
            ++p;
            while (p < len && IsWs(body[p])) ++p;
            if (p >= len || body[p] != u'"') continue;
            size_t vs = ++p;
            while (p < len && body[p] != u'"') ++p;
            std::u16string v = body.substr(vs, p - vs);
            if (p < len) ++p;

            for (char16_t& ch : v) if (ch == u'\t') ch = u' ';

            PhraseRule rule;
            rule.key = k;
            rule.windowSize = 6;
            rule.punctMode = 1;
            rule.lenThreshold = 4;

            // Parse optional trailing {w, p[, t]}
            size_t lb = v.rfind(u'{');
            size_t rb = (lb != std::u16string::npos) ? v.find(u'}', lb) : std::u16string::npos;
            if (lb != std::u16string::npos && rb != std::u16string::npos) {
                std::u16string inside = v.substr(lb + 1, rb - lb - 1);
                std::vector<int> nums;
                size_t ip = 0;
                while (ip < inside.size()) {
                    size_t cm = inside.find(u',', ip);
                    if (cm == std::u16string::npos) cm = inside.size();
                    int nv = 0;
                    if (ParseAsciiIntU16(inside.substr(ip, cm - ip), nv)) nums.push_back(nv);
                    ip = (cm < inside.size()) ? (cm + 1) : inside.size();
                }
                if (nums.size() >= 2 && nums[0] >= 1 && nums[0] <= 9 && (nums[1] == 0 || nums[1] == 1)) {
                    rule.windowSize = nums[0];
                    rule.punctMode = nums[1];
                    if (nums.size() >= 3 && nums[2] >= 4 && nums[2] <= 9) rule.lenThreshold = nums[2];
                    v = TrimUtf16(v.substr(0, lb));
                }
            }

            // Parse: "note target [leftTags] [rightTags]" (preserve empty [] blocks!)
            size_t b1Open = v.find(u'[');
            std::u16string headPart = (b1Open == std::u16string::npos) ? v : v.substr(0, b1Open);
            std::vector<std::u16string> headToks;
            SplitSpacesU16(headPart, 0, headPart.size(), headToks);
            std::u16string rawTarget = (headToks.size() > 1) ? headToks[1] : (headToks.empty() ? u"" : headToks[0]);
            rule.target = rawTarget.empty() ? rawTarget : applyTWVariants(rawTarget);

            auto parseTagBlock = [](const std::u16string& block,
                                    std::vector<std::u16string>& atInc, std::vector<std::u16string>& ctInc,
                                    std::vector<std::u16string>& atExc, std::vector<std::u16string>& ctExc) {
                size_t tp = 0, tlen = block.size();
                while (tp < tlen) {
                    size_t bar = block.find(u'|', tp);
                    if (bar == std::u16string::npos) bar = tlen;
                    std::u16string tag = block.substr(tp, bar - tp);
                    if (!tag.empty()) {
                        bool isEx = (tag[0] == u'!');
                        if (isEx) tag.erase(tag.begin());
                        if (!tag.empty()) {
                            bool isAt = (tag[0] == u'@');
                            if (isAt) tag.erase(tag.begin());
                            if (isEx) {
                                if (isAt) atExc.push_back(std::move(tag));
                                else ctExc.push_back(std::move(tag));
                            } else {
                                if (isAt) atInc.push_back(std::move(tag));
                                else ctInc.push_back(std::move(tag));
                            }
                        }
                    }
                    tp = (bar < tlen) ? (bar + 1) : tlen;
                }
            };

            if (b1Open != std::u16string::npos) {
                size_t b1Close = v.find(u']', b1Open + 1);
                if (b1Close != std::u16string::npos) {
                    parseTagBlock(v.substr(b1Open + 1, b1Close - b1Open - 1),
                                  rule.leftAtInc, rule.leftContainsInc, rule.leftAtExc, rule.leftContainsExc);
                    size_t b2Open = v.find(u'[', b1Close + 1);
                    if (b2Open != std::u16string::npos) {
                        size_t b2Close = v.find(u']', b2Open + 1);
                        if (b2Close != std::u16string::npos) {
                            parseTagBlock(v.substr(b2Open + 1, b2Close - b2Open - 1),
                                          rule.rightAtInc, rule.rightContainsInc, rule.rightAtExc, rule.rightContainsExc);
                        }
                    }
                }
            }

            rule.includeRuleCount = static_cast<int>(rule.leftAtInc.size() + rule.leftContainsInc.size() +
                                                     rule.rightAtInc.size() + rule.rightContainsInc.size());

            if (!k.empty()) {
                char16_t fc = k[0];
                if (!hasPhraseLogicStart_[fc]) {
                    hasPhraseLogicStart_[fc] = 1;
                    maxPhraseThreshold_[fc] = 4;
                }
                if (rule.lenThreshold > maxPhraseThreshold_[fc]) maxPhraseThreshold_[fc] = rule.lenThreshold;
                phraseRules_[fc].push_back(std::move(rule));
            }
        }
    }

    void AddAnchorFlag(const std::u16string& key, uint16_t flagBit) {
        if (key.empty()) return;
        char16_t fc = key[0];
        TrieNode* node = rootNodes_[fc];
        if (!node) {
            node = mainArena_->AllocNode();
            rootNodes_[fc] = node;
        }
        for (size_t i = 1; i < key.size(); ++i) {
            node = mainArena_->GetOrAddChild(node, key[i]);
        }
        node->segFlags |= flagBit;
    }

    static void PrepareMacroNodeScoreRec(TrieNode* node, int wordLen, double rootPenalty) {
        double wf = node->isJiebaWord ? node->logFreq : -18.0;
        if (node->isJiebaWord || node->HasValue()) node->segFlags |= MACRO_VALID_WORD_BIT;

        double dictBonus = 0.0;
        if (wordLen > 1 && node->HasValue()) {
            if (wordLen >= 4) dictBonus = 17.0;
            else if (wordLen == 3) dictBonus = 7.0;
            else dictBonus = 3.0;
        }
        double freqBonus = 0.0;
        if (wordLen > 1 && node->isJiebaWord) {
            if (wf > -9.2) freqBonus = 11.0;
            else if (wf > -9.9) freqBonus = 9.0;
            else if (wf > -10.3) freqBonus = 7.0;
            else if (wf > -11.0) freqBonus = 5.0;
            else if (wf > -13.3) freqBonus = 3.5;
            else if (wf > -15.5) freqBonus = 2.0;
            else if (wf > -16.5) freqBonus = 0.5;
            else freqBonus = 0.1;
            if (wordLen >= 4) freqBonus += 9.0;
            else if (wordLen == 3) freqBonus += 3.0;
        }
        double extra = 0.0;
        if (wordLen > 1) {
            if (node->segFlags & VISION_ANCHOR_BIT) extra += (wordLen == 2) ? -2.5 : -0.5;
            if (node->segFlags & CTX_ANCHOR_BIT) extra += -0.5;
            if (node->segFlags & VISION_VOCAB_BIT) extra += 15.0;
        } else {
            extra = rootPenalty;
        }
        node->macroJiebaScore = wf + dictBonus + freqBonus + extra;

        if (node->mode == 3) {
            for (uint32_t i = 0; i < node->HashCap(); ++i) {
                if (node->ptr[i].node) PrepareMacroNodeScoreRec(node->ptr[i].node, wordLen + 1, 0.0);
            }
        } else if (node->mode == 1) {
            PrepareMacroNodeScoreRec(node->singleNode, wordLen + 1, 0.0);
        } else if (node->mode == 2) {
            for (uint32_t i = 0; i < node->count; ++i) {
                PrepareMacroNodeScoreRec(node->ptr[i].node, wordLen + 1, 0.0);
            }
        }
    }

    void PrecomputeMacroJiebaScores() {
        // Exact codepoints copied from BoostCVT_Core.hpp (kOneToManyS2T / kOneToManyT2S)
        static const char16_t kOneToManyS2T[] = {
            0x3439, 0x4E07, 0x4E11, 0x4E2A, 0x4E30, 0x4E86, 0x4E8E, 0x4E91, 0x4E98, 0x4EC6, 0x4EC7, 0x4ED1, 0x4EF7, 0x4EFF, 0x4F19, 0x4F59,
            0x4F5B, 0x4F63, 0x4FCA, 0x4FEE, 0x501F, 0x50F5, 0x514B, 0x515A, 0x5177, 0x51A2, 0x51AC, 0x51B2, 0x51C4, 0x51C6, 0x51CC, 0x51E0,
            0x51F6, 0x51FA, 0x5212, 0x522B, 0x522E, 0x5236, 0x52CB, 0x5343, 0x5347, 0x535C, 0x5360, 0x5364, 0x5377, 0x5382, 0x5386, 0x5398,
            0x53C2, 0x53D1, 0x53EA, 0x53F0, 0x53F6, 0x53F9, 0x5401, 0x5403, 0x5408, 0x540A, 0x540C, 0x540E, 0x5411, 0x5423, 0x5446, 0x5468,
            0x54A8, 0x54B8, 0x54BD, 0x54C4, 0x54D7, 0x5507, 0x556E, 0x5582, 0x566A, 0x56DE, 0x56E2, 0x56F0, 0x5750, 0x575B, 0x575D, 0x576F,
            0x57D9, 0x5824, 0x590D, 0x592B, 0x5938, 0x5939, 0x5978, 0x59DC, 0x5A18, 0x5A34, 0x5B81, 0x5B83, 0x5BB6, 0x5C1D, 0x5C38, 0x5C3D,
            0x5C40, 0x5CA9, 0x5CB3, 0x5DE8, 0x5E03, 0x5E18, 0x5E2D, 0x5E72, 0x5E76, 0x5E78, 0x5E7F, 0x5EB5, 0x5F25, 0x5F26, 0x5F53, 0x5F55,
            0x5F69, 0x5F81, 0x5F84, 0x5FA1, 0x5FD7, 0x5FF5, 0x6064, 0x6076, 0x6108, 0x613F, 0x621A, 0x6247, 0x624D, 0x624E, 0x6258, 0x6263,
            0x6298, 0x62B5, 0x62D0, 0x62FF, 0x6302, 0x6328, 0x633D, 0x6346, 0x634D, 0x636E, 0x641C, 0x6446, 0x6597, 0x65A4, 0x65AB, 0x65CB,
            0x6606, 0x6697, 0x66F2, 0x672D, 0x672F, 0x6731, 0x6734, 0x6746, 0x6760, 0x676F, 0x6770, 0x677E, 0x677F, 0x6781, 0x679C, 0x67AA,
            0x67DC, 0x6817, 0x6838, 0x6881, 0x68F1, 0x6A97, 0x6B32, 0x6BC1, 0x6C47, 0x6C88, 0x6CBE, 0x6CDB, 0x6CE8, 0x6D5A, 0x6D82, 0x6D8C,
            0x6DC0, 0x6E38, 0x6EAA, 0x6EDF, 0x6F13, 0x6F84, 0x70BC, 0x70DF, 0x7130, 0x718F, 0x72F8, 0x73A9, 0x7405, 0x7487, 0x75C7, 0x7682,
            0x77E9, 0x786E, 0x7877, 0x79C1, 0x79CB, 0x79CD, 0x7A57, 0x7B51, 0x7B71, 0x7B7E, 0x7CCA, 0x7CFB, 0x7D2F, 0x7EA4, 0x7EF1, 0x7EF7,
            0x8007, 0x80C4, 0x80CC, 0x80DC, 0x80E1, 0x810F, 0x814A, 0x814C, 0x81BB, 0x81F4, 0x820D, 0x8273, 0x82B8, 0x82CF, 0x82D4, 0x82F9,
            0x8303, 0x8350, 0x8361, 0x836B, 0x836F, 0x83B7, 0x8499, 0x8511, 0x85E4, 0x866B, 0x869D, 0x8721, 0x874E, 0x8868, 0x8885, 0x88E5,
            0x8BC1, 0x8C25, 0x8C37, 0x8C46, 0x8C61, 0x8D5D, 0x8D5E, 0x8DD6, 0x8F9F, 0x8FF9, 0x9002, 0x90C1, 0x9178, 0x91C7, 0x91CC, 0x9274,
            0x9488, 0x949F, 0x94A5, 0x94AB, 0x94BB, 0x94F2, 0x94FE, 0x9504, 0x952B, 0x954B, 0x954E, 0x9562, 0x9570, 0x95F2, 0x96D5, 0x9762,
            0x987B, 0x9965, 0x9E47, 0x6D12, 0x8671, 0x6E7F, 0x889C
        };
        static const char16_t kOneToManyT2S[] = {
            0x4E48, 0x4E7E, 0x4EDD, 0x4FF1, 0x50CF, 0x5118, 0x524B, 0x5283, 0x5284, 0x52E3, 0x53DA, 0x5412, 0x54E9, 0x5586, 0x5641, 0x5679,
            0x574F, 0x5803, 0x5925, 0x5D19, 0x5EEC, 0x5F77, 0x5FB5, 0x6230, 0x625E, 0x64E3, 0x65BC, 0x6607, 0x6900, 0x690F, 0x6C3E, 0x6C88,
            0x6DFC, 0x6F82, 0x700B, 0x7030, 0x7274, 0x7287, 0x7526, 0x752F, 0x756B, 0x77AD, 0x7906, 0x7947, 0x7955, 0x7B66, 0x7B9A, 0x7D5C,
            0x7DB5, 0x7DDA, 0x8011, 0x8129, 0x83C9, 0x8490, 0x85B9, 0x85C9, 0x860B, 0x8879, 0x88B7, 0x896C, 0x8986, 0x8A17, 0x8A22, 0x8AEB,
            0x8AEE, 0x8B7E, 0x8B8E, 0x8C3F, 0x8CB2, 0x8CB7, 0x8FFA, 0x9015, 0x90A8, 0x91D0, 0x9245, 0x934A, 0x937E, 0x93C7, 0x946A, 0x9481,
            0x958B, 0x9592, 0x962A, 0x965E, 0x9766, 0x97DD, 0x982B, 0x9858, 0x98BA, 0x9918, 0x992C, 0x9931, 0x9935, 0x9A44, 0x9D70, 0x9EAA,
            0x9EB4, 0x9EB5, 0x9EBC, 0x9EBD, 0x9F67, 0x9FA2
        };
        std::vector<uint8_t> isOneToMany(65536, 0);
        if (!cfg_.isT2S) {
            for (char16_t c : kOneToManyS2T) isOneToMany[c] = 1;
        } else {
            for (char16_t c : kOneToManyT2S) isOneToMany[c] = 1;
        }
        ParallelFor(256, cfg_.threadCount, [&](int block) {
            int rStart = block << 8;
            int rEnd = rStart + 256;
            for (int ri = rStart; ri < rEnd; ++ri) {
                if (rootNodes_[ri]) {
                    PrepareMacroNodeScoreRec(rootNodes_[ri], 1, isOneToMany[ri] ? -7.0 : 0.0);
                }
            }
        });
    }

    const std::u16string* EvaluateContextLogic(char16_t anchorChar, size_t idx,
                                               const char16_t* text, size_t textLen) const {
        const auto& rules = contextRules_[anchorChar];
        for (const auto& rule : rules) {
            bool isMatch = true;
            for (const auto& cond : rule.conds) {
                int64_t targetIdx = static_cast<int64_t>(idx) + cond.offset;
                if (cond.isSn2) {
                    bool exists = false;
                    if (targetIdx >= 0 && static_cast<size_t>(targetIdx + 1) < textLen) {
                        char16_t c0 = text[targetIdx];
                        if ((sn2FirstMask1_ & (1ULL << (c0 & 63))) != 0 &&
                            (sn2FirstMask2_ & (1ULL << ((c0 >> 6) & 63))) != 0) {
                            uint32_t key = (static_cast<uint32_t>(c0) << 16) | static_cast<uint32_t>(text[targetIdx + 1]);
                            if (sn2Set_.find(key) != sn2Set_.end()) exists = true;
                        }
                    }
                    if (cond.isExclude ? exists : !exists) { isMatch = false; break; }
                } else {
                    char16_t testChar = (targetIdx >= 0 && static_cast<size_t>(targetIdx) < textLen) ? text[targetIdx] : u' ';
                    bool charExists = false;
                    if (cond.isSingleChar) {
                        charExists = (testChar == cond.singleChar);
                    } else if ((cond.mask1 & (1ULL << (testChar & 63))) != 0 &&
                               (cond.mask2 & (1ULL << ((testChar >> 6) & 63))) != 0) {
                        if (!cond.hashTable.empty()) {
                            uint32_t needle = static_cast<uint32_t>(testChar) + 1;
                            uint32_t slot = (static_cast<uint32_t>(testChar) ^ (static_cast<uint32_t>(testChar) >> 6)) & cond.hashMask;
                            while (true) {
                                uint32_t entry = cond.hashTable[slot];
                                if (entry == 0) break;
                                if (entry == needle) { charExists = true; break; }
                                slot = (slot + 1) & cond.hashMask;
                            }
                        } else {
                            for (char16_t c : cond.charSet) {
                                if (c == testChar) { charExists = true; break; }
                            }
                        }
                    }
                    if (cond.isExclude ? charExists : !charExists) { isMatch = false; break; }
                }
            }
            if (isMatch) return &rule.target;
        }
        return nullptr;
    }

    static bool MacroIsExactMatchAt(const char16_t* input, size_t inputLen, int64_t start, const std::u16string& target) {
        size_t tLen = target.size();
        if (start < 0 || static_cast<size_t>(start) + tLen > inputLen) return false;
        return std::memcmp(input + start, target.data(), tLen * sizeof(char16_t)) == 0;
    }

    static bool MacroHasLeftAt(const char16_t* input, size_t inputLen, size_t absIdx, const std::vector<std::u16string>& tags) {
        for (const auto& t : tags) {
            if (MacroIsExactMatchAt(input, inputLen, static_cast<int64_t>(absIdx) - static_cast<int64_t>(t.size()), t)) return true;
        }
        return false;
    }

    static bool MacroHasRightAt(const char16_t* input, size_t inputLen, size_t rightStart, const std::vector<std::u16string>& tags) {
        for (const auto& t : tags) {
            if (MacroIsExactMatchAt(input, inputLen, static_cast<int64_t>(rightStart), t)) return true;
        }
        return false;
    }

    static bool MacroHasContains(const char16_t* src, size_t viewStart, size_t viewLen, const std::vector<std::u16string>& tags) {
        if (tags.empty() || viewLen == 0) return false;
        for (const auto& target : tags) {
            size_t tLen = target.size();
            if (tLen == 0) return true;
            if (tLen > viewLen) continue;
            char16_t first = target[0];
            size_t limit = viewStart + viewLen - tLen;
            for (size_t p = viewStart; p <= limit; ++p) {
                if (src[p] == first) {
                    if (tLen == 1 || std::memcmp(src + p + 1, target.data() + 1, (tLen - 1) * sizeof(char16_t)) == 0) {
                        return true;
                    }
                }
            }
        }
        return false;
    }

    bool TryApplyPhraseLogic(size_t i, size_t start, size_t len, const char16_t* input, size_t inputLen,
                             int64_t& localReplaceCount, const std::u16string*& matchedTarget, size_t& matchLen) const {
        char16_t fc = input[start + i];
        const auto& rules = phraseRules_[fc];
        if (rules.empty()) return false;

        size_t absIdx = start + i;
        const PhraseRule* best = nullptr;
        size_t maxKLen = 0;
        for (const auto& rule : rules) {
            size_t kLen = rule.key.size();
            if (kLen > maxKLen && i + kLen <= len) {
                if (std::memcmp(input + absIdx, rule.key.data(), kLen * sizeof(char16_t)) == 0) {
                    maxKLen = kLen;
                    best = &rule;
                }
            }
        }
        if (!best) return false;

        size_t winSize = static_cast<size_t>(best->windowSize);
        bool barrierActive = (best->punctMode == 0);

        size_t leftStart = absIdx;
        size_t scanLeft = 0;
        while (leftStart > 0 && scanLeft < winSize) {
            if (barrierActive && isBarrierSymbol_[input[leftStart - 1]]) break;
            --leftStart;
            ++scanLeft;
        }
        size_t leftLen = absIdx - leftStart;

        size_t rightStart = absIdx + maxKLen;
        size_t rightEndLimit = std::min(inputLen, rightStart + winSize);
        size_t rightScanEnd = rightStart;
        while (rightScanEnd < rightEndLimit) {
            if (barrierActive && isBarrierSymbol_[input[rightScanEnd]]) break;
            ++rightScanEnd;
        }
        size_t rightLen = rightScanEnd - rightStart;

        if (MacroHasLeftAt(input, inputLen, absIdx, best->leftAtExc) ||
            MacroHasContains(input, leftStart, leftLen, best->leftContainsExc) ||
            MacroHasRightAt(input, inputLen, rightStart, best->rightAtExc) ||
            MacroHasContains(input, rightStart, rightLen, best->rightContainsExc)) {
            return false;
        }

        bool triggered =
            MacroHasLeftAt(input, inputLen, absIdx, best->leftAtInc) ||
            MacroHasContains(input, leftStart, leftLen, best->leftContainsInc) ||
            MacroHasRightAt(input, inputLen, rightStart, best->rightAtInc) ||
            MacroHasContains(input, rightStart, rightLen, best->rightContainsInc);

        if (best->includeRuleCount == 0 || triggered) {
            ++localReplaceCount;
            matchedTarget = &best->target;
            matchLen = maxKLen;
            return true;
        }
        return false;
    }

    // True when a protection phrase starts strictly inside the candidate
    // derived key at pos..pos+candLen and extends past its end in the input.
    // Lookahead reads the full input, so it crosses Jieba segment boundaries.
    bool IsDerivedGuardBlocked(const char16_t* input, size_t len,
                               size_t pos, size_t candLen) const {
        if (!hasDerivedGuard_) return false;
        for (size_t k = 1; k < candLen; ++k) {
            size_t p = pos + k;
            if (p >= len) break;
            const TrieNode* node = protectRoots_[input[p]];
            while (node) {
                if ((node->segFlags & PROTECT_WORD_BIT) && (p + 1 > pos + candLen)) {
                    return true;
                }
                if (p + 1 >= len) break;
                if ((node->segFlags & PROTECT_PREFIX_BIT) == 0) break;
                node = node->FindChild(input[p + 1]);
                ++p;
            }
        }
        return false;
    }

    std::vector<int32_t> fastTable_;
    std::vector<uint64_t> compactMask1_;
    std::vector<uint64_t> compactMask2_;
    std::unique_ptr<HmmModel> hmm_;
    double jiebaMinWeight_ = -18.0;

    static constexpr char16_t FAST_SKIP_LIMIT = 0x2000;

    // Lightweight per-stage FMM table for exact two-stage conversion inside
    // s2twp_jieba / tw2sp_jieba segments when alignOfficial is ON.
    struct StageTable {
        std::unique_ptr<TrieArena> arena;
        std::vector<TrieNode*> roots;
        std::vector<int32_t> fastChar; // >=0: 1->1 char; -1: consult roots[c]
        uint64_t multiStartBits[1024] = {}; // 8 KB L1-resident bitset for keys len >= 2
        bool hasAnyMulti = false;
        bool populated = false;

        void Clear() {
            arena.reset();
            roots.clear();
            fastChar.clear();
            std::memset(multiStartBits, 0, sizeof(multiStartBits));
            hasAnyMulti = false;
            populated = false;
        }
    };

    bool twoStageJiebaEnabled_ = false;
    uint64_t twoStageFirstBits_[1024] = {};
    uint64_t twoStageSecondBits_[1024] = {};
    uint64_t twoStageForceBits_[1024] = {};
    bool hasTwoStageForce_ = false;
    StageTable stage1_;
    StageTable stage2_;
    StageTable exStage_;

    inline bool SegmentHasTwoStageForce(const char16_t* s, size_t n) const {
        for (size_t k = 0; k < n; ++k) {
            char16_t c = s[k];
            if ((twoStageForceBits_[c >> 6] >> (c & 63)) & 1ULL) return true;
        }
        return false;
    }

    inline bool SegmentMayNeedTwoStage(const char16_t* s, size_t n) const {
        bool seenFirst = false;
        for (size_t k = 0; k < n; ++k) {
            char16_t c = s[k];
            if (seenFirst && ((twoStageSecondBits_[c >> 6] >> (c & 63)) & 1ULL)) {
                return true;
            }
            if ((twoStageFirstBits_[c >> 6] >> (c & 63)) & 1ULL) {
                seenFirst = true;
            }
        }
        return false;
    }

    void ConvertSegmentSinglePass(const char16_t* seg, size_t segLen,
                                  const TrieNode* exactNode,
                                  std::vector<char16_t>& out) const {
        out.clear();
        if (exactNode && exactNode->HasValue() &&
            !((exactNode->segFlags & DERIVED_KEY_BIT) &&
              IsDerivedGuardBlocked(seg, segLen, 0, segLen))) {
            out.insert(out.end(), exactNode->valuePtr, exactNode->valuePtr + exactNode->valueLen);
            return;
        }
        const int32_t* fTbl = fastTable_.data();
        TrieNode* const* roots = rootNodes_.data();
        const uint64_t* m1 = compactMask1_.data();
        const uint64_t* m2 = compactMask2_.data();
        size_t sub = 0;
        while (sub < segLen) {
            char16_t ch = seg[sub];
            int32_t e = fTbl[ch];
            if (e >= 0 && e != FAST_COMPAT_FLAG) {
                out.push_back(static_cast<char16_t>(e));
                ++sub;
                continue;
            }
            if ((e & FAST_TRIE_ONLY_BIT) != 0 && (e & FAST_FULL_COMPLEX_BIT) == 0) {
                if (sub + 1 >= segLen) {
                    out.push_back(static_cast<char16_t>(e));
                    ++sub;
                    break;
                }
                char16_t nc = seg[sub + 1];
                int32_t mIdx = (e >> FAST_MASK_IDX_SHIFT) & FAST_MASK_IDX_MASK;
                if ((m1[mIdx] & (1ULL << (nc & 63))) == 0 ||
                    (m2[mIdx] & (1ULL << ((nc >> 6) & 63))) == 0) {
                    out.push_back(static_cast<char16_t>(e));
                    ++sub;
                    continue;
                }
            }
            TrieNode* fNode = roots[ch];
            size_t mLen = 0;
            const char16_t* mPtr = nullptr;
            size_t mTLen = 0;
            if (fNode) {
                struct JCand { size_t len; const char16_t* ptr; size_t tlen; uint16_t flags; };
                JCand jcands[16];
                size_t jcandCount = 0;
                if (fNode->HasValue()) {
                    mLen = 1; mPtr = fNode->valuePtr; mTLen = fNode->valueLen;
                    jcands[jcandCount++] = { 1, mPtr, mTLen, fNode->segFlags };
                }
                if (fNode->fastMask1 != 0 && sub + 1 < segLen) {
                    TrieNode* cur = fNode;
                    size_t scan = 1;
                    while (sub + scan < segLen) {
                        char16_t nc = seg[sub + scan];
                        if ((cur->fastMask1 & (1ULL << (nc & 63))) == 0 ||
                            (cur->fastMask2 & (1ULL << ((nc >> 6) & 63))) == 0) break;
                        TrieNode* nxtN = cur->FindChild(nc);
                        if (!nxtN) break;
                        cur = nxtN;
                        if (cur->HasValue()) {
                            mLen = scan + 1; mPtr = cur->valuePtr; mTLen = cur->valueLen;
                            if (jcandCount < 16) {
                                jcands[jcandCount++] = { mLen, mPtr, mTLen, cur->segFlags };
                            }
                        }
                        if (cur->fastMask1 == 0) break;
                        ++scan;
                    }
                }
                if (hasDerivedGuard_ && jcandCount > 0 &&
                    (jcands[jcandCount - 1].flags & DERIVED_KEY_BIT) &&
                    jcands[jcandCount - 1].len == mLen &&
                    IsDerivedGuardBlocked(seg, segLen, sub, mLen)) {
                    mPtr = nullptr; mLen = 0; mTLen = 0;
                    for (size_t ci = jcandCount; ci-- > 0;) {
                        const auto& c = jcands[ci];
                        if ((c.flags & DERIVED_KEY_BIT) &&
                            IsDerivedGuardBlocked(seg, segLen, sub, c.len)) continue;
                        mLen = c.len; mPtr = c.ptr; mTLen = c.tlen;
                        break;
                    }
                }
            }
            if (mPtr) {
                out.insert(out.end(), mPtr, mPtr + mTLen);
                sub += mLen;
            } else {
                out.push_back((e >= 0 && e != FAST_COMPAT_FLAG) ? static_cast<char16_t>(e) : ch);
                ++sub;
            }
        }
    }

    void MarkTwoStageRiskJiebaWords() {
        twoStageRiskWords = 0;
        std::u16string wordBuf;
        wordBuf.reserve(32);
        std::vector<char16_t> spBuf;
        spBuf.reserve(64);
        ThreadWorkspace ws;
        char16_t stackTwo[128];

        std::function<void(TrieNode*)> dfs = [&](TrieNode* node) {
            if (!node) return;
            if (node->isJiebaWord && wordBuf.size() >= 2) {
                const size_t wl = wordBuf.size();
                if ((wl >= 3 && SegmentMayNeedTwoStage(wordBuf.data(), wl)) ||
                    (hasTwoStageForce_ && SegmentHasTwoStageForce(wordBuf.data(), wl))) {
                    const char16_t* twoPtr = nullptr;
                    size_t twoLen = 0;
                    ConvertSegmentTwoStage(wordBuf.data(), wl, stackTwo, 128, ws, twoPtr, twoLen);
                    ConvertSegmentSinglePass(wordBuf.data(), wl, node, spBuf);
                    if (twoLen != spBuf.size() ||
                        (twoLen > 0 && std::memcmp(twoPtr, spBuf.data(), twoLen * sizeof(char16_t)) != 0)) {
                        node->segFlags |= TWO_STAGE_RISK_BIT;
                        ++twoStageRiskWords;
                    }
                }
            }
            if (node->mode == 1) {
                wordBuf.push_back(node->singleKey);
                dfs(node->singleNode);
                wordBuf.pop_back();
            } else if (node->mode == 2) {
                for (uint32_t k = 0; k < node->count; ++k) {
                    wordBuf.push_back(node->ptr[k].key);
                    dfs(node->ptr[k].node);
                    wordBuf.pop_back();
                }
            } else if (node->mode == 3) {
                for (uint32_t k = 0; k < node->HashCap(); ++k) {
                    if (!node->ptr[k].node) continue;
                    wordBuf.push_back(node->ptr[k].key);
                    dfs(node->ptr[k].node);
                    wordBuf.pop_back();
                }
            }
        };

        for (uint32_t c = 0; c < 65536; ++c) {
            TrieNode* r = rootNodes_[c];
            if (!r) continue;
            wordBuf.clear();
            wordBuf.push_back(static_cast<char16_t>(c));
            dfs(r);
        }
    }

    static void BuildStageTable(const std::unordered_map<std::u16string, std::u16string>& dict,
                                StageTable& tbl) {
        tbl.Clear();
        tbl.arena.reset(new TrieArena());
        tbl.roots.assign(65536, nullptr);
        tbl.fastChar.resize(65536);
        for (int32_t c = 0; c < 65536; ++c) tbl.fastChar[c] = c;

        for (const auto& kv : dict) {
            const std::u16string& k = kv.first;
            const std::u16string& v = kv.second;
            if (k.empty()) continue;
            if (k.size() == 1) {
                char16_t ch = k[0];
                if (v.size() == 1) {
                    tbl.fastChar[ch] = static_cast<int32_t>(v[0]);
                } else {
                    tbl.fastChar[ch] = -1;
                    TrieNode* node = tbl.roots[ch];
                    if (!node) {
                        node = tbl.arena->AllocNode();
                        tbl.roots[ch] = node;
                    }
                    node->valuePtr = tbl.arena->StoreString(v);
                    node->valueLen = static_cast<uint16_t>(std::min<size_t>(v.size(), 65535u));
                }
            } else {
                char16_t fc = k[0];
                tbl.multiStartBits[fc >> 6] |= (1ULL << (fc & 63));
                tbl.hasAnyMulti = true;
                TrieNode* node = tbl.roots[fc];
                if (!node) {
                    node = tbl.arena->AllocNode();
                    tbl.roots[fc] = node;
                }
                for (size_t i = 1; i < k.size(); ++i) {
                    node = tbl.arena->GetOrAddChild(node, k[i]);
                }
                node->valuePtr = tbl.arena->StoreString(v);
                node->valueLen = static_cast<uint16_t>(std::min<size_t>(v.size(), 65535u));
            }
        }
        tbl.populated = true;
    }

    static void ApplyStageTable(const StageTable& tbl,
                                const char16_t* in, size_t inLen,
                                char16_t* stackOut, size_t stackCap,
                                std::vector<char16_t>& heapOut,
                                const char16_t*& outPtr, size_t& outLen) {
        if (inLen == 0) {
            outPtr = in;
            outLen = 0;
            return;
        }
        bool anyMulti = false;
        if (tbl.hasAnyMulti) {
            for (size_t i = 0; i < inLen; ++i) {
                char16_t c = in[i];
                if (((tbl.multiStartBits[c >> 6] >> (c & 63)) & 1ULL) != 0) {
                    anyMulti = true;
                    break;
                }
            }
        }

        bool useHeap = (inLen > stackCap);
        size_t sLen = 0;
        if (useHeap) {
            heapOut.clear();
            heapOut.reserve(inLen + 16);
        }
        auto emitChar = [&](char16_t ch) {
            if (!useHeap) {
                if (sLen < stackCap) { stackOut[sLen++] = ch; return; }
                useHeap = true;
                heapOut.assign(stackOut, stackOut + sLen);
            }
            heapOut.push_back(ch);
        };
        auto emitSpan = [&](const char16_t* p, size_t n) {
            if (n == 0) return;
            if (!useHeap) {
                if (sLen + n <= stackCap) {
                    std::memcpy(stackOut + sLen, p, n * sizeof(char16_t));
                    sLen += n;
                    return;
                }
                useHeap = true;
                heapOut.assign(stackOut, stackOut + sLen);
            }
            heapOut.insert(heapOut.end(), p, p + n);
        };

        const int32_t* fChar = tbl.fastChar.data();
        if (!anyMulti) {
            const TrieNode* const* roots = tbl.roots.data();
            for (size_t i = 0; i < inLen; ++i) {
                char16_t ch = in[i];
                int32_t e = fChar[ch];
                if (e >= 0) {
                    emitChar(static_cast<char16_t>(e));
                } else {
                    const TrieNode* rn = roots[ch];
                    if (rn && rn->HasValue()) emitSpan(rn->valuePtr, rn->valueLen);
                    else emitChar(ch);
                }
            }
        } else {
            const TrieNode* const* roots = tbl.roots.data();
            size_t i = 0;
            while (i < inLen) {
                char16_t ch = in[i];
                if (((tbl.multiStartBits[ch >> 6] >> (ch & 63)) & 1ULL) == 0) {
                    int32_t e = fChar[ch];
                    if (e >= 0) {
                        emitChar(static_cast<char16_t>(e));
                    } else {
                        const TrieNode* rn = roots[ch];
                        if (rn && rn->HasValue()) emitSpan(rn->valuePtr, rn->valueLen);
                        else emitChar(ch);
                    }
                    ++i;
                    continue;
                }
                const TrieNode* node = roots[ch];
                size_t mLen = 0;
                const char16_t* mPtr = nullptr;
                size_t mTLen = 0;
                if (node) {
                    if (node->HasValue()) { mLen = 1; mPtr = node->valuePtr; mTLen = node->valueLen; }
                    if (node->fastMask1 != 0 && i + 1 < inLen) {
                        const TrieNode* curr = node;
                        size_t j = i + 1;
                        while (j < inLen && curr->fastMask1 != 0) {
                            char16_t nc = in[j];
                            if ((curr->fastMask1 & (1ULL << (nc & 63))) == 0 ||
                                (curr->fastMask2 & (1ULL << ((nc >> 6) & 63))) == 0) break;
                            const TrieNode* nxt = curr->FindChild(nc);
                            if (!nxt) break;
                            curr = nxt;
                            if (curr->HasValue()) {
                                mLen = j + 1 - i;
                                mPtr = curr->valuePtr;
                                mTLen = curr->valueLen;
                            }
                            ++j;
                        }
                    }
                }
                if (mPtr) {
                    emitSpan(mPtr, mTLen);
                    i += mLen;
                } else {
                    int32_t e = fChar[ch];
                    if (e >= 0) emitChar(static_cast<char16_t>(e));
                    else emitChar(ch);
                    ++i;
                }
            }
        }
        if (useHeap) {
            outPtr = heapOut.data();
            outLen = heapOut.size();
        } else {
            outPtr = stackOut;
            outLen = sLen;
        }
    }

    struct ThreadWorkspace {
        std::vector<char16_t> sb;
        std::vector<char16_t> fbSb;
        std::vector<char16_t> compatBuf;
        std::vector<char16_t> tsMidBuf;
        std::vector<char16_t> tsOutBuf;
        std::vector<char16_t> tsGapBuf;
        std::vector<double> routeScore;
        std::vector<uint16_t> routeLen;
        std::vector<TrieNode*> routeNode;
        std::vector<int> bpBuf;
        std::vector<int> spBuf;
        std::vector<size_t> obsOffBuf;   // rune offsets (UTF-16 units) in HMM run
        std::vector<char16_t> obsCharBuf; // BMP char per rune; 0 = astral (missing emit)

        void EnsureJieba(size_t n) {
            if (routeScore.size() < n + 1) {
                size_t sz = n + 4096;
                routeScore.resize(sz);
                routeLen.resize(sz);
                routeNode.resize(sz);
            }
        }
        void EnsureViterbi(size_t obsLen) {
            if (bpBuf.size() < obsLen * 4) {
                size_t sz = obsLen + 512;
                bpBuf.resize(sz * 4);
                spBuf.resize(sz);
                obsOffBuf.resize(sz + 1);
                obsCharBuf.resize(sz);
            }
        }
    };

    void ConvertSegmentTwoStage(const char16_t* seg, size_t segLen,
                                char16_t* stackOut, size_t stackCap,
                                ThreadWorkspace& ws,
                                const char16_t*& outPtr, size_t& outLen) const {
        char16_t stackMid[128];
        if (exStage_.populated) {
            bool anyEx = false;
            const int32_t* exFast = exStage_.fastChar.data();
            for (size_t i = 0; i < segLen; ++i) {
                char16_t c = seg[i];
                if (exFast[c] != static_cast<int32_t>(c) ||
                    (exStage_.hasAnyMulti && (((exStage_.multiStartBits[c >> 6] >> (c & 63)) & 1ULL) != 0))) {
                    anyEx = true;
                    break;
                }
            }
            if (anyEx) {
                ws.tsGapBuf.clear();
                ws.tsGapBuf.reserve(segLen + 16);
                const TrieNode* const* exRoots = exStage_.roots.data();
                auto flushGap = [&](size_t gStart, size_t gEnd) {
                    if (gEnd <= gStart) return;
                    const char16_t* mp = nullptr;
                    size_t ml = 0;
                    ApplyStageTable(stage1_, seg + gStart, gEnd - gStart,
                                    stackMid, 128, ws.tsMidBuf, mp, ml);
                    const char16_t* op = nullptr;
                    size_t ol = 0;
                    ApplyStageTable(stage2_, mp, ml,
                                    stackOut, stackCap, ws.tsOutBuf, op, ol);
                    ws.tsGapBuf.insert(ws.tsGapBuf.end(), op, op + ol);
                };
                size_t i = 0, gapStart = 0;
                while (i < segLen) {
                    char16_t ch = seg[i];
                    size_t mLen = 0;
                    const char16_t* mPtr = nullptr;
                    size_t mTLen = 0;
                    char16_t singleVal = 0;
                    bool hasSingle = false;
                    if (exStage_.hasAnyMulti && (((exStage_.multiStartBits[ch >> 6] >> (ch & 63)) & 1ULL) != 0)) {
                        const TrieNode* node = exRoots[ch];
                        if (node) {
                            if (node->HasValue()) { mLen = 1; mPtr = node->valuePtr; mTLen = node->valueLen; }
                            if (node->fastMask1 != 0 && i + 1 < segLen) {
                                const TrieNode* curr = node;
                                size_t j = i + 1;
                                while (j < segLen && curr->fastMask1 != 0) {
                                    char16_t nc = seg[j];
                                    if ((curr->fastMask1 & (1ULL << (nc & 63))) == 0 ||
                                        (curr->fastMask2 & (1ULL << ((nc >> 6) & 63))) == 0) break;
                                    const TrieNode* nxt = curr->FindChild(nc);
                                    if (!nxt) break;
                                    curr = nxt;
                                    if (curr->HasValue()) {
                                        mLen = j + 1 - i;
                                        mPtr = curr->valuePtr;
                                        mTLen = curr->valueLen;
                                    }
                                    ++j;
                                }
                            }
                        }
                    }
                    if (!mPtr) {
                        int32_t e = exFast[ch];
                        if (e >= 0 && e != static_cast<int32_t>(ch)) {
                            singleVal = static_cast<char16_t>(e);
                            hasSingle = true;
                        } else if (e < 0) {
                            const TrieNode* rn = exRoots[ch];
                            if (rn && rn->HasValue()) { mLen = 1; mPtr = rn->valuePtr; mTLen = rn->valueLen; }
                        }
                    }
                    if (mPtr) {
                        flushGap(gapStart, i);
                        ws.tsGapBuf.insert(ws.tsGapBuf.end(), mPtr, mPtr + mTLen);
                        i += mLen;
                        gapStart = i;
                    } else if (hasSingle) {
                        flushGap(gapStart, i);
                        ws.tsGapBuf.push_back(singleVal);
                        ++i;
                        gapStart = i;
                    } else {
                        ++i;
                    }
                }
                flushGap(gapStart, segLen);
                outPtr = ws.tsGapBuf.data();
                outLen = ws.tsGapBuf.size();
                return;
            }
        }
        const char16_t* midPtr = nullptr;
        size_t midLen = 0;
        ApplyStageTable(stage1_, seg, segLen, stackMid, 128, ws.tsMidBuf, midPtr, midLen);
        ApplyStageTable(stage2_, midPtr, midLen, stackOut, stackCap, ws.tsOutBuf, outPtr, outLen);
    }

    // ------------------- Dictionary Parsing -------------------
    void ParseCompatOverride(const std::u16string& data) {
        size_t pos = 0, len = data.size();
        while (pos < len) {
            size_t nl = data.find(u'\n', pos);
            if (nl == std::u16string::npos) nl = len;
            size_t ce = nl;
            if (ce > pos && data[ce - 1] == u'\r') --ce;
            if (ce > pos && data[pos] != u'#') {
                size_t tab = data.find(u'\t', pos);
                if (tab != std::u16string::npos && tab < ce) {
                    auto readCp = [&](size_t s, size_t e, uint32_t& cp) -> bool {
                        if (s >= e) return false;
                        cp = data[s];
                        if (cp >= 0xD800 && cp <= 0xDBFF && s + 1 < e) {
                            uint32_t lo = data[s + 1];
                            if (lo >= 0xDC00 && lo <= 0xDFFF) {
                                cp = 0x10000 + (((cp - 0xD800) << 10) | (lo - 0xDC00));
                            }
                        }
                        return true;
                    };
                    uint32_t src = 0, dst = 0;
                    size_t vs = tab + 1;
                    size_t ve = data.find(u' ', vs);
                    if (ve == std::u16string::npos || ve > ce) ve = ce;
                    if (readCp(pos, tab, src) && readCp(vs, ve, dst)) {
                        if (src < 65536) {
                            compatBmp_[src] = dst;
                        } else if (src >= 0x2F800 && src < 0x2F800 + compatP2_.size()) {
                            compatP2_[src - 0x2F800] = dst;
                            hasCompatP2_ = true;
                        }
                    }
                }
            }
            pos = (nl < len) ? (nl + 1) : len;
        }
    }

    static void ParseSimpleDict(const std::u16string& data, bool /*tofu*/,
                                std::unordered_map<std::u16string, std::u16string>& out) {
        ParseBaseDict(data, false, out);
    }

    static void ParseBaseDict(const std::u16string& data, bool handleTofuRisk,
                              std::unordered_map<std::u16string, std::u16string>& out) {
        bool lastWasTofu = false;
        size_t pos = 0, len = data.size();
        while (pos < len) {
            size_t nl = data.find(u'\n', pos);
            if (nl == std::u16string::npos) nl = len;
            size_t ce = nl;
            if (ce > pos && data[ce - 1] == u'\r') --ce;

            size_t a = pos;
            while (a < ce && (data[a] == u' ' || data[a] == u'\t')) ++a;
            if (a < ce && data[a] == u'#') {
                lastWasTofu = (ce - a >= 13 &&
                               std::memcmp(data.data() + a, u"# @tofu-risk:", 13 * sizeof(char16_t)) == 0);
                pos = (nl < len) ? (nl + 1) : len;
                continue;
            }
            size_t tab = data.find(u'\t', pos);
            if (tab != std::u16string::npos && tab < ce) {
                std::u16string key = TrimUtf16(data.substr(pos, tab - pos));
                if (!key.empty()) {
                    size_t vs = tab + 1;
                    std::u16string chosen;
                    size_t p = vs;
                    while (p < ce) {
                        while (p < ce && data[p] == u' ') ++p;
                        if (p >= ce) break;
                        size_t ws = p;
                        while (p < ce && data[p] != u' ') ++p;
                        std::u16string tok = TrimUtf16(data.substr(ws, p - ws));
                        if (tok.empty()) continue;
                        if (handleTofuRisk && lastWasTofu && tok == key) {
                            continue; // skip self-mapping tofu candidate, pick next
                        }
                        chosen = std::move(tok);
                        break;
                    }
                    if (!chosen.empty() && out.find(key) == out.end()) {
                        out.emplace(std::move(key), std::move(chosen));
                    }
                }
            }
            lastWasTofu = false;
            pos = (nl < len) ? (nl + 1) : len;
        }
    }

    static void ParseCharMap1to1(const std::u16string& data, bool reverse,
                                 std::unordered_map<char16_t, char16_t>& out) {
        size_t pos = 0, len = data.size();
        while (pos < len) {
            size_t nl = data.find(u'\n', pos);
            if (nl == std::u16string::npos) nl = len;
            size_t ce = nl;
            if (ce > pos && data[ce - 1] == u'\r') --ce;
            if (ce > pos && data[pos] != u'#') {
                size_t tab = data.find(u'\t', pos);
                if (tab != std::u16string::npos && tab < ce) {
                    std::u16string key = TrimUtf16(data.substr(pos, tab - pos));
                    size_t vs = tab + 1;
                    size_t ve = data.find(u' ', vs);
                    if (ve == std::u16string::npos || ve > ce) ve = ce;
                    std::u16string val = TrimUtf16(data.substr(vs, ve - vs));
                    if (key.size() == 1 && val.size() == 1) {
                        char16_t k = reverse ? val[0] : key[0];
                        char16_t v = reverse ? key[0] : val[0];
                        if (out.find(k) == out.end()) out.emplace(k, v);
                    }
                }
            }
            pos = (nl < len) ? (nl + 1) : len;
        }
    }

    void AddOpenccWord(const std::u16string& key, const std::u16string& val) {
        if (key.empty()) return;
        char16_t fc = key[0];
        TrieNode* node = rootNodes_[fc];
        if (!node) {
            node = mainArena_->AllocNode();
            rootNodes_[fc] = node;
        }
        for (size_t i = 1; i < key.size(); ++i) {
            node = mainArena_->GetOrAddChild(node, key[i]);
        }
        node->valuePtr = mainArena_->StoreString(val);
        node->valueLen = static_cast<uint16_t>(std::min<size_t>(val.size(), 65535u));
    }

    void BuildFlatTables() {
        fastTable_.assign(65536, 0);
        compactMask1_.clear();
        compactMask2_.clear();
        compactMask1_.reserve(2048);
        compactMask2_.reserve(2048);
        compactMask1_.push_back(0ULL);
        compactMask2_.push_back(0ULL);

        for (int c = 0; c < 65536; ++c) {
            bool isCompat = (compatBmp_[c] != 0u) || (hasCompatP2_ && c >= 0xD87E && c <= 0xD87E);
            if (isCompat) {
                fastTable_[c] = FAST_COMPAT_FLAG;
                continue;
            }
            if ((macroCtxEnabled_ && !hasPhraseLogicStart_.empty() && hasPhraseLogicStart_[c]) ||
                (macroCtxLogicEnabled_ && !hasContextLogic_.empty() && hasContextLogic_[c])) {
                fastTable_[c] = FAST_COMPLEX_FLAG;
                continue;
            }
            if (c < FAST_SKIP_LIMIT && !rootNodes_[c]) {
                fastTable_[c] = c;
                continue;
            }
            TrieNode* rn = rootNodes_[c];
            if (!rn) {
                fastTable_[c] = c;
            } else if (rn->HasChildren()) {
                if ((!rn->HasValue() || rn->valueLen == 1) &&
                    static_cast<int>(compactMask1_.size()) <= FAST_MASK_IDX_MASK) {
                    int32_t mIdx = static_cast<int32_t>(compactMask1_.size());
                    compactMask1_.push_back(rn->fastMask1);
                    compactMask2_.push_back(rn->fastMask2);
                    int32_t fb;
                    if (!rn->HasValue()) {
                        fb = c;
                    } else {
                        char16_t tgt = rn->valuePtr[0];
                        fb = (tgt == static_cast<char16_t>(c)) ? c : (FAST_CHANGED_BIT | static_cast<int32_t>(tgt));
                    }
                    fastTable_[c] = FAST_TRIE_ONLY_BIT | (mIdx << FAST_MASK_IDX_SHIFT) | fb;
                } else {
                    fastTable_[c] = FAST_COMPLEX_FLAG;
                }
            } else if (!rn->HasValue()) {
                fastTable_[c] = c;
            } else if (rn->valueLen != 1) {
                fastTable_[c] = FAST_COMPLEX_FLAG;
            } else {
                char16_t tgt = rn->valuePtr[0];
                fastTable_[c] = (tgt == static_cast<char16_t>(c)) ? c : (FAST_CHANGED_BIT | static_cast<int32_t>(tgt));
            }
        }
    }

    // ------------------- Official Standard cppjieba Loader -------------------
    void LoadOfficialJieba(const std::u16string& rawJieba,
                           const std::u16string& rawUserDict,
                           const std::u16string& rawHmm) {
        struct WordSpan {
            size_t off;
            size_t len;
            double freq;
        };
        std::vector<WordSpan> baseWords;
        baseWords.reserve(350000);
        double freqSum = 0.0;

        const char16_t* rawPtr = rawJieba.data();
        const size_t len = rawJieba.size();
        size_t pos = 0;
        while (pos < len) {
            size_t nl = rawJieba.find(u'\n', pos);
            if (nl == std::u16string::npos) nl = len;
            size_t ce = nl;
            if (ce > pos && rawPtr[ce - 1] == u'\r') --ce;
            if (ce > pos && rawPtr[pos] != u'#') {
                size_t sp1 = pos;
                while (sp1 < ce && rawPtr[sp1] != u' ') ++sp1;
                if (sp1 > pos && sp1 < ce) {
                    size_t fs = sp1 + 1;
                    while (fs < ce && rawPtr[fs] == u' ') ++fs;
                    size_t sp2 = fs;
                    while (sp2 < ce && rawPtr[sp2] != u' ') ++sp2;
                    double freq = 0.0;
                    if (ParseAsciiDouble(rawPtr + fs, sp2 - fs, freq) && freq > 0.0) {
                        baseWords.push_back({ pos, sp1 - pos, freq });
                        freqSum += freq;
                    }
                }
            }
            pos = (nl < len) ? (nl + 1) : len;
        }

        if (baseWords.empty() || freqSum <= 0.0) {
            effectiveJieba = false;
            return;
        }

        // Jieba dictionary is loaded in full, exactly as official OpenCC.

        // Lazy log(k) cache for common integer frequencies 1..8192
        constexpr size_t kLogCacheSize = 8193;
        std::vector<double> logIntCache(kLogCacheSize, 0.0);
        const double logFreqSum = cfg_.macroLogic ? std::log(34732707.0) : std::log(freqSum);

        // Exact official cppjieba weights accumulated across ALL words: log(freq) - log(freqSum)
        std::vector<double> weights;
        weights.reserve(baseWords.size());
        for (const auto& bw : baseWords) {
            double logF;
            if (bw.freq >= 1.0 && bw.freq < static_cast<double>(kLogCacheSize)) {
                size_t k = static_cast<size_t>(bw.freq);
                if (bw.freq == static_cast<double>(k)) {
                    double cached = logIntCache[k];
                    if (cached == 0.0 && k > 1) {
                        cached = std::log(static_cast<double>(k));
                        logIntCache[k] = cached;
                    }
                    logF = cached;
                } else {
                    logF = std::log(bw.freq);
                }
            } else {
                logF = std::log(bw.freq);
            }
            double w = logF - logFreqSum;
            weights.push_back(w);

            AddJiebaWord(rawPtr + bw.off, bw.len, w);
        }
        std::sort(weights.begin(), weights.end());
        jiebaMinWeight_ = weights.front();
        double medianWeight = weights[weights.size() / 2];

        // Load optional user.dict.utf8 ( unspecified freq -> medianWeight)
        if (!rawUserDict.empty()) {
            size_t up = 0, ul = rawUserDict.size();
            while (up < ul) {
                size_t nl = rawUserDict.find(u'\n', up);
                if (nl == std::u16string::npos) nl = ul;
                size_t ce = nl;
                if (ce > up && rawUserDict[ce - 1] == u'\r') --ce;
                std::u16string line = TrimUtf16(rawUserDict.substr(up, ce - up));
                up = (nl < ul) ? (nl + 1) : ul;
                if (line.empty() || line[0] == u'#') continue;

                size_t sp1 = line.find(u' ');
                std::u16string word = (sp1 == std::u16string::npos) ? line : line.substr(0, sp1);
                if (word.empty()) continue;

                double w = medianWeight;
                if (sp1 != std::u16string::npos) {
                    size_t fs = sp1 + 1;
                    while (fs < line.size() && line[fs] == u' ') ++fs;
                    size_t sp2 = line.find(u' ', fs);
                    if (sp2 == std::u16string::npos) sp2 = line.size();
                    double freq = 0.0;
                    if (ParseAsciiDouble(line.data() + fs, sp2 - fs, freq) && freq > 0.0) {
                        w = std::log(freq) - logFreqSum;
                    }
                }
                AddJiebaWord(word.data(), word.size(), w);
            }
        }

        hmm_ = ParseHmmModel(rawHmm);
        if (!cfg_.macroLogic) {
            PrecomputeJiebaFallbacks(rawPtr, baseWords);
        }
    }

    template <typename WordSpanVec>
    void PrecomputeJiebaFallbacks(const char16_t* rawPtr, const WordSpanVec& baseWords) {
        const int32_t* fTbl = fastTable_.data();
        const uint64_t* m1 = compactMask1_.data();
        const uint64_t* m2 = compactMask2_.data();
        TrieNode* const* roots = rootNodes_.data();
        const bool checkSeg = hasCrossCheck_ || hasDerivedGuard_;
        std::u16string buf;
        buf.reserve(32);

        for (const auto& bw : baseWords) {
            if (bw.len < 2) continue;
            const char16_t* w = rawPtr + bw.off;
            TrieNode* node = roots[w[0]];
            for (size_t k = 1; k < bw.len && node; ++k) {
                node = node->FindChild(w[k]);
            }
            if (!node || !node->isJiebaWord || node->HasValue()) continue;
            if (node->segFlags & (DERIVED_KEY_BIT | TWO_STAGE_RISK_BIT | JIEBA_RES_READY_BIT)) continue;
            if (twoStageJiebaEnabled_ &&
                ((bw.len >= 3 && SegmentMayNeedTwoStage(w, bw.len)) ||
                 (hasTwoStageForce_ && SegmentHasTwoStageForce(w, bw.len)))) continue;

            // Check if any internal FMM candidate requires runtime cross-check/derived-guard
            buf.clear();
            uint32_t replCount = 0;
            bool unsafe = false;
            size_t sub = 0;
            while (sub < bw.len) {
                char16_t ch = w[sub];
                int32_t e = fTbl[ch];
                if (e >= 0 && e != FAST_COMPAT_FLAG) {
                    char16_t outCh = static_cast<char16_t>(e);
                    replCount += static_cast<uint32_t>((e >> 16) & 1);
                    buf.push_back(outCh);
                    ++sub;
                    continue;
                }
                if ((e & FAST_TRIE_ONLY_BIT) != 0 && (e & FAST_FULL_COMPLEX_BIT) == 0) {
                    if (sub + 1 >= bw.len) {
                        char16_t outCh = static_cast<char16_t>(e);
                        replCount += static_cast<uint32_t>((e >> 16) & 1);
                        buf.push_back(outCh);
                        ++sub;
                        break;
                    }
                    char16_t nc = w[sub + 1];
                    int32_t mIdx = (e >> FAST_MASK_IDX_SHIFT) & FAST_MASK_IDX_MASK;
                    if ((m1[mIdx] & (1ULL << (nc & 63))) == 0 ||
                        (m2[mIdx] & (1ULL << ((nc >> 6) & 63))) == 0) {
                        char16_t outCh = static_cast<char16_t>(e);
                        replCount += static_cast<uint32_t>((e >> 16) & 1);
                        buf.push_back(outCh);
                        ++sub;
                        continue;
                    }
                }
                TrieNode* fNode = roots[ch];
                size_t mLen = 0;
                const char16_t* mPtr = nullptr;
                size_t mTLen = 0;
                uint16_t mFlags = 0;
                if (fNode) {
                    if (fNode->HasValue()) {
                        mLen = 1; mPtr = fNode->valuePtr; mTLen = fNode->valueLen; mFlags = fNode->segFlags;
                    }
                    if (fNode->fastMask1 != 0 && sub + 1 < bw.len) {
                        TrieNode* curr = fNode;
                        for (size_t j = sub + 1; j < bw.len; ++j) {
                            char16_t nc = w[j];
                            if ((curr->fastMask1 & (1ULL << (nc & 63))) == 0 ||
                                (curr->fastMask2 & (1ULL << ((nc >> 6) & 63))) == 0) break;
                            TrieNode* nxt = curr->FindChild(nc);
                            if (!nxt) break;
                            curr = nxt;
                            if (curr->HasValue()) {
                                mLen = (j - sub) + 1;
                                mPtr = curr->valuePtr;
                                mTLen = curr->valueLen;
                                mFlags = curr->segFlags;
                            }
                            if (curr->fastMask1 == 0) break;
                        }
                    }
                }
                if (checkSeg && mPtr && (mFlags & (CROSS_CHECK_BIT | DERIVED_KEY_BIT))) {
                    unsafe = true;
                    break;
                }
                if (mPtr) {
                    if (mTLen != mLen || std::memcmp(mPtr, w + sub, mLen * sizeof(char16_t)) != 0) ++replCount;
                    buf.append(mPtr, mTLen);
                    sub += mLen;
                } else {
                    buf.push_back(ch);
                    ++sub;
                }
            }
            if (!unsafe) {
                if (replCount > 0) {
                    if (resolvedTable_.empty()) resolvedTable_.emplace_back(); // sentinel index 0
                    node->resolvedIdx = static_cast<uint32_t>(resolvedTable_.size());
                    resolvedTable_.push_back({ mainArena_->StoreString(buf), static_cast<uint32_t>(buf.size()), replCount });
                    node->segFlags |= (JIEBA_RES_READY_BIT | JIEBA_RES_CHANGED_BIT);
                } else {
                    node->resolvedIdx = 0;
                    node->segFlags |= JIEBA_RES_READY_BIT;
                }
            }
        }
    }

    void AddJiebaWord(const char16_t* data, size_t wLen, double logFreq) {
        if (!data || wLen == 0) return;
        char16_t fc = data[0];
        if (wLen >= 2) {
            for (size_t i = 0; i < wLen; ++i) {
                if (data[i] < 128) {
                    jiebaMultiAsciiMask_[data[i] >> 6] |= (1ULL << (data[i] & 63));
                }
            }
        }
        TrieNode* node = rootNodes_[fc];
        if (!node) {
            node = mainArena_->AllocNode();
            rootNodes_[fc] = node;
        }
        for (size_t i = 1; i < wLen; ++i) {
            node = mainArena_->GetOrAddChild(node, data[i]);
        }
        node->logFreq = logFreq;
        node->isJiebaWord = true;
    }

    static std::unique_ptr<HmmModel> ParseHmmModel(const std::u16string& data) {
        if (data.empty()) return nullptr;
        std::unique_ptr<HmmModel> hmm(new HmmModel());
        std::vector<std::pair<size_t, size_t>> lines;
        lines.reserve(64);
        size_t pos = 0, len = data.size();
        while (pos <= len) {
            size_t nl = data.find(u'\n', pos);
            size_t end = (nl == std::u16string::npos) ? len : nl;
            size_t ce = end;
            if (ce > pos && data[ce - 1] == u'\r') --ce;
            lines.emplace_back(pos, ce);
            if (nl == std::u16string::npos) break;
            pos = nl + 1;
        }
        static const int fileStateToInternal[4] = { 0, 2, 1, 3 }; // B,E,M,S -> B=0,M=1,E=2,S=3
        size_t li = 0;
        auto nextNonEmpty = [&]() -> bool {
            while (li < lines.size()) {
                size_t a = lines[li].first, b = lines[li].second;
                while (a < b && IsWs(data[a])) ++a;
                if (a < b && data[a] != u'#') return true;
                ++li;
            }
            return false;
        };
        // prob_start
        if (nextNonEmpty()) {
            size_t a = lines[li].first, b = lines[li].second;
            int col = 0;
            size_t p = a;
            while (p < b && col < 4) {
                while (p < b && data[p] == u' ') ++p;
                size_t ws = p;
                while (p < b && data[p] != u' ') ++p;
                double v = 0.0;
                if (ParseAsciiDouble(data.data() + ws, p - ws, v)) {
                    hmm->startP[fileStateToInternal[col]] = v;
                }
                ++col;
            }
            ++li;
        }
        // prob_trans (4 rows)
        for (int r = 0; r < 4 && nextNonEmpty(); ++r) {
            int fromS = fileStateToInternal[r];
            size_t a = lines[li].first, b = lines[li].second;
            int col = 0;
            size_t p = a;
            while (p < b && col < 4) {
                while (p < b && data[p] == u' ') ++p;
                size_t ws = p;
                while (p < b && data[p] != u' ') ++p;
                double v = 0.0;
                if (ParseAsciiDouble(data.data() + ws, p - ws, v)) {
                    hmm->transP[fromS * 4 + fileStateToInternal[col]] = v;
                }
                ++col;
            }
            ++li;
        }
        // prob_emit (4 rows: B, E, M, S)
        for (int r = 0; r < 4 && nextNonEmpty(); ++r) {
            int st = fileStateToInternal[r];
            size_t a = lines[li].first, b = lines[li].second;
            size_t p = a;
            while (p < b) {
                size_t comma = data.find(u',', p);
                size_t segEnd = (comma == std::u16string::npos || comma > b) ? b : comma;
                size_t colon = data.find(u':', p);
                if (colon != std::u16string::npos && colon > p && colon < segEnd) {
                    char16_t ch = data[p];
                    double v = 0.0;
                    if (ParseAsciiDouble(data.data() + colon + 1, segEnd - colon - 1, v)) {
                        hmm->emitP[st][ch] = v;
                    }
                }
                if (comma == std::u16string::npos || comma >= b) break;
                p = comma + 1;
            }
            ++li;
        }
        return hmm;
    }

    // ------------------- Compat Normalization Helper -------------------
    bool NormalizeCompatChunk(const char16_t* src, size_t len, std::vector<char16_t>& outBuf, int64_t& compatReplaces) const {
        bool any = false;
        compatReplaces = 0;
        for (size_t i = 0; i < len; ++i) {
            char16_t c = src[i];
            if (compatBmp_[c] != 0u) { any = true; break; }
            if (hasCompatP2_ && c == 0xD87E && i + 1 < len) {
                char16_t lo = src[i + 1];
                if (lo >= 0xDC00 && lo <= 0xDFFF) {
                    uint32_t cp = 0x10000 + (((static_cast<uint32_t>(c) - 0xD800) << 10) | (lo - 0xDC00));
                    if (cp >= 0x2F800 && cp < 0x2F800 + compatP2_.size() && compatP2_[cp - 0x2F800] != 0u) {
                        any = true;
                        break;
                    }
                }
            }
        }
        if (!any) return false;

        outBuf.clear();
        outBuf.reserve(len);
        for (size_t i = 0; i < len; ++i) {
            char16_t c = src[i];
            if (compatBmp_[c] != 0u) {
                AppendCodePointU16(outBuf, compatBmp_[c]);
                ++compatReplaces;
                continue;
            }
            if (hasCompatP2_ && c == 0xD87E && i + 1 < len) {
                char16_t lo = src[i + 1];
                if (lo >= 0xDC00 && lo <= 0xDFFF) {
                    uint32_t cp = 0x10000 + (((static_cast<uint32_t>(c) - 0xD800) << 10) | (lo - 0xDC00));
                    if (cp >= 0x2F800 && cp < 0x2F800 + compatP2_.size() && compatP2_[cp - 0x2F800] != 0u) {
                        AppendCodePointU16(outBuf, compatP2_[cp - 0x2F800]);
                        ++compatReplaces;
                        ++i;
                        continue;
                    }
                }
            }
            outBuf.push_back(c);
        }
        return true;
    }

    // ------------------- Stage 1 Fast FMM Chunk Conversion -------------------
    void ConvertChunkFMM(const char16_t* inputBuf, size_t totalLen, size_t startOffset, size_t rawLen,
                         char16_t* chunkOut, ThreadWorkspace& ws,
                         int64_t& localReplaceCount, bool& useOverflow) const {
        const char16_t* localInput = inputBuf + startOffset;
        const char16_t* ctxBuf = inputBuf;
        size_t ctxLen = totalLen;
        size_t ctxBase = startOffset;
        size_t len = rawLen;
        localReplaceCount = 0;
        useOverflow = false;
        bool compatChecked = false;
        ws.sb.clear();

        const int32_t* fTbl = fastTable_.data();
        const uint64_t* m1 = compactMask1_.data();
        const uint64_t* m2 = compactMask2_.data();
        TrieNode* const* roots = rootNodes_.data();

        auto appendSb = [&](const char16_t* p, size_t n) {
            if (n > 0) ws.sb.insert(ws.sb.end(), p, p + n);
        };

    restart_fmm:
        size_t i = 0;
        while (i < len) {
            char16_t fc = localInput[i];
            int32_t entry = fTbl[fc];

            // L2 Fast Path: pure 1-char passthrough or 1->1 replace (zero Trie dereference!)
            if (entry >= 0 && entry != FAST_COMPAT_FLAG) {
                char16_t outCh = static_cast<char16_t>(entry);
                localReplaceCount += (entry >> 16) & 1;
                if (useOverflow) ws.sb.push_back(outCh);
                else chunkOut[i] = outCh;
                ++i;
                continue;
            }

            // Compat normalization triggered only when a real compat codepoint is encountered
            if (!compatChecked && entry == FAST_COMPAT_FLAG) {
                compatChecked = true;
                int64_t compatCnt = 0;
                if (NormalizeCompatChunk(inputBuf + startOffset, rawLen, ws.compatBuf, compatCnt)) {
                    localInput = ws.compatBuf.data();
                    ctxBuf = ws.compatBuf.data();
                    ctxLen = ws.compatBuf.size();
                    ctxBase = 0;
                    len = ws.compatBuf.size();
                    localReplaceCount = compatCnt;
                    useOverflow = (len != rawLen);
                    ws.sb.clear();
                    goto restart_fmm;
                }
                // False positive (e.g., non-compat 0xD87E surrogate) -> fall through normally
            }

            // L1 Lookahead Mask Path: skip Trie if next char cannot continue any phrase
            if ((entry & FAST_TRIE_ONLY_BIT) != 0 && (entry & FAST_FULL_COMPLEX_BIT) == 0) {
                if (i + 1 >= len) {
                    char16_t outCh = static_cast<char16_t>(entry);
                    localReplaceCount += (entry >> 16) & 1;
                    if (useOverflow) ws.sb.push_back(outCh);
                    else chunkOut[i] = outCh;
                    ++i;
                    break;
                }
                char16_t nc = localInput[i + 1];
                int32_t mIdx = (entry >> FAST_MASK_IDX_SHIFT) & FAST_MASK_IDX_MASK;
                if ((m1[mIdx] & (1ULL << (nc & 63))) == 0 ||
                    (m2[mIdx] & (1ULL << ((nc >> 6) & 63))) == 0) {
                    char16_t outCh = static_cast<char16_t>(entry);
                    localReplaceCount += (entry >> 16) & 1;
                    if (useOverflow) ws.sb.push_back(outCh);
                    else chunkOut[i] = outCh;
                    ++i;
                    continue;
                }
            }

            // Full FMM Longest-Prefix Trie Match
            TrieNode* node = roots[fc];
            size_t matchLen = 0;
            const char16_t* matchPtr = nullptr;
            size_t matchTLen = 0;
            uint16_t matchFlags = 0;

            struct SegCand {
                size_t len;
                const char16_t* ptr;
                uint32_t tlen;
                uint16_t flags;
            };
            SegCand cands[16];
            size_t candCount = 0;
            const bool checkSeg = hasCrossCheck_ || hasDerivedGuard_;

            if (node) {
                if (node->HasValue()) {
                    matchLen = 1;
                    matchPtr = node->valuePtr;
                    matchTLen = node->valueLen;
                    matchFlags = node->segFlags;
                    if (checkSeg) {
                        cands[candCount++] = { 1, matchPtr, static_cast<uint32_t>(matchTLen), matchFlags };
                    }
                }
                if (node->fastMask1 != 0 && i + 1 < len) {
                    TrieNode* curr = node;
                    size_t j = i + 1;
                    while (j < len) {
                        char16_t nc = localInput[j];
                        if ((curr->fastMask1 & (1ULL << (nc & 63))) == 0 ||
                            (curr->fastMask2 & (1ULL << ((nc >> 6) & 63))) == 0) break;
                        TrieNode* nxt = curr->FindChild(nc);
                        if (!nxt) break;
                        curr = nxt;
                        if (curr->HasValue()) {
                            matchLen = (j - i) + 1;
                            matchPtr = curr->valuePtr;
                            matchTLen = curr->valueLen;
                            matchFlags = curr->segFlags;
                            if (checkSeg && candCount < 16) {
                                cands[candCount++] = { matchLen, matchPtr, static_cast<uint32_t>(matchTLen), matchFlags };
                            }
                        }
                        if (curr->fastMask1 == 0) break;
                        ++j;
                    }
                }
            }

            if (checkSeg && matchPtr &&
                (matchFlags & (CROSS_CHECK_BIT | DERIVED_KEY_BIT))) {
                auto hasSegMatchAt = [&](size_t pos) -> bool {
                    const TrieNode* sc = roots[localInput[pos]];
                    if (!sc) return false;
                    if (sc->segFlags & SEG_WORD_BIT) return true;
                    size_t p = pos + 1;
                    while (p < len && (sc->segFlags & SEG_PREFIX_BIT)) {
                        char16_t nc = localInput[p];
                        if ((sc->fastMask1 & (1ULL << (nc & 63))) == 0 ||
                            (sc->fastMask2 & (1ULL << ((nc >> 6) & 63))) == 0) return false;
                        sc = sc->FindChild(nc);
                        if (!sc) return false;
                        if (sc->segFlags & SEG_WORD_BIT) return true;
                        ++p;
                    }
                    return false;
                };
                auto isCrossValid = [&](size_t candLen) -> bool {
                    for (size_t k = 0; k < candLen; ++k) {
                        if (hasSegMatchAt(i + k)) return false;
                    }
                    return true;
                };

                // Re-collect candidates dynamically if path had >16 valued nodes
                bool accepted = false;
                if (candCount == 16 && cands[15].len < matchLen) {
                    std::vector<SegCand> fullCands;
                    const TrieNode* w = roots[fc];
                    if (w) {
                        if (w->HasValue()) fullCands.push_back({ 1, w->valuePtr, w->valueLen, w->segFlags });
                        for (size_t step = 1; step < matchLen && w->fastMask1 != 0; ++step) {
                            w = w->FindChild(localInput[i + step]);
                            if (!w) break;
                            if (w->HasValue()) fullCands.push_back({ step + 1, w->valuePtr, w->valueLen, w->segFlags });
                        }
                    }
                    for (size_t idx = fullCands.size(); idx-- > 0;) {
                        const auto& c = fullCands[idx];
                        if ((!(c.flags & CROSS_CHECK_BIT) || isCrossValid(c.len)) &&
                            !((c.flags & DERIVED_KEY_BIT) &&
                              IsDerivedGuardBlocked(localInput, len, i, c.len))) {
                            matchLen = c.len;
                            matchPtr = c.ptr;
                            matchTLen = c.tlen;
                            accepted = true;
                            break;
                        }
                    }
                } else {
                    for (size_t idx = candCount; idx-- > 0;) {
                        const auto& c = cands[idx];
                        if ((!(c.flags & CROSS_CHECK_BIT) || isCrossValid(c.len)) &&
                            !((c.flags & DERIVED_KEY_BIT) &&
                              IsDerivedGuardBlocked(localInput, len, i, c.len))) {
                            matchLen = c.len;
                            matchPtr = c.ptr;
                            matchTLen = c.tlen;
                            accepted = true;
                            break;
                        }
                    }
                }
                if (!accepted) {
                    matchPtr = nullptr;
                    matchLen = 0;
                    matchTLen = 0;
                }
            }

            // Macro Logic (Mode 2): 1. PhraseLogic
            if (macroCtxEnabled_ && hasPhraseLogicStart_[fc] &&
                static_cast<int>(matchLen) < maxPhraseThreshold_[fc]) {
                const std::u16string* pTarget = nullptr;
                size_t pLen = 0;
                if (TryApplyPhraseLogic(i, ctxBase, len, ctxBuf, ctxLen, localReplaceCount, pTarget, pLen)) {
                    if (useOverflow) {
                        appendSb(pTarget->data(), pTarget->size());
                    } else if (pTarget->size() == pLen) {
                        std::memcpy(chunkOut + i, pTarget->data(), pLen * sizeof(char16_t));
                    } else {
                        useOverflow = true;
                        if (i > 0) appendSb(chunkOut, i);
                        appendSb(pTarget->data(), pTarget->size());
                    }
                    i += pLen;
                    continue;
                }
            }

            // Macro Logic (Mode 2): 2. VisionLogic (FMM boundary shrink)
            if (macroVisionEnabled_ && matchLen > 1 && isAnchorStart_[fc]) {
                size_t foundALen = 0;
                TrieNode* aN = roots[fc];
                if (aN) {
                    if (aN->segFlags & VISION_ANCHOR_BIT) foundALen = 1;
                    for (size_t k = 1; k < matchLen; ++k) {
                        aN = aN->FindChild(localInput[i + k]);
                        if (!aN) break;
                        if (aN->segFlags & VISION_ANCHOR_BIT) foundALen = k + 1;
                    }
                }
                if (foundALen > 1 && matchLen >= 4 && matchLen > foundALen) {
                    foundALen = 0;
                }
                if (foundALen > 1) {
                    size_t vIdx = i + foundALen - 1;
                    size_t vWordLen = 0;
                    size_t vk = vIdx + 1;
                    TrieNode* vN = roots[ctxBuf[ctxBase + vIdx]];
                    while (ctxBase + vk < ctxLen) {
                        if (vN) vN = vN->FindChild(ctxBuf[ctxBase + vk]);
                        size_t subLen = vk - vIdx + 1;
                        if (vN && (vN->HasValue() || (vN->segFlags & VISION_VOCAB_BIT))) vWordLen = subLen;
                        if (!vN && subLen > 6) break;
                        ++vk;
                    }
                    if (vWordLen > 0) {
                        bool stable = true;
                        size_t dIdx = vIdx + vWordLen - 1;
                        size_t dk = dIdx + 1;
                        TrieNode* dN = roots[ctxBuf[ctxBase + dIdx]];
                        while (ctxBase + dk < ctxLen) {
                            if (dN) dN = dN->FindChild(ctxBuf[ctxBase + dk]);
                            size_t subLen = dk - dIdx + 1;
                            if (dN && (dN->HasValue() || (dN->segFlags & VISION_VOCAB_BIT))) { stable = false; break; }
                            if (!dN && subLen > 6) break;
                            ++dk;
                        }
                        if (stable) {
                            size_t bLen = 1;
                            TrieNode* bN = roots[fc];
                            if (bN) {
                                for (size_t k = 1; k < foundALen - 1; ++k) {
                                    bN = bN->FindChild(localInput[i + k]);
                                    if (!bN) break;
                                    if (bN->segFlags & VISION_ANCHOR_BIT) bLen = k + 1;
                                }
                            }
                            matchLen = (bLen < 2) ? 1 : bLen;
                            TrieNode* tN = roots[fc];
                            for (size_t k = 1; k < matchLen && tN; ++k) {
                                tN = tN->FindChild(localInput[i + k]);
                            }
                            if (tN && tN->HasValue()) {
                                matchPtr = tN->valuePtr;
                                matchTLen = tN->valueLen;
                            } else {
                                matchPtr = nullptr;
                                matchTLen = 0;
                            }
                        }
                    }
                }
            }

            // Macro Logic (Mode 2): 3. ContextLogic
            if (macroCtxLogicEnabled_ && matchLen <= 1 && hasContextLogic_[fc]) {
                const std::u16string* lRes = EvaluateContextLogic(fc, ctxBase + i, ctxBuf, ctxLen);
                if (lRes) {
                    matchPtr = lRes->data();
                    matchTLen = lRes->size();
                    matchLen = 1;
                }
            }

            if (matchPtr) {
                bool changed = (matchTLen != matchLen) ||
                               (std::memcmp(matchPtr, localInput + i, matchLen * sizeof(char16_t)) != 0);
                if (changed) ++localReplaceCount;
                if (useOverflow) {
                    appendSb(matchPtr, matchTLen);
                } else if (matchTLen == matchLen) {
                    std::memcpy(chunkOut + i, matchPtr, matchTLen * sizeof(char16_t));
                } else {
                    useOverflow = true;
                    if (i > 0) appendSb(chunkOut, i);
                    appendSb(matchPtr, matchTLen);
                }
                i += matchLen;
            } else {
                if (useOverflow) ws.sb.push_back(fc);
                else chunkOut[i] = fc;
                ++i;
            }
        }
    }

    // ------------------- Official Standard Jieba (DAG + DP + HMM) -------------------
    // Characters allowed into an HMM unknown run. Default (plugin) behaviour:
    // Han only, so punctuation can never poison Viterbi. Align-official:
    // every non-ASCII character except cppjieba's default separators
    // (fullwidth comma/period; ASCII whitespace never reaches here), exactly
    // like official cppjieba, whose unknown strings include punctuation and
    // emission-table-missing Han characters alike.
    bool IsHmmRunChar(char16_t ch) const {
        if (ch >= 0x4E00 && ch <= 0x9FFF) return true;
        if (!cfg_.alignOfficial) return false;
        if (ch < 0x80) return false;
        if (ch == 0xFF0C || ch == 0x3002) return false; // ，。
        if (ch >= 0xD800 && ch <= 0xDFFF) return false; // surrogate halves: see IsHmmUnit
        return true;
    }

    // One HMM observation unit at pos (route length wL, route node node).
    // Align-official works at rune level like cppjieba: an astral character
    // (UTF-16 surrogate pair, routeLen 2, not a known Jieba word) is a single
    // observation with missing emission, so it poisons the unknown run
    // instead of breaking it (e.g. 《𧫒范叔》, 、𬭚于振铎).
    bool IsHmmUnit(const char16_t* input, size_t len, size_t pos,
                   size_t wL, const TrieNode* node) const {
        if (wL == 1) return IsHmmRunChar(input[pos]);
        if (!cfg_.alignOfficial || wL != 2 || pos + 1 >= len) return false;
        if (node && node->isJiebaWord) return false;
        char16_t hi = input[pos], lo = input[pos + 1];
        return hi >= 0xD800 && hi <= 0xDBFF && lo >= 0xDC00 && lo <= 0xDFFF;
    }

    inline void RunViterbi(const HmmModel* hmm, ThreadWorkspace& ws,
                           const char16_t* localInput, size_t startPtr, size_t obsLen,
                           bool hasAstral = false) const {
        if (!hasAstral) {
            if (obsLen == 2) {
                RunViterbi2(hmm, ws, localInput, startPtr);
                return;
            }
            if (obsLen == 3) {
                RunViterbi3(hmm, ws, localInput, startPtr);
                return;
            }
            RunViterbiImpl<false>(hmm, ws, localInput, startPtr, obsLen);
        } else {
            RunViterbiImpl<true>(hmm, ws, localInput, startPtr, obsLen);
        }
    }

    // Pure-register HMM Viterbi fast path for 2-rune BMP runs (zero ws.bp/sp/obs traffic!)
    inline void RunViterbi2(const HmmModel* hmm, ThreadWorkspace& ws,
                            const char16_t* localInput, size_t startPtr) const {
        const char16_t c0 = localInput[startPtr];
        const char16_t c1 = localInput[startPtr + 1];
        const double* tr = hmm->transP;
        const double p0 = hmm->startP[0] + hmm->emitP[0][c0];
        const double p1 = hmm->startP[1] + hmm->emitP[1][c0];
        const double p2 = hmm->startP[2] + hmm->emitP[2][c0];
        const double p3 = hmm->startP[3] + hmm->emitP[3][c0];

        const double initBest = cfg_.alignOfficial ? -3.14e100 : -1e200;
        const int initPrev = cfg_.alignOfficial ? 2 : 0;

        // End state E(2)
        double em2 = hmm->emitP[2][c1];
        double b2 = initBest; int bp2 = initPrev;
        { double v = p0 + tr[0*4+2] + em2; if (v > b2) { b2 = v; bp2 = 0; } }
        { double v = p1 + tr[1*4+2] + em2; if (v > b2) { b2 = v; bp2 = 1; } }
        { double v = p2 + tr[2*4+2] + em2; if (v > b2) { b2 = v; bp2 = 2; } }
        { double v = p3 + tr[3*4+2] + em2; if (v > b2) { b2 = v; bp2 = 3; } }

        // End state S(3)
        double em3 = hmm->emitP[3][c1];
        double b3 = initBest; int bp3 = initPrev;
        { double v = p0 + tr[0*4+3] + em3; if (v > b3) { b3 = v; bp3 = 0; } }
        { double v = p1 + tr[1*4+3] + em3; if (v > b3) { b3 = v; bp3 = 1; } }
        { double v = p2 + tr[2*4+3] + em3; if (v > b3) { b3 = v; bp3 = 2; } }
        { double v = p3 + tr[3*4+3] + em3; if (v > b3) { b3 = v; bp3 = 3; } }

        const int endState = cfg_.alignOfficial ? ((b3 > b2) ? 3 : 2) : ((b2 >= b3) ? 2 : 3);
        const int s0 = (endState == 2) ? bp2 : bp3;
        if (s0 == 0) {
            ws.routeLen[startPtr] = 2;
            ws.routeNode[startPtr] = nullptr;
        } else {
            ws.routeLen[startPtr] = 1;
            ws.routeNode[startPtr] = nullptr;
            ws.routeLen[startPtr + 1] = 1;
            ws.routeNode[startPtr + 1] = nullptr;
        }
    }

    // Pure-register HMM Viterbi fast path for 3-rune BMP runs (zero ws.bp/sp/obs traffic!)
    inline void RunViterbi3(const HmmModel* hmm, ThreadWorkspace& ws,
                            const char16_t* localInput, size_t startPtr) const {
        const char16_t c0 = localInput[startPtr];
        const char16_t c1 = localInput[startPtr + 1];
        const char16_t c2 = localInput[startPtr + 2];
        const double* tr = hmm->transP;
        const double initBest = cfg_.alignOfficial ? -3.14e100 : -1e200;
        const int initPrev = cfg_.alignOfficial ? 2 : 0;

        double p0 = hmm->startP[0] + hmm->emitP[0][c0];
        double p1 = hmm->startP[1] + hmm->emitP[1][c0];
        double p2 = hmm->startP[2] + hmm->emitP[2][c0];
        double p3 = hmm->startP[3] + hmm->emitP[3][c0];

        double q[4];
        int bp1[4];
        for (int y = 0; y < 4; ++y) {
            double em = hmm->emitP[y][c1];
            double best = initBest; int bprev = initPrev;
            double v0 = p0 + tr[0*4+y] + em; if (v0 > best) { best = v0; bprev = 0; }
            double v1 = p1 + tr[1*4+y] + em; if (v1 > best) { best = v1; bprev = 1; }
            double v2 = p2 + tr[2*4+y] + em; if (v2 > best) { best = v2; bprev = 2; }
            double v3 = p3 + tr[3*4+y] + em; if (v3 > best) { best = v3; bprev = 3; }
            q[y] = best;
            bp1[y] = bprev;
        }

        double b2 = initBest; int bp2_2 = initPrev;
        {
            double em = hmm->emitP[2][c2];
            double v0 = q[0] + tr[0*4+2] + em; if (v0 > b2) { b2 = v0; bp2_2 = 0; }
            double v1 = q[1] + tr[1*4+2] + em; if (v1 > b2) { b2 = v1; bp2_2 = 1; }
            double v2 = q[2] + tr[2*4+2] + em; if (v2 > b2) { b2 = v2; bp2_2 = 2; }
            double v3 = q[3] + tr[3*4+2] + em; if (v3 > b2) { b2 = v3; bp2_2 = 3; }
        }
        double b3 = initBest; int bp2_3 = initPrev;
        {
            double em = hmm->emitP[3][c2];
            double v0 = q[0] + tr[0*4+3] + em; if (v0 > b3) { b3 = v0; bp2_3 = 0; }
            double v1 = q[1] + tr[1*4+3] + em; if (v1 > b3) { b3 = v1; bp2_3 = 1; }
            double v2 = q[2] + tr[2*4+3] + em; if (v2 > b3) { b3 = v2; bp2_3 = 2; }
            double v3 = q[3] + tr[3*4+3] + em; if (v3 > b3) { b3 = v3; bp2_3 = 3; }
        }

        const int s2 = cfg_.alignOfficial ? ((b3 > b2) ? 3 : 2) : ((b2 >= b3) ? 2 : 3);
        const int s1 = (s2 == 2) ? bp2_2 : bp2_3;
        const int s0 = bp1[s1];

        uint16_t* routeLen = ws.routeLen.data();
        TrieNode** routeNode = ws.routeNode.data();
        int sp[3] = { s0, s1, s2 };
        size_t i = 0;
        while (i < 3) {
            size_t endObs;
            if (sp[i] == 0) {
                size_t j = i + 1;
                while (j < 3 && sp[j] != 2) ++j;
                endObs = (j < 3) ? (j + 1) : 3;
            } else {
                endObs = i + 1;
            }
            routeLen[startPtr + i] = static_cast<uint16_t>(endObs - i);
            routeNode[startPtr + i] = nullptr;
            i = endObs;
        }
    }

    template <bool HasAstral>
    void RunViterbiImpl(const HmmModel* hmm, ThreadWorkspace& ws,
                        const char16_t* localInput, size_t startPtr, size_t obsLen) const {
        ws.EnsureViterbi(obsLen);
        int* bp = ws.bpBuf.data();
        int* sp = ws.spBuf.data();
        size_t* obsOff = ws.obsOffBuf.data();
        char16_t* obsChar = ws.obsCharBuf.data();
        double prev[4], curr[4];

        // Split the run into rune observations. BMP chars emit from the
        // table; astral chars (surrogate pairs, align-official only) emit
        // MIN_DOUBLE exactly like an emission-table-missing character in
        // cppjieba. routeLen is still written in UTF-16 units.
        size_t nObs = obsLen;
        if (HasAstral) {
            nObs = 0;
            for (size_t p = 0; p < obsLen;) {
                obsOff[nObs] = p;
                char16_t ch = localInput[startPtr + p];
                if (ch >= 0xD800 && ch <= 0xDBFF && p + 1 < obsLen) {
                    char16_t lo = localInput[startPtr + p + 1];
                    if (lo >= 0xDC00 && lo <= 0xDFFF) {
                        obsChar[nObs] = 0; // astral: missing emission
                        ++nObs;
                        p += 2;
                        continue;
                    }
                }
                obsChar[nObs] = ch;
                ++nObs;
                ++p;
            }
            obsOff[nObs] = obsLen;
        }
        if (nObs == 0) return;
        auto emit = [&](int state, size_t t) -> double {
            if (!HasAstral) return hmm->emitP[state][localInput[startPtr + t]];
            char16_t ch = obsChar[t];
            return ch ? hmm->emitP[state][ch] : -3.14e100;
        };

        for (int s = 0; s < 4; ++s) prev[s] = hmm->startP[s] + emit(s, 0);

        const double* tr = hmm->transP;
        for (size_t t = 1; t < nObs; ++t) {
            size_t row = t * 4;
            for (int y = 0; y < 4; ++y) {
                double em = emit(y, t);
                // Align-official: replicate cppjieba exactly -- best starts at
                // MIN_DOUBLE (-3.14e100), path[now] defaults to E(2), and only
                // a strictly greater score replaces it. Unknown characters
                // (incl. non-ASCII punctuation) emit MIN_DOUBLE, so finite
                // differences are swallowed and segmentation flips, as official.
                double best = cfg_.alignOfficial ? -3.14e100 : -1e200;
                int bestPrev = cfg_.alignOfficial ? 2 : 0;
                for (int y0 = 0; y0 < 4; ++y0) {
                    double v = prev[y0] + tr[y0 * 4 + y] + em;
                    if (v > best) { best = v; bestPrev = y0; }
                }
                curr[y] = best;
                bp[row + y] = bestPrev;
            }
            std::memcpy(prev, curr, sizeof(prev));
        }
        // Best end state must be E(2) or S(3); cppjieba keeps E unless S wins strictly
        int state = cfg_.alignOfficial ? ((prev[3] > prev[2]) ? 3 : 2)
                                        : ((prev[2] >= prev[3]) ? 2 : 3);
        for (size_t t = nObs; t-- > 0;) {
            sp[t] = state;
            if (t > 0) state = bp[t * 4 + state];
        }
        uint16_t* routeLen = ws.routeLen.data();
        TrieNode** routeNode = ws.routeNode.data();
        size_t i = 0;
        while (i < nObs) {
            int s = sp[i];
            size_t endObs;
            if (s == 0) { // B -> scan until E(2)
                size_t j = i + 1;
                while (j < nObs && sp[j] != 2) ++j;
                endObs = (j < nObs) ? (j + 1) : nObs;
            } else {
                endObs = i + 1;
            }
            size_t segOff = HasAstral ? obsOff[i] : i;
            size_t segLen = (HasAstral ? obsOff[endObs] : endObs) - segOff; // UTF-16 units
            routeLen[startPtr + segOff] =
                static_cast<uint16_t>(segLen > 65535 ? 65535 : segLen);
            routeNode[startPtr + segOff] = nullptr;
            i = endObs;
        }
    }

    void ConvertChunkJieba(const char16_t* inputBuf, size_t totalLen, size_t startOffset, size_t rawLen,
                           char16_t* chunkOut, ThreadWorkspace& ws,
                           int64_t& localReplaceCount, bool& useOverflow) const {
        static constexpr size_t kJiebaSubBlock = 16384;
        static constexpr size_t kMaxViterbiRun = 32768;

        const char16_t* localInput = inputBuf + startOffset;
        const char16_t* ctxBuf = inputBuf;
        size_t ctxLen = totalLen;
        size_t ctxBase = startOffset;
        size_t len = rawLen;
        localReplaceCount = 0;
        useOverflow = false;
        bool compatChecked = false;
        ws.sb.clear();

        TrieNode* const* roots = rootNodes_.data();
        const int32_t* fTbl = fastTable_.data();

        auto appendSb = [&](const char16_t* p, size_t n) {
            if (n > 0) ws.sb.insert(ws.sb.end(), p, p + n);
        };

    restart_jieba:
        size_t subStart = 0;
        while (subStart < len) {
            // Choose an L2-cache-friendly sub-block ending on a guaranteed safe boundary
            // (after newline, or after an ASCII fast-skip char), never splitting
            // a UTF-16 surrogate pair or a multi-char dictionary word.
            size_t subEnd = std::min(len, subStart + kJiebaSubBlock);
            if (subEnd < len) {
                while (subEnd < len) {
                    char16_t prev = localInput[subEnd - 1];
                    bool safe = (prev == u'\n' || prev == u'\r') || IsAsciiSkip(prev);
                    if (safe) {
                        char16_t cur = localInput[subEnd];
                        if (cur >= 0xDC00 && cur <= 0xDFFF && prev >= 0xD800 && prev <= 0xDBFF) {
                            safe = false;
                        }
                    }
                    if (safe) break;
                    ++subEnd;
                }
            }

            const char16_t* subIn = localInput + subStart;
            const size_t subLen = subEnd - subStart;

            ws.EnsureJieba(subLen);
            double* routeScore = ws.routeScore.data();
            uint16_t* routeLen = ws.routeLen.data();
            TrieNode** routeNode = ws.routeNode.data();

            // Stage 1: Backward DAG + DP (exact cppjieba probability model)
            routeScore[subLen] = 0.0;
            routeLen[subLen] = 0;
            routeNode[subLen] = nullptr;

            for (size_t idx = subLen; idx-- > 0;) {
                char16_t fc = subIn[idx];
                if (!compatChecked && fTbl[fc] == FAST_COMPAT_FLAG) {
                    compatChecked = true;
                    int64_t compatCnt = 0;
                    if (NormalizeCompatChunk(inputBuf + startOffset, rawLen, ws.compatBuf, compatCnt)) {
                        localInput = ws.compatBuf.data();
                        ctxBuf = ws.compatBuf.data();
                        ctxLen = ws.compatBuf.size();
                        ctxBase = 0;
                        len = ws.compatBuf.size();
                        localReplaceCount = compatCnt;
                        useOverflow = (len != rawLen);
                        ws.sb.clear();
                        goto restart_jieba;
                    }
                }
                if (IsAsciiSkip(fc)) {
                    double rs = routeScore[idx + 1];
                    routeScore[idx] = rs;
                    routeLen[idx] = 1;
                    routeNode[idx] = nullptr;
                    while (idx > 0 && IsAsciiSkip(subIn[idx - 1])) {
                        --idx;
                        routeScore[idx] = rs;
                        routeLen[idx] = 1;
                        routeNode[idx] = nullptr;
                    }
                    continue;
                }

                // Treat a valid UTF-16 surrogate pair as an indivisible minimum unit of length 2
                // so non-BMP chars (e.g. 𨱔, 𬬻, 𰾄) are never split in half during Jieba DP.
                if (idx + 1 < subLen && fc >= 0xD800 && fc <= 0xDBFF) {
                    char16_t lc = subIn[idx + 1];
                    if (lc >= 0xDC00 && lc <= 0xDFFF) {
                        TrieNode* highNode = roots[fc];
                        TrieNode* pairNode = highNode ? highNode->FindChild(lc) : nullptr;
                        if (!pairNode) {
                            routeScore[idx] = (cfg_.macroLogic ? -18.0 : jiebaMinWeight_) + routeScore[idx + 2];
                            routeLen[idx] = 2;
                            routeNode[idx] = nullptr;
                            continue;
                        }
                        double singleW = cfg_.macroLogic ? pairNode->macroJiebaScore
                            : (pairNode->isJiebaWord ? pairNode->logFreq : jiebaMinWeight_);
                        double bestScore = singleW + routeScore[idx + 2];
                        uint16_t bestLen = 2;
                        TrieNode* bestNode = pairNode;

                        if (pairNode->fastMask1 != 0 && idx + 2 < subLen) {
                            TrieNode* curr = pairNode;
                            size_t j = idx + 2;
                            while (j < subLen && curr->fastMask1 != 0 && (j + 1 - idx) <= 65535) {
                                char16_t nc = subIn[j];
                                if ((curr->fastMask1 & (1ULL << (nc & 63))) == 0 ||
                                    (curr->fastMask2 & (1ULL << ((nc >> 6) & 63))) == 0) break;
                                TrieNode* nxt = curr->FindChild(nc);
                                if (!nxt) break;
                                curr = nxt;
                                bool isValid = cfg_.macroLogic ? ((curr->segFlags & MACRO_VALID_WORD_BIT) != 0) : curr->isJiebaWord;
                                if (isValid) {
                                    double sc = (cfg_.macroLogic ? curr->macroJiebaScore : curr->logFreq) + routeScore[j + 1];
                                    if (sc > bestScore) {
                                        bestScore = sc;
                                        bestLen = static_cast<uint16_t>(j + 1 - idx);
                                        bestNode = curr;
                                    }
                                }
                                ++j;
                            }
                        }
                        routeScore[idx] = bestScore;
                        routeLen[idx] = bestLen;
                        routeNode[idx] = bestNode;
                        continue;
                    }
                }

                TrieNode* node = roots[fc];
                if (!node) {
                    routeScore[idx] = (cfg_.macroLogic ? -18.0 : jiebaMinWeight_) + routeScore[idx + 1];
                    routeLen[idx] = 1;
                    routeNode[idx] = nullptr;
                    continue;
                }

                double singleW = cfg_.macroLogic ? node->macroJiebaScore
                    : (node->isJiebaWord ? node->logFreq : jiebaMinWeight_);
                double bestScore = singleW + routeScore[idx + 1];
                uint16_t bestLen = 1;
                TrieNode* bestNode = node;

                if (node->fastMask1 == 0 || idx + 1 >= subLen) {
                    routeScore[idx] = bestScore;
                    routeLen[idx] = bestLen;
                    routeNode[idx] = bestNode;
                    continue;
                }

                TrieNode* curr = node;
                size_t j = idx + 1;
                while (j < subLen && curr->fastMask1 != 0 && (j + 1 - idx) <= 65535) {
                    char16_t nc = subIn[j];
                    if ((curr->fastMask1 & (1ULL << (nc & 63))) == 0 ||
                        (curr->fastMask2 & (1ULL << ((nc >> 6) & 63))) == 0) break;
                    TrieNode* nxt = curr->FindChild(nc);
                    if (!nxt) break;
                    curr = nxt;
                    bool isValid = cfg_.macroLogic ? ((curr->segFlags & MACRO_VALID_WORD_BIT) != 0) : curr->isJiebaWord;
                    if (isValid) {
                        double sc = (cfg_.macroLogic ? curr->macroJiebaScore : curr->logFreq) + routeScore[j + 1];
                        if (sc > bestScore) {
                            bestScore = sc;
                            bestLen = static_cast<uint16_t>(j + 1 - idx);
                            bestNode = curr;
                        }
                    }
                    ++j;
                }
                routeScore[idx] = bestScore;
                routeLen[idx] = bestLen;
                routeNode[idx] = bestNode;
            }

            // Stage 1.5: HMM Viterbi on consecutive OOV single CJK characters (0x4E00~0x9FFF)
            if (hmm_) {
                size_t ptr = 0;
                while (ptr < subLen) {
                    if (IsAsciiSkip(subIn[ptr])) {
                        while (ptr + 3 < subLen &&
                               IsAsciiSkip(subIn[ptr]) && IsAsciiSkip(subIn[ptr + 1]) &&
                               IsAsciiSkip(subIn[ptr + 2]) && IsAsciiSkip(subIn[ptr + 3])) {
                            ptr += 4;
                        }
                        while (ptr < subLen && IsAsciiSkip(subIn[ptr])) ++ptr;
                        continue;
                    }
                    size_t wL = routeLen[ptr];
                    if (wL == 0) wL = 1;
                    size_t nxt = ptr + wL;
                    if (IsHmmUnit(subIn, subLen, ptr, wL, routeNode[ptr])) {
                        size_t endPtr = nxt;
                        bool hasAstral = (wL == 2);
                        size_t runeCount = 1;
                        while (endPtr < subLen && (endPtr - ptr) < kMaxViterbiRun) {
                            size_t w2 = routeLen[endPtr];
                            if (w2 == 0) w2 = 1;
                            if (IsHmmUnit(subIn, subLen, endPtr, w2, routeNode[endPtr])) {
                                if (w2 == 2) hasAstral = true;
                                endPtr += w2;
                                ++runeCount;
                            } else break;
                        }
                        if (runeCount > 1 && (!cfg_.macroLogic || runeCount <= 50)) {
                            RunViterbi(hmm_.get(), ws, subIn, ptr, endPtr - ptr, hasAstral);
                        }
                        ptr = endPtr;
                    } else {
                        ptr = nxt;
                    }
                }
            }

            // Stage 2: Convert each segmented word directly using single-pass OpenCC table
            size_t i = 0;
            while (i < subLen) {
                if (IsAsciiSkip(subIn[i])) {
                    size_t startI = i;
                    while (i + 3 < subLen &&
                           IsAsciiSkip(subIn[i]) && IsAsciiSkip(subIn[i + 1]) &&
                           IsAsciiSkip(subIn[i + 2]) && IsAsciiSkip(subIn[i + 3])) {
                        i += 4;
                    }
                    while (i < subLen && IsAsciiSkip(subIn[i])) ++i;
                    size_t runLen = i - startI;
                    if (useOverflow) appendSb(subIn + startI, runLen);
                    else std::memcpy(chunkOut + subStart + startI, subIn + startI, runLen * sizeof(char16_t));
                    continue;
                }

                size_t wLen = routeLen[i];
                if (wLen == 0) wLen = 1;
                if (i + wLen > subLen) wLen = subLen - i;
                char16_t fc = subIn[i];
                size_t gOut = subStart + i;
                bool trimmed = false;

                // Macro Logic (Mode 2): 1. PhraseLogic
                if (macroCtxEnabled_ && hasPhraseLogicStart_[fc] &&
                    static_cast<int>(wLen) < maxPhraseThreshold_[fc]) {
                    const std::u16string* pTarget = nullptr;
                    size_t pLen = 0;
                    if (TryApplyPhraseLogic(i, ctxBase + subStart, subLen, ctxBuf, ctxLen, localReplaceCount, pTarget, pLen)) {
                        if (useOverflow) {
                            appendSb(pTarget->data(), pTarget->size());
                        } else if (pTarget->size() == pLen) {
                            std::memcpy(chunkOut + gOut, pTarget->data(), pLen * sizeof(char16_t));
                        } else {
                            useOverflow = true;
                            if (gOut > 0) appendSb(chunkOut, gOut);
                            appendSb(pTarget->data(), pTarget->size());
                        }
                        i += pLen;
                        continue;
                    }
                }

                // Macro Logic (Mode 2): 2. VisionAnchor boundary trim
                if (macroVisionEnabled_ && hasVisionAnchors_ && wLen > 1 && isAnchorStart_[fc]) {
                    bool isAnchor = false;
                    TrieNode* aNode = roots[fc];
                    if (aNode) {
                        for (size_t k = 1; k < wLen && aNode; ++k) {
                            aNode = aNode->FindChild(subIn[i + k]);
                        }
                        if (aNode && (aNode->segFlags & VISION_ANCHOR_BIT)) isAnchor = true;
                    }
                    if (isAnchor) {
                        size_t visionIdx = i + wLen - 1;
                        size_t visionWordLen = 0;
                        size_t vk = visionIdx + 1;
                        TrieNode* contNode = roots[ctxBuf[ctxBase + subStart + visionIdx]];
                        while (ctxBase + subStart + vk < ctxLen && (vk - visionIdx) <= 8) {
                            if (contNode) contNode = contNode->FindChild(ctxBuf[ctxBase + subStart + vk]);
                            size_t curSubLen = vk - visionIdx + 1;
                            if (curSubLen > 1 && contNode) {
                                if (contNode->HasValue() ||
                                    (contNode->segFlags & (VISION_VOCAB_BIT | VISION_ANCHOR_BIT))) {
                                    visionWordLen = curSubLen;
                                }
                            }
                            if (!contNode) break;
                            ++vk;
                        }
                        if (visionWordLen > 1) {
                            bool isStable = true;
                            size_t stabIdx = visionIdx + visionWordLen - 1;
                            size_t sk = stabIdx + 1;
                            TrieNode* sNode = roots[ctxBuf[ctxBase + subStart + stabIdx]];
                            while (ctxBase + subStart + sk < ctxLen && (sk - stabIdx) <= 8) {
                                if (sNode) {
                                    sNode = sNode->FindChild(ctxBuf[ctxBase + subStart + sk]);
                                    if (sNode && (sNode->segFlags & VISION_VOCAB_BIT)) { isStable = false; break; }
                                }
                                if (!sNode) break;
                                ++sk;
                            }
                            if (isStable) {
                                wLen = wLen - 1;
                                trimmed = true;
                            }
                        }
                    }
                }

                if (wLen == 1) {
                    // Macro Logic (Mode 2): 3. Single-char ContextLogic
                    if (macroCtxLogicEnabled_ && hasContextLogic_[fc]) {
                        const std::u16string* lr = EvaluateContextLogic(fc, ctxBase + subStart + i, ctxBuf, ctxLen);
                        if (lr) {
                            bool changed = (lr->size() != 1) || ((*lr)[0] != fc);
                            if (changed) ++localReplaceCount;
                            if (useOverflow) {
                                appendSb(lr->data(), lr->size());
                            } else if (lr->size() == 1) {
                                chunkOut[gOut] = (*lr)[0];
                            } else {
                                useOverflow = true;
                                if (gOut > 0) appendSb(chunkOut, gOut);
                                appendSb(lr->data(), lr->size());
                            }
                            i += 1;
                            continue;
                        }
                    }
                    int32_t entry = fTbl[fc];
                    if (entry >= 0 && entry != FAST_COMPAT_FLAG) {
                        char16_t outCh = static_cast<char16_t>(entry);
                        localReplaceCount += (entry >> 16) & 1;
                        if (useOverflow) ws.sb.push_back(outCh);
                        else chunkOut[gOut] = outCh;
                    } else {
                        TrieNode* rn = roots[fc];
                        if (rn && rn->HasValue()) {
                            bool changed = (rn->valueLen != 1) || (rn->valuePtr[0] != fc);
                            if (changed) ++localReplaceCount;
                            if (useOverflow) {
                                appendSb(rn->valuePtr, rn->valueLen);
                            } else if (rn->valueLen == 1) {
                                chunkOut[gOut] = rn->valuePtr[0];
                            } else {
                                useOverflow = true;
                                if (gOut > 0) appendSb(chunkOut, gOut);
                                appendSb(rn->valuePtr, rn->valueLen);
                            }
                        } else {
                            if (useOverflow) ws.sb.push_back(fc);
                            else chunkOut[gOut] = fc;
                        }
                    }
                    i += 1;
                    continue;
                }

                // Multi-char segment (or indivisible UTF-16 surrogate pair):
                // When alignOfficial is ON in s2twp_jieba / tw2sp_jieba, run the
                // exact two-stage pipeline so stage-2 regional phrases match
                // across stage-1 shield boundaries (e.g. 卜算子 -> 卜運算子).
                // Dictionary words are pre-verified during Build() with TWO_STAGE_RISK_BIT (O(1)).
                TrieNode* cached = trimmed ? nullptr : routeNode[i];
                if (!cached && cfg_.macroLogic && wLen > 1 && roots[fc]) {
                    TrieNode* cur = roots[fc];
                    for (size_t k = 1; k < wLen && cur; ++k) cur = cur->FindChild(subIn[i + k]);
                    if (cur && cur->HasValue()) cached = cur;
                }
                if (twoStageJiebaEnabled_ &&
                    (cached ? ((cached->segFlags & TWO_STAGE_RISK_BIT) != 0)
                            : ((wLen >= 3 && SegmentMayNeedTwoStage(subIn + i, wLen)) ||
                               (hasTwoStageForce_ && SegmentHasTwoStageForce(subIn + i, wLen))))) {
                    char16_t stackOut[128];
                    const char16_t* outPtr = nullptr;
                    size_t outLen = 0;
                    ConvertSegmentTwoStage(subIn + i, wLen, stackOut, 128, ws, outPtr, outLen);
                    if (outLen != wLen) {
                        ++localReplaceCount;
                    } else if (cached && cached->HasValue()) {
                        if (std::memcmp(outPtr, subIn + i, wLen * sizeof(char16_t)) != 0) {
                            ++localReplaceCount;
                        }
                    } else {
                        for (size_t k = 0; k < wLen; ++k) {
                            if (outPtr[k] != subIn[i + k]) ++localReplaceCount;
                        }
                    }
                    if (useOverflow) {
                        appendSb(outPtr, outLen);
                    } else if (outLen == wLen) {
                        std::memcpy(chunkOut + gOut, outPtr, outLen * sizeof(char16_t));
                    } else {
                        useOverflow = true;
                        if (gOut > 0) appendSb(chunkOut, gOut);
                        appendSb(outPtr, outLen);
                    }
                    i += wLen;
                    continue;
                }

                // Multi-char segment (or indivisible UTF-16 surrogate pair): check exact OpenCC match first
                if (cached && cached->HasValue() &&
                    (cached->segFlags & DERIVED_KEY_BIT) &&
                    IsDerivedGuardBlocked(subIn, subLen, i, wLen)) {
                    cached = nullptr; // fall through to segment FMM, which re-checks
                }
                if (cached && cached->HasValue()) {
                    bool changed = (cached->valueLen != wLen) ||
                                   (std::memcmp(cached->valuePtr, subIn + i, wLen * sizeof(char16_t)) != 0);
                    if (changed) ++localReplaceCount;
                    if (useOverflow) {
                        appendSb(cached->valuePtr, cached->valueLen);
                    } else if (cached->valueLen == wLen) {
                        std::memcpy(chunkOut + gOut, cached->valuePtr, wLen * sizeof(char16_t));
                    } else {
                        useOverflow = true;
                        if (gOut > 0) appendSb(chunkOut, gOut);
                        appendSb(cached->valuePtr, cached->valueLen);
                    }
                    i += wLen;
                    continue;
                }

                // Exp 1: O(1) precomputed fallback for multi-char Jieba words with no exact OpenCC phrase
                if (cached && (cached->segFlags & JIEBA_RES_READY_BIT)) {
                    if (cached->segFlags & JIEBA_RES_CHANGED_BIT) {
                        const ResolvedEntry& re = resolvedTable_[cached->resolvedIdx];
                        localReplaceCount += re.replCount;
                        if (useOverflow) {
                            appendSb(re.ptr, re.len);
                        } else if (re.len == wLen) {
                            std::memcpy(chunkOut + gOut, re.ptr, wLen * sizeof(char16_t));
                        } else {
                            useOverflow = true;
                            if (gOut > 0) appendSb(chunkOut, gOut);
                            appendSb(re.ptr, re.len);
                        }
                    } else {
                        if (useOverflow) appendSb(subIn + i, wLen);
                        else std::memcpy(chunkOut + gOut, subIn + i, wLen * sizeof(char16_t));
                    }
                    i += wLen;
                    continue;
                }

                // No exact phrase -> run clean FMM inside the segment boundary only (never clobbers ws.sb!)
                const uint64_t* m1 = compactMask1_.data();
                const uint64_t* m2 = compactMask2_.data();
                size_t sub = 0;
                while (sub < wLen) {
                    size_t pos = i + sub;
                    size_t gPos = subStart + pos;
                    char16_t ch = subIn[pos];
                    int32_t e = fTbl[ch];
                    if (e >= 0 && e != FAST_COMPAT_FLAG) {
                        char16_t outCh = static_cast<char16_t>(e);
                        localReplaceCount += (e >> 16) & 1;
                        if (useOverflow) ws.sb.push_back(outCh);
                        else chunkOut[gPos] = outCh;
                        ++sub;
                        continue;
                    }
                    if ((e & FAST_TRIE_ONLY_BIT) != 0 && (e & FAST_FULL_COMPLEX_BIT) == 0) {
                        if (sub + 1 >= wLen) {
                            char16_t outCh = static_cast<char16_t>(e);
                            localReplaceCount += (e >> 16) & 1;
                            if (useOverflow) ws.sb.push_back(outCh);
                            else chunkOut[gPos] = outCh;
                            ++sub;
                            break;
                        }
                        char16_t nc = subIn[pos + 1];
                        int32_t mIdx = (e >> FAST_MASK_IDX_SHIFT) & FAST_MASK_IDX_MASK;
                        if ((m1[mIdx] & (1ULL << (nc & 63))) == 0 ||
                            (m2[mIdx] & (1ULL << ((nc >> 6) & 63))) == 0) {
                            char16_t outCh = static_cast<char16_t>(e);
                            localReplaceCount += (e >> 16) & 1;
                            if (useOverflow) ws.sb.push_back(outCh);
                            else chunkOut[gPos] = outCh;
                            ++sub;
                            continue;
                        }
                    }
                    TrieNode* fNode = roots[ch];
                    size_t mLen = 0;
                    const char16_t* mPtr = nullptr;
                    size_t mTLen = 0;
                    if (fNode) {
                        struct JCand { size_t len; const char16_t* ptr; size_t tlen; uint16_t flags; };
                        JCand jcands[16];
                        size_t jcandCount = 0;
                        if (fNode->HasValue()) {
                            mLen = 1; mPtr = fNode->valuePtr; mTLen = fNode->valueLen;
                            jcands[jcandCount++] = { 1, mPtr, mTLen, fNode->segFlags };
                        }
                        if (fNode->fastMask1 != 0 && sub + 1 < wLen) {
                            TrieNode* cur = fNode;
                            size_t scan = 1;
                            while (sub + scan < wLen) {
                                char16_t nc = subIn[pos + scan];
                                if ((cur->fastMask1 & (1ULL << (nc & 63))) == 0 ||
                                    (cur->fastMask2 & (1ULL << ((nc >> 6) & 63))) == 0) break;
                                TrieNode* nxtN = cur->FindChild(nc);
                                if (!nxtN) break;
                                cur = nxtN;
                                if (cur->HasValue()) {
                                    mLen = scan + 1; mPtr = cur->valuePtr; mTLen = cur->valueLen;
                                    if (jcandCount < 16) {
                                        jcands[jcandCount++] = { mLen, mPtr, mTLen, cur->segFlags };
                                    }
                                }
                                if (cur->fastMask1 == 0) break;
                                ++scan;
                            }
                        }
                        // Derived-key guard with lookahead past the segment end
                        if (hasDerivedGuard_ && jcandCount > 0 &&
                            (jcands[jcandCount - 1].flags & DERIVED_KEY_BIT) &&
                            jcands[jcandCount - 1].len == mLen &&
                            IsDerivedGuardBlocked(subIn, subLen, pos, mLen)) {
                            mPtr = nullptr; mLen = 0; mTLen = 0;
                            for (size_t ci = jcandCount; ci-- > 0;) {
                                const auto& c = jcands[ci];
                                if ((c.flags & DERIVED_KEY_BIT) &&
                                    IsDerivedGuardBlocked(subIn, subLen, pos, c.len)) continue;
                                mLen = c.len; mPtr = c.ptr; mTLen = c.tlen;
                                break;
                            }
                        }
                    }
                    if (mLen <= 1 && macroCtxLogicEnabled_ && hasContextLogic_[ch]) {
                        const std::u16string* lr = EvaluateContextLogic(ch, ctxBase + subStart + pos, ctxBuf, ctxLen);
                        if (lr) {
                            mPtr = lr->data();
                            mTLen = lr->size();
                            mLen = 1;
                        }
                    }
                    if (mPtr) {
                        bool changed = (mTLen != mLen) ||
                                       (std::memcmp(mPtr, subIn + pos, mLen * sizeof(char16_t)) != 0);
                        if (changed) ++localReplaceCount;
                        if (useOverflow) {
                            appendSb(mPtr, mTLen);
                        } else if (mTLen == mLen) {
                            std::memcpy(chunkOut + gPos, mPtr, mTLen * sizeof(char16_t));
                        } else {
                            useOverflow = true;
                            if (gPos > 0) appendSb(chunkOut, gPos);
                            appendSb(mPtr, mTLen);
                        }
                        sub += mLen;
                    } else {
                        if (useOverflow) ws.sb.push_back(ch);
                        else chunkOut[gPos] = ch;
                        ++sub;
                    }
                }
                i += wLen;
            }

            subStart = subEnd;
        }
    }
};

// ============================================================================
// 7. RAM Engine Cache (Auto-invalidated by dictionary file mtimes)
// ============================================================================
class EngineCache {
public:
    static EngineCache& Instance() {
        static EngineCache inst;
        return inst;
    }

    std::shared_ptr<const CompiledEngine> GetOrBuild(const EngineConfig& cfg, std::string& outError) {
        std::string key = cfg.BuildKey();
        {
            std::lock_guard<std::mutex> lk(mu_);
            auto it = cache_.find(key);
            if (it != cache_.end() && it->second && it->second->AreWatchedFilesFresh()) {
                TouchLocked(it);
                return it->second;
            }
        }
        std::shared_ptr<CompiledEngine> eng(new CompiledEngine());
        if (!eng->Build(cfg, outError)) {
            return nullptr;
        }
        {
            std::lock_guard<std::mutex> lk(mu_);
            auto it = cache_.find(key);
            if (it != cache_.end()) {
                it->second = eng;
                TouchLocked(it);
            } else {
                // LRU: evict only the least-recently-used engine, never all.
                while (cache_.size() >= kMaxEngines && !lru_.empty()) {
                    cache_.erase(lru_.back());
                    lru_.pop_back();
                }
                cache_[key] = eng;
                lru_.push_front(key);
            }
        }
        return eng;
    }

private:
    static constexpr size_t kMaxEngines = 6;

    void TouchLocked(std::unordered_map<std::string, std::shared_ptr<CompiledEngine>>::iterator it) {
        lru_.remove(it->first);
        lru_.push_front(it->first);
    }

    std::mutex mu_;
    std::unordered_map<std::string, std::shared_ptr<CompiledEngine>> cache_;
    std::list<std::string> lru_; // front = most recently used
};

} // namespace opencc_ee
