/* SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent */
/* 在 ARM 上把組語核心和 C 核心並排執行隨機程式，比對全部狀態。Makefile 把 C 核心改名成 c_* 連結進來
   Runs random code on the ARM core and the C core side by side and compares everything.  The Makefile links
   the C core in under the names c_* */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "../src/cpu86.h"
int c_cpu_run(Cpu *c, u32 n); void c_cpu_setflags(Cpu *c, u32 f); void c_cpu_init(Cpu *c, u8 *m, void *h); void c_cpu_setseg(Cpu *c, int s, u32 v);
#define SIZE (CPU_MEM + 0x20000)         /* 不繞回，所以後面多留一些 / nothing wraps, so leave room behind */
/* a、m1 給組語核心用，b、m2 給 C 核心用。log1、log2 是雜湊值，記錄每次呼叫主機的內容和時機。
   a and m1 belong to the assembly core, b and m2 to the C core.  log1 and log2 are hashes of every host call and when
   it was made. */
static u8 m1[SIZE], m2[SIZE]; static Cpu a, b;
static u32 seed = 1, log1, log2;
static u32 rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
#define LOG(x) (*(x == &a ? &log1 : &log2))
void cpu_host(Cpu *x, int n) { LOG(x) = LOG(x)*31 + (u32)n + x->total; x->r[AX] ^= (u32)n; }
int  cpu_swi(Cpu *x, int n) { LOG(x) = LOG(x)*31 + (u32)n + x->total; return n == 0x21; }
u32  cpu_in(Cpu *x, u32 p, int w) { LOG(x) = LOG(x)*31 + p; return w ? 0x1234 ^ p : (p ^ 0x5A) & 0xFF; }
void cpu_out(Cpu *x, u32 p, u32 v, int w) { LOG(x) = LOG(x)*31 + p + (w ? v & 0xFFFF : v & 0xFF); }
/* 每一回合：亂數填記憶體（指令就是亂數）、亂數設定暫存器，兩邊執行同樣多的指令後比對。
   Each round fills memory at random, so the code is random too, sets random registers, runs the same number of
   instructions on both cores and compares. */
int main(int argc, char **argv)
{
    long i, k, bad = 0, n = argc > 1 ? atol(argv[1]) : 200000; unsigned long long inst = 0;
    static const u16 segs[4] = { 0x0800, 0x1000, 0x1800, 0x2000 };
    for (i = 0; i < n && bad < 10; i++) {
        u32 s0 = seed, len; int e;
        if (i % 64 == 0) for (k = 0; k < 0x30000; k += 4) { u32 v = rnd(); memcpy(m1+k, &v, 4); }
        if (i % 64 == 0) memcpy(m2, m1, sizeof m1);
        cpu_init(&a, m1, 0); c_cpu_init(&b, m2, 0);
        for (k = 0; k < 8; k++) a.r[k] = b.r[k] = rnd() & (rnd() & 3 ? 0xFFFF : 0xFF);
        for (k = 0; k < 4; k++) { u32 s = segs[rnd() & 3]; cpu_setseg(&a, k, s); c_cpu_setseg(&b, k, s); }
        k = rnd() & 0xFFFF; a.pc = a.sb[CS] + k; b.pc = b.sb[CS] + k;
        k = rnd() & 0xED5; if (rnd() & 7) k &= ~0x100; cpu_setflags(&a, k); c_cpu_setflags(&b, k);
        a.tick = b.tick = 1000000 + rnd() % 200;   /* 計時中斷送達的時機可以差幾個指令，所以不測 / interrupts may land a few
                                                      instructions apart, so none here */ a.total = b.total = rnd();
        len = 1 + rnd() % (rnd() & 1 ? 8 : 300);
        for (k = 0; k < 3; k++) {
            int r1 = cpu_run(&a, len), r2 = c_cpu_run(&b, len);
            e = r1 != r2 || memcmp(a.r, b.r, sizeof a.r) || memcmp(a.sr, b.sr, sizeof a.sr) || a.pc - m1 != b.pc - m2 || a.total != b.total ||
                cpu_flags(&a) != cpu_flags(&b) || a.tick != b.tick || a.pending != b.pending || a.eds-m1 != b.eds-m2 ||
                a.ess-m1 != b.ess-m2 || log1 != log2;
            if (!e && a.pc - m1 >= 0 && !(i & 15)) e = memcmp(m1, m2, sizeof m1);
            if (a.tick < 100000 && b.tick < 100000) { e = 0; memcpy(m2, m1, sizeof m1); log2 = log1; break; }   /* 遇到 HLT / after HLT */
            if (e) break;
        }
        inst += a.total;
        if (e) {
            bad++; printf("case %ld seed %08X len %u: ip %05lX/%05lX total %u/%u flags %04X/%04X tick %d/%d trap %d/%d\n", i, s0, len,
                (long)(a.pc-m1), (long)(b.pc-m2), a.total, b.total, cpu_flags(&a), cpu_flags(&b), a.tick, b.tick, a.trap, b.trap);
            for (k = 0; k < 8; k++) if (a.r[k] != b.r[k]) printf("  r%ld %04X/%04X\n", k, a.r[k], b.r[k]);
            for (k = 0; k < SIZE; k++) if (m1[k] != m2[k]) { printf("  mem %05lX %02X/%02X\n", k, m1[k], m2[k]); break; }
            memcpy(m2, m1, sizeof m1); log1 = log2;
        }
    }
    printf("arm core against C core: %ld random programs, %ld differ\n", i, bad);
    return bad != 0;
}
