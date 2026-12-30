/* SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent */
/* 8086/80186 直譯核心，為沒有大快取的 ARM7 設計。
   8086/80186 interpreter written for an ARM7 with a small cache.

   快的原因 / Why it is fast
   - 每個 opcode 直接一個 case，暫存器對暫存器走最短路徑。One case per opcode,
     with the register-register form on the shortest path.
   - 旗標只存運算結果與進位向量，用到才算。Flags are kept as result + carry
     vector and only worked out when something reads them.
   - 計時器、段前綴的還原、單步都靠把倒數計數設為 0 離開內圈，一般指令不必檢查。
     Timer, end of a segment override and single step all leave the inner loop by
     zeroing its counter, so ordinary instructions test nothing.

   刻意的簡化 / Deliberate simplifications
   - 位移 FFFFh 的字組存取不繞回段首；位址不在 1 MB 繞回（等於 A20 開啟）。
     A word at offset FFFFh does not wrap in its segment; no wrap at 1 MB (A20 on).
   - 沒有 8087；ESC 指令只跳過。No 8087; ESC opcodes are skipped.
   - 0Fh 是主機呼叫，不是 POP CS。0Fh is the host call, not POP CS. */
#include <string.h>
#include "cpu86.h"

/* SX = 符號擴展。記憶體一律逐位元組存取：ARMv3 不能讀寫未對齊的字組，也沒有 16 位元指令。
   SX = sign extension.  Memory is always accessed by the byte: ARMv3 has neither unaligned nor 16-bit accesses. */
#define SX8(v)   ((s32)((u32)(v) << 24) >> 24)
#define SX16(v)  ((s32)((u32)(v) << 16) >> 16)
#define RD16(p)  ((u32)(p)[0] | (u32)(p)[1] << 8)
#define WR16(p,v) ((p)[0] = (u8)(v), (p)[1] = (u8)((v) >> 8))

/* 8 位元暫存器在 r[] 裡的位元組位置（little-endian）/ byte registers inside r[] */
#define RB(i)    (((i) & 3) << 2 | (i) >> 2)
#define R8(i)    (((u8 *)c->r)[RB(i)])
static const u8 rb[8] = { RB(0), RB(1), RB(2), RB(3), RB(4), RB(5), RB(6), RB(7) };
#define REG8(m)  (((u8 *)c->r)[rb[(m) >> 3 & 7]])
#define RM8(m)   (((u8 *)c->r)[rb[(m) & 7]])
#define REG16(m) (c->r[(m) >> 3 & 7])
#define RM16(m)  (c->r[(m) & 7])
#define AL       (((u8 *)c->r)[0])
#define AH       (((u8 *)c->r)[1])
#define CL       (((u8 *)c->r)[4])

/* ---------------------------------------------------------------- 旗標 / flags */
/* 從 res、aux 還原各個旗標（結果是 0 或 1）；LTX 是「有號小於」= SF 不等於 OF。
   Each flag worked out of res and aux, as 0 or 1; LTX is "signed less than", SF != OF. */
#define ZFX      (!((u32)c->res << 16))
#define SFX      (c->res < 0)
#define OFX      ((c->aux ^ c->aux << 1) >> 16 & 1)
#define LTX      (((u32)c->res >> 31) ^ OFX)
#define AFX      (c->aux >> 4 & 1)
/* 同位旗標：低 8 位元有偶數個 1 時為 1。0x9669 是 0-15 的同位表。res 的位元組 2 平常等於位元組 0 的符號
   擴展；和位元組 0 互斥或之後，cpu_setflags 就能獨立指定 PF 與 ZF。
   Parity: 1 for an even number of ones in the low byte; 0x9669 is the table for 0-15.  Byte 2 of res takes part
   so that cpu_setflags can choose PF and ZF independently. */
static int pfx(const Cpu *c)
{
    u32 v = ((u32)c->res ^ (u32)c->res >> 16) & 0xFF;
    v ^= v >> 4;
    return (int)(0x9669 >> (v & 15) & 1);
}
/* 組出 FLAGS 字組。位元 12-15 和位元 1 在 8086 上永遠是 1。
   Builds the FLAGS word.  Bits 12-15 and bit 1 always read as 1 on an 8086. */
u32 cpu_flags(const Cpu *c)
{
    return 0xF002 | c->cf | (u32)pfx(c) << 2 | AFX << 4 | (u32)ZFX << 6 | (u32)SFX << 7
         | c->tf << 8 | c->iflag << 9 | c->df << 10 | OFX << 11;
}
/* 反過來：由 FLAGS 造出一組會算出相同旗標的 res、aux。
   The reverse: makes up res and aux that yield the given flags. */
void cpu_setflags(Cpu *c, u32 f)
{
    u32 r = f & 0x40 ? 0 : 0x100;
    if (!(f & 4)) r |= 0x10000;
    if (f & 0x80) r |= 0x80000000u;
    c->res = (s32)r;
    c->cf = f & 1;
    c->aux = (f & 0x10) | (f >> 11 & 1) << 15;
    c->tf = f >> 8 & 1; c->iflag = f >> 9 & 1; c->df = f >> 10 & 1;
}
/* 只換掉部分旗標 / replace some of the arithmetic flags */
static void put_cf_of(Cpu *c, u32 cf, u32 of) { c->cf = cf; c->aux = (c->aux & 0x10) | of << 15; }

/* 邏輯運算：CF、OF、AF 清為 0，其餘看結果。/ Logic operations clear CF, OF and AF; the rest follows the result. */
#define LOGIC16(t) (c->res = SX16(t), c->aux = 0, c->cf = 0)
#define LOGIC8(t)  (c->res = SX8(t),  c->aux = 0, c->cf = 0)
/* 8 位元的進位向量左移 8，讓 OF 落在和 16 位元相同的位置；AF 另外放回位元 4。
   The 8-bit carry vector is shifted by 8 so that OF sits where it does for 16 bits; AF goes back to bit 4. */
#define AUX8(x)    ((x) << 8 | ((x) & 0x10))

/* 每個運算：a = 目的、b = 來源、t = 結果 / a = destination, b = source, t = result */
#define ADD16 { t = a+b; c->cf = t >> 16; c->aux = a^b^t; c->res = SX16(t); }
#define ADC16 { t = a+b+c->cf; c->cf = t >> 16; c->aux = a^b^t; c->res = SX16(t); }
#define SUB16 { t = a-b; c->cf = t >> 31; c->aux = a^b^t; c->res = SX16(t); }
#define SBB16 { t = a-b-c->cf; c->cf = t >> 31; c->aux = a^b^t; c->res = SX16(t); }
#define AND16 { t = a&b; LOGIC16(t); }
#define OR16  { t = a|b; LOGIC16(t); }
#define XOR16 { t = a^b; LOGIC16(t); }
#define ADD8  { t = a+b; c->cf = t >> 8; b ^= a^t; c->aux = AUX8(b); c->res = SX8(t); }
#define ADC8  { t = a+b+c->cf; c->cf = t >> 8; b ^= a^t; c->aux = AUX8(b); c->res = SX8(t); }
#define SUB8  { t = a-b; c->cf = t >> 31; b ^= a^t; c->aux = AUX8(b); c->res = SX8(t); }
#define SBB8  { t = a-b-c->cf; c->cf = t >> 31; b ^= a^t; c->aux = AUX8(b); c->res = SX8(t); }
#define AND8  { t = a&b; LOGIC8(t); }
#define OR8   { t = a|b; LOGIC8(t); }
#define XOR8  { t = a^b; LOGIC8(t); }

/* ------------------------------------------------------- 位址與堆疊 / addresses, stack */
/* ModRM 之後的位移長度 / displacement length after ModRM */
#define DLEN(m)  ((m) < 0x40 ? ((m) & 7) == 6 ? 2 : 0 : (m) < 0x80 ? 1 : 2)
/* 有效位址的位移部分，只給 LEA 用。/ The offset part of an effective address, for LEA only. */
static u32 ea_off(const Cpu *c, u32 m, const u8 *pc)
{
    u32 o;
    switch (m & 7) {
    case 0: o = c->r[BX] + c->r[SI]; break;
    case 1: o = c->r[BX] + c->r[DI]; break;
    case 2: o = c->r[BP] + c->r[SI]; break;
    case 3: o = c->r[BP] + c->r[DI]; break;
    case 4: o = c->r[SI]; break;
    case 5: o = c->r[DI]; break;
    case 6: if (m < 0x40) return RD16(pc); o = c->r[BP]; break;
    default: o = c->r[BX]; break;
    }
    if (m >= 0x80) o += RD16(pc); else if (m >= 0x40) o += (u32)(s32)(s8)*pc;
    return o & 0xFFFF;
}
/* 回傳運算元的指標 / pointer to the memory operand */
static u8 *ea(const Cpu *c, u32 m, const u8 *pc)
{
    u32 o;
    switch ((m & 7) | (m >> 3 & 0x18)) {
#define DISP(n, b, s) \
    case n:    o = b; return c->s + (o & 0xFFFF); \
    case n+8:  o = b + (u32)(s32)(s8)*pc; return c->s + (o & 0xFFFF); \
    case n+16: o = b + RD16(pc); return c->s + (o & 0xFFFF);
    DISP(0, c->r[BX] + c->r[SI], eds)
    DISP(1, c->r[BX] + c->r[DI], eds)
    DISP(2, c->r[BP] + c->r[SI], ess)
    DISP(3, c->r[BP] + c->r[DI], ess)
    DISP(4, c->r[SI], eds)
    DISP(5, c->r[DI], eds)
    case 6:  return c->eds + RD16(pc);
    case 14: o = c->r[BP] + (u32)(s32)(s8)*pc; return c->ess + (o & 0xFFFF);
    case 22: o = c->r[BP] + RD16(pc); return c->ess + (o & 0xFFFF);
    DISP(7, c->r[BX], eds)
    }
    return c->m;                         /* 不會到這裡 / not reached */
}
/* 堆疊操作。v 先求值再改 SP，所以 PUSH(c->r[SP]) 之類的寫法是安全的。
   Stack operations.  v is evaluated before SP changes, which makes PUSH(c->r[SP]) safe. */
#define PUSH(v) { u32 sp_ = (c->r[SP] - 2) & 0xFFFF, v_ = (v); u8 *q_ = c->sb[SS] + sp_; \
                  c->r[SP] = sp_; WR16(q_, v_); }
#define POP(d)  { u32 sp_ = c->r[SP]; u8 *q_ = c->sb[SS] + sp_; \
                  c->r[SP] = (sp_ + 2) & 0xFFFF; d = RD16(q_); }

void cpu_setseg(Cpu *c, int s, u32 v)
{
    u8 *p = c->m + (v << 4);
    c->sr[s] = v; c->sb[s] = p;
    if (s == DS) c->eds = p; else if (s == SS) c->ess = p;
}
u32  cpu_ip(const Cpu *c) { return (u32)(c->pc - c->sb[CS]) & 0xFFFF; }
void cpu_jump(Cpu *c, u32 cs, u32 ip) { cpu_setseg(c, CS, cs); c->pc = c->sb[CS] + ip; }
void cpu_int(Cpu *c, int n)
{
    u8 *v = c->m + (n & 0xFF)*4;
    PUSH(cpu_flags(c)) PUSH(c->sr[CS]) PUSH(cpu_ip(c))
    c->tf = c->iflag = 0;
    cpu_jump(c, RD16(v+2), RD16(v));
}
void cpu_init(Cpu *c, u8 *mem, void *host)
{
    int i;
    memset(c, 0, sizeof *c);
    c->m = mem; c->host = host; c->tick = CPU_TICK;
    for (i = 0; i < 4; i++) cpu_setseg(c, i, 0);
    cpu_setflags(c, 0);
}

/* ---------------------------------------------- 較少用或較長的指令 / longer instructions */
/* D0-D3、C0、C1。n 已遮成 0-31 / count already masked to 0-31 */
/* 依 op（ModRM 的 reg 欄位）做 ROL ROR RCL RCR SHL SHR SAL SAR，回傳新值並設定旗標。旋轉只動 CF、OF。
   op is the reg field of ModRM: ROL ROR RCL RCR SHL SHR SAL SAR.  Returns the new value and sets the flags; the
   rotates touch only CF and OF. */
static u32 shift(Cpu *c, u32 op, u32 v, u32 n, int w)
{
    u32 bits = w ? 16 : 8, top = w ? 0x8000 : 0x80, mask = w ? 0xFFFF : 0xFF, t, k;
    if (!n) return v;
    switch (op & 7) {
    case 0: k = n & (bits-1); v = (v << k | v >> (bits-k)) & mask;
            put_cf_of(c, v & 1, (v >> (bits-1) ^ v) & 1); return v;
    case 1: k = n & (bits-1); v = (v >> k | v << (bits-k)) & mask;
            put_cf_of(c, v >> (bits-1), (v >> (bits-1) ^ v >> (bits-2)) & 1); return v;
    case 2: for (k = n % (bits+1); k; k--) { t = v << 1 | c->cf; c->cf = t >> bits; v = t & mask; }
            put_cf_of(c, c->cf, v >> (bits-1) ^ c->cf); return v;
    case 3: for (k = n % (bits+1); k; k--) { t = v & 1; v = v >> 1 | c->cf << (bits-1); c->cf = t; }
            put_cf_of(c, c->cf, (v >> (bits-1) ^ v >> (bits-2)) & 1); return v;
    case 4: case 6:
            t = n > bits ? 0 : v << n; k = t >> bits & 1; t &= mask; c->aux = 0;
            put_cf_of(c, k, t >> (bits-1) ^ k); c->aux |= t & 0x10; break;
    case 5: t = v >> (n-1); k = t & 1; t >>= 1;
            c->aux = 0; put_cf_of(c, k, n == 1 && v & top ? 1 : 0); break;
    default: if (v & top) v |= ~mask;
            t = (u32)((s32)v >> (n-1)); k = t & 1; t = (u32)((s32)t >> 1) & mask;
            c->aux = 0; put_cf_of(c, k, 0); break;
    }
    c->res = w ? SX16(t) : SX8(t);
    return t;
}
/* 0 = 除法錯誤 / 0 = divide error */
/* F6、F7 的 /4-/7：MUL IMUL DIV IDIV。乘法的 CF = OF = 高半部放了有意義的值。
   F6 and F7, /4 to /7: MUL IMUL DIV IDIV.  A multiply sets CF = OF when the upper half is significant. */
static int muldiv(Cpu *c, u32 op, u32 b, int w)
{
    u32 t, q; s32 n, d, sq;
    switch (op) {
    case 4: if (w) { t = c->r[AX]*b; c->r[AX] = t & 0xFFFF; c->r[DX] = t >> 16; q = t >> 16 != 0; }
            else   { t = AL*b; c->r[AX] = t; q = t >> 8 != 0; }
            put_cf_of(c, q, q); return 1;
    case 5: if (w) { n = SX16(c->r[AX])*SX16(b); c->r[AX] = (u32)n & 0xFFFF; c->r[DX] = (u32)n >> 16; q = n != SX16(n); }
            else   { n = SX8(AL)*SX8(b); c->r[AX] = (u32)n & 0xFFFF; q = n != SX8(n); }
            put_cf_of(c, q, q); return 1;
    case 6: if (!b) return 0;
            if (w) { t = c->r[DX] << 16 | c->r[AX]; q = t/b; if (q > 0xFFFF) return 0; c->r[AX] = q; c->r[DX] = t - q*b; }
            else   { t = c->r[AX]; q = t/b; if (q > 0xFF) return 0; c->r[AX] = q | (t - q*b) << 8; }
            return 1;
    default: if (!b) return 0;            /* 商的範圍對稱，和 8086 相同 / symmetric range, as on the 8086 */
            if (w) { n = (s32)(c->r[DX] << 16 | c->r[AX]); d = SX16(b); if ((u32)n == 0x80000000u) return 0;
                     sq = n/d; if (sq > 0x7FFF || sq < -0x7FFF) return 0;
                     c->r[AX] = (u32)sq & 0xFFFF; c->r[DX] = (u32)(n - sq*d) & 0xFFFF; }
            else   { n = SX16(c->r[AX]); d = SX8(b); sq = n/d; if (sq > 0x7F || sq < -0x7F) return 0;
                     c->r[AX] = ((u32)sq & 0xFF) | ((u32)(n - sq*d) & 0xFF) << 8; }
            return 1;
    }
}
/* 加減法之後的十進位調整；hi 的門檻隨 AF 改變是真實 8088 的行為（由晶片測試得知）。
   Decimal adjust after add or subtract.  The threshold hi depending on AF is what a real 8088 does, as the
   chip tests show. */
static void daa_das(Cpu *c, int sub)
{
    u32 al = AL, t = al, cf = c->cf, af = AFX, hi = af ? 0x9F : 0x99;
    if ((al & 15) > 9 || af) { t += sub ? (u32)-6 : 6; af = 1; }
    if (al > hi || cf)       { t += sub ? (u32)-0x60 : 0x60; cf = 1; }
    AL = (u8)t; c->res = SX8(t); c->cf = cf; c->aux = af << 4;
}
static void aaa_aas(Cpu *c, int sub)
{
    if ((AL & 15) > 9 || AFX) {
        AL = (u8)(sub ? AL-6 : AL+6); AH = (u8)(sub ? AH-1 : AH+1); c->cf = 1; c->aux = 0x10;
    } else { c->cf = 0; c->aux = 0; }
    AL &= 15;
}
/* 字串指令；rep: 0 無、1 REP/REPE、2 REPNE / string instructions */
/* REP 版一次做完，不會被中斷打斷。能確定不重疊、不繞回時用 memmove／memset，否則一個一個來，順序和真機相同。
   CMPS、SCAS 只有最後一次比較會影響旗標，所以迴圈裡只比相等，結束後才算一次。
   A repeated instruction runs to its end without interruption.  Where nothing overlaps or wraps, memmove and memset
   do the work; otherwise element by element, in the order of the real chip.  Only the last comparison of CMPS and
   SCAS shows in the flags, so the loop tests equality and the flags are worked out once at the end. */
static void string_op(Cpu *c, u32 op, int rep)
{
    int w = op & 1; u32 n = rep ? c->r[CX] : 1, si = c->r[SI], di = c->r[DI], a, b, t;
    u32 d = c->df ? (w ? 0xFFFE : 0xFFFF) : (u32)w+1, len = n << w;
    u8 *s = c->eds, *e = c->sb[ES], *q;
#define STEP(x) x = (x + d) & 0xFFFF
    if (!n) return;
    switch (op) {
    case 0xA4: case 0xA5: /* MOVSB、MOVSW */
        if (!c->df && si + len <= 0x10000 && di + len <= 0x10000 && (e+di <= s+si || e+di >= s+si+len)) {
            memmove(e+di, s+si, len); si += len; di += len; n = 0;
        } else for (; n; n--) {        /* 可能重疊：先讀完再寫 / may overlap: read all, then write */
            a = s[si]; b = s[si+1]; e[di] = (u8)a; if (w) e[di+1] = (u8)b; STEP(si); STEP(di); }
        break;
    case 0xAA: case 0xAB: /* STOSB、STOSW */
        if (!c->df && di + len <= 0x10000) {
            q = e+di; di += len;
            if (!w || AL == AH) memset(q, AL, len); else for (; n; n--, q += 2) WR16(q, c->r[AX]);
            n = 0;
        } else for (; n; n--) { e[di] = AL; if (w) e[di+1] = AH; STEP(di); }
        break;
    case 0xAC: case 0xAD: /* LODSB、LODSW */
        for (; n; n--) { AL = s[si]; if (w) AH = s[si+1]; STEP(si); }
        break;
    case 0xA6: case 0xA7: case 0xAE: case 0xAF: /* CMPSB、CMPSW、SCASB、SCASW */
        do {
            if (op < 0xA8) { a = w ? RD16(s+si) : s[si]; STEP(si); } else a = w ? c->r[AX] : AL;
            b = w ? RD16(e+di) : e[di]; STEP(di);
            n--;
        } while (n && (a == b) == (rep == 1));
        if (w) SUB16 else SUB8
        break;
    case 0x6C: case 0x6D: /* INSB、INSW */
        for (; n; n--) { t = cpu_in(c, c->r[DX], w); e[di] = (u8)t; if (w) e[di+1] = (u8)(t >> 8); STEP(di); }
        break;
    case 0x6E: case 0x6F: /* OUTSB、OUTSW */
        for (; n; n--) { cpu_out(c, c->r[DX], w ? RD16(s+si) : s[si], w); STEP(si); }
        break;
    }
    c->r[SI] = si & 0xFFFF; c->r[DI] = di & 0xFFFF;
    if (rep) c->r[CX] = n;
}

/* ------------------------------------------------------------ 主迴圈 / the main loop */
/* FETCH16 讀 16 位元立即數；MEMP()、MEMQ 算出記憶體運算元的指標 p，並跳過位移；SYNC 在呼叫主機之前把
   pc 和指令數寫回 Cpu；JREL 相對跳躍，IP 在 64 KB 內繞回；JCC 是條件跳躍（自帶 break）。
   FETCH16 reads an immediate word.  MEMP() and MEMQ set p to the memory operand and step over the displacement.
   SYNC writes pc and the instruction count back to Cpu before the host is called.  JREL is a relative jump, with IP
   wrapping at 64 KB.  JCC is a conditional jump, break included. */
#define FETCH16(v) { v = RD16(pc); pc += 2; }
#define MEMP()     (p = ea(c, m, pc), pc += DLEN(m), p)
#define MEMQ       p = ea(c, m, pc), pc += DLEN(m)
#define LEAVE      { left += n; n = 0; } /* 這個指令之後離開內圈 / leave after this instruction */
#define SYNC       { c->pc = pc; c->total += (u32)(start - left - n); start = left + n; }
/* 載入 SS 之後不可中斷：在最後一個指令時多做一個，先還原段前綴
   No interrupt right after an SS load: when it comes last, run one more, with any override undone */
#define ONEMORE    if (!n && !left) { if (c->trap & 1) { c->eds = c->sb[DS]; c->ess = c->sb[SS]; c->trap &= ~1; } n = 1; start++; }
#define JREL(d)    { u8 *cb_ = c->sb[CS]; pc = cb_ + ((u32)(pc - cb_ + (d)) & 0xFFFF); }
#define JCC(x)     { s32 d_ = (s8)*pc++; if (x) JREL(d_) } break;

/* op r/m,reg 與 op reg,r/m，8 和 16 位元，以及 AL/AX,imm / the six forms of an ALU operation */
#define ALU(base, OP, W) \
    case base+0: m = *pc++; b = REG8(m); \
        if (m >= 0xC0) { u8 *g = &RM8(m); a = *g; OP##8 if (W) *g = (u8)t; } \
        else { MEMQ; a = *p; OP##8 if (W) *p = (u8)t; } break; \
    case base+1: m = *pc++; b = REG16(m); \
        if (m >= 0xC0) { u32 *g = &RM16(m); a = *g; OP##16 if (W) *g = t & 0xFFFF; } \
        else { MEMQ; a = RD16(p); OP##16 if (W) WR16(p, t); } break; \
    case base+2: { u8 *g; m = *pc++; b = m >= 0xC0 ? RM8(m) : *MEMP(); g = &REG8(m); a = *g; OP##8 if (W) *g = (u8)t; } break; \
    case base+3: { u32 *g; m = *pc++; if (m >= 0xC0) b = RM16(m); else { MEMQ; b = RD16(p); } \
        g = &REG16(m); a = *g; OP##16 if (W) *g = t & 0xFFFF; } break; \
    case base+4: b = *pc++; a = AL; OP##8 if (W) AL = (u8)t; break; \
    case base+5: FETCH16(b) a = c->r[AX]; OP##16 if (W) c->r[AX] = t & 0xFFFF; break;

/* opcode 低 3 位元是暫存器編號的指令，用巨集各展開 8 個 case。
   Instructions with the register in the low 3 bits of the opcode, expanded into 8 cases each. */
#define EACH8(X, b) X(b,0) X(b,1) X(b,2) X(b,3) X(b,4) X(b,5) X(b,6) X(b,7)
#define INC_R(o,i)  case o+i: a = c->r[i]; t = a+1; c->aux = a^1^t; c->res = SX16(t); c->r[i] = t & 0xFFFF; break;
#define DEC_R(o,i)  case o+i: a = c->r[i]; t = a-1; c->aux = a^1^t; c->res = SX16(t); c->r[i] = t & 0xFFFF; break;
#define PUSH_R(o,i) case o+i: PUSH(c->r[i]) break;
#define POP_R(o,i)  case o+i: POP(c->r[i]) break;
#define XCHG_R(o,i) case o+i: t = c->r[i]; c->r[i] = c->r[AX]; c->r[AX] = t; break;
#define MOV_R8(o,i) case o+i: R8(i) = *pc++; break;
#define MOV_R16(o,i) case o+i: FETCH16(c->r[i]) break;

/* 執行 n 個指令的內圈。left/n：n 是內圈倒數，left 是離開時還沒執行的部分。
   The inner loop.  n counts down; LEAVE moves what is not yet done into left. */
static s32 run(Cpu *c, s32 n)
{
    u8 *pc = c->pc, *p;
    u32 m, a, b, t, op;
    s32 left = 0, start = n;
    do {
        n--;
        op = *pc++;
    again:
        switch (op) {
        /* 00-3F：八種運算各六種形式。CMP 就是不寫回的 SUB。
           00-3F: eight operations in six forms each.  CMP is a SUB that is not written back. */
        ALU(0x00, ADD, 1) ALU(0x08, OR,  1) ALU(0x10, ADC, 1) ALU(0x18, SBB, 1)
        ALU(0x20, AND, 1) ALU(0x28, SUB, 1) ALU(0x30, XOR, 1) ALU(0x38, SUB, 0)
        case 0x06: /* PUSH ES */ PUSH(c->sr[ES]) break;
        case 0x0E: /* PUSH CS */ PUSH(c->sr[CS]) break;
        case 0x16: /* PUSH SS */ PUSH(c->sr[SS]) break;
        case 0x1E: /* PUSH DS */ PUSH(c->sr[DS]) break;
        case 0x07: /* POP ES */ POP(t) cpu_setseg(c, ES, t); break;
        case 0x1F: /* POP DS */ POP(t) cpu_setseg(c, DS, t); break;
        case 0x17: /* POP SS */ POP(t) cpu_setseg(c, SS, t); ONEMORE break;
        case 0x0F: /* HOST i8 */ t = *pc++; SYNC cpu_host(c, (int)t); pc = c->pc; break;
        case 0x27: /* DAA */ daa_das(c, 0); break;
        case 0x2F: /* DAS */ daa_das(c, 1); break;
        case 0x37: /* AAA */ aaa_aas(c, 0); break;
        case 0x3F: /* AAS */ aaa_aas(c, 1); break;
        /* 段前綴：換掉有效基底，下一個指令後離開內圈還原
           Segment override: swap the effective bases, restore after the next instruction */
        case 0x26: /* ES: */ t = ES; goto over;
        case 0x2E: /* CS: */ t = CS; goto over;
        case 0x36: /* SS: */ t = SS; goto over;
        case 0x3E: /* DS: */ t = DS;
        over:
            c->eds = c->ess = c->sb[t];
            if (!(c->trap & 1)) { c->trap |= 1; LEAVE }
            op = *pc++; goto again;
        EACH8(INC_R, 0x40) EACH8(DEC_R, 0x48)
        PUSH_R(0x50,0) PUSH_R(0x50,1) PUSH_R(0x50,2) PUSH_R(0x50,3) PUSH_R(0x50,5) PUSH_R(0x50,6) PUSH_R(0x50,7)
        case 0x54: /* PUSH SP */ PUSH(c->r[SP] - 2) break;  /* 8086、80186 推入減過的 SP / pushes the new SP */
        EACH8(POP_R, 0x58)
        case 0x60: /* PUSHA */ t = c->r[SP]; PUSH(c->r[AX]) PUSH(c->r[CX]) PUSH(c->r[DX]) PUSH(c->r[BX])
                   PUSH(t) PUSH(c->r[BP]) PUSH(c->r[SI]) PUSH(c->r[DI]) break;
        case 0x61: /* POPA */ POP(c->r[DI]) POP(c->r[SI]) POP(c->r[BP]) POP(t) POP(c->r[BX]) POP(c->r[DX]) POP(c->r[CX]) POP(c->r[AX]) break;
        case 0x62: /* BOUND */ m = *pc++; MEMQ; { s32 i = SX16(REG16(m)); /* BOUND */
                   if (i < SX16(RD16(p)) || i > SX16(RD16(p+2))) { c->pc = pc; cpu_int(c, 5); pc = c->pc; } } break;
        case 0x68: /* PUSH i16 */ FETCH16(t) PUSH(t) break;
        case 0x6A: /* PUSH i8 */ t = (u32)(s32)(s8)*pc++; PUSH(t) break;
        case 0x69: case 0x6B: /* IMUL r16,r/m16,i16、IMUL r16,r/m16,i8 */ m = *pc++; if (m >= 0xC0) a = RM16(m); else { MEMQ; a = RD16(p); }
                   if (op == 0x69) FETCH16(b) else b = (u32)(s32)(s8)*pc++;
                   { s32 v = SX16(a)*SX16(b); REG16(m) = (u32)v & 0xFFFF; a = v != SX16(v); put_cf_of(c, a, a); } break;
        case 0x6C: case 0x6D: case 0x6E: case 0x6F: /* INSB、INSW、OUTSB、OUTSW */
        case 0xA6: case 0xA7: case 0xAE: case 0xAF: /* CMPSB、CMPSW、SCASB、SCASW */ string_op(c, op, 0); break;
        case 0x70: JCC(OFX)        case 0x71: JCC(!OFX)
        case 0x72: JCC(c->cf)      case 0x73: JCC(!c->cf)
        case 0x74: JCC(ZFX)        case 0x75: JCC(!ZFX)
        case 0x76: JCC(c->cf || ZFX) case 0x77: JCC(!c->cf && !ZFX)
        case 0x78: JCC(SFX)        case 0x79: JCC(!SFX)
        case 0x7A: JCC(pfx(c))     case 0x7B: JCC(!pfx(c))
        case 0x7C: JCC(LTX)        case 0x7D: JCC(!LTX)
        case 0x7E: JCC(ZFX || LTX) case 0x7F: JCC(!ZFX && !LTX)
/* 80-83：運算種類在 ModRM 的 reg 欄位。CMP（default）不寫回，用 goto next 跳過。
   80-83: the reg field of ModRM selects the operation.  CMP, the default, skips the write with goto next. */
#define GROUP1(OPW, W) switch (m >> 3 & 7) { case 0: ADD##OPW break; case 1: OR##OPW break; case 2: ADC##OPW break; \
            case 3: SBB##OPW break; case 4: AND##OPW break; case 5: SUB##OPW break; case 6: XOR##OPW break; default: SUB##OPW W }
        case 0x80: case 0x82: /* grp1 r/m8,i8 */ m = *pc++; p = m >= 0xC0 ? &RM8(m) : MEMP(); b = *pc++; a = *p;
                   GROUP1(8, goto next;) *p = (u8)t; break;
        case 0x81: case 0x83: /* grp1 r/m16,i16、grp1 r/m16,i8 */ m = *pc++;
                   if (m >= 0xC0) { u32 *g = &RM16(m); a = *g;
                       if (op == 0x81) FETCH16(b) else b = (u32)(s32)(s8)*pc++ & 0xFFFF;
                       GROUP1(16, goto next;) *g = t & 0xFFFF; }
                   else { MEMQ; a = RD16(p);
                       if (op == 0x81) FETCH16(b) else b = (u32)(s32)(s8)*pc++ & 0xFFFF;
                       GROUP1(16, goto next;) WR16(p, t); }
                   break;
        /* 84-8F：TEST、XCHG、MOV、LEA。m 是 ModRM 位元組，p 是記憶體運算元。
           84-8F: TEST, XCHG, MOV and LEA.  m is the ModRM byte, p the memory operand. */
        case 0x84: /* TEST r/m8,r8 */ m = *pc++; b = REG8(m); a = m >= 0xC0 ? RM8(m) : *MEMP(); AND8 break;
        case 0x85: /* TEST r/m16,r16 */ m = *pc++; b = REG16(m); if (m >= 0xC0) a = RM16(m); else { MEMQ; a = RD16(p); } AND16 break;
        case 0x86: /* XCHG r/m8,r8 */ { u8 *g; m = *pc++; g = &REG8(m); p = m >= 0xC0 ? &RM8(m) : MEMP(); t = *g; *g = *p; *p = (u8)t; } break;
        case 0x87: /* XCHG r/m16,r16 */ { u32 *g; m = *pc++; g = &REG16(m); t = *g;
                   if (m >= 0xC0) { *g = RM16(m); RM16(m) = t; } else { MEMQ; *g = RD16(p); WR16(p, t); } } break;
        case 0x88: /* MOV r/m8,r8 */ m = *pc++; if (m >= 0xC0) RM8(m) = REG8(m); else { MEMQ; *p = REG8(m); } break;
        case 0x89: /* MOV r/m16,r16 */ m = *pc++; t = REG16(m); if (m >= 0xC0) RM16(m) = t; else { MEMQ; WR16(p, t); } break;
        case 0x8A: /* MOV r8,r/m8 */ m = *pc++; if (m >= 0xC0) REG8(m) = RM8(m); else { MEMQ; REG8(m) = *p; } break;
        case 0x8B: /* MOV r16,r/m16 */ m = *pc++; if (m >= 0xC0) REG16(m) = RM16(m); else { MEMQ; REG16(m) = RD16(p); } break;
        case 0x8C: /* MOV r/m16,sreg */ m = *pc++; t = c->sr[m >> 3 & 3]; if (m >= 0xC0) RM16(m) = t; else { MEMQ; WR16(p, t); } break;
        case 0x8D: /* LEA r16,m */ m = *pc++; if (m < 0xC0) { REG16(m) = ea_off(c, m, pc); pc += DLEN(m); } break;
        case 0x8E: /* MOV sreg,r/m16 */ m = *pc++; if (m >= 0xC0) t = RM16(m); else { MEMQ; t = RD16(p); }
                   if ((m >> 3 & 3) == CS) { t &= 0xFFFF; a = (u32)(pc - c->sb[CS]) & 0xFFFF; cpu_setseg(c, CS, t); pc = c->sb[CS] + a; break; }
                   cpu_setseg(c, (int)(m >> 3 & 3), t);
                   /* MOV SS 之後不可中斷 / no interrupt right after MOV SS */
                   if ((m >> 3 & 3) == SS) { ONEMORE } break;
        case 0x8F: /* POP r/m16 */ m = *pc++; POP(t) if (m >= 0xC0) RM16(m) = t; else { MEMQ; WR16(p, t); } break;
        /* 90-9F：XCHG AX、CBW、CWD、遠程呼叫、旗標。90h（NOP）就是 XCHG AX,AX。POPF 設了 TF 時要離開內圈，
           下一個指令之後才會產生單步中斷；SAHF 只改低 8 位元的旗標，所以要保住 OF、TF、IF、DF。
           90-9F: XCHG with AX, CBW, CWD, far CALL, flags; 90h, NOP, is XCHG AX,AX.  When POPF sets TF the inner loop is left, and
           the trap comes after the next instruction.  SAHF changes only the low 8 flags, so OF, TF, IF and DF are kept. */
        EACH8(XCHG_R, 0x90)
        case 0x98: /* CBW */ c->r[AX] = (u32)SX8(AL) & 0xFFFF; break;
        case 0x99: /* CWD */ c->r[DX] = c->r[AX] & 0x8000 ? 0xFFFF : 0; break;
        case 0x9A: /* CALL far */ FETCH16(a) FETCH16(b) PUSH(c->sr[CS]) PUSH((u32)(pc - c->sb[CS]))
                   cpu_setseg(c, CS, b); pc = c->sb[CS] + a; break;
        case 0x9B: /* WAIT */ break;
        case 0x9C: /* PUSHF */ PUSH(cpu_flags(c)) break;
        case 0x9D: /* POPF */ POP(t) cpu_setflags(c, t); if (c->tf) { c->trap |= 2; LEAVE } break;
        case 0x9E: /* SAHF */ a = c->aux & 0x18000; t = c->tf | c->iflag << 1 | c->df << 2;
                   cpu_setflags(c, (u32)AH | t << 8); c->aux = (c->aux & 0x10) | a; break;
        case 0x9F: /* LAHF */ AH = (u8)cpu_flags(c); break;
        /* A0-AF：直接位址的 MOV、不帶 REP 的字串指令（帶 REP 的在 F2、F3）。
           A0-AF: MOV with a direct address, and string instructions without REP; those with REP are under F2 and F3. */
        case 0xA0: /* MOV AL,[i16] */ FETCH16(t) AL = c->eds[t]; break;
        case 0xA1: /* MOV AX,[i16] */ FETCH16(t) p = c->eds + t; c->r[AX] = RD16(p); break;
        case 0xA2: /* MOV [i16],AL */ FETCH16(t) c->eds[t] = AL; break;
        case 0xA3: /* MOV [i16],AX */ FETCH16(t) p = c->eds + t; WR16(p, c->r[AX]); break;
        case 0xA4: /* MOVSB */ t = c->r[SI]; a = c->r[DI]; c->sb[ES][a] = c->eds[t]; b = c->df ? 0xFFFF : 1;
                   c->r[SI] = (t+b) & 0xFFFF; c->r[DI] = (a+b) & 0xFFFF; break;
        case 0xA5: /* MOVSW */ { u8 *q; t = c->r[SI]; a = c->r[DI]; p = c->eds + t; q = c->sb[ES] + a; m = p[1]; q[0] = p[0]; q[1] = (u8)m;
                   b = c->df ? 0xFFFE : 2; c->r[SI] = (t+b) & 0xFFFF; c->r[DI] = (a+b) & 0xFFFF; } break;
        case 0xA8: /* TEST AL,i8 */ b = *pc++; a = AL; AND8 break;
        case 0xA9: /* TEST AX,i16 */ FETCH16(b) a = c->r[AX]; AND16 break;
        case 0xAA: /* STOSB */ a = c->r[DI]; c->sb[ES][a] = AL; c->r[DI] = (a + (c->df ? 0xFFFF : 1)) & 0xFFFF; break;
        case 0xAB: /* STOSW */ a = c->r[DI]; p = c->sb[ES] + a; WR16(p, c->r[AX]); c->r[DI] = (a + (c->df ? 0xFFFE : 2)) & 0xFFFF; break;
        case 0xAC: /* LODSB */ a = c->r[SI]; AL = c->eds[a]; c->r[SI] = (a + (c->df ? 0xFFFF : 1)) & 0xFFFF; break;
        case 0xAD: /* LODSW */ a = c->r[SI]; p = c->eds + a; c->r[AX] = RD16(p); c->r[SI] = (a + (c->df ? 0xFFFE : 2)) & 0xFFFF; break;
        EACH8(MOV_R8, 0xB0) EACH8(MOV_R16, 0xB8)
        /* C0-D3：移位與旋轉。次數來自立即數、1 或 CL，照 80186 只取 5 位元。
           C0-D3: shifts and rotates.  The count is an immediate, 1 or CL, masked to 5 bits as on the 80186. */
        case 0xC0: case 0xC1: case 0xD0: case 0xD1: case 0xD2: case 0xD3: /* shift r/m8,i8 … shift r/m16,CL */
                   m = *pc++;
                   if (op & 1) {
                       u32 *g = &RM16(m);
                       if (m >= 0xC0) a = *g; else { MEMQ; a = RD16(p); }
                       b = op < 0xD0 ? *pc++ & 31 : op & 2 ? CL & 31 : 1;
                       t = shift(c, m >> 3, a, b, 1);
                       if (m >= 0xC0) *g = t; else WR16(p, t);
                   } else {
                       p = m >= 0xC0 ? &RM8(m) : MEMP();
                       b = op < 0xD0 ? *pc++ & 31 : op & 2 ? CL & 31 : 1;
                       *p = (u8)shift(c, m >> 3, *p, b, 0);
                   } break;
        /* C2-CF：返回、載入遠程指標、立即數 MOV、堆疊框、中斷。
           C2-CF: returns, loading far pointers, MOV immediate, stack frames, interrupts. */
        case 0xC2: /* RET i16 */ FETCH16(a) POP(t) pc = c->sb[CS] + t; c->r[SP] = (c->r[SP] + a) & 0xFFFF; break;
        case 0xC3: /* RET */ POP(t) pc = c->sb[CS] + t; break;
        case 0xC4: case 0xC5: /* LES r16,m、LDS r16,m */ m = *pc++; if (m >= 0xC0) break;
                   MEMQ; t = RD16(p+2); REG16(m) = RD16(p); cpu_setseg(c, op == 0xC4 ? ES : DS, t); break;
        case 0xC6: /* MOV r/m8,i8 */ m = *pc++; p = m >= 0xC0 ? &RM8(m) : MEMP(); *p = *pc++; break;
        case 0xC7: /* MOV r/m16,i16 */ m = *pc++; if (m >= 0xC0) FETCH16(RM16(m)) else { MEMQ; p[0] = pc[0]; p[1] = pc[1]; pc += 2; } break;
        case 0xC8: /* ENTER */ FETCH16(a) b = *pc++ & 31; PUSH(c->r[BP]) t = c->r[SP];
                   if (b) { while (--b) { c->r[BP] = (c->r[BP] - 2) & 0xFFFF; p = c->sb[SS] + c->r[BP]; PUSH(RD16(p)) } PUSH(t) }
                   c->r[BP] = t; c->r[SP] = (c->r[SP] - a) & 0xFFFF; break;
        case 0xC9: /* LEAVE */ c->r[SP] = c->r[BP]; POP(c->r[BP]) break;
        case 0xCA: case 0xCB: /* RETF i16、RETF */ a = 0; if (op == 0xCA) FETCH16(a) POP(t) POP(b)
                   c->r[SP] = (c->r[SP] + a) & 0xFFFF; cpu_setseg(c, CS, b); pc = c->sb[CS] + t; break;
        case 0xCC: /* INT 3 */ SYNC cpu_int(c, 3); pc = c->pc; break;
        case 0xCD: /* INT i8 */ t = *pc++; SYNC if ((t != 0x21 && t != 0x2F) || !cpu_swi(c, (int)t)) cpu_int(c, (int)t); pc = c->pc; break;
        case 0xCE: /* INTO */ if (OFX) { SYNC cpu_int(c, 4); pc = c->pc; } break;
        case 0xCF: /* IRET */ POP(t) POP(b) POP(a) cpu_setflags(c, a); cpu_setseg(c, CS, b); pc = c->sb[CS] + t;
                   if (c->tf) { c->trap |= 2; LEAVE } break;
        /* D4-DF：十進位調整、XLAT。D8-DF 是 8087 指令：沒有 8087，只跳過運算元。
           D4-DF: decimal adjust and XLAT.  D8-DF belong to the 8087, which is absent; only the operand is skipped. */
        case 0xD4: /* AAM */ b = *pc++; if (!b) { LOGIC8(0); SYNC cpu_int(c, 0); pc = c->pc; break; }
                   a = AL; t = a/b; AH = (u8)t; a -= t*b; AL = (u8)a; LOGIC8(a); break;
        case 0xD5: /* AAD */ b = *pc++; t = AL + AH*b; c->r[AX] = t & 0xFF; LOGIC8(t); break;
        case 0xD6: /* SALC */ AL = c->cf ? 0xFF : 0; break;
        case 0xD7: /* XLAT */ AL = c->eds[(c->r[BX] + AL) & 0xFFFF]; break;
        case 0xD8: case 0xD9: case 0xDA: case 0xDB: case 0xDC: case 0xDD: case 0xDE: case 0xDF: /* ESC (8087) */
                   m = *pc++; if (m < 0xC0) pc += DLEN(m); break;
        /* E0-E3：LOOPNE、LOOPE、LOOP、JCXZ。後面是 I/O 與跳躍；跳到 0:0 是結束模擬器的約定。
           E0-E3: LOOPNE, LOOPE, LOOP and JCXZ.  I/O and jumps follow; a jump to 0:0 is the agreed way to end the emulator. */
        case 0xE0: t = c->r[CX] = (c->r[CX] - 1) & 0xFFFF; JCC(t && !ZFX)
        case 0xE1: t = c->r[CX] = (c->r[CX] - 1) & 0xFFFF; JCC(t && ZFX)
        case 0xE2: t = c->r[CX] = (c->r[CX] - 1) & 0xFFFF; JCC(t)
        case 0xE3: JCC(!c->r[CX])
        case 0xE4: /* IN AL,i8 */ t = *pc++; AL = (u8)cpu_in(c, t, 0); break;
        case 0xE5: /* IN AX,i8 */ t = *pc++; c->r[AX] = cpu_in(c, t, 1); break;
        case 0xE6: /* OUT i8,AL */ t = *pc++; cpu_out(c, t, AL, 0); break;
        case 0xE7: /* OUT i8,AX */ t = *pc++; cpu_out(c, t, c->r[AX], 1); break;
        case 0xE8: /* CALL */ FETCH16(a) PUSH((u32)(pc - c->sb[CS])) JREL(a) break;
        case 0xE9: /* JMP */ FETCH16(a) JREL(a) break;
        case 0xEA: /* JMP far */ FETCH16(a) FETCH16(b) cpu_setseg(c, CS, b); pc = c->sb[CS] + a;
                   if (!(a | b)) { c->halted = 1; LEAVE } break;
        case 0xEB: /* JMP short */ a = (u32)(s32)(s8)*pc++; JREL(a) break;
        case 0xEC: /* IN AL,DX */ SYNC AL = (u8)cpu_in(c, c->r[DX], 0); break;
        case 0xED: /* IN AX,DX */ c->r[AX] = cpu_in(c, c->r[DX], 1); break;
        case 0xEE: /* OUT DX,AL */ cpu_out(c, c->r[DX], AL, 0); break;
        case 0xEF: /* OUT DX,AX */ cpu_out(c, c->r[DX], c->r[AX], 1); break;
        case 0xF0: case 0xF1: /* LOCK、F1 */ op = *pc++; goto again;
        /* REP／REPNE：後面可能還有段前綴或重複的 REP，先全部讀完。ov 位元 0 = 前面已有段前綴、位元 1 = 這裡遇到的。
           不是字串指令時，REP 沒有作用，照常執行。
           REP and REPNE: segment overrides or more REPs may follow, so read them all first.  Bit 0 of ov means an override came
           before, bit 1 that one was met here.  Before anything but a string instruction REP has no effect. */
        case 0xF2: case 0xF3: /* REPNE、REP */ { int rep = op == 0xF3 ? 1 : 2, ov = c->trap & 1;
                   for (;;) {
                       op = *pc++;
                       if (op == 0x26 || op == 0x2E || op == 0x36 || op == 0x3E) { c->eds = c->ess = c->sb[op >> 3 & 3]; ov |= 2; }
                       else if (op == 0xF2 || op == 0xF3) rep = op == 0xF3 ? 1 : 2;
                       else break;
                   }
                   if ((op >= 0xA4 && op <= 0xA7) || (op >= 0xAA && op <= 0xAF) || (op >= 0x6C && op <= 0x6F)) {
                       string_op(c, op, rep);
                       if (ov == 2) { c->eds = c->sb[DS]; c->ess = c->sb[SS]; }
                       break;
                   }
                   if (ov == 2) { c->trap |= 1; LEAVE }
                   goto again; }
        case 0xF4: /* HLT */ if (c->iflag) { c->tick = 0; LEAVE } break;  /* 直接跳到下次計時 / skip to the tick */
        case 0xF5: /* CMC */ c->cf ^= 1; break;
        /* F6、F7：TEST、NOT、NEG、MUL、IMUL、DIV、IDIV。除以 0 或商放不下時進入 INT 0。
           F6 and F7: TEST, NOT, NEG, MUL, IMUL, DIV, IDIV.  Division by zero or a quotient that does not fit enters INT 0. */
        case 0xF6: /* grp3 r/m8 */ m = *pc++; p = m >= 0xC0 ? &RM8(m) : MEMP(); a = *p;
                   switch (m >> 3 & 7) {
                   case 0: case 1: b = *pc++; AND8 break;
                   case 2: *p = (u8)~a; break;
                   case 3: b = a; a = 0; SUB8 *p = (u8)t; break;
                   default: if (!muldiv(c, m >> 3 & 7, a, 0)) { SYNC cpu_int(c, 0); pc = c->pc; }
                   } break;
        case 0xF7: /* grp3 r/m16 */ m = *pc++; { u32 *g = &RM16(m); p = 0;
                   if (m >= 0xC0) a = *g; else { MEMQ; a = RD16(p); }
                   switch (m >> 3 & 7) {
                   case 0: case 1: FETCH16(b) AND16 break;
                   case 2: t = ~a; if (p) WR16(p, t); else *g = t & 0xFFFF; break;
                   case 3: b = a; a = 0; SUB16 if (p) WR16(p, t); else *g = t & 0xFFFF; break;
                   default: if (!muldiv(c, m >> 3 & 7, a, 1)) { SYNC cpu_int(c, 0); pc = c->pc; }
                   } } break;
        case 0xF8: /* CLC */ c->cf = 0; break;
        case 0xF9: /* STC */ c->cf = 1; break;
        case 0xFA: /* CLI */ c->iflag = 0; break;
        case 0xFB: /* STI */ c->iflag = 1; break;
        case 0xFC: /* CLD */ c->df = 0; break;
        case 0xFD: /* STD */ c->df = 1; break;
        /* FE、FF：INC、DEC、間接呼叫與跳躍、PUSH。INC、DEC 不動 CF。
           FE and FF: INC, DEC, indirect calls and jumps, PUSH.  INC and DEC leave CF alone. */
        case 0xFE: /* INC/DEC r/m8 */ m = *pc++; p = m >= 0xC0 ? &RM8(m) : MEMP(); a = *p;
                   t = m & 8 ? a-1 : a+1; b = a^1^t; c->aux = AUX8(b); c->res = SX8(t); *p = (u8)t; break;
        case 0xFF: /* grp5 r/m16 */ m = *pc++; { u32 *g = &RM16(m); p = 0;
                   if (m >= 0xC0) a = *g; else { MEMQ; a = RD16(p); }
                   switch (m >> 3 & 7) {
                   case 0: case 1: t = m & 8 ? a-1 : a+1; c->aux = a^1^t; c->res = SX16(t);
                           if (p) WR16(p, t); else *g = t & 0xFFFF; break;
                   case 2: PUSH((u32)(pc - c->sb[CS])) pc = c->sb[CS] + a; break;
                   case 4: pc = c->sb[CS] + a; break;
                   case 3: if (!p) break;
                           b = RD16(p+2); PUSH(c->sr[CS]) PUSH((u32)(pc - c->sb[CS])) cpu_setseg(c, CS, b); pc = c->sb[CS] + a; break;
                   case 5: if (!p) break;
                           b = RD16(p+2); cpu_setseg(c, CS, b); pc = c->sb[CS] + a; break;
                   default: if ((m & 0xF7) == 0xF4) a -= 2; PUSH(a)
                   } } break;
        default:                         /* 63-67：80186 的無效指令 / invalid on the 80186 */
                   pc--; SYNC cpu_int(c, 6); pc = c->pc; break;
        }
    next: ;
    } while (n > 0);
    c->pc = pc;
    return start - left - n;
}

/* 組語核心遇到沒寫的指令時呼叫：從 c 的狀態執行一個，回傳非 0 表示內圈要停下來重新檢查。
   Called by the assembly core for an opcode it does not have: runs one from the state in c.  Nonzero means the
   inner loop must stop and look at the state again. */
#ifdef CPU86_ARM
int cpu86_slow(Cpu *c)
{
    c->total += (u32)run(c, 1);
    return c->trap || c->halted || c->tick <= 0;
}
#endif

/* 外圈：把 want 切成幾段交給內圈，段與段之間處理計時器中斷、單步中斷和段前綴的還原。計時器走 INT 0Ah，
   8086tiny 的 BIOS 會從那裡再呼叫 INT 08h。中斷要等 IF=1，等待期間每 8 個指令就回來看一次。
   The outer loop cuts want into stretches for the inner loop and, between them, deals with the timer and single-step
   interrupts and with ending a segment override.  The timer uses INT 0Ah, from which the BIOS of 8086tiny calls
   INT 08h.  It has to wait for IF=1; until then the inner loop returns every 8 instructions. */
int cpu_run(Cpu *c, u32 want)
{
    s32 n = (s32)want, k, done; u32 before, tf;
    while (n > 0 && !c->halted) {
        k = n;
        if (c->pending) { if (k > 8) k = 8; }       /* 等 IF 打開 / waiting for IF */
        else if (k > c->tick) k = c->tick;
        if ((tf = c->tf) != 0) k = 1;
        before = c->total; c->trap = 0;
#ifdef CPU86_ARM
        cpu86_fast(c, k);
#else
        c->total += (u32)run(c, k);
#endif
        done = (s32)(c->total - before);
        n -= done; c->tick -= done;
        if (c->trap & 1) { c->eds = c->sb[DS]; c->ess = c->sb[SS]; }
        if (tf) cpu_int(c, 1);
        if (c->tick <= 0) { c->tick = CPU_TICK; c->pending = 1; }
        if (c->pending && c->iflag && !c->tf) { c->pending = 0; cpu_int(c, 0x0A); }
    }
    return !c->halted;
}
