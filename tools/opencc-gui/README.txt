OpenCC 檔案轉換工具 v0.0.8.3
==============================
https://github.com/skyuns/EmEditor-OpenCC-Plugin


繁體中文
--------

【這是什麼】

這是 OpenCC 轉換引擎的圖形介面外殼，讓使用者不必在命令列輸入
參數，也能選檔案、選轉換模式並完成繁簡轉換。

本程式本身不包含轉換引擎，也不內建詞庫；按下「開始轉換」後，
支援雙引擎：官方 opencc.exe 與 OpenCC-Plus 的
opencc-plus.exe。它會依序偵測同一資料夾中的引擎：
opencc-plus.exe、opencc+.exe、opencc.exe，優先呼叫先找到的
那一個，並依所選
模式傳入對應的設定檔名稱。標題列與左下角會顯示目前使用
的引擎名稱、版本與日期；找不到任何引擎時會明確提示。實際轉換結果、詞庫內容與速度，都取決於使用者
所搭配的 OpenCC 版本。因此，使用前必須先備妥可正常執行的
OpenCC，本工具無法單獨完成轉換。

若搭配 OpenCC-Plus（https://github.com/skyuns/OpenCC-Plus），
多執行緒轉換速度明顯較快。依 OpenCC-Plus 專案實測（1 GB
文字檔，轉換結果與官方相同）：tw2s 官方 dev62 平均 13.64 秒、
OpenCC Plus 0.0.5.0 平均 1.74 秒，約 7.9 倍；tw2sp_jieba
官方平均 213.31 秒、OpenCC Plus 平均 4.57 秒，約 46.7 倍。
實際速度依模式、核心數與檔案內容而定。

【安裝與啟動】

1. 先準備官方 OpenCC，確認其中有 opencc.exe 與各模式所需的
   設定檔（.json）；若有 opencc-plus.exe（或 opencc+.exe），
   也放進同一資料夾，程式會優先使用它。
2. 將 OpenCC_GUI.exe 放進引擎所在的資料夾，通常是
   OpenCC 的 bin 資料夾。
3. 直接執行 OpenCC_GUI.exe，不需安裝，也不需輸入指令。

若找不到任何引擎（opencc-plus.exe / opencc+.exe /
opencc.exe），或所選模式的設定檔不存在，轉換將無法進行；
請先確認本程式與引擎位於同一資料夾，且引擎本身可以正常
運作。

【介面說明】

介面不使用下拉選單。23 種轉換模式全部攤開，以單選按鈕
呈現，避免選項被隱藏，也減少點錯的機會。

上方藍色區域是 8 種常用模式，包含簡體與繁體（台灣）之間
的一般轉換、地域用詞轉換與結巴分詞轉換；下方黑色區域是
其餘 15 種模式，只顯示設定檔名，並依台灣、香港、日本等
地域關係排列成 3 欄 × 5 列。

介面語言會依 Windows 語系自動選用繁體中文、简体中文或
English，也可以在視窗上方手動切換。

【使用步驟】

1. 選擇檔案
   左側會列出目前資料夾中的文字檔，一次顯示 10 個。也可以
   按「瀏覽...」選取檔案，或直接把檔案拖進視窗。

   在清單中可用 Ctrl 或 Shift 連續選取多個檔案；拖放多個
   檔案，或在瀏覽視窗中多選，也可以一次批次轉換。進入
   拖放批次狀態時，清單標題與底色會改變。單選一個檔案時
   也可以按「清除」，清掉所選檔案與清單中的藍色選取；用
   瀏覽選到清單中的檔案時，藍色選取會移到該檔案，選到
   清單外的檔案或手動改掉上方檔名時，藍色選取會消失。

2. 查看預覽
   選取檔案後，右側會顯示前十行內容，方便先確認原文是
   繁體、簡體或其他文字，再決定轉換方向。預覽只讀取檔案
   開頭最多 32 KB，過長的單行也會截斷顯示，因此即使檔案
   很大，或第一行異常地長，也不必把整個檔案載入預覽。
   預覽會自動偵測編碼（UTF-8、Big5、GBK／GB18030、UTF-16
   LE／BE，含沒有 BOM 的 UTF-16），並把偵測到的編碼顯示在
   預覽標題旁；例如在繁體系統上預覽簡體 GBK 檔案，不會再
   顯示亂碼。偵測只影響預覽顯示，不改變轉換方式。

3. 選擇模式並轉換
   預設模式是 s2tw（簡轉繁，台灣字形）。點選一種轉換
   模式，再按深青色的「開始轉換」。批次轉換時，所選
   檔案會依序使用同一模式處理，狀態列會顯示進度與結果。

4. 查看輸出
   輸出檔會放在原檔案旁，檔名格式為：

       原檔名_模式.原副檔名

   例如「說明_s2twp.txt」。若同名檔案已經存在，程式會
   自動加上 _1、_2 等編號，不會覆蓋既有檔案。轉換完成後
   會顯示耗時；新產生的檔案若出現在清單中，會以淺綠色
   底色標示，方便與原有檔案區分。

【支援的檔案類型】

本工具只接受下列文字檔副檔名：

    .txt、.text、.log、.md、.srt

程式碼、設定檔與二進位檔等其他格式，經過文字轉換後可能
損壞內容或失去原有功能，因此刻意不開放。這是一個用途
明確的簡易工具，不試圖包辦所有檔案格式。

【轉換紀錄】

狀態列右側有「紀錄」核取方塊，預設不勾選。勾選後，每次
轉換都會在同一資料夾的 OpenCC_GUI.log 末尾追加一行，
記錄時間、模式、引擎名稱與版本（例如 opencc.exe 1.4.2、
opencc-plus.exe 0.0.5.0）、輸入檔名、輸出檔名、耗時與成功或失敗；
紀錄只寫檔名，不寫完整路徑。取消勾選後便不再寫入。

【自訂需求】

常用模式的排列是固定的，介面不提供拖曳排序、增刪模式或
其他客製化設定，以保持操作簡單、版面穩定。

如需調整，可將隨附原始碼交給 AI 或熟悉程式的人修改後
重新編譯，或使用 OpenCC-Plus
（https://github.com/skyuns/OpenCC-Plus）。

【關於本程式】

本 GUI 簡易版全部由 Muse 自主完成：邏輯程式碼 + 圖示 +
編譯 + 說明文件。作者只出想法與版面糾正，未出力寫程式。
Muse 做程式的時候，作者還一直打擾。

v0.0.8.3 zip 壓縮包已送交 VirusTotal 檢查，結果為 0/68。

原始碼：OpenCC_GUI.cpp、OpenCC_GUI.rc、OpenCC_GUI.ico
這是單一 Win32 API 程式，除 Windows 系統 DLL 外，
不依賴其他執行階段套件。

編譯方式：
    x86_64-w64-mingw32-windres OpenCC_GUI.rc -O coff -o OpenCC_GUI.res
    x86_64-w64-mingw32-clang++ -O2 -std=c++17 -municode -mwindows ^
        -static ^
        -o OpenCC_GUI.exe OpenCC_GUI.cpp OpenCC_GUI.res ^
        -lcomdlg32 -lshell32 -lshlwapi -lcomctl32 -lversion


简体中文
--------

【这是什么】

这是 OpenCC 转换引擎的图形界面外壳，让用户不必在命令行输入
参数，也能选择文件、选择转换模式并完成繁简转换。

本程序本身不包含转换引擎，也不内置词库；点击“开始转换”后，
支持双引擎：官方 opencc.exe 与 OpenCC-Plus 的
opencc-plus.exe。它会依次侦测同一文件夹中的引擎：
opencc-plus.exe、opencc+.exe、opencc.exe，优先调用先找到的
那一个，并按所选
模式传入对应的配置文件名。标题栏与左下角会显示当前使用
的引擎名称、版本与日期；找不到任何引擎时会明确提示。实际转换结果、词库内容与速度，都取决于用户所
搭配的 OpenCC 版本。因此，使用前必须先准备好可正常运行的
OpenCC，本工具无法单独完成转换。

若搭配 OpenCC-Plus（https://github.com/skyuns/OpenCC-Plus），
多线程转换速度明显较快。依 OpenCC-Plus 项目实测（1 GB
文本文件，转换结果与官方相同）：tw2s 官方 dev62 平均 13.64 秒、
OpenCC Plus 0.0.5.0 平均 1.74 秒，约 7.9 倍；tw2sp_jieba
官方平均 213.31 秒、OpenCC Plus 平均 4.57 秒，约 46.7 倍。
实际速度依模式、核心数与文件内容而定。

【安装与启动】

1. 先准备官方 OpenCC，确认其中有 opencc.exe 与各模式所需的
   配置文件（.json）；如果有 opencc-plus.exe（或
   opencc+.exe），也放进同一文件夹，程序会优先使用它。
2. 将 OpenCC_GUI.exe 放进引擎所在的文件夹，通常是
   OpenCC 的 bin 文件夹。
3. 直接运行 OpenCC_GUI.exe，无需安装，也无需输入命令。

如果找不到任何引擎（opencc-plus.exe / opencc+.exe /
opencc.exe），或所选模式的配置文件不存在，转换将无法进行；
请先确认本程序与引擎位于同一文件夹，且引擎本身可以正常
工作。

【界面说明】

界面不使用下拉菜单。23 种转换模式全部摊开，以单选按钮呈现，
避免选项被隐藏，也减少点错的机会。

上方蓝色区域是 8 种常用模式，包括简体与繁体（台湾）之间的
一般转换、地域用词转换与结巴分词转换；下方黑色区域是其余
15 种模式，只显示配置文件名，并按台湾、香港、日本等地域
关系排列成 3 栏 × 5 列。

界面语言会按 Windows 语言自动选用繁體中文、简体中文或
English，也可以在窗口上方手动切换。

【使用步骤】

1. 选择文件
   左侧会列出当前文件夹中的文本文件，一次显示 10 个。也可以
   点击“浏览...”选取文件，或直接把文件拖进窗口。

   在列表中可用 Ctrl 或 Shift 连续选取多个文件；拖放多个
   文件，或在浏览窗口中多选，也可以一次批量转换。进入拖放
   批量状态时，列表标题与底色会改变。单选一个文件时也可
   点击“清除”，清掉所选文件与列表中的蓝色选取；用浏览
   选到列表中的文件时，蓝色选取会移到该文件，选到列表外
   的文件或手动改掉上方文件名时，蓝色选取会消失。

2. 查看预览
   选取文件后，右侧会显示前十行内容，方便先确认原文是繁体、
   简体或其他文字，再决定转换方向。预览只读取文件开头最多
   32 KB，过长的单行也会截断显示，因此即使文件很大，或
   第一行异常地长，也不必把整个文件载入预览。
   预览会自动侦测编码（UTF-8、Big5、GBK／GB18030、UTF-16
   LE／BE，含没有 BOM 的 UTF-16），并把侦测到的编码显示在
   预览标题旁；例如在繁体系统上预览简体 GBK 文件，不会再
   显示乱码。侦测只影响预览显示，不改变转换方式。

3. 选择模式并转换
   默认模式是 s2tw（简转繁，台湾字形）。点选一种转换
   模式，再点击深青色的“开始转换”。批量转换时，所选
   文件会依次使用同一模式处理，状态栏会显示进度与结果。

4. 查看输出
   输出文件会放在原文件旁，文件名格式为：

       原文件名_模式.原扩展名

   例如“说明_s2twp.txt”。如果同名文件已经存在，程序会
   自动加上 _1、_2 等编号，不会覆盖已有文件。转换完成后会
   显示耗时；新产生的文件如果出现在列表中，会以浅绿色底色
   标示，方便与原有文件区分。

【支持的文件类型】

本工具只接受下列文本文件扩展名：

    .txt、.text、.log、.md、.srt

代码、配置文件与二进制文件等其他格式，经过文字转换后可能
损坏内容或失去原有功能，因此刻意不开放。这是一个用途明确
的简易工具，不试图包办所有文件格式。

【转换记录】

状态栏右侧有“记录”复选框，默认不勾选。勾选后，每次转换
都会在同一文件夹的 OpenCC_GUI.log 末尾追加一行，记录时间、
模式、引擎名称与版本（例如 opencc.exe 1.4.2、
opencc-plus.exe 0.0.5.0）、输入文件名、输出文件名、耗时与成功或失败；
记录只写
文件名，不写完整路径。取消勾选后便不再写入。

【自定义需求】

常用模式的排列是固定的，界面不提供拖曳排序、增删模式或
其他自定义设置，以保持操作简单、版面稳定。

如需调整，可将随附源代码交给 AI 或熟悉程序的人修改后
重新编译，或使用 OpenCC-Plus
（https://github.com/skyuns/OpenCC-Plus）。

【关于本程序】

本 GUI 简易版全部由 Muse 自主完成：逻辑代码 + 图标 +
编译 + 说明文件。作者只出想法与版面纠正，未出力写程序。
Muse 做程序的时候，作者还一直打扰。

v0.0.8.3 zip 压缩包已送交 VirusTotal 检查，结果为 0/68。

源代码：OpenCC_GUI.cpp、OpenCC_GUI.rc、OpenCC_GUI.ico
这是单个 Win32 API 程序，除 Windows 系统 DLL 外，
不依赖其他运行时组件。

编译方式：
    x86_64-w64-mingw32-windres OpenCC_GUI.rc -O coff -o OpenCC_GUI.res
    x86_64-w64-mingw32-clang++ -O2 -std=c++17 -municode -mwindows ^
        -static ^
        -o OpenCC_GUI.exe OpenCC_GUI.cpp OpenCC_GUI.res ^
        -lcomdlg32 -lshell32 -lshlwapi -lcomctl32 -lversion


English
-------

[What this is]

This is a graphical front end for an OpenCC conversion engine. It lets
you choose files and a conversion mode without typing command-line
options.

The program contains no conversion engine and no built-in
dictionaries. When you click Convert, it looks in its own folder
Two engines are supported: the official opencc.exe and
OpenCC-Plus's opencc-plus.exe. It looks in its own folder
for an engine in this order -- opencc-plus.exe, opencc+.exe,
then opencc.exe -- launches the first one found, and passes it
the configuration name for the selected mode. The title bar
and bottom-left corner show the engine in use, with its
version and date; if
no engine is found, a clear message says so. Conversion results, dictionary data, and speed
therefore depend on the OpenCC build you pair it with. A working
OpenCC installation is required; this tool cannot convert text on
its own.

Paired with OpenCC-Plus (https://github.com/skyuns/OpenCC-Plus),
multi-threaded conversion is much faster. Per the OpenCC-Plus
project's measurements (1 GB text file, results identical to the
official build): tw2s averaged 13.64 s on official dev62 versus
1.74 s on OpenCC Plus 0.0.5.0 (about 7.9x); tw2sp_jieba averaged
213.31 s versus 4.57 s (about 46.7x). Actual speed depends on
the mode, core count, and file content.

[Installation and startup]

1. Prepare an official OpenCC package containing opencc.exe and
   the configuration files (.json) for the modes you need. If you
   have opencc-plus.exe (or opencc+.exe), put it in the same
   folder too; it will be preferred.
2. Put OpenCC_GUI.exe in the same folder as the engine, normally
   OpenCC's bin folder.
3. Run OpenCC_GUI.exe. No installation or commands are required.

If no engine can be found (opencc-plus.exe / opencc+.exe /
opencc.exe), or the selected mode's configuration file is
missing, conversion cannot proceed. Check that this program and
the engine are in the same folder and that the engine itself
works.

[Interface]

There are no dropdown menus. All 23 conversion modes are shown as
radio buttons, so no option is hidden and there is less chance of
clicking the wrong one.

The blue area at the top contains the 8 common modes: ordinary,
regional-wording, and Jieba-segmentation conversions between
Simplified Chinese and Traditional Chinese (Taiwan). The black
area below contains the other 15 modes, shown by configuration
name only and arranged by region -- Taiwan, Hong Kong, and Japan
-- in 3 columns by 5 rows.

The interface language follows the Windows UI language:
Traditional Chinese, Simplified Chinese, or English. It can also
be switched manually at the top of the window.

[How to use]

1. Choose files
   The list on the left shows text files in the current folder,
   10 at a time. You can also click Browse or drag files into
   the window.

   Ctrl-click or Shift-click in the list to select several files.
   Dropping multiple files, or selecting several in the Browse
   dialog, also starts a batch. In drop-batch state the list
   title and background change. Clear also works for a single
   selected file, removing both the file and the blue list
   selection. Browsing to a file that is in the list moves the
   blue selection to it; browsing outside the list, or editing
   the file name above by hand, clears the blue selection.

2. Check the preview
   After a file is selected, the right pane shows its first
   10 lines, so you can confirm whether the source is
   Traditional, Simplified, or another script before choosing a
   direction. The preview reads at most the first 32 KB and
   truncates very long lines, so a huge file -- or an unusually
   long first line -- does not have to be loaded in full.
   The preview auto-detects the encoding (UTF-8, Big5,
   GBK/GB18030, and UTF-16 LE/BE, including UTF-16 without a
   BOM) and names it beside the preview heading, so a Simplified
   GBK file no longer shows as mojibake on a Traditional Chinese
   system. Detection affects only the preview display, not how
   conversion is performed.

3. Choose a mode and convert
   The default mode is s2tw (Simplified to Traditional, Taiwan
   variants). Select one conversion mode and click the deep
   teal Convert button. In a batch,
   every selected file is processed in turn with the same mode,
   and the status bar shows progress and the result.

4. Find the output
   Output is written beside the input file as:

       name_<mode>.<original extension>

   For example, notes_s2twp.txt. If that name already exists,
   _1, _2, and so on are added automatically; existing files are
   never overwritten. Elapsed time is shown when conversion
   finishes. Newly created files that appear in the list are
   tinted light green so they stand out from older files.

[Supported file types]

Only these text-file extensions are accepted:

    .txt, .text, .log, .md, .srt

Code, configuration files, binaries, and other formats can be
damaged or lose their function if passed through text conversion,
so they are deliberately not opened. This is a focused, simple
tool, not an all-in-one converter for every file format.

[Conversion log]

A Log check box sits at the right end of the status bar and is
off by default. When it is ticked, each conversion appends one
line to OpenCC_GUI.log in the same folder, recording the time,
mode, engine name and version (for example opencc.exe 1.4.2 or
opencc-plus.exe 0.0.5.0), input file name, output file name,
elapsed time, and
success or failure. File names only are recorded, not full
paths. Unticking the box stops further logging.

[Customization]

The common modes are fixed in place. The interface offers no
drag-to-reorder, add-or-remove, or other customization settings,
keeping operation simple and the layout stable.

If you need changes, give the included source code to an AI or
to someone familiar with programming, have it changed and rebuilt,
or use OpenCC-Plus (https://github.com/skyuns/OpenCC-Plus).

[About this program]

This simple GUI was made entirely by Muse on its own: logic
code, icon, compilation, and documentation. The author only
supplied ideas and layout corrections and wrote no code -- and
kept interrupting Muse while it worked.

The v0.0.8.3 zip was checked on VirusTotal: 0/68.

Source: OpenCC_GUI.cpp, OpenCC_GUI.rc, and OpenCC_GUI.ico.
It is a single Win32 API program with no runtime dependencies
beyond Windows system DLLs.

Build:
    x86_64-w64-mingw32-windres OpenCC_GUI.rc -O coff -o OpenCC_GUI.res
    x86_64-w64-mingw32-clang++ -O2 -std=c++17 -municode -mwindows ^
        -static ^
        -o OpenCC_GUI.exe OpenCC_GUI.cpp OpenCC_GUI.res ^
        -lcomdlg32 -lshell32 -lshlwapi -lcomctl32 -lversion
