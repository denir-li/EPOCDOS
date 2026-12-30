#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent
"""SingleStepTests 的 JSON -> tests/ssttest.c 讀的二進位 / JSON -> binary for ssttest.c
sst2bin.py METADATA OUT PER_FILE FILE.json.gz..."""
import sys, gzip, struct, os
try: from orjson import loads
except ImportError: from json import loads
# metadata.json 說明每個 opcode 的狀態，以及哪些旗標是未定義而不該比對的。
# metadata.json gives the status of each opcode and which flags are undefined and must not be compared.
meta = loads(open(sys.argv[1], 'rb').read())['opcodes']; n = int(sys.argv[3])
R = 'ax cx dx bx sp bp si di es cs ss ds ip flags'.split()
# 每筆：名稱、旗標遮罩、指令長度、前後記憶體筆數、前後暫存器，然後是 (位址, 值)。最後狀態只列有變的暫存器，
# 所以用初始值補滿。
# Per record: name, flag mask, instruction length, counts, registers before and after, then (address, value) pairs.
# The final state lists only registers that changed, so it is completed from the initial one.
with open(sys.argv[2], 'wb') as o:
    for f in sys.argv[4:]:
        name = os.path.basename(f)[:-8]; op, _, reg = name.partition('.')
        m = meta.get(op, {}); m = m.get('reg', {}).get(reg, m) if reg else m
        if m.get('status') == 'undefined': continue
        mask = m.get('flags-mask', 0xFFFF)
        for t in loads(gzip.open(f).read())[:n]:
            a, b = t['initial'], t['final']; fr = {**a['regs'], **b['regs']}
            o.write(struct.pack('<8sHHHH', name.encode(), mask, len(t['bytes']), len(a['ram']), len(b['ram'])))
            o.write(struct.pack('<14H14H', *(a['regs'][k] for k in R), *(fr[k] for k in R)))
            for x in (a['ram'], b['ram']):
                for ad, v in x: o.write(struct.pack('<IB', ad, v))
