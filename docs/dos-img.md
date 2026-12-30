<!-- SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent -->
# 製作 DOS.IMG / Making DOS.IMG

EPOCDOS 從 1.44 MB 的開機片映像檔 `DOS.IMG` 啟動。FreeDOS 多為 GPL，散布映像檔就要一併提供原始碼，所以不附在這裡，請自己做一份。
EPOCDOS boots from `DOS.IMG`, a 1.44 MB floppy image.  FreeDOS is mostly GPL and sharing an image means offering its
source as well, so none is included; please make your own.

## 方法一：用附的程式（建議）/ 1. With the program provided (recommended)

需要 Python 3 和網路，Windows、macOS、Linux 都可以。在 `mkdosimg.py` 所在的資料夾執行：
With Python 3 and a network connection, on Windows, macOS or Linux, run this in the folder holding `mkdosimg.py`:

    python3 mkdosimg.py        （Windows：py mkdosimg.py）

它會下載 8086tiny 專案附的 FreeDOS 磁片、核對 SHA-256、拿掉上面的商業遊戲、換上適合 PDA 的設定檔，產生 `DOS.IMG`。
把 `DOS.IMG` 放到 `EPOCDOS.EXE` 旁邊就完成了。
It downloads the FreeDOS floppy that comes with 8086tiny, checks its SHA-256, removes a commercial game found on it,
installs start-up files that suit a PDA and writes `DOS.IMG`.  Put that beside `EPOCDOS.EXE`.

不能直接連線時，用瀏覽器下載這個檔案，再執行 `python3 mkdosimg.py fd.img`：
Without direct access, download this file in a browser and run `python3 mkdosimg.py fd.img`:

https://raw.githubusercontent.com/adriancable/8086tiny/c79ca2a34d96931d55ef724c815b289d0767ae3a/fd.img

要順便放入自己的檔案，接在後面即可（檔名要 8.3）：
To add files of your own, list them at the end (8.3 names):

    python3 mkdosimg.py fd.img DOS.IMG MYFILE.TXT

## 方法二：用別的 DOS 開機片 / 2. With another DOS floppy

把映像檔改名為 `DOS.IMG`。條件：Rename the image to `DOS.IMG`.  It must:

- 是 1.44 MB（1,474,560 位元組）的開機片。be a bootable 1.44 MB image (1,474,560 bytes);
- 能在 8086／80186 執行，不能要求 386。run on an 8086 or 80186, not need a 386;
- 是 DOS 4 以上，才能使用資料夾磁碟機。be DOS 4 or later for the folder drives to work.

官方的 FreeDOS 軟碟版（Floppy Edition，<https://www.freedos.org/download/>）也有給 8086 用的，但**還沒有測過**。
它是安裝磁片，開機後會進安裝程式，不是直接到 `A:\>`。
The official FreeDOS Floppy Edition at the address above also targets the 8086 but is **untested** here.  It is an
installer, so it starts the install program rather than `A:\>`.

`CONFIG.SYS` 建議設定 / suggested settings：

    LASTDRIVE=E
    FILES=20
    BUFFERS=10

`LASTDRIVE` 要包含 `EPOCDOS.CFG` 用到的最後一個磁碟代號。`LASTDRIVE` must reach the last letter used in `EPOCDOS.CFG`.

## 確認 / Checking

找不到 `DOS.IMG` 時，EPOCDOS 會顯示「EPOCDOS: DOS.IMG not found」後結束。DOS 會把資料寫回 `DOS.IMG`，請另外留一份備份。
Without the file EPOCDOS says "EPOCDOS: DOS.IMG not found" and quits.  DOS writes to `DOS.IMG`, so keep a copy.
