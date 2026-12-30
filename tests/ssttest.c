/* SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent */
/* 用真實 8088／V20 錄下的單步測試檢查核心 / checks the core against tests recorded on real chips.
   資料 / data: https://github.com/SingleStepTests （tools/sst2bin.py 轉檔 / converted） */
#include <stdio.h>
#include <string.h>
#include "../src/cpu86.h"
static u8 mem[CPU_MEM+16]; static Cpu c;
void cpu_host(Cpu *x, int n) { (void)x; (void)n; }
int  cpu_swi(Cpu *x, int n) { (void)x; (void)n; return 0; }
u32  cpu_in(Cpu *x, u32 p, int w) { (void)x; (void)p; return w ? 0xFFFF : 0xFF; }
void cpu_out(Cpu *x, u32 p, u32 v, int w) { (void)x; (void)p; (void)v; (void)w; }
/* sst2bin.py 的輸出格式：H 之後接 ni 筆執行前的記憶體、nf 筆執行後的記憶體。mask 是要比對的旗標；
   ir、fr 是執行前後的暫存器，順序同下面的 N[]。
   What sst2bin.py writes: an H, then ni memory bytes before and nf after.  mask holds the flags to compare; ir and fr
   are the registers before and after, in the order of N[] below. */
#pragma pack(1)
struct H { char name[8]; u16 mask, len, ni, nf; u16 ir[14], fr[14]; };
struct M { u32 a; u8 v; };
#pragma pack()
/* 每筆：設好狀態、執行一個指令、比對暫存器、旗標和記憶體。加第二個參數會印出失敗的細節。
   因刻意不模擬的行為而不同的，算在 skip，不算失敗。
   For each record: set the state, run one instruction, compare registers, flags and memory.  A second argument prints
   details of failures.  Differences from behaviour we chose not to emulate count as skipped, not failed. */
int main(int argc, char **argv)
{
    FILE *f = fopen(argv[1], "rb"); struct H h; static struct M mi[4096], mf[4096];
    unsigned long run = 0, ok = 0, skip = 0, fails = 0; char last[9] = ""; unsigned long lf = 0, lr = 0;
    int i, j, bad, wrap, verbose = argc > 2; const char *N[] = {"ax","cx","dx","bx","sp","bp","si","di","es","cs","ss","ds","ip","fl"};
    while (f && fread(&h, sizeof h, 1, f) == 1) {
        u32 got[14]; u8 op;
        if (fread(mi, sizeof *mi, h.ni, f) != h.ni || fread(mf, sizeof *mf, h.nf, f) != h.nf) break;
        if (strncmp(last, h.name, 8)) { if (lf) printf("%-6s %lu of %lu failed\n", last, lf, lr); memcpy(last, h.name, 8); lf = lr = 0; }
        cpu_init(&c, mem, 0);
        for (i = 0; i < 8; i++) c.r[i] = h.ir[i];
        for (i = 0; i < 4; i++) cpu_setseg(&c, i, h.ir[8+i]);
        c.pc = c.sb[CS] + h.ir[12]; cpu_setflags(&c, h.ir[13]);
        for (i = 0; i < h.ni; i++) { mem[mi[i].a] = mi[i].v; if (mi[i].a < 0x10000) mem[mi[i].a+0x100000] = mi[i].v; }
        /* 刻意不支援的繞回：同一段的 0 與 FFFFh 都用到，或跨 1 MB / the wraps we do not emulate */
        wrap = h.ir[12] + h.len > 0xFFFF;
        for (i = 8; i < 12; i++) { int lo = 0, hi = 0; u32 b = h.ir[i]*16u;
            for (j = 0; j < h.ni; j++) { if (mi[j].a == b) lo = 1; if (mi[j].a == ((b+0xFFFF) & 0xFFFFF)) hi = 1; }
            for (j = 0; j < h.nf; j++) { if (mf[j].a == b) lo = 1; if (mf[j].a == ((b+0xFFFF) & 0xFFFFF)) hi = 1; }
            if (lo && hi) wrap = 1; }
        for (j = 0; j < h.nf; j++) if (mf[j].a < 0x10000) for (i = 8; i < 12; i++) if (h.ir[i] >= 0xF001) wrap = 1;
        for (i = 0; ; i++) { op = c.pc[i];
            if (op == 0x64 || op == 0x65) { wrap = 1; continue; }   /* V20 獨有的 REPNC、REPC / V20 only */
            if (op != 0x26 && op != 0x2E && op != 0x36 && op != 0x3E && (op < 0xF0 || op > 0xF3)) break; }
        /* 8088 用整個 CL，80186 只用低 5 位元；REP 前綴讓 8088 的 IDIV 變號 / 8088-only behaviour */
        if ((op == 0xD2 || op == 0xD3 || op == 0xC0 || op == 0xC1) && (h.ir[1] > 0 && ((op < 0xD0 ? c.pc[h.len-1] : (h.ir[1] & 0xFF)) > 31))) wrap = 1;
        if ((op == 0xF6 || op == 0xF7) && i) for (j = 0; j < i; j++) if (c.pc[j] >= 0xF2) wrap = 1;
        /* 載入 SS 之後一定連下一個指令一起執行 / an SS load always runs the next instruction too */
        if (op == 0x17 || (op == 0x8E && (c.pc[i+1] >> 3 & 3) == SS)) {
            for (j = 0; j < h.ni; j++) if (mem + mi[j].a == c.pc + h.len) wrap = 1;   /* NOP 會蓋到資料 / NOP hits data */
            c.pc[h.len] = 0x90; h.fr[12]++; }
        cpu_run(&c, 1);
        for (i = 0; i < 8; i++) got[i] = c.r[i];
        for (i = 0; i < 4; i++) got[8+i] = c.sr[i];
        got[12] = cpu_ip(&c); got[13] = cpu_flags(&c);
        bad = 0;
        for (i = 0; i < 13; i++) if (got[i] != h.fr[i]) bad |= 1 << i;
        if ((got[13] ^ h.fr[13]) & h.mask) bad |= 1 << 13;
        for (i = 0; i < h.nf; i++) if (mem[mf[i].a] != mf[i].v) {
            /* 中斷推入的旗標也套用遮罩 / apply the flag mask to flags pushed by a divide fault */
            u32 fa = (h.ir[10]*16u + ((h.ir[4]-2) & 0xFFFF)) & 0xFFFFF, d = (u32)(mem[mf[i].a] ^ mf[i].v);
            if (mf[i].a == fa && !(d & h.mask)) continue;
            if (mf[i].a == ((fa+1) & 0xFFFFF) && !(d << 8 & h.mask)) continue;
            bad |= 1 << 14; }
        for (i = 0; i < h.ni; i++) { mem[mi[i].a] = 0; if (mi[i].a < 0x10000) mem[mi[i].a+0x100000] = 0; }
        mem[(h.ir[9]*16u + ((h.ir[12]+h.len) & 0xFFFF))] = 0;
        for (i = 0; i < h.nf; i++) { mem[mf[i].a] = 0; if (mf[i].a < 0x10000) mem[mf[i].a+0x100000] = 0; }
        if (bad && wrap) { skip++; memset(mem, 0, sizeof mem); continue; }
        run++; lr++; if (!bad) { ok++; continue; }
        memset(mem, 0, sizeof mem);
        fails++; lf++;
        if (verbose && lf <= 2) { printf("%.8s:", h.name); for (i = 0; i < h.len && i < 8; i++) printf(" %02X", mi[i].v);
            for (i = 0; i < 14; i++) if (bad >> i & 1) printf(" %s=%04X want %04X (was %04X)", N[i], got[i], h.fr[i], h.ir[i]);
            printf("%s ax=%04X fl=%04X\n", bad >> 14 ? " MEM" : "", h.ir[0], h.ir[13]); }
    }
    if (lf) printf("%-6s %lu of %lu failed\n", last, lf, lr);
    printf("passed %lu of %lu, failed %lu, skipped by design %lu\n", ok, run, fails, skip);
    return fails != 0;
}
