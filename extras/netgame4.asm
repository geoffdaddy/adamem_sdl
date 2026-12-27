; ============================================================
; NETGAME4 - frame for a 4 player ColecoVision network game
; Player 1 is the HOST: it owns the game. Players 2-4 only send
; their joystick and draw what the host tells them.
; Link: 16550 UART at 10h (ADAMEm option -link).
;   packet      AA 55 len data crc8(len+data, poly 07h)
;   to host     49h, player 1-3, joystick
;   to players  53h, who is playing (bits 0-3), 14 bytes of STATE
; The demo: four dots chase a star, one point per catch.
; Put your own game in: game_init, game_update, draw, STATE.
; NMI is off: the main loop waits for vblank by reading the VDP
; status, and reads the serial port the whole time it waits.
; ============================================================
VDP_DAT  .equ 0BEH
VDP_CTL  .equ 0BFH
UART     .equ 10H
ULSR     .equ 15H
USCR     .equ 17H

STATE    .equ 7000H         ; 14 bytes, sent by the host as they are
PX       .equ 7000H         ; x,y for players 1-4 (8 bytes)
SCORE    .equ 7008H         ; 4 bytes, 0-99
STARX    .equ 700CH
STARY    .equ 700DH
MASK     .equ 700EH         ; bit n = player n+1 is playing
ME       .equ 700FH         ; 0 = host, 1-3
PAD      .equ 7010H         ; my joystick: 1 up 2 right 4 down 8 left 40h fire
INPUT    .equ 7011H         ; host: joystick of players 1-4
AGE      .equ 7015H         ; host: frames until a silent player leaves (4)
HEARD    .equ 7019H         ; player: frames since the host was heard, counting down
TICK     .equ 701AH         ; frame counter for sending
RXN      .equ 701BH         ; receiver: position in the packet
RXLEN    .equ 701CH
RXCRC    .equ 701DH
TXCRC    .equ 701EH
STARN    .equ 701FH         ; which star position is next
OLDPAD   .equ 7020H
RXBUF    .equ 7030H         ; 16 bytes
TXBUF    .equ 7040H         ; 16 bytes
STACK    .equ 73B9H
TIMEOUT  .equ 180           ; 3 seconds

        .org 8000H
        .db 55H,0AAH        ; no title screen
        .dw 0,0,0,0
        .dw start
        jp ret_only         ; RST 08h-38h
        jp ret_only
        jp ret_only
        jp ret_only
        jp ret_only
        jp ret_only
        jp ret_only
        jp nmi              ; NMI (never enabled)
ret_only:
        ret
nmi:
        retn

start:
        di
        ld sp,STACK
        in a,(VDP_CTL)
        ld hl,7000H         ; clear the variables
        ld de,7001H
        ld bc,004FH
        ld (hl),0
        ldir
        call vdp_setup
        ld a,55H            ; is there a UART?
        out (USCR),a
        in a,(USCR)
        cp 55H
        jr z,have_uart
        ld hl,1800H+32*11+5
        ld de,s_nolink
        call print
halt_here:
        jr halt_here
have_uart:
        call uart_setup
        call lobby
        call cls
        call game_init

; ---- main loop: once per video frame -------------------------
main:
        call wait_frame     ; also receives
        call draw           ; first, while the screen is being retraced
        call read_pad
        ld hl,TICK
        inc (hl)
        ld a,(ME)
        or a
        jr nz,as_player
        ld a,(PAD)          ; host
        ld (INPUT),a
        call game_update
        ld a,(TICK)
        and 3               ; send the state 15 times a second
        call z,send_state
        jr main
as_player:
        ld hl,HEARD
        ld a,(hl)
        or a
        jr z,ap_1
        dec (hl)
ap_1:
        ld a,(TICK)
        and 3
        call z,send_input
        jr main

wait_frame:
        call net_poll
        in a,(VDP_CTL)
        and 80H
        jr z,wait_frame
        ret

read_pad:
        out (0C0H),a        ; joystick mode
        nop
        nop
        in a,(0FCH)
        cpl
        and 4FH
        ld (PAD),a
        ret

; ---- choose a player number: up/down, then fire --------------
lobby:
        ld hl,1800H+32*6+8
        ld de,s_title
        call print
        ld hl,1800H+32*10+7
        ld de,s_choose
        call print
        ld hl,1800H+32*18+6
        ld de,s_host
        call print
lb_show:
        ld hl,1800H+32*13+12
        ld de,s_player
        call print
        ld a,(ME)
        add a,31H
        call putc
lb_wait:
        call wait_frame
        call read_pad
        ld a,(OLDPAD)
        cpl
        ld b,a
        ld a,(PAD)
        ld (OLDPAD),a
        and b               ; newly pressed
        ld b,a
        and 40H
        ret nz
        ld a,b
        and 5               ; up or down
        jr z,lb_wait
        ld c,1
        and 1
        jr z,lb_add
        ld c,3              ; up = one less, modulo 4
lb_add:
        ld a,(ME)
        add a,c
        and 3
        ld (ME),a
        jr lb_show

; ---- the game ------------------------------------------------
game_init:
        ld hl,init_state
        ld de,STATE
        ld bc,14
        ldir
        ld a,1
        ld (MASK),a
        ret
init_state:
        .db 40,40, 200,40, 40,140, 200,140     ; players 1-4
        .db 0,0,0,0                            ; scores
        .db 120,88                             ; star

; host only: move everyone, catch the star
game_update:
        ld c,0              ; C = player 0-3
gu_loop:
        call is_playing
        jr z,gu_next
        ld b,0
        ld hl,INPUT
        add hl,bc
        ld e,(hl)           ; E = joystick
        ld hl,PX
        add hl,bc
        add hl,bc           ; HL = x of this player
        bit 1,e             ; right
        jr z,gu_1
        ld a,(hl)
        cp 240
        jr nc,gu_1
        add a,2
        ld (hl),a
gu_1:
        bit 3,e             ; left
        jr z,gu_2
        ld a,(hl)
        sub 2
        jr c,gu_2
        ld (hl),a
gu_2:
        inc hl              ; y
        bit 2,e             ; down
        jr z,gu_3
        ld a,(hl)
        cp 172
        jr nc,gu_3
        add a,2
        ld (hl),a
gu_3:
        bit 0,e             ; up
        jr z,gu_4
        ld a,(hl)
        cp 12
        jr c,gu_4
        sub 2
        ld (hl),a
gu_4:
        ld a,(STARY)        ; within 7 pixels of the star?
        sub (hl)
        add a,7
        cp 15
        jr nc,gu_next
        dec hl
        ld a,(STARX)
        sub (hl)
        add a,7
        cp 15
        jr nc,gu_next
        ld hl,SCORE
        add hl,bc
        ld a,(hl)
        inc a
        cp 100
        jr c,gu_5
        xor a
gu_5:
        ld (hl),a
        call new_star
gu_next:
        inc c
        ld a,c
        cp 4
        jr nz,gu_loop
        ld c,1              ; drop players who went silent
gu_age:
        ld b,0
        ld hl,AGE
        add hl,bc
        ld a,(hl)
        or a
        jr z,gu_a2
        dec (hl)
        jr nz,gu_a2
        call bit_of_c
        cpl
        ld hl,MASK
        and (hl)
        ld (hl),a
gu_a2:
        inc c
        ld a,c
        cp 4
        jr nz,gu_age
        ret

new_star:
        ld a,(STARN)
        inc a
        and 7
        ld (STARN),a
        add a,a
        ld e,a
        ld d,0
        ld hl,star_tab
        add hl,de
        ld a,(hl)
        ld (STARX),a
        inc hl
        ld a,(hl)
        ld (STARY),a
        ret
star_tab:
        .db 120,88, 30,30, 210,150, 120,30, 30,150, 210,30, 70,100, 170,70

; C = player -> A = its bit
bit_of_c:
        push bc
        ld b,c
        inc b
        ld a,80H
bo_l:
        rlca
        djnz bo_l
        pop bc
        ret
; C = player -> Z set if not playing
is_playing:
        call bit_of_c
        ld hl,MASK
        and (hl)
        ret

; ---- drawing -------------------------------------------------
draw:
        ld hl,1B00H         ; sprite table
        call vram_write
        ld c,0
dr_spr:
        call is_playing
        ld b,0
        ld hl,PX
        add hl,bc
        add hl,bc
        inc hl
        ld a,(hl)
        jr nz,dr_1
        ld a,0C0H           ; not playing: below the screen
dr_1:
        out (VDP_DAT),a     ; y
        dec hl
        ld a,(hl)
        nop
        out (VDP_DAT),a     ; x
        ld hl,colours
        add hl,bc
        xor a
        nop
        out (VDP_DAT),a     ; pattern 0
        ld a,(hl)
        nop
        out (VDP_DAT),a     ; colour
        inc c
        ld a,c
        cp 4
        jr nz,dr_spr
        ld a,(STARY)
        out (VDP_DAT),a
        ld a,(STARX)
        nop
        out (VDP_DAT),a
        ld a,1
        nop
        out (VDP_DAT),a     ; pattern 1
        ld a,11
        nop
        out (VDP_DAT),a
        ld a,0D0H           ; end of sprites
        nop
        out (VDP_DAT),a
        ld c,0              ; scores: P1 00  P2 00  ...
dr_sc:
        ld a,c
        add a,a
        add a,a
        add a,a             ; 8 columns each
        inc a
        ld l,a
        ld h,18H
        call vram_write
        ld a,50H
        out (VDP_DAT),a
        ld a,c
        add a,31H
        nop
        out (VDP_DAT),a
        ld a,20H
        nop
        out (VDP_DAT),a
        ld b,0
        ld hl,SCORE
        add hl,bc
        ld a,(hl)
        ld d,30H
dr_t:
        cp 10
        jr c,dr_u
        sub 10
        inc d
        jr dr_t
dr_u:
        add a,30H
        ld e,a
        ld a,d
        out (VDP_DAT),a
        ld a,e
        nop
        out (VDP_DAT),a
        inc c
        ld a,c
        cp 4
        jr nz,dr_sc
        ld hl,1800H+32*23+1
        ld de,s_you
        call print
        ld a,(ME)
        add a,31H
        call putc
        ld a,(ME)
        or a
        ret z
        ld de,s_ok
        ld a,(HEARD)
        or a
        jr nz,dr_st
        ld de,s_nohost
dr_st:
        ld hl,1800H+32*23+16
        jp print

colours:
        .db 7,9,3,13        ; cyan, red, green, magenta

; ---- network -------------------------------------------------
uart_setup:
        ld a,83H
        out (UART+3),a
        ld a,12             ; divisor (match your hardware)
        out (UART),a
        xor a
        out (UART+1),a
        ld a,3
        out (UART+3),a      ; 8N1
        ld a,7
        out (UART+2),a      ; FIFO on and empty
        xor a
        out (UART+1),a
        out (UART+4),a
        ret

; take every byte that has arrived
net_poll:
        in a,(ULSR)
        and 1
        ret z
        in a,(UART)
        call rx_byte
        jr net_poll

rx_byte:
        ld c,a
        ld a,(RXN)
        or a
        jr nz,rx_1
        ld a,c
        cp 0AAH
        ret nz
        jr rx_step
rx_1:
        cp 1
        jr nz,rx_2
        ld a,c
        cp 55H
        jr z,rx_step
        jr rx_reset
rx_2:
        cp 2
        jr nz,rx_3
        ld a,c
        dec a
        cp 16
        jr nc,rx_reset      ; length must be 1-16
        ld a,c
        ld (RXLEN),a
        xor a
        call crc_add
        ld (RXCRC),a
        jr rx_step
rx_3:
        sub 3
        ld e,a              ; E = index in the data
        ld a,(RXLEN)
        cp e
        jr z,rx_end
        ld d,0
        ld hl,RXBUF
        add hl,de
        ld (hl),c
        ld a,(RXCRC)
        call crc_add
        ld (RXCRC),a
rx_step:
        ld hl,RXN
        inc (hl)
        ret
rx_end:
        ld a,(RXCRC)
        cp c
        call z,on_packet
rx_reset:
        xor a
        ld (RXN),a
        ret

; A = crc so far, C = byte -> A = new crc    clobbers B
crc_add:
        xor c
        ld b,8
ca_l:
        add a,a
        jr nc,ca_n
        xor 07H
ca_n:
        djnz ca_l
        ret

on_packet:
        ld a,(ME)
        or a
        jr nz,op_player
        ld a,(RXBUF)        ; host: a joystick report
        cp 49H
        ret nz
        ld a,(RXBUF+1)
        dec a
        cp 3
        ret nc              ; only players 1-3 report
        inc a
        ld c,a
        ld b,0
        ld hl,INPUT
        add hl,bc
        ld a,(RXBUF+2)
        ld (hl),a
        ld hl,AGE
        add hl,bc
        ld (hl),TIMEOUT
        call bit_of_c
        ld hl,MASK
        or (hl)
        ld (hl),a
        ret
op_player:
        ld a,(RXBUF)        ; player: the state from the host
        cp 53H
        ret nz
        ld a,(RXBUF+1)
        ld (MASK),a
        ld hl,RXBUF+2
        ld de,STATE
        ld bc,14
        ldir
        ld a,TIMEOUT
        ld (HEARD),a
        ret

send_input:
        ld hl,TXBUF
        ld (hl),49H
        inc hl
        ld a,(ME)
        ld (hl),a
        inc hl
        ld a,(PAD)
        ld (hl),a
        ld b,3
        jr send_packet
send_state:
        ld hl,STATE
        ld de,TXBUF+2
        ld bc,14
        ldir
        ld a,53H
        ld (TXBUF),a
        ld a,(MASK)
        ld (TXBUF+1),a
        ld b,16
; B = length (1-16) of the data in TXBUF
send_packet:
        ld a,0AAH
        call uart_put
        ld a,55H
        call uart_put
        xor a
        ld (TXCRC),a
        ld a,b
        call tx_crc
        ld hl,TXBUF
sp_l:
        ld a,(hl)
        push bc
        call tx_crc
        pop bc
        inc hl
        djnz sp_l
        ld a,(TXCRC)
        jr uart_put
; send A and add it to the crc    clobbers C
tx_crc:
        ld c,a
        push bc
        ld a,(TXCRC)
        call crc_add
        ld (TXCRC),a
        pop bc
        ld a,c
uart_put:
        push af
        ld d,0
up_w:
        in a,(ULSR)
        and 20H
        jr nz,up_go
        dec d
        jr nz,up_w
up_go:
        pop af
        out (UART),a
        ret

; ---- video ---------------------------------------------------
vdp_setup:
        ld hl,vdp_regs
        ld b,8
        ld c,80H
vs_r:
        ld a,(hl)
        out (VDP_CTL),a
        ld a,c
        out (VDP_CTL),a
        inc hl
        inc c
        djnz vs_r
        ld hl,0             ; clear all VRAM
        call vram_write
        ld bc,4000H
vs_c:
        xor a
        out (VDP_DAT),a
        dec bc
        ld a,b
        or c
        jr nz,vs_c
        ld hl,2000H         ; white on transparent
        call vram_write
        ld b,32
vs_col:
        ld a,0F0H
        out (VDP_DAT),a
        djnz vs_col
        ld hl,0100H         ; characters 20h-5Fh
        call vram_write
        ld hl,font
        ld bc,0200H
vs_f:
        ld a,(hl)
        out (VDP_DAT),a
        inc hl
        dec bc
        ld a,b
        or c
        jr nz,vs_f
        ld hl,3800H         ; sprite patterns: dot, star
        call vram_write
        ld hl,sprites
        ld b,16
vs_s:
        ld a,(hl)
        out (VDP_DAT),a
        inc hl
        djnz vs_s
        ld hl,1B00H
        call vram_write
        ld a,0D0H
        out (VDP_DAT),a
        call cls
        ld a,0C0H           ; screen on, NMI off
        out (VDP_CTL),a
        ld a,81H
        out (VDP_CTL),a
        ret
vdp_regs:
        .db 00H,80H,06H,80H,00H,36H,07H,01H
sprites:
        .db 3CH,7EH,0FFH,0FFH,0FFH,0FFH,7EH,3CH
        .db 18H,18H,0FFH,7EH,3CH,7EH,66H,00H

vram_write:
        ld a,l
        out (VDP_CTL),a
        ld a,h
        or 40H
        out (VDP_CTL),a
        ret
cls:
        ld hl,1800H
        call vram_write
        ld bc,768
cl_l:
        ld a,20H
        out (VDP_DAT),a
        dec bc
        ld a,b
        or c
        jr nz,cl_l
        ret
; HL = screen address, DE = 0-terminated text. HL ends after it.
print:
        call vram_write
pr_l:
        ld a,(de)
        or a
        ret z
        out (VDP_DAT),a
        inc de
        inc hl
        jr pr_l
; write A at HL
putc:
        push af
        call vram_write
        pop af
        out (VDP_DAT),a
        inc hl
        ret

s_nolink:
        .db "NO SERIAL LINK FOUND",0
s_title:
        .db "NETWORK  GAME",0
s_choose:
        .db "UP/DOWN THEN FIRE",0
s_player:
        .db "PLAYER ",0
s_host:
        .db "PLAYER 1 IS THE HOST",0
s_you:
        .db "YOU ARE P",0
s_ok:
        .db "LINKED ",0
s_nohost:
        .db "NO HOST",0

; 8x8 characters 20h-5Fh
font:
        .db 000H,000H,000H,000H,000H,000H,000H,000H      ; 20h
        .db 020H,020H,020H,020H,020H,000H,020H,000H      ; 21h
        .db 050H,050H,000H,000H,000H,000H,000H,000H      ; 22h
        .db 050H,050H,0F8H,050H,0F8H,050H,050H,000H      ; 23h
        .db 020H,078H,0A0H,070H,028H,0F0H,020H,000H      ; 24h
        .db 0C8H,0C8H,010H,020H,040H,098H,098H,000H      ; 25h
        .db 060H,090H,0A0H,040H,0A8H,090H,068H,000H      ; 26h
        .db 020H,020H,040H,000H,000H,000H,000H,000H      ; 27h
        .db 010H,020H,040H,040H,040H,020H,010H,000H      ; 28h
        .db 040H,020H,010H,010H,010H,020H,040H,000H      ; 29h
        .db 000H,050H,020H,0F8H,020H,050H,000H,000H      ; 2Ah
        .db 000H,020H,020H,0F8H,020H,020H,000H,000H      ; 2Bh
        .db 000H,000H,000H,000H,020H,020H,040H,000H      ; 2Ch
        .db 000H,000H,000H,0F8H,000H,000H,000H,000H      ; 2Dh
        .db 000H,000H,000H,000H,000H,060H,060H,000H      ; 2Eh
        .db 004H,008H,010H,020H,040H,080H,000H,000H      ; 2Fh
        .db 070H,088H,098H,0A8H,0C8H,088H,070H,000H      ; 30h
        .db 020H,060H,020H,020H,020H,020H,070H,000H      ; 31h
        .db 070H,088H,008H,010H,020H,040H,0F8H,000H      ; 32h
        .db 070H,088H,008H,030H,008H,088H,070H,000H      ; 33h
        .db 010H,030H,050H,090H,0F8H,010H,010H,000H      ; 34h
        .db 0F8H,080H,0F0H,008H,008H,088H,070H,000H      ; 35h
        .db 030H,040H,080H,0F0H,088H,088H,070H,000H      ; 36h
        .db 0F8H,008H,010H,020H,040H,040H,040H,000H      ; 37h
        .db 070H,088H,088H,070H,088H,088H,070H,000H      ; 38h
        .db 070H,088H,088H,078H,008H,010H,060H,000H      ; 39h
        .db 000H,060H,060H,000H,060H,060H,000H,000H      ; 3Ah
        .db 000H,060H,060H,000H,060H,020H,040H,000H      ; 3Bh
        .db 010H,020H,040H,080H,040H,020H,010H,000H      ; 3Ch
        .db 000H,000H,0F8H,000H,0F8H,000H,000H,000H      ; 3Dh
        .db 080H,040H,020H,010H,020H,040H,080H,000H      ; 3Eh
        .db 070H,088H,008H,010H,020H,000H,020H,000H      ; 3Fh
        .db 070H,088H,0B8H,0A8H,0B8H,080H,070H,000H      ; 40h
        .db 070H,088H,088H,0F8H,088H,088H,088H,000H      ; 41h
        .db 0F0H,088H,088H,0F0H,088H,088H,0F0H,000H      ; 42h
        .db 070H,088H,080H,080H,080H,088H,070H,000H      ; 43h
        .db 0F0H,088H,088H,088H,088H,088H,0F0H,000H      ; 44h
        .db 0F8H,080H,080H,0F0H,080H,080H,0F8H,000H      ; 45h
        .db 0F8H,080H,080H,0F0H,080H,080H,080H,000H      ; 46h
        .db 070H,088H,080H,0B8H,088H,088H,070H,000H      ; 47h
        .db 088H,088H,088H,0F8H,088H,088H,088H,000H      ; 48h
        .db 070H,020H,020H,020H,020H,020H,070H,000H      ; 49h
        .db 038H,010H,010H,010H,010H,090H,060H,000H      ; 4Ah
        .db 088H,090H,0A0H,0C0H,0A0H,090H,088H,000H      ; 4Bh
        .db 080H,080H,080H,080H,080H,080H,0F8H,000H      ; 4Ch
        .db 088H,0D8H,0A8H,0A8H,088H,088H,088H,000H      ; 4Dh
        .db 088H,0C8H,0A8H,098H,088H,088H,088H,000H      ; 4Eh
        .db 070H,088H,088H,088H,088H,088H,070H,000H      ; 4Fh
        .db 0F0H,088H,088H,0F0H,080H,080H,080H,000H      ; 50h
        .db 070H,088H,088H,088H,0A8H,090H,068H,000H      ; 51h
        .db 0F0H,088H,088H,0F0H,0A0H,090H,088H,000H      ; 52h
        .db 078H,080H,080H,070H,008H,008H,0F0H,000H      ; 53h
        .db 0F8H,020H,020H,020H,020H,020H,020H,000H      ; 54h
        .db 088H,088H,088H,088H,088H,088H,070H,000H      ; 55h
        .db 088H,088H,088H,088H,088H,050H,020H,000H      ; 56h
        .db 088H,088H,088H,0A8H,0A8H,0D8H,088H,000H      ; 57h
        .db 088H,088H,050H,020H,050H,088H,088H,000H      ; 58h
        .db 088H,088H,050H,020H,020H,020H,020H,000H      ; 59h
        .db 0F8H,008H,010H,020H,040H,080H,0F8H,000H      ; 5Ah
        .db 070H,040H,040H,040H,040H,040H,070H,000H      ; 5Bh
        .db 080H,040H,020H,010H,008H,000H,000H,000H      ; 5Ch
        .db 070H,010H,010H,010H,010H,010H,070H,000H      ; 5Dh
        .db 020H,050H,088H,000H,000H,000H,000H,000H      ; 5Eh
        .db 000H,000H,000H,000H,000H,000H,000H,0F8H      ; 5Fh

        .end
