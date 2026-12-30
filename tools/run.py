#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent
"""UTF-8 腳本 -> Big5，執行，PGM -> PNG / convert the script, run, make PNGs.  run.py SCRIPT [OUTDIR [C=/dir ...]]"""
import sys, subprocess, shutil, glob, os
from PIL import Image
s = sys.argv[1]; out = sys.argv[2] if len(sys.argv) > 2 else 'out'; os.makedirs(out, exist_ok=True)
b = 'build/script.b5'; open(b, 'wb').write(open(s, encoding='utf-8').read().encode('cp950'))
shutil.copy('build/fd.img', 'build/run.img')          # 每次都從乾淨的映像開始 / fresh floppy
r = subprocess.run(['build/epocdos', 'build/bios', 'build/run.img', 'build/font9.bin', b, out] + sys.argv[3:], capture_output=True)
print(r.stdout.decode('cp950', 'replace') + r.stderr.decode())
for p in glob.glob(out + '/*.pgm'):
    Image.open(p).save(p[:-3] + 'png'); os.remove(p)
sys.exit(r.returncode)
