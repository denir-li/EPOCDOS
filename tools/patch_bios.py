#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent
"""third_party/bios.asm (8086tiny, MIT) -> build/bios.asm。每個替換都必須剛好命中一次。
Moves INT 10h/16h to the host.  Every edit must match exactly once.  patch_bios.py IN OUT"""
import sys
# 逐一替換；找不到或找到兩個以上就停下來，免得換到不同版本的 BIOS 時悄悄改錯。
# Applies the edits; stops unless each text occurs exactly once, so that another BIOS version cannot be patched wrongly.
def edit(s, pairs):
    for a, b in pairs:
        assert s.count(a) == 1, (s.count(a), a[:70])
        s = s.replace(a, b)
    return s
asm, outasm = sys.argv[1:3]
s = open(asm, encoding='latin-1').read()
# 0F nn 在 8086 上不是有效指令，模擬器用它呼叫主機的 cpu_host(nn)。各項依序是：INT 10h 全部交給主機；
# INT 9 通知主機掃描碼已到 BIOS；開機前補上中斷向量；INT 16h 由主機的佇列回答，沒有鍵就原地等待；INT 1Ah
# 讀時刻由主機回答，省掉 BIOS 裡很慢的換算；關掉 8086tiny 原本輸出到終端機的部分。
# 0F nn is not a valid 8086 instruction; the emulator uses it to call cpu_host(nn).  In order: INT 10h goes to the host;
# INT 9 tells the host that the scan code reached the BIOS; vectors are completed before booting; INT 16h is answered
# from the host's queue, looping while there is no key; reading the time through INT 1Ah is answered by the host, saving
# slow arithmetic in the BIOS; the terminal output of 8086tiny is turned off.
s = edit(s, [
 ('\nint10:\n', '\nint10:\n\tdb\t0x0f, 0x10\t; host: text page services\n\tiret\n'),
 ('\nint9:\n', '\nint9:\n\tdb\t0x0f, 0x09\t; host: this scan code reached the BIOS\n\tiret\n'),
 ('\tjmp\t0:0x7c00\n', '\tdb\t0x0f, 0x19\t; host: the vectors are ready\n\tjmp\t0:0x7c00\n'),
 ('\nint16:\n', '\nint16:\n\tsti\n\tdb\t0x0f, 0x16\t; host: key queue, CF=1 = no key yet\n\tjc\tint16\n\tretf\t2\n'),
 ('\n  int1a_getsystime:\n', '\n  int1a_getsystime:\n\tdb\t0x0f, 0x1a\t; host: CX:DX = ticks since midnight, AL = 0\n\tiret\n'),
 ('\nvmem_driver_entry:\n', '\nvmem_driver_entry:\n\tret\t\t\t; no terminal output\n'),
])
open(outasm, 'w', encoding='latin-1').write(s)
