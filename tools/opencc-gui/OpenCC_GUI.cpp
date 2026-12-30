// OpenCC GUI 0.0.8.3 - a small Windows front-end for OpenCC engines
// Pick a text file (.txt/.text/.log/.md/.srt), pick one of 23 modes, convert.
// https://github.com/skyuns/EmEditor-OpenCC-Plugin
// No dropdowns: all modes are radio buttons laid out flat. Common
// modes sit on top in bold blue; the other 15 modes are black below,
// shown by config name only, grouped by region (3 columns x 5 rows).
// File list shows 10 entries; right pane previews the first 10 lines,
// reading at most 32 KB and truncating long lines, so a huge file
// (even a 1 GB single line) cannot hang the preview.
// Place beside the engine (official bin folder). Engine detection
// order in that folder: opencc-plus.exe, opencc+.exe, opencc.exe.
// Output keeps the input extension: name_<cfg>.txt, then name_<cfg>_1.txt, _2, ... (never
// overwrites). Optional log checkbox appends to OpenCC_GUI.log
// (file names only, no paths). Files newer than the last conversion
// run are tinted light green in the list.
#define WIN32_LEAN_AND_MEAN
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <string>
#include <vector>
#include <chrono>
#include <set>
#include <algorithm>

#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "version.lib")

static const wchar_t* kCfg[23] = {
    L"s2t", L"s2tw", L"s2twp", L"s2hk",
    L"s2t_jieba", L"s2tw_jieba", L"s2twp_jieba", L"s2hk_jieba",
    L"tw2t", L"hk2t", L"jp2t",
    L"t2s", L"tw2s", L"tw2sp", L"hk2s",
    L"t2tw", L"t2hk", L"tw2sp_jieba", L"t2jp",
    L"hk2sp", L"hk2sp_jieba", L"s2hkp", L"s2hkp_jieba"
};

enum Lang { LANG_CHT = 0, LANG_CHS = 1, LANG_EN = 2 };
static Lang g_lang = LANG_EN;

struct Strings {
    const wchar_t* title;
    const wchar_t* fileLabel;
    const wchar_t* browse;
    const wchar_t* refresh;
    const wchar_t* modeLabel;
    const wchar_t* convert;
    const wchar_t* openFolder;
    const wchar_t* ready;
    const wchar_t* noFile;
    const wchar_t* noOpencc;
    const wchar_t* converting;
    const wchar_t* successFmt; // %s cfg, %s sec, %s out
    const wchar_t* failedFmt;  // %lu code
    const wchar_t* hint;
    const wchar_t* commonLabel;
    const wchar_t* otherLabel;
    const wchar_t* previewLabel;
    const wchar_t* version;
    const wchar_t* batchFmt;       // %d files
    const wchar_t* batchDoneFmt;   // %d ok, %d failed, %s sec
    const wchar_t* listLabel;
    const wchar_t* batchListLabel;
    const wchar_t* clear;
    const wchar_t* logLabel;
    const wchar_t* footer;
    const wchar_t* engineFmt; // %s engine file name, or noEngine
    const wchar_t* noEngine;
    const wchar_t* mode[23];
};

static const Strings kStr[3] = {
    { // Traditional Chinese
        L"OpenCC 檔案轉換工具",
        L"要轉換的文字檔（可拖放多個批次轉，Ctrl 可連續點選）",
        L"瀏覽…", L"重新整理",
        L"轉換模式",
        L"開始轉換", L"開啟輸出資料夾",
        L"就緒。請選擇檔案與模式。",
        L"請先選擇一個文字檔。",
        L"找不到轉換引擎（opencc-plus.exe / opencc+.exe / opencc.exe），請把本程式放在引擎同一資料夾（官方 bin 資料夾）。",
        L"正在進行轉換…",
        L"%s 轉換成功！耗時 %s 秒。輸出檔案：%s",
        L"轉換失敗（結束碼 %lu）。",
        L"輸出檔名自動加後綴，同名不覆蓋。",
        L"常用模式", L"其他模式",
        L"預覽（前十行）", L"v0.0.8.3",
        L"%d 個檔案（批次轉換）", L"批次完成：成功 %d 個，失敗 %d 個，耗時 %s 秒。",
        L"資料夾下的文字檔清單", L"拖曳的檔案清單（批次）", L"清除",
        L"紀錄", L"OpenCC 檔案轉換工具 v0.0.8.3", L"引擎：%s", L"無引擎",
        { L"簡轉繁", L"簡轉繁(台)", L"簡轉繁(台)、地域用詞", L"簡轉繁(港)",
          L"簡轉繁、結巴分詞", L"簡轉繁(台)、結巴分詞",
          L"簡轉繁(台)、地域用詞、結巴分詞", L"簡轉繁(港)、結巴分詞",
          L"繁(台)轉繁", L"繁(港)轉繁", L"日轉繁",
          L"繁轉簡", L"繁(台)轉簡", L"繁(台)轉簡、地域用詞", L"繁(港)轉簡",
          L"繁轉繁(台)", L"繁轉繁(港)",
          L"繁(台)轉簡、地域用詞、結巴分詞", L"繁轉日",
          L"繁(港)轉簡、地域用詞", L"繁(港)轉簡、地域用詞、結巴分詞",
          L"簡轉繁(港)、地域用詞", L"簡轉繁(港)、地域用詞、結巴分詞" }
    },
    { // Simplified Chinese
        L"OpenCC 文件转换工具",
        L"要转换的文本文件（可拖放多个批量转，Ctrl 可连续点选）",
        L"浏览…", L"刷新",
        L"转换模式",
        L"开始转换", L"打开输出文件夹",
        L"就绪。请选择文件与模式。",
        L"请先选择一个文本文件。",
        L"找不到转换引擎（opencc-plus.exe / opencc+.exe / opencc.exe），请把本程序放在引擎同一文件夹（官方 bin 文件夹）。",
        L"正在进行转换…",
        L"%s 转换成功！耗时 %s 秒。输出文件：%s",
        L"转换失败（结束码 %lu）。",
        L"输出文件名自动加后缀，同名不覆盖。",
        L"常用模式", L"其他模式",
        L"预览（前十行）", L"v0.0.8.3",
        L"%d 个文件（批量转换）", L"批量完成：成功 %d 个，失败 %d 个，耗时 %s 秒。",
        L"文件夹下的文本文件列表", L"拖放的文件列表（批量）", L"清除",
        L"记录", L"OpenCC 文件转换工具 v0.0.8.3", L"引擎：%s", L"无引擎",
        { L"简转繁", L"简转繁(台)", L"简转繁(台)、地域用词", L"简转繁(港)",
          L"简转繁、结巴分词", L"简转繁(台)、结巴分词",
          L"简转繁(台)、地域用词、结巴分词", L"简转繁(港)、结巴分词",
          L"繁(台)转繁", L"繁(港)转繁", L"日转繁",
          L"繁转简", L"繁(台)转简", L"繁(台)转简、地域用词", L"繁(港)转简",
          L"繁转繁(台)", L"繁转繁(港)",
          L"繁(台)转简、地域用词、结巴分词", L"繁转日",
          L"繁(港)转简、地域用词", L"繁(港)转简、地域用词、结巴分词",
          L"简转繁(港)、地域用词", L"简转繁(港)、地域用词、结巴分词" }
    },
    { // English
        L"OpenCC Convert Tool",
        L"Text file(s) to convert (drop multiple for batch, Ctrl-click to select)",
        L"Browse…", L"Refresh",
        L"Conversion mode",
        L"Convert", L"Open output folder",
        L"Ready. Choose a file and a mode.",
        L"Please choose a text file first.",
        L"No conversion engine found (opencc-plus.exe / opencc+.exe / opencc.exe). Put this program in the same folder as the engine (the official bin folder).",
        L"Converting…",
        L"%s converted successfully! Time: %s sec. Output: %s",
        L"Conversion failed (exit code %lu).",
        L"Output gets a suffix; existing files are never overwritten.",
        L"Common modes", L"Other modes",
        L"Preview (first 10 lines)", L"v0.0.8.3",
        L"%d files (batch)", L"Batch done: %d succeeded, %d failed, %s sec.",
        L"Text files in folder", L"Dropped files (batch)", L"Clear",
        L"Log", L"OpenCC Convert Tool v0.0.8.3", L"Engine: %s", L"no engine",
        { L"S to T", L"S to T (TW)", L"S to T (TW), regional", L"S to T (HK)",
          L"S to T, Jieba", L"S to T (TW), Jieba",
          L"S to T (TW), regional, Jieba", L"S to T (HK), Jieba",
          L"T (TW) to T", L"T (HK) to T", L"JP to T",
          L"T to S", L"T (TW) to S", L"T (TW) to S, regional", L"T (HK) to S",
          L"T to T (TW)", L"T to T (HK)",
          L"T (TW) to S, regional, Jieba", L"T to JP",
          L"T (HK) to S, regional", L"T (HK) to S, regional, Jieba",
          L"S to T (HK), regional", L"S to T (HK), regional, Jieba" }
    }
};

enum {
    IDC_FILE_EDIT = 1001, IDC_BROWSE, IDC_REFRESH, IDC_FILE_LIST,
    IDC_CONVERT, IDC_OPEN_FOLDER, IDC_STATUS,
    IDC_FILE_LABEL, IDC_COMMON_LABEL, IDC_OTHER_LABEL, IDC_HINT,
    IDC_PREVIEW_LABEL, IDC_PREVIEW, IDC_VERSION, IDC_LIST_LABEL, IDC_CLEAR, IDC_URL,
    IDC_LOG, IDC_FOOTER,
    IDC_LANG_BASE = 1100,   // +0 CHT, +1 CHS, +2 EN (radio, no dropdown)
    IDC_MODE_BASE = 1200    // + cfg index (radio, all 23 laid out flat)
};

// Display order. Common modes, S->T then T->S per row:
//   s2tw / tw2s, s2twp / tw2sp,
//   s2tw_jieba / tw2sp_jieba (official CLI has no tw2s_jieba;
//          tw2sp_jieba is its jieba config for the T->S direction)
//   s2t / t2s (plain, no Taiwan variants)
static const int kCommon[8] = { 1, 12, 2, 13, 5, 17, 0, 11 };
// Other modes: config name only, same region together, 3 columns x 5:
//   s2twp_jieba    tw2t          t2tw
//   s2hk           hk2s          hk2t
//   s2hkp          hk2sp         t2hk
//   s2hkp_jieba    hk2sp_jieba   s2hk_jieba
//   s2t_jieba      jp2t          t2jp
static const int kOther[15] = { 6, 8, 15, 3, 14, 9, 21, 19, 16,
                                22, 20, 7, 4, 10, 18 };

static HWND g_hwnd = nullptr;
static HFONT g_font = nullptr;
static HFONT g_fontBold = nullptr;
static HBRUSH g_brushCommon = nullptr;
static HBRUSH g_brushBatch = nullptr;
static std::wstring g_previewPath;
static std::wstring g_previewEncoding; // detected, for the preview label
static std::wstring g_exeDir;
static std::wstring g_lastOutput;
static std::wstring g_enginePath; // full path, empty if none found
static std::wstring g_engineName; // file name only, for display
static std::wstring g_engineVersion; // from the exe version resource
static std::wstring g_engineDate;    // engine file date, YYYY-MM-DD
static std::vector<std::wstring> g_batch; // >1: batch convert these
static bool g_settingText = false;        // programmatic edit change
static int g_batchSource = 0; // 0 none, 1 dropped/browse, 2 list Ctrl-select
static bool BatchMode() { return g_batch.size() > 1; }
// Only dropped/browse batches replace the list pane (tint + title).
// List Ctrl-select keeps the folder list so selection can continue.
static bool DroppedBatch() { return BatchMode() && g_batchSource == 1; }
// Files whose mtime is later than the last conversion run start are
// tinted light green, so fresh outputs stand out in the list.
static FILETIME g_runStart = {};
static std::set<std::wstring> g_newFiles;

static std::wstring ExeDir() {
    wchar_t buf[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    PathRemoveFileSpecW(buf);
    return buf;
}

static HWND Ctrl(int id) { return GetDlgItem(g_hwnd, id); }

static void SetText(int id, const wchar_t* s) { SetWindowTextW(Ctrl(id), s); }

static void RefreshPreviewLabel() {
    std::wstring label = kStr[g_lang].previewLabel;
    if (!g_previewEncoding.empty()) label += L" \u00b7 " + g_previewEncoding;
    SetText(IDC_PREVIEW_LABEL, label.c_str());
}

static void RefreshFileList() {
    HWND list = Ctrl(IDC_FILE_LIST);
    SendMessageW(list, LB_RESETCONTENT, 0, 0);
    g_newFiles.clear();
    static const wchar_t* kExts[5] = { L"txt", L"text", L"log", L"md", L"srt" };
    for (int e = 0; e < 5; e++) {
        std::wstring pat = g_exeDir + L"\\*." + kExts[e];
        WIN32_FIND_DATAW fd{};
        HANDLE h = FindFirstFileW(pat.c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
                    lstrcmpiW(fd.cFileName, L"OpenCC_GUI.log") != 0) {
                    if ((g_runStart.dwLowDateTime || g_runStart.dwHighDateTime) &&
                        CompareFileTime(&fd.ftLastWriteTime, &g_runStart) > 0)
                        g_newFiles.insert(fd.cFileName);
                    SendMessageW(list, LB_ADDSTRING, 0, (LPARAM)fd.cFileName);
                }
            } while (FindNextFileW(h, &fd));
            FindClose(h);
        }
    }
}

static void RefreshModeLabels() {
    const Strings& s = kStr[g_lang];
    for (int i = 0; i < 8; i++) {
        int cfg = kCommon[i];
        wchar_t line[160];
        wsprintfW(line, L"%s  %s", s.mode[cfg], kCfg[cfg]);
        SetText(IDC_MODE_BASE + cfg, line);
    }
    for (int i = 0; i < 15; i++) {
        int cfg = kOther[i];
        SetText(IDC_MODE_BASE + cfg, kCfg[cfg]); // config name only
    }
}

static int SelectedMode() {
    for (int i = 0; i < 23; i++)
        if (SendMessageW(Ctrl(IDC_MODE_BASE + i), BM_GETCHECK, 0, 0) == BST_CHECKED)
            return i;
    return 1; // s2tw
}


// Engine build date from the PE header TimeDateStamp (UTC), so
// copying or re-extracting the engine cannot change the date shown
// the way its last-write time would. Returns false when the header
// is missing or the stamp is implausible (zero / reproducible-build
// hash), leaving the caller to fall back to the file time.
static bool ReadPeBuildDate(std::wstring& out) {
    HANDLE h = CreateFileW(g_enginePath.c_str(), GENERIC_READ,
                           FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    bool ok = false;
    BYTE dos[64] = {};
    DWORD got = 0;
    LONG peOff = 0;
    if (ReadFile(h, dos, sizeof(dos), &got, nullptr) &&
        got == sizeof(dos) && dos[0] == 'M' && dos[1] == 'Z') {
        memcpy(&peOff, dos + 0x3C, sizeof(peOff));
    }
    BYTE pe[24] = {}; // signature + COFF header
    if (peOff > 0 && peOff < 1024 * 1024 &&
        SetFilePointer(h, peOff, nullptr, FILE_BEGIN) !=
            INVALID_SET_FILE_POINTER &&
        ReadFile(h, pe, sizeof(pe), &got, nullptr) &&
        got == sizeof(pe) && pe[0] == 'P' && pe[1] == 'E' &&
        pe[2] == 0 && pe[3] == 0) {
        DWORD ts = 0;
        memcpy(&ts, pe + 8, sizeof(ts)); // TimeDateStamp
        // Plausible build dates only: 2000-01-01 .. 2100-01-01 UTC.
        if (ts >= 946684800u && ts < 4102444800u) {
            ULONGLONG ft64 = ((ULONGLONG)ts + 11644473600ull) * 10000000ull;
            FILETIME ft{};
            ft.dwLowDateTime = (DWORD)ft64;
            ft.dwHighDateTime = (DWORD)(ft64 >> 32);
            SYSTEMTIME st{};
            if (FileTimeToSystemTime(&ft, &st)) {
                wchar_t buf[32];
                wsprintfW(buf, L"%04d-%02d-%02d",
                          st.wYear, st.wMonth, st.wDay);
                out = buf;
                ok = true;
            }
        }
    }
    CloseHandle(h);
    return ok;
}

// Engine version from its version resource (FileVersion, else
// ProductVersion, else the fixed file version) and build date from
// the PE header, falling back to the file's last-write time.
// Either may stay empty.
static void ReadEngineInfo() {
    g_engineVersion.clear();
    g_engineDate.clear();
    if (!ReadPeBuildDate(g_engineDate)) {
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (GetFileAttributesExW(g_enginePath.c_str(),
                                 GetFileExInfoStandard, &fad)) {
            FILETIME local{};
            SYSTEMTIME st{};
            if (FileTimeToLocalFileTime(&fad.ftLastWriteTime, &local) &&
                FileTimeToSystemTime(&local, &st)) {
                wchar_t buf[32];
                wsprintfW(buf, L"%04d-%02d-%02d",
                          st.wYear, st.wMonth, st.wDay);
                g_engineDate = buf;
            }
        }
    }
    DWORD handle = 0;
    DWORD size = GetFileVersionInfoSizeW(g_enginePath.c_str(), &handle);
    if (!size) return;
    std::vector<BYTE> data(size);
    if (!GetFileVersionInfoW(g_enginePath.c_str(), 0, size, data.data()))
        return;
    struct LangCp { WORD lang; WORD cp; }* trans = nullptr;
    UINT transLen = 0;
    if (VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation",
                       (void**)&trans, &transLen) && transLen >= sizeof(LangCp)) {
        const wchar_t* keys[2] = { L"FileVersion", L"ProductVersion" };
        for (int k = 0; k < 2 && g_engineVersion.empty(); k++) {
            wchar_t sub[96];
            wsprintfW(sub, L"\\StringFileInfo\\%04x%04x\\%s",
                      trans[0].lang, trans[0].cp, keys[k]);
            wchar_t* val = nullptr;
            UINT valLen = 0;
            if (VerQueryValueW(data.data(), sub, (void**)&val, &valLen) &&
                val && valLen > 1) {
                std::wstring v(val, valLen - 1);
                size_t b = v.find_first_not_of(L" \t");
                size_t e = v.find_last_not_of(L" \t");
                if (b != std::wstring::npos) g_engineVersion = v.substr(b, e - b + 1);
            }
        }
    }
    if (g_engineVersion.empty()) {
        VS_FIXEDFILEINFO* ffi = nullptr;
        UINT ffiLen = 0;
        if (VerQueryValueW(data.data(), L"\\", (void**)&ffi, &ffiLen) && ffi) {
            wchar_t buf[64];
            wsprintfW(buf, L"%u.%u.%u.%u",
                      HIWORD(ffi->dwFileVersionMS), LOWORD(ffi->dwFileVersionMS),
                      HIWORD(ffi->dwFileVersionLS), LOWORD(ffi->dwFileVersionLS));
            g_engineVersion = buf;
        }
    }
}

// Engine detection, same folder first, in this order:
// opencc-plus.exe -> opencc+.exe -> opencc.exe. The official
// opencc.exe is also accepted from PATH as before.
static bool DetectEngine() {
    static const wchar_t* kEngines[3] = {
        L"opencc-plus.exe", L"opencc+.exe", L"opencc.exe"
    };
    for (int i = 0; i < 3; i++) {
        std::wstring cand = g_exeDir + L"\\" + kEngines[i];
        if (PathFileExistsW(cand.c_str())) {
            g_enginePath = cand;
            g_engineName = kEngines[i];
            ReadEngineInfo();
            return true;
        }
    }
    wchar_t found[MAX_PATH] = {};
    if (SearchPathW(nullptr, L"opencc.exe", nullptr, MAX_PATH, found, nullptr)) {
        g_enginePath = found;
        g_engineName = L"opencc.exe";
        ReadEngineInfo();
        return true;
    }
    g_enginePath.clear();
    g_engineName.clear();
    g_engineVersion.clear();
    g_engineDate.clear();
    return false;
}

static std::wstring EngineLabel() {
    const Strings& s = kStr[g_lang];
    if (g_engineName.empty()) {
        wchar_t buf[256];
        wsprintfW(buf, s.engineFmt, s.noEngine);
        return buf;
    }
    std::wstring detail = g_engineName;
    if (!g_engineVersion.empty()) detail += L" " + g_engineVersion;
    if (!g_engineDate.empty()) detail += L" (" + g_engineDate + L")";
    wchar_t buf[512];
    wsprintfW(buf, s.engineFmt, detail.c_str());
    return buf;
}

static void RefreshEngineDisplay() {
    const Strings& s = kStr[g_lang];
    DetectEngine();
    std::wstring title = std::wstring(s.title) + L" - " + EngineLabel();
    SetWindowTextW(g_hwnd, title.c_str());
    std::wstring footer = std::wstring(s.footer) + L"  " + EngineLabel();
    SetText(IDC_FOOTER, footer.c_str());
}

static void ApplyLanguage() {
    const Strings& s = kStr[g_lang];
    RefreshEngineDisplay();
    SetText(IDC_FILE_LABEL, s.fileLabel);
    SetText(IDC_BROWSE, s.browse);
    SetText(IDC_REFRESH, s.refresh);
    SetText(IDC_COMMON_LABEL, s.commonLabel);
    SetText(IDC_OTHER_LABEL, s.otherLabel);
    SetText(IDC_CONVERT, s.convert);
    SetText(IDC_OPEN_FOLDER, s.openFolder);
    SetText(IDC_HINT, s.hint);
    RefreshPreviewLabel();
    SetText(IDC_LIST_LABEL, DroppedBatch() ? s.batchListLabel : s.listLabel);
    SetText(IDC_CLEAR, s.clear);
    if (BatchMode()) {
        wchar_t label[128];
        wsprintfW(label, s.batchFmt, (int)g_batch.size());
        g_settingText = true;
        SetText(IDC_FILE_EDIT, label);
        g_settingText = false;
    }
    SetText(IDC_LOG, s.logLabel);
    SetText(IDC_STATUS, s.ready); // engine shown in title/footer, not repeated here
    RefreshModeLabels();
}

static std::wstring SelectedFile() {
    wchar_t buf[32768] = {};
    GetWindowTextW(Ctrl(IDC_FILE_EDIT), buf, 32768);
    std::wstring f = buf;
    // Trim spaces and quotes
    size_t b = f.find_first_not_of(L" \t\"");
    size_t e = f.find_last_not_of(L" \t\"");
    if (b == std::wstring::npos) return L"";
    f = f.substr(b, e - b + 1);
    if (PathIsRelativeW(f.c_str())) f = g_exeDir + L"\\" + f;
    return f;
}

static void SetBatch(const std::vector<std::wstring>& files);

// name_<cfg>.txt, then name_<cfg>_1.txt ...
static std::wstring MakeOutputPath(const std::wstring& in, const wchar_t* cfg) {
    wchar_t dir[MAX_PATH] = {}, name[MAX_PATH] = {};
    lstrcpynW(dir, in.c_str(), MAX_PATH);
    PathRemoveFileSpecW(dir);
    lstrcpynW(name, PathFindFileNameW(in.c_str()), MAX_PATH);
    PathRemoveExtensionW(name);
    const wchar_t* ext = PathFindExtensionW(in.c_str());
    std::wstring extStr = (ext && *ext) ? ext : L".txt";
    std::wstring base = std::wstring(dir) + L"\\" + name + L"_" + cfg;
    std::wstring out = base + extStr;
    for (int i = 1; PathFileExistsW(out.c_str()); i++)
        out = base + L"_" + std::to_wstring(i) + extStr;
    return out;
}

// Preview encoding detection. The preview used to decode everything
// that was not UTF-8/UTF-16LE-BOM as the system ANSI code page, so a
// GBK file previewed on a Traditional Chinese (Big5) system showed
// mojibake, and UTF-16 without a BOM was garbled too. Now several
// candidate decodings are scored and the best one is shown, with the
// detected encoding named in the preview label:
//   UTF-8, Big5 (CP950, incl. HKSCS chars Windows maps there),
//   GBK (CP936) / GB18030 (CP54936, when 4-byte sequences appear),
//   UTF-16 LE/BE with or without BOM.
// Scoring rewards common Chinese characters, ASCII and newlines, and
// penalises control/private-use/replacement characters, structurally
// invalid Big5/GB byte sequences, and characters from the wrong
// script (e.g. simplified-only characters in a Big5 decoding).
// Detection only affects the preview display; conversion still calls
// opencc.exe exactly as before.
// Character sets are sorted by code point for binary search.
static const wchar_t kSharedChars[] = L"一上下不且中了亮人今他但低你光入冬冷出分到前北南厚去只可右吧呀呢哦啊喜嗯因土在地城夏外多大天她好如字它小少就屋山左市希年床得心必忘忙快念思想意慢我或房所敢文新日早明星春昨是晚暖暗月有望木村林果桌森椅正死水江河洋海港渴湖火灰然生白的知短秋秒窄粉素索紫者而肯能色花草薄要言路重金雨雪需高黑";
static const wchar_t kTradChars[] = L"乾來個們內凍厭厲參問嗎嘆嘔嘗國圍園圓圖團堅場塊塵墜墳壇壓壞壩壯壺壽夠夢夾奧奪奮妝婦媽嫻嬰學實寧寫寵寶將專尋對導屆屬島嶺巖師帳帶幣幫幹幾庫廁廟廠廢廣廳彈彌彎彙彥後徑從復徵徹恆恥悅惡惱愛態慘慣慶憂憐憲憶懇應懲懶懷懸懼戀戇戶拋拚捨掃揚換損搖搗搶摺撐撥撫撲撿擁擋據擠擬擴擺擾攏攔攙攜攝攢敵數斂斃斷於時晉曬書會東條楊楓業極榮構槍槓樁樂樓樞樸樹橋機橫檢檯檳櫃櫻欄權歐歡歲歷歸殘殼毀氣氫氬決沒沖況涼淚淨淵淺測湯漢澀濕濟濤濫濱瀉瀋瀏瀕瀘瀝瀟瀾灑灣災為烏無煉煙煩熱燈燒燙營燦燭爛爭爺爾牆牘犧狀狹獅獨獵獸獻現瑋瑤瑩璣環瓊產甦畫異當疊痙瘋瘍療癆癡癢癥癧發盜盤盧睜睞瞞瞭矯碼磚礙礦礪祇祕禪禮禱禿種稱穀穌積穎穢穩穫窩窮竄竊競筆筍節範築篤篩簍簡簷簽簾籃籌籠籲粵糧糰糾紀約紅紋納紐純紙級紛紡細紳紹終絃組結絕絞絡給絨統絲綁經綜綢綣綫綬維綰綱網綴綸綹綺綻綽綾綿緄緇緊緋緍緎總績繃繅繆繈繒織繕繚繞繟繡繢繩繪繫繭繮繯繰繳繹繽繾繿纈纊續纍纏纓纔纖纘纙纚纜纝纞聖聞聽與萬葉號裡覺討記試話該認語誠說誰課談請謝識議讀變讓車這進運過達遠適遲選還邊郵鄉醫銀銷錢鍵鏡鐵長門開間閱關隻雖雙雲電須頭願風飛馬髮魚鳥麗麥麵麼黃點黨齊齒齡龍龜";
static const wchar_t kSimpChars[] = L"万与专业东丝个为丽乌乐乡书争于产从们会党关兽内写冲决况冻净凉几医卢厂厅历厉压厌厕参双变叠叶号叹吁吗听呕团园围国图圆圣场坏块坚坛坝坟坠墙壮壳壶复够头夹夺奋奥妆妇妈娴婴学宁宝实宠宪对寻导寿将尔尘尝届属岁岛岩岭币师帐帘带帮广庆库应庙废开异弥弦弯弹归当彦彻征径忆忧怀态怜总恋恒恳恶恼悦悬惧惨惩惯愿懒戆户扑扩扫扬扰抚抛抢拟拢拥拦拨挡挤损捡换捣据搀携摄摆摇撑攒敌敛数断无时晋晒朴机权杠条来杨极构枢枪枫柜栏树桥桩梦检楼槟横樱檐欢欧残毁毙气氢氩汇汉汤没沥泪泸泻洒浅测济浏涛涩渊湾湿滥滨潇澜濒灯灾灿点炼烂烛烟烦烧烫热爱爷牍牺状独狭狮猎献玑玮环现琼瑶电画疗疡疬疯症痉痒痨痴盗盘睁睐瞒矫矿码砖砺碍礼祷禅秃种秘积称秽稣稳穷窃窜窝竞笃笋笔笼筑筛筹签简篓篮粤粮紧累纠红纤约级纩纪纯纲纳纶纷纸纹纺纽线组绅细织终绍绎经绑绒结绕绘给络绝绞统绣绩绫续绮绯绰绲绳维绵绶绷绸绺绻综绽绾缀缁缂缆缋缗缛缠缡缤缨缪缫缬缭缮缯缰缱缲缳缴缵网耻舍节范茧荣获莹营虽襁觉认讨让议记识试诚话该语说请读课谁谈谢车边达过运还这进远迟适选邮钱铁银销键镜长门问间闻阅须颖风飞马鱼鸟麦黄齐齿龄龙龟";

static bool InCharSet(const wchar_t* set, wchar_t ch) {
    size_t n = 0;
    while (set[n]) n++;
    return std::binary_search(set, set + n, ch);
}

// bias: +1 Traditional, -1 Simplified, 0 neutral (UTF-8/UTF-16)
static int ScorePreviewText(const std::wstring& text, int bias) {
    int score = 0;
    for (wchar_t ch : text) {
        unsigned int o = (unsigned int)ch;
        if (ch == L'\n' || ch == L'\r' || ch == L'\t') score += 4;
        else if (o >= 0x20 && o <= 0x7E) score += 3;
        else if (o >= 0x4E00 && o <= 0x9FFF) {
            score += 3;
            if (InCharSet(kSharedChars, ch)) score += 5;
            else if (InCharSet(kTradChars, ch)) score += (bias >= 0 ? 5 : -5);
            else if (InCharSet(kSimpChars, ch)) score += (bias <= 0 ? 5 : -5);
        }
        else if (o >= 0x3400 && o <= 0x4DBF) score += 0; // CJK ext. A
        else if ((o >= 0x3000 && o <= 0x303F) ||
                 (o >= 0xFF00 && o <= 0xFF60)) score += 3;
        else if (o == 0x2018 || o == 0x2019 || o == 0x201C || o == 0x201D ||
                 o == 0x2026 || o == 0x00B7 || o == 0x2014 || o == 0x2013)
            score += 2;
        else if (o >= 0x3040 && o <= 0x30FF) score += 1; // kana
        else if (o >= 0xAC00 && o <= 0xD7AF) score += 0; // Hangul
        else if (o < 0x20 || (o >= 0x7F && o <= 0x9F)) score -= 8;
        else if ((o >= 0xE000 && o <= 0xF8FF) || o == 0xFFFD ||
                 (o >= 0xD800 && o <= 0xDFFF)) score -= 8;
        else score -= 2;
    }
    return score;
}

// Count structurally invalid sequences for Big5 / GB byte layouts.
// GB18030 four-byte sequences count as valid GB (and set *hasGb18030).
static int StructuralInvalid(const unsigned char* p, DWORD len, bool big5,
                             bool* hasGb18030) {
    int invalid = 0;
    DWORD i = 0;
    while (i < len) {
        unsigned char b = p[i];
        if (b < 0x80) {
            if (b < 0x20 && b != '\t' && b != '\n' && b != '\r') invalid++;
            i++;
            continue;
        }
        if (!big5 && i + 3 < len && b >= 0x81 && b <= 0xFE &&
            p[i + 1] >= 0x30 && p[i + 1] <= 0x39 &&
            p[i + 2] >= 0x81 && p[i + 2] <= 0xFE &&
            p[i + 3] >= 0x30 && p[i + 3] <= 0x39) {
            if (hasGb18030) *hasGb18030 = true;
            i += 4;
            continue;
        }
        if (i + 1 >= len) break; // truncated by the 32 KB cap
        unsigned char t = p[i + 1];
        bool ok = (b >= 0x81 && b <= 0xFE) &&
                  (big5 ? ((t >= 0x40 && t <= 0x7E) || (t >= 0xA1 && t <= 0xFE))
                        : (t >= 0x40 && t <= 0xFE && t != 0x7F));
        if (ok) i += 2;
        else { invalid++; i++; }
    }
    return invalid;
}

// Decode with a Windows code page. Tries strict first (trimming up to
// 3 tail bytes the 32 KB cap may have cut mid-character); on failure
// falls back to a lossy decode and reports strictOk=false.
static bool DecodeCodePage(UINT cp, const char* p, DWORD len,
                           std::wstring& out, bool& strictOk) {
    strictOk = false;
    for (DWORD trim = 0; trim <= 3 && len > trim; trim++) {
        int n = MultiByteToWideChar(cp, MB_ERR_INVALID_CHARS, p,
                                    (int)(len - trim), nullptr, 0);
        if (n > 0) {
            out.resize(n);
            MultiByteToWideChar(cp, MB_ERR_INVALID_CHARS, p,
                                (int)(len - trim), out.data(), n);
            strictOk = true;
            return true;
        }
    }
    int n = MultiByteToWideChar(cp, 0, p, (int)len, nullptr, 0);
    if (n <= 0) return false;
    out.resize(n);
    MultiByteToWideChar(cp, 0, p, (int)len, out.data(), n);
    return true;
}

static std::wstring DecodeUtf16(const unsigned char* p, DWORD len, bool be) {
    std::wstring out;
    out.reserve(len / 2);
    for (DWORD i = 0; i + 1 < len; i += 2) {
        unsigned int v = be ? (p[i] << 8) | p[i + 1]
                            : (p[i + 1] << 8) | p[i];
        out.push_back((wchar_t)v);
    }
    return out;
}

// Preview: first 10 lines only, hard-capped. Reads at most 32 KB from
// the start of the file and truncates each displayed line, so even a
// 1 GB file whose first line is 1 GB cannot hang or flood the pane.
static void UpdatePreview() {
    std::wstring path = !g_previewPath.empty() ? g_previewPath
        : (BatchMode() ? g_batch[0] : SelectedFile());
    if (path.empty()) {
        g_previewEncoding.clear(); RefreshPreviewLabel();
        SetText(IDC_PREVIEW, L""); return;
    }
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        g_previewEncoding.clear(); RefreshPreviewLabel();
        SetText(IDC_PREVIEW, L""); return;
    }
    const DWORD kMaxRead = 32 * 1024;
    std::vector<char> buf(kMaxRead);
    DWORD got = 0;
    ReadFile(h, buf.data(), kMaxRead, &got, nullptr);
    CloseHandle(h);
    if (got == 0) {
        g_previewEncoding.clear(); RefreshPreviewLabel();
        SetText(IDC_PREVIEW, L""); return;
    }
    const unsigned char* p = (const unsigned char*)buf.data();

    std::wstring text;
    const wchar_t* encoding = L"";
    if (got >= 2 && p[0] == 0xFF && p[1] == 0xFE) {
        text = DecodeUtf16(p + 2, got - 2, false);
        encoding = L"UTF-16 LE";
    } else if (got >= 2 && p[0] == 0xFE && p[1] == 0xFF) {
        text = DecodeUtf16(p + 2, got - 2, true);
        encoding = L"UTF-16 BE";
    } else if (got >= 3 && p[0] == 0xEF && p[1] == 0xBB && p[2] == 0xBF) {
        bool strict = false;
        DecodeCodePage(CP_UTF8, buf.data() + 3, got - 3, text, strict);
        encoding = L"UTF-8";
    } else {
        bool allAscii = true;
        for (DWORD i = 0; i < got; i++)
            if (p[i] >= 0x80 || (p[i] < 0x20 && p[i] != '\t' &&
                                 p[i] != '\n' && p[i] != '\r'))
                allAscii = false;
        struct Cand { std::wstring text; const wchar_t* name; double avg; };
        std::vector<Cand> cands;
        auto addCand = [&](std::wstring t, const wchar_t* name, int bias,
                           int invalid, double prior) {
            if (t.empty()) return;
            double avg = (ScorePreviewText(t, bias) - invalid * 8) /
                             (double)t.size() + prior;
            cands.push_back({ std::move(t), name, avg });
        };
        UINT acp = GetACP();
        {   // UTF-8 only competes when strictly valid
            std::wstring t; bool strict = false;
            if (DecodeCodePage(CP_UTF8, buf.data(), got, t, strict) && strict)
                addCand(t, allAscii ? L"ASCII" : L"UTF-8", 0, 0, 0.3);
        }
        {   // Big5 (CP950)
            std::wstring t; bool strict = false;
            if (DecodeCodePage(950, buf.data(), got, t, strict))
                addCand(t, L"Big5", +1,
                        StructuralInvalid(p, got, true, nullptr),
                        acp == 950 ? 0.15 : 0.0);
        }
        {   // GBK (CP936), or GB18030 (CP54936) with 4-byte sequences
            bool hasGb18030 = false;
            int invalid = StructuralInvalid(p, got, false, &hasGb18030);
            std::wstring t; bool strict = false;
            UINT cp = hasGb18030 ? 54936 : 936;
            if (DecodeCodePage(cp, buf.data(), got, t, strict) ||
                (hasGb18030 && DecodeCodePage(936, buf.data(), got, t, strict)))
                addCand(t, hasGb18030 ? L"GB18030" : L"GBK", -1, invalid,
                        acp == 936 ? 0.15 : 0.0);
        }
        // UTF-16 without BOM (LE and BE). The -0.2 prior means it must
        // actually look like UTF-16 (newlines/ASCII as 0A 00 / 00 0A,
        // common characters) to beat an 8-bit decoding.
        addCand(DecodeUtf16(p, got, false), L"UTF-16 LE", 0, 0, -0.2);
        addCand(DecodeUtf16(p, got, true), L"UTF-16 BE", 0, 0, -0.2);
        if (acp != 950 && acp != 936 && acp != CP_UTF8) {
            std::wstring t; bool strict = false;
            if (DecodeCodePage(acp, buf.data(), got, t, strict))
                addCand(t, L"ANSI", 0, 0, 0.0);
        }
        const Cand* best = nullptr;
        for (const Cand& c : cands)
            if (!best || c.avg > best->avg) best = &c;
        if (best) { text = best->text; encoding = best->name; }
    }
    g_previewEncoding = encoding;
    RefreshPreviewLabel();

    const size_t kMaxLine = 120; // chars shown per line
    std::wstring out;
    size_t pos = 0;
    for (int line = 0; line < 10 && pos < text.size(); line++) {
        size_t eol = text.find(L'\n', pos);
        std::wstring one = (eol == std::wstring::npos)
            ? text.substr(pos) : text.substr(pos, eol - pos);
        if (!one.empty() && one.back() == L'\r') one.pop_back();
        // Embedded NULs (misdetected binary) would truncate the edit
        // control text; show them as spaces instead.
        for (wchar_t& ch : one) if (ch == L'\0') ch = L' ';
        if (one.size() > kMaxLine) one = one.substr(0, kMaxLine) + L"…";
        if (line) out += L"\r\n";
        out += one;
        if (eol == std::wstring::npos) break;
        pos = eol + 1;
    }
    SetText(IDC_PREVIEW, out.c_str());
}

static void SetBatch(const std::vector<std::wstring>& files) {
    g_batchSource = 1;
    g_batch = files;
    g_previewPath = files.empty() ? L"" : files[0];
    wchar_t label[128];
    wsprintfW(label, kStr[g_lang].batchFmt, (int)files.size());
    g_settingText = true;
    SetText(IDC_FILE_EDIT, label);
    g_settingText = false;
    // Left pane switches to the dropped/batch files, tinted, with a
    // changed title; Clear restores the folder list.
    SetText(IDC_LIST_LABEL, kStr[g_lang].batchListLabel);
    HWND list = Ctrl(IDC_FILE_LIST);
    SendMessageW(list, LB_RESETCONTENT, 0, 0);
    for (auto& f : files)
        SendMessageW(list, LB_ADDSTRING, 0, (LPARAM)PathFindFileNameW(f.c_str()));
    SendMessageW(list, LB_SETCURSEL, 0, 0);
    InvalidateRect(list, nullptr, TRUE);
    InvalidateRect(Ctrl(IDC_FILE_EDIT), nullptr, TRUE);
    EnableWindow(Ctrl(IDC_CLEAR), TRUE);
    EnableWindow(Ctrl(IDC_REFRESH), FALSE);
    UpdatePreview();
}

// Leave batch mode: restore the folder TXT list, title and colours.
static void ExitBatch(bool clearEdit) {
    if (!BatchMode() && g_batch.empty()) return;
    g_batch.clear();
    g_batchSource = 0;
    g_previewPath.clear();
    if (clearEdit) {
        g_settingText = true;
        SetText(IDC_FILE_EDIT, L"");
        g_settingText = false;
    }
    SetText(IDC_LIST_LABEL, kStr[g_lang].listLabel);
    RefreshFileList();
    SendMessageW(Ctrl(IDC_FILE_LIST), LB_SETSEL, FALSE, (LPARAM)-1);
    InvalidateRect(Ctrl(IDC_FILE_LIST), nullptr, TRUE);
    InvalidateRect(Ctrl(IDC_FILE_EDIT), nullptr, TRUE);
    EnableWindow(Ctrl(IDC_CLEAR), FALSE);
    EnableWindow(Ctrl(IDC_REFRESH), TRUE);
    SetText(IDC_STATUS, kStr[g_lang].ready);
    UpdatePreview();
}


// Keep the blue list selection in sync with the file edit box.
// If the edit text names a file that is in the folder list (by bare
// name or by full path inside the exe folder), select that entry;
// otherwise clear the blue selection entirely -- the name in the box
// is no longer that file (or there is no name at all).
static void SyncListSelectionToEdit() {
    if (DroppedBatch()) return;
    HWND list = Ctrl(IDC_FILE_LIST);
    wchar_t buf[32768] = {};
    GetWindowTextW(Ctrl(IDC_FILE_EDIT), buf, 32768);
    std::wstring f = buf;
    size_t b = f.find_first_not_of(L" \t\"");
    size_t e = f.find_last_not_of(L" \t\"");
    std::wstring name;
    if (b != std::wstring::npos) {
        f = f.substr(b, e - b + 1);
        // Only a file inside the exe folder can be in the list.
        wchar_t dir[MAX_PATH] = {};
        lstrcpynW(dir, f.c_str(), MAX_PATH);
        PathRemoveFileSpecW(dir);
        if (PathIsRelativeW(f.c_str()) ||
            lstrcmpiW(dir, g_exeDir.c_str()) == 0)
            name = PathFindFileNameW(f.c_str());
    }
    int found = -1;
    if (!name.empty()) {
        int n = (int)SendMessageW(list, LB_GETCOUNT, 0, 0);
        for (int i = 0; i < n; i++) {
            wchar_t item[MAX_PATH] = {};
            SendMessageW(list, LB_GETTEXT, i, (LPARAM)item);
            if (lstrcmpiW(item, name.c_str()) == 0) { found = i; break; }
        }
    }
    SendMessageW(list, LB_SETSEL, FALSE, (LPARAM)-1);
    if (found >= 0) {
        SendMessageW(list, LB_SETSEL, TRUE, found);
        SendMessageW(list, LB_SETCARETINDEX, found, FALSE);
    }
    InvalidateRect(list, nullptr, TRUE);
    // Clear is available whenever there is something to clear:
    // a single file in the box counts, not only a batch.
    EnableWindow(Ctrl(IDC_CLEAR), !f.empty() || BatchMode());
}

// Clear everything: batch or single file, edit box, blue selection
// and preview all go back to the plain folder list.
static void ClearSelection() {
    bool wasDropped = DroppedBatch();
    g_batch.clear();
    g_batchSource = 0;
    g_previewPath.clear();
    g_settingText = true;
    SetText(IDC_FILE_EDIT, L"");
    g_settingText = false;
    if (wasDropped) {
        SetText(IDC_LIST_LABEL, kStr[g_lang].listLabel);
        RefreshFileList();
    }
    SendMessageW(Ctrl(IDC_FILE_LIST), LB_SETSEL, FALSE, (LPARAM)-1);
    InvalidateRect(Ctrl(IDC_FILE_LIST), nullptr, TRUE);
    InvalidateRect(Ctrl(IDC_FILE_EDIT), nullptr, TRUE);
    EnableWindow(Ctrl(IDC_CLEAR), FALSE);
    EnableWindow(Ctrl(IDC_REFRESH), TRUE);
    SetText(IDC_STATUS, kStr[g_lang].ready);
    UpdatePreview();
}

// Only plain-text extensions that are safe to convert. Other types
// (code, config, binary) are deliberately not opened: this is a
// simple tool, and converting them could break them.
static bool IsTextFile(const std::wstring& f) {
    const wchar_t* ext = PathFindExtensionW(f.c_str());
    if (!ext) return false;
    static const wchar_t* kExts[5] = { L".txt", L".text", L".log", L".md", L".srt" };
    for (int i = 0; i < 5; i++)
        if (lstrcmpiW(ext, kExts[i]) == 0) return true;
    return false;
}

// Append one line to OpenCC_GUI.log beside the exe (UTF-8, BOM on create).
static void AppendLog(const std::wstring& line) {
    std::wstring path = g_exeDir + L"\\OpenCC_GUI.log";
    HANDLE h = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ,
                           nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER sz{};
    if (GetFileSizeEx(h, &sz) && sz.QuadPart == 0) {
        const unsigned char bom[3] = { 0xEF, 0xBB, 0xBF };
        DWORD w = 0; WriteFile(h, bom, 3, &w, nullptr);
    }
    int n = WideCharToMultiByte(CP_UTF8, 0, line.c_str(), (int)line.size(),
                                nullptr, 0, nullptr, nullptr);
    if (n > 0) {
        std::vector<char> buf(n);
        WideCharToMultiByte(CP_UTF8, 0, line.c_str(), (int)line.size(),
                            buf.data(), n, nullptr, nullptr);
        DWORD w = 0; WriteFile(h, buf.data(), (DWORD)n, &w, nullptr);
    }
    CloseHandle(h);
}

static void DoConvert() {
    const Strings& s = kStr[g_lang];
    std::vector<std::wstring> inputs;
    if (g_batch.size() > 1) {
        for (auto& f : g_batch)
            if (PathFileExistsW(f.c_str())) inputs.push_back(f);
    } else {
        std::wstring in = SelectedFile();
        if (!in.empty() && PathFileExistsW(in.c_str())) inputs.push_back(in);
    }
    if (inputs.empty()) {
        SetText(IDC_STATUS, s.noFile);
        MessageBoxW(g_hwnd, s.noFile, s.title, MB_OK | MB_ICONWARNING);
        return;
    }
    const wchar_t* cfg = kCfg[SelectedMode()];

    RefreshEngineDisplay(); // re-detect: engine may have been added since start
    if (g_enginePath.empty()) {
        SetText(IDC_STATUS, s.noOpencc);
        MessageBoxW(g_hwnd, s.noOpencc, s.title, MB_OK | MB_ICONERROR);
        return;
    }
    std::wstring opencc = g_enginePath;

    EnableWindow(Ctrl(IDC_CONVERT), FALSE);
    GetSystemTimeAsFileTime(&g_runStart); // outputs newer than this go green
    auto t0 = std::chrono::steady_clock::now();
    int okCount = 0, failCount = 0;
    std::wstring lastOut;
    bool logOn = SendMessageW(Ctrl(IDC_LOG), BM_GETCHECK, 0, 0) == BST_CHECKED;
    for (size_t i = 0; i < inputs.size(); i++) {
        auto fileT0 = std::chrono::steady_clock::now();
        const std::wstring& in = inputs[i];
        std::wstring out = MakeOutputPath(in, cfg);
        wchar_t prog[512];
        wsprintfW(prog, L"%s (%d/%d) %s", s.converting,
                  (int)i + 1, (int)inputs.size(), PathFindFileNameW(in.c_str()));
        SetText(IDC_STATUS, prog);
        UpdateWindow(g_hwnd);

        std::wstring cmd = L"\"" + opencc + L"\" -i \"" + in + L"\" -o \"" + out +
                           L"\" -c " + cfg + L".json";
        STARTUPINFOW si{}; si.cb = sizeof(si);
        si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION pi{};
        std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
        cmdBuf.push_back(L'\0');
        BOOL ok = CreateProcessW(nullptr, cmdBuf.data(), nullptr, nullptr, FALSE,
                                 CREATE_NO_WINDOW, nullptr, g_exeDir.c_str(), &si, &pi);
        DWORD code = 1;
        if (ok) {
            WaitForSingleObject(pi.hProcess, INFINITE);
            GetExitCodeProcess(pi.hProcess, &code);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
        bool fileOk = ok && code == 0 && PathFileExistsW(out.c_str());
        if (fileOk) {
            okCount++;
            lastOut = out;
        } else {
            failCount++;
        }
        if (logOn) {
            double fsec = std::chrono::duration<double>(
                std::chrono::steady_clock::now() - fileT0).count();
            SYSTEMTIME st{}; GetLocalTime(&st);
            std::wstring engineLog = g_engineName;
            if (!g_engineVersion.empty())
                engineLog += L" " + g_engineVersion;
            wchar_t line[4096];
            wsprintfW(line,
                L"[%04d-%02d-%02d %02d:%02d:%02d] %s | %s | %s -> %s | %d.%02d s | %s\r\n",
                st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
                cfg, engineLog.c_str(), PathFindFileNameW(in.c_str()),
                fileOk ? PathFindFileNameW(out.c_str()) : L"-",
                (int)fsec, (int)((fsec - (int)fsec) * 100),
                fileOk ? L"OK" : L"FAIL");
            AppendLog(line);
        }
    }
    double sec = std::chrono::duration<double>(
        std::chrono::steady_clock::now() - t0).count();
    EnableWindow(Ctrl(IDC_CONVERT), TRUE);
    wchar_t secBuf[32];
    wsprintfW(secBuf, L"%d.%02d", (int)sec, (int)((sec - (int)sec) * 100));

    wchar_t msg[4096];
    if (inputs.size() == 1 && okCount == 1) {
        g_lastOutput = lastOut;
        wsprintfW(msg, s.successFmt, cfg, secBuf, PathFindFileNameW(lastOut.c_str()));
        SetText(IDC_STATUS, msg);
        if (!DroppedBatch()) { RefreshFileList(); SyncListSelectionToEdit(); }
    } else if (inputs.size() == 1) {
        wsprintfW(msg, s.failedFmt, 1UL);
        SetText(IDC_STATUS, msg);
        MessageBoxW(g_hwnd, msg, s.title, MB_OK | MB_ICONERROR);
    } else {
        if (!lastOut.empty()) g_lastOutput = lastOut;
        wsprintfW(msg, s.batchDoneFmt, okCount, failCount, secBuf);
        SetText(IDC_STATUS, msg);
        if (!DroppedBatch()) { RefreshFileList(); SyncListSelectionToEdit(); }
        if (failCount > 0)
            MessageBoxW(g_hwnd, msg, s.title, MB_OK | MB_ICONWARNING);
    }
}

static HWND MakeCtrl(const wchar_t* cls, const wchar_t* text, DWORD style,
                     int x, int y, int w, int h, int id) {
    HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style,
                             x, y, w, h, g_hwnd, (HMENU)(INT_PTR)id,
                             GetModuleHandleW(nullptr), nullptr);
    SendMessageW(c, WM_SETFONT, (WPARAM)g_font, TRUE);
    return c;
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        g_hwnd = hwnd;
        g_exeDir = ExeDir();
        // Language from UI language
        LANGID lid = GetUserDefaultUILanguage();
        if (lid == 0x0404 || lid == 0x0c04 || lid == 0x1404) g_lang = LANG_CHT;
        else if (lid == 0x0804 || lid == 0x1004) g_lang = LANG_CHS;
        else g_lang = LANG_EN;

        g_font = CreateFontW(-15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft JhengHei UI");
        if (!g_font)
            g_font = CreateFontW(-15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                 DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                 CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        g_fontBold = CreateFontW(-16, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                                 DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                 CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft JhengHei UI");
        g_brushCommon = CreateSolidBrush(RGB(232, 242, 255));
        g_brushBatch = CreateSolidBrush(RGB(255, 243, 205));

        const int M = 16;              // margin
        const int W = 936 - M * 2;     // content width (+20% for long names)
        int y = 12;
        MakeCtrl(L"STATIC", L"", SS_LEFT, M, y + 3, W - 330, 20, IDC_FILE_LABEL);
        // Language: three radio buttons, no dropdown
        const wchar_t* langName[3] = { L"繁體", L"简体", L"English" };
        for (int i = 0; i < 3; i++)
            MakeCtrl(L"BUTTON", langName[i],
                     BS_AUTORADIOBUTTON | WS_TABSTOP | (i == 0 ? WS_GROUP : 0),
                     M + W - 320 + i * 108, y, 104, 24, IDC_LANG_BASE + i);
        SendMessageW(Ctrl(IDC_LANG_BASE + g_lang), BM_SETCHECK, BST_CHECKED, 0);
        y += 30;
        MakeCtrl(L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL | WS_TABSTOP,
                 M, y, W - 272, 26, IDC_FILE_EDIT);
        HWND clearBtn = MakeCtrl(L"BUTTON", L"", BS_PUSHBUTTON | WS_TABSTOP,
                 M + W - 264, y, 68, 26, IDC_CLEAR);
        EnableWindow(clearBtn, FALSE); // enabled once a file/batch is chosen
        MakeCtrl(L"BUTTON", L"", BS_PUSHBUTTON | WS_TABSTOP,
                 M + W - 188, y, 92, 26, IDC_BROWSE);
        MakeCtrl(L"BUTTON", L"", BS_PUSHBUTTON | WS_TABSTOP,
                 M + W - 92, y, 92, 26, IDC_REFRESH);
        y += 34;
        // Left: file list, 10 entries tall. Right: first-10-lines preview.
        const int listW = 396;
        // Labels sit 3 px higher with a taller box so descenders
        // (the "g" in Big5) are not clipped by the pane below.
        MakeCtrl(L"STATIC", L"", SS_LEFT, M, y - 3, listW, 21, IDC_LIST_LABEL);
        MakeCtrl(L"STATIC", L"", SS_LEFT, M + listW + 12, y - 3, W - listW - 12, 21,
                 IDC_PREVIEW_LABEL);
        y += 20;
        // Measure the real row height instead of assuming 17 px: with the
        // 15 px font a list row is ~20 px, and integral-height sizing
        // shrank a 174 px list to 8 visible rows. LBS_NOINTEGRALHEIGHT
        // stops that shrink; both panes then get exactly the same height:
        // 10 rows of the measured height plus the border.
        HWND list = MakeCtrl(L"LISTBOX", L"",
            WS_BORDER | WS_VSCROLL | LBS_NOTIFY | LBS_EXTENDEDSEL | LBS_SORT |
            LBS_NOINTEGRALHEIGHT | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS | WS_TABSTOP,
            M, y, listW, 200, IDC_FILE_LIST);
        HWND preview = MakeCtrl(L"EDIT", L"",
            WS_BORDER | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL,
            M + listW + 12, y, W - listW - 12, 200, IDC_PREVIEW);
        int rowH = (int)SendMessageW(list, LB_GETITEMHEIGHT, 0, 0);
        {   // Preview line height from the same font; use the larger so
            // 10 preview lines fit in the same pane height as 10 rows.
            HDC dc = GetDC(hwnd);
            HFONT old = (HFONT)SelectObject(dc, g_font);
            TEXTMETRICW tm{};
            GetTextMetricsW(dc, &tm);
            SelectObject(dc, old);
            ReleaseDC(hwnd, dc);
            int lineH = tm.tmHeight + tm.tmExternalLeading + 2;
            if (lineH > rowH) rowH = lineH;
        }
        SendMessageW(list, LB_SETITEMHEIGHT, 0, rowH);
        int actualRowH = (int)SendMessageW(list, LB_GETITEMHEIGHT, 0, 0);
        if (actualRowH > rowH) rowH = actualRowH;
        const int paneH = 10 * rowH + 4; // 10 rows + top/bottom border
        SetWindowPos(list, nullptr, M, y, listW, paneH, SWP_NOZORDER);
        SetWindowPos(preview, nullptr, M + listW + 12, y, W - listW - 12,
                     paneH, SWP_NOZORDER);
        y += paneH + 12;
        // Common modes: 4 key-state rows x 2 directions, bold blue on tint
        MakeCtrl(L"STATIC", L"", SS_LEFT, M, y, W, 20, IDC_COMMON_LABEL);
        y += 22;
        for (int r = 0; r < 4; r++)
            for (int c = 0; c < 2; c++) {
                int cfg = kCommon[r * 2 + c];
                HWND rb = MakeCtrl(L"BUTTON", L"",
                    BS_AUTORADIOBUTTON | WS_TABSTOP |
                    (r == 0 && c == 0 ? WS_GROUP : 0),
                    M + c * (W / 2), y + r * 25, W / 2 - 8, 23,
                    IDC_MODE_BASE + cfg);
                SendMessageW(rb, WM_SETFONT, (WPARAM)g_fontBold, TRUE);
            }
        y += 4 * 25 + 6;
        // Other modes: black, config name only, 3 columns x 5 rows
        MakeCtrl(L"STATIC", L"", SS_LEFT, M, y, W, 20, IDC_OTHER_LABEL);
        y += 22;
        for (int i = 0; i < 15; i++) {
            int cfg = kOther[i];
            MakeCtrl(L"BUTTON", L"", BS_AUTORADIOBUTTON | WS_TABSTOP,
                     M + (i % 3) * (W / 3), y + (i / 3) * 23, W / 3 - 8, 21,
                     IDC_MODE_BASE + cfg);
        }
        SendMessageW(Ctrl(IDC_MODE_BASE + 1), BM_SETCHECK, BST_CHECKED, 0); // s2tw (default)
        y += 5 * 23 + 8;
        HWND convertBtn = MakeCtrl(L"BUTTON", L"",
                 BS_OWNERDRAW | BS_DEFPUSHBUTTON | WS_TABSTOP,
                 M, y, 180, 34, IDC_CONVERT);
        SendMessageW(convertBtn, WM_SETFONT, (WPARAM)g_fontBold, TRUE);
        MakeCtrl(L"BUTTON", L"", BS_PUSHBUTTON | WS_TABSTOP,
                 M + 192, y, 180, 34, IDC_OPEN_FOLDER);
        MakeCtrl(L"STATIC", L"", SS_LEFT, M + 384, y + 9, W - 384, 20, IDC_HINT);
        y += 42;
        MakeCtrl(L"STATIC", L"", SS_LEFT | SS_SUNKEN, M, y, W - 96, 34, IDC_STATUS);
        // Log checkbox at the right end of the status bar, off by default.
        MakeCtrl(L"BUTTON", L"", BS_AUTOCHECKBOX | WS_TABSTOP,
                 M + W - 88, y + 6, 88, 22, IDC_LOG);
        y += 38;
        // Footer spans almost the full width (GitHub link right-aligned)
        // so a long engine name/version/date cannot clip the text
        // (the "擎" in 引擎 was being eaten); taller box so complex
        // glyphs are not clipped vertically either.
        MakeCtrl(L"STATIC", L"", SS_LEFT, M, y, W - 76, 22, IDC_FOOTER);
        HWND url = MakeCtrl(L"STATIC", L"GitHub",
            SS_LEFT | SS_NOTIFY, M + W - 68, y, 68, 22, IDC_URL);
        {   // Underline the URL so it reads as a link; click opens it.
            LOGFONTW lf{};
            GetObjectW(g_font, sizeof(lf), &lf);
            lf.lfUnderline = TRUE;
            HFONT urlFont = CreateFontIndirectW(&lf);
            if (urlFont) SendMessageW(url, WM_SETFONT, (WPARAM)urlFont, TRUE);
        }
        // (version is part of the footer text at bottom-left)
        y += 22;
        {   // Pane height is measured at runtime, so size the window to
            // the finished layout instead of a fixed client height.
            RECT r{0, 0, 936, y + 10};
            AdjustWindowRect(&r, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU |
                             WS_MINIMIZEBOX, FALSE);
            SetWindowPos(hwnd, nullptr, 0, 0, r.right - r.left,
                         r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER);
        }

        DragAcceptFiles(hwnd, TRUE);
        RefreshFileList();
        ApplyLanguage();
        return 0;
    }
    case WM_DROPFILES: {
        HDROP drop = (HDROP)wp;
        UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        std::vector<std::wstring> files;
        for (UINT i = 0; i < count; i++) {
            wchar_t path[MAX_PATH] = {};
            if (DragQueryFileW(drop, i, path, MAX_PATH) && IsTextFile(path))
                files.push_back(path);
        }
        DragFinish(drop);
        if (files.size() > 1) {
            SetBatch(files);
        } else if (files.size() == 1) {
            if (DroppedBatch()) ExitBatch(false);
            g_batch.clear(); g_batchSource = 0; g_previewPath.clear();
            g_settingText = true;
            SetText(IDC_FILE_EDIT, files[0].c_str());
            g_settingText = false;
            SyncListSelectionToEdit();
            UpdatePreview();
        }
        return 0;
    }
    case WM_COMMAND: {
        int id = LOWORD(wp), code = HIWORD(wp);
        if (id >= IDC_LANG_BASE && id < IDC_LANG_BASE + 3) {
            g_lang = (Lang)(id - IDC_LANG_BASE);
            ApplyLanguage();
        } else if (id == IDC_BROWSE) {
            static wchar_t file[32768] = {};
            file[0] = L'\0';
            OPENFILENAMEW ofn{};
            ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner = hwnd;
            ofn.lpstrFilter = L"Text files (*.txt;*.text;*.log;*.md;*.srt)\0*.txt;*.text;*.log;*.md;*.srt\0";
            ofn.lpstrFile = file;
            ofn.nMaxFile = 32768;
            ofn.lpstrInitialDir = g_exeDir.c_str();
            ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST |
                        OFN_ALLOWMULTISELECT | OFN_EXPLORER;
            if (GetOpenFileNameW(&ofn)) {
                // Multi-select: dir\0name1\0name2\0\0; single: full path
                std::vector<std::wstring> files;
                const wchar_t* p = file;
                std::wstring first = p;
                p += first.size() + 1;
                if (*p == L'\0') {
                    files.push_back(first);
                } else {
                    while (*p) {
                        files.push_back(first + L"\\" + p);
                        p += lstrlenW(p) + 1;
                    }
                }
                std::vector<std::wstring> textFiles;
                for (auto& f : files) if (IsTextFile(f)) textFiles.push_back(f);
                files = textFiles;
                if (files.size() > 1) {
                    SetBatch(files);
                } else if (files.size() == 1) {
                    if (DroppedBatch()) ExitBatch(false);
                    g_batch.clear(); g_batchSource = 0; g_previewPath.clear();
                    g_settingText = true;
                    SetText(IDC_FILE_EDIT, files[0].c_str());
                    g_settingText = false;
                    SyncListSelectionToEdit();
                    UpdatePreview();
                }
            }
        } else if (id == IDC_CLEAR) {
            ClearSelection();
        } else if (id == IDC_REFRESH) {
            if (!DroppedBatch()) { g_batch.clear(); g_batchSource = 0;
                RefreshFileList(); SyncListSelectionToEdit(); }
        } else if (id == IDC_FILE_LIST &&
                   (code == LBN_SELCHANGE || code == LBN_DBLCLK)) {
            HWND list = Ctrl(IDC_FILE_LIST);
            if (DroppedBatch()) {
                // Clicking a batch entry only previews that file.
                int sel = (int)SendMessageW(list, LB_GETCURSEL, 0, 0);
                if (sel >= 0 && sel < (int)g_batch.size()) {
                    g_previewPath = g_batch[sel];
                    UpdatePreview();
                }
                return 0;
            }
            int selCount = (int)SendMessageW(list, LB_GETSELCOUNT, 0, 0);
            int caret = (int)SendMessageW(list, LB_GETCARETINDEX, 0, 0);
            if (selCount > 1) {
                // Ctrl/Shift multi-select: stay in the folder list so
                // the user can keep clicking; do not switch panes.
                std::vector<int> idx(selCount);
                SendMessageW(list, LB_GETSELITEMS, selCount, (LPARAM)idx.data());
                g_batch.clear();
                for (int i : idx) {
                    wchar_t name[MAX_PATH] = {};
                    SendMessageW(list, LB_GETTEXT, i, (LPARAM)name);
                    g_batch.push_back(g_exeDir + L"\\" + name);
                }
                g_batchSource = 2;
                wchar_t label[128];
                wsprintfW(label, kStr[g_lang].batchFmt, selCount);
                g_settingText = true;
                SetText(IDC_FILE_EDIT, label);
                g_settingText = false;
                EnableWindow(Ctrl(IDC_CLEAR), TRUE);
                if (caret >= 0) {
                    wchar_t name[MAX_PATH] = {};
                    SendMessageW(list, LB_GETTEXT, caret, (LPARAM)name);
                    g_previewPath = g_exeDir + L"\\" + name;
                }
                UpdatePreview();
            } else if (selCount == 0) {
                g_batch.clear(); g_batchSource = 0; g_previewPath.clear();
                g_settingText = true;
                SetText(IDC_FILE_EDIT, L"");
                g_settingText = false;
                EnableWindow(Ctrl(IDC_CLEAR), FALSE);
                UpdatePreview();
            } else if (selCount == 1) {
                int sel = (int)SendMessageW(list, LB_GETCURSEL, 0, 0);
                if (sel >= 0) {
                    wchar_t name[MAX_PATH] = {};
                    SendMessageW(list, LB_GETTEXT, sel, (LPARAM)name);
                    g_batch.clear(); g_batchSource = 0; g_previewPath.clear();
                    EnableWindow(Ctrl(IDC_CLEAR), TRUE);
                    g_settingText = true;
                    SetText(IDC_FILE_EDIT, name);
                    g_settingText = false;
                    UpdatePreview();
                }
            }
        } else if (id == IDC_FILE_EDIT && code == EN_CHANGE) {
            if (!g_settingText && DroppedBatch()) ExitBatch(false);
            else if (!g_settingText) { g_batch.clear(); g_batchSource = 0; g_previewPath.clear(); }
            if (!g_settingText) SyncListSelectionToEdit();
            UpdatePreview();
        } else if (id == IDC_URL && code == STN_CLICKED) {
            ShellExecuteW(hwnd, L"open",
                L"https://github.com/skyuns/EmEditor-OpenCC-Plugin",
                nullptr, nullptr, SW_SHOWNORMAL);
        } else if (id == IDC_CONVERT) {
            DoConvert();
        } else if (id == IDC_OPEN_FOLDER) {
            std::wstring dir = g_exeDir;
            if (!g_lastOutput.empty()) {
                wchar_t buf[MAX_PATH] = {};
                lstrcpynW(buf, g_lastOutput.c_str(), MAX_PATH);
                PathRemoveFileSpecW(buf);
                dir = buf;
            }
            ShellExecuteW(hwnd, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
        return 0;
    }
    case WM_DRAWITEM: {
        DRAWITEMSTRUCT* di = (DRAWITEMSTRUCT*)lp;
        if (di->CtlID == IDC_CONVERT) {
            // The main action gets its own colour so it stands out
            // from the plain buttons: deep teal, white bold text,
            // darker while pressed, grey while converting/disabled.
            bool disabled = (di->itemState & ODS_DISABLED) != 0;
            bool pressed = (di->itemState & ODS_SELECTED) != 0;
            COLORREF bg = disabled ? RGB(160, 160, 160)
                        : pressed  ? RGB(0, 95, 85)
                                   : RGB(0, 128, 115);
            HBRUSH brush = CreateSolidBrush(bg);
            FillRect(di->hDC, &di->rcItem, brush);
            DeleteObject(brush);
            HPEN pen = CreatePen(PS_SOLID, 1, RGB(0, 80, 72));
            HGDIOBJ oldPen = SelectObject(di->hDC, pen);
            HGDIOBJ oldBrush = SelectObject(di->hDC, GetStockObject(NULL_BRUSH));
            Rectangle(di->hDC, di->rcItem.left, di->rcItem.top,
                      di->rcItem.right, di->rcItem.bottom);
            SelectObject(di->hDC, oldBrush);
            SelectObject(di->hDC, oldPen);
            DeleteObject(pen);
            wchar_t text[128] = {};
            GetWindowTextW(di->hwndItem, text, 128);
            SetBkMode(di->hDC, TRANSPARENT);
            SetTextColor(di->hDC, RGB(255, 255, 255));
            RECT rc = di->rcItem;
            if (pressed) { rc.left += 1; rc.top += 1; }
            DrawTextW(di->hDC, text, -1, &rc,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            if (di->itemState & ODS_FOCUS) {
                RECT fr = di->rcItem;
                InflateRect(&fr, -4, -4);
                DrawFocusRect(di->hDC, &fr);
            }
            return TRUE;
        }
        if (di->CtlID != IDC_FILE_LIST || (int)di->itemID < 0) break;
        wchar_t name[MAX_PATH] = {};
        SendMessageW(di->hwndItem, LB_GETTEXT, di->itemID, (LPARAM)name);
        bool sel = (di->itemState & ODS_SELECTED) != 0;
        bool fresh = !DroppedBatch() && g_newFiles.count(name) > 0;
        COLORREF bg = sel ? GetSysColor(COLOR_HIGHLIGHT)
                      : fresh ? RGB(214, 245, 214)          // light green
                      : DroppedBatch() ? RGB(255, 243, 205) // batch tint
                      : GetSysColor(COLOR_WINDOW);
        HBRUSH brush = CreateSolidBrush(bg);
        FillRect(di->hDC, &di->rcItem, brush);
        DeleteObject(brush);
        SetBkMode(di->hDC, TRANSPARENT);
        SetTextColor(di->hDC, sel ? GetSysColor(COLOR_HIGHLIGHTTEXT)
                                  : RGB(0, 0, 0));
        RECT rc = di->rcItem; rc.left += 4;
        DrawTextW(di->hDC, name, -1, &rc,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        if (di->itemState & ODS_FOCUS) DrawFocusRect(di->hDC, &di->rcItem);
        return TRUE;
    }
    case WM_CTLCOLORLISTBOX:
    case WM_CTLCOLOREDIT: {
        int id = GetDlgCtrlID((HWND)lp);
        if (DroppedBatch() && (id == IDC_FILE_LIST || id == IDC_FILE_EDIT)) {
            SetBkColor((HDC)wp, RGB(255, 243, 205));
            SetTextColor((HDC)wp, RGB(0, 0, 0));
            return (LRESULT)g_brushBatch;
        }
        break;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
        int id = GetDlgCtrlID((HWND)lp);
        HDC dc = (HDC)wp;
        if (id >= IDC_MODE_BASE && id < IDC_MODE_BASE + 23) {
            int cfg = id - IDC_MODE_BASE;
            bool common = false;
            for (int i = 0; i < 8; i++) if (kCommon[i] == cfg) common = true;
            SetBkMode(dc, TRANSPARENT);
            if (common) {
                SetTextColor(dc, RGB(0, 70, 160));
                return (LRESULT)g_brushCommon;
            }
            SetTextColor(dc, RGB(0, 0, 0));
            return (LRESULT)GetSysColorBrush(COLOR_BTNFACE);
        }
        if (id == IDC_URL) {
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(0, 70, 160));
            return (LRESULT)GetSysColorBrush(COLOR_BTNFACE);
        }
        if (id == IDC_COMMON_LABEL) {
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(0, 70, 160));
            return (LRESULT)GetSysColorBrush(COLOR_BTNFACE);
        }
        if (id == IDC_LIST_LABEL && DroppedBatch()) {
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(160, 90, 0));
            return (LRESULT)GetSysColorBrush(COLOR_BTNFACE);
        }
        if (id == IDC_OTHER_LABEL) {
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(0, 0, 0));
            return (LRESULT)GetSysColorBrush(COLOR_BTNFACE);
        }
        break;
    }
    case WM_DESTROY:
        if (g_font) DeleteObject(g_font);
        if (g_fontBold) DeleteObject(g_fontBold);
        if (g_brushCommon) DeleteObject(g_brushCommon);
        if (g_brushBatch) DeleteObject(g_brushBatch);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int show) {
    SetProcessDPIAware();
    WNDCLASSW wc{};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"OpenCC_GUI";
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(1));
    if (!wc.hIcon) wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    RegisterClassW(&wc);

    // Client width 936; height is set to the layout in WM_CREATE.
    RECT r{0, 0, 936, 680};
    AdjustWindowRect(&r, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE);
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"OpenCC",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top,
        nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 1;
    ShowWindow(hwnd, show);
    UpdateWindow(hwnd);
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(hwnd, &m)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    }
    return (int)m.wParam;
}
