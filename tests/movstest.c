/* SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent */
/* 重疊的字串搬移：REP MOVSB/MOVSW 和逐次讀寫的參考結果比對。晶片測試資料不太會碰到重疊。
   Overlapping REP MOVSB/MOVSW against a plain one-element-at-a-time reference; the recorded
   chip tests hardly ever overlap. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/cpu86.h"
static u8 mem[CPU_MEM+16], ref[CPU_MEM+16]; static Cpu c;
void cpu_host(Cpu *x, int n) { (void)x; (void)n; }
int  cpu_swi(Cpu *x, int n) { (void)x; (void)n; return 0; }
u32  cpu_in(Cpu *x, u32 p, int w) { (void)x; (void)p; (void)w; return 0; }
void cpu_out(Cpu *x, u32 p, u32 v, int w) { (void)x; (void)p; (void)v; (void)w; }
/* ref 用最直接的方法逐一搬移，mem 交給核心執行一個 REP MOVS，然後比對記憶體、CX、SI。
   ref is moved the plain way, one element at a time; the core runs one REP MOVS on mem; then memory, CX and SI are
   compared. */
int main(void)
{
    int t, bad = 0;
    for (t = 0; t < 200000; t++) {
        int w = rand() & 1, df = rand() & 1, n = rand() % 40, es = rand() % 3, i, step = (df ? -1 : 1) << w;
        u32 si = 0x100 + rand() % 64, di = 0x100 + rand() % 64, s, d;
        for (i = 0; i < 0x300; i++) mem[0x20000+i] = ref[0x20000+i] = (u8)rand();
        s = 0x20000 + si; d = 0x20000 + es*16 + di;
        for (i = 0; i < n; i++) { u8 a = ref[s], b = ref[s+1]; ref[d] = a; if (w) ref[d+1] = b; s += step; d += step; }
        cpu_init(&c, mem, 0);
        cpu_setseg(&c, DS, 0x2000); cpu_setseg(&c, ES, 0x2000 + es);
        c.r[SI] = si; c.r[DI] = di; c.r[CX] = n; cpu_setflags(&c, df ? 0x400 : 0);
        cpu_jump(&c, 0x1000, 0); c.pc[0] = 0xF3; c.pc[1] = (u8)(0xA4 + w);
        cpu_run(&c, 1);
        if (memcmp(mem + 0x20000, ref + 0x20000, 0x300) || c.r[CX] || c.r[SI] != ((si + n*step) & 0xFFFF)) bad++;
    }
    printf("overlapping moves: %d of %d wrong\n", bad, t);
    return bad != 0;
}
