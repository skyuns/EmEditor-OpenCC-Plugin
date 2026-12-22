# EmEditor-OpenCC-Plugin

極簡、高速、原生 64 位元的 EmEditor 繁簡轉換外掛（v0.0.3.0），基於 [BYVoid/OpenCC](https://github.com/BYVoid/OpenCC) 最新詞庫與標準 `cppjieba` 分詞演算法，並使用最新版 EmEditor Plug-in SDK v26.5.0。

## 特色
- **只有 2 顆 DLL**：`OpenCC_T2S.dll`（繁(台)轉簡）與 `OpenCC_S2T.dll`（簡轉繁(台)），免裝任何 `.jsee` 巨集即可直接點擊工具列轉換。
- **DEFLATE 壓縮內嵌詞庫**：使用零依賴、嚴格邊界檢查的 `TinyInflate.hpp` 在首次建表時解壓 `OZ01` 格式內嵌詞庫（附 CRC-32 校驗），大幅縮小 DLL 體積。
- **100% 對齊官方 OpenCC 邏輯**：
  - 保留所有多字同形防護詞（如 `一出生`、`乾坤`、`撲棱`），防止 FMM 拆詞過度轉換。
  - `OpenCC_S2T.dll` 內建官方規則產出的 `STPhrases_GeneratedFromRegionalPhrases.txt`（615 條，含 `方便面 → 方便麪`、`傅里叶 → 傅里葉`、`马里兰 → 馬里蘭` 等），並支援 `TWVariantsPhrases.txt` 的簡體鍵單趟投影（如 `扑棱 → 撲棱`、`纯吃茶 → 純喫茶`）。
  - `OpenCC_T2S.dll` 的易變豆腐擴充字（`TSCharactersExt`）預設**關閉**（對齊官方 OpenCC 預設），可透過 `Caps Lock` 即時開啟或於屬性對話框反轉邏輯。
- **純淨單趟預合併引擎**：移除 `ContextLogic` / `PhraseLogic` / `Vision` 自訂規則，建表期一次預合併為單一 L2/L1 扁平表 + Arena Trie（Slab Pool + `uint32_t` 計數器），執行期零剪貼簿、原生 Win32 多執行緒。
- **緊湊內建相容漢字表**：`Compat_Table.hpp` 內建 1,002 筆 CJK 相容漢字對映（與官方 `CJK_Compatibility_Ideographs.txt` 100% 一致）；若有需要仍可透過 `dictionary/CJK_Compatibility_Ideographs.txt` 覆寫。
- **外掛屬性與操作說明對話框**：移除原本模糊的 48×48 圖示選項（統一採用清晰原生 `24×24` / `16×16` 圖示），改為多語系「操作說明與快速鍵一覽」視窗；`OpenCC_T2S.dll` 另提供 `Caps Lock` 擴充字反轉勾選（設定由 EmEditor 原生 Registry / `eePlugins.ini` 保存）。
- **完整選取模式支援**：標準選取（小檔與 1GB+ 大檔）、多段選取（`Ctrl`）、垂直選取（`Alt`）、篩選模式、CSV 儲存格模式（含上方輸入行強制更新）。
- **狀態列訊息格式**：`✅ OpenCC Plugin 轉換完成 [簡轉繁(台)，共取代 7 處，耗時 0.02 秒，6 執行緒]`（啟用擴充字時會加註 `擴充字`）。

## 操作方式（點擊工具列按鈕）
| 按鍵組合 | 行為 |
|---|---|
| 直接點擊 | 單趟 `TW2S` / `S2TW`（內建基準 + 較新官方覆寫 + 客製檔） |
| `Ctrl` + 點擊 | 啟用官方標準結巴分詞（需在 `dictionary/` 放置 `dict.txt.big` 或 `jieba.dict.utf8`） |
| `Alt` + 點擊 | 略過台灣字形修正（純 `T2S` / `S2T`） |
| `Shift` + 點擊 | 僅使用標準 OpenCC 詞庫（略過客製擴充與例外檔） |
| `Caps Lock` | （僅 T2S）切換 `TSCharactersExt` 擴充字轉換；預設關閉，可在 T2S 屬性對話框反轉 |

## 選配外部詞庫資料夾 `dictionary/`
放在與 DLL 相同的資料夾下即可（全部選配，沒放完全不影響基本轉換）：

- **官方 OpenCC 覆寫檔**（僅在檔案修改時間新於 DLL 時生效）：
  - `TSPhrases.txt`、`TSCharacters.txt`、`STPhrases.txt`、`STPhrases_GeneratedFromRegionalPhrases.txt`、`STCharacters.txt`
  - `TWVariants.txt`、`TWVariantsPhrases.txt`、`TWVariantsRevPhrases.txt`
  - `CJK_Compatibility_Ideographs.txt`（只要存在就覆寫）
- **客製化擴充／例外檔**（只要存在且未按 `Shift` 就生效）：
  - `T2SrawPhraseExpandedData.txt`、`T2SrawExceptionData.txt`
  - `S2TrawPhraseExpandedData.txt`、`S2TrawExceptionData.txt`
- **結巴分詞詞庫**（不包進 DLL）：
  - `dict.txt.big`（推薦）或 `jieba.dict.utf8`、`hmm_model.utf8`、`user.dict.utf8`

## 建置
- **Windows MSVC x64（推薦）**：透過 `.github/workflows/build-msvc.yml` 在 GitHub Actions 自動執行 `src/pack_dicts.py` 壓縮詞庫後，以 `/O2 /MD /GL /LTCG` 建置並上傳 Artifacts。
  - 若極少數全新 Windows 環境無法載入 `/MD` 版 DLL，請安裝 [Microsoft Visual C++ 2015–2022 Redistributable (x64)](https://aka.ms/vs/17/release/vc_redist.x64.exe)。
- **Linux MinGW-w64 交叉編譯**：執行 `src/build.sh`。

## 授權與致謝
- Copyright (c) 2026 skyuns (天匀). Licensed under the **Apache License, Version 2.0**.
- [BYVoid/OpenCC](https://github.com/BYVoid/OpenCC)（commit `f1b7312`）
- [Emurasoft/emeditor-plugin-library](https://github.com/Emurasoft/emeditor-plugin-library)（v26.5.0）
