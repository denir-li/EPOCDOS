<!-- SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent -->
# EPOCDOS: DOS on EPOC32

**English** | [正體中文](README.zh-TW.md)

An open-source DOS emulator for the Psion Series 5 and 5mx and the Oregon Scientific Osaris.  It boots FreeDOS and
handles Traditional Chinese display and input.

![Series 5mx: Big5 text, line drawing, and word suggestions after typing 台灣 in Bopomofo](docs/5mx-text.png)

**Status:** tested in MAME with real ROMs, not yet on real hardware.

Our own 8086/80186 core boots FreeDOS.  Chinese is displayed ([DTRE](https://github.com/denir-li/DTRE)) and typed
([DIME](https://github.com/denir-li/DIME)) on the **host** side, so nothing has to be resident inside DOS.  `frontends/epoc` is the EPOC program, `frontends/linux` a test frontend for development.

    cpu86.c ─ B800 text page ─ diff ─ line-drawing detection ─ screen (EPOC: DTRE)
       └─ INT 16h ← queue ← Big5 (EPOC: DIME)

## Screenshots

All were taken in MAME running real ROMs, on a Series 5mx except in the last section.

### Typing Chinese in FreeDOS EDIT

The bottom row belongs to the input method: 台灣地圖 ("map of Taiwan") has just been entered, and words that may follow are
offered.

![Typing 台灣地圖 in EDIT with Bopomofo](docs/5mx-edit.png)

A PDA has no Alt or F1–F10 keys: press Menu, then a letter or digit.  Here Menu, F has opened the File menu:

![The File menu of EDIT](docs/5mx-menu.png)

### Chinese and line drawing together

The characters DOS programs draw boxes with share their codes with Big5.  Above, detection is off and the frame turns into
Chinese characters; below, with the default automatic detection, both the frame and the text are right.

![Line-drawing detection: off above, automatic below](docs/5mx-box.png)

### An EPOC folder as drive C:

Chinese names appear as they are, and long names as aliases (the last two files).

![DIR on a folder drive](docs/5mx-folder.png)

### CGA graphics

The supplied `CGATEST.COM`; from top to bottom, 320×200, 640×200 and 40-column text:

![CGATEST: 320×200, 640×200 and 40 columns](docs/5mx-cga.png)

### Writing, compiling and running C on the PDA

With the open-source C compiler OpenDC added, `TRY HELLO` opens EDIT, then compiles and runs the program when you leave.
First, change a string with Bopomofo input:

![Editing HELLO.C in EDIT, with 台灣 typed in Bopomofo](docs/5mx-c-edit.png)

Save and leave, and a few seconds later:

![HELLO.C compiled and run](docs/5mx-c-run.png)

Programs you compile can draw in CGA as well.  This is the sample `CGA.C`:

![Circles drawn by the sample CGA.C](docs/5mx-c-cga.png)

[docs/c.md](docs/c.md) tells how to install and use it.

### Other machines

Series 5 (ER3):

![Series 5](docs/series5.png)

The Osaris (ER4) has a 320×200 screen, which shows part of the page and follows the cursor:

![Osaris](docs/osaris.png)

## Installing and keys

Put `EPOCDOS.EXE`, `EPOCDOS.BIO`, `EPOCDOS.FNT` and `DOS.IMG` (a 1.44 MB boot floppy) in one folder, for example `\Dos\`
on the CF card.  You make `DOS.IMG` yourself; see [docs/dos-img.md](docs/dos-img.md).

- Chinese display needs `DTRE.CP`, `DTRE09.GDR` and `DTRE07.GDR` in the same folder; the fonts may also be in `\Dtre\`.
- Chinese input needs DIME's `PHRASE.DTB`, `ASSOC.DTB` and `CP950.DTB`, there or in `\System\Fep\`.  `DIME.CFG` is
  honoured.

Without either set EPOCDOS still runs, only without that feature.  [Building](#building) tells how to make them.

| Key | Action |
|---|---|
| Ctrl+Space | Chinese input on and off |
| Menu, then a–z | Alt+letter |
| Menu, then 1–9, 0 | F1–F10 |
| Menu twice | F10 |
| Menu, then Tab | Line-drawing detection: auto → all single-byte → off |
| Menu, then Enter | Invert graphics |
| Menu, then Esc | Quit |
| Fn+arrows | PgUp, PgDn, Home, End |
| Shift+Del | Delete |

On screens smaller than 640×240 the view follows the cursor.

### Folder drives

EPOC folders appear as DOS drives with no driver loaded in DOS.  This needs DOS 4 or later and drive letters up to
`LASTDRIVE`.  By default C: is the folder `C` beside the program, created if missing.  To change that, put
`EPOCDOS.CFG` beside the program, one drive per line, up to four:

    # a comment
    C=C                 relative to the program
    D=\                 the disk the program is on
    E=C:\Documents      a full EPOC path

(Leave the descriptions on the right out of the file.)

- Long names show as aliases such as `WELC~NBT.TXT`.  An alias does not change when other files come or go, and names on
  the EPOC side are never altered.
- Chinese file names are in Big5.  COMMAND.COM upper-cases some trail bytes, so the prompt may show a different character
  in a path (台 → 出); this does no harm.
- Characters whose trail byte is 5Ch (功, 許, 蓋 and others) cannot be used in file names.
- Chinese file names look garbled on a PC, as EPOC stores names in a Western encoding.
- All searches in progress share 1,200 directory entries; a folder with more is not listed completely.

### Graphics

CGA is supported: 320×200 in four colours (modes 4 and 5), 640×200 in two (mode 6), 40- and 80-column text, and page
flipping.  The four colours are ranked by brightness into four greys.

- Machines 640 pixels wide double the width of 320-dot modes.  Machines 320 wide show those as they are and merge pairs
  of dots in the 640-dot mode.
- On screens up to 200 pixels high the status row is hidden in graphics modes.
- Chinese is not shown in graphics modes.
- Programs that hook the keyboard interrupt (INT 9) get make and break codes, with Fn as Alt.
- `CGATEST.COM` is a test program that steps through the modes, one per key.

## Building

### For EPOC

You need the ER5 C++ SDK with a Linux gcc, and two sister projects:
[DTRE](https://github.com/denir-li/DTRE) for display and [DIME](https://github.com/denir-li/DIME) for input.

    . /path/to/er5sdk/start_epoc_sdk.sh
    git clone https://github.com/denir-li/DTRE ../DTRE
    git clone https://github.com/denir-li/DIME ../DIME
    DTRE=../DTRE DIME=../DIME frontends/epoc/build.sh
    make            # EPOCDOS.BIO = build/bios, EPOCDOS.FNT = build/EPOCDOS.FNT, DOS.IMG = build/fd.img

The data files for Chinese display and input come from the same two projects:

    (cd ../DIME && make sources && make tables codepages)     # build/tables/PHRASE.DTB, ASSOC.DTB, build/cp/CP950.DTB
    (cd ../DTRE && python3 tools/dfont/mkcp.py big5 -o DTRE.CP)

`DTRE09.GDR` and `DTRE07.GDR` are made with DTRE's `tools/mkfonts.py`; see its
[font tools guide](https://github.com/denir-li/DTRE/blob/HEAD/tools/dfont/README.md).
Last tested with DTRE `6a4dd96` and DIME `16b080b`.

### On Linux

You need gcc, nasm, curl and python3 with fonttools and Pillow; the tests also need mtools.  The first `make` downloads
the FreeDOS floppy and two fonts to `third_party/download/` and checks their SHA-256.  They are not kept in the repo.

    make            # build
    make test       # misdetection tests and demo scripts, screenshots in out/
    make cputest SST=…/8088/v2   # the core against tests recorded on a real 8088
    make armtest    # the assembly core against the C core and the chip tests (needs qemu-arm)
    make cachesim   # estimated cost on real hardware, with a cache model

## Tested (MAME, real ROMs, 2026-12-30)

"—" means not tested.

| | Series 5 (ER3) | Osaris (ER4) | 5mx (ER5) |
|---|---|---|---|
| Boot to `A:\>` | ✓ | ✓ | ✓ |
| `BENCH.COM` (count=200), total ticks, C core → assembly | 2628 → 1286 | 2455 → 1191 | 1215 → 564 |
| `TYPE` a Big5 file | ✓ | ✓ | ✓ |
| Bopomofo input with DIME | ✓ | ✓ | ✓ |
| FreeDOS EDIT: opening a Chinese file | ✓ | ✓ | ✓ |
| FreeDOS EDIT: Alt menus, inserting Chinese | — | — | ✓ |
| File written, then checked in the image | — | — | ✓ |
| Folder drive: DIR, COPY, MD, TYPE | ✓ | ✓ | ✓ |
| Folder drive: Chinese names | ✓ | ✓ | ✓ |
| Folder drive: saving from EDIT, 3 drives at once | — | — | ✓ |
| Compiling and running C programs with OpenDC | — | — | ✓ |
| Four CGA modes (CGATEST) | ✓ | ✓ | ✓ |
| A CGA game that hooks INT 9, arrow keys | ✓ | ✓ | ✓ |
| Quit with Menu, Esc | — | ✓ | ✓ |

The Revo and the 618C have not been tried, and nothing has been tested on real hardware.  MAME models neither the cache
nor memory waits, so real machines may be slower.

`BENCH.COM` runs fixed work (prime sieve, sort, text processing) and prints the time of each in 1/18.2 s ticks; the copy
supplied has count=100.  The fourth item, `dos`, calls DOS over and over and covers far more code, to show the effect of
the cache; the first three fit in 8 KB.  The MIPS on the status row depends on what is running and does not serve to compare
versions; it is also inaccurate when idle.

## Files

| File | Contents |
|---|---|
| `src/cpu86.c` | The 8086/80186 core.  C89, all state in `Cpu` |
| `src/cpu86arm.c` | ARMv3 assembly for the common opcodes, generated by `tools/mkarm.py`; the rest fall back to `cpu86.c`.  Define `CPU86_C` to leave it out |
| `src/textpage.c` | Double-byte pairing, CP437 line-drawing detection, redrawing by difference |
| `src/video.c` | INT 10h, CGA graphics, 40-column text |
| `src/hostcon.c` | INT 9, INT 16h, INT 21h AX=6300h, I/O ports, whole-character backspace |
| `src/hostfs.c` | Folder drives (INT 2Fh AH=11h) |
| `frontends/epoc/EpocDos.cpp` | EPOC frontend: window, keys, DTRE, DIME, floppy |
| `frontends/linux/main_linux.c` | Test frontend: scripts, screenshots, disk, clock |
| `frontends/linux/render.c` | Text drawing for the test frontend |
| `frontends/linux/hostfs_linux.c` | File access for the test frontend |
| `tools/mkarm.py` | Generates the assembly core |
| `tools/patch_bios.py` | Patches the 8086tiny BIOS so that the host handles INT 10h and 16h |
| `tools/mkdosimg.py` | Makes `DOS.IMG`; needs only Python |
| `tools/mkcpack.py`, `samples/c/` | Makes the C compiler package; batch files and samples |
| `tools/mkfont9.py` | Builds the 8×9 and 16×9 fonts and the 8×8 font for graphics |
| `tools/fetch.sh` | Downloads the floppy and fonts |
| `tools/run.py` | Runs a test script and converts the screenshots to PNG |
| `tools/cachesim/` | ARM7 cycle and cache model |
| `tools/sst2bin.py`, `tests/ssttest.c` | Converter and runner for the chip tests |
| `tests/armtest.c` | Compares the assembly core with the C core |
| `tests/*.txt` | Test scripts |

Everything in `src/` except `cpu86arm.c` is C89 with no platform calls.

## Measurements

| Item | Result |
|---|---|
| Boot to `A:\>` | 6.1 million 8086 instructions, F8 wait included |
| Real 8088 chip tests, C core | 2,734,566 passed, 0 failed; 42,434 more concern behaviour left out by design |
| V20 chip tests (80186 instructions only), C core | 144,658 passed, 0 failed; 21,342 more concern behaviour left out by design or found only on the V20 |
| Chip tests, assembly core | 292,855 (8088) and 144,658 (V20) passed, 0 failed |
| Assembly core against C core (`tests/armtest.c`) | 500,000 random programs; registers, flags, memory and counts all agree |
| Overlapping REP MOVS (`tests/movstest.c`) | 200,000 random cases, none wrong |
| Instructions that fall back to C | About 1–6% in boot, DIR and EDIT, measured before DIV, INT and IRET were added |
| Size of the core | About 25 KB of C and 44 KB of assembly; each opcode has a 128-byte slot and many are mostly empty |
| Cache model (12/20 cycles per miss): busy phases of DIR, EDIT, MEM, COPY | 57/68 → 51/60 ARM cycles per 8086 instruction; small loops take about 29–35 and are not affected.  An **estimate**, not checked on hardware |
| `tp_classify`, one page | About 110,000 ARM instructions |
| Lost to line-drawing detection: DOSCJK docs and source, 26,181 characters | 0 |
| Lost to line-drawing detection: pages of random common hanzi, 2 million | 886 (0.04%) |
| Redrawing graphics (a CGA game on the 5mx) | About 3–9% of the time |
| ASan/UBSan | No memory or alignment errors in the core tests and demo scripts |

## Known limits

- Boxes less than 3 cells wide inside (`┌─┐`, `│OK│`) are still taken for Chinese; Menu, Tab changes the detection.
- 3,632 less common hanzi are in neither the 9×9 nor the 7×7 font and show as hollow boxes.
- Core: a word at offset FFFFh does not wrap to the start of the segment, addresses do not wrap at 1 MB, there is no 8087,
  shift counts are masked to 5 bits as on the 80186, and 0Fh is the host call.
- The timer is checked every 20,000 instructions, about 50 times a second at 1 MIPS.
- No EGA, VGA, speaker, joystick or hard disk image.
- CGA: no special modes made by reprogramming the CRTC, such as 160×100 in 16 colours, and no colour changes per line.  The
  darkest colour is hard to see on black.
- Whole-character backspace goes by what is on screen and may delete too much in programs that handle double-byte
  characters themselves.  For now only the test frontend can turn it off, with `smartbs 0`.

## License

Copyright (c) 2026 Denir Li

Apache-2.0 OR BSD-2-Clause-Patent, see [LICENSE](LICENSE); third-party material is listed in [NOTICE](NOTICE).
When you distribute binaries, include `NOTICE` and the licence texts it names.
FreeDOS in `DOS.IMG` is mostly GPL: whoever distributes the image must also offer the matching source, so it is not
included here.  To contribute, see [CONTRIBUTING.md](CONTRIBUTING.md) (DCO).

### AI-Assisted Development Notice

Portions of the code and documentation in this project were generated or assisted by AI tools (Vibe Coding), and
subsequently reviewed, integrated, and modified by the author.
