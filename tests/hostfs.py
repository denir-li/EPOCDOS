#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent
"""資料夾磁碟機：在 FreeDOS 裡做一串檔案操作，再從主機端檢查結果。
Folder drives: run file operations inside FreeDOS, then check the result from the host side."""
import os, shutil, subprocess, sys, tempfile
# b：文字轉 Big5 位元組。主機端的檔名就是 Big5 位元組，和 EPOC（單位元組系統）上相同。
# b encodes to Big5.  File names on the host are raw Big5 bytes, as they are on EPOC, a single-byte system.
b = lambda s: s.encode('cp950')
d = tempfile.mkdtemp().encode()
env = {**os.environ, 'MTOOLS_SKIP_CHECK': '1'}
for p in (b'T/A/B', b'T/C', b'BIN'): os.makedirs(os.path.join(d, p))
# 準備內容：多層目錄、長檔名，給 DELTREE 刪除用。/ Something to delete with DELTREE: nested folders and long names.
for i in range(12):
    for p in ('T/A/long name number %d.txt', 'T/A/B/X%d', 'T/F%d'): open(os.path.join(d, (p % i).encode()), 'w').write('x')
subprocess.run(['mcopy', '-i', 'build/fd.img', '::FREEDOS/BIN/DELTREE.COM', os.fsdecode(d) + '/BIN/'], check=True, env=env)
shutil.copy('tests/BIG5.TXT', os.fsdecode(d)); open(d + b'/Welcome to Series 5mx.txt', 'w').write('x')
subprocess.run([sys.executable, 'tools/run.py', 'tests/hostfs.txt', 'out', 'C=' + os.fsdecode(d)], check=True, stdout=subprocess.DEVNULL)
# 剩下的檔案和內容都要完全符合。/ What is left must match exactly, names and contents.
got = sorted(os.path.relpath(os.path.join(r, n), d) for r, ds, fs in os.walk(d) for n in ds + fs)
want = sorted([b'BIG5.TXT', b'BIN', b'BIN/DELTREE.COM', b'TWO.TXT', b'Y.TXT', b'Welcome to Series 5mx.txt',
               b('灣台.TXT'), b('台中目錄'), b('台中目錄/台.B')])
one = open('tests/BIG5.TXT', 'rb').read()
ok = got == want and open(d + b'/TWO.TXT', 'rb').read() == one * 2 and open(d + b('/台中目錄/台.B'), 'rb').read() == b('測試') + b' \r\n'
print('folder drive:', 'ok' if ok else 'WRONG', [x.decode('cp950', 'replace') for x in got] if not ok else '')
shutil.rmtree(d)
sys.exit(not ok)
