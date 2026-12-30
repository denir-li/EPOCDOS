/* SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent */
/* CGA：INT 10h、文字頁、圖形模式。C89、無平台呼叫。
   CGA: INT 10h, text pages and graphics modes.  C89, no platform calls.

   畫面記憶體是普通記憶體，CPU 寫入時不攔截；顯示時和上次的內容比對，只轉換有變的部分。
   Video memory is plain memory: the CPU's writes are not intercepted.  Drawing compares with what was
   shown last and converts only what changed.

   和原本 8086tiny 的 BIOS 不同，INT 10h 的字都寫進 B800，所以經 BIOS 和直接寫畫面的程式看到同一頁。
   Unlike the stock 8086tiny BIOS, INT 10h text goes to B800, so BIOS output and direct writers share
   one page. */
#include <string.h>
#include "host.h"
/* M：1 MB 記憶體；CGA：B800:0000 的 16 KB；V：這個主機的顯示狀態。
   M is the 1 MB of memory, CGA the 16 KB at B800:0000 and V the display state of this host. */
#define M     (h->cpu->m)
#define CGA   (M + 0xB8000)
#define BDA   (M + 0x400)
#define RX(i) h->cpu->r[i]
#define RL(i) (((u8 *)h->cpu->r)[(i)*4])
#define RH(i) (((u8 *)h->cpu->r)[(i)*4+1])
#define COLS  BDA[0x4A]
#define V     (&h->video)
#define ROWS  25

const u8 cga_lum[16] = { 0,2,6,8,3,5,7,10, 5,6,10,12,8,9,14,15 }; /* 亮度 0-15 / luminance */

/* 由 3D8h 模式暫存器判斷，而不是 BIOS 的模式編號，因為有些程式直接寫埠。
   位元 0 = 80 欄、1 = 圖形、2 = 黑白、3 = 開啟顯示、4 = 640 點、5 = 閃爍。
   Decided from the mode register at 3D8h, not from the BIOS mode number, since some programs write the port.
   Bit 0 = 80 columns, 1 = graphics, 2 = monochrome, 3 = display on, 4 = 640 dots, 5 = blinking. */
int vid_kind(const Host *h)
{
    u8 m = h->video.mode;
    return m & 2 ? m & 0x10 ? VK_GFX640 : VK_GFX320 : m & 1 ? VK_TEXT80 : VK_TEXT40;
}
void vid_ports(Host *h, u32 p, u8 v)     /* 3D8h 模式、3D9h 顏色 / mode and colour select */
{
    if (v == 0xFF) return;               /* BIOS 開機時把所有埠寫成 FF / the BIOS fills every port at boot */
    if (p == 0x3D8) { if (v != V->mode) { V->mode = v; V->valid = 0; } BDA[0x65] = v; }
    if (p == 0x3D9) { if (v != V->select) { V->select = v; V->valid = 0; } BDA[0x66] = v; }
}

/* ------------------------------------------------------------ INT 10h */
/* page：第 pg 頁的開頭（80 欄每頁 4 KB、40 欄 2 KB，都在 16 KB 內）；setcur：設定某頁的游標，
   如果是正在顯示的那一頁，也更新 CRTC 的游標。
   page is the start of page pg: 4 KB each in 80 columns, 2 KB in 40, all within 16 KB.  setcur moves the cursor of a
   page, and the CRTC cursor as well if that page is on display. */
static int gfx(Host *h) { return (V->mode & 2) != 0; }
static u8 *page(Host *h, int pg) { return CGA + (gfx(h) ? 0 : ((pg & 7) * (COLS > 40 ? 0x1000 : 0x800)) & 0x3FFF); }
static void setcur(Host *h, int pg, int r, int c)
{
    BDA[0x51 + 2*pg] = (u8)r; BDA[0x50 + 2*pg] = (u8)c;
    if (pg == BDA[0x62]) {               /* CRTC 的游標，超出範圍就是藏起來 / CRTC cursor; hidden if off the page */
        BDA[0x9E] = r < ROWS && c < COLS ? (u8)r : 0xFF; BDA[0x9D] = (u8)c;
    }
}

/* 圖形模式的一條線 / one scan line of a graphics page */
static u8 *line(Host *h, int y) { return CGA + (y & 1 ? 0x2000 : 0) + (y >> 1)*80; }
static const u8 *glyph(Host *h, u8 ch)   /* 80h 以上由 INT 1Fh 指定 / the upper half is at INT 1Fh */
{
    const u8 *v = M + 0x1F*4;
    if (ch < 128) return M + 0xFFA6E + ch*8;
    return M + (((u32)v[2] | (u32)v[3] << 8) << 4) + ((u32)v[0] | (u32)v[1] << 8) + (ch-128)*8;
}
static u32 widen(u8 b)                   /* 每個位元變兩個 / each bit twice */
{
    u32 w = 0; int i;
    for (i = 0; i < 8; i++) if (b & 1 << i) w |= 3u << 2*i;
    return w;
}
/* 在圖形模式畫一個字。at 位元 0-1 是前景色，位元 7 表示用 XOR 疊上去（遊戲和編輯器用它畫游標）。
   Draws a character in a graphics mode.  Bits 0-1 of at are the colour; bit 7 means XOR, which programs use for cursors. */
static void gchar(Host *h, int r, int c, u8 ch, u8 at)
{
    const u8 *g = glyph(h, ch); int y, hi = V->mode & 0x10; u32 w, col = (at & 3) * 0x5555u; u8 *d;
    if (r >= ROWS || c >= COLS) return;
    for (y = 0; y < 8; y++) {
        d = line(h, r*8+y);
        if (hi) { if (at & 0x80) d[c] ^= g[y]; else d[c] = g[y]; continue; }
        w = widen(g[y]) & col;
        if (at & 0x80) { d[c*2] ^= (u8)(w >> 8); d[c*2+1] ^= (u8)w; }
        else { d[c*2] = (u8)(w >> 8); d[c*2+1] = (u8)w; }
    }
}
static u8 gread(Host *h, int r, int c)   /* 比對字形找出是哪個字 / recognise the character by its shape */
{
    u8 b[8]; int y, i, hi = V->mode & 0x10;
    if (r >= ROWS || c >= COLS) return 0;
    for (y = 0; y < 8; y++) {
        const u8 *s = line(h, r*8+y);
        if (hi) b[y] = s[c];
        else { u32 w = (u32)s[c*2] << 8 | s[c*2+1]; for (b[y] = 0, i = 0; i < 8; i++) if (w >> 2*i & 3) b[y] |= (u8)(1 << i); }
    }
    for (i = 0; i < 256; i++) if (!memcmp(glyph(h, (u8)i), b, 8)) return (u8)i;
    return 0;
}
/* INT 10h AH=0Ch／0Dh：寫或讀一點。寫的時候 col 位元 7 表示 XOR。
   INT 10h AH=0Ch and 0Dh: writes or reads a pixel.  When writing, bit 7 of col means XOR. */
static void pixel(Host *h, int x, int y, u8 col, int read)
{
    int hi = V->mode & 0x10, sh = hi ? 7 - (x & 7) : 6 - 2*(x & 3); u8 mask = (u8)(hi ? 1 : 3), *d;
    if (x < 0 || y < 0 || y >= 200 || x >= (hi ? 640 : 320)) return;
    d = line(h, y) + (hi ? x >> 3 : x >> 2);
    if (read) { RL(AX) = (u8)(*d >> sh & mask); return; }
    if (col & 0x80) *d ^= (u8)((col & mask) << sh);
    else *d = (u8)((*d & ~(mask << sh)) | (col & mask) << sh);
}

static void fill(u8 *p, int n, u8 at) { while (n-- > 0) { *p++ = ' '; *p++ = at; } }
/* 捲動 (r0,c0)-(r1,c1) 這個視窗 n 列，n = 0 就是整個清掉。圖形模式一列字是 8 條線，奇偶線分在兩塊 8 KB。
   Scrolls the window (r0,c0)-(r1,c1) by n rows; n = 0 clears it.  In graphics a row is 8 lines, the even and odd ones
   lying in separate 8 KB banks. */
static void scroll(Host *h, int pg, int up, int n, u8 at, int r0, int c0, int r1, int c1)
{
    int r, w, rows, k, cols = COLS, b = V->mode & 0x10 ? 1 : 2; u8 *p = page(h, pg);
    if (r1 >= ROWS) r1 = ROWS-1;
    if (c1 >= cols) c1 = cols-1;
    w = c1-c0+1; rows = r1-r0+1;
    if (w <= 0 || rows <= 0) return;
    if (!n || n > rows) n = rows;
    if (gfx(h)) {
        r0 *= 8; r1 = r1*8+7; n *= 8;
        for (k = 0; k <= r1-r0; k++) {
            r = up ? r0+k : r1-k;
            if (k + n <= r1-r0) memcpy(line(h, r) + c0*b, line(h, up ? r+n : r-n) + c0*b, w*b);
            else memset(line(h, r) + c0*b, at, w*b);
        }
        return;
    }
    if (up) for (r = r0; r+n <= r1; r++) memcpy(p+(r*cols+c0)*2, p+((r+n)*cols+c0)*2, w*2);
    else    for (r = r1; r-n >= r0; r--) memcpy(p+(r*cols+c0)*2, p+((r-n)*cols+c0)*2, w*2);
    for (r = 0; r < n; r++) fill(p+((up ? r1-r : r0+r)*cols+c0)*2, w, at);
}

/* 打字機式輸出（AH=0Eh）：處理響鈴、倒退、換行、歸位，到底就往上捲。
   Teletype output, AH=0Eh: handles bell, backspace, line feed and carriage return, and scrolls at the bottom. */
static void tty(Host *h, int pg, u8 ch, int at)  /* at < 0：保留原屬性 / keep attribute */
{
    int r = BDA[0x51 + 2*pg], c = BDA[0x50 + 2*pg], cols = COLS; u8 *p;
    switch (ch) {
    case 7:  return;
    case 8:  if (c) c--; break;
    case 10: r++; break;
    case 13: c = 0; break;
    default:
        if (gfx(h)) gchar(h, r, c, ch, (u8)(at < 0 ? RL(BX) : at));
        else if (r < ROWS) {
            p = page(h, pg) + (r*cols+c)*2;
            *p = ch; if (at >= 0) p[1] = (u8)at;
        }
        if (++c >= cols) { c = 0; r++; }
    }
    if (r >= ROWS) { scroll(h, pg, 1, 1, gfx(h) ? 0 : 7, 0, 0, ROWS-1, cols-1); r = ROWS-1; }
    setcur(h, pg, r, c);
}

/* port[] 是真實 CGA BIOS 對每個模式寫到 3D8h 的值。AL 位元 7 = 1 時不清畫面。
   port[] holds what a real CGA BIOS writes to 3D8h for each mode.  With bit 7 of AL set the screen is not cleared. */
static void set_mode(Host *h, u8 al)
{
    static const u8 port[7] = { 0x2C, 0x28, 0x2D, 0x29, 0x2A, 0x2E, 0x1E };
    int m = al & 0x7F, i;
    if (m > 6) m = 3;                    /* 沒有 EGA、VGA / no EGA or VGA */
    BDA[0x49] = (u8)m; BDA[0x4A] = m < 2 || m == 4 || m == 5 ? 40 : 80; BDA[0x4B] = 0;
    BDA[0x4C] = 0; BDA[0x4D] = m < 2 ? 0x08 : m < 4 ? 0x10 : 0x40;
    BDA[0x4E] = BDA[0x4F] = BDA[0x62] = BDA[0xAD] = BDA[0xAE] = 0;
    BDA[0x60] = 7; BDA[0x61] = 6; BDA[0x63] = 0xD4; BDA[0x64] = 3;
    V->mode = 0; vid_ports(h, 0x3D8, port[m]); vid_ports(h, 0x3D9, (u8)(m == 6 ? 0x3F : 0x30));
    if (!(al & 0x80)) { if (m > 3) memset(CGA, 0, 0x4000); else fill(CGA, 0x2000, 7); }
    for (i = 7; i >= 0; i--) setcur(h, i, 0, 0);
}

/* 功能一覽：00 設定模式、01 游標形狀、02/03 設定／讀取游標、05 換頁、06/07 上捲／下捲、08 讀字、09/0A 寫字、
   0B 調色盤、0C/0D 寫／讀點、0E 打字機輸出、0F 讀取模式、13 寫字串。
   Functions: 00 set mode, 01 cursor shape, 02/03 set/get cursor, 05 page, 06/07 scroll up/down, 08 read character,
   09/0A write character, 0B palette, 0C/0D write/read pixel, 0E teletype, 0F get mode, 13 write string. */
void vid_int10(Host *h)
{
    int n, pg = BDA[0x62] & 7, r, c, fn = RH(AX); u8 *p; u32 a;
    if (fn == 2 || fn == 3 || fn == 8 || fn == 9 || fn == 10 || fn == 0x13) pg = gfx(h) ? 0 : RH(BX) & 7;
    r = BDA[0x51 + 2*pg]; c = BDA[0x50 + 2*pg];
    p = page(h, pg) + (r*COLS + c)*2;
    switch (fn) {
    case 0x00: set_mode(h, RL(AX)); break;
    case 0x01: BDA[0x60] = RL(CX); BDA[0x61] = RH(CX); break;
    case 0x02: setcur(h, pg, RH(DX), RL(DX)); break;
    case 0x03: RH(DX) = (u8)r; RL(DX) = (u8)c; RL(CX) = BDA[0x60]; RH(CX) = BDA[0x61]; break;
    case 0x05: if (gfx(h) || RL(AX) > 7) break;
               BDA[0x62] = RL(AX); a = (u32)(page(h, RL(AX)) - CGA);
               BDA[0x4E] = (u8)a; BDA[0x4F] = (u8)(a >> 8); a >>= 1;
               BDA[0xAD] = (u8)a; BDA[0xAE] = (u8)(a >> 8);     /* 顯示起點，以字組計 / display start in words */
               setcur(h, RL(AX), BDA[0x51 + 2*RL(AX)], BDA[0x50 + 2*RL(AX)]); break;
    case 0x06: case 0x07:
               scroll(h, pg, fn == 6, RL(AX), RH(BX), RH(CX), RL(CX), RH(DX), RL(DX)); break;
    case 0x08: if (gfx(h)) { RL(AX) = gread(h, r, c); RH(AX) = 0; }
               else if (r < ROWS) { RL(AX) = p[0]; RH(AX) = p[1]; }
               break;
    case 0x09: case 0x0A:
               for (n = (int)RX(CX), a = 0; n && r*COLS + c + (int)a < ROWS*COLS; n--, a++) {
                   if (gfx(h)) { gchar(h, r + (c + (int)a) / COLS, (c + (int)a) % COLS, RL(AX), RL(BX)); continue; }
                   p[a*2] = RL(AX); if (fn == 9) p[a*2+1] = RL(BX);
               } break;
    case 0x0B: if (RH(BX)) a = (V->select & 0xDF) | (RL(BX) & 1) << 5; else a = (V->select & 0xE0) | (RL(BX) & 0x1F);
               vid_ports(h, 0x3D9, (u8)a); break;
    case 0x0C: if (gfx(h)) pixel(h, (int)RX(CX), (int)RX(DX), RL(AX), 0); break;
    case 0x0D: if (gfx(h)) pixel(h, (int)RX(CX), (int)RX(DX), 0, 1); break;
    case 0x0E: tty(h, pg, RL(AX), -1); break;
    case 0x0F: RL(AX) = BDA[0x49]; RH(AX) = COLS; RH(BX) = BDA[0x62]; break;
    case 0x13: { int al = RL(AX);
               a = h->cpu->sr[ES]*16u + RX(BP);
               setcur(h, pg, RH(DX), RL(DX));
               for (n = (int)RX(CX); n; n--) { u8 ch = M[a++]; tty(h, pg, ch, al & 2 ? M[a++] : RL(BX)); }
               if (!(al & 1)) setcur(h, pg, r, c); } break;
    }
}

/* BIOS 的 8x8 字型：前半在 F000:FA6E，後半放 F000:F000，由 INT 1Fh 指過去
   The 8x8 font: lower half at F000:FA6E, upper half at F000:F000 with INT 1Fh pointing at it */
void vid_font(Host *h, const u8 *f)
{
    memcpy(M + 0xFFA6E, f, 1024); memcpy(M + 0xFF000, f + 1024, 1024);
    V->font = 1;
}
void vid_boot(Host *h)                   /* BIOS 建好中斷表之後 / once the BIOS has built the vectors */
{
    u8 *v = M + 0x1F*4;
    if (V->font && !(v[0] | v[1] | v[2] | v[3])) { v[1] = 0xF0; v[3] = 0xF0; }
}

/* ------------------------------------------------------------ 顯示 / drawing */
u8 *vid_text(Host *h)                    /* 目前顯示的 80 欄文字頁 / the 80-column page on display */
{
    u32 o = ((u32)BDA[0xAD] | (u32)BDA[0xAE] << 8) * 2 & 0x3FFF;
    return CGA + (o + TP_CELLS*2 <= 0x4000 ? o : 0);
}

/* 4 個顏色照亮度排成 4 級灰階，一定分得開 / the four colours by luminance rank, always distinct */
static void grey4(const u8 *col, u8 *lv)
{
    int i, j, top = 0;
    for (i = 0; i < 4; i++) {
        u32 seen = 0;
        for (j = 0; j < 4; j++) if (cga_lum[col[j]] < cga_lum[col[i]]) seen |= 1u << cga_lum[col[j]];
        for (lv[i] = 0; seen; seen &= seen-1) lv[i]++;
        if (lv[i] > top) top = lv[i];
    }
    if (top) for (i = 0; i < 4; i++) if (lv[i] == top) lv[i] = 3;
}
/* 一個 CGA 位元組 -> 2bpp、最左像素在低位元。wide：640 點寬，否則 320
   One CGA byte to 2bpp pixels, leftmost in the low bits; wide output is 640 pixels, else 320 */
static void build_lut(Host *h, int wide)
{
    int b, p, hi = V->mode & 0x10; u8 col[4], lv[4]; u32 v;
    if (hi) { lv[0] = 0; lv[1] = V->select & 15 ? 3 : 0; }
    else {
        int set = V->mode & 4 ? 0x30 : V->select, in = set & 0x10 ? 8 : 0;
        col[0] = V->select & 15;
        col[1] = (u8)((set & 0x20 ? 3 : 2) + in);
        col[2] = (u8)((V->mode & 4 ? 4 : set & 0x20 ? 5 : 4) + in);
        col[3] = (u8)((set & 0x20 ? 7 : 6) + in);
        grey4(col, lv);
    }
    if (V->invert[hi != 0]) for (p = 0; p < (hi ? 2 : 4); p++) lv[p] = (u8)(3 - lv[p]);
    for (b = 0; b < 256; b++) {
        v = 0;
        if (hi) for (p = 0; p < 8; p++) {
            u32 a = lv[b >> (7-p) & 1];
            if (wide) v |= a << 2*p;
            else if (p & 1) v |= ((a + lv[b >> (8-p) & 1] + 1) >> 1) << (p-1);
        } else for (p = 0; p < 4; p++) {
            u32 a = lv[b >> (6-2*p) & 3];
            v |= wide ? a*5 << 4*p : a << 2*p;
        }
        V->lut[b] = (u16)v;
    }
}

/* 把圖形畫面畫到 dst（2bpp，每列 pitch 位元組），回傳畫了幾個位元組，[*y0, *y1) 是有變的列。shadow 存著上次的
   內容：整條線相同就跳過，否則只轉換第一個到最後一個不同的位元組之間。rows 少於 200 時（高度不到 200 點的螢幕，如 Revo）
   平均略過一些線。
   Draws the graphics screen into dst, 2bpp with pitch bytes a row.  Returns the number of bytes drawn; [*y0, *y1) are
   the rows that changed.  shadow keeps the last contents: a line that is the same is skipped, otherwise only the span
   from the first to the last difference is converted.  With fewer than 200 rows, as on a Revo, some lines are left out evenly. */
int vid_graphics(Host *h, u8 *dst, int pitch, int wide, int rows, int *y0, int *y1)
{
    u32 start = ((u32)BDA[0xAD] | (u32)BDA[0xAE] << 8) * 2; int y, sy, x, a, b, n = 0; u8 buf[80], *old;
    const u8 *s; const u16 *lut = V->lut;
    *y0 = rows; *y1 = 0;
    if (!V->valid) build_lut(h, wide);
    for (y = 0; y < rows; y++) {
        sy = rows >= 200 ? y : y*200/rows;
        s = CGA + (sy & 1 ? 0x2000 : 0) + (a = (int)((start + (u32)(sy >> 1)*80) & 0x1FFF));
        if (a > 0x2000-80) {             /* 繞回 8 KB 頭 / wraps inside its 8 KB bank */
            for (x = 0; x < 80; x++) buf[x] = CGA[(sy & 1 ? 0x2000 : 0) + ((a + x) & 0x1FFF)];
            s = buf;
        }
        old = V->shadow + sy*80;
        a = 0; b = 79;
        if (V->valid) {
            if (!memcmp(s, old, 80)) continue;
            while (s[a] == old[a]) a++;
            while (s[b] == old[b]) b--;
        }
        memcpy(old + a, s + a, b-a+1);
        if (wide) { u8 *d = dst + y*pitch + a*2; for (x = a; x <= b; x++, d += 2) { u32 v = lut[s[x]]; d[0] = (u8)v; d[1] = (u8)(v >> 8); } }
        else { u8 *d = dst + y*pitch; for (x = a; x <= b; x++) d[x] = (u8)lut[s[x]]; }
        if (y < *y0) *y0 = y;
        *y1 = y+1; n += b-a+1;
    }
    V->valid = 1; V->drawn += (u32)n;
    return n;
}

/* 40 欄文字：字寬放大一倍（wide）或原寬。沒有中文 / 40-column text, double width when wide; no Chinese */
int vid_text40(Host *h, u8 *dst, int pitch, int wide, const u8 *font, int *y0, int *y1)
{
    u32 start = ((u32)BDA[0xAD] | (u32)BDA[0xAE] << 8) * 2; int i, y, x, n = 0; const u8 *p; u8 *old, *d, bits;
    int cur = BDA[0x9E] < ROWS && BDA[0x9D] < 40 ? BDA[0x9E]*40 + BDA[0x9D] : -1, f, b, fg, bg;
    p = CGA + ((start & 0x3FFF) + 2000 <= 0x4000 ? start & 0x3FFF : 0);
    *y0 = ROWS*9; *y1 = 0;
    for (i = 0; i < ROWS*40; i++, p += 2) {
        old = V->shadow + i*2;
        if (V->valid && p[0] == old[0] && p[1] == old[1] && (cur == V->cur40 || (i != cur && i != V->cur40))) continue;
        old[0] = p[0]; old[1] = p[1]; n++;
        f = cga_lum[p[1] & 15]; b = cga_lum[p[1] >> 4 & 7];
        if (f-b < 6 && b-f < 6) f = b < 8 ? 15 : 0;
        if (p[1] == 7) f = 15;
        fg = 3 - f/4; bg = 3 - b/4;      /* 白底黑字，同 80 欄 / black on white, as in 80 columns */
        for (y = 0; y < 9; y++) {
            bits = font[p[0]*9 + y]; if (i == cur && y >= 7) bits = (u8)~bits;
            d = dst + (i/40*9 + y)*pitch + (i%40)*(wide ? 4 : 2);
            for (x = 0; x < 8; x += 2) {
                int l = bits & 0x80 >> x ? fg : bg, r = bits & 0x40 >> x ? fg : bg;
                if (wide) *d++ = (u8)(l*5 | r*0x50);
                else if (x & 2) *d++ |= (u8)(l << 4 | r << 6); else *d = (u8)(l | r << 2);
            }
        }
        if (i/40*9 < *y0) *y0 = i/40*9;
        *y1 = i/40*9 + 9;
    }
    V->valid = 1; V->cur40 = cur;
    return n;
}
