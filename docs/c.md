<!-- SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent -->
# Writing C in EPOCDOS

**English** | [正體中文](c.zh-TW.md)

Write a program in FreeDOS EDIT and compile it to a DOS EXE with OpenDC, all on the PDA.
[OpenDC](https://github.com/the-grue/OpenDC) 0.8 is the open-source successor of DeSmet C.

## Installing

Install EPOCDOS first.  Then copy `Dos` from the package `epocdos-c.zip` to the CF card, merging with the `Dos` already
there; it takes about 300 KB.  `source` and `LICENSES` need not go on the card.

Without the package, run `python3 tools/mkcpack.py` in the EPOCDOS source tree to make one.

## Using it

Type `C:` to go to drive C:, then:

| Command | Action |
|---|---|
| `TRY HELLO` | Opens `HELLO.C` in EDIT, then compiles and runs it when you leave |
| `CC HELLO` | Compiles `HELLO.C` to `HELLO.EXE` |
| `HELLO` | Runs it |

Leave out the `.C`.  For a new program just use a new name, such as `TRY TEST`.
In EDIT, Menu, F, S saves, Menu, F, X leaves, and Ctrl+Space turns Chinese input on and off.

The samples:

- `HELLO.C` prints Chinese text.
- `GUESS.C`, a number guessing game, shows keyboard input and random numbers.
- `CGA.C` draws circles in CGA graphics, calling the BIOS through `_doint()`.

## Things to watch

- **Chinese characters whose second byte is 5Ch** (功, 許, 蓋 and others) need an extra backslash after them in strings, as
  in `"成功\\！"`; the compiler takes that byte for a backslash.
- Declare variables at the start of a block.  The compiler dates from the 1980s, so write C89.
- Function prototypes, `long`, floating point, `printf` and file access have been tried and work.  Floating point is done
  in software and needs no 8087.
- `CC.BAT` does not support `#asm`.  To call the BIOS or DOS use `_doint()` with `_rax`, `_rbx`, `_rcx` and `_rdx`, as
  `CGA.C` does.
- `CC` expects the compiler in `C:\ODC`.

Errors come with the line number, and `$$` marks the place.  `ODC` also holds the debugger `D88`, the assembler `ASM88` and
the librarian `LIB88`, which have not been tried in EPOCDOS.

## Speed

On a Series 5mx emulated by MAME, measured with the closely related DeSmet C 3.1b:

| Program | Compile | Link |
|---|---|---|
| Prime sieve, 19 lines | 2.5 s | 2.2 s |
| Tic-tac-toe, 527 lines | 2.6 s | 2.4 s |

Real hardware has not been tested and may be slower.

## License

- OpenDC: GPL-2.0-or-later; its run-time library comes with the text of the LGPL-2.1.  The unmodified source is in `source`
  in the package.
- The batch files, samples and this guide: Apache-2.0 OR BSD-2-Clause-Patent, Copyright (c) 2026 Denir Li.
