<!-- SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent -->
# 在 EPOCDOS 裡寫 C

[English](c.md) | **正體中文**

用 FreeDOS EDIT 寫程式，用 OpenDC 編譯成 DOS 的 EXE，全部在 PDA 上完成。[OpenDC](https://github.com/the-grue/OpenDC) 0.8 是 DeSmet C 的開源後續版。

## 安裝

先裝好 EPOCDOS。把套件 `epocdos-c.zip` 裡的 `Dos` 複製到 CF 卡，和原有的 `Dos` 合併，約 300 KB。`source` 和 `LICENSES` 不必放進卡裡。

沒有套件時，在 EPOCDOS 的原始碼目錄執行 `python3 tools/mkcpack.py` 就能做一份。

## 使用

先輸入 `C:` 切換到 C:，再輸入：

| 指令 | 作用 |
|---|---|
| `TRY HELLO` | 用 EDIT 開 `HELLO.C`，離開後自動編譯並執行 |
| `CC HELLO` | 把 `HELLO.C` 編譯成 `HELLO.EXE` |
| `HELLO` | 執行 |

檔名不用打 `.C`。要寫新程式就用新的名字，例如 `TRY TEST`。
在 EDIT 裡，Menu、F、S 是存檔，Menu、F、X 是離開，Ctrl+Space 切換中文輸入。

範例：

- `HELLO.C`：印出中文。
- `GUESS.C`：猜數字，示範鍵盤輸入和亂數。
- `CGA.C`：用 CGA 畫圓，示範用 `_doint()` 呼叫 BIOS。

## 寫程式時要注意

- **第二位元組是 5Ch 的中文字**（功、許、蓋……）在字串裡要多打一個反斜線，例如 `"成功\\！"`。編譯器會把這個位元組當成反斜線。
- 變數要在區塊開頭宣告。這個編譯器源自 1980 年代，請用 C89 的寫法。
- 函式原型、`long`、浮點數、`printf` 和檔案讀寫都試過，可以用。浮點數用軟體計算，不需要 8087。
- `CC.BAT` 不支援 `#asm`。要呼叫 BIOS 或 DOS，用 `_doint()` 和 `_rax`、`_rbx`、`_rcx`、`_rdx`，見 `CGA.C`。
- `CC` 假設編譯器在 `C:\ODC`。

編譯錯誤會列出行號，`$$` 標出位置。`ODC` 裡還有除錯器 `D88`、組譯器 `ASM88` 和程式庫工具 `LIB88`，在 EPOCDOS 上還沒測過。

## 速度

在 MAME 模擬的 Series 5mx 上，用同系列的 DeSmet C 3.1b 測得：

| 程式 | 編譯 | 連結 |
|---|---|---|
| 質數篩，19 行 | 2.5 秒 | 2.2 秒 |
| 井字棋，527 行 | 2.6 秒 | 2.4 秒 |

實機還沒測，可能較慢。

## 授權

- OpenDC：GPL-2.0-or-later；其中的執行期程式庫附有 LGPL-2.1 的授權文字。原始碼在套件的 `source`，沒有修改過。
- 批次檔、範例和本文：Apache-2.0 OR BSD-2-Clause-Patent，Copyright (c) 2026 Denir Li。
