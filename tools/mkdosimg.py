#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent
"""製作 EPOCDOS 的開機磁片 DOS.IMG / makes DOS.IMG, the boot floppy for EPOCDOS

    python3 mkdosimg.py                      下載來源，輸出 DOS.IMG / download the source, write DOS.IMG
    python3 mkdosimg.py fd.img               用已經下載的檔案 / use a copy already downloaded
    python3 mkdosimg.py fd.img OUT FILE...   指定輸出，並加入檔案 / name the output and add files

只需要 Python 3。來源是 8086tiny 附的 FreeDOS 磁片：拿掉其中的商業遊戲 ALLEYCAT.EXE，換上適合 PDA 的設定檔。
Needs only Python 3.  The source is the FreeDOS floppy of 8086tiny; the commercial game ALLEYCAT.EXE on it is
removed and the start-up files are replaced with ones that suit a PDA."""
import hashlib, os, struct, sys, urllib.request

# 固定在某個 commit，內容不會變；SHA 用來確認下載正確。
# Pinned to one commit so that the content cannot change; SHA verifies the download.
URL = 'https://raw.githubusercontent.com/adriancable/8086tiny/c79ca2a34d96931d55ef724c815b289d0767ae3a/fd.img'
SHA = '1c188efcde11ecbd384e5fe7f4be6584eeeec21316a579f9b75934ea8f8ff80c'
REMOVE = ['ALLEYCAT.EXE', 'APPINFO.TGZ']
FILES = {
    'CONFIG.SYS': 'LASTDRIVE=E\r\nFILES=20\r\nBUFFERS=10\r\nSHELL=A:\\COMMAND.COM A:\\ /E:512 /P=A:\\AUTOEXEC.BAT\r\n',
    'AUTOEXEC.BAT': '@ECHO OFF\r\nPATH=A:\\FREEDOS\\BIN\r\nPROMPT $P$G\r\n',
}
STAMP = struct.pack('<HH', 0, (2026-1980) << 9 | 12 << 5 | 25)      # 固定日期，每次結果相同 / fixed, so results repeat


class Floppy:                                   # 只處理 1.44 MB FAT12 的根目錄 / the root directory of a 1.44 MB FAT12 disk
    FAT, ROOT, DATA, NCLUS = 512, 19*512, 33*512, 2849

    def __init__(self, data):
        self.d = bytearray(data)
        if len(data) != 1474560 or struct.unpack_from('<HBHBH', data, 11) != (512, 1, 1, 2, 224):
            raise SystemExit('不是 1.44 MB 的 FAT12 磁片 / not a 1.44 MB FAT12 floppy')

    # 讀或寫一個 12 位元的 FAT 項目；兩個項目共用 3 個位元組。/ Reads or writes a 12-bit FAT entry; two share 3 bytes.
    def fat(self, n, v=None):
        o = self.FAT + n*3//2; w = self.d[o] | self.d[o+1] << 8
        if v is None: return w >> 4 if n & 1 else w & 0xFFF
        w = (w & 0x000F | v << 4) if n & 1 else (w & 0xF000 | v)
        for c in (0, 9*512): self.d[o+c:o+c+2] = bytes([w & 255, w >> 8])       # 兩份 FAT / both copies

    @staticmethod
    def name83(name):
        a, _, b = name.upper().partition('.')
        if not a or len(a) > 8 or len(b) > 3: raise SystemExit('檔名要 8.3 / not an 8.3 name: ' + name)
        return (a.ljust(8) + b.ljust(3)).encode('ascii')

    # 找 11 字元名稱的目錄項目，略過磁碟標籤，回傳位移或 None。
    # Offset of the directory entry with this 11-character name, volume labels aside, or None.
    def find(self, key):
        for o in range(self.ROOT, self.DATA, 32):
            if self.d[o] and self.d[o:o+11] == key and not self.d[o+11] & 8: return o

    # 沿著 FAT 鏈逐一釋放叢集，再把目錄項目標成已刪除。/ Frees the cluster chain, then marks the entry deleted.
    def delete(self, name):
        o = self.find(self.name83(name))
        if o is None: return
        n = struct.unpack_from('<H', self.d, o+26)[0]
        while 2 <= n < 0xFF0: n, k = self.fat(n), n; self.fat(k, 0)
        self.d[o:o+32] = b'\xE5' + bytes(31)

    # 取代同名檔案：找空叢集寫入、串好 FAT、填目錄項目。/ Replaces the file: writes free clusters, links them, fills the entry.
    def add(self, name, data):
        self.delete(name); key = self.name83(name)
        free = [n for n in range(2, self.NCLUS) if not self.fat(n)][:(len(data)+511)//512]
        o = next((o for o in range(self.ROOT, self.DATA, 32) if self.d[o] in (0, 0xE5)), None)
        if o is None or len(free)*512 < len(data): raise SystemExit('磁片滿了 / the floppy is full')
        for i, n in enumerate(free):
            self.d[self.pos(n):self.pos(n)+512] = data[i*512:i*512+512].ljust(512, b'\0')
            self.fat(n, free[i+1] if i+1 < len(free) else 0xFFF)
        self.d[o:o+32] = key + b'\x20' + bytes(10) + STAMP + struct.pack('<HL', free[0] if free else 0, len(data))

    # 叢集 n 在映像裡的位移。/ Offset of cluster n in the image.
    def pos(self, n): return self.DATA + (n-2)*512

    def wipe(self):                             # 空白的地方清成 0，不留刪掉的內容 / leave nothing of deleted files
        for n in range(2, self.NCLUS):
            if not self.fat(n): self.d[self.pos(n):self.pos(n)+512] = bytes(512)


def main():
    src = sys.argv[1] if len(sys.argv) > 1 else None
    out = sys.argv[2] if len(sys.argv) > 2 else 'DOS.IMG'
    if src: data = open(src, 'rb').read()
    else:
        print('下載 / downloading', URL)
        with urllib.request.urlopen(URL) as r: data = r.read()
    if hashlib.sha256(data).hexdigest() != SHA:
        raise SystemExit('SHA-256 不符，檔案不對或沒下載完整 / SHA-256 mismatch: wrong or incomplete file')
    if src and os.path.exists(out) and os.path.samefile(src, out):
        raise SystemExit('輸出不能蓋掉來源 / the output would overwrite the source')
    f = Floppy(data)
    for n in REMOVE: f.delete(n)
    f.wipe()
    for n, t in FILES.items(): f.add(n, t.encode('ascii'))
    for p in sys.argv[3:]: f.add(os.path.basename(p), open(p, 'rb').read())
    with open(out, 'wb') as o: o.write(f.d)
    print('完成 / wrote', out)


if __name__ == '__main__':
    sys.stdout.reconfigure(errors='replace')     # 舊的 Windows 主控台 / old Windows consoles
    main()
