; SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent
; CGA 測試：每按一鍵換一個畫面 / CGA test: a key moves to the next screen
        cpu 8086
        org 100h
        mov     ax,4                    ; 320x200：BIOS 寫點、文字、直接寫記憶體 / pixels, text, direct writes
        int     10h
        call    bars
        call    text
        mov     cx,320                  ; 對角線 / a diagonal
.p:     mov     ax,cx
        mov     bl,2
        div     bl
        xor     ah,ah
        mov     dx,ax
        mov     ax,0C03h
        push    cx
        int     10h
        pop     cx
        loop    .p
        call    key
        mov     ax,0B00h                ; 調色盤 0、藍底 / palette 0 on blue
        mov     bx,0100h
        int     10h
        mov     ax,0B00h
        mov     bx,0001h
        int     10h
        call    key
        mov     ax,0601h                ; 捲動一列 / scroll one row
        mov     bh,0AAh
        xor     cx,cx
        mov     dx,1827h
        int     10h
        call    key
        mov     ax,6
        int     10h
        call    bars
        call    text
        call    key
        mov     ax,1                    ; 40 欄 / 40 columns
        int     10h
        call    text
        mov     ah,2
        mov     bh,0
        mov     dx,0C05h
        int     10h
        call    key
        mov     ax,3                    ; 換頁 / page flipping
        int     10h
        mov     ax,0501h
        int     10h
        call    text
        call    key
        mov     ax,3
        int     10h
        mov     ax,4C00h
        int     21h
; 等一個按鍵。/ Waits for a key.
key:    xor     ah,ah
        int     16h
        ret
; 用 BIOS 的打字機輸出印出 msg。/ Prints msg through the BIOS teletype call.
text:   mov     si,msg
.n:     lodsb
        or      al,al
        jz      .r
        mov     ah,0Eh
        mov     bl,2
        int     10h
        jmp     .n
.r:     ret
bars:   mov     ax,0B800h               ; 下半部：四種顏色的直條 / stripes in the lower half
        mov     es,ax
        cld
        mov     di,50*80
        mov     cx,50*40
        mov     ax,0E41Bh
        push    cx
        rep     stosw
        pop     cx
        mov     di,2000h+50*80
        rep     stosw
        ret
msg:    db      13,10,"CGA test  0123 ABC abc",13,10,0DAh,0C4h,0C4h,0BFh," press a key",0
