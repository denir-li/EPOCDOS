/* SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent */
/* Linux 測試前端：照腳本送鍵、把 640x240 畫面存成 PGM。
   Linux test frontend: feeds keys from a script and saves 640x240 PGM shots.
   用法 / usage: epocdos BIOS FLOPPY.IMG FONT SCRIPT OUTDIR [C=/some/dir ...]
   腳本 / script（一行一個 / one per line，UTF-8 檔由 run.py 轉成 Big5）:
     key TEXT  使用者打的 ASCII / typed ASCII      ime TEXT  輸入法送出的字 / committed by the IME
     enter | bs | esc | raw HHHH                   shot NAME
     alt XX（Alt+掃描碼 / Alt with a scan code）   box off|auto|sbcs   smartbs 0|1   stats TEXT   dump（印出文字頁 / print the page） */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "render.h"
/* fd：磁片映像；fb：80 欄文字的畫面；px：圖形和 40 欄的畫面；shot_*：上一張截圖時的計數。
   fd is the floppy image, fb the screen for 80-column text, px the one for graphics and 40 columns, and shot_* the
   counters at the last shot. */
static FILE *fd;
static TextPage page;
static Host H;
static Cpu C;
static u8 mem[CPU_MEM+16];
static Render R;
static u8 fb[FB_W*FB_H];
static u8 px[FB_H*FB_W/4];               /* 圖形與 40 欄模式：2bpp，同 EPOC / graphics and 40 columns */
static u8 *narrow; static int kind = -1;
static char status[81] = "";
static u32 shot_drawn, shot_inst;

/* 磁碟回呼：只有 A:，直接讀寫映像檔。/ The disk callback: A: only, straight from the image file. */
u32 host_disk(Host *h, int drive, int write, u32 sec, u8 *buf, u32 n)
{
    if (drive != 1 || fseek(fd, (long)sec*512, SEEK_SET)) return 0;
    return (u32)((write ? fwrite(buf, 1, n, fd) : fread(buf, 1, n, fd)) & 0xFF);
}
/* 時鐘跟著指令數走（1 MIPS），每次執行結果相同 / clock follows the instruction count */
void host_rtc(Host *h, u8 *t)
{
    u32 ms = C.total/1000, s = ms/1000, v[9], i;
    v[0] = s%60; v[1] = s/60%60; v[2] = 9+s/3600; v[3] = 25; v[4] = 11; v[5] = 126; v[6] = 5; v[7] = 358; v[8] = 0;
    for (i = 0; i < 36; i++) t[i] = (u8)(v[i/4] >> i%4*8);
    t[36] = (u8)(ms%1000); t[37] = (u8)(ms%1000 >> 8);
}
/* 重畫一次；換了顯示模式就全部重來。/ Redraws once; starts afresh when the display mode has changed. */
static void refresh(void)
{
    int r = mem[0x49E], c = mem[0x49D], k = vid_kind(&H), y0, y1;
    if (k != kind) { kind = k; H.video.valid = page.valid = 0; memset(px, 0xFF, sizeof px); memset(fb, 15, sizeof fb); }
    if (k == VK_TEXT40) { page.drawn += (u32)vid_text40(&H, px, FB_W/4, 1, narrow, &y0, &y1); return; }
    if (k != VK_TEXT80) { page.drawn += (u32)vid_graphics(&H, px + 12*FB_W/4, FB_W/4, 1, 200, &y0, &y1); return; }
    tp_update(&page, vid_text(&H), r < TP_ROWS && c < TP_COLS ? r*TP_COLS+c : -1, rd_cell, &R);
}
/* 執行到程式閒著等鍵為止；每 18.2 分之一秒重繪一次 / run until idle, redraw per tick */
static void settle(void)
{
    u32 start = C.total, seen; int quiet = 0;
    while (quiet < 4) {                  /* 一直在問按鍵而且畫面不再變 / polling for keys, screen still */
        H.idle = 0; seen = page.drawn;
        hc_pump(&H);
        if (!cpu_run(&C, 54925)) { fprintf(stderr, "halted\n"); break; }
        refresh();
        quiet = H.idle > 60 && page.drawn == seen && !hc_waiting(&H) ? quiet+1 : 0;
        if (C.total - start > 400000000u) { fprintf(stderr, "timeout\n"); break; }
    }
}
/* 存一張截圖並印出這段時間的指令數、重畫格數和 INT 21h AX=6300h 被問的次數。
   Saves a screenshot and prints the instructions, cells redrawn and INT 21h AX=6300h queries since the last one. */
static void shot(const char *dir, const char *name)
{
    char p[512]; FILE *f; int i;
    static const u8 blank[1] = { 0 };
    rd_line(&R, 25, status[0] ? (u8 *)status : blank, 0x70);
    sprintf(p, "%s/%s.pgm", dir, name);
    if (!(f = fopen(p, "wb"))) { perror(p); exit(1); }
    fprintf(f, "P5\n%d %d\n255\n", FB_W, FB_H);
    for (i = 0; i < FB_W*FB_H; i++) fputc(kind == VK_TEXT80 ? fb[i]*17 : (px[i/4] >> i%4*2 & 3)*85, f);
    fclose(f);
    printf("shot %-12s inst=%-10u cells=%-6u dbcs_asked=%u\n", name, C.total-shot_inst, page.drawn-shot_drawn, H.dbcs_asked);
    shot_inst = C.total; shot_drawn = page.drawn;
}
/* 整個檔案讀進記憶體，失敗就結束程式。/ Reads a whole file, or exits. */
static u8 *load(const char *p, u32 *n)
{
    FILE *f = fopen(p, "rb"); u8 *b;
    if (!f) { perror(p); exit(1); }
    fseek(f, 0, SEEK_END); *n = (u32)ftell(f); rewind(f);
    b = malloc(*n); if (fread(b, 1, *n, f) != *n) exit(1);
    fclose(f); return b;
}
/* 開機等到 A:\> 出現，然後逐行執行腳本；多數指令之後會 settle()，等 DOS 做完再繼續。
   Boots until A:\> appears, then runs the script line by line; after most commands settle() waits for DOS to finish. */
int main(int c, char **v)
{
    u32 n; u8 *bios; char line[600], *a; FILE *s;
    if (c < 6) { fprintf(stderr, "usage: epocdos BIOS FLOPPY FONT SCRIPT OUTDIR\n"); return 2; }
    bios = load(v[1], &n);
    if (!(fd = fopen(v[2], "r+b"))) { perror(v[2]); return 1; }
    { u32 m; R.font = load(v[3], &m); }
    R.fb = fb; R.invert = 1; memset(fb, 15, sizeof fb);
    tp_init(&page); cpu_init(&C, mem, &H); hc_init(&H, &C, &page); H.fs.sep = '/'; { int i; for (i = 6; i < c; i++) hf_mount(&H, v[i][0], v[i]+2); }
    hc_boot(&H, bios, n); narrow = load("build/EPOCDOS.FNT", &n); vid_font(&H, narrow + 2304);
    if (!(s = fopen(v[4], "rb"))) { perror(v[4]); return 1; }
    while (memcmp(mem+0xB8000+(mem[0x451]*80)*2, "A\7:\7\\\7>", 7) && C.total < 100000000u) { cpu_run(&C, 54925); refresh(); }
    settle(); printf("boot: %u instructions to A:\\>\n", C.total); shot_inst = C.total;
    while (fgets(line, sizeof line, s)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!line[0] || line[0] == '#') continue;
        if ((a = strchr(line, ' '))) *a++ = 0; else a = line+strlen(line);
        if (!strcmp(line, "key")) while (*a) hc_key(&H, (u8)*a++);
        else if (!strcmp(line, "ime")) hc_text(&H, (u8 *)a);
        else if (!strcmp(line, "enter")) hc_key(&H, 0x1C0D);
        else if (!strcmp(line, "bs")) hc_key(&H, 0x0E08);
        else if (!strcmp(line, "esc")) hc_key(&H, 0x011B);
        else if (!strcmp(line, "raw")) hc_key(&H, (u16)strtoul(a, 0, 16));
        /* 按完等程式處理，再清除 Alt 旗標，順序同 EPOC 版 / clear the Alt flag once the key is taken, as on EPOC */
        else if (!strcmp(line, "alt")) { hc_alt(&H, (u16)(strtoul(a, 0, 16) << 8)); settle(); mem[0x417] = 0; }
        else if (!strcmp(line, "down")) { hc_scan(&H, (u8)strtoul(a, 0, 16), 1); continue; }
        else if (!strcmp(line, "up")) { hc_scan(&H, (u8)strtoul(a, 0, 16), 0); continue; }
        else if (!strcmp(line, "run")) { int i = atoi(a); while (i-- > 0) { hc_pump(&H); cpu_run(&C, 4000); refresh(); } continue; }
        else if (!strcmp(line, "poll")) { shot(v[5], a); continue; }
        else if (!strcmp(line, "invert")) { H.video.invert[0] ^= 1; H.video.valid = 0; }
        else if (!strcmp(line, "shot")) shot(v[5], a);
        else if (!strcmp(line, "box")) { page.boxmode = !strcmp(a,"off") ? BOX_OFF : !strcmp(a,"sbcs") ? BOX_SBCS : BOX_AUTO; page.valid = 0; refresh(); }
        else if (!strcmp(line, "smartbs")) H.smart_bs = atoi(a);
        else if (!strcmp(line, "status")) { strncpy(status, a, 80); }
        else if (!strcmp(line, "dump")) { int r, i, e; for (r = 0; r < 25; r++) { for (e = 80; e && mem[0xB8000+(r*80+e-1)*2] <= 32; e--) ; if (e) { fputs("| ", stdout); for (i = 0; i < e; i++) putchar(mem[0xB8000+(r*80+i)*2] < 32 ? ' ' : mem[0xB8000+(r*80+i)*2]); putchar('\n'); } } }
        else { fprintf(stderr, "bad line: %s\n", line); return 1; }
        settle();
    }
    printf("total inst=%u\n", C.total);
    return 0;
}
