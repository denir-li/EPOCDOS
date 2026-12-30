/* SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent */
/* 主機端的鍵盤（INT 9、16h）、I/O 埠、INT 21h AX=6300h。
   Host side keyboard (INT 9 and 16h), I/O ports and INT 21h AX=6300h. */
#include <string.h>
#include "host.h"
/* BDA：BIOS 資料區 0040:0000。COL、ROW 是第 0 頁的游標。RX、RL、RH：16 位元、低 8、高 8 位元的暫存器。
   BDA is the BIOS data area at 0040:0000, COL and ROW the cursor of page 0.  RX, RL and RH are a 16-bit register and
   its low and high bytes. */
#define BDA   (h->cpu->m + 0x400)
#define COL   BDA[0x50]
#define ROW   BDA[0x51]
#define RX(i) h->cpu->r[i]
#define RL(i) (((u8 *)h->cpu->r)[(i)*4])
#define RH(i) (((u8 *)h->cpu->r)[(i)*4+1])

/* 預設：聰明倒退鍵開啟、80 欄彩色文字、640 點圖形反白（黑底白字在 LCD 上反過來比較清楚）。
   Defaults: smart backspace on, 80-column colour text, 640-dot graphics inverted, which reads better on an LCD. */
void hc_init(Host *h, Cpu *c, TextPage *t)
{
    memset(h, 0, sizeof *h);
    h->cpu = c; h->tp = t; h->smart_bs = 1;
    h->frame = 7500; h->video.mode = 0x29; h->video.select = 0x30; h->video.invert[1] = 1;
}
/* BIOS 放在 F000:0100，從那裡開始執行。/ The BIOS goes to F000:0100 and starts there. */
void hc_boot(Host *h, const u8 *bios, u32 len)
{
    memcpy(h->cpu->m + 0xF0100, bios, len);
    cpu_jump(h->cpu, 0xF000, 0x100);     /* AX=CX=0 沒有硬碟，DL=0 從 A: / no hard disk, boot A: */
}

/* 排入 INT 16h 的佇列。qh、qt 只增不減，取餘數才是位置；滿了回傳 0。
   Adds to the INT 16h queue.  qh and qt only ever grow, their remainder being the position; 0 when full. */
static int push(Host *h, u16 ax, int user)
{
    if (h->qt - h->qh >= HC_QN) return 0;
    h->q[h->qt % HC_QN] = ax; h->q_user[h->qt % HC_QN] = (u8)user; h->qt++; h->idle = 0;
    return 1;
}
/* 程式把 INT 9 指到自己那裡了嗎？DOS 核心（0070 段）包的那層會直接轉給 BIOS，不算
   Has a program taken INT 9?  The DOS kernel's own wrapper, in segment 0070, just chains */
static int hooked(const Host *h)
{
    const u8 *v = h->cpu->m + 9*4; u32 seg = (u32)v[2] | (u32)v[3] << 8;
    return seg != 0xF000 && seg != 0x0070;
}
/* ev[] 的格式：位元 0-7 掃描碼（位元 7 = 放開）；10000h = 這是一般按鍵，低 16 位元是 AH:AL；
   20000h = 送出前多等一會兒。
   Entries of ev[]: bits 0-7 a scan code, bit 7 meaning release; 10000h marks an ordinary key with AH:AL in the low
   16 bits; 20000h waits longer before delivery. */
static int event(Host *h, u32 e)
{
    if (h->evt - h->evh >= 64) return 0;
    h->ev[h->evt++ % 64] = e; return 1;
}
/* 平常按鍵直接進佇列。程式接管 INT 9 時改排進 ev[]，跟在掃描碼後面，等程式真的把掃描碼交給 BIOS 才進佇列。
   Keys normally go straight to the queue.  When a program has hooked INT 9 they line up in ev[] behind their scan
   code, and reach the queue only if the program passes that code on to the BIOS. */
int hc_key(Host *h, u16 ax) { return hooked(h) || h->evh != h->evt ? event(h, 0x10000u | ax) : push(h, ax, 1); }
void hc_scan(Host *h, u8 scan, int down) { if (scan && hooked(h)) event(h, down == 1 ? scan : down == 3 ? scan | 0x20000u : down ? scan | 0x20080u : scan | 0x80u); }
/* Alt 旗標先設，字母等 40,000 個指令再送。FreeDOS EDIT 若在同一輪輪詢裡讀到兩者，放開 Alt 時會當成單獨按了
   Alt，把剛開的選單關掉。旗標由前端在按鍵送完後清除。
   Sets the Alt flag first and sends the letter 40,000 instructions later.  If FreeDOS EDIT finds both in one round of
   polling, it takes the release of Alt for Alt pressed alone and closes the menu it has just opened.  The frontend
   clears the flag once the key has been delivered. */
void hc_alt(Host *h, u16 ax)
{
    h->cpu->m[0x417] = 8;
    hc_scan(h, 0x38, 1);
    hc_scan(h, (u8)(ax >> 8), 3);
    if (h->evh == h->evt) h->evtime = h->cpu->total;
    event(h, (hooked(h) ? 0x10000u : 0x30000u) | ax);
    /* 有些程式會把最後放開的 Alt 當成單獨按 Alt，所以 Alt 先放、字母後放
       Some programs take an Alt released last for Alt alone, so it goes up before the letter */
    hc_scan(h, 0x38, 2);
    hc_scan(h, (u8)(ax >> 8), 0);
}
int  hc_waiting(const Host *h) { return h->evh != h->evt || h->qh != h->qt; }
/* 一次最多觸發一個 INT 9。掃描碼放在 60h 埠，然後像硬體一樣進入中斷；IF=0 時下次再試。
   Raises at most one INT 9 per call: the scan code goes to port 60h, then the interrupt is entered as the hardware
   would.  With IF=0 it tries again next time. */
void hc_pump(Host *h)
{
    u32 e;
    while (h->evh != h->evt) {
        e = h->ev[h->evh % 64];
        /* 給程式時間讀完上一個 / leave the program time to take the last one */
        if (h->cpu->total - h->evtime < (e & 0x20000 ? 40000u : 2000u)) return;
        if (e & 0x10000) { if (h->chained || !hooked(h)) push(h, (u16)e, 1); h->evh++; continue; }
        if (!h->cpu->iflag) return;
        h->port[0x60] = (u8)e; h->port[0x64] = 1;
        h->chained = 0; h->evtime = h->cpu->total; h->evh++;
        cpu_int(h->cpu, 9);
        return;
    }
}
int hc_text(Host *h, const u8 *s)
{
    u32 n = (u32)strlen((const char *)s);
    if (HC_QN - (h->qt - h->qh) < n) return 0; /* 整串放得下才放，不切斷中文字 / all or nothing */
    while (*s) push(h, *s++, 0);
    return 1;
}

/* 使用者按倒退鍵時，游標左邊若是雙位元組字的第二位元組，就送兩個倒退鍵。
   A user backspace after a double-byte character is delivered twice. */
static int two_bs(Host *h)
{
    int i = ROW*TP_COLS + COL;
    if (vid_kind(h) != VK_TEXT80) return 0;
    if (!h->smart_bs || !COL || i > TP_CELLS) return 0;
    tp_classify(h->tp, vid_text(h));
    return h->tp->kind[i-1] == K_TRAIL;
}

/* INT 16h。AH=00h/10h 讀鍵、01h/11h 看有沒有鍵、02h/12h 旗標、05h 塞入按鍵。idle 計算空手而回的次數，
   前端用它判斷程式是不是在閒等。
   INT 16h: AH=00h/10h read a key, 01h/11h test for one, 02h/12h shift flags, 05h store a key.  idle counts the times
   nothing was there, from which the frontend tells that the program is merely waiting. */
static void int16(Host *h)                  /* CF=1：還沒有鍵，BIOS 端再問 / retry */
{
    u16 k; int empty = h->qh == h->qt && !h->bs2;
    h->cpu->cf = 0;
    switch (RH(AX) & 0xEF) {
    case 0x00:
        if (empty) { h->idle++; h->cpu->cf = 1; return; }
        if (h->bs2) { h->bs2 = 0; RX(AX) = 0x0E08; return; }
        k = h->q[h->qh % HC_QN];
        if (k == 0x0E08 && h->q_user[h->qh % HC_QN] && two_bs(h)) h->bs2 = 1;
        h->qh++; RX(AX) = k; break;
    case 0x01:
        cpu_setflags(h->cpu, (cpu_flags(h->cpu) & ~0x40u) | (empty ? 0x40 : 0));
        if (empty) h->idle++;
        else RX(AX) = h->bs2 ? 0x0E08 : h->q[h->qh % HC_QN];
        break;
    case 0x02: if (RH(AX) == 0x12) RH(AX) = 0; RL(AX) = BDA[0x17]; break;
    case 0x05: RL(AX) = (u8)!push(h, RX(CX), 0); break;
    }
}

/* BIOS 的 0F nn 指令 / the BIOS's 0F nn opcodes */
/* 編號 1-3 是 8086tiny 原有的，其他是 tools/patch_bios.py 加進 BIOS 的。
   Numbers 1 to 3 come from 8086tiny; the others were put into the BIOS by tools/patch_bios.py. */
void cpu_host(Cpu *c, int n)
{
    Host *h = (Host *)c->host;
    u8 *p = c->sb[ES] + c->r[BX];
    switch (n) {
    case 1: host_rtc(h, p); break;
    case 2: case 3:
        RL(AX) = (u8)host_disk(h, RL(DX), n == 3, c->r[BP] | c->r[SI] << 16, p, c->r[AX]); break;
    case 0x09: h->chained = 1; break;    /* BIOS 的 INT 9 / the BIOS handler */
    case 0x10: vid_int10(h); break;
    case 0x16: int16(h); break;
    case 0x1A: {                         /* INT 1Ah AH=0；同原 BIOS 的算法 / as the BIOS worked it out */
        u8 t[38]; u32 v;
        host_rtc(h, t);
        if (t[36] != h->rtc[0] || t[37] != h->rtc[1] || t[0] != h->rtc[2]) {
            h->rtc[0] = t[36]; h->rtc[1] = t[37]; h->rtc[2] = t[0];
            h->ticks = (t[36] | (u32)t[37] << 8)*182/10000 + t[0]*182u/10;
        }
        v = h->ticks + t[4]*1092u + t[8]*65520u;
        RX(CX) = v >> 16; RX(DX) = v & 0xFFFF; RL(AX) = 0;
        break; }
    case 0x19: vid_boot(h); break;       /* 開機前 / just before booting */
    case 0x21: h->fs.returned = 1; break; /* hostfs.c 的巢狀呼叫返回 / back from its nested call */
    }                                    /* 0：原本送字到終端機，不需要 / 0 was the terminal */
}

/* INT 21h、2Fh 先問這裡。回傳 0 就照常交給 DOS。AX=6300h 是 DOS 詢問雙位元組前導範圍的標準方法，支援它的程式
   （例如 COMMAND.COM 的編輯列）就會整字處理中文。
   INT 21h and 2Fh are offered here first; 0 lets DOS have them.  AX=6300h is the standard way to ask for the double-byte
   lead ranges, and programs that use it then treat Chinese characters as a unit. */
int cpu_swi(Cpu *c, int n)
{
    static const u8 tab[4] = { 0xA1, 0xF9, 0, 0 };
    if (n == 0x2F) return hf_int2f((Host *)c->host);
    if (c->r[AX] != 0x6300) return hf_int21((Host *)c->host);
    /* 前導位元組表放在 F000:FF00 / the lead byte table */
    memcpy(c->m + 0xFFF00, tab, 4);
    cpu_setseg(c, DS, 0xF000); c->r[SI] = 0xFF00; ((u8 *)c->r)[0] = 0; c->cf = 0;
    ((Host *)c->host)->dbcs_asked++;
    return 1;
}

/* I/O 埠，行為照 8086tiny / I/O ports, behaving as in 8086tiny */
/* 讀一個埠。20h、40h 照 8086tiny 給假值；3DAh 是 CGA 狀態；60h、64h 是鍵盤。
   Reads one port.  20h and 40h return made-up values as in 8086tiny; 3DAh is the CGA status; 60h and 64h the keyboard. */
static u32 in8(Host *h, u32 p)
{
    u8 *io = h->port, *b = BDA; u32 v;
    if (p >= HC_PORTS) return 0xFF;
    io[0x20] = 0; io[0x42] = --io[0x40]; 
    /* 水平掃描每次讀都變，垂直掃描依指令數推算 / retrace: horizontal flips on every read, vertical by time */
    if (p == 0x3DA) {
        u32 d = h->cpu->total - h->frame0;
        if (d >= h->frame) { d = d < 2*h->frame ? d - h->frame : d % h->frame; h->frame0 = h->cpu->total - d; }
        io[p] = (u8)((~io[p] & 1) | (d < h->frame >> 4 ? 9 : 0));
    }
    if (p == 0x60) io[0x64] = 0;
    if (p == 0x3D5 && io[0x3D4] >> 1 == 7) { /* CRTC 游標位置 / cursor address */
        v = b[0x9E]*(u32)b[0x4A] + b[0x9D] + (b[0xAD] | (u32)b[0xAE] << 8);
        return io[0x3D4] & 1 ? v & 0xFF : v >> 8 & 0xFF;
    }
    return io[p];
}
/* 寫一個埠。CRTC（3D4h、3D5h）只處理顯示起點（暫存器 0Ch、0Dh）和游標位置（0Eh、0Fh），結果存在 BDA。
   Writes one port.  Of the CRTC (3D4h, 3D5h) only the display start (registers 0Ch, 0Dh) and the cursor (0Eh, 0Fh)
   matter; both end up in the BDA. */
static void out8(Host *h, u32 p, u32 v)
{
    u8 *io = h->port, *b = BDA; u32 a, o;
    if (p >= HC_PORTS) return;
    io[p] = (u8)v;
    if (p == 0x3D8 || p == 0x3D9) vid_ports(h, p, (u8)v);
    if (p == 0x61 || p == 0x43) h->pit_hilo = 0;
    if ((p == 0x40 || p == 0x42) && io[0x43] & 6) { h->pit_hilo ^= 1; b[0x69 + p - h->pit_hilo] = (u8)v; }
    if (p == 0x3D5 && io[0x3D4] >> 1 == 6) b[0xAD + !(io[0x3D4] & 1)] = (u8)v;
    if (p == 0x3D5 && io[0x3D4] >> 1 == 7 && b[0x4A]) {
        o = b[0xAD] | (u32)b[0xAE] << 8; a = b[0x9E]*(u32)b[0x4A] + b[0x9D] + o;
        a = (io[0x3D4] & 1 ? (a & 0xFF00) | (v & 0xFF) : (a & 0xFF) | (v & 0xFF) << 8) - o;
        b[0x9D] = (u8)(a % b[0x4A]); b[0x9E] = (u8)(a / b[0x4A]);
    }
}
u32 cpu_in(Cpu *c, u32 p, int w)
{
    Host *h = (Host *)c->host; u32 v = in8(h, p);
    return w ? v | in8(h, p+1) << 8 : v;
}
void cpu_out(Cpu *c, u32 p, u32 v, int w)
{
    out8((Host *)c->host, p, v & 0xFF);
    if (w) out8((Host *)c->host, p+1, v >> 8 & 0xFF);
}
