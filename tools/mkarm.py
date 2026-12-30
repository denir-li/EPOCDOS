#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent
"""產生 src/cpu86arm.c：常用指令的 ARM 組語版 / writes src/cpu86arm.c, the ARM version of the common opcodes
用法 / usage: mkarm.py src/cpu86arm.c

設計 / Design
- 只用 ARMv3 指令（Series 5、OsariS 的 ARM710a 沒有半字組讀寫）。ARMv3 only: no halfword access.
- 每個 opcode 佔 128 位元組的格子，跳躍位址直接算出來，不必查表。放不下的記憶體形式放在後面。
  Each opcode has a 128-byte slot, so dispatch is one add to pc; memory forms live out of line.
- 沒有寫的指令跳到 slow：把狀態寫回 Cpu，請 C 核心（cpu86_slow）執行一個指令，再讀回來。
  Anything not written here goes to `slow`: state back to Cpu, one instruction in C, state reloaded.

暫存器 / Registers
  r4 指令指標 / 8086 pc as a pointer    r5 Cpu*    r6 還剩幾個指令 / instructions left
  r7 格子起點 / slots    r8 旗標：位元 31 N、30 Z、29 C（= CF，減法已反相）、28 V
  r9 結果（不帶符號）、r10 a^b：AF = (r9^r10) 位元 4，PF 看 r9 低位元組 / result and a^b, for AF and PF
  r11 CS 基底 / CS base    r0 ModRM    r1 r2 r3 r12 lr 暫用 / scratch
堆疊 / stack: [sp] 額度 credit；[sp,#4] 段前綴暫存的剩餘數 / count put aside by a segment override；[sp,#8] DIV 的 pc
"""
import re, sys
# Cpu 結構的欄位位移，必須和 src/cpu86.h 相同；產生的檔案會在編譯時檢查
# Byte offsets of the fields of Cpu, as in src/cpu86.h; the generated file checks them when compiled
R = dict(AX=0, CX=4, DX=8, BX=12, SP=16, BP=20, SI=24, DI=28, EDS=32, ESS=36, RES=40, AUX=44, CF=48, DF=52,
         IFL=56, TF=60, SB=64, SR=80, M=96, PC=100, TOTAL=104, TICK=108, HALT=116, TRAP=120)
ES, CS, SS, DS = range(4)
# r8 裡各旗標的位元，順序和 ARM 的 CPSR 相同，MRS 讀出來就能用
# The flag bits in r8, in the order of the ARM CPSR, so that MRS yields them directly
C, Z, N, V = '#0x20000000', '#0x40000000', '#0x80000000', '#0x10000000'
SLOT = 32                                       # 每格的 ARM 指令數 / ARM instructions per slot

# slots：opcode -> 程式；tail：放在格子外面的區塊，每塊第一行是標籤
# slots maps an opcode to its code; tail holds the blocks outside the slots, each starting with its label
slots, tail = {}, []
uid = 0
def lab(s='L'):                                 # 不重複的標籤 / a unique label
    global uid; uid += 1
    return '%s_%d' % (s, uid)
def L(t):                                       # 以分號或換行分開的指令 / split a block into lines
    return [x.strip() for x in t.replace(';', '\n').split('\n') if x.strip()]
# Cpu 欄位的位址運算元 / the operand for a field of Cpu
def at(n): return '[r5,#%d]' % (R[n] if isinstance(n, str) else n)

# 指令的結尾：計數減一，還有剩就取下一個 opcode 並跳到它的格子，數完就去 leave0
# The end of every instruction: count down; if any are left fetch the next opcode and jump to its slot, else go to leave0
NEXT = L('subs r6,r6,#1; ldrplb r0,[r4],#1; addpl pc,r7,r0,lsl #7; b leave0')
def size(code): return sum(not x.endswith(':') and x[0] != '@' for x in code)

# ---- 小段 / fragments ----
# 以下函式各回傳一段指令；參數是暫存器名稱。d 目的、s 來源、p 指標、t 暫用
# Each function below returns a run of instructions; arguments are register names: d destination, s source,
# p pointer, t scratch.  16 位元存取都拆成兩個位元組 / 16-bit accesses are split into bytes
FETCHM = L('ldrb r0,[r4],#1')
def imm16(d, t): return L(f'ldrb {d},[r4],#1; ldrb {t},[r4],#1; orr {d},{d},{t},lsl #8')
def imm8s(d): return L(f'ldrb {d},[r4],#1; mov {d},{d},lsl #24; mov {d},{d},asr #24')
def rd16(d, p, t): return L(f'ldrb {d},[{p}]; ldrb {t},[{p},#1]; orr {d},{d},{t},lsl #8')
def wr16(s, p, t): return L(f'strb {s},[{p}]; mov {t},{s},lsr #8; strb {t},[{p},#1]')
def reg8(d): return L(f'and {d},r0,#0x18; tst r0,#0x20; add {d},r5,{d},lsr #1; addne {d},{d},#1')    # ModRM 位元 3-5
def rm8(d):  return L(f'and {d},r0,#3; tst r0,#4; add {d},r5,{d},lsl #2; addne {d},{d},#1')          # 位元 0-2
def isreg(): return L('cmp r0,#0xC0')
def push(v, a='r3', b='r12'):                   # v 會被改掉 / v is destroyed
    return L(f'ldr {a},{at("SP")}; ldr {b},{at(R["SB"]+4*SS)}; subs {a},{a},#2; addmi {a},{a},#0x10000; str {a},{at("SP")}; '
             f'strb {v},[{b},{a}]!; mov {v},{v},lsr #8; strb {v},[{b},#1]')
def pop(d, a='r3', b='r12'):
    return L(f'ldr {a},{at("SP")}; ldr {b},{at(R["SB"]+4*SS)}; ldrb {d},[{b},{a}]!; ldrb {b},[{b},#1]; '
             f'add {a},{a},#2; bic {a},{a},#0x10000; str {a},{at("SP")}; orr {d},{d},{b},lsl #8')
PUSH1 = ['b push1']                             # 共用一份可少佔快取，多花 3 個週期 / one shared copy: 3 cycles more, far less cache
def goto(o):                                    # pc = CS:o，o 是 16 位元 / o already 16 bits
    return L(f'add r4,r11,{o}')
def jrel(d):                                    # 位移已是有號 32 位元或 16 位元 / signed or 16-bit displacement
    return L(f'sub r2,r4,r11; add r2,r2,{d}; mov r2,r2,lsl #16; add r4,r11,r2,lsr #16')
def setseg(s, v, t='r2'):                       # v 不變 / v is kept
    return L(f'ldr {t},{at("M")}; str {v},{at(R["SR"]+4*s)}; add {t},{t},{v},lsl #4; str {t},{at(R["SB"]+4*s)}') + \
           (L(f'str {t},{at("EDS")}') if s == DS else L(f'str {t},{at("ESS")}') if s == SS else [])

# 運算：r3 = a、r1 = b，結果在 r9 / a in r3, b in r1, result in r9
OPS = ['ADD', 'OR', 'ADC', 'SBB', 'AND', 'SUB', 'XOR', 'CMP']
# w：0 = 8 位元、1 = 16 位元。運算元先移到 32 位元的最高端，ARM 的旗標就等於 8086 的旗標；減法的進位相反，要反相
# w: 0 for 8 bits, 1 for 16.  Operands are moved to the top of 32 bits, so the ARM flags equal the 8086 flags; the
# carry of a subtraction has the opposite sense and is inverted
def alu(op, w):
    s = 16 if w else 24
    if op == 'ADD': return L(f'eor r10,r3,r1; mov r3,r3,lsl #{s}; adds r9,r3,r1,lsl #{s}; mrs r8,cpsr; mov r9,r9,lsr #{s}')
    if op in ('SUB', 'CMP'):
        return L(f'eor r10,r3,r1; mov r3,r3,lsl #{s}; subs r9,r3,r1,lsl #{s}; mrs r8,cpsr; eor r8,r8,{C}; mov r9,r9,lsr #{s}')
    # 低位填 1，進位才會一路傳上來；Z 另外補 / ones below, so the carry ripples up; Z is redone
    if op == 'ADC': return L(f'eor r10,r3,r1; movs r2,r8,lsl #3; mvn r3,r3; mvn r3,r3,lsl #{s}; adcs r9,r3,r1,lsl #{s}; '
                             f'mrs r8,cpsr; bic r8,r8,{Z}; movs r9,r9,lsr #{s}; orreq r8,r8,{Z}')
    if op == 'SBB': return L(f'eor r10,r3,r1; eor r8,r8,{C}; movs r2,r8,lsl #3; mov r3,r3,lsl #{s}; sbcs r9,r3,r1,lsl #{s}; '
                             f'mrs r8,cpsr; eor r8,r8,{C}; bic r8,r8,{Z}; movs r9,r9,lsr #{s}; orreq r8,r8,{Z}')
    return L({'AND': 'and', 'OR': 'orr', 'XOR': 'eor'}[op] + ' r9,r3,r1') + logic(w)
def logic(w):                                   # r9 -> 旗標，CF = OF = AF = 0
    return L(f'mov r10,r9; mov r2,r9,lsl #{16 if w else 24}; cmn r2,#0; mrs r8,cpsr')
def incdec(d, w):                               # r3 = a；CF 不變 / CF is kept
    s = 16 if w else 24
    return L(f'eor r10,r3,#1; and r1,r8,{C}; mov r3,r3,lsl #{s}; {"subs" if d else "adds"} r9,r3,#{1 << s:#x}; mrs r8,cpsr; '
             f'bic r8,r8,{C}; orr r8,r8,r1; mov r9,r9,lsr #{s}')

# 登記 opcode n；next=False 表示程式自己會跳走 / registers opcode n; next=False if the code ends in its own jump
def op(n, code, next=True):
    assert n not in slots, hex(n)
    code = code + (NEXT if next else [])
    if size(code) > SLOT:                       # 放不下就移到外面 / too long: move it out
        l = lab('X'); tail.append([l + ':'] + code); code = ['b ' + l]
    slots[n] = code
def out(code):                                  # 放在格子外面，回傳標籤 / out of line, returns its label
    l = lab('M'); tail.append([l + ':'] + code + NEXT); return l
# 同上，但不加 NEXT / the same without NEXT
def outx(code): l = lab('M'); tail.append([l + ':'] + code); return l
EA, LEA = L('bl ea'), L('bl lea')

# ---- 00-3F ----
# 八種運算的六種形式。m 是記憶體運算元的版本，留在格子裡的是暫存器版本
# Eight operations in six forms.  m is the version for a memory operand; the one for registers stays in the slot
for i, o in enumerate(OPS):
    W = o != 'CMP'; b = i * 8
    m = out(EA + L('ldrb r3,[r12]') + alu(o, 0) + (L('strb r9,[r12]') if W else []))
    op(b, FETCHM + reg8('r1') + L('ldrb r1,[r1]') + isreg() + [f'blo {m}'] + rm8('r12') + L('ldrb r3,[r12]') + alu(o, 0) +
       (L('strb r9,[r12]') if W else []))
    m = out(EA + rd16('r3', 'r12', 'r2') + alu(o, 1) + (wr16('r9', 'r12', 'r2') if W else []))
    op(b+1, FETCHM + L('and r1,r0,#0x38; ldr r1,[r5,r1,lsr #1]') + isreg() + [f'blo {m}'] +
       L('and r12,r0,#7; ldr r3,[r5,r12,lsl #2]') + alu(o, 1) + (L('str r9,[r5,r12,lsl #2]') if W else []))
    t = reg8('r12') + L('ldrb r3,[r12]') + alu(o, 0) + (L('strb r9,[r12]') if W else [])
    m = out(EA + L('ldrb r1,[r12]') + t)
    op(b+2, FETCHM + isreg() + [f'blo {m}'] + rm8('r1') + L('ldrb r1,[r1]') + t)
    t = L('and r12,r0,#0x38; ldr r3,[r5,r12,lsr #1]') + alu(o, 1) + (L('str r9,[r5,r12,lsr #1]') if W else [])
    m = out(EA + rd16('r1', 'r12', 'r2') + t)
    op(b+3, FETCHM + isreg() + [f'blo {m}'] + L('and r1,r0,#7; ldr r1,[r5,r1,lsl #2]') + t)
    op(b+4, L('ldrb r1,[r4],#1; ldrb r3,[r5]') + alu(o, 0) + (L('strb r9,[r5]') if W else []))
    op(b+5, imm16('r1', 'r2') + L('ldr r3,[r5]') + alu(o, 1) + (L('str r9,[r5]') if W else []))
tail.append(['push1:'] + push('r1') + NEXT)
tail.append(['pop1:'] + pop('r1') + L('str r1,[r5,r0]') + NEXT)      # r0 = 暫存器的位移 / register offset
for s in range(4): op(0x06 + 8*s, L(f'ldr r1,{at(R["SR"]+4*s)}') + PUSH1, False)
# 載入 SS 之後要緊接著多做一個指令；在尾端（r6 = 0）時交給 C / after an SS load one more must follow, so C does it at the end
SSOK = L('cmp r6,#0; beq slow')
for s in (ES, SS, DS): op(0x07 + 8*s, (SSOK if s == SS else []) + pop('r1') + setseg(s, 'r1'))
# 段前綴：換掉有效基底，把剩餘數放到旁邊；下一個指令做完就會到 leave0。r6 已是 0 就是第二個前綴，或正好到了尾端
# Override: swap the bases and put the count aside, so the next instruction ends in leave0.  r6 is already 0 at a second
# prefix, or at the very end
for s in range(4):
    op(0x26 + 8*s, L(f'''ldr r1,{at(R["SB"]+4*s)}; cmp r6,#0; ldrb r0,[r4],#1; str r1,{at("EDS")}; str r1,{at("ESS")}
       strne r6,[sp,#4]; mov r6,#0; mov r2,#1; str r2,{at("TRAP")}; add pc,r7,r0,lsl #7'''), False)
# ---- 40-5F ----
# INC、DEC、PUSH、POP 暫存器 / INC, DEC, PUSH and POP of a register
for i in range(8):
    op(0x40+i, L(f'ldr r3,{at(4*i)}') + incdec(0, 1) + L(f'str r9,{at(4*i)}'))
    op(0x48+i, L(f'ldr r3,{at(4*i)}') + incdec(1, 1) + L(f'str r9,{at(4*i)}'))
    op(0x50+i, L(f'ldr r1,{at(4*i)}') + (L('sub r1,r1,#2') if i == 4 else []) + PUSH1, False)
    op(0x58+i, L(f'mov r0,#{4*i}; b pop1'), False)
op(0x68, imm16('r1', 'r2') + PUSH1, False)
op(0x6A, imm8s('r1') + PUSH1, False)
# ---- 70-7F ----
# 條件跳躍：test 設定 ARM 旗標，skip 是「不跳」的條件
# Conditional jumps: test sets the ARM flags, skip is the condition for not jumping
def jcc(n, test, skip):
    l = lab('N')
    op(n, L(f'ldrb r1,[r4],#1; {test}; {skip} {l}; mov r1,r1,lsl #24; sub r2,r4,r11; add r2,r2,r1,asr #24; '
            f'mov r2,r2,lsl #16; add r4,r11,r2,lsr #16') + [l + ':'])
for n, t in ((0, f'tst r8,{V}'), (2, f'tst r8,{C}'), (4, f'tst r8,{Z}'), (6, 'tst r8,#0x60000000'), (8, f'tst r8,{N}'),
             (10, 'eor r2,r9,r9,lsr #4; eor r2,r2,r2,lsr #2; eor r2,r2,r2,lsr #1; tst r2,#1'),
             (12, f'eor r2,r8,r8,lsl #3; tst r2,{N}'),
             (14, f'eor r2,r8,r8,lsl #3; and r2,r2,{N}; and r3,r8,{Z}; orrs r2,r2,r3')):
    a, b = ('bne', 'beq') if n == 10 else ('beq', 'bne')
    jcc(0x70+n, t, a); jcc(0x71+n, t, b)
# ---- 80-83：r12 指向運算元（暫存器也用位元組存取）/ r12 points at the operand, register or memory ----
def sub8(name, w, store):                       # 依 ModRM 位元 3-5 分派，每格 16 個指令 / 16 instructions each
    r = [name + ':'] + L('and r2,r0,#0x38; add pc,pc,r2,lsl #3; mov r0,r0')
    for o in OPS:
        c = alu(o, w) + ([] if o == 'CMP' else store) + NEXT
        assert size(c) <= 18, (o, size(c))
        if size(c) > 16: c = alu(o, w) + ['b ' + out(store)]
        r += c + ['mov r0,r0'] * (16 - size(c))
    tail.append(r)
sub8('grp8', 0, L('strb r9,[r12]'))
sub8('grp16', 1, wr16('r9', 'r12', 'r2'))
sub8('grpreg', 1, L('str r9,[r12]'))              # 16 位元暫存器 / a 16-bit register
def rmptr(w, rest):                             # r12 = 運算元 / operand pointer, both forms
    l = lab('K'); g = rm8('r12') if not w else L('and r12,r0,#7; add r12,r5,r12,lsl #2')
    tail.append([l + 'r:'] + g + ['b ' + l])     # 記憶體形式直接往下走 / the memory form falls through
    return isreg() + ['bhs ' + l + 'r'] + EA + [l + ':'] + rest
for n in (0x80, 0x82): op(n, FETCHM + rmptr(0, L('ldrb r1,[r4],#1; ldrb r3,[r12]; b grp8')), False)
RREG = L('and r12,r0,#7; add r12,r5,r12,lsl #2; ldr r3,[r12]; b grpreg')
IMM8 = imm8s('r1') + L('bic r1,r1,#0xFF000000; bic r1,r1,#0x00FF0000')
for n, im in ((0x81, imm16('r1', 'r2')), (0x83, IMM8)):
    m = outx(EA + im + rd16('r3', 'r12', 'r2') + L('b grp16'))
    op(n, FETCHM + isreg() + [f'blo {m}'] + im + RREG, False)
# ---- 84-8F ----
# TEST、XCHG、MOV、LEA、段暫存器 / TEST, XCHG, MOV, LEA and segment registers
T8, T16 = L('and r9,r3,r1') + logic(0), L('and r9,r3,r1') + logic(1)
op(0x84, FETCHM + rmptr(0, reg8('r1') + L('ldrb r1,[r1]; ldrb r3,[r12]') + T8))
m = out(EA + rd16('r3', 'r12', 'r2') + L('and r1,r0,#0x38; ldr r1,[r5,r1,lsr #1]') + T16)
op(0x85, FETCHM + isreg() + [f'blo {m}'] + L('and r1,r0,#0x38; ldr r1,[r5,r1,lsr #1]; and r3,r0,#7; ldr r3,[r5,r3,lsl #2]') + T16)
op(0x86, FETCHM + rmptr(0, reg8('r1') + L('ldrb r2,[r1]; ldrb r3,[r12]; strb r2,[r12]; strb r3,[r1]')))
m = out(EA + L('and r1,r0,#0x38') + rd16('r3', 'r12', 'r2') + L('ldr r2,[r5,r1,lsr #1]; str r3,[r5,r1,lsr #1]') + wr16('r2', 'r12', 'r3'))
op(0x87, FETCHM + isreg() + [f'blo {m}'] + L('and r1,r0,#0x38; and r3,r0,#7; ldr r2,[r5,r1,lsr #1]; ldr r12,[r5,r3,lsl #2]; '
                                            'str r12,[r5,r1,lsr #1]; str r2,[r5,r3,lsl #2]'))
m = out(EA + reg8('r1') + L('ldrb r1,[r1]; strb r1,[r12]'))
op(0x88, FETCHM + isreg() + [f'blo {m}'] + reg8('r1') + L('ldrb r1,[r1]') + rm8('r12') + L('strb r1,[r12]'))
m = out(EA + L('and r1,r0,#0x38; ldr r1,[r5,r1,lsr #1]') + wr16('r1', 'r12', 'r2'))
op(0x89, FETCHM + isreg() + [f'blo {m}'] + L('and r1,r0,#0x38; ldr r1,[r5,r1,lsr #1]; and r2,r0,#7; str r1,[r5,r2,lsl #2]'))
m = out(EA + L('ldrb r1,[r12]') + reg8('r12') + L('strb r1,[r12]'))
op(0x8A, FETCHM + isreg() + [f'blo {m}'] + rm8('r1') + L('ldrb r1,[r1]') + reg8('r12') + L('strb r1,[r12]'))
m = out(EA + rd16('r1', 'r12', 'r2') + L('and r2,r0,#0x38; str r1,[r5,r2,lsr #1]'))
op(0x8B, FETCHM + isreg() + [f'blo {m}'] + L('and r1,r0,#7; ldr r1,[r5,r1,lsl #2]; and r2,r0,#0x38; str r1,[r5,r2,lsr #1]'))
m = out(EA + L(f'and r1,r0,#0x18; add r1,r5,r1,lsr #1; ldr r1,[r1,#{R["SR"]}]') + wr16('r1', 'r12', 'r2'))
op(0x8C, FETCHM + isreg() + [f'blo {m}'] + L(f'and r1,r0,#0x18; add r1,r5,r1,lsr #1; ldr r1,[r1,#{R["SR"]}]; and r2,r0,#7; str r1,[r5,r2,lsl #2]'))
op(0x8D, FETCHM + isreg() + ['bhs slowm'] + LEA + L('and r2,r0,#0x38; str r12,[r5,r2,lsr #1]'))
tail.append(['movseg:'] + setseg(ES, 'r1') + NEXT + ['movds:'] + setseg(DS, 'r1') + NEXT + ['movss:'] + setseg(SS, 'r1') + NEXT)
m = outx(EA + rd16('r1', 'r12', 'r2') + L('and r3,r0,#0x18; cmp r3,#0x10; blo movseg; beq movss; b movds'))
op(0x8E, FETCHM + L('and r3,r0,#0x18; cmp r3,#8; beq slowm; cmp r3,#0x10; cmpeq r6,#0; beq slowm') + isreg() + [f'blo {m}'] +
   L('and r1,r0,#7; ldr r1,[r5,r1,lsl #2]; cmp r3,#0x10; blo movseg; beq movss; b movds'), False)
# ---- 90-AF ----
# XCHG AX、CBW、CWD、遠程呼叫、直接位址的 MOV、字串指令（不帶 REP）
# XCHG with AX, CBW, CWD, far CALL, MOV with a direct address, string instructions without REP
# POP r/m：先取值、SP 先動，再算位址（和 C 核心相同）/ value and SP first, then the address, as in the C core
op(0x8F, FETCHM + pop('r1') + rmptr(1, wr16('r1', 'r12', 'r2')))
op(0x90, [])
op(0x9A, L('ldrb r0,[r4],#1; ldrb r1,[r4],#1; orr r0,r0,r1,lsl #8') + ['b callf'], False)
tail.append(['callf:'] + imm16('lr', 'r1') + ['callf2:'] + L(f'ldr r1,{at(R["SR"]+4*CS)}') + push('r1') + L('sub r1,r4,r11') + push('r1') +
            setseg(CS, 'lr') + L('mov r11,r2') + goto('r0') + NEXT)      # r0:位移 offset、lr:段 segment
for i in range(1, 8): op(0x90+i, L(f'ldr r1,[r5]; ldr r2,{at(4*i)}; str r2,[r5]; str r1,{at(4*i)}'))
op(0x98, L('ldrb r1,[r5]; mov r1,r1,lsl #24; mov r1,r1,asr #8; mov r1,r1,lsr #16; str r1,[r5]'))
op(0x99, L(f'ldr r1,[r5]; mov r1,r1,lsl #16; mov r1,r1,asr #31; mov r1,r1,lsr #16; str r1,{at("DX")}'))
MO = imm16('r1', 'r2') + L(f'ldr r12,{at("EDS")}')
op(0xA0, MO + L('ldrb r1,[r12,r1]; strb r1,[r5]'))
op(0xA1, MO + L('ldrb r1,[r12,r1]!; ldrb r2,[r12,#1]; orr r1,r1,r2,lsl #8; str r1,[r5]'))
op(0xA2, MO + L('ldrb r2,[r5]; strb r2,[r12,r1]'))
op(0xA3, MO + L('ldrb r2,[r5]; ldrb r3,[r5,#1]; strb r2,[r12,r1]!; strb r3,[r12,#1]'))
def step(r, w, d='r3'):                         # r 前進或後退；d = DF / advance by DF
    return L(f'cmp {d},#0; addeq {r},{r},#{1+w}; subne {r},{r},#{1+w}; mov {r},{r},lsl #16; mov {r},{r},lsr #16')
for w in (0, 1):
    ld = L('ldrb r1,[r12,r2]!') + (L('ldrb r0,[r12,#1]') if w else [])
    st = L('strb r1,[r12,r2]!') + (L('strb r0,[r12,#1]') if w else [])
    SRC = L(f'ldr r2,{at("SI")}; ldr r12,{at("EDS")}; ldr r3,{at("DF")}') + ld + step('r2', w) + L(f'str r2,{at("SI")}')
    DST = L(f'ldr r2,{at("DI")}; ldr r12,{at(R["SB"]+4*ES)}; ldr r3,{at("DF")}') + st + step('r2', w) + L(f'str r2,{at("DI")}')
    op(0xA4+w, SRC + DST)
    op(0xAA+w, (L('ldr r1,[r5]; mov r0,r1,lsr #8') if w else L('ldrb r1,[r5]')) + DST)
    op(0xAC+w, SRC + (L('orr r1,r1,r0,lsl #8; str r1,[r5]') if w else L('strb r1,[r5]')))
op(0xA8, L('ldrb r1,[r4],#1; ldrb r3,[r5]') + T8)
op(0xA9, imm16('r1', 'r2') + L('ldr r3,[r5]') + T16)
for i in range(8):
    op(0xB0+i, L(f'ldrb r1,[r4],#1; strb r1,{at((i & 3)*4 + (i >> 2))}'))
    op(0xB8+i, imm16('r1', 'r2') + L(f'str r1,{at(4*i)}'))
# ---- 位移 / shifts：r3 = 值、r1 = 次數 / value and count ----
def shifts(name, w):
    s = 16 if w else 24; top = '#0x8000' if w else '#0x80'
    st = (wr16('r9', 'r12', 'r2') if w else L('strb r9,[r12]')) + NEXT
    r = [name + ':'] + L(f'''and r2,r0,#0x38; cmp r2,#0x28; beq {name}shr; bhi {name}hi
        movs r3,r3,lsl #{s}; movs r3,r3,lsl r1; mrs r8,cpsr; eor r2,r8,r8,lsl #2; bic r8,r8,{V}; and r2,r2,{N}; orr r8,r8,r2,lsr #3
        mov r9,r3,lsr #{s}; mov r10,#0''') + st
    r += [name + 'shr:'] + L(f'''mov r10,r3; movs r9,r3,lsr r1; mrs r8,cpsr; bic r8,r8,{V}; cmp r1,#1; tsteq r10,{top}; beq 1f; cmp r1,#1; orreq r8,r8,{V}
        1: mov r10,r9'''.replace('1: ', '1:;')) + st
    r += [name + 'hi:'] + L(f'''cmp r2,#0x38; bne {name}; mov r3,r3,lsl #{s}; mov r3,r3,asr #{s}; movs r9,r3,asr r1; mrs r8,cpsr; bic r8,r8,{V}
        mov r9,r9,lsl #{s}; mov r9,r9,lsr #{s}; mov r10,r9''') + st
    tail.append(r)
shifts('sh8', 0); shifts('sh16', 1)
for n in (0xC0, 0xC1, 0xD0, 0xD1, 0xD2, 0xD3):
    w = n & 1
    cnt = L('ldrb r1,[r4],#1; ands r1,r1,#31') if n < 0xD0 else L(f'ldrb r1,{at("CX")}; ands r1,r1,#31') if n & 2 else L('mov r1,#1')
    # 旋轉只寫了 1 位元的，其他和 /6 交給 C / rotates by one are here; the others and /6 go to C
    z = [] if n in (0xD0, 0xD1) else ['beq shnone']
    op(n, FETCHM + L(f"tst r0,#0x20; beq {'rot%d' % (16 if w else 8) if n in (0xD0, 0xD1) else 'slowm'}; and r2,r0,#0x38; cmp r2,#0x30; beq slowm") +
       rmptr(w, cnt + z + (rd16('r3', 'r12', 'r2') if w else L('ldrb r3,[r12]')) + [f'b sh{16 if w else 8}']), False)
tail.append(['shnone:'] + NEXT)
def rot1(name, w):                              # ROL ROR RCL RCR，1 位元；只動 CF、OF / by one; only CF and OF change
    s = 16 if w else 24; top = 0x8000 if w else 0x80
    st = (wr16('r3', 'r12', 'r2') if w else L('strb r3,[r12]')) + NEXT
    r = [name + ':'] + rmptr(w, rd16('r3', 'r12', 'r2') if w else L('ldrb r3,[r12]'))
    r += L(f'''tst r0,#0x10; moveq r2,r3; movne r2,r8,lsr #29; tst r0,#8; bne 1f
        tst r0,#0x10; moveq r2,r3,lsr #{31 - s}; and r2,r2,#1; mov r1,r3,lsl #{s}; and r1,r1,{N}; orr r3,r2,r3,lsl #1; bic r8,r8,#0x30000000
        orr r8,r8,r1,lsr #2; eor r1,r1,r3,lsl #{s}; and r1,r1,{N}; orr r8,r8,r1,lsr #3''') + st
    r += ['1:'] + L(f'''and r2,r2,#1; and r1,r3,#1; mov r3,r3,lsr #1; orr r3,r3,r2,lsl #{31 - s}; bic r8,r8,#0x30000000
        orr r8,r8,r1,lsl #29; eor r1,r3,r3,lsl #1; tst r1,#{top:#x}; orrne r8,r8,{V}''') + st
    tail.append(r)
rot1('rot8', 0); rot1('rot16', 1)
# ---- C2-CB ----
# 返回、LES、LDS、立即數 MOV、旗標、中斷 / returns, LES, LDS, MOV immediate, flags, interrupts
op(0xC2, imm16('r1', 'r2') + pop('r0') + L(f'add r3,r3,r1; mov r3,r3,lsl #16; mov r3,r3,lsr #16; str r3,{at("SP")}') + goto('r0'))
op(0xC3, pop('r0') + goto('r0'))
for n, s in ((0xC4, ES), (0xC5, DS)):
    op(n, FETCHM + isreg() + ['bhs slowm'] + EA + L('ldrb r1,[r12,#2]; ldrb r2,[r12,#3]; orr r1,r1,r2,lsl #8') + rd16('r3', 'r12', 'r2') +
       L('and r2,r0,#0x38; str r3,[r5,r2,lsr #1]') + setseg(s, 'r1'))
op(0xC6, FETCHM + rmptr(0, L('ldrb r1,[r4],#1; strb r1,[r12]')))
op(0xC7, FETCHM + rmptr(1, L('ldrb r1,[r4],#1; ldrb r2,[r4],#1; strb r1,[r12]; strb r2,[r12,#1]')))
def retf(extra): return extra + pop('r0') + pop('r1') + (L(f'add r3,r3,lr; mov r3,r3,lsl #16; mov r3,r3,lsr #16; str r3,{at("SP")}') if extra else []) + \
    setseg(CS, 'r1') + L('mov r11,r2') + goto('r0')
op(0xCA, retf(imm16('lr', 'r2'))); op(0xCB, retf([]))
# r1 = 旗標字組（同 cpu_flags）；動到 r2 / the flags word, uses r2
GETFL = L(f'''and r2,r9,#0xFF; eor r2,r2,r2,lsr #4; eor r2,r2,r2,lsr #2; eor r2,r2,r2,lsr #1; tst r2,#1; mov r1,#0xF000; orr r1,r1,#2; orreq r1,r1,#4
    eor r2,r9,r10; and r2,r2,#0x10; orr r1,r1,r2; and r2,r8,#0xC0000000; orr r1,r1,r2,lsr #24; tst r8,{C}; orrne r1,r1,#1; tst r8,{V}; orrne r1,r1,#0x800
    ldr r2,{at("TF")}; orr r1,r1,r2,lsl #8; ldr r2,{at("IFL")}; orr r1,r1,r2,lsl #9; ldr r2,{at("DF")}; orr r1,r1,r2,lsl #10''')
# r1 -> 旗標；TF 由呼叫端先擋掉 / flags from r1; the caller has ruled TF out
SETFL = L(f'''and r8,r1,#0xC0; mov r8,r8,lsl #24; tst r1,#1; orrne r8,r8,{C}; tst r1,#0x800; orrne r8,r8,{V}
    tst r1,#4; moveq r9,#1; movne r9,#0; and r10,r1,#0x10; eor r10,r10,r9; mov r2,r1,lsr #9; and r2,r2,#1; str r2,{at("IFL")}
    mov r2,r1,lsr #10; and r2,r2,#1; str r2,{at("DF")}; mov r2,#0; str r2,{at("TF")}''')
op(0x9C, GETFL + PUSH1, False)
# TF=1 的 POPF、IRET 交給 C / POPF and IRET that set TF go to C
TFCHK = lambda o: L(f'ldr r3,{at("SP")}; ldr r12,{at(R["SB"]+4*SS)}; add r1,r3,#{o}; bic r1,r1,#0x10000; add r1,r1,#1; ldrb r1,[r12,r1]; tst r1,#1; bne slow')
op(0x9D, TFCHK(0) + pop('r1') + SETFL)
op(0xCF, TFCHK(4) + pop('r0') + pop('lr') + pop('r1') + SETFL + setseg(CS, 'lr') + L('mov r11,r2') + goto('r0'))
# INT n：21h、2Fh 可能由主機端處理，交給 C / 21h and 2Fh may be answered by the host, so they go to C
op(0xCD, L('ldrb r0,[r4],#1; cmp r0,#0x21; cmpne r0,#0x2F; beq slowm') + GETFL + push('r1') + L(f'ldr r1,{at(R["SR"]+4*CS)}') + push('r1') +
   L('sub r1,r4,r11') + push('r1') + L(f'mov r2,#0; str r2,{at("IFL")}; str r2,{at("TF")}; ldr r12,{at("M")}; add r12,r12,r0,lsl #2') +
   L('ldrb r1,[r12,#2]; ldrb r2,[r12,#3]; orr r1,r1,r2,lsl #8') + rd16('r0', 'r12', 'r2') + setseg(CS, 'r1') + L('mov r11,r2') + goto('r0'))
op(0xD7, L(f'ldrb r1,[r5]; ldr r2,{at("BX")}; ldr r12,{at("EDS")}; add r1,r1,r2; bic r1,r1,#0x10000; ldrb r1,[r12,r1]; strb r1,[r5]'))
# ---- E0-EB ----
# 迴圈與跳躍 / loops and jumps
DECCX = f'ldr r3,{at("CX")}; subs r3,r3,#1; addmi r3,r3,#0x10000; str r3,{at("CX")}; '
jcc(0xE0, DECCX + f'and r2,r8,{Z}; teq r2,{Z}; cmpne r3,#0', 'beq')
jcc(0xE2, DECCX + 'teq r3,#0', 'beq')
jcc(0xE3, f'ldr r3,{at("CX")}; teq r3,#0', 'bne')
op(0xE8, imm16('r1', 'r2') + L('sub r0,r4,r11') + jrel('r1') + L('mov r1,r0') + PUSH1, False)
op(0xE9, imm16('r1', 'r2') + jrel('r1'))
# JMP 0:0 是結束模擬器的約定，交給 C / a jump to 0:0 ends the emulator; C handles it
op(0xEA, imm16('r0', 'r1') + imm16('lr', 'r1') + L('orrs r1,r0,lr; subeq r4,r4,#4; beq slow') + setseg(CS, 'lr') + L('mov r11,r2') + goto('r0'))
op(0xEB, imm8s('r1') + jrel('r1'))
# REP MOVS，24 位元組以內；更長的、倒著的、繞回段首的、位移差 1 的（重疊時字組要先讀完）交給 C
# REP MOVS up to 24 bytes; longer, backward or wrapping ones, and those 1 byte apart, go to C
op(0xF3, L(f'''ldrb r0,[r4]; bic r1,r0,#1; cmp r1,#0xA4; bne slow; ldr r1,{at("CX")}; and r2,r0,#1; movs r0,r1,lsl r2; beq 2f; cmp r0,#24; bhi slow
    ldr r2,{at("DF")}; cmp r2,#0; bne slow; ldr r1,{at("SI")}; ldr r2,{at("DI")}; add r3,r1,r0; add r12,r2,r0; cmp r3,#0x10000; cmpls r12,#0x10000; bhi slow
    ldr r3,{at("EDS")}; ldr r12,{at(R["SB"]+4*ES)}; add r3,r3,r1; add r12,r12,r2; sub lr,r12,r3; cmp lr,#1; beq slow
    add r1,r1,r0; bic r1,r1,#0x10000; str r1,{at("SI")}; add r2,r2,r0; bic r2,r2,#0x10000; str r2,{at("DI")}; mov r1,#0; str r1,{at("CX")}
    1:; ldrb r1,[r3],#1; subs r0,r0,#1; strb r1,[r12],#1; bne 1b; 2:; add r4,r4,#1'''))
# ---- F5-FF ----
# 旗標指令、乘除、INC、DEC 和間接跳躍 / flag instructions, MUL and DIV, INC, DEC and indirect jumps
op(0xF5, L(f'eor r8,r8,{C}')); op(0xF8, L(f'bic r8,r8,{C}')); op(0xF9, L(f'orr r8,r8,{C}'))
for n, f, v in ((0xFA, 'IFL', 0), (0xFB, 'IFL', 1), (0xFC, 'DF', 0), (0xFD, 'DF', 1)): op(n, L(f'mov r1,#{v}; str r1,{at(f)}'))
for w in (0, 1):
    s = 16 if w else 24; rd = rd16('r3', 'r12', 'r2') if w else L('ldrb r3,[r12]'); wr = wr16('r9', 'r12', 'r2') if w else L('strb r9,[r12]')
    neg = out(L('mov r1,r3; mov r3,#0') + alu('SUB', w) + wr)
    inv = out(L('mvn r3,r3') + (wr16('r3', 'r12', 'r2') if w else L('strb r3,[r12]')))
    tst = out((imm16('r1', 'r2') if w else L('ldrb r1,[r4],#1')) + (T16 if w else T8))
    # MUL、IMUL：CF = OF = 高半部有意義 / the upper half is significant
    hi = L(f'bic r8,r8,{C}; bic r8,r8,{V}; orrne r8,r8,{C}; orrne r8,r8,{V}')
    if w:
        un = L('ldr r1,[r5]; mul r2,r3,r1; mov r1,r2,lsr #16; mov r3,r2,lsl #16; mov r3,r3,lsr #16; str r3,[r5]') + L(f'str r1,{at("DX")}; cmp r1,#0') + hi
        sg = L(f'''ldr r1,[r5]; mov r1,r1,lsl #16; mov r1,r1,asr #16; mov r3,r3,lsl #16; mov r3,r3,asr #16; mul r2,r3,r1; mov r1,r2,lsr #16
             mov r3,r2,lsl #16; mov r12,r3,lsr #16; str r12,[r5]; str r1,{at("DX")}; cmp r2,r3,asr #16''') + hi
    else:
        un = L('ldrb r1,[r5]; mul r2,r3,r1; str r2,[r5]; movs r1,r2,lsr #8') + hi
        sg = L('''ldrb r1,[r5]; mov r1,r1,lsl #24; mov r1,r1,asr #24; mov r3,r3,lsl #24; mov r3,r3,asr #24; mul r2,r3,r1
             mov r3,r2,lsl #16; mov r3,r3,lsr #16; str r3,[r5]; mov r3,r2,lsl #24; cmp r2,r3,asr #24''') + hi
    un, sg = out(un), out(sg)
    if w: dv = L(f'ldr r1,[r5]; ldr r2,{at("DX")}; cmp r2,r3; bhs slowd; orr r1,r1,r2,lsl #16; mov r3,r3,lsl #16; rsb r2,r3,#1')
    else: dv = L('ldr r1,[r5]; cmp r3,r1,lsr #8; bls slowd; mov r1,r1,lsl #16; mov r3,r3,lsl #24; rsb r2,r3,#0x10000')
    dv += L('adds r1,r1,r1; cmpcc r1,r3; addcs r1,r1,r2') * (16 if w else 8)
    dv += L(f'mov r2,r1,lsr #16; str r2,{at("DX")}; bic r1,r1,r2,lsl #16; str r1,[r5]') if w else L('mov r1,r1,lsr #16; str r1,[r5]')
    dv = out(dv)
    div = outx(L('tst r0,#8; bne slowm; str r4,[sp,#8]') + rmptr(w, rd + [f'b {dv}']))
    mul = outx(L(f'tst r0,#0x10; bne {div}') + rmptr(w, rd + L(f'tst r0,#8; beq {un}; b {sg}')))
    # DIV：逐位元，每位 3 個指令；餘數在上、商從下面補進來。溢位、除以 0 和 IDIV 交給 C
    # DIV, 3 instructions a bit: remainder on top, quotient entering below.  Overflow, zero and IDIV go to C
    op(0xF6+w, FETCHM + L(f'tst r0,#0x20; bne {mul}') + rmptr(w, rd + L(f'tst r0,#0x10; beq {tst}; tst r0,#8; beq {inv}; b {neg}')), False)
    dec = out(incdec(1, w) + wr)
    inc = incdec(0, w) + wr
    if not w: op(0xFE, FETCHM + rmptr(0, rd + L(f'tst r0,#8; bne {dec}') + inc))
    else:
        inc = out(inc); jmp = out(goto('r3')); psh = outx(L('mov r1,r3') + PUSH1)
        call = outx(L('sub r1,r4,r11; add r4,r11,r3') + PUSH1)
        farc = outx(isreg() + L('bhs slowm') + EA + L('ldrb lr,[r12,#2]; ldrb r2,[r12,#3]; orr lr,lr,r2,lsl #8') + rd16('r0', 'r12', 'r2') + L('b callf2'))
        # /5 遠程 JMP、/7、PUSH SP 交給 C / far JMP, /7 and PUSH SP go to C
        op(0xFF, FETCHM + L(f'and r2,r0,#0x38; cmp r2,#0x18; beq {farc}; cmp r2,#0x28; cmpne r2,#0x38; beq slowm; teq r0,#0xF4; beq slowm') +
           rmptr(1, rd + L(f'and r2,r0,#0x38; cmp r2,#0x10; beq {call}; bhi 1f; cmp r2,#8; beq {dec}; b {inc}; 1:; cmp r2,#0x20; beq {jmp}; b {psh}')), False)

# ---- 有效位址 / effective addresses：r0 = ModRM；r12 = 指標（ea）或位移（lea）；動到 r2 r3 / uses r2 r3 ----
# ea 直接用 ModRM 位元 7-6、2-0 當位移：rm 相隔 32 位元組，mod 相隔 2 KB，中間塞別的區塊
# ea uses ModRM bits 7-6 and 2-0 as they are: 32 bytes between rm, 2 KB between mod, other blocks in the gaps
def eatab(name, ptr):
    r = (['ea1:'] + ['mov r0,r0'] * 5 + ['ea:'] + L('and r2,r0,#0xC7; add pc,pc,r2,lsl #5; mov r0,r0') if ptr else [name + ':'] + L('and r2,r0,#0xC0; and r3,r0,#7; add r2,r3,r2,lsr #3; add pc,pc,r2,lsl #6; mov r0,r0'))
    parts = []
    regs = [('BX', 'SI'), ('BX', 'DI'), ('BP', 'SI'), ('BP', 'DI'), ('SI',), ('DI',), ('BP',), ('BX',)]
    for mod in range(3):
        for i, g in enumerate(regs):
            seg = 'ESS' if 'BP' in g else 'EDS'
            if mod == 0 and i == 6:
                c = L('ldrb r2,[r4],#1; ldrb r3,[r4],#1') + (L(f'ldr r12,{at("EDS")}; add r2,r2,r3,lsl #8; add r12,r12,r2') if ptr else L('add r12,r2,r3,lsl #8'))
            else:
                c = L(f'ldr r2,{at(g[0])}')
                if len(g) > 1: c += L(f'ldr r3,{at(g[1])}; add r2,r2,r3')
                if mod == 1: c += L('ldrb r3,[r4],#1; mov r3,r3,lsl #24; add r2,r2,r3,asr #24')
                if mod == 2: c += L('ldrb r3,[r4],#1; add r2,r2,r3; ldrb r3,[r4],#1; add r2,r2,r3,lsl #8')
                wrap = mod or len(g) > 1
                if ptr: c += L(f'ldr r12,{at(seg)}') + (L('mov r2,r2,lsl #16; add r12,r12,r2,lsr #16') if wrap else L('add r12,r12,r2'))
                else: c += L('mov r2,r2,lsl #16; mov r12,r2,lsr #16')
            c += L('mov pc,lr')
            k = 8 if ptr else 16
            if size(c) > k: x = lab('E'); tail.append([x + ':'] + c[k-1:]); c = c[:k-1] + ['b ' + x]
            r += c + ['mov r0,r0'] * (k - size(c))
        if ptr: parts.append(r); r = [f'ea{mod+2}:']
    return parts if ptr else r
EAT = eatab('ea', 1); tail.append(eatab('lea', 0))

# 組語的旗標（r8 r9 r10）換成 C 核心的 res、aux、cf，以及反方向
# The flags in r8, r9 and r10 to res, aux and cf of the C core, and back
FLAGSOUT = L(f'''eor r1,r9,r10; and r1,r1,#0x10; tst r8,{V}; orrne r1,r1,#0x8000; str r1,{at("AUX")}
    mov r1,r8,lsr #29; and r1,r1,#1; str r1,{at("CF")}; and r1,r9,#0xFF; mov r1,r1,lsl #16
    tst r8,{Z}; orreq r1,r1,#0x100; and r2,r8,{N}; orr r1,r1,r2; str r1,{at("RES")}''')
FLAGSIN = L(f'''ldr r1,{at("RES")}; ldr r2,{at("AUX")}; ldr r3,{at("CF")}
    eor r9,r1,r1,lsr #16; and r9,r9,#0xFF; and r10,r2,#0x10; eor r10,r10,r9
    and r8,r1,{N}; movs r1,r1,lsl #16; orreq r8,r8,{Z}; orr r8,r8,r3,lsl #29
    eor r2,r2,r2,lsl #1; tst r2,#0x10000; orrne r8,r8,{V}''')
# void cpu86_fast(Cpu *c, s32 n)：進入點 / the entry point
ENTRY = ['cpu86_fast:'] + L(f'''stmfd sp!,{{r4-r11,lr}}; sub sp,sp,#12; mov r5,r0; mov r6,r1
    ldr r2,{at("TOTAL")}; add r2,r2,r1; str r2,[sp]; mov r2,#0; str r2,[sp,#4]
    ldr r4,{at("PC")}; ldr r11,{at(R["SB"]+4*CS)}; ldr r7,1f; b 2f; 1:; .word slots; 2:''') + FLAGSIN + NEXT
# slow：由 C 做一個指令。slowm、slowd 是已經讀過 ModRM 或更多位元組時，先把 r4 退回去。
# leave1：C 要求停下來時的檢查；quit：寫回狀態並返回
# slow has C run one instruction; slowm and slowd first step r4 back over a ModRM byte or more already read.
# leave1 looks at why C asked to stop; quit writes the state back and returns
TAIL = ['slowd:'] + L('ldr r4,[sp,#8]') + ['slowm:'] + L('sub r4,r4,#1') + ['slow:'] + L(f'''sub r4,r4,#1; str r4,{at("PC")}''') + FLAGSOUT + L(f'''
    ldr r1,[sp]; ldr r2,[sp,#4]; sub r1,r1,r2; sub r1,r1,r6; sub r1,r1,#1; str r1,{at("TOTAL")}
    mov r0,r5; bl cpu86_slow; ldr r4,{at("PC")}; ldr r11,{at(R["SB"]+4*CS)}''') + FLAGSIN + L(f'''
    ldr r1,[sp]; ldr r2,[sp,#4]; ldr r3,{at("TOTAL")}; sub r1,r1,r2; sub r6,r1,r3; cmp r0,#0; bne leave1; cmp r6,#0; blt leave1''') + NEXT + \
    ['leave1:'] + L(f'''ldr r1,{at("TICK")}; cmp r1,#0; ble quit; ldr r1,{at("HALT")}; cmp r1,#0; bne quit; b 1f''') + \
    L(f'''1:; ldr r1,{at("TRAP")}; cmp r1,#1; bhi quit; bne 1f
    ldr r2,{at(R["SB"]+4*DS)}; ldr r3,{at(R["SB"]+4*SS)}; str r2,{at("EDS")}; str r3,{at("ESS")}; mov r1,#0; str r1,{at("TRAP")}
    1:; ldr r1,[sp,#4]; mov r2,#0; str r2,[sp,#4]; adds r6,r6,r1; ble quit''') + NEXT + \
    ['quit:'] + L(f'''ldr r1,[sp]; ldr r2,[sp,#4]; sub r1,r1,r2; sub r1,r1,r6; str r1,{at("TOTAL")}; str r4,{at("PC")}''') + FLAGSOUT + \
    L('add sp,sp,#12; ldmfd sp!,{r4-r11,pc}')

# 數完了：是段前綴造成的就還原、繼續，否則離開 / counted out: undo an override and go on, or leave
tail.append(['leave0:'] + L(f'''ldr r6,[sp,#4]; cmp r6,#0; beq quit; ldr r2,{at(R["SB"]+4*DS)}; ldr r3,{at(R["SB"]+4*SS)}; mov r1,#0
    str r1,[sp,#4]; str r1,{at("TRAP")}; str r2,{at("EDS")}; str r3,{at("ESS")}''') + NEXT)

# 組合整個檔案 / put the file together
o = ['.text', '.align 4', '.globl cpu86_fast'] + ENTRY + ['.align 4', 'slots:']
done = 0
# 排列：離 slots 幾條快取線（16 位元組）。ea 三張表的間隔裡放得下的就放進去，其他照順序
# 試過搜尋每塊的最佳位置，忙碌時的主因是放不下而不是衝突，實測沒有差別，所以不做
# Placement in 16-byte cache lines from `slots`: blocks fill the gaps between the ea tables, then go in order.
# Searching for better positions was tried and gained nothing: busy code misses for lack of room, not from conflicts
# 寫進產生的檔案當註解 / for the comments in the generated file
def names86():
    r8, r16 = 'AL CL DL BL AH CH DH BH'.split(), 'AX CX DX BX SP BP SI DI'.split()
    t = ['%s %s' % (o, f) for o in OPS for f in ('r/m8,r8', 'r/m16,r16', 'r8,r/m8', 'r16,r/m16', 'AL,i8', 'AX,i16', '', '')]
    for i, s in enumerate(('ES', 'CS', 'SS', 'DS')):
        t[6+8*i], t[7+8*i], t[0x26+8*i] = 'PUSH ' + s, 'POP ' + s, s + ':'
        t[0x27+8*i] = ('DAA', 'DAS', 'AAA', 'AAS')[i]
    t[0x0F] = 'HOST i8'
    t += ['%s %s' % (o, x) for o in ('INC', 'DEC', 'PUSH', 'POP') for x in r16]
    t += ['PUSHA', 'POPA', 'BOUND', '63', '64', '65', '66', '67', 'PUSH i16', 'IMUL r16,r/m16,i16', 'PUSH i8', 'IMUL r16,r/m16,i8', 'INSB', 'INSW', 'OUTSB', 'OUTSW']
    t += ['J' + x for x in 'O NO B AE E NE BE A S NS P NP L GE LE G'.split()]
    t += ['grp1 r/m8,i8', 'grp1 r/m16,i16', 'grp1 r/m8,i8', 'grp1 r/m16,i8', 'TEST r/m8,r8', 'TEST r/m16,r16', 'XCHG r/m8,r8', 'XCHG r/m16,r16',
          'MOV r/m8,r8', 'MOV r/m16,r16', 'MOV r8,r/m8', 'MOV r16,r/m16', 'MOV r/m16,sreg', 'LEA r16,m', 'MOV sreg,r/m16', 'POP r/m16', 'NOP']
    t += ['XCHG AX,' + x for x in r16[1:]] + 'CBW,CWD,CALL far,WAIT,PUSHF,POPF,SAHF,LAHF'.split(',')
    t += ['MOV AL,[i16]', 'MOV AX,[i16]', 'MOV [i16],AL', 'MOV [i16],AX', 'MOVSB', 'MOVSW', 'CMPSB', 'CMPSW', 'TEST AL,i8', 'TEST AX,i16',
          'STOSB', 'STOSW', 'LODSB', 'LODSW', 'SCASB', 'SCASW']
    t += ['MOV %s,i8' % x for x in r8] + ['MOV %s,i16' % x for x in r16]
    t += ['shift r/m8,i8', 'shift r/m16,i8', 'RET i16', 'RET', 'LES r16,m', 'LDS r16,m', 'MOV r/m8,i8', 'MOV r/m16,i16', 'ENTER', 'LEAVE',
          'RETF i16', 'RETF', 'INT 3', 'INT i8', 'INTO', 'IRET', 'shift r/m8,1', 'shift r/m16,1', 'shift r/m8,CL', 'shift r/m16,CL', 'AAM', 'AAD', 'SALC', 'XLAT']
    t += ['ESC'] * 8 + ['LOOPNE', 'LOOPE', 'LOOP', 'JCXZ', 'IN AL,i8', 'IN AX,i8', 'OUT i8,AL', 'OUT i8,AX', 'CALL', 'JMP', 'JMP far', 'JMP short',
          'IN AL,DX', 'IN AX,DX', 'OUT DX,AL', 'OUT DX,AX', 'LOCK', 'F1', 'REPNE', 'REP', 'HLT', 'CMC', 'grp3 r/m8', 'grp3 r/m16',
          'CLC', 'STC', 'CLI', 'STI', 'CLD', 'STD', 'INC/DEC r/m8', 'grp5 r/m16']
    assert len(t) == 256, len(t)
    return t
NAME = names86()
ABOUT = {
    'slowd': 'DIV 要交給 C：退回到指令開頭 / DIV goes to C: back to the start of the instruction',
    'slowm': '已讀過 ModRM，退回一個位元組 / the ModRM byte has been read: step back over it',
    'slow': '寫回狀態，由 cpu86_slow 執行一個指令，再讀回來 / state to Cpu, one instruction in C, state back',
    'leave1': 'C 要求停下來：計時器、HLT、單步或段前綴 / C asked to stop: timer, HLT, trap or a segment override',
    'quit': '寫回狀態並返回 cpu_run / write the state back and return to cpu_run',
    'leave0': '計數用完：段前綴造成的就還原後繼續 / count used up: undo a segment override and go on, else quit',
    'push1': '推入 r1 / push r1', 'pop1': '取出到位移 r0 的暫存器 / pop into the register at offset r0',
    'grp8': '80、82：ADD OR ADC SBB AND SUB XOR CMP，每格 16 個指令 / 16 instructions each',
    'grp16': '81、83，記憶體 / with a memory operand', 'grpreg': '81、83，暫存器 / with a register',
    'movseg': 'MOV 段暫存器 / MOV to ES, DS, SS', 'movds': 'MOV DS', 'movss': 'MOV SS',
    'callf': '遠程 CALL / far CALL', 'callf2': 'FF /3：r0 = 位移 offset、lr = 段 segment',
    'sh8': 'SHL、SHR、SAR，8 位元 / 8 bits', 'sh16': 'SHL、SHR、SAR，16 位元 / 16 bits',
    'sh8shr': 'SHR', 'sh16shr': 'SHR', 'sh8hi': 'SAR', 'sh16hi': 'SAR',
    'shnone': '次數是 0，旗標不變 / a count of 0 changes nothing', 'rot8': '旋轉 1 位元，8 位元 / rotate by one, 8 bits',
    'rot16': '旋轉 1 位元，16 位元 / rotate by one, 16 bits',
    'ea': '有效位址 -> r12 指標；接著是 mod 0 的表 / effective address to a pointer in r12; table for mod 0 follows',
    'ea1': '補空位，讓表對齊 / padding that aligns the table', 'ea2': '同上，mod 1：8 位元位移 / the same for mod 1, 8-bit displacement',
    'ea3': '同上，mod 2：16 位元位移 / the same for mod 2, 16-bit displacement', 'lea': 'LEA 用：只算位移 / for LEA: the offset only',
}
def owners():                                   # 自動命名的區塊屬於哪些 opcode / which opcodes use each unnamed block
    refs = lambda c: {w for x in c if not x.startswith('@') for w in re.findall(r'\b[A-Z]+_\d+r?\b', x)}
    own = {}
    def walk(c, n):
        for w in refs(c):
            if n in own.setdefault(w, set()): continue
            own[w].add(n)
            for t in tail:
                if any(x == w + ':' for x in t): walk(t, n)
    for n, c in slots.items(): walk(c, n)
    return own
items = []                                      # (線 line, 程式 code)
for n in range(256):
    c = slots.get(n) or ['b slow']
    done += c != ['b slow']
    items.append((n * SLOT // 4, ['@ %02X %s' % (n, NAME[n])] + c))
blocks = [(t[0][:-1], t) for t in [TAIL] + tail]
lines = lambda c: (size(c) + 3) // 4
end = 256 * SLOT // 4
for t, d in zip(EAT, (0, 2 + 128, 2 + 256)): items.append((end + d, t))     # ea 的三張表相隔 2 KB / tables 2 KB apart
used = {p + i for p, t in items for i in range(lines(t))}
for n, t in blocks:                             # 第一個放得下的地方 / first fit
    p = end
    while any(p + i in used for i in range(lines(t))): p += 1
    used |= {p + i for i in range(lines(t))}
    items.append((p, t))
at_line = 0
for p, c in sorted(items, key=lambda x: x[0]):
    assert p >= at_line, ('重疊 overlap', c[0])
    if p > at_line: o.append('.space %d' % (16 * (p - at_line)))
    o += c + (['.space %d' % (4 * (-size(c) % 4))] if size(c) % 4 else [])
    at_line = p + lines(c)
f = open(sys.argv[1], 'w')
f.write('''/* SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent */
/* 由 tools/mkarm.py 產生，不要直接改；說明也在那裡。
   Generated by tools/mkarm.py, which also explains it; do not edit.

   每個 opcode 一格，128 位元組；註解是 opcode 和它的 8086 指令，格子裡只有 b c86_slow 的由 C 核心執行。
   One slot of 128 bytes per opcode, headed by the opcode and its 8086 instruction; a slot holding only
   `b c86_slow` is left to the C core.
   r4 pc、r5 Cpu*、r6 剩餘指令數 count、r7 格子起點 slots、r8 旗標 flags NZCV、r9 結果 result、r10 a^b、r11 CS 基底 base */
#include "cpu86.h"
#ifdef CPU86_ARM
#if __GNUC__ >= 4
#define OFS(f) __builtin_offsetof(Cpu, f)
#else
#define OFS(f) ((unsigned long)&((Cpu *)0)->f)
#endif
/* 位移對不上就編不過 / fails to compile if the offsets do not match */
typedef char check_layout[OFS(eds) == 32 && OFS(res) == 40 && OFS(sb) == 64 &&
    OFS(sr) == 80 && OFS(pc) == 100 && OFS(trap) == 120 ? 1 : -1];
__asm__(
''')
P = 'c86_'
names = {x[:-1] for x in o if x.endswith(':') and not x[0].isdigit()} - {'cpu86_fast'}
own = owners()
def note(x):                                    # 標籤前的註解 / the comment before a label
    k = x[:-1]
    if k in ABOUT: return ABOUT[k]
    if k in own and k[0] != 'N':
        l = sorted(own[k]); s = '、'.join('%02X' % n for n in l[:8]) + ('…' if len(l) > 8 else '')
        return s + (' ' + NAME[l[0]] if len(l) == 1 else '') + '（續 / continued）'
for x in o:
    if x.startswith('@'): f.write('/* ---- %s ---- */\n' % x[2:]); continue
    if x.endswith(':') and note(x): f.write('/* %s */\n' % note(x))
    x = re.sub(r'(?<![\w.#])([A-Za-z_]\w*)', lambda k: P + k.group(1) if k.group(1) in names and not x.startswith('@') else k.group(1), x)
    f.write('"%s%s\\n"\n' % ('' if x.endswith(':') or x[0] in '.@' else '\t', x))
f.write(');\n#endif\n')
print(done, 'opcodes')
