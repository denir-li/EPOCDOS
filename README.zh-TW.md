<!-- SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent -->
# EPOCDOS：在 EPOC32 上執行 DOS

[English](README.md) | **正體中文**

Psion Series 5、5mx 與 Oregon Scientific Osaris 上的開源 DOS 模擬器，可開 FreeDOS，支援正體中文顯示與輸入。

![Series 5mx：Big5 文字、框線，以及注音輸入送出「台灣」後的聯想詞](docs/5mx-text.png)

**狀態：** 在 MAME 用真實 ROM 測過，實機還沒測。

自製的 8086/80186 核心開 FreeDOS，中文由**主機端**顯示（[DTRE](https://github.com/denir-li/DTRE)）與輸入（[DIME](https://github.com/denir-li/DIME)），DOS 裡不必常駐任何程式。`frontends/epoc` 是 EPOC 程式，`frontends/linux` 是開發用的測試前端。

    cpu86.c ─ B800 文字頁 ─ 差異比對 ─ 框線判斷 ─ 畫面（EPOC：DTRE）
       └─ INT 16h ← 佇列 ← Big5（EPOC：DIME）

## 功能展示

以下都是 MAME 用真實 ROM 執行的畫面，除了最後一節，都是 Series 5mx。

### 在 FreeDOS EDIT 裡輸入中文

最下面一列是輸入法：剛送出「台灣地圖」，接著列出聯想詞。

![在 EDIT 裡用注音輸入「台灣地圖」](docs/5mx-edit.png)

PDA 沒有 Alt 和 F1–F10，先按 Menu 再按字母或數字就可以。這是 Menu、F 打開的 File 選單：

![EDIT 的 File 選單](docs/5mx-menu.png)

### 中文和框線並存

DOS 程式用來畫框的字元和 Big5 的編碼重疊。上圖不判斷框線，外框變成中文字；下圖是預設的自動判斷，外框和中文都正確。

![框線判斷：上為關閉，下為自動](docs/5mx-box.png)

### EPOC 資料夾當成 C:

中文檔名直接顯示，長檔名顯示成別名（最後兩個檔案）。

![DIR 列出資料夾磁碟機](docs/5mx-folder.png)

### CGA 圖形

附的 `CGATEST.COM`，由上到下是 320×200、640×200 和 40 欄文字：

![CGATEST：320×200、640×200、40 欄](docs/5mx-cga.png)

### 在 PDA 上寫 C、編譯、執行

加上開源的 C 編譯器 OpenDC，輸入 `TRY HELLO` 就會開 EDIT，離開後自動編譯並執行。先用注音改字串：

![在 EDIT 裡編輯 HELLO.C，用注音輸入「台灣」](docs/5mx-c-edit.png)

存檔離開，幾秒後就看到結果：

![編譯 HELLO.C 並執行](docs/5mx-c-run.png)

自己編譯的程式也能用 CGA 畫圖，這是範例 `CGA.C`：

![範例 CGA.C 畫的圓](docs/5mx-c-cga.png)

安裝與用法見 [docs/c.zh-TW.md](docs/c.zh-TW.md)。

### 其他機型

Series 5（ER3）：

![Series 5](docs/series5.png)

Osaris（ER4）的螢幕是 320×200，只顯示畫面的一部分，跟著游標移動：

![Osaris](docs/osaris.png)

## 安裝與按鍵

`EPOCDOS.EXE`、`EPOCDOS.BIO`、`EPOCDOS.FNT`、`DOS.IMG`（1.44 MB 開機片）放同一個目錄，例如 CF 卡的 `\Dos\`。
`DOS.IMG` 要自己做，見 [docs/dos-img.md](docs/dos-img.md)。

- 中文顯示需要 `DTRE.CP`、`DTRE09.GDR`、`DTRE07.GDR`，放在同一個目錄；字型也可以放 `\Dtre\`。
- 中文輸入需要 DIME 的 `PHRASE.DTB`、`ASSOC.DTB`、`CP950.DTB`，放在同一個目錄或 `\System\Fep\`；`DIME.CFG` 照用。

這兩組檔案缺了也能執行，只是沒有對應的功能。製作方式見[建置](#建置)。

| 按鍵 | 作用 |
|---|---|
| Ctrl+Space | 中英切換 |
| Menu，再按 a–z | Alt+字母 |
| Menu，再按 1–9、0 | F1–F10 |
| Menu 兩次 | F10 |
| Menu，再按 Tab | 框線判斷：自動 → 全部單位元組 → 關 |
| Menu，再按 Enter | 圖形畫面反白 |
| Menu，再按 Esc | 結束 |
| Fn+方向鍵 | PgUp、PgDn、Home、End |
| Shift+Del | Delete |

螢幕小於 640×240 時，畫面跟著游標移動。

### 資料夾磁碟機

EPOC 的資料夾可以直接當成 DOS 磁碟機，DOS 裡不必載入驅動程式。需要 DOS 4 以上，磁碟代號不能超過 `LASTDRIVE`。
沒有設定檔時，C: 是程式旁邊的 `C` 資料夾（自動建立）。要改就在程式旁邊放 `EPOCDOS.CFG`，一行一台，最多 4 台：

    # 註解
    C=C                 相對於程式目錄
    D=\                 程式所在的磁碟
    E=C:\Documents      EPOC 的完整路徑

（右邊的說明不要寫進檔案。）

- 長檔名顯示成別名，例如 `WELC~NBT.TXT`；名稱固定，不隨其他檔案增減而變。EPOC 上的檔名不會被改。
- 中文檔名用 Big5。COMMAND.COM 會把部分字的第二位元組轉成大寫，提示字元的路徑可能顯示成別的字（台 → 出），不影響使用。
- 第二位元組是 5Ch 的字（功、許、蓋……）不能用在檔名。
- 中文檔名在電腦上看到的會是亂碼，因為 EPOC 以西文編碼存檔名。
- 同時使用的搜尋共用 1,200 個目錄項目，單一資料夾超過就列不完。

### 圖形模式

支援 CGA：320×200 四色（模式 4、5）、640×200 雙色（模式 6）、40 與 80 欄文字和換頁。四個顏色依亮度排成四級灰階。

- 640 寬的機器把 320 點模式橫向放大一倍；320 寬的機器原寬顯示，640 點模式則兩點併一點。
- 螢幕高 200 以下時，圖形模式不顯示狀態列。
- 圖形模式裡不顯示中文。
- 程式自己接鍵盤中斷（INT 9）時，改送按下和放開的掃描碼，此時 Fn 當 Alt。
- `CGATEST.COM` 是測試程式，每按一鍵換一個畫面。

## 建置

### EPOC 版

需要 ER5 C++ SDK（Linux 版 gcc）和兩個姊妹專案：[DTRE](https://github.com/denir-li/DTRE)（顯示）與 [DIME](https://github.com/denir-li/DIME)（輸入）。

    . /path/to/er5sdk/start_epoc_sdk.sh
    git clone https://github.com/denir-li/DTRE ../DTRE
    git clone https://github.com/denir-li/DIME ../DIME
    DTRE=../DTRE DIME=../DIME frontends/epoc/build.sh
    make            # EPOCDOS.BIO = build/bios，EPOCDOS.FNT = build/EPOCDOS.FNT，DOS.IMG = build/fd.img

中文顯示和輸入的資料檔也由這兩個專案產生：

    (cd ../DIME && make sources && make tables codepages)     # build/tables/PHRASE.DTB、ASSOC.DTB，build/cp/CP950.DTB
    (cd ../DTRE && python3 tools/dfont/mkcp.py big5 -o DTRE.CP)

`DTRE09.GDR`、`DTRE07.GDR` 用 DTRE 的 `tools/mkfonts.py` 製作，見它的[字型工具說明](https://github.com/denir-li/DTRE/blob/HEAD/tools/dfont/README.zh-TW.md)。
目前以 DTRE `6a4dd96`、DIME `16b080b` 測試。

### Linux 版

需要 gcc、nasm、curl、python3 + fonttools + Pillow；測試另需 mtools。
第一次 `make` 會下載 FreeDOS 開機片和兩套字型到 `third_party/download/`，並核對 SHA-256；這些檔案不收進 repo。

    make            # 建置
    make test       # 誤判率測試、示範腳本，畫面輸出到 out/
    make cputest SST=…/8088/v2   # 核心對真實 8088 晶片的測試資料
    make armtest    # 組語核心對 C 核心、對真實晶片（需要 qemu-arm）
    make cachesim   # 用快取模型估算實機成本

## 測試狀況（MAME，真實 ROM，2026-12-30）

「—」表示沒測。

| | Series 5 (ER3) | OsariS (ER4) | 5mx (ER5) |
|---|---|---|---|
| 開機到 `A:\>` | ✓ | ✓ | ✓ |
| `BENCH.COM`（count=200）總時間，C 核心 → 組語 | 2628 → 1286 | 2455 → 1191 | 1215 → 564 |
| `TYPE` Big5 檔 | ✓ | ✓ | ✓ |
| DIME 注音輸入 | ✓ | ✓ | ✓ |
| FreeDOS EDIT：開啟中文檔 | ✓ | ✓ | ✓ |
| FreeDOS EDIT：Alt 選單、插入中文 | — | — | ✓ |
| 寫檔後從映像檔驗證 | — | — | ✓ |
| 資料夾磁碟機：DIR、COPY、MD、TYPE | ✓ | ✓ | ✓ |
| 資料夾磁碟機：中文檔名 | ✓ | ✓ | ✓ |
| 資料夾磁碟機：EDIT 存檔、3 台同時掛 | — | — | ✓ |
| 用 OpenDC 編譯並執行 C 程式 | — | — | ✓ |
| CGA 四種模式（CGATEST） | ✓ | ✓ | ✓ |
| 自己接 INT 9 的 CGA 遊戲，方向鍵 | ✓ | ✓ | ✓ |
| Menu+Esc 結束 | — | ✓ | ✓ |

Revo、618C 沒測；實機都還沒測。MAME 沒有模擬快取和記憶體等待時間，實機可能較慢。

`BENCH.COM` 做固定工作量（篩質數、排序、文字處理），印出各花幾個 1/18.2 秒；隨附的是 count=100。
第四項 `dos` 反覆呼叫 DOS，程式碼面積大，用來看快取的影響；前三項都放得進 8 KB 快取。
狀態列的 MIPS 會隨程式內容變動，不適合比較版本；閒置時的數字也不準，以忙碌時為準。

## 檔案

| 檔案 | 內容 |
|---|---|
| `src/cpu86.c` | 8086/80186 核心。C89，狀態都在 `Cpu` |
| `src/cpu86arm.c` | 常用指令的 ARMv3 組語，由 `tools/mkarm.py` 產生；其他指令退回 `cpu86.c`。定義 `CPU86_C` 就不用它 |
| `src/textpage.c` | 雙位元組配對、CP437 框線判斷、差異重繪 |
| `src/video.c` | INT 10h、CGA 圖形、40 欄文字 |
| `src/hostcon.c` | INT 9、INT 16h、INT 21h AX=6300h、I/O 埠、整字刪除 |
| `src/hostfs.c` | 資料夾磁碟機（INT 2Fh AH=11h） |
| `frontends/epoc/EpocDos.cpp` | EPOC 前端：視窗、按鍵、DTRE、DIME、磁片 |
| `frontends/linux/main_linux.c` | 測試前端（腳本、截圖、磁碟、時鐘） |
| `frontends/linux/render.c` | 測試前端的畫字 |
| `frontends/linux/hostfs_linux.c` | 測試前端的檔案存取 |
| `tools/mkarm.py` | 產生組語核心 |
| `tools/patch_bios.py` | 修改 8086tiny 的 BIOS，把 INT 10h、16h 交給主機 |
| `tools/mkdosimg.py` | 製作 `DOS.IMG`，只需要 Python |
| `tools/mkcpack.py`、`samples/c/` | 製作 C 編譯器套件；批次檔與範例 |
| `tools/mkfont9.py` | 產生 8×9、16×9 和圖形模式的 8×8 字型 |
| `tools/fetch.sh` | 下載磁片與字型 |
| `tools/run.py` | 執行測試腳本，截圖轉成 PNG |
| `tools/cachesim/` | ARM7 週期與快取模型 |
| `tools/sst2bin.py`、`tests/ssttest.c` | 晶片測試的轉檔與執行 |
| `tests/armtest.c` | 組語核心對 C 核心的比對 |
| `tests/*.txt` | 測試腳本 |

`src/` 除了 `cpu86arm.c` 以外都是沒有平台呼叫的 C89。

## 量測

| 項目 | 結果 |
|---|---|
| 開機到 `A:\>` | 610 萬個 8086 指令（含 F8 等待） |
| 真實 8088 晶片測試，C 核心 | 2,734,566 筆通過、0 失敗；另 42,434 筆屬刻意不支援的行為 |
| V20 晶片測試（只取 80186 指令），C 核心 | 144,658 筆通過、0 失敗；另 21,342 筆屬刻意不支援或 V20 獨有的行為 |
| 晶片測試，組語核心 | 8088 292,855 筆、V20 144,658 筆通過，0 失敗 |
| 組語核心對 C 核心（`tests/armtest.c`） | 50 萬個隨機程式，暫存器、旗標、記憶體、指令數全部一致 |
| 重疊的 REP MOVS（`tests/movstest.c`） | 20 萬次隨機測試，0 錯 |
| 退回 C 的指令 | 開機、DIR、EDIT 約 1–6%（補上 DIV、INT、IRET 等之前的數字） |
| 核心程式碼 | C 約 25 KB，組語約 44 KB（每個 opcode 128 位元組的格子，很多是空的） |
| 快取模型（失誤 12／20 週期）：DIR、EDIT、MEM、COPY 忙碌階段 | 每個 8086 指令 57／68 → 51／60 個 ARM 週期；小迴圈約 29–35，不受影響。**估計值**，沒有實機驗證 |
| `tp_classify` 一頁 | 約 11 萬個 ARM 指令 |
| 框線誤判：DOSCJK 文件與原始碼 26,181 字 | 0 字 |
| 框線誤判：整頁亂數常用字 200 萬字 | 886 字（0.04%） |
| 圖形重畫（5mx 上的 CGA 遊戲） | 約 3–9% 的時間 |
| ASan／UBSan | 核心測試與示範腳本沒有記憶體或未對齊錯誤 |

## 已知限制

- 不到 3 格寬的小框（`┌─┐`、`│OK│`）仍會誤判成中文；可用 Menu、Tab 切換判斷方式。
- 9×9 與 7×7 字型都沒有的次常用字 3,632 個，以空心方框顯示。
- 核心：位移 FFFFh 的字組不繞回段首、1 MB 不繞回、沒有 8087、移位次數照 80186 只取 5 位元、0Fh 是主機呼叫。
- 計時器每 20,000 個指令檢查一次，1 MIPS 時約 50 次一秒。
- 沒有 EGA、VGA、喇叭、搖桿、硬碟映像。
- CGA：改 CRTC 暫存器的特殊模式（如 160×100 16 色）、每條線換色都不支援；最暗的顏色在黑底上不容易看清楚。
- 整字刪除以畫面判斷，自己處理雙位元組的程式可能會刪錯；目前只有測試前端能用 `smartbs 0` 關閉。

## 授權

Copyright (c) 2026 Denir Li

Apache-2.0 OR BSD-2-Clause-Patent（見 [LICENSE](LICENSE)）；第三方素材見 [NOTICE](NOTICE)。
散布編譯好的程式時，請附上 `NOTICE` 和它提到的授權文字。
`DOS.IMG` 裡的 FreeDOS 多為 GPL，散布它就要另外提供對應的原始碼，所以這裡不附。
參與方式見 [CONTRIBUTING.md](CONTRIBUTING.md)（DCO）。

### AI 輔助開發聲明

本專案的部分程式碼與文件由 AI 工具產生或協助完成（Vibe Coding），再由作者審閱、整合與修改。
