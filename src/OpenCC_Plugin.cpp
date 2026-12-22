// ============================================================================
// OpenCC_Plugin.cpp — Minimal Native Windows x64 EmEditor Plug-in (C++17)
// Official EmEditor Plug-in SDK v26.5.0 (plugin.h / exports.def)
// Version: 0.0.2.0
//
// Compile with:
//   -DOPENCC_MODE_T2S  -> builds OpenCC_T2S.dll (Traditional TW -> Simplified)
//   -DOPENCC_MODE_S2T  -> builds OpenCC_S2T.dll (Simplified -> Traditional TW)
//
// Modifier Keys (captured immediately on click):
//   - Normal click : Single-pass TW2S / S2TW (built-in + newer dictionary/*.txt + custom)
//   - Ctrl + click : Enable official standard cppjieba (if dictionary/dict.txt.big
//                    or jieba.dict.utf8 is present; otherwise runs normal FMM)
//   - Alt  + click : Skip TWVariants (pure T2S / S2T)
//   - Shift+ click : Standard OpenCC only (skip custom expansion/exception files)
//
// Supported Selection Modes (100% in-process, zero clipboard!):
//   - Standard stream / line selection (small & 1GB+ huge files, chunked bottom-to-top)
//   - Multi-selection (Ctrl, SEL_TYPE_MULTI)
//   - Vertical / Box selection (Alt, SEL_TYPE_BOX)
//   - Filter mode (visible lines only)
//   - CSV mode & CSV cell selection (+ Command 3967 x2 + LEFT/RIGHT cell-bar refresh)
// ============================================================================

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _ASSERT
#define _ASSERT(x) ((void)0)
#endif

#if !defined(OPENCC_MODE_T2S) && !defined(OPENCC_MODE_S2T)
#define OPENCC_MODE_T2S
#endif

#ifdef OPENCC_MODE_T2S
static constexpr bool kIsT2S = true;
static constexpr const wchar_t* kPluginSection = L"OpenCC_T2S";
#else
static constexpr bool kIsT2S = false;
static constexpr const wchar_t* kPluginSection = L"OpenCC_S2T";
#endif

static constexpr const wchar_t* kPluginVersionW = L"0.0.2.0";
static constexpr const char*    kPluginVersionA = "0.0.2.0";
static constexpr const wchar_t* kRegValueHighResIcon = L"UseHighResIcon";

#include <windows.h>
#include <windowsx.h>
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wattributes"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#endif
#include "plugin.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
#include "OpenCC_Core.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <memory>
#include <string>
#include <vector>

static_assert(sizeof(wchar_t) == sizeof(char16_t), "Windows UTF-16LE wchar_t == char16_t required");

// Resource IDs (must match OpenCC_Plugin.rc)
#define IDS_MENU_TEXT               101
#define IDS_STATUS_MESSAGE          102
#define IDS_PLUGIN_NAME             103
#define IDS_PLUGIN_VERSION          104

#define IDB_ICON_16                 201
#define IDB_ICON_24                 202
#define IDB_ICON_48                 203

#define IDR_DICT_PHRASES            301
#define IDR_DICT_CHARS              302
#define IDR_DICT_TW_VAR             303
#define IDR_DICT_TW_VAR_PHRASES     304
#define IDR_DICT_TW_VAR_REV_PHRASES 305

#define IDD_PROPERTIES              401
#define IDC_CHK_HIGH_RES_ICON       1001
#define IDC_LBL_RESTART_HINT        1002

namespace {

HINSTANCE g_hInst = nullptr;
std::atomic<bool> g_pinned{ false };
std::atomic<HWND> g_hwndEmEditor{ nullptr };
std::atomic<int>  g_highResIconCache{ -1 }; // -1=unloaded, 0=24x24, 1=48x48

void RememberEditorHwnd(HWND hwndView) {
    if (hwndView && IsWindow(hwndView)) {
        g_hwndEmEditor.store(hwndView, std::memory_order_relaxed);
    }
}

void PinSelfModuleOnce() {
    bool expected = false;
    if (g_pinned.compare_exchange_strong(expected, true)) {
        HMODULE hMod = nullptr;
        GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(&PinSelfModuleOnce),
            &hMod
        );
    }
}

// ============================================================================
// Persistent Plug-in Preferences (EmEditor Native Registry / Portable INI)
// ============================================================================
std::wstring GetPortablePluginsIniPath() {
    wchar_t exePath[MAX_PATH * 4] = {};
    DWORD got = GetModuleFileNameW(nullptr, exePath, static_cast<DWORD>(sizeof(exePath) / sizeof(wchar_t)));
    if (got == 0) return L"";
    std::wstring path(exePath, got);
    size_t slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return L"";
    std::wstring iniPath = path.substr(0, slash + 1) + L"eePlugins.ini";
    DWORD attr = GetFileAttributesW(iniPath.c_str());
    if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0) {
        return iniPath;
    }
    return L"";
}

bool LoadHighResIconPref(HWND hwndHint) {
    int cached = g_highResIconCache.load(std::memory_order_relaxed);
    if (cached >= 0) return (cached != 0);

    bool result = false;
    HWND eeHwnd = (hwndHint && IsWindow(hwndHint)) ? hwndHint : g_hwndEmEditor.load(std::memory_order_relaxed);
    bool loaded = false;

    // Primary: EmEditor's native settings API (automatically chooses Registry or eePlugins.ini)
    if (eeHwnd && IsWindow(eeHwnd)) {
        DWORD dwVal = 0;
        DWORD dwSize = sizeof(dwVal);
        LRESULT rc = Editor_RegQueryValue(
            eeHwnd,
            EEREG_EMEDITORPLUGIN,
            kPluginSection,
            kRegValueHighResIcon,
            REG_DWORD,
            reinterpret_cast<BYTE*>(&dwVal),
            &dwSize,
            0
        );
        if (rc == ERROR_SUCCESS) {
            result = (dwVal != 0);
            loaded = true;
        }
    }

    // Fallback (crucial during EmEditor startup EP_GET_BITMAP before any view HWND is seen)
    if (!loaded) {
        std::wstring iniPath = GetPortablePluginsIniPath();
        if (!iniPath.empty()) {
            UINT v = GetPrivateProfileIntW(kPluginSection, kRegValueHighResIcon, 0, iniPath.c_str());
            result = (v != 0);
            loaded = true;
        } else {
            std::wstring subKey = std::wstring(L"Software\\EmSoft\\EmEditorPlugIns\\") + kPluginSection;
            DWORD dwVal = 0;
            DWORD dwSize = sizeof(dwVal);
            if (RegGetValueW(HKEY_CURRENT_USER, subKey.c_str(), kRegValueHighResIcon,
                             RRF_RT_REG_DWORD, nullptr, &dwVal, &dwSize) == ERROR_SUCCESS) {
                result = (dwVal != 0);
                loaded = true;
            }
        }
    }

    g_highResIconCache.store(result ? 1 : 0, std::memory_order_relaxed);
    return result;
}

void SaveHighResIconPref(HWND hwndHint, bool enabled) {
    DWORD dwVal = enabled ? 1u : 0u;
    HWND eeHwnd = (hwndHint && IsWindow(hwndHint)) ? hwndHint : g_hwndEmEditor.load(std::memory_order_relaxed);
    bool saved = false;

    if (eeHwnd && IsWindow(eeHwnd)) {
        LONG rc = Editor_RegSetValue(
            eeHwnd,
            EEREG_EMEDITORPLUGIN,
            kPluginSection,
            kRegValueHighResIcon,
            REG_DWORD,
            reinterpret_cast<const BYTE*>(&dwVal),
            sizeof(dwVal),
            0
        );
        if (rc == ERROR_SUCCESS) saved = true;
    }

    if (!saved) {
        std::wstring iniPath = GetPortablePluginsIniPath();
        if (!iniPath.empty()) {
            WritePrivateProfileStringW(kPluginSection, kRegValueHighResIcon, enabled ? L"1" : L"0", iniPath.c_str());
        } else {
            std::wstring subKey = std::wstring(L"Software\\EmSoft\\EmEditorPlugIns\\") + kPluginSection;
            HKEY hKey = nullptr;
            if (RegCreateKeyExW(HKEY_CURRENT_USER, subKey.c_str(), 0, nullptr, 0, KEY_SET_VALUE,
                                nullptr, &hKey, nullptr) == ERROR_SUCCESS) {
                RegSetValueExW(hKey, kRegValueHighResIcon, 0, REG_DWORD,
                               reinterpret_cast<const BYTE*>(&dwVal), sizeof(dwVal));
                RegCloseKey(hKey);
            }
        }
    }

    g_highResIconCache.store(enabled ? 1 : 0, std::memory_order_relaxed);
}

inline const wchar_t* PickLang(UINT langId, const wchar_t* en, const wchar_t* tc, const wchar_t* sc) {
    if (langId == 1028 || langId == 3076 || langId == 5124) return tc;
    if (langId == 2052 || langId == 4100) return sc;
    return en;
}

UINT QueryUiLangId(HWND hwndHint) {
    HWND eeHwnd = (hwndHint && IsWindow(hwndHint)) ? hwndHint : g_hwndEmEditor.load(std::memory_order_relaxed);
    if (eeHwnd && IsWindow(eeHwnd)) {
        UINT lid = static_cast<UINT>(Editor_Info(eeHwnd, EI_GET_LANGUAGE, 0));
        if (lid != 0) return lid;
    }
    return static_cast<UINT>(GetUserDefaultUILanguage());
}

// ============================================================================
// Properties Dialog (EP_QUERY_PROPERTIES / EP_SET_PROPERTIES)
// ============================================================================
struct PropsDlgCtx {
    HWND hwndEditor;
    UINT langId;
    bool highResIcon;
};

INT_PTR CALLBACK PropertiesDlgProc(HWND hDlg, UINT uMsg, WPARAM wParam, LPARAM lParam) {
    switch (uMsg) {
    case WM_INITDIALOG: {
        PropsDlgCtx* ctx = reinterpret_cast<PropsDlgCtx*>(lParam);
        SetWindowLongPtrW(hDlg, DWLP_USER, reinterpret_cast<LONG_PTR>(ctx));
        if (ctx) {
            const wchar_t* title = kIsT2S
                ? PickLang(ctx->langId, L"OpenCC T2S - Properties", L"OpenCC T2S - 屬性", L"OpenCC T2S - 属性")
                : PickLang(ctx->langId, L"OpenCC S2T - Properties", L"OpenCC S2T - 屬性", L"OpenCC S2T - 属性");
            SetWindowTextW(hDlg, title);

            SetDlgItemTextW(hDlg, IDC_CHK_HIGH_RES_ICON, PickLang(
                ctx->langId,
                L"Use high-resolution toolbar icon (48×48)",
                L"使用高解析工具列圖示 (48×48)",
                L"使用高分辨率工具栏图标 (48×48)"
            ));
            SetDlgItemTextW(hDlg, IDC_LBL_RESTART_HINT, PickLang(
                ctx->langId,
                L"(Takes effect after restarting EmEditor)",
                L"(重新啟動 EmEditor 後生效)",
                L"(重新启动 EmEditor 后生效)"
            ));
            SetDlgItemTextW(hDlg, IDOK, PickLang(ctx->langId, L"OK", L"確定", L"确定"));
            SetDlgItemTextW(hDlg, IDCANCEL, PickLang(ctx->langId, L"Cancel", L"取消", L"取消"));

            CheckDlgButton(hDlg, IDC_CHK_HIGH_RES_ICON, ctx->highResIcon ? BST_CHECKED : BST_UNCHECKED);

            // Apply EmEditor Very Dark theme if supported
            if (ctx->hwndEditor && IsWindow(ctx->hwndEditor)) {
                Editor_Info(ctx->hwndEditor, EI_WM_INITDIALOG, reinterpret_cast<LPARAM>(hDlg));
            }
        }
        return TRUE;
    }
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
        PropsDlgCtx* ctx = reinterpret_cast<PropsDlgCtx*>(GetWindowLongPtrW(hDlg, DWLP_USER));
        if (ctx && ctx->hwndEditor && IsWindow(ctx->hwndEditor)) {
            LRESULT lr = Editor_Info(ctx->hwndEditor, EI_WM_CTLCOLOR, static_cast<LPARAM>(wParam));
            if (lr != 0) return lr;
        }
        break;
    }
    case WM_COMMAND: {
        WORD id = LOWORD(wParam);
        if (id == IDOK) {
            PropsDlgCtx* ctx = reinterpret_cast<PropsDlgCtx*>(GetWindowLongPtrW(hDlg, DWLP_USER));
            if (ctx) {
                ctx->highResIcon = (IsDlgButtonChecked(hDlg, IDC_CHK_HIGH_RES_ICON) == BST_CHECKED);
                SaveHighResIconPref(ctx->hwndEditor, ctx->highResIcon);
            }
            EndDialog(hDlg, IDOK);
            return TRUE;
        }
        if (id == IDCANCEL) {
            EndDialog(hDlg, IDCANCEL);
            return TRUE;
        }
        break;
    }
    default:
        break;
    }
    return FALSE;
}

// ============================================================================
// Resource Helpers
// ============================================================================
struct ResourceSpan {
    const char* data = nullptr;
    size_t len = 0;
};

ResourceSpan LoadRcData(UINT resId) {
    ResourceSpan span;
    if (!g_hInst) return span;
    HRSRC hRes = FindResourceW(g_hInst, MAKEINTRESOURCEW(resId), RT_RCDATA);
    if (!hRes) return span;
    DWORD sz = SizeofResource(g_hInst, hRes);
    if (sz == 0) return span;
    HGLOBAL hData = LoadResource(g_hInst, hRes);
    if (!hData) return span;
    const void* ptr = LockResource(hData);
    if (!ptr) return span;
    span.data = static_cast<const char*>(ptr);
    span.len = static_cast<size_t>(sz);
    return span;
}

opencc_ee::BuiltinDicts LoadBuiltinDicts() {
    opencc_ee::BuiltinDicts bd;
    auto phrases = LoadRcData(IDR_DICT_PHRASES);
    auto chars = LoadRcData(IDR_DICT_CHARS);
    auto twVar = LoadRcData(IDR_DICT_TW_VAR);
    auto twPhr = LoadRcData(IDR_DICT_TW_VAR_PHRASES);
    auto twRev = LoadRcData(IDR_DICT_TW_VAR_REV_PHRASES);

    bd.phrases = phrases.data;
    bd.phrasesLen = phrases.len;
    bd.chars = chars.data;
    bd.charsLen = chars.len;
    bd.twVariants = twVar.data;
    bd.twVariantsLen = twVar.len;
    bd.twVariantsPhrases = twPhr.data;
    bd.twVariantsPhrasesLen = twPhr.len;
    bd.twVariantsRevPhrases = twRev.data;
    bd.twVariantsRevPhrasesLen = twRev.len;
    return bd;
}

void GetSelfPaths(std::u16string& outDictDir, uint64_t& outDllMtime) {
    outDictDir.clear();
    outDllMtime = 0;
    if (!g_hInst) return;
    wchar_t pathBuf[MAX_PATH * 4] = {};
    DWORD got = GetModuleFileNameW(g_hInst, pathBuf, static_cast<DWORD>(sizeof(pathBuf) / sizeof(wchar_t)));
    if (got == 0) return;

    std::u16string fullPath(reinterpret_cast<const char16_t*>(pathBuf), got);
    opencc_ee::FileExistsAndTime(fullPath, outDllMtime);

    size_t slash = fullPath.find_last_of(u"\\/");
    if (slash != std::u16string::npos) {
        outDictDir = fullPath.substr(0, slash + 1) + u"dictionary";
    }
}

std::wstring FormatElapsed2(double sec) {
    wchar_t buf[64];
    std::swprintf(buf, 64, L"%.2f", sec);
    return std::wstring(buf);
}

std::wstring FormatInt64(int64_t val) {
    wchar_t buf[64];
    std::swprintf(buf, 64, L"%lld", static_cast<long long>(val));
    return std::wstring(buf);
}

void ShowEditorTip(HWND hwndView, const std::wstring& msg) {
    TIP_INFO ti = {};
    ti.cbSize = sizeof(TIP_INFO);
    ti.pszTip = msg.c_str();
    ti.nFlags = SHOW_TIP_ACTIVE_STRING;
    Editor_ShowTip(hwndView, &ti);
}

void HideEditorTip(HWND hwndView) {
    TIP_INFO ti = {};
    ti.cbSize = sizeof(TIP_INFO);
    ti.pszTip = L"";
    ti.nFlags = SHOW_TIP_HIDE;
    Editor_ShowTip(hwndView, &ti);
}

// Replicate T2S.jsee CSV cell toolbar refresh workaround cleanly using native Win32 APIs
void RefreshCsvCellBar(HWND hwndView) {
    SNDMSG(hwndView, EE_EXEC_COMMAND, static_cast<WPARAM>(3967), 0);
    SNDMSG(hwndView, EE_EXEC_COMMAND, static_cast<WPARAM>(3967), 0);
    INPUT inputs[4] = {};
    inputs[0].type = INPUT_KEYBOARD;
    inputs[0].ki.wVk = VK_LEFT;
    inputs[1].type = INPUT_KEYBOARD;
    inputs[1].ki.wVk = VK_LEFT;
    inputs[1].ki.dwFlags = KEYEVENTF_KEYUP;
    inputs[2].type = INPUT_KEYBOARD;
    inputs[2].ki.wVk = VK_RIGHT;
    inputs[3].type = INPUT_KEYBOARD;
    inputs[3].ki.wVk = VK_RIGHT;
    inputs[3].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(4, inputs, sizeof(INPUT));
}

struct EditorUiGuard {
    HWND hwnd;
    BOOL origCombine;
    POINT_PTR origScroll;
    bool active;

    explicit EditorUiGuard(HWND h) : hwnd(h), origCombine(FALSE), origScroll{ 0, 0 }, active(false) {
        if (hwnd && IsWindow(hwnd)) {
            origCombine = static_cast<BOOL>(Editor_Info(hwnd, EI_GET_COMBINE_HISTORY, 0));
            Editor_GetScrollPos(hwnd, &origScroll);
            Editor_Info(hwnd, EI_COMBINE_HISTORY, static_cast<LPARAM>(TRUE));
            Editor_Redraw(hwnd, FALSE);
            active = true;
        }
    }
    ~EditorUiGuard() { Restore(); }

    void Restore() {
        if (active && hwnd && IsWindow(hwnd)) {
            HideEditorTip(hwnd);
            Editor_SetScrollPos(hwnd, &origScroll);
            Editor_Info(hwnd, EI_COMBINE_HISTORY, static_cast<LPARAM>(origCombine));
            Editor_Redraw(hwnd, TRUE);
            active = false;
        }
    }
};

struct LineChunk {
    INT_PTR topY;
    INT_PTR bottomY;
    bool isFirst;
    bool isLast;
};

size_t ReadSelectionU16(HWND hwndView, std::vector<char16_t>& buf) {
    UINT_PTR req = Editor_GetSelTextW(hwndView, 0, nullptr);
    if (req <= 1) return 0;
    buf.resize(req);
    Editor_GetSelTextW(hwndView, req, reinterpret_cast<LPWSTR>(buf.data()));
    buf[req - 1] = 0;
    return wcsnlen(reinterpret_cast<const wchar_t*>(buf.data()), req - 1);
}

size_t ReadLineU16(HWND hwndView, int nLogicalFlag, UINT_PTR yLine, std::vector<char16_t>& buf) {
    GET_LINE_INFO gli = {};
    gli.flags = static_cast<UINT>(nLogicalFlag);
    gli.yLine = yLine;
    UINT_PTR req = static_cast<UINT_PTR>(SNDMSG(hwndView, EE_GET_LINEW, reinterpret_cast<WPARAM>(&gli), 0));
    if (req <= 1) return 0;
    buf.resize(req);
    gli.cch = req;
    SNDMSG(hwndView, EE_GET_LINEW, reinterpret_cast<WPARAM>(&gli), reinterpret_cast<LPARAM>(buf.data()));
    buf[req - 1] = 0;
    return wcsnlen(reinterpret_cast<const wchar_t*>(buf.data()), req - 1);
}

void RunPluginConversion(HWND hwndView) {
    if (!hwndView || !IsWindow(hwndView)) return;
    RememberEditorHwnd(hwndView);

    // 1. Capture modifier keys IMMEDIATELY before focus or key state can change
    const bool isCtrl  = (GetKeyState(VK_CONTROL) < 0);
    const bool isAlt   = (GetKeyState(VK_MENU) < 0);
    const bool isShift = (GetKeyState(VK_SHIFT) < 0);

    PinSelfModuleOnce();

    LARGE_INTEGER freq = {}, tStart = {};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&tStart);

    const UINT langId = static_cast<UINT>(Editor_Info(hwndView, EI_GET_LANGUAGE, 0));

    SYSTEM_INFO sysInfo = {};
    GetSystemInfo(&sysInfo);
    int threadCount = static_cast<int>(sysInfo.dwNumberOfProcessors) - 2;
    if (threadCount < 2) threadCount = 2;
    if (threadCount > 14) threadCount = 14;

    opencc_ee::EngineConfig cfg;
    cfg.isT2S = kIsT2S;
    cfg.isAlt = isAlt;
    cfg.isShift = isShift;
    cfg.wantJieba = isCtrl;
    cfg.charactersExt = true;
    cfg.threadCount = threadCount;
    GetSelfPaths(cfg.dictDir, cfg.dllMtime);
    cfg.builtin = LoadBuiltinDicts();

    std::string buildErr;
    auto engine = opencc_ee::EngineCache::Instance().GetOrBuild(cfg, buildErr);
    if (!engine) {
        const wchar_t* errMsg = PickLang(
            langId,
            L"⚠️ OpenCC Plugin engine initialization failed.",
            L"⚠️ OpenCC Plugin 引擎初始化失敗。",
            L"⚠️ OpenCC Plugin 引擎初始化失败。"
        );
        Editor_SetStatusW(hwndView, errMsg, 0);
        return;
    }

    // 2. Inspect selection mode
    const int rawSelType = Editor_GetSelType(hwndView);
    const int baseSelType = rawSelType & SEL_TYPE_MASK;
    const bool isMultiSel = ((rawSelType & SEL_TYPE_MULTI) != 0);
    const bool isBoxSel = (baseSelType == SEL_TYPE_BOX);
    const bool isCsvCellSel = (baseSelType == SEL_TYPE_CELL) ||
                              (Editor_Info(hwndView, EI_GET_CELL_MODE, 0) != 0);
    const bool isCsvDoc = (Editor_Info(hwndView, EI_GET_CSV, 0) != 0);
    const int filterCount = Editor_GetFilter(hwndView, -1, nullptr, 0, nullptr, nullptr, nullptr, nullptr);
    const bool isFilterMode = (filterCount > 0);

    std::vector<char16_t> inBuf;
    POINT_PTR ptTop = { 0, 0 }, ptBottom = { 0, 0 };
    Editor_GetSelStart(hwndView, POS_LOGICAL_W, &ptTop);
    Editor_GetSelEnd(hwndView, POS_LOGICAL_W, &ptBottom);

    bool selEmpty = (baseSelType == SEL_TYPE_NONE) ||
                    (ptTop.y == ptBottom.y && ptTop.x == ptBottom.x && !isMultiSel && !isBoxSel);
    bool effectiveCsvCell = isCsvCellSel;
    if (selEmpty) {
        UINT_PTR probe = Editor_GetSelTextW(hwndView, 0, nullptr);
        if (probe > 1) {
            effectiveCsvCell = true;
            selEmpty = false;
        } else {
            SNDMSG(hwndView, EE_EXEC_COMMAND, static_cast<WPARAM>(EEID_SELECT_WORD), 0);
            Editor_GetSelStart(hwndView, POS_LOGICAL_W, &ptTop);
            Editor_GetSelEnd(hwndView, POS_LOGICAL_W, &ptBottom);
            if (ptTop.y == ptBottom.y && ptTop.x == ptBottom.x) {
                Editor_SetStatusW(hwndView, PickLang(
                    langId,
                    L"ℹ️ No text selected to convert.",
                    L"ℹ️ 未選取任何可轉換的文字。",
                    L"ℹ️ 未选取任何可转换的文本。"
                ), 0);
                return;
            }
        }
    }

    int64_t totalReplaced = 0;

    {
        EditorUiGuard guard(hwndView);

        // ---------------- Mode A: CSV cell selection / inline cell edit ----------------
        if (effectiveCsvCell && !isMultiSel && !isBoxSel) {
            size_t len = ReadSelectionU16(hwndView, inBuf);
            if (len > 0) {
                auto res = engine->ConvertBuffer(inBuf.data(), len, threadCount);
                if (res.replaceCount > 0) {
                    totalReplaced += res.replaceCount;
                    Editor_InsertW(hwndView, reinterpret_cast<LPCWSTR>(res.output.data()), false);
                }
            }
        }
        // ---------------- Mode B: Multi-selection (Ctrl) ----------------
        else if (isMultiSel) {
            UINT_PTR count = Editor_GetMultiSel(hwndView, static_cast<UINT_PTR>(-1), nullptr);
            std::vector<SEL_INFO> sels;
            sels.reserve(count);
            for (UINT_PTR i = 0; i < count; ++i) {
                SEL_INFO si = {};
                si.cbSize = sizeof(SEL_INFO);
                if (Editor_GetMultiSel(hwndView, i, &si) != 0) {
                    if (si.ptEnd.y < si.ptStart.y ||
                        (si.ptEnd.y == si.ptStart.y && si.ptEnd.x < si.ptStart.x)) {
                        std::swap(si.ptStart, si.ptEnd);
                    }
                    sels.push_back(si);
                }
            }
            std::sort(sels.begin(), sels.end(), [](const SEL_INFO& a, const SEL_INFO& b) {
                if (a.ptStart.y != b.ptStart.y) return a.ptStart.y > b.ptStart.y;
                return a.ptStart.x > b.ptStart.x;
            });

            std::vector<SEL_INFO> updated;
            updated.reserve(sels.size());
            for (const auto& si : sels) {
                Editor_SetCaretPosEx(hwndView, POS_LOGICAL_W, const_cast<POINT_PTR*>(&si.ptStart), FALSE);
                Editor_SetCaretPosEx(hwndView, POS_LOGICAL_W, const_cast<POINT_PTR*>(&si.ptEnd), TRUE);
                size_t len = ReadSelectionU16(hwndView, inBuf);
                POINT_PTR newEnd = si.ptEnd;
                if (len > 0) {
                    auto res = engine->ConvertBuffer(inBuf.data(), len, threadCount);
                    if (res.replaceCount > 0) {
                        totalReplaced += res.replaceCount;
                        Editor_InsertW(hwndView, reinterpret_cast<LPCWSTR>(res.output.data()), false);
                        Editor_GetCaretPos(hwndView, POS_LOGICAL_W, &newEnd);
                    }
                }
                SEL_INFO usi = si;
                usi.ptEnd = newEnd;
                usi.ptCaret = newEnd;
                updated.push_back(usi);
            }
            std::reverse(updated.begin(), updated.end());
            if (updated.size() == 1) {
                Editor_SetCaretPosEx(hwndView, POS_LOGICAL_W, &updated[0].ptStart, FALSE);
                Editor_SetCaretPosEx(hwndView, POS_LOGICAL_W, &updated[0].ptEnd, TRUE);
            } else if (!updated.empty()) {
                for (size_t i = 0; i < updated.size(); ++i) {
                    Editor_SetMultiSel(hwndView, i, &updated[i]);
                }
            }
        }
        // ---------------- Mode C: Vertical / Box selection (Alt) ----------------
        else if (isBoxSel) {
            POINT_PTR vStart = { 0, 0 }, vEnd = { 0, 0 };
            Editor_GetSelStart(hwndView, POS_VIEW, &vStart);
            Editor_GetSelEnd(hwndView, POS_VIEW, &vEnd);
            if (vEnd.y < vStart.y) std::swap(vStart.y, vEnd.y);
            if (vEnd.x < vStart.x) std::swap(vStart.x, vEnd.x);

            for (INT_PTR y = vEnd.y; y >= vStart.y; --y) {
                POINT_PTR pA = { vStart.x, y };
                POINT_PTR pB = { vEnd.x, y };
                Editor_SetCaretPosEx(hwndView, POS_VIEW, &pA, FALSE);
                Editor_SetCaretPosEx(hwndView, POS_VIEW, &pB, TRUE);
                size_t len = ReadSelectionU16(hwndView, inBuf);
                if (len > 0) {
                    auto res = engine->ConvertBuffer(inBuf.data(), len, threadCount);
                    if (res.replaceCount > 0) {
                        totalReplaced += res.replaceCount;
                        Editor_InsertW(hwndView, reinterpret_cast<LPCWSTR>(res.output.data()), false);
                    }
                }
            }
            Editor_SetCaretPosEx(hwndView, POS_VIEW, &vStart, FALSE);
            Editor_SetCaretPosEx(hwndView, POS_VIEW, &vEnd, TRUE);
            Editor_SetSelType(hwndView, SEL_TYPE_BOX);
        }
        // ---------------- Mode D: Filter mode (visible lines only!) ----------------
        else if (isFilterMode) {
            POINT_PTR vTop = { 0, 0 }, vBot = { 0, 0 };
            Editor_GetSelStart(hwndView, POS_VIEW, &vTop);
            Editor_GetSelEnd(hwndView, POS_VIEW, &vBot);
            if (vBot.y < vTop.y || (vBot.y == vTop.y && vBot.x < vTop.x)) {
                std::swap(vTop, vBot);
            }

            for (INT_PTR y = vBot.y; y >= vTop.y; --y) {
                size_t lineLen = ReadLineU16(hwndView, POS_VIEW, static_cast<UINT_PTR>(y), inBuf);
                if (lineLen == 0) continue;

                INT_PTR sx = (y == vTop.y) ? vTop.x : 0;
                INT_PTR ex = (y == vBot.y) ? vBot.x : static_cast<INT_PTR>(lineLen);
                if (sx < 0) sx = 0;
                if (ex > static_cast<INT_PTR>(lineLen)) ex = static_cast<INT_PTR>(lineLen);
                if (ex <= sx) continue;

                auto res = engine->ConvertBuffer(inBuf.data() + sx, static_cast<size_t>(ex - sx), 1);
                if (res.replaceCount > 0) {
                    totalReplaced += res.replaceCount;
                    POINT_PTR pA = { sx, y };
                    POINT_PTR pB = { ex, y };
                    Editor_SetCaretPosEx(hwndView, POS_VIEW, &pA, FALSE);
                    Editor_SetCaretPosEx(hwndView, POS_VIEW, &pB, TRUE);
                    Editor_InsertW(hwndView, reinterpret_cast<LPCWSTR>(res.output.data()), false);
                }
            }
            Editor_SetCaretPosEx(hwndView, POS_VIEW, &vTop, FALSE);
            Editor_SetCaretPosEx(hwndView, POS_VIEW, &vBot, TRUE);
        }
        // ---------------- Mode E: Standard stream / huge-file selection ----------------
        else {
            if (ptBottom.y < ptTop.y || (ptBottom.y == ptTop.y && ptBottom.x < ptTop.x)) {
                std::swap(ptTop, ptBottom);
            }

            const INT_PTR selectedLines = ptBottom.y - ptTop.y + 1;
            const int64_t SAFE_CHAR_LIMIT = 336000000LL;
            const int64_t SINGLE_CHUNK_LIMIT = 180000000LL;

            UINT_PTR estLen = static_cast<UINT_PTR>(SNDMSG(hwndView, EE_GET_SEL_LENGTH, 0, 0));
            std::vector<LineChunk> chunkList;

            if (estLen > 0 && static_cast<int64_t>(estLen) <= SINGLE_CHUNK_LIMIT) {
                chunkList.push_back({ ptTop.y, ptBottom.y, true, true });
            } else {
                int64_t numChunks = 1;
                if (estLen > 0) {
                    int64_t divisor = (static_cast<int64_t>(estLen) > 360000000LL) ? 240000000LL : 180000000LL;
                    numChunks = std::max<int64_t>(1, (static_cast<int64_t>(estLen) + divisor - 1) / divisor);
                } else {
                    if (selectedLines <= 2000) numChunks = std::max<int64_t>(1, (selectedLines + 399) / 400);
                    else if (selectedLines <= 10000) numChunks = 5 + (selectedLines - 2000) / 533;
                    else numChunks = std::min<int64_t>(100, 20 + (selectedLines - 10000) / 166333);
                }
                INT_PTR linesPerChunk = std::max<INT_PTR>(1, static_cast<INT_PTR>((selectedLines + numChunks - 1) / numChunks));
                bool skipCheck = (estLen > 0 && static_cast<int64_t>(estLen) <= SAFE_CHAR_LIMIT);
                INT_PTR step = linesPerChunk;
                INT_PTR curTopY = ptTop.y;

                while (curTopY <= ptBottom.y) {
                    INT_PTR curBotY = std::min<INT_PTR>(curTopY + step - 1, ptBottom.y);
                    bool isFirst = (curTopY == ptTop.y);
                    bool isLast = (curBotY == ptBottom.y);

                    UINT_PTR bLen = 0;
                    if (!skipCheck) {
                        POINT_PTR ptA = { isFirst ? ptTop.x : 0, curTopY };
                        POINT_PTR ptB = { isLast ? ptBottom.x : 0, isLast ? curBotY : (curBotY + 1) };
                        Editor_SetCaretPosEx(hwndView, POS_LOGICAL_W, &ptA, FALSE);
                        Editor_SetCaretPosEx(hwndView, POS_LOGICAL_W, &ptB, TRUE);
                        UINT_PTR req = Editor_GetSelTextW(hwndView, 0, nullptr);
                        bLen = (req > 0) ? (req - 1) : 0;

                        while (static_cast<int64_t>(bLen) > SAFE_CHAR_LIMIT && curBotY > curTopY) {
                            step = std::max<INT_PTR>(1, step / 2);
                            curBotY = std::min<INT_PTR>(curTopY + step - 1, ptBottom.y);
                            isLast = (curBotY == ptBottom.y);
                            ptB = { isLast ? ptBottom.x : 0, isLast ? curBotY : (curBotY + 1) };
                            Editor_SetCaretPosEx(hwndView, POS_LOGICAL_W, &ptB, TRUE);
                            req = Editor_GetSelTextW(hwndView, 0, nullptr);
                            bLen = (req > 0) ? (req - 1) : 0;
                        }
                    }
                    chunkList.push_back({ curTopY, curBotY, isFirst, isLast });
                    if (!skipCheck && bLen > 0 && static_cast<int64_t>(bLen) < (SAFE_CHAR_LIMIT / 2)) {
                        step = std::min<INT_PTR>(linesPerChunk, step * 2);
                    }
                    curTopY = curBotY + 1;
                }
                std::reverse(chunkList.begin(), chunkList.end());
            }

            const bool multiChunk = (chunkList.size() > 1);
            POINT_PTR realBottom = ptBottom;

            for (size_t ci = 0; ci < chunkList.size(); ++ci) {
                const LineChunk& ch = chunkList[ci];
                if (multiChunk) {
                    POINT_PTR ptA = { ch.isFirst ? ptTop.x : 0, ch.topY };
                    POINT_PTR ptB = { ch.isLast ? ptBottom.x : 0, ch.isLast ? ch.bottomY : (ch.bottomY + 1) };
                    Editor_SetCaretPosEx(hwndView, POS_LOGICAL_W, &ptA, FALSE);
                    Editor_SetCaretPosEx(hwndView, POS_LOGICAL_W, &ptB, TRUE);
                    int pct = std::min<int>(99, static_cast<int>(std::llround(
                        (static_cast<double>(ptBottom.y - ch.topY + 1) / static_cast<double>(selectedLines)) * 99.0)));
                    wchar_t prog[160];
                    std::swprintf(prog, 160,
                                  PickLang(langId, L"⚡ OpenCC Plugin %d%% [%d threads]...",
                                           L"⚡ OpenCC Plugin 轉換中 %d%% [%d 執行緒]...",
                                           L"⚡ OpenCC Plugin 转换中 %d%% [%d 线程]..."),
                                  pct, threadCount);
                    ShowEditorTip(hwndView, prog);
                }

                size_t len = ReadSelectionU16(hwndView, inBuf);
                if (len == 0) continue;

                POINT_PTR ptEndBefore = { 0, 0 };
                Editor_GetSelEnd(hwndView, POS_LOGICAL_W, &ptEndBefore);

                auto res = engine->ConvertBuffer(inBuf.data(), len, threadCount);
                if (res.replaceCount > 0) {
                    totalReplaced += res.replaceCount;
                    Editor_InsertW(hwndView, reinterpret_cast<LPCWSTR>(res.output.data()), false);

                    POINT_PTR ptAfter = { 0, 0 };
                    Editor_GetCaretPos(hwndView, POS_LOGICAL_W, &ptAfter);
                    INT_PTR lineDelta = ptAfter.y - ptEndBefore.y;
                    if (ch.isLast) realBottom = ptAfter;
                    else realBottom.y += lineDelta;
                }
            }

            Editor_SetCaretPosEx(hwndView, POS_LOGICAL_W, &ptTop, FALSE);
            Editor_SetCaretPosEx(hwndView, POS_LOGICAL_W, &realBottom, TRUE);
        }

        guard.Restore();
    }

    if (totalReplaced > 0 && !effectiveCsvCell && isCsvDoc) {
        RefreshCsvCellBar(hwndView);
    }

    // 3. Status bar completion report
    LARGE_INTEGER tEnd = {};
    QueryPerformanceCounter(&tEnd);
    double elapsedSec = (freq.QuadPart > 0)
        ? static_cast<double>(tEnd.QuadPart - tStart.QuadPart) / static_cast<double>(freq.QuadPart)
        : 0.0;
    std::wstring elapsedStr = FormatElapsed2(elapsedSec);

    const wchar_t* modeTC = kIsT2S ? (isAlt ? L"繁轉簡" : L"繁(台)轉簡") : (isAlt ? L"簡轉繁" : L"簡轉繁(台)");
    const wchar_t* modeSC = kIsT2S ? (isAlt ? L"繁转简" : L"繁(台)转简") : (isAlt ? L"简转繁" : L"简转繁(台)");
    const wchar_t* modeEN = kIsT2S ? (isAlt ? L"T2S" : L"TW2S") : (isAlt ? L"S2T" : L"S2TW");

    std::wstring jiebaTC = engine->effectiveJieba ? L"結巴分詞，" : L"";
    std::wstring jiebaSC = engine->effectiveJieba ? L"结巴分词，" : L"";
    std::wstring jiebaEN = engine->effectiveJieba ? L"Jieba, " : L"";

    std::wstring shiftTC = isShift ? L"標準 OpenCC，" : L"";
    std::wstring shiftSC = isShift ? L"标准 OpenCC，" : L"";
    std::wstring shiftEN = isShift ? L"Standard OpenCC, " : L"";

    std::wstring status;
    if (totalReplaced == 0) {
        if (langId == 1028 || langId == 3076 || langId == 5124) {
            status = L"ℹ️ 內容未包含需要變更的文字，未執行 " + std::wstring(modeTC) + L" 轉換 (耗時 " + elapsedStr + L" 秒)";
        } else if (langId == 2052 || langId == 4100) {
            status = L"ℹ️ 内容未包含需要变更的文本，未运行 " + std::wstring(modeSC) + L" 转换 (耗时 " + elapsedStr + L" 秒)";
        } else {
            status = L"ℹ️ OpenCC Plugin: no text requiring changes was found (" + elapsedStr + L" s).";
        }
    } else {
        std::wstring cntStr = FormatInt64(totalReplaced);
        std::wstring thrStr = FormatInt64(threadCount);
        if (langId == 1028 || langId == 3076 || langId == 5124) {
            status = L"✅ OpenCC Plugin 轉換完成 (" + std::wstring(modeTC) + L"，" + jiebaTC + shiftTC +
                     L"共取代 " + cntStr + L" 處，耗時 " + elapsedStr + L" 秒，" + thrStr + L" 執行緒)";
        } else if (langId == 2052 || langId == 4100) {
            status = L"✅ OpenCC Plugin 转换完成 (" + std::wstring(modeSC) + L"，" + jiebaSC + shiftSC +
                     L"共替换 " + cntStr + L" 处，耗时 " + elapsedStr + L" 秒，" + thrStr + L" 线程)";
        } else {
            status = L"✅ OpenCC Plugin completed (" + std::wstring(modeEN) + L", " + jiebaEN + shiftEN +
                     cntStr + L" replacements in " + elapsedStr + L"s, " + thrStr + L" threads)";
        }
    }
    Editor_SetStatusW(hwndView, status.c_str(), 0);
}

LRESULT CopyStringW(LPWSTR dst, size_t cchDst, const wchar_t* src) {
    size_t len = std::wcslen(src);
    if (dst && cchDst > 0) {
        size_t copyLen = std::min<size_t>(len, cchDst - 1);
        std::wmemcpy(dst, src, copyLen);
        dst[copyLen] = L'\0';
    }
    return static_cast<LRESULT>(len + 1);
}

LRESULT CopyStringA(LPSTR dst, size_t cchDst, const char* src) {
    size_t len = std::strlen(src);
    if (dst && cchDst > 0) {
        size_t copyLen = std::min<size_t>(len, cchDst - 1);
        std::memcpy(dst, src, copyLen);
        dst[copyLen] = '\0';
    }
    return static_cast<LRESULT>(len + 1);
}

} // anonymous namespace

// ============================================================================
// DLL Entry Point
// ============================================================================
BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID /*lpvReserved*/) {
    if (fdwReason == DLL_PROCESS_ATTACH) {
        g_hInst = hinstDLL;
        DisableThreadLibraryCalls(hinstDLL);
    }
    return TRUE;
}

// ============================================================================
// Official EmEditor Plug-in Exports (exports.def @1 .. @7)
// ============================================================================
extern "C" void __stdcall OnCommand(HWND hwndView) {
    RunPluginConversion(hwndView);
}

extern "C" BOOL __stdcall QueryStatus(HWND hwndView, LPBOOL pbChecked) {
    RememberEditorHwnd(hwndView);
    if (pbChecked) *pbChecked = FALSE;
    return (hwndView && IsWindow(hwndView)) ? TRUE : FALSE;
}

extern "C" void __stdcall OnEvents(HWND hwndView, UINT /*nEvent*/, LPARAM /*lParam*/) {
    RememberEditorHwnd(hwndView);
}

extern "C" UINT __stdcall GetMenuTextID() {
    return IDS_MENU_TEXT;
}

extern "C" UINT __stdcall GetStatusMessageID() {
    return IDS_STATUS_MESSAGE;
}

extern "C" UINT __stdcall GetBitmapID() {
    return IDB_ICON_16;
}

extern "C" LRESULT __stdcall PlugInProc(HWND hwnd, UINT nMsg, WPARAM wParam, LPARAM lParam) {
    switch (nMsg) {
    case EP_GET_NAMEW:
        return CopyStringW(reinterpret_cast<LPWSTR>(lParam), static_cast<size_t>(wParam),
                           kIsT2S ? L"OpenCC T2S" : L"OpenCC S2T");
    case EP_GET_NAMEA:
        return CopyStringA(reinterpret_cast<LPSTR>(lParam), static_cast<size_t>(wParam),
                           kIsT2S ? "OpenCC T2S" : "OpenCC S2T");
    case EP_GET_VERSIONW:
        return CopyStringW(reinterpret_cast<LPWSTR>(lParam), static_cast<size_t>(wParam), kPluginVersionW);
    case EP_GET_VERSIONA:
        return CopyStringA(reinterpret_cast<LPSTR>(lParam), static_cast<size_t>(wParam), kPluginVersionA);
    case EP_GET_MENU_TEXT:
        return CopyStringW(reinterpret_cast<LPWSTR>(lParam), static_cast<size_t>(wParam),
                           kIsT2S ? L"OpenCC 繁(台)轉簡 (T2S)" : L"OpenCC 簡轉繁(台) (S2T)");
    case EP_GET_STATUS_MESSAGE:
        return CopyStringW(reinterpret_cast<LPWSTR>(lParam), static_cast<size_t>(wParam),
                           kIsT2S ? L"OpenCC Plugin: Traditional (TW) to Simplified (Ctrl: Jieba, Alt: skip TW, Shift: Standard)"
                                  : L"OpenCC Plugin: Simplified to Traditional (TW) (Ctrl: Jieba, Alt: skip TW, Shift: Standard)");
    case EP_GET_BITMAP:
        if (wParam & BITMAP_LARGE) {
            return LoadHighResIconPref(nullptr) ? IDB_ICON_48 : IDB_ICON_24;
        }
        return IDB_ICON_16;
    case EP_GET_MASK:
        return (wParam & BITMAP_24BIT_COLOR) ? RGB(255, 0, 255) : 0;
    case EP_GET_INFO:
        switch (wParam) {
        case EPGI_ALLOW_OPEN_SAME_GROUP:    return TRUE;
        case EPGI_ALLOW_MULTIPLE_INSTANCES: return TRUE;
        case EPGI_SUPPORT_EE_PRO:           return TRUE;
        case EPGI_USE_CUSTOM_BAR:           return FALSE;
        default:                            return 0;
        }
    case EP_QUERY_PROPERTIES:
        return TRUE;
    case EP_SET_PROPERTIES: {
        PropsDlgCtx ctx;
        ctx.hwndEditor = g_hwndEmEditor.load(std::memory_order_relaxed);
        ctx.langId = QueryUiLangId(ctx.hwndEditor);
        ctx.highResIcon = LoadHighResIconPref(ctx.hwndEditor);
        DialogBoxParamW(g_hInst, MAKEINTRESOURCEW(IDD_PROPERTIES), hwnd,
                        PropertiesDlgProc, reinterpret_cast<LPARAM>(&ctx));
        return TRUE;
    }
    case EP_QUERY_UNINSTALL:
        return UNINSTALL_SIMPLE_DELETE;
    default:
        return 0;
    }
}
