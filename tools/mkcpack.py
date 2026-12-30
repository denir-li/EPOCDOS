#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent
"""製作 C 編譯器套件 epocdos-c.zip：OpenDC（DeSmet C 的開源後續版）加上 samples/c 的批次檔與範例。
Makes the C compiler add-on epocdos-c.zip: OpenDC, the open-source successor of DeSmet C, with the batch files and
samples in samples/c.

    python3 tools/mkcpack.py [epocdos-c.zip]
"""
import hashlib, io, os, sys, tarfile, urllib.request, zipfile

TOP = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CACHE = os.path.join(TOP, 'third_party', 'download')
# 固定在某個 commit，並核對 SHA-256 / pinned to one commit and checked
URL = 'https://raw.githubusercontent.com/the-grue/OpenDC/e0ce380c1182310d5c36908a87bd903760c27411/bin/distros/'
BIN = ('odc88.0.8.bin.tar.bz2', '9bea38d1d49228164b1d12dedb8726587e0d9586c568c565b85537a3a51813e5')
SRC = ('odc88.0.8.src.tar.bz2', '25aecd1b61901dcd45f34b166fa361acc607b187525b9ce787c3594e3c4463a7')
# 只放編譯小模式程式需要的檔案；完整內容在 OpenDC / only what small-model programs need; the rest is in OpenDC
TOOLS = ['C88.EXE', 'GEN.EXE', 'ASM88.EXE', 'BIND.EXE', 'D88.EXE', 'LIB88.EXE', 'CSTDIO.S']
ROOT = 'epocdos-c/'
STAMP = (2026, 12, 30, 0, 0, 0)                 # 固定日期，每次結果相同 / fixed, so results repeat


def fetch(name, sha):                           # 下載一次，之後用快取 / downloads once, then uses the cache
    path = os.path.join(CACHE, name)
    if not os.path.exists(path):
        os.makedirs(CACHE, exist_ok=True)
        print('下載 / fetching', name)
        data = urllib.request.urlopen(URL + name).read()
    else:
        data = open(path, 'rb').read()
    if hashlib.sha256(data).hexdigest() != sha:
        raise SystemExit('SHA-256 不符 / mismatch: ' + name)
    open(path, 'wb').write(data)
    return data


def read(*p):
    return open(os.path.join(TOP, *p), 'rb').read()


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else 'epocdos-c.zip'
    binary, source = fetch(*BIN), fetch(*SRC)
    files = {'source/' + SRC[0]: source}        # GPL：原始碼要一起給 / the GPL asks for the source as well
    with tarfile.open(fileobj=io.BytesIO(binary)) as t:
        for m in t.getmembers():
            n = m.name.split('/')[-1]
            if m.isfile() and (n in TOOLS or n.endswith('.H')):
                files['Dos/C/ODC/' + n] = t.extractfile(m).read()
    with tarfile.open(fileobj=io.BytesIO(source)) as t:
        for m in t.getmembers():
            if m.name.endswith('SEE/GPL.TXT'): files['LICENSES/GPL-2.0.txt'] = t.extractfile(m).read()
            if m.name.endswith('LIB_31/LGPL.TXT'): files['LICENSES/LGPL-2.1.txt'] = t.extractfile(m).read()
    for n in os.listdir(os.path.join(TOP, 'samples', 'c')):
        files['Dos/C/' + n] = read('samples', 'c', n)
    for n in ('Apache-2.0', 'BSD-2-Clause-Patent'):
        files['LICENSES/%s.txt' % n] = read('LICENSES', n + '.txt')
    # 說明文件的連結改成套件裡的檔名 / links in the guides become the names used in the package
    files['README.md'] = read('docs', 'c.md').replace(b'(c.zh-TW.md)', b'(README.zh-TW.md)')
    files['README.zh-TW.md'] = read('docs', 'c.zh-TW.md').replace(b'(c.md)', b'(README.md)')
    for n in TOOLS:
        assert 'Dos/C/ODC/' + n in files, n
    with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED) as z:
        for n in sorted(files):
            i = zipfile.ZipInfo(ROOT + n, STAMP); i.compress_type = zipfile.ZIP_DEFLATED; i.external_attr = 0o644 << 16
            z.writestr(i, files[n])
    print('完成 / wrote', out, len(files))


main()
