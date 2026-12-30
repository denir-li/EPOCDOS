/* SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent */
/* 把一格畫到 640x240、16 灰階的畫面；接上 DTRE 時只換掉這個檔案。
   Draws one cell on a 640x240 16-grey frame buffer.  DTRE replaces this file. */
#include "render.h"
/* font9.bin 的格式：4 位元組檔頭、256 個 8x9 半形字、再來是 Big5 順序的 16x9 全形字（每字 18 位元組，每個
   前導位元組有 157 個第二位元組）。
   Layout of font9.bin: a 4-byte header, 256 cells of 8x9, then 16x9 cells in Big5 order, 18 bytes each and 157 trail
   bytes to a lead byte. */
#define SBCS(f,c)   ((f) + 4 + (c)*9)
#define DBCS(f,l,t) ((f) + 4 + 256*9 + (((l)-0xA1)*157 + ((t) < 0x80 ? (t)-0x40 : (t)-0xA1+63))*18)
/* CGA 16 色的亮度（0-15）/ luminance of the CGA colours */
static const u8 lum[16] = { 0,2,6,8,3,5,7,10, 5,6,10,12,8,9,14,15 };

/* 屬性位元組 -> 前景、背景的灰階。/ Attribute byte to foreground and background greys. */
static void colours(const Render *r, u8 at, u8 *fg, u8 *bg)
{
    int f = lum[at & 15], b = lum[at >> 4 & 7];
    if (f-b < 6 && b-f < 6) f = b < 8 ? 15 : 0;        /* 對比不足 / keep it readable */
    if (at == 7) f = 15;
    *fg = (u8)(r->invert ? 15-f : f); *bg = (u8)(r->invert ? 15-b : b);
}
/* 畫半個全形字或一個半形字；step 是字形每列相隔的位元組數（半形 1、全形 2）。游標是最下面兩列反白。
   Draws a single-width cell or half of a wide one; step is the distance between glyph rows, 1 or 2 bytes.  The cursor
   inverts the bottom two rows. */
static void half(Render *r, int row, int col, const u8 *g, int step, u8 at, int cursor)
{
    int x, y; u8 fg, bg, *d = r->fb + row*CH_*FB_W + col*CW;
    colours(r, at, &fg, &bg);
    for (y = 0; y < CH_; y++, d += FB_W, g += step) {
        u8 b = cursor && y >= CH_-2 ? (u8)~*g : *g;
        for (x = 0; x < 8; x++) d[x] = b & 0x80 >> x ? fg : bg;
    }
}
void rd_cell(void *ctx, int row, int col, int kind, const u8 *c, int cursor)
{
    Render *r = (Render *)ctx;
    if (kind == K_LEAD) {
        const u8 *g = DBCS(r->font, c[0], c[2]);
        half(r, row, col,   g,   2, c[1], cursor);
        half(r, row, col+1, g+1, 2, c[3], cursor);
    } else half(r, row, col, SBCS(r->font, c[0]), 1, c[1], cursor);
}
void rd_line(Render *r, int row, const u8 *s, u8 at)   /* 第 26 列 / the status row */
{
    u8 c[4]; int i;
    c[1] = c[3] = at;
    for (i = 0; i < TP_COLS; ) {
        c[0] = *s ? *s++ : ' '; c[2] = *s;
        if (i < TP_COLS-1 && IS_LEAD(c[0]) && IS_TRAIL(c[2])) { rd_cell(r, row, i, K_LEAD, c, 0); s++; i += 2; }
        else rd_cell(r, row, i++, K_SINGLE, c, 0);
    }
}
