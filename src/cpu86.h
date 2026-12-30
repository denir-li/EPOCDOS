/* SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent */
/* 8086/80186 核心。C89、無 malloc、無平台呼叫、狀態都在 Cpu 結構裡。
   8086/80186 core.  C89, no malloc, no platform calls, all state in Cpu. */
#ifndef CPU86_H
#define CPU86_H
typedef unsigned char  u8;
typedef unsigned short u16;
typedef unsigned int   u32;              /* 32 位元 / 32 bits on every target */
typedef signed char    s8;               /* ARM 的 char 預設無號 / plain char is unsigned on ARM */
typedef short          s16;
typedef int            s32;

/* 在 ARM 上用組語執行常用指令（cpu86arm.c）；定義 CPU86_C 就只用 C
   On ARM the common opcodes run in assembly (cpu86arm.c); define CPU86_C for C only */
#if (defined(__arm__) || defined(__MARM__)) && !defined(__thumb__) && !defined(CPU86_C)
#define CPU86_ARM
#endif

/* 編號和 8086 指令編碼裡的 reg 欄位相同，可以直接當索引。
   Numbered as in the reg field of 8086 instructions, so the field indexes the array directly. */
enum { AX, CX, DX, BX, SP, BP, SI, DI };
enum { ES, CS, SS, DS };
#define CPU_MEM  0x110000                /* 1 MB + 64 KB（HMA），不繞回 / no wrap at 1 MB */
#define CPU_TICK 20000                   /* 每幾個指令檢查一次計時器 / instructions per timer check */

/* CPU 的全部狀態。cpu86arm.c 直接用欄位的位元組位移存取，改動欄位順序時要一併改 tools/mkarm.py 的表 R
   （對不上會在編譯時報錯）。
   The whole state of the CPU.  cpu86arm.c reaches the fields by byte offset: when the order changes, change the
   table R in tools/mkarm.py too.  A mismatch fails to compile. */
typedef struct Cpu {
    /* 高 16 位元永遠是 0：ARMv3 沒有 16 位元讀寫指令，用 32 位元存最快
       Upper halves are always 0: ARMv3 has no halfword loads, words are fastest */
    u32 r[8];
    u8  *eds, *ess;                      /* 目前指令的 DS、SS 基底（受段前綴影響）/ effective bases */
    /* 延後計算的旗標 / lazy flags
       res  ZF = 低 16 位元為 0；SF = 位元 31；PF = 位元組 0 與 2 互斥或之後的同位
       aux  進位向量 a^b^t：AF = 位元 4，OF = 位元 15 與 16 不同（8 位元運算先左移 8）
       cf   0 或 1
       res  ZF = low 16 bits zero, SF = bit 31, PF = parity of byte 0 ^ byte 2
       aux  carry vector a^b^t: AF = bit 4, OF = bit 15 != bit 16 (byte ops shifted by 8) */
    s32 res;
    u32 aux, cf;
    u32 df, iflag, tf;                   /* 0 或 1 / 0 or 1 */
    u8  *sb[4];                          /* 段基底指標 / segment base pointers */
    u32 sr[4];                           /* 段暫存器 / segment registers */
    u8  *m;                              /* CPU_MEM 位元組，由呼叫端提供 / supplied by the caller */
    u8  *pc;                             /* 指令指標（離開 cpu_run 時有效）/ valid outside cpu_run */
    u32 total;                           /* 執行過的指令數 / instructions executed */
    s32 tick;                            /* 距離下次計時器還有幾個指令 / until the next timer */
    u32 pending, halted;
    int trap;                            /* 執行迴圈要處理的事 / reason to leave the fast loop */
    void *host;                          /* 給回呼使用 / for the callbacks */
} Cpu;

/* 清除狀態並設好記憶體；mem 要有 CPU_MEM + 16 位元組，內容由呼叫端先清好。
   Clears the state and attaches the memory, CPU_MEM + 16 bytes that the caller has cleared. */
void cpu_init(Cpu *c, u8 *mem, void *host);
int  cpu_run(Cpu *c, u32 n);             /* 執行約 n 個指令；0 = 已關機 / 0 = powered off */
/* 設定段暫存器 s，同時更新基底指標；只改 sr[] 是不夠的。
   Loads segment register s and its base pointer; writing sr[] alone is not enough. */
void cpu_setseg(Cpu *c, int s, u32 v);
/* 遠程跳躍、目前的 IP、旗標字組（16 位元的 FLAGS 格式）。
   Far jump, the current IP, and the flags in the format of the FLAGS register. */
void cpu_jump(Cpu *c, u32 cs, u32 ip);
u32  cpu_ip(const Cpu *c);
u32  cpu_flags(const Cpu *c);
void cpu_setflags(Cpu *c, u32 f);
/* 像硬體一樣進入中斷 n：推入旗標、CS、IP，再跳到中斷向量。只能在 cpu_run 之外或主機回呼裡使用。
   Enters interrupt n as the hardware does: pushes flags, CS and IP, then takes the vector.  For use outside
   cpu_run or from a host callback. */
void cpu_int(Cpu *c, int n);

#ifdef CPU86_ARM
void cpu86_fast(Cpu *c, s32 n) __asm__("cpu86_fast");  /* 自己更新 total / updates total itself */
int  cpu86_slow(Cpu *c) __asm__("cpu86_slow");         /* 用 C 執行一個指令；非 0 = 離開 / one in C; nonzero = leave */
#endif

/* 主機回呼，由主機端實作。進入 cpu_host、cpu_swi 時 c->pc 指向下一個指令，暫存器和旗標都是最新的，可以任意修改。
   cpu_in、cpu_out 裡的 c->pc 不一定是最新的，不可以改。
   Host callbacks, implemented by the host side.  In cpu_host and cpu_swi c->pc is at the next instruction and registers and flags are current; all may
   be changed.  In cpu_in and cpu_out c->pc may be out of date and must be left alone. */
void cpu_host(Cpu *c, int n);            /* 指令 0F nn / opcode 0F nn */
int  cpu_swi(Cpu *c, int n);             /* INT 21h、2Fh；1 = 已處理 / handled */
u32  cpu_in(Cpu *c, u32 port, int word);
void cpu_out(Cpu *c, u32 port, u32 v, int word);
#endif
