// ============================================================================
// OpenCC_Plugin.cpp — Minimal Native Windows x64 EmEditor Plug-in (C++17)
// Official EmEditor Plug-in SDK v26.5.0 (plugin.h / exports.def)
// Version: 0.0.8.2
//
// Compile with:
//   -DOPENCC_MODE_T2S  -> builds OpenCC_T2S.dll (Traditional TW -> Simplified)
//   -DOPENCC_MODE_S2T  -> builds OpenCC_S2T.dll (Simplified -> Traditional TW)
//
// Modifier Keys (captured immediately on click):
//   - Normal click : Execute TW2S / S2TW (built-in + newer dictionary/*.txt)
//   - Ctrl + click : Enable official standard cppjieba (if dictionary/jieba.dict.utf8
//                    or dict.txt.big is present; otherwise runs normal FMM)
//   - Alt  + click : Skip TWVariants & regional phrases (pure T2S / S2T; priority over Shift)
//   - Shift+ click : Enable regional vocabulary (TW2SP / S2TWP via TWPhrasesRev / TWPhrases)
//   - Caps Lock ON + Ctrl + click : Show Jieba segmentation (opt-in checkbox
//                    in Properties, both DLLs; limited to 10 lines / 200 chars)
//   - Ext chars    : (T2S only) tofu-risk extended chars (TSCharactersExt) via
//                    Properties checkbox, default OFF matching official OpenCC
//
// Supported Selection Modes (100% in-process, zero clipboard!):
//   - Standard stream / line selection (small & 1GB+ huge files, chunked bottom-to-top)
//   - Multi-selection (Ctrl, SEL_TYPE_MULTI)
//   - Vertical / Box selection (Alt, SEL_TYPE_BOX)
//   - Filter mode (visible lines mapped to logical UTF-16 coordinates)
//   - CSV mode (regular bulk + irregular surgical GetCell/SetCell + cell-bar refresh)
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

static constexpr const wchar_t* kPluginVersionW = L"0.0.8.2";
static constexpr const char*    kPluginVersionA = "0.0.8.2";
static constexpr const wchar_t* kGithubUrl      = L"https://github.com/skyuns/EmEditor-OpenCC-Plugin";
static constexpr const wchar_t* kRegValueNormalizeCompat = L"NormalizeCompat";
static constexpr const wchar_t* kRegValueUseCustomDict   = L"UseCustomDict";
static constexpr const wchar_t* kRegValueUseAllThreads   = L"UseAllThreads";
static constexpr const wchar_t* kRegValueCapsSegment     = L"CapsLockSegmentDisplay";
static constexpr const wchar_t* kRegValueConversionMode  = L"ConversionMode";
static constexpr const wchar_t* kRegValueVersion         = L"Version";
#ifdef OPENCC_MODE_T2S
static constexpr const wchar_t* kRegValuePreferBigJieba  = L"PreferBigJieba";
static constexpr const wchar_t* kRegValueEnableExtChars  = L"EnableExtChars";
#endif

#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <shellapi.h>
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
#include <new>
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

#define IDR_DICT_PHRASES            301
#define IDR_DICT_CHARS              302
#define IDR_DICT_TW_VAR             303
#define IDR_DICT_TW_VAR_PHRASES     304
#define IDR_DICT_TW_VAR_REV_PHRASES 305
#define IDR_DICT_ST_REGIONAL        306
#define IDR_DICT_TW_PHRASES         307
#define IDR_DICT_TW_PHRASES_REV     308
#define IDR_MACRO_LOGIC             309
#define IDR_MACRO_BLOCK_B           310
#define IDR_MACRO_BLOCK_E           311
#define IDR_MACRO_TWP_BLOCK_B       312

#define IDD_PROPERTIES              401
#define IDC_CHK_ENABLE_EXT          1002
#define IDC_CHK_NORMALIZE_COMPAT    1003
#define IDC_CHK_USE_CUSTOM_DICT     1004
#define IDC_CHK_PREFER_BIG_JIEBA    1005
#define IDC_GRP_USAGE               1010
#define IDC_LV_SHORTCUTS            1011
#define IDC_GRP_OPTIONS             1012
#define IDC_GRP_DICTS               1013
#define IDC_LV_DICTS                1014
#define IDC_LBL_VERSION             1015
#define IDC_LNK_GITHUB              1016
#define IDC_LBL_THREADS             1017
#define IDC_CMB_THREADS             1018
#define IDC_CHK_CAPS_SEGMENT        1006
#define IDC_RAD_MODE_OFFICIAL       1007
#define IDC_RAD_MODE_STANDARD       1008
#define IDC_RAD_MODE_MACRO          1009

namespace {

HINSTANCE g_hInst = nullptr;
std::atomic<bool> g_pinned{ false };
std::atomic<HWND> g_hwndEmEditor{ nullptr };
std::atomic<int>  g_normalizeCompatCache{ -1 }; // -1=unloaded, 0=skip compat, 1=normalize (default)
std::atomic<int>  g_useCustomDictCache{ -1 };   // -1=unloaded, 0=OFF (default), 1=load custom dicts
std::atomic<int>  g_useAllThreadsCache{ -1 };   // -1=unloaded, 0=cores-2 (default), 1=all cores
std::atomic<int>  g_capsSegmentCache{ -1 };     // -1=unloaded, 0=OFF (default), 1=CapsLock shows Jieba segments
std::atomic<int>  g_conversionModeCache{ -1 };  // -1=unloaded, 0=Align OpenCC (default), 1=Standard, 2=Macro Logic
std::atomic<bool> g_versionChecked{ false };
#ifdef OPENCC_MODE_T2S
std::atomic<int>  g_preferBigJiebaCache{ -1 };  // -1=unloaded, 0=jieba.dict.utf8 first (default), 1=dict.txt.big first
std::atomic<int>  g_enableExtCache{ -1 };       // -1=unloaded, 0=Ext OFF (default), 1=Ext ON
#endif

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

void EnsurePrefsVersion(HWND hwndHint);
std::atomic<bool> g_prefCorruptWarned{ false };
std::atomic<bool> g_prefCorruptPending{ false };

void SaveBoolPref(HWND hwndHint, const wchar_t* valueName, bool enabled, std::atomic<int>& cache);

bool LoadBoolPref(HWND hwndHint, const wchar_t* valueName, bool defaultVal, std::atomic<int>& cache) {
    EnsurePrefsVersion(hwndHint);
    int cached = cache.load(std::memory_order_relaxed);
    if (cached >= 0) return (cached != 0);

    bool result = defaultVal;
    HWND eeHwnd = (hwndHint && IsWindow(hwndHint)) ? hwndHint : g_hwndEmEditor.load(std::memory_order_relaxed);
    bool loaded = false;
    bool corrupt = false;

    // Primary: EmEditor's native settings API (automatically chooses Registry or eePlugins.ini)
    if (eeHwnd && IsWindow(eeHwnd)) {
        DWORD dwVal = defaultVal ? 1u : 0u;
        DWORD dwSize = sizeof(dwVal);
        LRESULT rc = Editor_RegQueryValue(
            eeHwnd,
            EEREG_EMEDITORPLUGIN,
            kPluginSection,
            valueName,
            REG_DWORD,
            reinterpret_cast<BYTE*>(&dwVal),
            &dwSize,
            0
        );
        if (rc == ERROR_SUCCESS) {
            if (dwSize == sizeof(DWORD) && (dwVal == 0u || dwVal == 1u)) {
                result = (dwVal != 0u);
            } else {
                result = defaultVal;
                corrupt = true;
            }
            loaded = true;
        }
    }

    // Fallback: portable eePlugins.ini or HKCU registry
    if (!loaded) {
        std::wstring iniPath = GetPortablePluginsIniPath();
        if (!iniPath.empty()) {
            wchar_t sBuf[32] = {};
            GetPrivateProfileStringW(kPluginSection, valueName, L"", sBuf, 32, iniPath.c_str());
            if (sBuf[0] == L'\0') {
                result = defaultVal;
            } else if (std::wcscmp(sBuf, L"0") == 0) {
                result = false;
            } else if (std::wcscmp(sBuf, L"1") == 0) {
                result = true;
            } else {
                result = defaultVal;
                corrupt = true;
            }
        } else {
            std::wstring subKey = std::wstring(L"Software\\EmSoft\\EmEditorPlugIns\\") + kPluginSection;
            DWORD dwVal = defaultVal ? 1u : 0u;
            DWORD dwSize = sizeof(dwVal);
            LRESULT rc = RegGetValueW(HKEY_CURRENT_USER, subKey.c_str(), valueName,
                                      RRF_RT_REG_DWORD, nullptr, &dwVal, &dwSize);
            if (rc == ERROR_SUCCESS) {
                if (dwSize == sizeof(DWORD) && (dwVal == 0u || dwVal == 1u)) {
                    result = (dwVal != 0u);
                } else {
                    result = defaultVal;
                    corrupt = true;
                }
            }
        }
    }

    if (corrupt) {
        SaveBoolPref(hwndHint, valueName, defaultVal, cache);
        if (!g_prefCorruptWarned.exchange(true, std::memory_order_relaxed)) {
            g_prefCorruptPending.store(true, std::memory_order_relaxed);
        }
        return defaultVal;
    }

    cache.store(result ? 1 : 0, std::memory_order_relaxed);
    return result;
}

void SaveBoolPref(HWND hwndHint, const wchar_t* valueName, bool enabled, std::atomic<int>& cache) {
    DWORD dwVal = enabled ? 1u : 0u;
    HWND eeHwnd = (hwndHint && IsWindow(hwndHint)) ? hwndHint : g_hwndEmEditor.load(std::memory_order_relaxed);
    bool saved = false;

    if (eeHwnd && IsWindow(eeHwnd)) {
        LONG rc = Editor_RegSetValue(
            eeHwnd,
            EEREG_EMEDITORPLUGIN,
            kPluginSection,
            valueName,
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
            WritePrivateProfileStringW(kPluginSection, valueName, enabled ? L"1" : L"0", iniPath.c_str());
        } else {
            std::wstring subKey = std::wstring(L"Software\\EmSoft\\EmEditorPlugIns\\") + kPluginSection;
            HKEY hKey = nullptr;
            if (RegCreateKeyExW(HKEY_CURRENT_USER, subKey.c_str(), 0, nullptr, 0, KEY_SET_VALUE,
                                nullptr, &hKey, nullptr) == ERROR_SUCCESS) {
                RegSetValueExW(hKey, valueName, 0, REG_DWORD,
                               reinterpret_cast<const BYTE*>(&dwVal), sizeof(dwVal));
                RegCloseKey(hKey);
            }
        }
    }

    cache.store(enabled ? 1 : 0, std::memory_order_relaxed);
}

std::wstring LoadVersionPref(HWND hwndHint) {
    HWND eeHwnd = (hwndHint && IsWindow(hwndHint)) ? hwndHint : g_hwndEmEditor.load(std::memory_order_relaxed);
    wchar_t buf[64] = {};
    if (eeHwnd && IsWindow(eeHwnd)) {
        DWORD dwSize = sizeof(buf);
        if (Editor_RegQueryValue(eeHwnd, EEREG_EMEDITORPLUGIN, kPluginSection,
                                 kRegValueVersion, REG_SZ,
                                 reinterpret_cast<BYTE*>(buf), &dwSize, 0) == ERROR_SUCCESS) {
            return buf;
        }
        return L"";
    }
    std::wstring iniPath = GetPortablePluginsIniPath();
    if (!iniPath.empty()) {
        GetPrivateProfileStringW(kPluginSection, kRegValueVersion, L"", buf,
                                 static_cast<DWORD>(sizeof(buf) / sizeof(wchar_t)), iniPath.c_str());
        return buf;
    }
    std::wstring subKey = std::wstring(L"Software\\EmSoft\\EmEditorPlugIns\\") + kPluginSection;
    DWORD dwSize = sizeof(buf);
    if (RegGetValueW(HKEY_CURRENT_USER, subKey.c_str(), kRegValueVersion,
                     RRF_RT_REG_SZ, nullptr, buf, &dwSize) == ERROR_SUCCESS) {
        return buf;
    }
    return L"";
}

void SaveVersionPref(HWND hwndHint) {
    HWND eeHwnd = (hwndHint && IsWindow(hwndHint)) ? hwndHint : g_hwndEmEditor.load(std::memory_order_relaxed);
    DWORD bytes = static_cast<DWORD>((wcslen(kPluginVersionW) + 1) * sizeof(wchar_t));
    if (eeHwnd && IsWindow(eeHwnd)) {
        if (Editor_RegSetValue(eeHwnd, EEREG_EMEDITORPLUGIN, kPluginSection,
                               kRegValueVersion, REG_SZ,
                               reinterpret_cast<const BYTE*>(kPluginVersionW), bytes, 0) == ERROR_SUCCESS) {
            return;
        }
    }
    std::wstring iniPath = GetPortablePluginsIniPath();
    if (!iniPath.empty()) {
        WritePrivateProfileStringW(kPluginSection, kRegValueVersion, kPluginVersionW, iniPath.c_str());
        return;
    }
    std::wstring subKey = std::wstring(L"Software\\EmSoft\\EmEditorPlugIns\\") + kPluginSection;
    HKEY hKey = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, subKey.c_str(), 0, nullptr, 0, KEY_SET_VALUE,
                        nullptr, &hKey, nullptr) == ERROR_SUCCESS) {
        RegSetValueExW(hKey, kRegValueVersion, 0, REG_SZ,
                       reinterpret_cast<const BYTE*>(kPluginVersionW), bytes);
        RegCloseKey(hKey);
    }
}

void SaveIntPref(HWND hwndHint, const wchar_t* valueName, int val, std::atomic<int>& cache) {
    DWORD dwVal = static_cast<DWORD>(val);
    HWND eeHwnd = (hwndHint && IsWindow(hwndHint)) ? hwndHint : g_hwndEmEditor.load(std::memory_order_relaxed);
    bool saved = false;

    if (eeHwnd && IsWindow(eeHwnd)) {
        LONG rc = Editor_RegSetValue(
            eeHwnd,
            EEREG_EMEDITORPLUGIN,
            kPluginSection,
            valueName,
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
            wchar_t sBuf[32] = {};
            std::swprintf(sBuf, 32, L"%d", val);
            WritePrivateProfileStringW(kPluginSection, valueName, sBuf, iniPath.c_str());
        } else {
            std::wstring subKey = std::wstring(L"Software\\EmSoft\\EmEditorPlugIns\\") + kPluginSection;
            HKEY hKey = nullptr;
            if (RegCreateKeyExW(HKEY_CURRENT_USER, subKey.c_str(), 0, nullptr, 0, KEY_SET_VALUE,
                                nullptr, &hKey, nullptr) == ERROR_SUCCESS) {
                RegSetValueExW(hKey, valueName, 0, REG_DWORD,
                               reinterpret_cast<const BYTE*>(&dwVal), sizeof(dwVal));
                RegCloseKey(hKey);
            }
        }
    }

    cache.store(val, std::memory_order_relaxed);
}

int LoadIntPref(HWND hwndHint, const wchar_t* valueName, int defaultVal, int minVal, int maxVal,
                std::atomic<int>& cache) {
    EnsurePrefsVersion(hwndHint);
    int cached = cache.load(std::memory_order_relaxed);
    if (cached >= minVal && cached <= maxVal) return cached;

    int result = defaultVal;
    HWND eeHwnd = (hwndHint && IsWindow(hwndHint)) ? hwndHint : g_hwndEmEditor.load(std::memory_order_relaxed);
    bool loaded = false;
    bool corrupt = false;

    if (eeHwnd && IsWindow(eeHwnd)) {
        DWORD dwVal = static_cast<DWORD>(defaultVal);
        DWORD dwSize = sizeof(dwVal);
        LRESULT rc = Editor_RegQueryValue(
            eeHwnd,
            EEREG_EMEDITORPLUGIN,
            kPluginSection,
            valueName,
            REG_DWORD,
            reinterpret_cast<BYTE*>(&dwVal),
            &dwSize,
            0
        );
        if (rc == ERROR_SUCCESS) {
            if (dwSize == sizeof(DWORD) && dwVal >= static_cast<DWORD>(minVal) &&
                dwVal <= static_cast<DWORD>(maxVal)) {
                result = static_cast<int>(dwVal);
            } else {
                result = defaultVal;
                corrupt = true;
            }
            loaded = true;
        }
    }

    if (!loaded) {
        std::wstring iniPath = GetPortablePluginsIniPath();
        if (!iniPath.empty()) {
            wchar_t sBuf[32] = {};
            GetPrivateProfileStringW(kPluginSection, valueName, L"", sBuf, 32, iniPath.c_str());
            if (sBuf[0] == L'\0') {
                result = defaultVal;
            } else {
                wchar_t* endPtr = nullptr;
                long v = std::wcstol(sBuf, &endPtr, 10);
                if (endPtr && *endPtr == L'\0' && endPtr != sBuf && v >= minVal && v <= maxVal) {
                    result = static_cast<int>(v);
                } else {
                    result = defaultVal;
                    corrupt = true;
                }
            }
        } else {
            std::wstring subKey = std::wstring(L"Software\\EmSoft\\EmEditorPlugIns\\") + kPluginSection;
            DWORD dwVal = static_cast<DWORD>(defaultVal);
            DWORD dwSize = sizeof(dwVal);
            LRESULT rc = RegGetValueW(HKEY_CURRENT_USER, subKey.c_str(), valueName,
                                      RRF_RT_REG_DWORD, nullptr, &dwVal, &dwSize);
            if (rc == ERROR_SUCCESS) {
                if (dwSize == sizeof(DWORD) && dwVal >= static_cast<DWORD>(minVal) &&
                    dwVal <= static_cast<DWORD>(maxVal)) {
                    result = static_cast<int>(dwVal);
                } else {
                    result = defaultVal;
                    corrupt = true;
                }
            }
        }
    }

    if (corrupt) {
        SaveIntPref(hwndHint, valueName, defaultVal, cache);
        if (!g_prefCorruptWarned.exchange(true, std::memory_order_relaxed)) {
            g_prefCorruptPending.store(true, std::memory_order_relaxed);
        }
        return defaultVal;
    }

    cache.store(result, std::memory_order_relaxed);
    return result;
}

// On any version change (upgrade or downgrade), reset all options to
// defaults so stale settings from another build cannot carry over.
void EnsurePrefsVersion(HWND hwndHint) {
    bool expected = false;
    if (!g_versionChecked.compare_exchange_strong(expected, true)) return;
    if (LoadVersionPref(hwndHint) == kPluginVersionW) return;
    SaveBoolPref(hwndHint, kRegValueNormalizeCompat, true, g_normalizeCompatCache);
    SaveBoolPref(hwndHint, kRegValueUseCustomDict, false, g_useCustomDictCache);
    SaveBoolPref(hwndHint, kRegValueUseAllThreads, false, g_useAllThreadsCache);
    SaveBoolPref(hwndHint, kRegValueCapsSegment, false, g_capsSegmentCache);
    SaveIntPref(hwndHint, kRegValueConversionMode, 0, g_conversionModeCache);
#ifdef OPENCC_MODE_T2S
    SaveBoolPref(hwndHint, kRegValuePreferBigJieba, false, g_preferBigJiebaCache);
    SaveBoolPref(hwndHint, kRegValueEnableExtChars, false, g_enableExtCache);
#endif
    SaveVersionPref(hwndHint);
}

inline bool LoadNormalizeCompatPref(HWND hwndHint) {
    return LoadBoolPref(hwndHint, kRegValueNormalizeCompat, true, g_normalizeCompatCache);
}

inline void SaveNormalizeCompatPref(HWND hwndHint, bool enabled) {
    SaveBoolPref(hwndHint, kRegValueNormalizeCompat, enabled, g_normalizeCompatCache);
}

inline bool LoadUseCustomDictPref(HWND hwndHint) {
    return LoadBoolPref(hwndHint, kRegValueUseCustomDict, false, g_useCustomDictCache);
}

inline void SaveUseCustomDictPref(HWND hwndHint, bool enabled) {
    SaveBoolPref(hwndHint, kRegValueUseCustomDict, enabled, g_useCustomDictCache);
}

inline bool LoadUseAllThreadsPref(HWND hwndHint) {
    return LoadBoolPref(hwndHint, kRegValueUseAllThreads, false, g_useAllThreadsCache);
}

inline void SaveUseAllThreadsPref(HWND hwndHint, bool enabled) {
    SaveBoolPref(hwndHint, kRegValueUseAllThreads, enabled, g_useAllThreadsCache);
}

int DetectLogicalProcessors() {
    SYSTEM_INFO sysInfo = {};
    GetSystemInfo(&sysInfo);
    int n = static_cast<int>(sysInfo.dwNumberOfProcessors);
    return (n < 1) ? 1 : n;
}

int ComputeThreadCount(bool useAllThreads) {
    int logical = DetectLogicalProcessors();
    if (useAllThreads) return std::max(1, logical);
    return std::max(1, std::min(logical, std::max(2, logical - 2)));
}

inline bool LoadCapsSegmentPref(HWND hwndHint) {
    return LoadBoolPref(hwndHint, kRegValueCapsSegment, false, g_capsSegmentCache);
}

inline void SaveCapsSegmentPref(HWND hwndHint, bool enabled) {
    SaveBoolPref(hwndHint, kRegValueCapsSegment, enabled, g_capsSegmentCache);
}

inline int LoadConversionModePref(HWND hwndHint) {
    return LoadIntPref(hwndHint, kRegValueConversionMode, 0, 0, 2, g_conversionModeCache);
}

inline void SaveConversionModePref(HWND hwndHint, int mode) {
    if (mode < 0 || mode > 2) mode = 0;
    SaveIntPref(hwndHint, kRegValueConversionMode, mode, g_conversionModeCache);
}

#ifdef OPENCC_MODE_T2S
inline bool LoadPreferBigJiebaPref(HWND hwndHint) {
    return LoadBoolPref(hwndHint, kRegValuePreferBigJieba, false, g_preferBigJiebaCache);
}

inline void SavePreferBigJiebaPref(HWND hwndHint, bool enabled) {
    SaveBoolPref(hwndHint, kRegValuePreferBigJieba, enabled, g_preferBigJiebaCache);
}

inline bool LoadEnableExtPref(HWND hwndHint) {
    return LoadBoolPref(hwndHint, kRegValueEnableExtChars, false, g_enableExtCache);
}

inline void SaveEnableExtPref(HWND hwndHint, bool enabled) {
    SaveBoolPref(hwndHint, kRegValueEnableExtChars, enabled, g_enableExtCache);
}
#endif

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
    bool normalizeCompat;
    bool useCustomDict;
    bool savedUseCustomDict;
    bool useAllThreads;
    bool preferBigJieba;
    bool enableExtChars;
    bool capsSegmentDisplay;
    int conversionMode; // 0=Align OpenCC (default), 1=Standard, 2=Macro Logic
    HFONT hLinkFont = nullptr;
    HICON hTitleIconSmall = nullptr;
    HICON hTitleIconBig = nullptr;
};

void PopulateTwoColListView(HWND hLv,
                            HWND hwndEditor,
                            const wchar_t* col0Title,
                            const wchar_t* col1Title,
                            int col0Pct,
                            bool /*reserveVScroll*/,
                            const std::vector<std::pair<const wchar_t*, const wchar_t*>>& rows) {
    if (!hLv || !IsWindow(hLv)) return;

    SendMessageW(hLv, LVM_SETEXTENDEDLISTVIEWSTYLE,
                 LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER,
                 LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);

    RECT rc = {};
    GetClientRect(hLv, &rc);
    int availW = std::max<int>(100, static_cast<int>(rc.right - rc.left) - 2);
    int w0 = (availW * col0Pct) / 100;
    int w1 = std::max<int>(60, availW - w0);

    LVCOLUMNW col = {};
    col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
    col.cx = w0;
    col.iSubItem = 0;
    col.pszText = const_cast<LPWSTR>(col0Title);
    SendMessageW(hLv, LVM_INSERTCOLUMNW, 0, reinterpret_cast<LPARAM>(&col));

    col.cx = w1;
    col.iSubItem = 1;
    col.pszText = const_cast<LPWSTR>(col1Title);
    SendMessageW(hLv, LVM_INSERTCOLUMNW, 1, reinterpret_cast<LPARAM>(&col));

    for (size_t i = 0; i < rows.size(); ++i) {
        LVITEMW item = {};
        item.mask = LVIF_TEXT;
        item.iItem = static_cast<int>(i);
        item.iSubItem = 0;
        item.pszText = const_cast<LPWSTR>(rows[i].first);
        int idx = static_cast<int>(SendMessageW(hLv, LVM_INSERTITEMW, 0, reinterpret_cast<LPARAM>(&item)));
        if (idx >= 0) {
            LVITEMW sub = {};
            sub.iSubItem = 1;
            sub.pszText = const_cast<LPWSTR>(rows[i].second);
            SendMessageW(hLv, LVM_SETITEMTEXTW, static_cast<WPARAM>(idx), reinterpret_cast<LPARAM>(&sub));
        }
    }

    // Re-query client rect after inserting all rows (excludes vertical scrollbar if one appeared)
    GetClientRect(hLv, &rc);
    availW = std::max<int>(100, static_cast<int>(rc.right - rc.left) - 2);
    w0 = (availW * col0Pct) / 100;
    w1 = std::max<int>(60, availW - w0);
    SendMessageW(hLv, LVM_SETCOLUMNWIDTH, 0, static_cast<LPARAM>(w0));
    SendMessageW(hLv, LVM_SETCOLUMNWIDTH, 1, static_cast<LPARAM>(w1));

    if (hwndEditor && IsWindow(hwndEditor)) {
        Editor_Info(hwndEditor, EI_INIT_LISTVIEW, reinterpret_cast<LPARAM>(hLv));
    }
}


// Build an HICON from a toolbar bitmap resource (magenta = transparent),
// for the properties dialog title bar: [繁] OpenCC S2T / [簡] OpenCC T2S.
HICON MakeIconFromBitmapResource(UINT resId) {
    HBITMAP hBmp = LoadBitmapW(g_hInst, MAKEINTRESOURCEW(resId));
    if (!hBmp) return nullptr;
    BITMAP bm = {};
    if (!GetObjectW(hBmp, sizeof(bm), &bm) || bm.bmWidth <= 0 || bm.bmHeight <= 0) {
        DeleteObject(hBmp);
        return nullptr;
    }
    const int w = bm.bmWidth, h = bm.bmHeight;
    HDC hdc = GetDC(nullptr);
    HDC hdcMem = hdc ? CreateCompatibleDC(hdc) : nullptr;
    HBITMAP hMask = CreateBitmap(w, h, 1, 1, nullptr);
    HICON hIcon = nullptr;
    if (hdcMem && hMask) {
        HGDIOBJ hOldBmp = SelectObject(hdcMem, hBmp);
        HDC hdcMask = CreateCompatibleDC(hdc);
        if (hdcMask) {
            HGDIOBJ hOldMask = SelectObject(hdcMask, hMask);
            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < w; ++x) {
                    const bool transparent = GetPixel(hdcMem, x, y) == RGB(255, 0, 255);
                    SetPixel(hdcMask, x, y, transparent ? RGB(255, 255, 255) : RGB(0, 0, 0));
                }
            }
            SelectObject(hdcMask, hOldMask);
            DeleteDC(hdcMask);
            ICONINFO ii = {};
            ii.fIcon = TRUE;
            ii.hbmMask = hMask;
            ii.hbmColor = hBmp;
            hIcon = CreateIconIndirect(&ii);
        }
        SelectObject(hdcMem, hOldBmp);
    }
    if (hdcMem) DeleteDC(hdcMem);
    if (hdc) ReleaseDC(nullptr, hdc);
    if (hMask) DeleteObject(hMask);
    DeleteObject(hBmp);
    return hIcon;
}

INT_PTR CALLBACK PropertiesDlgProc(HWND hDlg, UINT uMsg, WPARAM wParam, LPARAM lParam) {
    switch (uMsg) {
    case WM_INITDIALOG: {
        PropsDlgCtx* ctx = reinterpret_cast<PropsDlgCtx*>(lParam);
        SetWindowLongPtrW(hDlg, DWLP_USER, reinterpret_cast<LONG_PTR>(ctx));
        if (ctx) {
            const UINT lid = ctx->langId;
            const wchar_t* title = kIsT2S
                ? PickLang(lid, L"OpenCC T2S - Properties", L"OpenCC T2S - 屬性與操作說明", L"OpenCC T2S - 属性与操作说明")
                : PickLang(lid, L"OpenCC S2T - Properties", L"OpenCC S2T - 屬性與操作說明", L"OpenCC S2T - 属性与操作说明");
            SetWindowTextW(hDlg, title);

            ctx->hTitleIconSmall = MakeIconFromBitmapResource(IDB_ICON_16);
            ctx->hTitleIconBig = MakeIconFromBitmapResource(IDB_ICON_24);
            if (ctx->hTitleIconSmall) {
                SendMessageW(hDlg, WM_SETICON, ICON_SMALL,
                             reinterpret_cast<LPARAM>(ctx->hTitleIconSmall));
            }
            if (ctx->hTitleIconBig) {
                SendMessageW(hDlg, WM_SETICON, ICON_BIG,
                             reinterpret_cast<LPARAM>(ctx->hTitleIconBig));
            }
            SetDlgItemTextW(hDlg, IDC_GRP_USAGE, PickLang(
                lid,
                L"Usage (Toolbar Click)",
                L"操作方式 (點擊工具列按鈕)",
                L"操作方式 (点击工具栏按钮)"
            ));
            SetDlgItemTextW(hDlg, IDC_GRP_OPTIONS, PickLang(
                lid,
                L"Options",
                L"選項",
                L"选项"
            ));
            SetDlgItemTextW(hDlg, IDC_GRP_DICTS, PickLang(
                lid,
                L"External Dictionaries (optional, under dictionary\\)",
                L"外部詞庫說明 (皆選配，請放於與 DLL 同資料夾的 dictionary\\)",
                L"外部词库说明 (皆选配，请放于与 DLL 同文件夹的 dictionary\\)"
            ));
            SetDlgItemTextW(hDlg, IDC_LBL_VERSION, L"OpenCC Plugin v0.0.8.2");
            SetDlgItemTextW(hDlg, IDC_LNK_GITHUB, L"GitHub");
            SetDlgItemTextW(hDlg, IDC_LBL_THREADS, PickLang(lid, L"Threads:", L"執行緒：", L"线程："));
            {
                const int autoN = ComputeThreadCount(false);
                const int allN  = ComputeThreadCount(true);
                wchar_t autoBuf[64] = {};
                wchar_t allBuf[64]  = {};
                std::swprintf(autoBuf, 64, PickLang(lid,
                    L"Auto (Cores - 2: %d)",
                    L"自動 (核心 - 2：%d)",
                    L"自动 (核心 - 2：%d)"), autoN);
                std::swprintf(allBuf, 64, PickLang(lid,
                    L"All Cores (%d)",
                    L"全核心 (%d)",
                    L"全核心 (%d)"), allN);
                HWND hCmb = GetDlgItem(hDlg, IDC_CMB_THREADS);
                if (hCmb) {
                    SendMessageW(hCmb, CB_RESETCONTENT, 0, 0);
                    SendMessageW(hCmb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(autoBuf));
                    SendMessageW(hCmb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(allBuf));
                    SendMessageW(hCmb, CB_SETCURSEL, ctx->useAllThreads ? 1 : 0, 0);
                }
            }
            HWND hLblVer = GetDlgItem(hDlg, IDC_LBL_VERSION);
            HWND hLnkGh = GetDlgItem(hDlg, IDC_LNK_GITHUB);
            if (hLblVer && hLnkGh) {
                HFONT hBaseFont = reinterpret_cast<HFONT>(SendMessageW(hLblVer, WM_GETFONT, 0, 0));
                if (hBaseFont) {
                    LOGFONTW lf = {};
                    if (GetObjectW(hBaseFont, sizeof(lf), &lf) > 0) {
                        lf.lfUnderline = TRUE;
                        ctx->hLinkFont = CreateFontIndirectW(&lf);
                        if (ctx->hLinkFont) {
                            SendMessageW(hLnkGh, WM_SETFONT, reinterpret_cast<WPARAM>(ctx->hLinkFont), TRUE);
                        }
                    }
                }
            }

            SetDlgItemTextW(hDlg, IDC_CHK_NORMALIZE_COMPAT, PickLang(
                lid,
                L"CJK compat norm (default ON)",
                L"啟用 CJK 相容漢字正規化 (預設開啟)",
                L"启用 CJK 兼容汉字归一化 (默认开启)"
            ));
            CheckDlgButton(hDlg, IDC_CHK_NORMALIZE_COMPAT, ctx->normalizeCompat ? BST_CHECKED : BST_UNCHECKED);

            SetDlgItemTextW(hDlg, IDC_CHK_USE_CUSTOM_DICT, PickLang(
                lid,
                L"Enable custom dicts (default OFF)",
                L"啟用客製化詞庫 (預設關閉)",
                L"启用定制化词库 (默认关闭)"
            ));
            CheckDlgButton(hDlg, IDC_CHK_USE_CUSTOM_DICT, ctx->useCustomDict ? BST_CHECKED : BST_UNCHECKED);

#ifdef OPENCC_MODE_T2S
            SetDlgItemTextW(hDlg, IDC_CHK_PREFER_BIG_JIEBA, PickLang(
                lid,
                L"Prefer dict.txt.big for Jieba (default OFF)",
                L"優先載入 dict.txt.big 結巴詞典 (預設關閉)",
                L"优先加载 dict.txt.big 结巴词典 (默认关闭)"
            ));
            CheckDlgButton(hDlg, IDC_CHK_PREFER_BIG_JIEBA, ctx->preferBigJieba ? BST_CHECKED : BST_UNCHECKED);

            SetDlgItemTextW(hDlg, IDC_CHK_ENABLE_EXT, PickLang(
                lid,
                L"Enable tofu-risk Ext chars (default OFF)",
                L"啟用豆腐擴充字 (預設關閉)",
                L"启用豆腐扩展字 (默认关闭)"
            ));
            CheckDlgButton(hDlg, IDC_CHK_ENABLE_EXT, ctx->enableExtChars ? BST_CHECKED : BST_UNCHECKED);
#endif
            SetDlgItemTextW(hDlg, IDC_CHK_CAPS_SEGMENT, PickLang(
                lid,
                L"Caps Lock shows Jieba segmentation (default OFF)",
                L"開啟 Caps Lock 來顯示結巴分詞 (預設關閉)",
                L"开启 Caps Lock 来显示结巴分词 (默认关闭)"
            ));
            CheckDlgButton(hDlg, IDC_CHK_CAPS_SEGMENT, ctx->capsSegmentDisplay ? BST_CHECKED : BST_UNCHECKED);

            SetDlgItemTextW(hDlg, IDC_RAD_MODE_OFFICIAL, PickLang(
                lid,
                L"Align OpenCC (default)",
                L"對齊 OpenCC (預設)",
                L"对齐 OpenCC (默认)"
            ));
            SetDlgItemTextW(hDlg, IDC_RAD_MODE_STANDARD, PickLang(
                lid,
                L"Standard",
                L"外掛標準",
                L"插件标准"
            ));
            SetDlgItemTextW(hDlg, IDC_RAD_MODE_MACRO, PickLang(
                lid,
                L"Macro Logic",
                L"巨集邏輯",
                L"宏逻辑"
            ));
            CheckRadioButton(hDlg, IDC_RAD_MODE_OFFICIAL, IDC_RAD_MODE_MACRO,
                             IDC_RAD_MODE_OFFICIAL + ctx->conversionMode);
            {
                HWND hChkCustom = GetDlgItem(hDlg, IDC_CHK_USE_CUSTOM_DICT);
                if (ctx->conversionMode == 2) {
                    CheckDlgButton(hDlg, IDC_CHK_USE_CUSTOM_DICT, BST_CHECKED);
                    if (hChkCustom) EnableWindow(hChkCustom, FALSE);
                } else {
                    if (hChkCustom) EnableWindow(hChkCustom, TRUE);
                    CheckDlgButton(hDlg, IDC_CHK_USE_CUSTOM_DICT,
                                   ctx->savedUseCustomDict ? BST_CHECKED : BST_UNCHECKED);
                }
            }
            SetDlgItemTextW(hDlg, IDOK, PickLang(lid, L"OK", L"確定", L"确定"));
            SetDlgItemTextW(hDlg, IDCANCEL, PickLang(lid, L"Cancel", L"取消", L"取消"));

            // Apply EmEditor Very Dark theme to dialog BEFORE initializing ListViews
            if (ctx->hwndEditor && IsWindow(ctx->hwndEditor)) {
                Editor_Info(ctx->hwndEditor, EI_WM_INITDIALOG, reinterpret_cast<LPARAM>(hDlg));
            }

            // Populate Shortcut ListView
            std::vector<std::pair<const wchar_t*, const wchar_t*>> shortcutRows;
            if (lid == 1028 || lid == 3076 || lid == 5124) {
                if (kIsT2S) {
                    shortcutRows = {
                        { L"直接點擊",     L"執行繁簡轉換 (TW2S；內建基準 + 較新官方覆寫)" },
                        { L"Ctrl + 點擊",  L"啟用結巴分詞 (需於 dictionary\\ 放置詞庫)" },
                        { L"Shift + 點擊", L"轉換地域用詞 (TW2SP；同時按 Alt 時由 Alt 優先而略過)" },
                        { L"Alt + 點擊",   L"略過台灣字形 (純 T2S，優先於 Shift)" },
                        { L"開啟 Caps Lock", L"顯示結巴分詞 (需勾選選項，搭配 Ctrl + 點擊；限 10 行／200 字元內)" }
                    };
                } else {
                    shortcutRows = {
                        { L"直接點擊",     L"執行繁簡轉換 (S2TW；內建基準 + 較新官方覆寫)" },
                        { L"Ctrl + 點擊",  L"啟用結巴分詞 (需於 dictionary\\ 放置詞庫)" },
                        { L"Shift + 點擊", L"轉換地域用詞 (S2TWP；同時按 Alt 時由 Alt 優先而略過)" },
                        { L"Alt + 點擊",   L"略過台灣字形 (純 S2T，優先於 Shift)" },
                        { L"開啟 Caps Lock", L"顯示結巴分詞 (需勾選選項，搭配 Ctrl + 點擊；限 10 行／200 字元內)" }
                    };
                }
            } else if (lid == 2052 || lid == 4100) {
                if (kIsT2S) {
                    shortcutRows = {
                        { L"直接点击",     L"执行繁简转换 (TW2S；内置基准 + 较新官方覆盖)" },
                        { L"Ctrl + 点击",  L"启用结巴分词 (需于 dictionary\\ 放置词库)" },
                        { L"Shift + 点击", L"转换地域用词 (TW2SP；同时按 Alt 时由 Alt 优先而略过)" },
                        { L"Alt + 点击",   L"略过台湾字形 (纯 T2S，优先于 Shift)" },
                        { L"开启 Caps Lock", L"显示结巴分词 (需勾选选项，搭配 Ctrl + 点击；限 10 行／200 字符内)" }
                    };
                } else {
                    shortcutRows = {
                        { L"直接点击",     L"执行繁简转换 (S2TW；内置基准 + 较新官方覆盖)" },
                        { L"Ctrl + 点击",  L"启用结巴分词 (需于 dictionary\\ 放置词库)" },
                        { L"Shift + 点击", L"转换地域用词 (S2TWP；同时按 Alt 时由 Alt 优先而略过)" },
                        { L"Alt + 点击",   L"略过台湾字形 (纯 S2T，优先于 Shift)" },
                        { L"开启 Caps Lock", L"显示结巴分词 (需勾选选项，搭配 Ctrl + 点击；限 10 行／200 字符内)" }
                    };
                }
            } else {
                if (kIsT2S) {
                    shortcutRows = {
                        { L"Click",         L"Convert Trad to Simp (TW2S; built-in + newer official dicts)" },
                        { L"Ctrl + Click",  L"Enable Jieba segmentation (requires dict in dictionary\\)" },
                        { L"Shift + Click", L"Convert regional idioms (TW2SP; Alt overrides Shift)" },
                        { L"Alt + Click",   L"Skip TW variants (pure T2S; overrides Shift)" },
                        { L"Caps Lock ON", L"Show Jieba segmentation (opt-in; use with Ctrl + Click; max 10 lines / 200 chars)" }
                    };
                } else {
                    shortcutRows = {
                        { L"Click",         L"Convert Simp to Trad (S2TW; built-in + newer official dicts)" },
                        { L"Ctrl + Click",  L"Enable Jieba segmentation (requires dict in dictionary\\)" },
                        { L"Shift + Click", L"Convert regional idioms (S2TWP; Alt overrides Shift)" },
                        { L"Alt + Click",   L"Skip TW variants (pure S2T; overrides Shift)" },
                        { L"Caps Lock ON", L"Show Jieba segmentation (opt-in; use with Ctrl + Click; max 10 lines / 200 chars)" }
                    };
                }
            }
            PopulateTwoColListView(
                GetDlgItem(hDlg, IDC_LV_SHORTCUTS),
                ctx->hwndEditor,
                PickLang(lid, L"Shortcut", L"按鍵組合", L"按键组合"),
                PickLang(lid, L"Description", L"描述", L"描述"),
                22,
                false,
                shortcutRows
            );

            // Populate External Dictionaries ListView
            std::vector<std::pair<const wchar_t*, const wchar_t*>> dictRows;
            if (lid == 1028 || lid == 3076 || lid == 5124) {
                if (kIsT2S) {
                    dictRows = {
                        { L"TSPhrases.txt",                    L"[官方覆寫] 繁轉簡短語 (新於 DLL 時生效)" },
                        { L"TSCharacters.txt",                 L"[官方覆寫] 繁轉簡單字 (含擴充候選，新於 DLL 時生效)" },
                        { L"TWVariants.txt",                   L"[官方覆寫] 台灣標準異體字 (新於 DLL 時生效)" },
                        { L"TWVariantsRevPhrases.txt",         L"[官方覆寫] 台灣異體字反向防護短語 (新於 DLL 時生效)" },
                        { L"TWPhrasesRev.txt",                 L"[官方覆寫] 台灣慣用詞反向表 (Shift / TW2SP)" },
                        { L"CJK_Compatibility_Ideographs.txt", L"[官方覆寫] CJK 相容漢字正規化 (存在即覆寫)" },
                        { L"T2SrawPhraseExpandedData.txt",     L"[客製・區塊 B] 優先覆寫官方主詞庫 (需勾選客製)" },
                        { L"T2SrawExceptionData.txt",          L"[客製・區塊 E] 最高優先鎖定最終輸出 (需勾選客製)" },
                        { L"jieba.dict.utf8",                  L"[結巴詞庫] 結巴詞典 (預設載入，缺則用 dict.txt.big)" },
                        { L"hmm_model.utf8",                   L"[結巴詞庫] 未登錄詞 HMM 隱馬可夫模型" },
                        { L"user.dict.utf8",                   L"[結巴詞庫] 使用者自訂分詞詞典" },
                        { L"dict.txt.big",                     L"[結巴詞庫] 繁簡通用結巴詞典 (建議 T2S 優先載入)" }
                    };
                } else {
                    dictRows = {
                        { L"STPhrases.txt",                              L"[官方覆寫] 簡轉繁主短語 (新於 DLL 時生效)" },
                        { L"STPhrases_GeneratedFromRegionalPhrases.txt", L"[官方覆寫] 區域詞衍生防護短語 (新於 DLL 時生效)" },
                        { L"STCharacters.txt",                           L"[官方覆寫] 簡轉繁單字 (新於 DLL 時生效)" },
                        { L"TWVariants.txt",                             L"[官方覆寫] 台灣標準異體字 (新於 DLL 時生效)" },
                        { L"TWVariantsPhrases.txt",                      L"[官方覆寫] 台灣異體字正向防護短語 (新於 DLL 時生效)" },
                        { L"TWPhrases.txt",                              L"[官方覆寫] 台灣慣用詞表 (Shift / S2TWP)" },
                        { L"CJK_Compatibility_Ideographs.txt",           L"[官方覆寫] CJK 相容漢字正規化 (存在即覆寫)" },
                        { L"S2TrawPhraseExpandedData.txt",               L"[客製・區塊 B] 優先覆寫官方主詞庫 (需勾選客製)" },
                        { L"S2TrawExceptionData.txt",                    L"[客製・區塊 E] 最高優先鎖定最終輸出 (需勾選客製)" },
                        { L"jieba.dict.utf8",                            L"[結巴詞庫] 結巴詞典 (預設載入，缺則用 dict.txt.big)" },
                        { L"hmm_model.utf8",                             L"[結巴詞庫] 未登錄詞 HMM 隱馬可夫模型" },
                        { L"user.dict.utf8",                             L"[結巴詞庫] 使用者自訂分詞詞典" },
                        { L"dict.txt.big",                               L"[結巴詞庫] 繁簡通用結巴詞典" }
                    };
                }
            } else if (lid == 2052 || lid == 4100) {
                if (kIsT2S) {
                    dictRows = {
                        { L"TSPhrases.txt",                    L"[官方覆盖] 繁转简短语 (新于 DLL 时生效)" },
                        { L"TSCharacters.txt",                 L"[官方覆盖] 繁转简单字 (含扩展候选，新于 DLL 时生效)" },
                        { L"TWVariants.txt",                   L"[官方覆盖] 台湾标准异体字 (新于 DLL 时生效)" },
                        { L"TWVariantsRevPhrases.txt",         L"[官方覆盖] 台湾异体字反向防护短语 (新于 DLL 时生效)" },
                        { L"TWPhrasesRev.txt",                 L"[官方覆盖] 台湾惯用词反向表 (Shift / TW2SP)" },
                        { L"CJK_Compatibility_Ideographs.txt", L"[官方覆盖] CJK 兼容汉字归一化 (存在即覆盖)" },
                        { L"T2SrawPhraseExpandedData.txt",     L"[定制・区块 B] 优先覆盖官方主词库 (需勾选定制)" },
                        { L"T2SrawExceptionData.txt",          L"[定制・区块 E] 最高优先锁定最终输出 (需勾选定制)" },
                        { L"jieba.dict.utf8",                  L"[结巴词库] 结巴词典 (默认加载，缺则用 dict.txt.big)" },
                        { L"hmm_model.utf8",                   L"[结巴词库] 未登录词 HMM 隐马尔可夫模型" },
                        { L"user.dict.utf8",                   L"[结巴词库] 用户自定义分词词典" },
                        { L"dict.txt.big",                     L"[结巴词库] 繁简通用结巴词典 (建议 T2S 优先加载)" }
                    };
                } else {
                    dictRows = {
                        { L"STPhrases.txt",                              L"[官方覆盖] 简转繁主短语 (新于 DLL 时生效)" },
                        { L"STPhrases_GeneratedFromRegionalPhrases.txt", L"[官方覆盖] 区域词衍生防护短语 (新于 DLL 时生效)" },
                        { L"STCharacters.txt",                           L"[官方覆盖] 简转繁单字 (新于 DLL 时生效)" },
                        { L"TWVariants.txt",                             L"[官方覆盖] 台湾标准异体字 (新于 DLL 时生效)" },
                        { L"TWVariantsPhrases.txt",                      L"[官方覆盖] 台湾异体字正向防护短语 (新于 DLL 时生效)" },
                        { L"TWPhrases.txt",                              L"[官方覆盖] 台湾惯用词表 (Shift / S2TWP)" },
                        { L"CJK_Compatibility_Ideographs.txt",           L"[官方覆盖] CJK 兼容汉字归一化 (存在即覆盖)" },
                        { L"S2TrawPhraseExpandedData.txt",               L"[定制・区块 B] 优先覆盖官方主词库 (需勾选定制)" },
                        { L"S2TrawExceptionData.txt",                    L"[定制・区块 E] 最高优先锁定最终输出 (需勾选定制)" },
                        { L"jieba.dict.utf8",                            L"[结巴词库] 结巴词典 (默认加载，缺则用 dict.txt.big)" },
                        { L"hmm_model.utf8",                             L"[结巴词库] 未登录词 HMM 隐马尔可夫模型" },
                        { L"user.dict.utf8",                             L"[结巴词库] 用户自定义分词词典" },
                        { L"dict.txt.big",                               L"[结巴词库] 繁简通用结巴词典" }
                    };
                }
            } else {
                if (kIsT2S) {
                    dictRows = {
                        { L"TSPhrases.txt",                    L"[Official] T->S phrases (when newer than DLL)" },
                        { L"TSCharacters.txt",                 L"[Official] T->S chars incl. ext (when newer)" },
                        { L"TWVariants.txt",                   L"[Official] TW standard variants (when newer)" },
                        { L"TWVariantsRevPhrases.txt",         L"[Official] TW variant rev guard phrases (when newer)" },
                        { L"TWPhrasesRev.txt",                 L"[Official] TW idioms reverse (Shift / TW2SP)" },
                        { L"CJK_Compatibility_Ideographs.txt", L"[Official] CJK compat table (always overrides)" },
                        { L"T2SrawPhraseExpandedData.txt",     L"[Custom・Block B] Overrides base dicts (opt-in)" },
                        { L"T2SrawExceptionData.txt",          L"[Custom・Block E] Locks final output (opt-in)" },
                        { L"jieba.dict.utf8",                  L"[Jieba] Standard dict (default; falls back to dict.txt.big)" },
                        { L"hmm_model.utf8",                   L"[Jieba] OOV HMM (Hidden Markov Model)" },
                        { L"user.dict.utf8",                   L"[Jieba] User custom segmentation dict" },
                        { L"dict.txt.big",                     L"[Jieba] Trad/Simp big dict (recommended for T2S)" }
                    };
                } else {
                    dictRows = {
                        { L"STPhrases.txt",                              L"[Official] S->T main phrases (when newer than DLL)" },
                        { L"STPhrases_GeneratedFromRegionalPhrases.txt", L"[Official] Regional guard phrases (when newer)" },
                        { L"STCharacters.txt",                           L"[Official] S->T single chars (when newer)" },
                        { L"TWVariants.txt",                             L"[Official] TW standard variants (when newer)" },
                        { L"TWVariantsPhrases.txt",                      L"[Official] TW variant guard phrases (when newer)" },
                        { L"TWPhrases.txt",                              L"[Official] TW idioms (Shift / S2TWP)" },
                        { L"CJK_Compatibility_Ideographs.txt",           L"[Official] CJK compat table (always overrides)" },
                        { L"S2TrawPhraseExpandedData.txt",               L"[Custom・Block B] Overrides base dicts (opt-in)" },
                        { L"S2TrawExceptionData.txt",                    L"[Custom・Block E] Locks final output (opt-in)" },
                        { L"jieba.dict.utf8",                            L"[Jieba] Standard dict (default; falls back to dict.txt.big)" },
                        { L"hmm_model.utf8",                             L"[Jieba] OOV HMM (Hidden Markov Model)" },
                        { L"user.dict.utf8",                             L"[Jieba] User custom segmentation dict" },
                        { L"dict.txt.big",                               L"[Jieba] Trad/Simp big dict (fallback)" }
                    };
                }
            }
            PopulateTwoColListView(
                GetDlgItem(hDlg, IDC_LV_DICTS),
                ctx->hwndEditor,
                PickLang(lid, L"File Name (dictionary\\)", L"檔案名稱 (dictionary\\)", L"文件名 (dictionary\\)"),
                PickLang(lid, L"Purpose & Activation", L"用途與生效條件", L"用途与生效条件"),
                kIsT2S ? 37 : 43,
                true,
                dictRows
            );
        }
        return TRUE;
    }
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
    case WM_CTLCOLORLISTBOX: {
        PropsDlgCtx* ctx = reinterpret_cast<PropsDlgCtx*>(GetWindowLongPtrW(hDlg, DWLP_USER));
        LRESULT lr = 0;
        if (ctx && ctx->hwndEditor && IsWindow(ctx->hwndEditor)) {
            lr = Editor_Info(ctx->hwndEditor, EI_WM_CTLCOLOR, static_cast<LPARAM>(wParam));
        }
        if (uMsg == WM_CTLCOLORSTATIC && reinterpret_cast<HWND>(lParam) == GetDlgItem(hDlg, IDC_LNK_GITHUB)) {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            COLORREF bk = GetBkColor(hdc);
            int lum = (GetRValue(bk) * 299 + GetGValue(bk) * 587 + GetBValue(bk) * 114) / 1000;
            SetTextColor(hdc, (lum < 128) ? RGB(98, 174, 255) : RGB(0, 102, 204));
            if (lr != 0) return lr;
            SetBkMode(hdc, TRANSPARENT);
            return reinterpret_cast<INT_PTR>(GetSysColorBrush(COLOR_BTNFACE));
        }
        if (lr != 0) return lr;
        break;
    }
    case WM_SETCURSOR: {
        if (reinterpret_cast<HWND>(wParam) == GetDlgItem(hDlg, IDC_LNK_GITHUB)) {
            SetCursor(LoadCursorW(nullptr, IDC_HAND));
            SetWindowLongPtrW(hDlg, DWLP_MSGRESULT, TRUE);
            return TRUE;
        }
        break;
    }
    case WM_COMMAND: {
        WORD id = LOWORD(wParam);
        if (id == IDC_LNK_GITHUB && HIWORD(wParam) == STN_CLICKED) {
            ShellExecuteW(hDlg, L"open", kGithubUrl, nullptr, nullptr, SW_SHOWNORMAL);
            return TRUE;
        }
        if ((id == IDC_RAD_MODE_OFFICIAL || id == IDC_RAD_MODE_STANDARD || id == IDC_RAD_MODE_MACRO) &&
            HIWORD(wParam) == BN_CLICKED) {
            PropsDlgCtx* ctx = reinterpret_cast<PropsDlgCtx*>(GetWindowLongPtrW(hDlg, DWLP_USER));
            if (ctx) {
                ctx->conversionMode = static_cast<int>(id - IDC_RAD_MODE_OFFICIAL);
                HWND hChkCustom = GetDlgItem(hDlg, IDC_CHK_USE_CUSTOM_DICT);
                if (ctx->conversionMode == 2) {
                    CheckDlgButton(hDlg, IDC_CHK_USE_CUSTOM_DICT, BST_CHECKED);
                    if (hChkCustom) EnableWindow(hChkCustom, FALSE);
                } else {
                    if (hChkCustom) EnableWindow(hChkCustom, TRUE);
                    CheckDlgButton(hDlg, IDC_CHK_USE_CUSTOM_DICT,
                                   ctx->savedUseCustomDict ? BST_CHECKED : BST_UNCHECKED);
                }
            }
            return TRUE;
        }
        if (id == IDC_CHK_USE_CUSTOM_DICT && HIWORD(wParam) == BN_CLICKED) {
            PropsDlgCtx* ctx = reinterpret_cast<PropsDlgCtx*>(GetWindowLongPtrW(hDlg, DWLP_USER));
            if (ctx && ctx->conversionMode != 2) {
                ctx->savedUseCustomDict = (IsDlgButtonChecked(hDlg, IDC_CHK_USE_CUSTOM_DICT) == BST_CHECKED);
            }
            return TRUE;
        }
        if (id == IDOK) {
            PropsDlgCtx* ctx = reinterpret_cast<PropsDlgCtx*>(GetWindowLongPtrW(hDlg, DWLP_USER));
            if (ctx) {
                ctx->normalizeCompat = (IsDlgButtonChecked(hDlg, IDC_CHK_NORMALIZE_COMPAT) == BST_CHECKED);
                SaveNormalizeCompatPref(ctx->hwndEditor, ctx->normalizeCompat);
                if (IsDlgButtonChecked(hDlg, IDC_RAD_MODE_MACRO) == BST_CHECKED) ctx->conversionMode = 2;
                else if (IsDlgButtonChecked(hDlg, IDC_RAD_MODE_STANDARD) == BST_CHECKED) ctx->conversionMode = 1;
                else ctx->conversionMode = 0;
                SaveConversionModePref(ctx->hwndEditor, ctx->conversionMode);
                if (ctx->conversionMode != 2) {
                    ctx->savedUseCustomDict = (IsDlgButtonChecked(hDlg, IDC_CHK_USE_CUSTOM_DICT) == BST_CHECKED);
                }
                ctx->useCustomDict = ctx->savedUseCustomDict;
                SaveUseCustomDictPref(ctx->hwndEditor, ctx->savedUseCustomDict);
                LRESULT sel = SendDlgItemMessageW(hDlg, IDC_CMB_THREADS, CB_GETCURSEL, 0, 0);
                ctx->useAllThreads = (sel == 1);
                SaveUseAllThreadsPref(ctx->hwndEditor, ctx->useAllThreads);
#ifdef OPENCC_MODE_T2S
                ctx->preferBigJieba = (IsDlgButtonChecked(hDlg, IDC_CHK_PREFER_BIG_JIEBA) == BST_CHECKED);
                SavePreferBigJiebaPref(ctx->hwndEditor, ctx->preferBigJieba);
                ctx->enableExtChars = (IsDlgButtonChecked(hDlg, IDC_CHK_ENABLE_EXT) == BST_CHECKED);
                SaveEnableExtPref(ctx->hwndEditor, ctx->enableExtChars);
#endif
                ctx->capsSegmentDisplay = (IsDlgButtonChecked(hDlg, IDC_CHK_CAPS_SEGMENT) == BST_CHECKED);
                SaveCapsSegmentPref(ctx->hwndEditor, ctx->capsSegmentDisplay);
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
    case WM_DESTROY: {
        PropsDlgCtx* ctx = reinterpret_cast<PropsDlgCtx*>(GetWindowLongPtrW(hDlg, DWLP_USER));
        if (ctx && ctx->hLinkFont) {
            DeleteObject(ctx->hLinkFont);
            ctx->hLinkFont = nullptr;
        }
        if (ctx && ctx->hTitleIconSmall) {
            DestroyIcon(ctx->hTitleIconSmall);
            ctx->hTitleIconSmall = nullptr;
        }
        if (ctx && ctx->hTitleIconBig) {
            DestroyIcon(ctx->hTitleIconBig);
            ctx->hTitleIconBig = nullptr;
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
    if (kIsT2S) {
        auto twpRev = LoadRcData(IDR_DICT_TW_PHRASES_REV);
        bd.twPhrasesRev = twpRev.data;
        bd.twPhrasesRevLen = twpRev.len;
    } else {
        auto reg = LoadRcData(IDR_DICT_ST_REGIONAL);
        bd.regionalPhrases = reg.data;
        bd.regionalPhrasesLen = reg.len;
        auto twp = LoadRcData(IDR_DICT_TW_PHRASES);
        bd.twPhrases = twp.data;
        bd.twPhrasesLen = twp.len;
        auto mb = LoadRcData(IDR_MACRO_BLOCK_B);
        bd.macroBlockB = mb.data;
        bd.macroBlockBLen = mb.len;
        auto mtwpb = LoadRcData(IDR_MACRO_TWP_BLOCK_B);
        bd.macroTwpBlockB = mtwpb.data;
        bd.macroTwpBlockBLen = mtwpb.len;
    }
    auto ml = LoadRcData(IDR_MACRO_LOGIC);
    bd.macroLogic = ml.data;
    bd.macroLogicLen = ml.len;
    auto me = LoadRcData(IDR_MACRO_BLOCK_E);
    bd.macroBlockE = me.data;
    bd.macroBlockELen = me.len;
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

// Refresh CSV cell toolbar cleanly without sending LEFT/RIGHT keys that destroy selection
void RefreshCsvCellBar(HWND hwndView) {
    SNDMSG(hwndView, EE_EXEC_COMMAND, static_cast<WPARAM>(3967), 0);
    SNDMSG(hwndView, EE_EXEC_COMMAND, static_cast<WPARAM>(3967), 0);
}

inline bool PointLess(const POINT_PTR& a, const POINT_PTR& b) {
    return (a.y < b.y) || (a.y == b.y && a.x < b.x);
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

size_t ReadSelectionU16(HWND hwndView, opencc_ee::U16Buffer& buf) {
    UINT_PTR req = Editor_GetSelTextW(hwndView, 0, nullptr);
    if (req <= 1) return 0;
    buf.resize_uninit(req);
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

INT_PTR GetRowColCount(HWND hwndView, UINT_PTR yLine) {
    GET_CELL_INFO gci = {};
    gci.cch = 0;
    gci.flags = CELL_INCLUDE_NONE;
    gci.yLine = yLine;
    gci.iColumn = -1;
    return static_cast<INT_PTR>(Editor_GetCell(hwndView, &gci, nullptr));
}

size_t ReadCellU16(HWND hwndView, UINT_PTR yLine, int iCol, std::vector<char16_t>& buf) {
    GET_CELL_INFO gci = {};
    gci.cch = 0;
    gci.flags = CELL_INCLUDE_NONE;
    gci.yLine = yLine;
    gci.iColumn = iCol;
    UINT_PTR req = Editor_GetCell(hwndView, &gci, nullptr);
    if (req <= 1) return 0;
    buf.resize(req);
    gci.cch = req;
    Editor_GetCell(hwndView, &gci, reinterpret_cast<LPWSTR>(buf.data()));
    buf[req - 1] = 0;
    return wcsnlen(reinterpret_cast<const wchar_t*>(buf.data()), req - 1);
}

bool EndsWithNewline(const char16_t* data, size_t len) {
    return len > 0 && (data[len - 1] == u'\n' || data[len - 1] == u'\r');
}

size_t CountBufferLines(const char16_t* data, size_t len) {
    if (len == 0) return 0;
    size_t count = 1;
    size_t effLen = len;
    if (data[effLen - 1] == u'\n') {
        --effLen;
        if (effLen > 0 && data[effLen - 1] == u'\r') --effLen;
    } else if (data[effLen - 1] == u'\r') {
        --effLen;
    }
    for (size_t i = 0; i < effLen; ++i) {
        if (data[i] == u'\r') {
            ++count;
            if (i + 1 < effLen && data[i + 1] == u'\n') ++i;
        } else if (data[i] == u'\n') {
            ++count;
        }
    }
    return count;
}

void RunPluginConversion(HWND hwndView) {
    if (!hwndView || !IsWindow(hwndView)) return;
    RememberEditorHwnd(hwndView);

    // 1. Capture modifier keys IMMEDIATELY before focus or key state can change
    const bool isCtrl       = (GetKeyState(VK_CONTROL) < 0);
    const bool isAlt        = (GetKeyState(VK_MENU) < 0);
    const bool isShift      = (GetKeyState(VK_SHIFT) < 0);
    const bool isCapsLockOn = ((GetKeyState(VK_CAPITAL) & 1) != 0);

    PinSelfModuleOnce();

    LARGE_INTEGER freq = {}, tStart = {};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&tStart);

    const UINT langId = static_cast<UINT>(Editor_Info(hwndView, EI_GET_LANGUAGE, 0));

    const bool useAllThreads = LoadUseAllThreadsPref(hwndView);
    const int threadCount = ComputeThreadCount(useAllThreads);

    try {
        opencc_ee::EngineConfig cfg;
        cfg.isT2S = kIsT2S;
        cfg.isAlt = isAlt;
        cfg.twPhrases = (isShift && !isAlt); // Alt takes priority over Shift
        const int convMode = LoadConversionModePref(hwndView);
        cfg.useCustomDict = (convMode == 2) ? true : LoadUseCustomDictPref(hwndView);
        cfg.wantJieba = isCtrl;
        cfg.normalizeCompat = LoadNormalizeCompatPref(hwndView);
        cfg.alignOfficial = (convMode == 0);
        cfg.macroLogic = (convMode == 2);
#ifdef OPENCC_MODE_T2S
        cfg.preferBigJieba = LoadPreferBigJiebaPref(hwndView);
        cfg.charactersExt = LoadEnableExtPref(hwndView);
#else
        cfg.preferBigJieba = false;
        cfg.charactersExt = false;
#endif
        cfg.threadCount = threadCount;
        GetSelfPaths(cfg.dictDir, cfg.dllMtime);
        cfg.builtin = LoadBuiltinDicts();

        std::string buildErr;
        auto engine = opencc_ee::EngineCache::Instance().GetOrBuild(cfg, buildErr);
        if (!engine) {
            const std::string kFmtPrefix = "INVALID_UTF8:";
            if (buildErr.rfind(kFmtPrefix, 0) == 0) {
                // External dictionary is not valid UTF-8: forbid conversion,
                // leave the document untouched, and name the offending file.
                std::string fileUtf8 = buildErr.substr(kFmtPrefix.size());
                std::u16string fileU16 = opencc_ee::Utf8ToUtf16(fileUtf8.data(), fileUtf8.size());
                std::wstring fileW(reinterpret_cast<const wchar_t*>(fileU16.data()), fileU16.size());
                std::wstring msg = PickLang(
                    langId,
                    L"OpenCC Plugin: external dictionary is not valid UTF-8; conversion cancelled: ",
                    L"OpenCC Plugin 外部詞庫非 UTF-8，已取消轉換：",
                    L"OpenCC Plugin 外部词库非 UTF-8，已取消转换："
                ) + fileW;
                MessageBoxW(hwndView, msg.c_str(), L"OpenCC Plugin", MB_OK | MB_ICONWARNING);
                return;
            }
            const wchar_t* errMsg = PickLang(
                langId,
                L"⚠️ OpenCC Plugin engine initialization failed.",
                L"⚠️ OpenCC Plugin 引擎初始化失敗。",
                L"⚠️ OpenCC Plugin 引擎初始化失败。"
            );
            Editor_SetStatusW(hwndView, errMsg, 0);
            return;
        }

        // Jieba segmentation display (opt-in checkbox + Caps Lock ON + Ctrl + click,
        // macro-version semantics). Plain click never triggers this.
        if (isCtrl && isCapsLockOn && engine->effectiveJieba &&
            LoadCapsSegmentPref(hwndView)) {
            POINT_PTR sTop = { 0, 0 }, sBot = { 0, 0 };
            Editor_GetSelStart(hwndView, POS_LOGICAL_W, &sTop);
            Editor_GetSelEnd(hwndView, POS_LOGICAL_W, &sBot);
            const bool hasPreSel = (sTop.y != sBot.y || sTop.x != sBot.x);
            if (hasPreSel) {
                const INT_PTR preLines = sBot.y - sTop.y + 1;
                const UINT_PTR preLen = static_cast<UINT_PTR>(SNDMSG(hwndView, EE_GET_SEL_LENGTH, 201ULL, 0));
                if (preLines > 10 || preLen > 200ULL) {
                    const wchar_t* limitMsg = PickLang(
                        langId,
                        L"Jieba segmentation display is limited to 10 lines / 200 characters; cancelled.",
                        L"結巴分詞顯示限制為 10 行／200 字元以內，已取消。",
                        L"结巴分词显示限制为 10 行／200 字符以内，已取消。"
                    );
                    MessageBoxW(hwndView, limitMsg, L"OpenCC Plugin", MB_OK | MB_ICONWARNING);
                    return;
                }
            }
            opencc_ee::U16Buffer segBuf;
            size_t segLen = ReadSelectionU16(hwndView, segBuf);
            if (segLen == 0) {
                SNDMSG(hwndView, EE_EXEC_COMMAND, static_cast<WPARAM>(EEID_SELECT_WORD), 0);
                segLen = ReadSelectionU16(hwndView, segBuf);
            }
            if (segLen == 0) {
                Editor_SetStatusW(hwndView, PickLang(
                    langId,
                    L"ℹ️ No text selected to show segmentation.",
                    L"ℹ️ 未選取任何可顯示分詞的文字。",
                    L"ℹ️ 未选取任何可显示分词的文本。"
                ), 0);
                return;
            }
            const size_t segLines = CountBufferLines(segBuf.data(), segLen);
            if (segLines > 10 || segLen > 200) {
                // Popup like the invalid-UTF-8 warning: Caps Lock may have
                // been left on by mistake, so a status-bar note is too easy
                // to miss.
                const wchar_t* limitMsg = PickLang(
                    langId,
                    L"Jieba segmentation display is limited to 10 lines / 200 characters; cancelled.",
                    L"結巴分詞顯示限制為 10 行／200 字元以內，已取消。",
                    L"结巴分词显示限制为 10 行／200 字符以内，已取消。"
                );
                MessageBoxW(hwndView, limitMsg, L"OpenCC Plugin", MB_OK | MB_ICONWARNING);
                return;
            }
            int64_t segCount = 0;
            std::u16string segmented = engine->SegmentJieba(segBuf.data(), segLen, &segCount);
            if (!segmented.empty()) {
                EditorUiGuard guard(hwndView);
                Editor_InsertW(hwndView,
                               reinterpret_cast<LPCWSTR>(segmented.c_str()), false);
                guard.Restore();
                wchar_t segStatus[160];
                std::swprintf(segStatus, 160, PickLang(
                    langId,
                    L"✅ OpenCC Plugin Jieba segmentation [%lld segments]",
                    L"✅ OpenCC Plugin 結巴分詞顯示 [共 %lld 段]",
                    L"✅ OpenCC Plugin 结巴分词显示 [共 %lld 段]"),
                    static_cast<long long>(segCount));
                Editor_SetStatusW(hwndView, segStatus, 0);
                return;
            }
        }

        // 2. Inspect selection mode
        const int rawSelType     = Editor_GetSelType(hwndView);
        const int rawSelTypeEx   = Editor_GetSelTypeEx(hwndView, TRUE);
        const int baseSelType    = rawSelType & SEL_TYPE_MASK;
        const int baseSelTypeEx  = rawSelTypeEx & SEL_TYPE_MASK;
        const bool isMultiSel    = ((rawSelType & SEL_TYPE_MULTI) != 0);
        const bool isBoxSel      = (baseSelType == SEL_TYPE_BOX);
        const bool isCsvDoc      = (static_cast<int>(Editor_Info(hwndView, EI_GET_CSV, 0)) >= 0);
        const bool isCsvCellMode = isCsvDoc && (Editor_Info(hwndView, EI_GET_CELL_MODE, 0) != 0);
        bool isCsvGridSel        = (baseSelType == SEL_TYPE_CELL) ||
                                   (isCsvCellMode && baseSelTypeEx == SEL_TYPE_CELL && baseSelType == SEL_TYPE_NONE);
        const int filterCount    = Editor_GetFilter(hwndView, -1, nullptr, 0, nullptr, nullptr, nullptr, nullptr);
        const bool isFilterMode  = (filterCount > 0);

        opencc_ee::U16Buffer inBuf;
        POINT_PTR ptTop = { 0, 0 }, ptBottom = { 0, 0 };
        Editor_GetSelStart(hwndView, POS_LOGICAL_W, &ptTop);
        Editor_GetSelEnd(hwndView, POS_LOGICAL_W, &ptBottom);

        bool selEmpty = (baseSelType == SEL_TYPE_NONE) ||
                        (ptTop.y == ptBottom.y && ptTop.x == ptBottom.x && !isMultiSel && !isBoxSel && !isCsvGridSel);
        bool isInlineCellBarFallback = false;
        if (selEmpty) {
            UINT_PTR probe = Editor_GetSelTextW(hwndView, 0, nullptr);
            if (probe > 1) {
                if (isCsvCellMode) {
                    isCsvGridSel = true;
                } else {
                    isInlineCellBarFallback = true;
                }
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

        // Fast View mode: read-only in v26.3, editable in v26.4+.
        // Check version only when Fast View is active (0 ms); allow only <= 10 lines / 200 chars on v26.4+.
        if (Editor_Info(hwndView, EI_GET_FAST_VIEW, 0) != 0) {
            const UINT eeVer = Editor_GetVersion(hwndView);
            if (eeVer > 0 && eeVer < 264000U) {
                const wchar_t* fvRoMsg = PickLang(
                    langId,
                    L"Fast View mode is read-only in EmEditor v26.3 and cannot be edited.\n\nPlease click \"Turn off Fast View mode\" first, or update to EmEditor v26.4 or later.",
                    L"EmEditor 26.3 的快速檢視模式為唯讀，無法進行轉換。\n\n請先「關閉快速檢視模式」後再試，或更新至 EmEditor 26.4 以上版本。",
                    L"EmEditor 26.3 的快速查看模式为只读，无法进行转换。\n\n请先“关闭快速查看模式”后再试，或更新至 EmEditor 26.4 及以上版本。"
                );
                MessageBoxW(hwndView, fvRoMsg, L"OpenCC Plugin", MB_OK | MB_ICONWARNING);
                return;
            }
            const INT_PTR fvLines = ptBottom.y - ptTop.y + 1;
            const bool fvBlocked = (fvLines > 10) ||
                                   (static_cast<UINT_PTR>(SNDMSG(hwndView, EE_GET_SEL_LENGTH, 201ULL, 0)) > 200ULL);
            if (fvBlocked) {
                const wchar_t* fvMsg = PickLang(
                    langId,
                    L"Conversion in Fast View mode is limited to 10 lines / 200 characters.\n\nPlease select a smaller range, or click \"Turn off Fast View mode\" first.",
                    L"快速檢視模式下的轉換限制為 10 行／200 字元以內。\n\n請縮小選取範圍，或先「關閉快速檢視模式」後再試。",
                    L"快速查看模式下的转换限制为 10 行／200 字符以内。\n\n请缩小选取范围，或先“关闭快速查看模式”后再试。"
                );
                MessageBoxW(hwndView, fvMsg, L"OpenCC Plugin", MB_OK | MB_ICONWARNING);
                return;
            }
        }

        // Capture original selection direction (anchor vs caret) before any edits
        POINT_PTR origAnchor = { 0, 0 }, origCaret = { 0, 0 };
        Editor_GetAnchorPos(hwndView, POS_LOGICAL_W, &origAnchor);
        Editor_GetCaretPos(hwndView, POS_LOGICAL_W, &origCaret);
        const bool origCaretAtTop = PointLess(origCaret, origAnchor);

        POINT_PTR savedRestoreStart = ptTop;
        POINT_PTR savedRestoreEnd = ptBottom;
        bool hasSavedLogicalRestore = false;

        int64_t totalReplaced = 0;

        {
            EditorUiGuard guard(hwndView);

            // ---------------- Mode A: CSV cell grid selection / inline fallback ----------------
            if (isCsvGridSel && !isMultiSel && !isBoxSel) {
                POINT_PTR cAnchor = { 0, 0 }, cCaret = { 0, 0 };
                POINT_PTR cStart = { 0, 0 }, cEnd = { 0, 0 };
                Editor_GetAnchorPos(hwndView, POS_CELL_LOGICAL, &cAnchor);
                Editor_GetCaretPos(hwndView, POS_CELL_LOGICAL, &cCaret);
                Editor_GetSelStart(hwndView, POS_CELL_LOGICAL, &cStart);
                Editor_GetSelEnd(hwndView, POS_CELL_LOGICAL, &cEnd);

                if (cStart.x == cEnd.x && cStart.y == cEnd.y &&
                    (cAnchor.x != cCaret.x || cAnchor.y != cCaret.y)) {
                    cStart = cAnchor;
                    cEnd = cCaret;
                }

                INT_PTR docLines = static_cast<INT_PTR>(Editor_GetLines(hwndView, POS_LOGICAL_W));
                INT_PTR cTopRow = std::max<INT_PTR>(0, std::min(cStart.y, cEnd.y));
                INT_PTR cBotRow = std::max(cStart.y, cEnd.y);
                INT_PTR cTopCol = std::max<INT_PTR>(0, std::min(cStart.x, cEnd.x));
                INT_PTR cBotCol = std::max(cStart.x, cEnd.x);
                if (docLines > 0 && cBotRow >= docLines) {
                    cBotRow = docLines - 1;
                }

                if (docLines <= 0 || cBotRow < cTopRow || cBotCol < cTopCol) {
                    size_t len = ReadSelectionU16(hwndView, inBuf);
                    if (len > 0) {
                        auto res = engine->ConvertBuffer(inBuf.data(), len, threadCount);
                        if (res.replaceCount > 0) {
                            totalReplaced += res.replaceCount;
                            Editor_InsertW(hwndView, reinterpret_cast<LPCWSTR>(res.output.data()), false);
                        }
                    }
                } else {
                    INT_PTR totalRows = cBotRow - cTopRow + 1;
                    INT_PTR totalCols = cBotCol - cTopCol + 1;

                    struct CsvBlock {
                        bool isRegular;
                        INT_PTR topRow;
                        INT_PTR botRow;
                    };
                    std::vector<CsvBlock> blocks;

                    std::vector<INT_PTR> visibleRowsInRange;
                    bool hasVisibleRowsList = false;
                    if (isFilterMode) {
                        POINT_PTR cvAnchor = { 0, 0 }, cvCaret = { 0, 0 };
                        POINT_PTR cvStart = { 0, 0 }, cvEnd = { 0, 0 };
                        Editor_GetAnchorPos(hwndView, POS_CELL_VIEW, &cvAnchor);
                        Editor_GetCaretPos(hwndView, POS_CELL_VIEW, &cvCaret);
                        Editor_GetSelStart(hwndView, POS_CELL_VIEW, &cvStart);
                        Editor_GetSelEnd(hwndView, POS_CELL_VIEW, &cvEnd);
                        if (cvStart.x == cvEnd.x && cvStart.y == cvEnd.y &&
                            (cvAnchor.x != cvCaret.x || cvAnchor.y != cvCaret.y)) {
                            cvStart = cvAnchor;
                            cvEnd = cvCaret;
                        }
                        INT_PTR cvTop = std::max<INT_PTR>(0, std::min(cvStart.y, cvEnd.y));
                        INT_PTR cvBot = std::max(cvStart.y, cvEnd.y);
                        INT_PTR viewLines = static_cast<INT_PTR>(Editor_GetLines(hwndView, POS_VIEW));
                        if (viewLines > 0 && cvBot >= viewLines) cvBot = viewLines - 1;
                        INT_PTR lastYLog = -1;
                        for (INT_PTR vy = cvTop; vy <= cvBot; ++vy) {
                            POINT_PTR pv0 = { 0, vy }, pl0 = { 0, 0 };
                            Editor_ViewToLogical(hwndView, &pv0, &pl0);
                            if (pl0.y == lastYLog) continue;
                            lastYLog = pl0.y;
                            if (pl0.y >= cTopRow && pl0.y <= cBotRow) {
                                visibleRowsInRange.push_back(pl0.y);
                            }
                        }
                        hasVisibleRowsList = true;
                    }

                    auto convertRowSurgical = [&](INT_PTR r, std::vector<char16_t>& cellBuf) {
                        INT_PTR nCols = GetRowColCount(hwndView, static_cast<UINT_PTR>(r));
                        if (nCols <= cTopCol) return;
                        INT_PTR maxC = std::min<INT_PTR>(cBotCol, nCols - 1);
                        for (INT_PTR c = cTopCol; c <= maxC; ++c) {
                            size_t cLen = ReadCellU16(hwndView, static_cast<UINT_PTR>(r), static_cast<int>(c), cellBuf);
                            if (cLen == 0) continue;
                            auto res = engine->ConvertBuffer(cellBuf.data(), cLen, 1);
                            if (res.replaceCount > 0) {
                                totalReplaced += res.replaceCount;
                                GET_CELL_INFO sci = {};
                                sci.cch = 0;
                                sci.flags = CELL_AUTO_QUOTE;
                                sci.yLine = static_cast<UINT_PTR>(r);
                                sci.iColumn = static_cast<int>(c);
                                Editor_SetCell(hwndView, &sci, reinterpret_cast<LPCWSTR>(res.output.data()));
                            }
                        }
                    };

                    auto convertBlockSurgical = [&](INT_PTR topRow, INT_PTR botRow) {
                        std::vector<char16_t> cellBuf;
                        if (hasVisibleRowsList) {
                            for (INT_PTR r : visibleRowsInRange) {
                                if (r >= topRow && r <= botRow) {
                                    convertRowSurgical(r, cellBuf);
                                }
                            }
                        } else {
                            for (INT_PTR r = topRow; r <= botRow; ++r) {
                                convertRowSurgical(r, cellBuf);
                            }
                        }
                    };

                    if (isFilterMode || totalRows * totalCols <= 4096) {
                        blocks.push_back({ false, cTopRow, cBotRow });
                    } else {
                        bool curRegular = (GetRowColCount(hwndView, static_cast<UINT_PTR>(cTopRow)) > cBotCol);
                        INT_PTR blkStart = cTopRow;
                        for (INT_PTR r = cTopRow + 1; r <= cBotRow; ++r) {
                            bool isReg = (GetRowColCount(hwndView, static_cast<UINT_PTR>(r)) > cBotCol);
                            if (isReg != curRegular) {
                                blocks.push_back({ curRegular, blkStart, r - 1 });
                                curRegular = isReg;
                                blkStart = r;
                            }
                        }
                        blocks.push_back({ curRegular, blkStart, cBotRow });
                    }

                    for (size_t bi = blocks.size(); bi-- > 0;) {
                        const CsvBlock& blk = blocks[bi];
                        if (!blk.isRegular) {
                            convertBlockSurgical(blk.topRow, blk.botRow);
                            continue;
                        }
                        POINT_PTR pA = { cTopCol, blk.topRow };
                        POINT_PTR pB = { cBotCol, blk.botRow };
                        Editor_SetAnchorPos(hwndView, POS_CELL_LOGICAL, &pA);
                        Editor_SetCaretPosEx(hwndView, POS_CELL_LOGICAL, &pB, TRUE);
                        size_t len = ReadSelectionU16(hwndView, inBuf);
                        if (len == 0) continue;

                        size_t expectedLines = static_cast<size_t>(blk.botRow - blk.topRow + 1);
                        if (CountBufferLines(inBuf.data(), len) != expectedLines) {
                            // Embedded newline inside a quoted cell -> fall back to surgical cell writes
                            convertBlockSurgical(blk.topRow, blk.botRow);
                            continue;
                        }

                        bool srcTrailNl = EndsWithNewline(inBuf.data(), len);
                        auto res = engine->ConvertBuffer(inBuf.data(), len, threadCount);
                        if (res.replaceCount > 0) {
                            totalReplaced += res.replaceCount;
                            bool dstTrailNl = EndsWithNewline(res.output.data(), res.outLen);
                            if (srcTrailNl && !dstTrailNl) {
                                std::wstring fixed(reinterpret_cast<const wchar_t*>(res.output.data()), res.outLen);
                                fixed.push_back(L'\n');
                                Editor_InsertW(hwndView, fixed.c_str(), false);
                            } else if (!srcTrailNl && dstTrailNl) {
                                size_t trimLen = res.outLen;
                                while (trimLen > 0 && (res.output[trimLen - 1] == u'\n' || res.output[trimLen - 1] == u'\r')) {
                                    --trimLen;
                                }
                                res.output[trimLen] = 0;
                                Editor_InsertW(hwndView, reinterpret_cast<LPCWSTR>(res.output.data()), false);
                            } else {
                                Editor_InsertW(hwndView, reinterpret_cast<LPCWSTR>(res.output.data()), false);
                            }
                        }
                    }

                    if (cAnchor.x == cCaret.x && cAnchor.y == cCaret.y) {
                        Editor_SetCaretPosEx(hwndView, POS_CELL_LOGICAL, &cCaret, FALSE);
                    } else {
                        Editor_SetAnchorPos(hwndView, POS_CELL_LOGICAL, &cAnchor);
                        Editor_SetCaretPosEx(hwndView, POS_CELL_LOGICAL, &cCaret, TRUE);
                    }
                }
            }
            else if (isInlineCellBarFallback && !isMultiSel && !isBoxSel) {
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
                struct MultiSelItem {
                    SEL_INFO si;
                    bool caretAtTop;
                };
                UINT_PTR count = Editor_GetMultiSel(hwndView, static_cast<UINT_PTR>(-1), nullptr);
                std::vector<MultiSelItem> sels;
                sels.reserve(count);
                for (UINT_PTR i = 0; i < count; ++i) {
                    SEL_INFO si = {};
                    si.cbSize = sizeof(SEL_INFO);
                    if (Editor_GetMultiSel(hwndView, i, &si) != 0) {
                        bool caretAtStartBefore = (si.ptCaret.y == si.ptStart.y && si.ptCaret.x == si.ptStart.x);
                        bool swapped = PointLess(si.ptEnd, si.ptStart);
                        if (swapped) std::swap(si.ptStart, si.ptEnd);
                        bool caretAtTop = (caretAtStartBefore != swapped);
                        sels.push_back({ si, caretAtTop });
                    }
                }
                std::sort(sels.begin(), sels.end(), [](const MultiSelItem& a, const MultiSelItem& b) {
                    if (a.si.ptStart.y != b.si.ptStart.y) return a.si.ptStart.y > b.si.ptStart.y;
                    return a.si.ptStart.x > b.si.ptStart.x;
                });

                struct UpdatedMultiSel {
                    SEL_INFO si;
                    bool caretAtTop;
                };
                std::vector<UpdatedMultiSel> updated;
                updated.reserve(sels.size());
                for (const auto& item : sels) {
                    const SEL_INFO& si = item.si;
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
                    usi.ptCaret = item.caretAtTop ? usi.ptStart : newEnd;
                    updated.push_back({ usi, item.caretAtTop });
                }
                std::reverse(updated.begin(), updated.end());
                if (updated.size() == 1) {
                    if (updated[0].caretAtTop) {
                        Editor_SetCaretPosEx(hwndView, POS_LOGICAL_W, &updated[0].si.ptEnd, FALSE);
                        Editor_SetCaretPosEx(hwndView, POS_LOGICAL_W, &updated[0].si.ptStart, TRUE);
                    } else {
                        Editor_SetCaretPosEx(hwndView, POS_LOGICAL_W, &updated[0].si.ptStart, FALSE);
                        Editor_SetCaretPosEx(hwndView, POS_LOGICAL_W, &updated[0].si.ptEnd, TRUE);
                    }
                } else if (!updated.empty()) {
                    Editor_SetSelType(hwndView, SEL_TYPE_CHAR | SEL_TYPE_MULTI);
                    for (size_t i = 0; i < updated.size(); ++i) {
                        Editor_SetMultiSel(hwndView, i, &updated[i].si);
                    }
                }
            }
            // ---------------- Mode C: Vertical / Box selection (Alt) ----------------
            else if (isBoxSel) {
                POINT_PTR vAnchor = { 0, 0 }, vCaret = { 0, 0 };
                Editor_GetAnchorPos(hwndView, POS_VIEW, &vAnchor);
                Editor_GetCaretPos(hwndView, POS_VIEW, &vCaret);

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
                Editor_SetCaretPosEx(hwndView, POS_VIEW, &vAnchor, FALSE);
                Editor_SetSelTypeEx(hwndView, TRUE, SEL_TYPE_BOX);
                Editor_SetCaretPosEx(hwndView, POS_VIEW, &vCaret, TRUE);
            }
            // ---------------- Mode D: Filter mode (visible rows mapped to POS_LOGICAL_W!) ----------------
            else if (isFilterMode) {
                if (PointLess(ptBottom, ptTop)) {
                    std::swap(ptTop, ptBottom);
                }

                POINT_PTR vTop = { 0, 0 }, vBot = { 0, 0 };
                Editor_GetSelStart(hwndView, POS_VIEW, &vTop);
                Editor_GetSelEnd(hwndView, POS_VIEW, &vBot);
                if (PointLess(vBot, vTop)) {
                    std::swap(vTop, vBot);
                }

                std::vector<char16_t> lineBuf;
                INT_PTR lastYLog = -1;
                for (INT_PTR y = vBot.y; y >= vTop.y; --y) {
                    POINT_PTR pv0 = { 0, y }, pl0 = { 0, 0 };
                    Editor_ViewToLogical(hwndView, &pv0, &pl0);
                    INT_PTR yLog = pl0.y;
                    if (yLog == lastYLog) continue;
                    lastYLog = yLog;
                    if (yLog < ptTop.y || yLog > ptBottom.y) continue;

                    size_t lineLen = ReadLineU16(hwndView, FLAG_LOGICAL, static_cast<UINT_PTR>(yLog), lineBuf);
                    if (lineLen == 0) continue;

                    INT_PTR sx = (yLog == ptTop.y) ? ptTop.x : 0;
                    INT_PTR ex = (yLog == ptBottom.y) ? ptBottom.x : static_cast<INT_PTR>(lineLen);
                    if (sx < 0) sx = 0;
                    if (ex > static_cast<INT_PTR>(lineLen)) ex = static_cast<INT_PTR>(lineLen);
                    if (ex <= sx) continue;

                    auto res = engine->ConvertBuffer(lineBuf.data() + sx, static_cast<size_t>(ex - sx), 1);
                    if (res.replaceCount > 0) {
                        totalReplaced += res.replaceCount;
                        POINT_PTR pA = { sx, yLog };
                        POINT_PTR pB = { ex, yLog };
                        Editor_SetCaretPosEx(hwndView, POS_LOGICAL_W, &pA, FALSE);
                        Editor_SetCaretPosEx(hwndView, POS_LOGICAL_W, &pB, TRUE);
                        Editor_InsertW(hwndView, reinterpret_cast<LPCWSTR>(res.output.data()), false);
                        if (yLog == ptBottom.y && ex == ptBottom.x) {
                            ptBottom.x = sx + static_cast<INT_PTR>(res.outLen);
                        }
                    }
                }
                savedRestoreStart = ptTop;
                savedRestoreEnd = ptBottom;
                hasSavedLogicalRestore = true;
                if (origCaretAtTop) {
                    Editor_SetCaretPosEx(hwndView, POS_LOGICAL_W, &ptBottom, FALSE);
                    Editor_SetCaretPosEx(hwndView, POS_LOGICAL_W, &ptTop, TRUE);
                } else {
                    Editor_SetCaretPosEx(hwndView, POS_LOGICAL_W, &ptTop, FALSE);
                    Editor_SetCaretPosEx(hwndView, POS_LOGICAL_W, &ptBottom, TRUE);
                }
            }
            // ---------------- Mode E: Standard stream / huge-file selection ----------------
            else {
                if (PointLess(ptBottom, ptTop)) {
                    std::swap(ptTop, ptBottom);
                }

                const INT_PTR selectedLines = ptBottom.y - ptTop.y + 1;
                const int64_t SAFE_CHAR_LIMIT = 504000000LL;
                const int64_t SINGLE_CHUNK_LIMIT = 200000000LL;

                UINT_PTR estLen = static_cast<UINT_PTR>(SNDMSG(hwndView, EE_GET_SEL_LENGTH, 0, 0));
                if (selectedLines == 1 && static_cast<int64_t>(estLen) > SAFE_CHAR_LIMIT) {
                    const wchar_t* lineMsg = PickLang(
                        langId,
                        L"The selected single line exceeds the safety limit (~1 GB UTF-16).\nConversion was aborted to prevent out-of-memory freezing.",
                        L"選取的單一邏輯行超過安全上限 (約 1 GB UTF-16)。\n為避免記憶體不足導致卡死，已中止轉換。",
                        L"选取的单一逻辑行超过安全上限 (约 1 GB UTF-16)。\n为避免内存不足导致卡死，已中止转换。"
                    );
                    MessageBoxW(hwndView, lineMsg, L"OpenCC Plugin", MB_OK | MB_ICONWARNING);
                    return;
                }
                std::vector<LineChunk> chunkList;

                if (estLen > 0 && static_cast<int64_t>(estLen) <= SINGLE_CHUNK_LIMIT) {
                    chunkList.push_back({ ptTop.y, ptBottom.y, true, true });
                } else {
                    int64_t numChunks = 1;
                    if (estLen > 0) {
                        int64_t divisor = (static_cast<int64_t>(estLen) > 400000000LL) ? 400000000LL : 200000000LL;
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
                size_t totalCharsRead = 0;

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
                    totalCharsRead += len;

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

                if (estLen > 0 && static_cast<int64_t>(estLen) > static_cast<int64_t>(totalCharsRead) + 1024 &&
                    totalCharsRead < (estLen / 100) * 99 + ((estLen % 100) * 99) / 100) {
                    wchar_t warnBuf[320];
                    std::swprintf(warnBuf, 320, PickLang(
                        langId,
                        L"Warning: only %llu / %llu UTF-16 chars were read (%zu chunks). Some text may not have been converted.",
                        L"⚠️ 警告：實際僅讀取 %llu / %llu 字元 (共 %zu 區塊)，部分文字可能未完成轉換。",
                        L"⚠️ 警告：实际仅读取 %llu / %llu 字符 (共 %zu 区块)，部分文本可能未完成转换。"),
                        static_cast<unsigned long long>(totalCharsRead),
                        static_cast<unsigned long long>(estLen),
                        chunkList.size());
                    MessageBoxW(hwndView, warnBuf, L"OpenCC Plugin", MB_OK | MB_ICONWARNING);
                }

                savedRestoreStart = ptTop;
                savedRestoreEnd = realBottom;
                hasSavedLogicalRestore = true;
                if (origCaretAtTop) {
                    Editor_SetCaretPosEx(hwndView, POS_LOGICAL_W, &realBottom, FALSE);
                    Editor_SetCaretPosEx(hwndView, POS_LOGICAL_W, &ptTop, TRUE);
                } else {
                    Editor_SetCaretPosEx(hwndView, POS_LOGICAL_W, &ptTop, FALSE);
                    Editor_SetCaretPosEx(hwndView, POS_LOGICAL_W, &realBottom, TRUE);
                }
            }

            guard.Restore();
        }

        if (g_prefCorruptPending.exchange(false, std::memory_order_relaxed)) {
            MessageBoxW(hwndView, PickLang(
                langId,
                L"OpenCC Plugin detected an invalid stored option value and reset it to default.",
                L"OpenCC Plugin 偵測到異常設定值，已自動重設為預設值。",
                L"OpenCC Plugin 检测到异常设置值，已自动重设为默认值。"),
                L"OpenCC Plugin", MB_OK | MB_ICONWARNING);
        }

        // Refresh CSV Cell Bar when editing inline text inside a CSV cell/bar (never on full cell-grid selection!)
        if (totalReplaced > 0 && isCsvDoc && !isCsvGridSel) {
            BOOL bCellBarVisible = FALSE;
            Editor_QueryStatus(hwndView, EEID_SHOW_CELL_BAR, &bCellBarVisible);
            if (bCellBarVisible) {
                RefreshCsvCellBar(hwndView);
                if (hasSavedLogicalRestore && !isMultiSel && !isBoxSel && !isInlineCellBarFallback) {
                    if (origCaretAtTop) {
                        Editor_SetCaretPosEx(hwndView, POS_LOGICAL_W, &savedRestoreEnd, FALSE);
                        Editor_SetCaretPosEx(hwndView, POS_LOGICAL_W, &savedRestoreStart, TRUE);
                    } else {
                        Editor_SetCaretPosEx(hwndView, POS_LOGICAL_W, &savedRestoreStart, FALSE);
                        Editor_SetCaretPosEx(hwndView, POS_LOGICAL_W, &savedRestoreEnd, TRUE);
                    }
                }
            }
        }

        // 3. Status bar completion report
        LARGE_INTEGER tEnd = {};
        QueryPerformanceCounter(&tEnd);
        double elapsedSec = (freq.QuadPart > 0)
            ? static_cast<double>(tEnd.QuadPart - tStart.QuadPart) / static_cast<double>(freq.QuadPart)
            : 0.0;
        std::wstring elapsedStr = FormatElapsed2(elapsedSec);

        const bool useRegional = engine->effectiveTwPhrases;
        const wchar_t* modeTC = kIsT2S ? (isAlt ? L"繁轉簡" : L"繁(台)轉簡") : (isAlt ? L"簡轉繁" : L"簡轉繁(台)");
        const wchar_t* modeSC = kIsT2S ? (isAlt ? L"繁转简" : L"繁(台)转简") : (isAlt ? L"简转繁" : L"简转繁(台)");
        const wchar_t* modeEN = kIsT2S ? (isAlt ? L"T2S" : (useRegional ? L"TW2SP" : L"TW2S"))
                                       : (isAlt ? L"S2T" : (useRegional ? L"S2TWP" : L"S2TW"));

        std::wstring regTC = useRegional ? L"轉換地域用詞，" : L"";
        std::wstring regSC = useRegional ? L"转换地域用词，" : L"";

        std::wstring jiebaTC = engine->effectiveJieba ? L"結巴分詞，"
            : (engine->jiebaDictMissing ? L"結巴分詞(⚠️缺詞庫)，" : L"");
        std::wstring jiebaSC = engine->effectiveJieba ? L"结巴分词，"
            : (engine->jiebaDictMissing ? L"结巴分词(⚠️缺词库)，" : L"");
        std::wstring jiebaEN = engine->effectiveJieba ? L"Jieba, "
            : (engine->jiebaDictMissing ? L"Jieba (⚠️dict missing), " : L"");

        std::wstring extTC = (kIsT2S && cfg.charactersExt) ? L"擴充字，" : L"";
        std::wstring extSC = (kIsT2S && cfg.charactersExt) ? L"扩展字，" : L"";
        std::wstring extEN = (kIsT2S && cfg.charactersExt) ? L"Ext, " : L"";

        std::wstring macroTC = engine->effectiveMacroLogic ? L"巨集邏輯，" : L"";
        std::wstring macroSC = engine->effectiveMacroLogic ? L"宏逻辑，" : L"";
        std::wstring macroEN = engine->effectiveMacroLogic ? L"Macro Logic, " : L"";

        std::wstring customTC = engine->effectiveCustomDict ? L"客製，" : L"";
        std::wstring customSC = engine->effectiveCustomDict ? L"定制，" : L"";
        std::wstring customEN = engine->effectiveCustomDict ? L"Custom, " : L"";

        std::wstring compatTC = (!cfg.normalizeCompat) ? L"略過相容字，" : L"";
        std::wstring compatSC = (!cfg.normalizeCompat) ? L"略过兼容字，" : L"";
        std::wstring compatEN = (!cfg.normalizeCompat) ? L"Skip Compat, " : L"";

        std::wstring status;
        if (totalReplaced == 0) {
            if (langId == 1028 || langId == 3076 || langId == 5124) {
                status = L"ℹ️ 內容未包含需要變更的文字，未執行 " + std::wstring(modeTC) +
                         (useRegional ? L"，轉換地域用詞" : L"") +
                         (engine->effectiveMacroLogic ? L"，巨集邏輯" : L"") +
                         (engine->jiebaDictMissing ? L"，結巴分詞(⚠️缺詞庫)" : L"") +
                         L" 轉換 [耗時 " + elapsedStr + L" 秒]";
            } else if (langId == 2052 || langId == 4100) {
                status = L"ℹ️ 内容未包含需要变更的文本，未运行 " + std::wstring(modeSC) +
                         (useRegional ? L"，转换地域用词" : L"") +
                         (engine->effectiveMacroLogic ? L"，宏逻辑" : L"") +
                         (engine->jiebaDictMissing ? L"，结巴分词(⚠️缺词库)" : L"") +
                         L" 转换 [耗时 " + elapsedStr + L" 秒]";
            } else {
                status = L"ℹ️ OpenCC Plugin: no text requiring changes was found [" + elapsedStr + L" s].";
            }
        } else {
            std::wstring cntStr = FormatInt64(totalReplaced);
            std::wstring thrStr = FormatInt64(threadCount);
            if (langId == 1028 || langId == 3076 || langId == 5124) {
                status = L"✅ OpenCC Plugin 轉換完成 [" + std::wstring(modeTC) + L"，" + regTC + macroTC + jiebaTC + extTC + customTC + compatTC +
                         L"共取代 " + cntStr + L" 處，耗時 " + elapsedStr + L" 秒，" + thrStr + L" 執行緒]";
            } else if (langId == 2052 || langId == 4100) {
                status = L"✅ OpenCC Plugin 转换完成 [" + std::wstring(modeSC) + L"，" + regSC + macroSC + jiebaSC + extSC + customSC + compatSC +
                         L"共替换 " + cntStr + L" 处，耗时 " + elapsedStr + L" 秒，" + thrStr + L" 线程]";
            } else {
                status = L"✅ OpenCC Plugin completed [" + std::wstring(modeEN) + L", " + macroEN + jiebaEN + extEN + customEN + compatEN +
                         cntStr + L" replacements in " + elapsedStr + L"s, " + thrStr + L" threads]";
            }
        }
        Editor_SetStatusW(hwndView, status.c_str(), 0);
    } catch (const std::bad_alloc&) {
        Editor_SetStatusW(hwndView, PickLang(
            langId,
            L"⚠️ OpenCC Plugin: out of memory; please reduce the selection range.",
            L"⚠️ OpenCC Plugin 記憶體不足，無法完成轉換，請縮小選取範圍。",
            L"⚠️ OpenCC Plugin 内存不足，无法完成转换，请缩小选取范围。"
        ), 0);
    }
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
    return 0;
}

extern "C" UINT __stdcall GetStatusMessageID() {
    return 0;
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
    case EP_GET_STATUS_MESSAGE: {
        const UINT lid = QueryUiLangId(hwnd);
        const wchar_t* label = kIsT2S
            ? PickLang(lid, L"OpenCC Traditional to Simplified", L"OpenCC 繁轉簡", L"OpenCC 繁转简")
            : PickLang(lid, L"OpenCC Simplified to Traditional", L"OpenCC 簡轉繁", L"OpenCC 简转繁");
        return CopyStringW(reinterpret_cast<LPWSTR>(lParam), static_cast<size_t>(wParam), label);
    }
    case EP_GET_BITMAP:
        return (wParam & BITMAP_LARGE) ? IDB_ICON_24 : IDB_ICON_16;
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
        ctx.normalizeCompat = LoadNormalizeCompatPref(ctx.hwndEditor);
        ctx.useCustomDict = LoadUseCustomDictPref(ctx.hwndEditor);
        ctx.savedUseCustomDict = ctx.useCustomDict;
        ctx.useAllThreads = LoadUseAllThreadsPref(ctx.hwndEditor);
        ctx.capsSegmentDisplay = LoadCapsSegmentPref(ctx.hwndEditor);
        ctx.conversionMode = LoadConversionModePref(ctx.hwndEditor);
#ifdef OPENCC_MODE_T2S
        ctx.preferBigJieba = LoadPreferBigJiebaPref(ctx.hwndEditor);
        ctx.enableExtChars = LoadEnableExtPref(ctx.hwndEditor);
#else
        ctx.preferBigJieba = false;
        ctx.enableExtChars = false;
#endif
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
