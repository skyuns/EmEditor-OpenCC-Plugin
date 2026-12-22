# EmEditor-OpenCC-Plugin

極簡、高速、原生 64 位元的 EmEditor 繁簡轉換外掛（**v0.0.6.2**），基於 [BYVoid/OpenCC](https://github.com/BYVoid/OpenCC) 最新官方詞庫與標準 `cppjieba` 分詞演算法，並使用 EmEditor Plug-in SDK v26.5.0。

## 核心特色
- **雙 DLL 免巨集**：僅需 `OpenCC_T2S.dll`（繁轉簡）與 `OpenCC_S2T.dll`（簡轉繁），無需安裝任何 `.jsee` 巨集或額外執行環境。
- **緊湊內嵌與壓縮詞庫**：內建官方 OpenCC 基準詞庫（含 `TWPhrases.txt` / `TWPhrasesRev.txt`，以 `OZ01` raw-DEFLATE 壓縮 + CRC-32 校驗）與緊湊 CJK 相容漢字正規化表，預設不需任何外部檔案即可直接運作。
- **完整對齊官方 OpenCC 邏輯**：
  - 保留所有多字同形防護詞（如 `一出生`、`乾坤`、`撲棱`），避免拆詞過度轉換。
  - `OpenCC_S2T.dll` 內建 `STPhrases_GeneratedFromRegionalPhrases.txt`（區域詞衍生防護短語，如 `方便面 → 方便麪`）與 `TWVariantsPhrases.txt` 單趟簡體投影（如 `扑棱 → 撲棱`）。
  - 支援 **`Shift` + 點擊** 轉換地域用詞（`S2TWP` / `TW2SP`，內建 `TWPhrases.txt` / `TWPhrasesRev.txt`）；若同時按住 `Alt`，則由 **`Alt` 優先**略過台灣字形與地域用詞。
  - 支援英文字母開頭地域詞（如 `B超 → 超音波`、`U盤 → 隨身碟`、`SQL注入 → SQL隱碼攻擊`、`A肝 → 甲肝`、`BMW集團 → 宝马集团`），於 FMM 與結巴模式皆可完整轉換。
  - `OpenCC_T2S.dll` 的擴充字（`TSCharactersExt`）預設關閉（與官方一致），可透過 `Caps Lock` 切換或於外掛屬性反轉邏輯。
  - 兩個 DLL 皆提供獨立保存的「CJK 相容漢字正規化」開關（預設開啟，關閉時狀態列加註 `略過相容字`）與「啟用客製化詞庫」開關（預設關閉，實際載入外部客製檔時狀態列加註 `客製`）。
- **高速原生多執行緒引擎**：單趟預合併 L2/L1 扁平表 + Arena Trie、無歸零平行輸出緩衝、ASCII／標點 4 字元批次跳躍、以及結巴 `dict.txt.big` 異體詞條無損剪枝加速（權重與官方完全一致）。
- **完整選取模式與游標保持**：支援標準選取（小檔與 1GB+ 大檔，無硬性字數上限，最外層具備記憶體不足防護）、多段選取（`Ctrl`）、垂直框選（`Alt`）、篩選模式（精確邏輯座標對應）與不規則 CSV 儲存格模式（含上方儲存格工具列重繪與選取保留），轉換後維持原始選取範圍與游標方向。

## 繁簡轉換功能支援度比對 (Feature Matrix)

| 功能特性 | S2T/T2S 巨集 | OpenCC_S2T/T2S 外掛 | EmEditor 官方 DLL 外掛 |
|---|---|---|---|
| 標準選取轉換 | ✅ 支援 | ✅ 支援 | ✅ 支援 |
| (Ctrl) 多段選取 | ✅ 支援 | ✅ 支援 | ✅ 支援 |
| (Alt) 垂直選取 | ✅ 支援 | ✅ 支援 | ❌ 不支援 |
| 篩選模式 (單行) | ✅ 支援 | ✅ 支援 | ✅ 支援 |
| 篩選模式 (選取多行) | ✅ 支援 | ✅ 支援 | ⚠️ 行序會亂掉 |
| CSV 儲存格模式選取 | ✅ 支援 | ✅ 支援 | ❌ 不支援 |
| 儲存格編輯列 (局部選取) | ✅ 支援 | ✅ 支援 | ✅ 支援 |
| 詞組轉換 | ✅ 支援 | ✅ 支援 | ❌ 不支援 |
| 結巴分詞與HMM模型 | ✅ 支援 | ✅ 支援 | ❌ 不支援 |
| 顯示結巴分詞結果 | ✅ 支援 | ❌ 不支援 | ❌ 不支援 |
| CJK 相容字處理 | ✅ 支援 | ✅ 支援 | ❌ 不支援 |
| 客製化詞庫 | ✅ 支援 | ✅ 支援 | ❌ 不支援 |
| 客製化語法、視界、詞彙邏輯 | ✅ 支援 | ❌ 不支援 | ❌ 不支援 |
| 模擬模式 | ✅ 支援 | ❌ 不支援 | ❌ 不支援 |

## 操作方式（點擊工具列按鈕）
| 按鍵組合 | 行為 |
|---|---|
| 直接點擊 | 執行 TW2S / S2TW 繁簡轉換（內建基準 + 較新官方覆寫） |
| `Ctrl` + 點擊 | 啟用官方標準結巴分詞（需於 `dictionary/` 放置結巴詞庫） |
| `Shift` + 點擊 | 轉換地域用詞（`TW2SP` / `S2TWP`；若同時按住 `Alt` 則由 `Alt` 優先略過） |
| `Alt` + 點擊 | 略過台灣字形與地域用詞修正（純 `T2S` / `S2T`，優先於 `Shift`） |
| `Caps Lock` | （僅 T2S）切換 `TSCharactersExt` 擴充字轉換；預設關閉，可於 T2S 屬性對話框反轉 |

## 官方詞庫驗證結果
基於 [BYVoid/OpenCC](https://github.com/BYVoid/OpenCC)（commit `f1b7312`），以下 7 份內建官方詞庫皆已完成自動化對拍驗證（含 FMM 與結巴模式、ASCII 前綴地域詞與 ASan/UBSan 記憶體檢測）：

| 官方詞庫檔案 | 驗證模式 | 通過數 / 總筆數 | 結果 |
|---|---|---:|---|
| `STPhrases.txt` | 純 `S2T` | 49,302 / 49,302 | ✅ 通過 |
| `STCharacters.txt` | 純 `S2T` | 4,013 / 4,013 | ✅ 通過 |
| `STPhrases_GeneratedFromRegionalPhrases.txt`（非重疊） | 純 `S2T` | 613 / 613 | ✅ 通過 |
| `TSPhrases.txt` | 純 `T2S` | 498 / 498 | ✅ 通過 |
| `TSCharacters.txt` | 純 `T2S` | 4,148 / 4,148 | ✅ 通過 |
| `TWPhrases.txt` | `S2TWP`（`Shift`） | 885 / 885 | ✅ 通過 |
| `TWPhrasesRev.txt` | `TW2SP`（`Shift`） | 862 / 862 | ✅ 通過 |
| **合計** | — | **60,321 / 60,321** | **✅ 全數通過** |

## 部署目錄結構（`dictionary/` 全部選配）
將兩個 DLL 放進 EmEditor 的 `PlugIns\` 目錄，並於「外掛程式 → 自訂外掛程式」掛載即可使用；若有覆寫官方詞庫、客製詞條或使用結巴分詞的需求，再於同層建立 `dictionary\` 子資料夾：

```text
EmEditor\PlugIns\
├── OpenCC_T2S.dll                             # 繁轉簡 外掛主程式（已內建官方基準詞庫）
├── OpenCC_S2T.dll                             # 簡轉繁 外掛主程式（已內建官方基準詞庫）
└── dictionary\                                # 【全部選配】外部覆寫／客製／結巴詞庫資料夾
    │
    │  ── 官方 OpenCC 覆寫檔（僅在檔案修改時間「新於 DLL」時生效）──
    ├── TSPhrases.txt                          # 繁轉簡短語詞庫
    ├── TSCharacters.txt                       # 繁轉簡單字詞庫（含 @tofu-risk 擴充候選）
    ├── STPhrases.txt                          # 簡轉繁主短語詞庫
    ├── STPhrases_GeneratedFromRegionalPhrases.txt  # 簡轉繁區域詞衍生防護短語
    ├── STCharacters.txt                       # 簡轉繁單字詞庫
    ├── TWVariants.txt                         # 台灣標準異體字對照表（S2TW / TW2S 共用）
    ├── TWVariantsPhrases.txt                  # 台灣正向防護短語（S2TW / S2TWP 用）
    ├── TWVariantsRevPhrases.txt               # 台灣反向防護短語（TW2S / TW2SP 用）
    ├── TWPhrases.txt                          # 台灣慣用詞對照表（Shift / S2TWP 用）
    ├── TWPhrasesRev.txt                       # 台灣慣用詞反向對照表（Shift / TW2SP 用）
    ├── CJK_Compatibility_Ideographs.txt       # CJK 相容漢字正規化表（只要存在即覆寫）
    │
    │  ── 客製化詞庫（預設關閉；需於外掛屬性勾選「啟用客製化詞庫」才會讀取）──
    ├── T2SrawPhraseExpandedData.txt           # 繁轉簡自訂擴充短語 (相當於巨集版區塊 B)
    ├── T2SrawExceptionData.txt                # 繁轉簡最高優先例外覆寫 (相當於巨集版區塊 E)
    ├── S2TrawPhraseExpandedData.txt           # 簡轉繁自訂擴充短語 (相當於巨集版區塊 B)
    ├── S2TrawExceptionData.txt                # 簡轉繁最高優先例外覆寫 (相當於巨集版區塊 E)
    │
    │  ── 結巴分詞詞庫（未包進 DLL；按 Ctrl + 點擊時啟用）──
    ├── dict.txt.big                           # 繁簡通用主詞庫（建議 T2S 優先載入；來源: github.com/fxsjy/jieba）
    ├── jieba.dict.utf8                        # 簡體主詞庫（預設載入；缺則改讀 dict.txt.big）
    ├── hmm_model.utf8                         # 未登錄詞 HMM 隱馬可夫模型
    └── user.dict.utf8                         # 使用者自訂分詞詞典（永不過濾）
```

> 外掛屬性對話框（「外掛程式 → 自訂外掛程式 → 屬性」）亦提供完整操作與檔案用途說明；兩個 DLL 皆提供各自獨立保存的「CJK 相容漢字正規化」（預設開啟，關閉時狀態列顯示 `略過相容字`）與「啟用客製化詞庫」（預設關閉，實際載入外部客製檔時狀態列顯示 `客製`）開關，`OpenCC_T2S.dll` 另有「優先載入 dict.txt.big 繁簡通用結巴詞典」（預設關閉，對齊官方 `jieba.dict.utf8` 優先順序）與 `Caps Lock` 擴充字反轉勾選設定（由 EmEditor 原生 Registry / `eePlugins.ini` 保存）。

## 建置方式
- **Windows MSVC x64（推薦）**：透過 `.github/workflows/build-msvc.yml` 在 GitHub Actions（手動 `workflow_dispatch` 觸發）執行 `src/pack_dicts.py` 壓縮詞庫，並以 `/O2 /MD /GL /LTCG` 建置上傳 Artifacts。
  - 若極少數全新 Windows 環境缺少執行庫，請安裝 [Microsoft Visual C++ 2015–2022 Redistributable (x64)](https://aka.ms/vs/17/release/vc_redist.x64.exe)。
- **Linux MinGW-w64 交叉編譯驗證**：執行 `src/build.sh`。

## 後記
原本只是讓 Antigravity Gemini Neon 提供一版初步的外掛程式測試可行性後就停止，不過因為效果出乎意料的好，就繼續讓 Gemini Neon 做下去。

為了之後維護簡單，本版盡量簡化並依照 OpenCC 的轉換邏輯，所以可以說巨集版適合客製化，外掛版就比較簡單使用。

所有的程式碼完全由 Gemini Neon 撰寫，不像巨集版的 JSEE 和 C#，我還看了、修了一部分程式碼。

技術面上，這個外掛徹底取代了過去「JSEE 巨集 + PowerShell/C# + 剪貼簿」的橋接流程，改以純原生 C++17 與 EmEditor Plug-in SDK v26.5.0 直接讀寫記憶體並多執行緒處理（實測 1GB UTF-16LE 大檔約 2.4–2.7 秒即可完成轉換）。同時透過 `OZ01` raw-DEFLATE 壓縮與 CRC-32 校驗，將官方 `BYVoid/OpenCC` 基準詞庫（含 `STPhrases_GeneratedFromRegionalPhrases.txt`、`TWPhrases.txt`、`TWPhrasesRev.txt` 與多字同形防護詞）及緊湊型 CJK 相容漢字表直接內嵌進 DLL，通過全部 60,321 筆官方詞條驗證，並仍保留 `dictionary/` 外部覆寫與結巴分詞的彈性。

發行建置改由 GitHub Actions 以 Windows MSVC x64（`/O2 /MD /GL /LTCG`）編譯並設定中性語言資訊，讓 DLL 體積精簡、相容性佳，也大幅降低防毒軟體誤報機率。

## 授權與致謝
- Copyright (c) 2026 skyuns (天匀). Licensed under the **Apache License, Version 2.0**.
- [BYVoid/OpenCC](https://github.com/BYVoid/OpenCC)（commit `f1b7312`）
- [Emurasoft/emeditor-plugin-library](https://github.com/Emurasoft/emeditor-plugin-library)（v26.5.0）
