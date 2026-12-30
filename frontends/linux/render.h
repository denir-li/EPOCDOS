/* SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent */
#ifndef RENDER_H
#define RENDER_H
#include "host.h"
/* 畫面 640x240；一格 8x9 點，26 列（25 列文字加狀態列）共 234 點高。
   The screen is 640x240; a cell is 8x9 pixels, and 26 rows (25 of text and the status row) take 234 of the 240 lines. */
#define FB_W 640
#define FB_H 240
#define CW 8
#define CH_ 9
typedef struct { u8 *fb; const u8 *font; int invert; } Render; /* fb：每點 1 byte，0-15 灰階 */
/* rd_cell 是 textpage 的 TpDraw 回呼；rd_line 把 Big5 字串 s 畫在第 row 列，後面補空白。
   rd_cell is the TpDraw callback of textpage; rd_line writes the Big5 string s on row `row`, padded with blanks. */
void rd_cell(void *r, int row, int col, int kind, const u8 *cell, int cursor);
void rd_line(Render *r, int row, const u8 *s, u8 attr);
#endif
