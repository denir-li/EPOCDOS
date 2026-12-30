#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent
"""8x9 半形（CP437）＋16x9 全形（Big5）字型。框線由程式畫，才能跨格相連。
8x9 CP437 cells + 16x9 Big5 cells.  Line drawing is generated so that cells join."""
import os, sys, unicodedata
from fontTools.ttLib import TTFont
from PIL import Image, ImageDraw, ImageFont
f9, f7, out = sys.argv[1:4]
# 字型依優先順序：(有哪些字, 字型, 垂直位移)。先用 9x9，缺字再用 7x7。
# The fonts in order of preference: (characters present, font, vertical shift).  9x9 first, 7x7 for what it lacks.
F = [(set(TTFont(f9).getBestCmap()), ImageFont.truetype(f9, 10), 1), (set(TTFont(f7).getBestCmap()), ImageFont.truetype(f7, 8), 0)]
# 線條的重數。/ Number of strokes for each line style.
W = {'LIGHT': 1, 'SINGLE': 1, 'HEAVY': 1, 'DOUBLE': 2}
def lines(ch, w, H=9):
    """依 Unicode 名稱畫框線 / draw a box character from its Unicode name"""
    n = unicodedata.name(ch, '')
    if not n.startswith('BOX DRAWINGS') or 'ARC' in n or 'DIAGONAL' in n: return None
    a = dict(UP=0, DOWN=0, LEFT=0, RIGHT=0); st = 1; pend = []
    t = n.replace('BOX DRAWINGS ', '').replace('VERTICAL', 'UP DOWN').replace('HORIZONTAL', 'LEFT RIGHT').split()
    # 兩種寫法 / two orders: "LIGHT DOWN AND RIGHT", "DOWN SINGLE AND RIGHT DOUBLE"
    if t[0] in W:
        for x in t:
            if x in W: st = W[x]
            elif x in a: a[x] = st
    else:
        for x in t:
            if x in a: pend.append(x)
            elif x in W:
                for p in pend: a[p] = W[x]
                pend = []
    im = [[0]*w for _ in range(H)]; cx, cy = w//2 - 1, H//2
    v = max(a['UP'], a['DOWN']); h = max(a['LEFT'], a['RIGHT'])
    vx = [cx-1, cx+1] if v == 2 else [cx]; hy = [cy-1, cy+1] if h == 2 else [cy]
    for x in vx:
        for y in range(H):
            if (a['UP'] and y <= hy[-1 if not a['DOWN'] else 0]) or (a['DOWN'] and y >= hy[0]) or (a['UP'] and a['DOWN']): im[y][x] = 1
    for y in hy:
        for x in range(w):
            if (a['LEFT'] and x <= vx[-1]) or (a['RIGHT'] and x >= vx[0]): im[y][x] = 1
    return im
# 色塊與網點：每個字是「(x, y) 要不要上色」的函式。/ Blocks and shades, each as a function telling whether (x, y) is set.
def block(ch, w, H=9):
    o = ord(ch)
    f = {0x2588: lambda x, y: 1, 0x2584: lambda x, y: y > 4, 0x2580: lambda x, y: y <= 4, 0x258C: lambda x, y: x < w//2,
         0x2590: lambda x, y: x >= w//2, 0x2591: lambda x, y: (x+2*y) % 4 == 0, 0x2592: lambda x, y: (x+y) % 2 == 0,
         0x2593: lambda x, y: (x+2*y) % 4 != 0}.get(o)
    return f and [[int(f(x, y)) for x in range(w)] for y in range(H)]
clipped = 0
# 回傳 (字形, 來源)：線條和色塊用畫的，其他從字型取，水平置中。
# Returns (glyph, source): lines and blocks are generated, the rest taken from the fonts and centred.
def glyph(ch, w):
    global clipped
    g = lines(ch, w) or block(ch, w)
    if g: return g, 'gen'
    for k, (cm, ft, dy) in enumerate(F):
        if ord(ch) not in cm: continue
        im = Image.new('L', (24, 24)); ImageDraw.Draw(im).text((4, 4 - dy + k), ch, 255, font=ft)
        px = im.load(); bb = im.getbbox()
        adv = ft.getlength(ch); x0 = 4 - int((w - adv) // 2)
        if bb and w == 8: x0 = max(min(x0, bb[0]), bb[2]-8)
        if bb and (bb[1] < 4 or bb[3] > 13): clipped += 1
        return [[int(px[x0+x, 4+y] > 127) for x in range(w)] for y in range(9)], '97'[k]
    return None, None
# 缺字時的空心方框。/ The hollow box shown for a missing character.
HOLLOW = [[int(2 < x < 13 and (y in (0, 8) or x in (3, 12))) for x in range(16)] for y in range(9)]
# 點陣轉位元組，最左邊的點在最高位元。/ Pixels to bytes, leftmost pixel in the top bit.
def pack(g): return bytes(sum(b << 7-i for i, b in enumerate(r[j:j+8])) for r in g for j in range(0, len(r), 8))
# CP437 的 00-1F 是圖形字，Python 的 cp437 解碼會變成控制字元，所以自己列。
# CP437 has pictures at 00-1F, which Python decodes as control characters, hence this list.
LOW = ' ☺☻♥♦♣♠•◘○◙♂♀♪♫☼►◄↕‼¶§▬↨↑↓→←∟↔▲▼'
# 輸出：檔頭、256 個半形字、所有 Big5 位置的全形字。/ Output: header, 256 narrow cells, a wide cell for every Big5 code.
buf = b'PF9\1'; st = {}
for c in range(256):
    ch = LOW[c] if c < 32 else '⌂' if c == 127 else bytes([c]).decode('cp437')
    g, src = glyph(ch, 8); buf += pack(g) if g else bytes(9)
for l in range(0xA1, 0xFF):
    for t in list(range(0x40, 0x7F)) + list(range(0xA1, 0xFF)):
        try: ch = bytes([l, t]).decode('cp950')
        except UnicodeDecodeError: ch = None
        g, src = glyph(ch, 16) if ch else (None, None)
        if ch: st[src] = st.get(src, 0) + 1
        buf += pack(g or HOLLOW)
open(out, 'wb').write(buf)
# 圖形模式用的 8x8 字型，接在 8x9 半形字後面另存 / the 8x8 font for graphics modes: 8x9 cells, then this
def small(ch):
    g = lines(ch, 8, 8) or block(ch, 8, 8)
    if g: return g
    for cm, ft, _ in reversed(F):
        if ord(ch) not in cm: continue
        im = Image.new('L', (24, 24)); ImageDraw.Draw(im).text((4, 4), ch, 255, font=ft); px = im.load(); bb = im.getbbox()
        y0 = max(4, bb[3]-8) if bb else 4
        x0 = max(min(4 - int((8 - ft.getlength(ch)) // 2), bb[0]), bb[2]-8) if bb else 4
        return [[int(px[x0+x, y0+y] > 127) for x in range(8)] for y in range(8)]
    return [[0]*8 for _ in range(8)]
f8 = b''.join(pack(small(LOW[c] if c < 32 else '⌂' if c == 127 else bytes([c]).decode('cp437'))) for c in range(256))
open(os.path.join(os.path.dirname(out) or '.', 'EPOCDOS.FNT'), 'wb').write(buf[4:4+2304] + f8)
print('Big5 glyphs by source:', st, '(None = hollow box)  clipped:', clipped, ' bytes:', len(buf))
