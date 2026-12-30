/* SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent */
/* 核心、文字頁、主機服務之間的介面 / interfaces between the modules */
#ifndef HOST_H
#define HOST_H
#include "cpu86.h"
#include "hostfs.h"

/* ---- textpage.c：雙位元組配對、框線判斷、差異重繪 / pairing, box detection, diff ---- */
#define TP_COLS 80
#define TP_ROWS 25
#define TP_CELLS (TP_COLS*TP_ROWS)
/* 每一格的分類：單位元組字、雙位元組字的前半與後半。
   What a cell holds: a single-byte character, or the first or second half of a double-byte one. */
enum { K_SINGLE, K_LEAD, K_TRAIL };
enum { BOX_OFF, BOX_AUTO, BOX_SBCS };    /* 不判斷 / 自動 / 全部當單位元組 */
/* 畫一格的回呼。cell 指向文字頁裡的「字元、屬性」；K_LEAD 時要畫兩格寬，後半在 cell[2]、cell[3]。
   cursor：0 沒有、1 游標在前半、2 在後半。
   Draws one cell.  cell points at character and attribute in the page; for K_LEAD draw both cells, the second half
   being cell[2] and cell[3].  cursor: 0 none, 1 on the first half, 2 on the second. */
typedef void (*TpDraw)(void *ctx, int row, int col, int kind, const u8 *cell, int cursor);
typedef struct {
    int   boxmode, valid;
    int   cur;                           /* 上次畫的游標格 / cursor cell last drawn */
    u8    kind[TP_CELLS];                /* 目前分類 / current classification */
    u8    lkind[TP_CELLS];               /* 上次畫的分類 / as last drawn */
    u8    last[TP_CELLS*2];              /* 上次畫的內容 / as last drawn */
    u32   drawn;                         /* 統計：畫過的格數 / cells drawn */
} TextPage;
/* tp_update：重新分類並只畫有變的格子；page 是 4,000 位元組的文字頁，cursor 是格子編號，-1 = 沒有游標。
   valid 設為 0 就會全部重畫。
   tp_update classifies the page and draws the cells that changed.  page is 4,000 bytes of text memory, cursor a cell
   number or -1 for none.  Clear `valid` to have everything redrawn. */
void tp_init(TextPage *t);
void tp_classify(TextPage *t, const u8 *page);
int  tp_update(TextPage *t, const u8 *page, int cursor, TpDraw draw, void *ctx);
/* Big5 的前導位元組與第二位元組範圍。/ The ranges of Big5 lead and trail bytes. */
#define IS_LEAD(c)  ((c) >= 0xA1 && (c) <= 0xF9)
#define IS_TRAIL(c) (((c) >= 0x40 && (c) <= 0x7E) || ((c) >= 0xA1 && (c) <= 0xFE))

/* ---- video.c：INT 10h 與 CGA ---- */
/* 顯示模式的種類；前端依此決定怎麼畫。/ Kinds of display mode; the frontend draws accordingly. */
enum { VK_TEXT80, VK_TEXT40, VK_GFX320, VK_GFX640 };
typedef struct {
    u8  mode, select;                    /* 3D8h、3D9h 的值 / the port values */
    u8  invert[2];                       /* 320、640 點模式是否反相 / inverted, per graphics mode */
    int valid;                           /* 0 = 全部重畫；換地方畫時也要清 / 0 = redraw everything */
    int font, cur40;
    u32 drawn;
    u16 lut[256];
    u8  shadow[16000];                   /* 上次顯示的內容 / as last shown */
} Video;
extern const u8 cga_lum[16];
/* vid_int10 處理整個 INT 10h；vid_ports 是 3D8h、3D9h 的寫入；vid_boot 在開機前補上 INT 1Fh 字型向量。
   vid_int10 answers all of INT 10h; vid_ports takes writes to 3D8h and 3D9h; vid_boot adds the INT 1Fh font vector
   just before booting. */
int  vid_kind(const struct Host *h);
void vid_int10(struct Host *h);
void vid_ports(struct Host *h, u32 port, u8 v);
void vid_font(struct Host *h, const u8 *font8x8);   /* 256 個 8x8 字形 / 256 glyphs */
void vid_boot(struct Host *h);
u8  *vid_text(struct Host *h);                      /* 顯示中的 80 欄文字頁 / the 80-column page shown */
/* 畫到 2bpp、最左像素在低位元的畫面，0 是黑；回傳畫了多少，*y0..*y1 是有變的範圍
   Draw to a 2bpp frame, leftmost pixel in the low bits, 0 = black.  Returns the amount drawn. */
int  vid_graphics(struct Host *h, u8 *dst, int pitch, int wide, int rows, int *y0, int *y1);
int  vid_text40(struct Host *h, u8 *dst, int pitch, int wide, const u8 *font8x9, int *y0, int *y1);

/* ---- hostcon.c：主機端服務，狀態都在 Host / host services, all state in Host ---- */
#define HC_QN 256                        /* 2 的次方 / power of 2 */
#define HC_PORTS 0x400
typedef struct Host {
    Cpu      *cpu;
    TextPage *tp;
    u32 idle;                            /* 連續讀不到鍵的次數 / consecutive empty key polls */
    u32 dbcs_asked;                      /* AX=6300h 被呼叫的次數 / times it was called */
    int smart_bs;                        /* 整字刪除 / whole-character backspace */
    int bs2;                             /* 還欠一個倒退鍵 / one more backspace owed */
    u32 qh, qt;
    u16 q[HC_QN];
    u8  q_user[HC_QN];                   /* 1 = 使用者按鍵，0 = 輸入法文字 / key or IME text */
    u8  port[HC_PORTS], pit_hilo;
    u8  rtc[3]; u32 ticks;               /* 上次算的時刻 / the time last worked out */
    u32 frame0, frame;                           /* 一個畫面掃描幾個指令 / instructions per video frame */
    /* 程式自己接 INT 9 時：掃描碼和按鍵依序送 / for programs that hook INT 9 */
    u32 ev[64]; u32 evh, evt, evtime;
    int chained;                         /* 這個掃描碼有傳到 BIOS / the BIOS handler saw this scan code */
    Video video;
    HostFs fs;                           /* 資料夾磁碟機 / folder drives */
    void *user;                          /* 平台端自用 / for the platform side */
} Host;
void hc_init(Host *h, Cpu *c, TextPage *t);
void hc_boot(Host *h, const u8 *bios, u32 len); /* 載入 BIOS，從 A: 開機 / load the BIOS, boot A: */
int  hc_key(Host *h, u16 ax);            /* 排入一個鍵（AH 掃描碼、AL 字元）/ queue a key */
void hc_alt(Host *h, u16 ax);           /* Alt+鍵，AX = 掃描碼*256 / Alt with a key, AX = scan code * 256 */
/* 實體鍵按下、放開（XT 掃描碼）。程式沒接 INT 9 時不作用，按鍵由 hc_key 送
   A physical key going down or up; matters only while a program hooks INT 9 */
/* down：1 按下、0 放開、2 等 40,000 個指令再放開、3 等 40,000 個指令再按下
   1 down, 0 up, 2 up after waiting 40,000 instructions, 3 down after the same wait */
void hc_scan(Host *h, u8 scan, int down);
void hc_pump(Host *h);                   /* 每次 cpu_run 之前呼叫 / call before each cpu_run */
int  hc_waiting(const Host *h);          /* 還有鍵沒送完 / keys still to be delivered */
int  hc_text(Host *h, const u8 *s);      /* 排入一串位元組（輸入法用）/ queue text bytes (IME) */

/* ---- 平台相關（main_linux.c）/ platform side ---- */
/* 讀寫磁片：drive 1 = A:，sector 從 0 起算，n 是位元組數。回傳成功的位元組數的低 8 位元。
   Reads or writes the floppy: drive 1 is A:, sectors count from 0, n is in bytes.  Returns the low 8 bits of the
   number of bytes done. */
u32  host_disk(Host *h, int drive, int write, u32 sector, u8 *buf, u32 n);
/* 把現在時間填成 BIOS 要的格式：9 個 32 位元整數（同 C 的 struct tm：秒 分 時 日 月 年-1900 星期 年日 夏令），
   再加 2 位元組的毫秒。
   Fills in the time as the BIOS wants it: nine 32-bit integers as in struct tm (sec min hour mday mon year-1900 wday
   yday isdst) and two bytes of milliseconds. */
void host_rtc(Host *h, u8 *tm40);
#endif
