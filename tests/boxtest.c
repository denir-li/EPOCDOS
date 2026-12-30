/* SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent */
/* 框線判斷的誤判率：把 Big5 純文字排成 80x25 的頁，比較「不判斷」和「自動」的分類。
   False positives of the box rule: lay Big5 text out as 80x25 pages and compare. */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "../src/host.h"
static TextPage a, b; static u8 pg[TP_CELLS*2];
static unsigned long pages, badpages, chars, lost;
/* a 不做框線判斷、b 自動判斷；a 認為是中文而 b 不認為的格子就是誤判。
   a has the box rule off, b on; a character that a sees and b does not was lost to the rule. */
static void check(void)
{
    int i, bad = 0;
    a.boxmode = BOX_OFF; b.boxmode = BOX_AUTO; tp_classify(&a, pg); tp_classify(&b, pg);
    for (i = 0; i < TP_CELLS; i++) if (a.kind[i] == K_LEAD) { chars++; if (b.kind[i] != K_LEAD) { lost++; bad = 1; } }
    pages++; badpages += bad;
}
static void clear(void) { int i; for (i = 0; i < TP_CELLS; i++) { pg[i*2] = ' '; pg[i*2+1] = 7; } }
int main(int c, char **v)
{
    int r = 0, x = 0, ch, t, i;
    clear();
    if (c > 1) {                          /* 檔案 / text file */
        FILE *f = fopen(v[1], "rb");
        while ((ch = fgetc(f)) != EOF) {
            if (ch == '\n') { r++; x = 0; }
            else if (IS_LEAD(ch)) { t = fgetc(f); if (x > 78) { r++; x = 0; }
                if (r >= TP_ROWS) { check(); clear(); r = 0; }
                pg[(r*80+x)*2] = (u8)ch; pg[(r*80+x+1)*2] = (u8)t; x += 2; }
            else { if (x > 79) { r++; x = 0; } if (r < TP_ROWS) pg[(r*80+x)*2] = (u8)ch; x++; }
            if (r >= TP_ROWS) { check(); clear(); r = 0; }
        }
        check();
    } else for (i = 0; i < 2000; i++) {   /* 最壞情況：填滿亂數常用字 / worst case: pages full of random level 1 hanzi */
        for (r = 0; r < TP_CELLS; r += 2) { int n = rand() % 5401; t = n % 157;
            pg[r*2] = (u8)(0xA4 + n/157); pg[r*2+2] = (u8)(t < 63 ? 0x40+t : 0xA1+t-63); }
        check();
    }
    if (c == 1) {                         /* CP437 雙線外框包住亂數中文 / random hanzi inside a CP437 frame */
        unsigned long ok = 0, all = 0;
        for (i = 0; i < 2000; i++) {
            clear();
            for (r = 0; r < 25; r++) for (x = 0; x < 80; x++) {
                int e = x == 0 || x == 79; ch = 0;
                if (r == 0 || r == 24) ch = !e ? 0xC4 : r ? (x ? 0xD9 : 0xC0) : (x ? 0xBF : 0xDA);
                else if (e) ch = 0xB3;
                if (ch) pg[(r*80+x)*2] = (u8)ch;
                else if (x & 1) { int n = rand() % 5401; t = n % 157;
                    pg[(r*80+x)*2] = (u8)(0xA4 + n/157); pg[(r*80+x+1)*2] = (u8)(t < 63 ? 0x40+t : 0xA1+t-63); }
            }
            tp_classify(&b, pg);
            for (r = 0; r < 25; r++) for (x = 0; x < 80; x++) {
                int want = r == 0 || r == 24 || x == 0 || x == 79 ? K_SINGLE : x & 1 ? K_LEAD : K_TRAIL;
                all++; ok += b.kind[r*80+x] == want;
            }
        }
        printf("framed pages: %lu of %lu cells right\n", ok, all);
    }
    printf("pages %lu (affected %lu), chars %lu, lost %lu\n", pages, badpages, chars, lost);
    return 0;
}
