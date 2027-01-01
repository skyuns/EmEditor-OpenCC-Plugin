# EmEditor-OpenCC-Plugin

極簡、高速、原生 64 位元的 EmEditor 繁簡轉換外掛（**v0.0.8.2**），基於 [BYVoid/OpenCC](https://github.com/BYVoid/OpenCC) 官方詞庫與標準 `cppjieba` 結巴分詞演算法，並使用 EmEditor Plug-in SDK v26.5.0。

## 核心特色
- **雙 DLL 免巨集**：僅需 `OpenCC_T2S.dll`（繁轉簡）與 `OpenCC_S2T.dll`（簡轉繁），無需安裝任何 `.jsee` 巨集或額外執行環境。
- **內嵌明文基準詞庫**：直接以明文 UTF-8 內建官方 OpenCC 基準詞庫（含 `TWPhrases.txt` / `TWPhrasesRev.txt`）與緊湊 CJK 相容漢字正規化表，降低高熵值壓縮資源造成的防毒誤報機率並省去解壓開銷，預設不需任何外部檔案即可直接運作。
- **對齊官方 OpenCC 邏輯**：
  - 保留所有多字同形防護詞（如 `一出生`、`乾坤`、`撲棱`），並內建輕量 `mmseg` 跨階段邊界守衛（僅在非結巴模式下對 `S2TW` / `S2TWP` / `TW2S` / `TW2SP` 啟用），避免如 `低级别产品 → 低階別產品` 這類跨段誤轉。
  - `OpenCC_S2T.dll` 簡轉繁內建 `STPhrases_GeneratedFromRegionalPhrases.txt`（區域詞衍生防護短語，如 `方便面 → 方便麪`）與 `TWVariantsPhrases.txt` 單趟簡體投影（如 `扑棱 → 撲棱`）。
  - `OpenCC_T2S.dll` 繁轉簡單字優先順序對齊官方（`TWVariantsRev` 先於 `TSCharacters`，正確轉換 `鯰 → 鲇`、`顎 → 腭`、`么 → 幺`）。
  - 支援 **`Shift` + 點擊** 轉換地域用詞（`S2TWP` / `TW2SP`，內建 `TWPhrases.txt` / `TWPhrasesRev.txt`）；若同時按住 `Alt`，則由 **`Alt` 優先**略過台灣字形與地域用詞。
  - 支援英文字母開頭地域詞（如 `B超 → 超音波`、`U盤 → 隨身碟`、`SQL注入 → SQL隱碼攻擊`、`A肝 → 甲肝`、`BMW集團 → 宝马集团`），於 FMM 模式可完整轉換。
  - `OpenCC_T2S.dll` 繁轉簡的豆腐擴充字（`TSCharactersExt`，`@tofu-risk` 缺字風險字）改為只從屬性勾選「啟用豆腐擴充字」控制開關（預設關閉，與官方 CLI 一致），不再受 `Caps Lock` 影響。
  - 兩個 DLL 皆提供各自保存的「開啟 Caps Lock 來顯示結巴分詞」開關（預設關閉）：勾選後開啟 `Caps Lock` 並搭配 `Ctrl` + 點擊，即以 `/` 分隔顯示結巴分詞結果（不轉換，段數依實際切分計算）。
  - 兩個 DLL 皆提供各自保存的**三選一轉換模式**（單選圓鈕）：
    - **對齊 OpenCC（預設）**：結巴分詞連同中文標點一併送入 HMM、保護短語優先序亦與官方兩段轉換一致，且 `s2twp_jieba` / `tw2sp_jieba` 多字詞段改採兩段式轉換；HMM 亦以字（rune）為單位，罕字代理對算一個缺字觀察值。結巴詞典不剪詞、全數載入。
    - **外掛標準**：維持外掛原本單趟最佳化行為（不複製官方標點／HMM quirk，並自動注入 ASCII 開頭多字詞）。
    - **巨集邏輯**：基於「外掛標準」並內建 [EmEditor-OpenCC-Macro](https://github.com/skyuns/EmEditor-OpenCC-Macro) 的三套人工語義邏輯（`ContextLogic`、`PhraseLogic`、`VisionLogic`）、結巴評分權重與區塊 B/E 覆寫詞庫；選取時自動視為啟用區塊 B/E（若 `dictionary\` 另有同名外部客製檔仍優先覆寫）。如需自行手動編輯規則或詞庫，請使用巨集版。
  - 按 `Ctrl` 啟用結巴但詞庫缺失／讀不到／解析為空時，轉換照常以非結巴模式完成，狀態列標記 `結巴分詞(⚠️缺詞庫)`。結巴詞庫可到 [OpenCC](https://github.com/BYVoid/OpenCC/tree/master/plugins/jieba/deps/cppjieba/dict) 下載。
  - 外部詞庫（官方覆寫、客製、相容表、結巴）一律嚴格驗證 UTF-8；非 UTF-8（如 Big5、overlong、CESU-8）直接取消轉換並彈出警告指出檔名，不再靜默以亂碼生效。
  - 兩個 DLL 皆提供各自保存的「CJK 相容漢字正規化」開關（預設開啟，關閉時狀態列加註 `略過相容字`）與「啟用客製化詞庫」開關（預設關閉，實際載入外部客製檔時狀態列加註 `客製`）。
- **穩定性與防護**：平行背景執行緒例外（如 OOM）可安全傳回主執行緒捕捉；`LoadBoolPref` 嚴格檢查註冊表型別與數值（異常時自動重設預設並彈窗提醒）；大檔分塊轉換會核對實際讀取字元數，若明顯少於選取長度會彈窗警告；**快速檢視模式防護**：EmEditor 26.4 版後新增快速檢視模式（Fast View）的編輯功能，但其架構本身並非為「整檔全改寫」設計（修改暫存於記憶體／差異檔），因此偵測到該模式時，外掛將自動限制轉換範圍為 **10 行／200 字元**以內，避免假死、記憶體膨脹或漏轉。
- **高速原生多執行緒引擎**：單趟預合併 L2/L1 扁平表 + Arena Trie、無歸零平行輸出緩衝、ASCII 快速跳躍遮罩、引擎快取 LRU 淘汰（上限 6 個引擎實例，非總記憶體上限）、結巴詞典全數載入（權重對齊官方）。
- **完整選取模式與游標保持**：支援標準選取（小檔與 1GB+ 大檔，無硬性字數上限，最外層具備記憶體不足防護）、多段選取（`Ctrl`）、垂直框選（`Alt`）、篩選模式（精確邏輯座標對應）與不規則 CSV 儲存格模式（含上方儲存格工具列重繪與選取保留），轉換後維持原始選取範圍與游標方向。

## 繁簡轉換功能支援度比對 (Feature Matrix)

| 功能特性 | [S2T/T2S 巨集](https://github.com/skyuns/EmEditor-OpenCC-Macro) | OpenCC_S2T/T2S 外掛 | EmEditor 官方 DLL 外掛 |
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
| 顯示結巴分詞結果 | ✅ 支援 | ✅ 支援 | ❌ 不支援 |
| CJK 相容字處理 | ✅ 支援 | ✅ 支援 | ❌ 不支援 |
| 客製化詞庫 | ✅ 支援 | ✅ 支援 | ❌ 不支援 |
| 客製化語法、視界、詞彙邏輯 | ✅ 支援（可編輯） | ✅ 支援 | ❌ 不支援 |
| 模擬模式 | ✅ 支援 | ❌ 不支援 | ❌ 不支援 |

## 進化過程與比較

| 程式 | 形式 | 詞庫 | 連結 |
|---|---|---|---|
| EmEditor-OpenCC-Macro | EmEditor 巨集（三種邏輯） | 巨集內嵌 | https://github.com/skyuns/EmEditor-OpenCC-Macro |
| EmEditor-OpenCC-Plugin | EmEditor 外掛 DLL | DLL 內嵌 | https://github.com/skyuns/EmEditor-OpenCC-Plugin |
| OpenCC-Plus | 單一 exe，GUI+CLI | 外部官方詞庫 | https://github.com/skyuns/OpenCC-Plus |
| OpenCC-Pro | 單一 exe，GUI+CLI | 內建官方詞庫，外部優先 | https://github.com/skyuns/OpenCC-Pro |

## 操作方式（點擊工具列按鈕）
| 按鍵組合 | 行為 |
|---|---|
| 直接點擊 | 執行繁簡轉換（`TW2S` / `S2TW`；內建基準 + 較新官方覆寫） |
| `Ctrl` + 點擊 | 啟用結巴分詞（需於 `dictionary/` 放置結巴詞庫；缺詞庫時狀態列標記 `結巴分詞(⚠️缺詞庫)`） |
| `Shift` + 點擊 | 轉換地域用詞（`TW2SP` / `S2TWP`；若同時按住 `Alt` 則由 `Alt` 優先而略過） |
| `Alt` + 點擊 | 略過台灣字形（純 `T2S` / `S2T`，優先於 `Shift`） |
| 開啟 `Caps Lock` | 顯示結巴分詞（需先勾選「開啟 Caps Lock 來顯示結巴分詞」，預設關閉，搭配 `Ctrl` + 點擊；限 10 行／200 字元內，超限彈出視窗取消） |

## 官方詞庫驗證結果
基於 [BYVoid/OpenCC](https://github.com/BYVoid/OpenCC)（commit `a518026`，2026-12-27），以下 7 份內建官方詞庫與官方回歸測試集皆已完成自動化對拍驗證（含 FMM 與結巴模式、ASCII 前綴地域詞與 ASan/UBSan 記憶體檢測）：

| 官方詞庫檔案 | 驗證模式 | 通過數 / 總筆數 | 結果 |
|---|---|---:|---|
| `STPhrases.txt` | 純 `S2T` | 49,313 / 49,313 | ✅ 通過 |
| `STCharacters.txt` | 純 `S2T` | 4,013 / 4,013 | ✅ 通過 |
| `STPhrases_GeneratedFromRegionalPhrases.txt` | 純 `S2T` | 621 / 621 | ✅ 通過 |
| `TSPhrases.txt` | 純 `T2S` | 498 / 498 | ✅ 通過 |
| `TSCharacters.txt` | 純 `T2S` | 4,148 / 4,148 | ✅ 通過 |
| `TWPhrases.txt` | `S2TWP`（`Shift`） | 899 / 899¹ | ✅ 通過 |
| `TWPhrasesRev.txt` | `TW2SP`（`Shift`） | 877 / 877 | ✅ 通過 |
| **合計** | — | **60,369 / 60,369** | **✅ 通過（見¹）** |

> ¹ `TWPhrases.txt` 以繁體鍵直接輸入為 899 / 899；若先經 `t2s` 轉成簡體再測，僅 `捲積` 一筆因 2 字 `卷积` 未收錄於 `STPhrases.txt`（官方自動補詞腳本略過長度 < 3 的詞），經 `s2t` 轉為 `卷積` 而未命中 `捲積 → 摺積`（與官方 `opencc.js.org` `s2twp` 行為一致）。

| 官方回歸測試集 | 驗證範圍 | 通過數 / 總筆數 | 結果 |
|---|---|---:|---|
| `test/testcases/testcases.json` | `s2t` / `s2tw` / `s2twp` / `t2s`² / `tw2s` / `tw2sp` | **487 / 487** | ✅ 全數通過 |
| `test/golden/output/us_constitution_zhs.s2twp.txt` | `s2twp` 美國憲法黃金樣本 | **413 / 413** | ✅ 全數通過 |
| `plugins/jieba/tests/data/jieba_comparison_testcases.json` | 4 組 `*_jieba`（23/23）+ 非結巴 `s2twp`（12/12） | **35 / 35** | ✅ 全數通過 |
| 單字優先順序回歸（`tw2s` / `tw2sp`） | `么→幺`、`鯰→鲇`、`顎→腭` | **6 / 6** | ✅ 全數通過 |

> ² 官方 `test/CommandLineConvertTest.cpp`（約第 375 行）執行 `testcases.json` 時明確加上 `--include-tofu-risk-dictionaries`，故測試工具對 `t2s` 使用 `charactersExt=true`；外掛預設仍維持 `charactersExt=false`（與官方 CLI 預設一致）。另 `jieba_comparison_testcases.json` 內非結巴 `tw2sp` 的舊預期 `Issue767`（`慰借着`）官方 CI 並未執行，實際上與 `opencc.js.org` 相同皆已正確輸出 `慰藉着`。
>
> ³ **結巴模式與官方的差異**：官方 `opencc.exe`（內建 `cppjieba`）將 `；`、`「`、`」` 等中文標點一併送入 HMM Viterbi，因浮點下溢（`MIN_DOUBLE = -3.14e100`）導致標點前後的分詞結果改變（例如 `「即時」` → `「即时」`），已向官方回報（[#1560](https://github.com/BYVoid/OpenCC/issues/1560)）。本外掛預設選取「對齊 OpenCC」，會複製此行為與官方結果一致；切換至「外掛標準」或「巨集邏輯」後僅對漢字區間（`0x4E00~0x9FFF`）執行 HMM，不受標點影響。

## 部署目錄結構（`dictionary/` 全部選配）
將兩個 DLL 放進 EmEditor 的 `PlugIns\` 資料夾，並於「外掛程式 → 自訂外掛程式」掛載即可使用；若有覆寫官方詞庫、客製詞條或使用結巴分詞的需求，再於同層建立 `dictionary\` 子資料夾：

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

### 外掛屬性對話框（`外掛程式 → 自訂外掛程式 → 屬性`）

![外掛屬性與操作說明](./images/properties.png)

採單頁緊湊排版（可完整顯示於 `1366 × 768` 解析度，外部詞庫清單無垂直捲軸），內含操作方式與外部詞庫用途說明：

- **第 1 列**
  - **啟用 CJK 相容漢字正規化**（預設開啟）：關閉時狀態列顯示 `略過相容字`。
  - **轉換模式單選圓鈕**（兩個 DLL 各自保存）：`對齊 OpenCC (預設)`／`外掛標準`／`巨集邏輯`。
    - 選取「巨集邏輯」時，會自動勾選並鎖定「啟用客製化詞庫」（內建巨集版區塊 B/E 與三套規則，外部同名檔仍優先覆寫）；切回前兩者會恢復原勾選狀態。
- **第 2 列**（S2T／T2S 座標對齊）
  - **開啟 Caps Lock 來顯示結巴分詞**（預設關閉）
  - **啟用客製化詞庫**（預設關閉）：實際載入外部客製檔時，狀態列顯示 `客製`。
- **第 3 列**（僅 `OpenCC_T2S.dll`）
  - **優先載入 `dict.txt.big` 結巴詞典**（預設關閉）：對齊官方 `jieba.dict.utf8` 優先順序。
  - **啟用豆腐擴充字**（預設關閉）：啟用官方 `TSCharacters.txt` 標記 `# @tofu-risk` 的擴充候選字（預設關閉以對齊官方 CLI 行為，避免一般字型顯示方框豆腐字）。
- **底部**
  - **執行緒**切換選單：預設 `自動（核心 - 2）`，可切換 `全核心`，顯示當下偵測到的邏輯核心數。
- **介面與版本行為**
  - 工具列按鈕懸浮提示會依 EmEditor 介面語言自動切換（繁中／簡中／英文）；圖示全語系共用清晰版繁體「繁」「簡」，屬性視窗標題列亦顯示對應圖示。
  - 更換版本（升版或降版）時，選項自動恢復預設值。

### 客製化詞庫格式說明（`*rawPhraseExpandedData.txt` / `*rawExceptionData.txt`）
- **編碼**：UTF-8（`LF` / `CRLF` 換行皆可）。所有外部詞庫（官方覆寫、客製、相容表、結巴）皆嚴格驗證 UTF-8，非 UTF-8 將取消轉換並彈出警告指出檔名。
- **格式**：每行一筆，使用 **`原文<Tab>譯文`**（必須以真實 `Tab` 鍵分隔）；若譯文包含多個以空白分隔的候選詞，**僅取第一個**。
- **註解**：僅支援行首 `#` 註解（行首允許空白或 `Tab`；**不支援** `//` 註解）。
- **區塊差異**：
  - **`*rawPhraseExpandedData.txt`（區塊 B）**：優先於官方 `STPhrases.txt` / `TSPhrases.txt` 載入，但仍會經過後續 `TWVariants` / `TWPhrases`（例如 S2TW 下 `里头	裏頭` 會再轉成 `裡頭`）。
  - **`*rawExceptionData.txt`（區塊 E）**：最高優先，直接鎖定最終輸出，不受 `TWVariants` / `TWPhrases` 與 `mmseg` 邊界守衛影響（例如 S2TW 下 `里面	裏面` 維持 `裏面`）。

## 建置方式
- **Windows MSVC x64（推薦）**：透過 `.github/workflows/build-msvc.yml` 在 GitHub Actions（手動 `workflow_dispatch` 觸發）以 `/O2 /MD /GL /LTCG` 建置上傳 Artifacts。
  - 若極少數全新 Windows 環境缺少執行庫，請安裝 Microsoft Visual C++ 2015~2022 Redistributable (x64)。
- **Linux MinGW-w64 交叉編譯驗證**：執行 `src/build.sh`。

## OpenCC 檔案轉換工具（GUI）

![OpenCC 檔案轉換工具](./tools/opencc-gui/OpenCC_GUI.png)

`tools/opencc-gui/` 附有一個獨立的 Windows 圖形介面工具 `OpenCC_GUI.exe`，供不使用 EmEditor、或想直接轉換整個文字檔的人使用。它本身不包含轉換引擎與詞庫，支援雙引擎：官方 `opencc.exe` 與 [OpenCC-Plus](https://github.com/skyuns/OpenCC-Plus) 的 `opencc-plus.exe`。程式會依序偵測同一資料夾中的 `opencc-plus.exe`、`opencc+.exe`、`opencc.exe`，優先呼叫先找到的那一個，標題列與左下角顯示目前引擎名稱、版本與日期；使用前須先準備官方 OpenCC，並將 `OpenCC_GUI.exe` 放進引擎所在的 `bin` 資料夾。轉換結果、詞庫內容與速度，均取決於所搭配的引擎版本，並非使用本外掛內建的轉換引擎。搭配 OpenCC-Plus 多執行緒轉換明顯較快：依 OpenCC-Plus 專案實測（1 GB 文字檔，轉換結果與官方相同），`tw2s` 官方 dev62 平均 13.64 秒、OpenCC Plus 0.0.5.0 平均 1.74 秒，約 7.9 倍；`tw2sp_jieba` 官方平均 213.31 秒、OpenCC Plus 平均 4.57 秒，約 46.7 倍，實際速度依模式、核心數與檔案內容而定。

介面不使用下拉選單，23 種轉換模式全部攤開以單選按鈕呈現：上方藍色區域為簡體與繁體（台灣）之間常用的 8 種模式，包括一般轉換、地域用詞及結巴分詞；下方則依地域排列其餘 15 種模式，只顯示設定檔名。左側列出目前資料夾中的文字檔，右側預覽前十行，並自動偵測 UTF-8、Big5、GBK／GB18030 及 UTF-16（含無 BOM）等編碼，方便先確認原文是繁體或簡體，再選擇轉換方向。檔案可由清單 Ctrl／Shift 多選、瀏覽選取或直接拖放，支援批次轉換；輸出檔會加上模式後綴並放在原檔案旁，同名時自動編號、不覆蓋既有檔案，新產生的檔案也會以淺綠色標示。

為避免誤轉程式碼、設定檔或二進位檔，本工具只接受 `.txt`、`.text`、`.log`、`.md`、`.srt` 五種文字檔副檔名。介面支援繁體中文、简体中文與 English，並可選擇是否將每次轉換的時間、模式、引擎名稱與版本、檔名與耗時記錄到 `OpenCC_GUI.log`。常用模式排列固定，不提供介面客製化；如需調整，可將隨附原始碼交給 AI 或熟悉程式的人修改後重新編譯，或使用 [OpenCC-Plus](https://github.com/skyuns/OpenCC-Plus)。本 GUI 簡易版全部由 Muse 自主完成：邏輯程式碼 + 圖示 + 編譯 + 說明文件，作者只出想法與版面糾正，未出力寫程式，Muse 做程式的時候作者還一直打擾。目前版本為 v0.0.8.3，zip 壓縮包 VirusTotal 檢查結果為 0/68。

## 後記
原本只是讓 Antigravity Gemini Neon 提供一版初步的外掛程式測試可行性後就停止，不過因為效果出乎意料的好，就繼續讓 Gemini Neon 做下去。

為了之後維護簡單，外掛版盡量簡化架構並直接依照 OpenCC 的轉換邏輯，所以可以說[巨集版](https://github.com/skyuns/EmEditor-OpenCC-Macro)適合進階客製化，外掛版則主打簡單易用。

這個外掛所有的程式碼完全由 Gemini Neon 撰寫，不像巨集版的 JSEE 和 C#，我還自己檢視並修改了一部分程式碼。因為 Antigravity 僅用約兩天，就用完 Pro 版額度，v0.0.6.8~v0.0.7.0 版暫由 Muse 代筆，v0.0.7.1 版起繼續由 Antigravity Orchestrator Gemini 更新與發布。

技術面上，這個外掛徹底取代了過去「JSEE 巨集 + PowerShell/C# + 剪貼簿」的橋接流程，改以純原生 C++17 與 EmEditor Plug-in SDK v26.5.0 直接讀寫記憶體並多執行緒處理（實測 1GB 文字檔約 1.5～2.3 秒即可完成轉換，預設自動保留 2 執行緒，可於屬性切換全核心）。同時直接以明文 UTF-8 將官方 `BYVoid/OpenCC` 基準詞庫及緊湊型 CJK 相容漢字表內嵌進 DLL，涵蓋 60,369 筆官方詞條（見¹）與 `testcases.json` 測試項目，並仍保留 `dictionary/` 外部覆寫與結巴分詞的彈性。

發行建置改由 GitHub Actions 以 Windows MSVC x64（`/O2 /MD /GL /LTCG`）編譯並設定中性語言資訊，讓 DLL 體積精簡、相容性佳，也大幅降低防毒軟體誤報機率。

## 授權與致謝
- Copyright (c) 2026 skyuns (天匀). Licensed under the **Apache License, Version 2.0**.
- [BYVoid/OpenCC](https://github.com/BYVoid/OpenCC)（commit `a518026`，2026-12-27）
- [Emurasoft/emeditor-plugin-library](https://github.com/Emurasoft/emeditor-plugin-library)（v26.5.0）
