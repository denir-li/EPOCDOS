/* SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent */
/* 文字頁分類與差異重繪。C89、無 malloc、無平台呼叫、狀態都在 TextPage 裡。
   Text page classification and diff drawing.  C89, no malloc, no platform
   calls, all state in TextPage.

   配對規則和 CJKVDISP 的 render 相同：從列首往右，前導＋合法第二位元組 = 一個字。
   Pairing is the same as CJKVDISP's render: left to right from column 0.
   多出來的是先找出 CP437 框線，框線格不參與配對：
   What is new: CP437 box cells are found first and never take part in pairing:
     種子 1  同一個橫線或色塊字元連續 3 格以上
     種子 2  上下接得起來（線條粗細也相同）的直線連續 6 格以上
     擴散    和已知框線左右或上下接得起來的線條字元也算框線
     seed 1  3+ identical horizontal-line or block characters in a row
     seed 2  6+ vertically connected line characters (matching line style)
     grow    any line character that connects to a known box cell */
#include <string.h>
#include "host.h"

/* 每個字元四個方向的線：U<<6|D<<4|L<<2|R，0 無 1 單 2 雙 / arms of B3h..DAh */
#define A(u,d,l,r) (u8)((u)<<6|(d)<<4|(l)<<2|(r))
static const u8 arms[0x28] = {
    A(1,1,0,0), A(1,1,1,0), A(1,1,2,0), A(2,2,1,0), A(0,2,1,0), A(0,1,2,0), /* B3 */
    A(2,2,2,0), A(2,2,0,0), A(0,2,2,0), A(2,0,2,0), A(2,0,1,0), A(1,0,2,0), /* B9 */
    A(0,1,1,0), A(1,0,0,1), A(1,0,1,1), A(0,1,1,1), A(1,1,0,1), A(0,0,1,1), /* BF */
    A(1,1,1,1), A(1,1,0,2), A(2,2,0,1), A(2,0,0,2), A(0,2,0,2), A(2,0,2,2), /* C5 */
    A(0,2,2,2), A(2,2,0,2), A(0,0,2,2), A(2,2,2,2), A(1,0,2,2), A(2,0,1,1), /* CB */
    A(0,1,2,2), A(0,2,1,1), A(2,0,0,1), A(1,0,0,2), A(0,1,0,2), A(0,2,0,1), /* D1 */
    A(2,2,1,1), A(1,1,2,2), A(1,0,1,0), A(0,1,0,1)                          /* D7 */
};
#define ARMS(c)  ((c) >= 0xB3 && (c) <= 0xDA ? arms[(c)-0xB3] : 0)
#define UP(a)    ((a)>>6 & 3)
#define DOWN(a)  ((a)>>4 & 3)
#define LEFT(a)  ((a)>>2 & 3)
#define RIGHT(a) ((a) & 3)
#define BOX 0x80                         /* kind[] 裡的暫時記號 / temporary mark */
#ifndef VRUN
#define VRUN 6                           /* 直線最少格數，見 tests/boxtest.c / tuned with boxtest */
#endif

/* 會連成橫線或色塊、值得當種子的字元：─ ═ ░ ▒ ▓ █ ▄ ▀。
   Characters that form horizontal lines or solid areas and can seed a box: ─ ═ ░ ▒ ▓ █ ▄ ▀. */
static int is_run(u8 c)
{
    return c==0xC4 || c==0xCD || (c>=0xB0 && c<=0xB2) || c==0xDB || c==0xDC || c==0xDF;
}

static int vlink(u8 above, u8 below)     /* 上下兩格接得起來 / the two cells connect */
{
    int d = DOWN(ARMS(above));
    return d && d == UP(ARMS(below));
}
static int hlink(u8 l, u8 r)
{
    int d = RIGHT(ARMS(l));
    return d && d == LEFT(ARMS(r));
}

/* 在 k[] 標出框線格。先找橫的種子、再找直的，最後反覆擴散到不再增加；沒有種子就直接結束，一般文字頁很快。
   Marks box cells in k[]: horizontal seeds, vertical seeds, then growth until nothing more is added.  A page without
   seeds ends early, so ordinary text costs little. */
static void find_boxes(u8 *k, const u8 *p)
{
    int r, c, i, n, more, seeds = 0;
#define CH(i) p[(i)*2]
    for (r = 0; r < TP_ROWS; r++)
        for (c = 0; c < TP_COLS; c += n) {
            i = r*TP_COLS + c;
            for (n = 1; c+n < TP_COLS && CH(i+n) == CH(i); n++) ;
            if (n >= 3 && is_run(CH(i))) { memset(k+i, BOX, n); seeds = 1; }
        }
    for (c = 0; c < TP_COLS; c++)
        for (r = 0; r < TP_ROWS; r += n) {
            i = r*TP_COLS + c;
            for (n = 1; r+n < TP_ROWS && vlink(CH(i+(n-1)*TP_COLS), CH(i+n*TP_COLS)); n++) ;
            if (n >= VRUN) { seeds = 1; while (n--) k[i+n*TP_COLS] = BOX;
                          for (n = 1; r+n < TP_ROWS && k[i+n*TP_COLS] == BOX; n++) ; }
        }
    if (!seeds) return;
    do {
        more = 0;
        for (i = 0; i < TP_CELLS; i++) {
            if (k[i] || !ARMS(CH(i))) continue;
            c = i % TP_COLS;
            if ((c && k[i-1] && hlink(CH(i-1), CH(i))) ||
                (c < TP_COLS-1 && k[i+1] && hlink(CH(i), CH(i+1))) ||
                (i >= TP_COLS && k[i-TP_COLS] && vlink(CH(i-TP_COLS), CH(i))) ||
                (i < TP_CELLS-TP_COLS && k[i+TP_COLS] && vlink(CH(i), CH(i+TP_COLS))))
                { k[i] = BOX; more = 1; }
        }
    } while (more);
}

void tp_init(TextPage *t) { memset(t, 0, sizeof *t); t->boxmode = BOX_AUTO; t->cur = -1; }

/* 整頁分類，結果在 kind[]。框線格一律是單位元組，也不會被當成中文字的後半。
   Classifies the whole page into kind[].  Box cells are always single-byte and never the second half of a character. */
void tp_classify(TextPage *t, const u8 *p)
{
    int r, c, i;
    u8 *k = t->kind;
    memset(k, 0, TP_CELLS);
    if (t->boxmode == BOX_SBCS) return;
    if (t->boxmode == BOX_AUTO) find_boxes(k, p);
    for (r = 0; r < TP_ROWS; r++)
        for (c = 0; c < TP_COLS; c++) {
            i = r*TP_COLS + c;
            if (k[i] == BOX) { k[i] = K_SINGLE; continue; }
            if (c < TP_COLS-1 && k[i+1] != BOX && IS_LEAD(CH(i)) && IS_TRAIL(CH(i+1)))
                { k[i] = K_LEAD; k[i+1] = K_TRAIL; c++; }
        }
}

/* 只畫和上次不同的格子；回傳畫了幾格 / draw only what changed; returns cells drawn */
int tp_update(TextPage *t, const u8 *p, int cur, TpDraw draw, void *ctx)
{
    int i, n, w, dirty, oldcur = t->cur;
    if (t->valid && cur == oldcur && !memcmp(p, t->last, sizeof t->last)) return 0;
    tp_classify(t, p);
    for (i = n = 0; i < TP_CELLS; i += w) {
        w = t->kind[i] == K_LEAD ? 2 : 1;
        dirty = !t->valid || memcmp(p+i*2, t->last+i*2, w*2) || memcmp(t->kind+i, t->lkind+i, w)
             || (cur != oldcur && ((cur >= i && cur < i+w) || (oldcur >= i && oldcur < i+w)));
        if (dirty) {
            draw(ctx, i/TP_COLS, i%TP_COLS, t->kind[i], p+i*2, cur >= i && cur < i+w ? cur-i+1 : 0);
            n += w;
        }
    }
    memcpy(t->last, p, sizeof t->last);
    memcpy(t->lkind, t->kind, sizeof t->lkind);
    t->cur = cur; t->valid = 1; t->drawn += n;
    return n;
}
