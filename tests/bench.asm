; SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent
; 固定工作量的速度測試，印出各項花了幾個 1/18.2 秒 / fixed work, timed in 1/18.2 s ticks
        cpu 8086
        org 100h
        mov     bx,1000h                ; 還掉多餘的記憶體，留 64 KB / give back memory beyond 64 KB
        mov     ah,4Ah
        int     21h
        ; 依序執行 tests 表裡的每一項：重複 count 次，前後各讀一次時刻，相減就是花費。
        ; Goes through the table at tests: each entry runs count times, with the clock read before and after.
        mov     si,tests
.next:  lodsw
        or      ax,ax
        jz      .done
        push    si
        mov     bp,ax
        call    ticks
        push    dx
        mov     cx,[count]
.rep:   push    cx
        call    bp
        pop     cx
        loop    .rep
        call    ticks
        pop     ax
        sub     dx,ax
        pop     si
.name:  lodsb                           ; 名稱 / the name
        or      al,al
        jz      .num
        call    putc
        jmp     .name
.num:   mov     ax,dx
        call    dec
        jmp     .next
.done:  mov     ax,4C00h
        int     21h
ticks:  xor     ah,ah                   ; DX = 時刻 / the time
        int     1Ah
        ret
; 印一個字，保留 DX。/ Prints a character, keeping DX.
putc:   push    dx
        mov     dl,al
        mov     ah,2
        int     21h
        pop     dx
        ret
; 以十進位印出 AX，然後換行。/ Prints AX in decimal and a new line.
dec:    mov     bx,10
        xor     cx,cx
.a:     xor     dx,dx
        div     bx
        push    dx
        inc     cx
        or      ax,ax
        jnz     .a
.b:     pop     ax
        add     al,'0'
        call    putc
        loop    .b
        mov     al,13
        call    putc
        mov     al,10
        jmp     putc

; 篩質數 / sieve of 8190 flags
sieve:  mov     di,buf
        mov     cx,8190
        mov     al,1
        rep     stosb
        xor     si,si
.o:     cmp     byte [buf+si],0
        je      .n
        mov     ax,si
        add     ax,ax
        add     ax,3                    ; 質數 / the prime
        mov     bx,si
        add     bx,ax
.k:     cmp     bx,8190
        jae     .n
        mov     byte [buf+bx],0
        add     bx,ax
        jmp     .k
.n:     inc     si
        cmp     si,8190
        jb      .o
        ret
; 氣泡排序 100 個字組 / bubble sort of 100 words
sort:   mov     di,buf
        mov     cx,100
        mov     ax,12345
.f:     mov     dx,25173
        mul     dx
        add     ax,13849
        stosw
        loop    .f
        mov     cx,99
.p:     push    cx
        mov     bx,buf
.c:     mov     ax,[bx]
        cmp     ax,[bx+2]
        jbe     .s
        xchg    ax,[bx+2]
        mov     [bx],ax
.s:     inc     bx
        inc     bx
        loop    .c
        pop     cx
        loop    .p
        ret
; 逐字處理：大小寫、檢查碼 / per-character work through ES: and a call
text:   mov     si,100h
        mov     di,buf
        mov     cx,1500
.l:     lodsb
        call    up
        mov     [es:di],al
        inc     di
        add     dl,al
        adc     dh,0
        shl     dx,1
        loop    .l
        ret
; AL 轉大寫，並刻意用到 PUSH、POP 和條件跳躍。/ Upper-cases AL; uses PUSH, POP and jumps on purpose.
up:     push    bx
        mov     bl,al
        cmp     bl,'a'
        jb      .x
        cmp     bl,'z'
        ja      .x
        sub     al,20h
.x:     pop     bx
        ret
; DOS 呼叫：找檔案、配置記憶體。程式碼面積大，看得出快取的影響；前三項都放得進 8 KB 快取
; DOS calls: find files, allocate memory.  Covers far more code, so it shows the cache; the first three fit in 8 KB
dos:    mov     dx,dta
        mov     ah,1Ah
        int     21h
        mov     cx,3
.o:     push    cx
        mov     ah,4Eh
        mov     cx,10h
        mov     dx,all
        int     21h
.f:     jc      .m
        mov     ah,4Fh
        int     21h
        jmp     .f
.m:     mov     bx,10
        mov     ah,48h
        int     21h
        jc      .n
        mov     es,ax
        mov     ah,49h
        int     21h
        push    ds
        pop     es
.n:     pop     cx
        loop    .o
        ret
all:    db      "A:\*.*",0
; 重複次數和測試項目表：每項是副程式位址加名稱，0 結束。
; The repeat count, and the table of tests: address of the routine and its name, ending with 0.
count:  dw      100
tests:  dw      sieve
        db      "sieve ",0
        dw      sort
        db      "sort  ",0
        dw      text
        db      "text  ",0
        dw      dos
        db      "dos   ",0
        dw      0
dta     equ     80h
buf:
