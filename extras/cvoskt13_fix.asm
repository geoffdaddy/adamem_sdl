; ============================================================
; CVOS v0.13 - cooperative multitasking kernel, stock ColecoVision
; FIX copy of cvoskt13.asm (link driver only, untested on hardware):
;  - bb_end clears NETREQ before it turns the NMI back on
;  - bb_end drops the old VDP frame flag first, so NMIs cannot nest
;  - three extra stop-bit delays so the receiver keeps up between bytes
;  - BB*/CP* delays retuned from about 8750 to about 9600 baud
;  - TX line driven high, then a pause, before a BB/CP transfer
; TASM 3.1 (Telemark) dialect.  UNTESTED first draft.
;
; Build:   tasm -80 -b cvos_v13_tasm.asm cvos.rom
; v0.13: NET link driver with three backends and one packet layer
;        (AA 55 len data crc8): 1 = 16550 UART at NETBASE..+7, 2 = bit-bang
;        latch at NETBASE+8, 3 = player-2 controller port cable (no board).
;        Commands NET, NETTEST, SEND, RECV. The BB*/CP* timing constants
;        must be calibrated on real hardware.
; v0.12: ECHO fixed; the shell terminal text and the notepad page now live
;        in VRAM (0800h-09FFh). The draw queue got VRAM-to-VRAM block
;        copy commands, so ~260 bytes of CPU RAM came back.
; v0.11: NMI stack is 64 bytes (it hit 32/32), songs end with the real BIOS
;        END code, symbol layer is a one-shot mode (FIRE-R press or the
;        SYM command) with a SYM marker in the menu bar.
; v0.10: BIOS sound service (SND/STOP/CLICK, boot chime, DK hammer song),
;        symbol layer on FIRE-R, key 0 = 0 / space, bigger KEYS legend,
;        screen blanking after inactivity (BLANK minutes).
;        Only 2 task slots now: the freed stack RAM holds the sound areas.
; v0.9: joystick, fire buttons and keypad are read through the BIOS
;       (CONTROLLER_SCAN + DECODER) inside the NMI; the keypad
;       calibration, its tables and the CAL command are gone.
; v0.8: detects stock 1K / SGM 24K / ADAM RAM at boot (MEM shows it),
;       uptime clock follows the BIOS 50/60 Hz byte, KEYS shows what the
;       BIOS keypad decoder reports, POKE command, RAM 7020-702A left
;       free for the BIOS sound routines.
; v0.7: NOTE (notepad) and MEM (stack monitor) apps; boots with KEYS +
;       SHELL only; the bouncing demo block is gone (2 free task slots).
; v0.6: CALC app (keypad calculator: + - X / on 16-bit numbers).
; v0.5: APP API - windows are opened/closed at run time from a ROM
;       app registry (RUN name / APPS), close box on the title bar,
;       per-app callbacks: paint, tick, key, click. New CLOCK app.
; v0.4.2: key table = values learned with CAL, AUTOCAL off.
; v0.4.1 adds: CAL shell command = keypad calibration (learns the raw
;              value of every key, so the multi-tap table always matches)
; v0.4 adds: SHELL window typed with the keypad (phone-style multi-tap),
;            KEYS legend window, 64-byte task stacks (4 task slots).
; v0.3 adds: window manager (3 windows, z-order, click to raise,
;            drag title bars, paint callbacks, live windows).
; v0.2 adds: pad polling in NMI, ASCII font, text/hex printing,
;            joystick-driven cursor sprite.
;
; TASM notes: labels start in column 1, instructions are indented,
; directives use the leading dot, hex uses the H suffix with a
; leading 0 when the number starts with a letter.
;
; Design
;  - 1 KB RAM ($7000-$73FF): cooperative tasks, 64-byte stacks.
;  - 4 task slots (slot 0 = boot task, which becomes the window manager). TCB = 4 bytes:
;       +0 SP lo, +1 SP hi, +2 wait (00 ready, 1-254 sleeping
;       frames, FF free slot), +3 reserved
;  - Task switch preserves BC, DE, HL. A, F, IX, IY are clobbered.
;  - NMI (vblank) = 60 Hz tick, wakes sleepers, and is the ONLY
;    code that touches the VDP after init (no address-latch races).
;    Tasks draw by queueing tile writes (gfx_put); NMI flushes.
;  - NMI runs on its own private stack (2 bytes cost per task).
;
; Syscalls (RST vectors in the cart header):
;   RST 08h  yield      switch to next ready task
;   RST 10h  sleep      A = frames (1-254; 0 = just yield)
;   RST 18h  gfx_put    HL = VRAM name-table addr, A = tile
;   spawn    HL = entry -> A = slot, CF=1 if no free slot
;   (a task that RETs ends itself and frees its slot)
; ============================================================

VDP_DAT  .equ 0BEH
VDP_CTL  .equ 0BFH

MAXT     .equ 2
TCBSZ    .equ 4
TCBMSK   .equ 07H           ; MAXT*TCBSZ-1
TCB      .equ 7000H         ; must be page aligned
TCBHI    .equ 70H

KREADY   .equ 7010H
CUR      .equ 7011H         ; low byte of current TCB (slot*4)
FRAME    .equ 7012H         ; frame counter
Q_HEAD   .equ 7013H
Q_TAIL   .equ 7014H
NMI_SP   .equ 7015H         ; 2 bytes
KMAGIC   .equ 0A5H

CTRLBUF  .equ 73A0H         ; 16 bytes (header pointer, unused)
WORKBUF  .equ 73A0H         ; shares CTRLBUF (header pointer, unused)
QBASE    .equ 7100H         ; 32 entries x 4 bytes, page aligned
QHI      .equ 71H
NMISTK   .equ 7300H         ; top of NMI stack (72C0-72FF)
STKBASE  .equ 7200H         ; 2 x 64-byte task stacks
SPRNAME  .equ 73A0H         ; shares CTRLBUF (header pointer, unused)
SPRORD   .equ 73A0H         ; shares CTRLBUF (header pointer, unused)

NCOL     .equ 71E8H         ; notepad caret column 0-19
NROW     .equ 71E9H         ; notepad caret row 0-7
LTOP     .equ 71EAH         ; top window last frame (focus change)
MEMI     .equ 71EBH         ; MEM app loop counter
MEMTYPE  .equ 71ECH         ; 0 = stock 1K, 1 = SGM 24K, 2 = ADAM
SNDAREA  .equ 7280H         ; 4 BIOS song data areas x 10 bytes (+ a zero byte)
SNDREQ   .equ 71EDH         ; song requested for the NMI (0 none, 0FFH stop)
SNDREQT  .equ 71EEH         ; its auto-stop time in frames (0 = loops)
SNDTMR   .equ 71EFH         ; frames left before the sound is stopped
SNDACT   .equ 71F0H         ; 1 while a song is running
SNDCLK   .equ 71F1H         ; 1 = key clicks on
IDLEMIN  .equ 71F2H         ; minutes without activity before blanking (0 = never)
IDLELIM  .equ 71F3H         ; 2 bytes: the same in seconds
IDLESEC  .equ 71F5H         ; 2 bytes: seconds without activity
BLANKED  .equ 71F7H         ; 1 = display currently off
SYMMODE  .equ 71F8H         ; 1 = the next letter comes from the symbol layer
SYMACT   .equ 71F9H         ; layer of the letter being typed (for cycling)
SYMDRAWN .equ 71FAH         ; what the menu bar marker shows right now
TERMV    .equ 0800H         ; VRAM: terminal text 6 x 22, then a blank row
NOTEV    .equ 0900H         ; VRAM: notepad text 8 x 20
VBUF     .equ 7180H         ; 32-byte bounce buffer for VRAM block copies
CPYSRC   .equ 71FBH         ; 2 bytes: pending copy source (VRAM)
CPYLEN   .equ 71FDH         ; pending copy length
CPYBUD   .equ 71FEH         ; block copies still allowed this frame

NETBASE  .equ 71B4H         ; link board base port (default 10h)
NETMODE  .equ 71B5H         ; 0 = unknown, 1 = UART, 2 = bit-bang
NETDIV   .equ 71B6H         ; UART divisor (CPU clock / 16 / divisor = baud)
NETREQ   .equ 71B7H         ; 1 = NMI please stop, 2 = stopped
NETBUF   .equ 71B8H         ; 16 bytes: packet payload
NETLEN   .equ 71C8H         ; payload length
NETTMP   .equ 71C9H         ; scratch
NETCRC   .equ 71CAH         ; running crc-8
NETIDX   .equ 71CBH         ; payload index while receiving
BBTXD    .equ 20            ; bit-bang: delay loop per transmitted bit (~9600 baud)
BBRXD    .equ 22            ; bit-bang: delay loop per received bit
BBHALF   .equ 34            ; bit-bang: start bit to the middle of bit 0
BBSTOP   .equ 10            ; bit-bang: wait for the stop bit after bit 7
CPTXD    .equ 19            ; controller-port link: delay loop per transmitted bit
CPRXD    .equ 22            ; controller-port link: delay loop per received bit
CPHALF   .equ 34            ; controller-port link: start bit to the middle of bit 0
CPSTOP   .equ 10            ; controller-port link: wait for the stop bit

PAD      .equ 7017H         ; pad 1 state, bits: 0 up 1 right 2 down
                            ;   3 left 4 fire-L 5 fire-R (1 = pressed)
PADEDGE  .equ 7018H         ; bits newly pressed (task clears them)

; window manager scratch (the window being worked on)
WX       .equ 7019H
WY       .equ 701AH
WW       .equ 702BH
WH       .equ 702CH
WPTR     .equ 702DH         ; 2 bytes: -> window record
WID      .equ 702FH         ; window index
CURX     .equ 7030H         ; cursor pixel X (written by cursor task)
CURY     .equ 7031H         ; cursor pixel Y
DRAGW    .equ 7032H         ; window being dragged, 0FFH = none
DRAGDX   .equ 7033H         ; grab offset inside the title bar
HZ       .equ 7036H         ; loop counter (z-order walks)
NX       .equ 7037H         ; new window x on drop
NY       .equ 7038H         ; new window y on drop
NSLOT    .equ 6             ; window slots
SHELLID  .equ 1             ; window index of the shell
KEYRAW   .equ 7039H         ; BIOS key: 0-9, 10 = *, 11 = #, 15 = none
KPREV    .equ 703AH         ; previous KEYRAW
MLKEY    .equ 703BH         ; multi-tap: last key (0FFH = none)
MLIDX    .equ 703CH         ; multi-tap: tap count
MLTMR    .equ 703DH         ; multi-tap: frames until commit
ILEN     .equ 703EH         ; input line length
TCOL     .equ 703FH         ; terminal output column
IBUF     .equ 71A0H         ; input line (20 bytes, 0-terminated)

WCOUNT   .equ 7034H         ; open windows
WTOP     .equ 7035H         ; top window while drawing
T_SUB    .equ 71CFH         ; uptime clock: frames 0-59
T_SEC    .equ 71D0H
T_MIN    .equ 71D1H
T_HRS    .equ 71D2H
LASTKEY  .equ 71D3H         ; KEYS app: last key index (12 = none)
LCLKX    .equ 71D4H         ; CURSOR app: last click inside window
LCLKY    .equ 71D5H
OPENP    .equ 71D6H         ; 2 bytes: registry entry being opened
OPENSL   .equ 71D8H
CLKX     .equ 71D9H         ; pending click, window-interior coords
CLKY     .equ 71DAH
CLKF     .equ 71DBH
CALC_ACC .equ 71DCH         ; 2 bytes: accumulator
CALC_ENT .equ 71DEH         ; 2 bytes: number being typed / shown
CALC_OP  .equ 71E0H         ; 0 none, 1 +, 2 -, 3 X, 4 /
CALC_NEW .equ 71E1H         ; 1 = next digit starts a new number
CALC_ERR .equ 71E2H         ; 1 = overflow, negative or divide by 0
DBUF     .equ 71E3H         ; 5 bytes: decimal digits
WTAB     .equ 7040H         ; NSLOT * 8-byte window records (w=0: free)
ZORD     .equ 7070H         ; open windows, bottom -> top

; ------------------------------------------------------------
; Cartridge header
; ------------------------------------------------------------
        .org 8000H
        .db 55H,0AAH        ; 55,AA = skip title screen
        .dw SPRNAME
        .dw SPRORD
        .dw WORKBUF
        .dw CTRLBUF
        .dw start
        jp yield            ; 800C  RST 08h
        jp sleep            ; 800F  RST 10h
        jp gfx_put          ; 8012  RST 18h
        jp dummy_ret        ; 8015  RST 20h
        jp dummy_ret        ; 8018  RST 28h
        jp dummy_ret        ; 801B  RST 30h
        jp dummy_ret        ; 801E  RST 38h (IRQ, unused)
        jp nmi              ; 8021  NMI vector

dummy_ret:
        ret

; ------------------------------------------------------------
; Boot
; ------------------------------------------------------------
start:
        di
        xor a
        ld (KREADY),a       ; ignore NMIs until we are set up
        ld hl,2000H         ; RAM already at 2000h? then this is an ADAM
        call ram_test       ; (never enable the SGM there)
        ld a,2
        jr z,st_mem
        ld a,1
        out (053H),a        ; ask an SGM (if any) to switch its 24K in
        ld sp,STKBASE+64    ; the BIOS stack may have just disappeared
        ld hl,2000H
        call ram_test
        ld a,1
        jr z,st_mem
        xor a               ; plain ColecoVision, 1K
st_mem:
        ld sp,STKBASE+64
        ld (MEMTYPE),a
        xor a
        ld (KREADY),a
        ld a,0A5H           ; fill the stacks (7200-72FF, NMI stack too) with
        ld hl,STKBASE       ; A5h so MEM can measure how deep they ever got
        ld b,0
st_f2:
        ld (hl),a
        inc hl
        djnz st_f2
        ld sp,STKBASE+64    ; slot 0 stack
        xor a
        ld (KREADY),a
        in a,(VDP_CTL)      ; reset VDP latch / ack
        call vdp_init
        call vram_clear
        call load_gfx
        call kernel_init
        ld hl,snd_table
        ld b,4
        call 1FEEH          ; BIOS SOUND_INIT: 4 song data areas
        ld hl,cursor_task
        call spawn
        ld a,24             ; boot chime (song 3, 24 frames)
        ld (SNDREQT),a
        ld a,3
        ld (SNDREQ),a
        ld a,0E0H           ; R1: 16K, display on, NMI on
        out (VDP_CTL),a
        ld a,81H
        out (VDP_CTL),a
        ld a,KMAGIC
        ld (KREADY),a
        jp wm_task          ; slot 0 becomes the window manager

; ------------------------------------------------------------
; Kernel
; ------------------------------------------------------------
kernel_init:
        xor a
        ld (CUR),a
        ld (FRAME),a
        ld (Q_HEAD),a
        ld (Q_TAIL),a
        ld (PAD),a
        ld (PADEDGE),a
        ld (T_SUB),a
        ld (T_SEC),a
        ld (T_MIN),a
        ld (T_HRS),a
        ld (BLANKED),a
        ld (SYMMODE),a
        ld (SYMACT),a
        ld (SYMDRAWN),a
        ld (SNDREQ),a
        ld (SNDREQT),a
        ld (SNDTMR),a
        ld (SNDACT),a
        ld (IDLESEC),a
        ld (IDLESEC+1),a
        ld a,1
        ld (SNDCLK),a
        ld a,10H
        ld (NETBASE),a
        ld a,12
        ld (NETDIV),a           ; 3.58 MHz / 16 / 12 = about 18600 baud
        xor a
        ld (NETMODE),a
        ld (NETREQ),a
        ld hl,TCB
        ld b,MAXT
ki_loop:
        xor a
        ld (hl),a
        inc l
        ld (hl),a
        inc l
        ld (hl),0FFH        ; slot free
        inc l
        ld (hl),a
        inc l
        djnz ki_loop
        xor a
        ld (TCB+2),a        ; slot 0 = boot task, ready
        ret

; yield: save BC,DE,HL + SP, fall into scheduler
yield:
        push bc
        push de
        push hl
        ld hl,0
        add hl,sp
        ex de,hl            ; DE = SP
        ld a,(CUR)
        ld l,a
        ld h,TCBHI
        ld (hl),e
        inc l
        ld (hl),d
        ; fall through

; sched: round-robin to next slot with wait == 0
sched:
        ld a,(CUR)
        ld c,a
        ld b,MAXT
sched_scan:
        ld a,c
        add a,TCBSZ
        and TCBMSK
        ld c,a
        ld l,a
        ld h,TCBHI
        inc l
        inc l
        ld a,(hl)
        or a
        jr z,sched_found
        djnz sched_scan
        halt                ; nothing ready: sleep until next NMI
        jr sched
sched_found:
        ld a,c
        ld (CUR),a
        dec l
        dec l
        ld e,(hl)
        inc l
        ld d,(hl)
        ex de,hl
        ld sp,hl
        pop hl
        pop de
        pop bc
        ret

; sleep: A = frames. Clobbers A only.
sleep:
        push hl
        push bc
        ld c,a
        ld a,(CUR)
        ld l,a
        ld h,TCBHI
        inc l
        inc l
        ld (hl),c
        pop bc
        pop hl
        jr yield

; spawn: HL = entry. Returns A = slot, CF=1 if none free.
spawn:
        push bc
        push de
        push hl             ; entry
        ld hl,TCB+2
        ld b,MAXT
spawn_find:
        ld a,(hl)
        inc a               ; FF -> 0
        jr z,spawn_got
        ld a,l
        add a,TCBSZ
        ld l,a
        djnz spawn_find
        pop hl
        pop de
        pop bc
        scf
        ret
spawn_got:
        ex de,hl            ; DE = wait ptr of free slot
        ld a,e
        sub 2               ; A = slot*4
        ld l,a
        ld h,0
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl           ; HL = slot*64
        ld bc,STKBASE+64
        add hl,bc           ; HL = top of this slot's stack
        dec hl
        ld bc,task_exit
        ld (hl),b           ; top-1 = exit hi
        dec hl
        ld (hl),c           ; top-2 = exit lo
        dec hl
        pop bc              ; BC = entry
        ld (hl),b           ; top-3
        dec hl
        ld (hl),c           ; top-4
        ld b,6
spawn_z:
        dec hl
        ld (hl),0           ; fake saved BC, DE, HL
        djnz spawn_z        ; HL = initial SP (top-10)
        ex de,hl            ; HL = wait ptr, DE = SP
        xor a
        ld (hl),a           ; ready
        dec l
        ld (hl),d
        dec l
        ld (hl),e
        ld a,l              ; slot*4
        rrca
        rrca                ; A = slot
        and a               ; CF = 0
        pop de
        pop bc
        ret

; a task that RETs lands here: free the slot and reschedule
task_exit:
        ld a,(CUR)
        ld l,a
        ld h,TCBHI
        inc l
        inc l
        ld (hl),0FFH
        jp sched

; ------------------------------------------------------------
; Graphics service. Tasks queue tile writes, NMI flushes them.
; gfx_put: HL = VRAM addr, A = tile. Preserves all but A.
; ------------------------------------------------------------
; Queue entry = 4 bytes: address lo, address hi, data, type
;   type 0  write one byte (data) to VRAM address
;   type 1  copy source = address, length = data (1-32)
;   type 2  copy CPYLEN bytes from the source to this address
;   type 3  same, but the first byte gets +80h (inverted glyph)
; q_put:   A = type, C = data, HL = address word. Keeps BC, DE, HL.
q_put:
        push bc
        push de
        push af                 ; type
qp_wait:
        ld a,(Q_HEAD)
        add a,4
        and 7FH
        ld b,a                  ; B = next head
        ld a,(Q_TAIL)
        cp b
        jr nz,qp_go             ; queue not full
        call yield              ; full: let others run until the NMI drains it
        jr qp_wait
qp_go:
        ld a,(Q_HEAD)
        ld e,a
        ld d,QHI
        ld a,l
        ld (de),a
        inc e
        ld a,h
        ld (de),a
        inc e
        ld a,c
        ld (de),a
        inc e
        pop af
        ld (de),a               ; type
        ld a,b
        ld (Q_HEAD),a           ; publish the entry last
        pop de
        pop bc
        ret

; gfx_put: HL = VRAM addr, A = tile. Preserves all but A.
gfx_put:
        push bc
        ld c,a
        xor a
        call q_put
        pop bc
        ret

; gfx_copy:  HL = source VRAM, DE = destination VRAM, B = length (1-32)
; gfx_copyi: the same, first byte + 80h (inverted glyph)
; Both keep all registers. The NMI does the copy (at most 2 per frame).
gfx_copy:
        push af
        ld a,2
        jr gc_go
gfx_copyi:
        push af
        ld a,3
gc_go:
        push bc
        push de
        push hl
        push af                 ; type of the second entry
        ld c,b
        ld a,1
        call q_put              ; source + length
        ex de,hl                ; HL = destination
        ld c,0
        pop af
        call q_put              ; destination
        pop hl
        pop de
        pop bc
        pop af
        ret

; called from NMI only (vblank = safe VDP time)
gfx_flush:
        ld a,(Q_TAIL)
        ld hl,Q_HEAD
        cp (hl)
        ret z
        ld a,2
        ld (CPYBUD),a           ; at most 2 block copies per frame
        ld a,(Q_TAIL)
gf_loop:
        ld e,a
        ld d,QHI
        inc e
        inc e
        inc e
        ld a,(de)               ; entry type
        dec e
        dec e
        dec e
        or a
        jr nz,gf_cmd
        ld a,(de)               ; plain write: address, value
        out (VDP_CTL),a
        inc e
        ld a,(de)
        or 40H
        out (VDP_CTL),a
        inc e
        ld a,(de)
        out (VDP_DAT),a
        inc e                   ; E at the type byte
gf_next:
        inc e
        ld a,e
        and 7FH
        ld (Q_TAIL),a
        cp (hl)
        jr nz,gf_loop
        ret
gf_cmd:
        ld c,a                  ; C = type
        push hl                 ; keep &Q_HEAD
        ld a,(de)
        ld l,a
        inc e
        ld a,(de)
        ld h,a                  ; HL = address word
        inc e
        ld a,(de)
        ld b,a                  ; B = data
        inc e                   ; E at the type byte again
        ld a,c
        cp 1
        jr nz,gf_cp
        ld (CPYSRC),hl          ; type 1: remember source and length
        ld a,b
        ld (CPYLEN),a
        pop hl
        jr gf_next
gf_cp:
        push hl                 ; destination
        ld hl,(CPYSRC)
        ld a,l
        out (VDP_CTL),a
        ld a,h
        out (VDP_CTL),a         ; set up a VRAM read
        ld a,(CPYLEN)
        ld b,a
        ld hl,VBUF
gf_rd:
        in a,(VDP_DAT)
        ld (hl),a
        inc hl
        djnz gf_rd
        ld a,c
        cp 3
        jr nz,gf_w
        ld a,(VBUF)             ; inverted copy
        add a,80H
        ld (VBUF),a
gf_w:
        pop hl                  ; destination
        ld a,l
        out (VDP_CTL),a
        ld a,h
        or 40H
        out (VDP_CTL),a
        ld a,(CPYLEN)
        ld b,a
        ld hl,VBUF
gf_wr:
        ld a,(hl)
        out (VDP_DAT),a
        inc hl
        djnz gf_wr
        ld hl,CPYBUD
        dec (hl)
        ld a,(hl)
        pop hl                  ; &Q_HEAD
        or a
        jr nz,gf_next
        inc e                   ; copy budget used up: stop here for this frame
        ld a,e
        and 7FH
        ld (Q_TAIL),a
        ret

; ------------------------------------------------------------
; NMI (vblank)
; ------------------------------------------------------------
nmi:
        push af
        ld a,(KREADY)
        cp KMAGIC
        jp nz,nmi_early
        pop af
        ld (NMI_SP),sp
        ld sp,NMISTK
        push af
        push bc
        push de
        push hl
        in a,(VDP_CTL)      ; acknowledge frame interrupt
        ld a,(NETREQ)
        or a
        jr z,nmi_go
        ld a,2                  ; the link driver wants the CPU: stop the NMI
        ld (NETREQ),a
        ld a,(BLANKED)
        or a
        ld a,0C0H               ; R1: display on, NMI off
        jr z,nmi_r1
        ld a,80H                ; R1: display off, NMI off
nmi_r1:
        out (VDP_CTL),a
        ld a,81H
        out (VDP_CTL),a
        jp nmi_exit
nmi_go:
        ld hl,FRAME
        inc (hl)
        ld hl,T_SUB             ; uptime clock: BIOS byte 0069h = 60 or 50
        inc (hl)
        ld a,(hl)
        ld hl,0069H
        cp (hl)
        jr c,nmi_nosec
        ld hl,T_SUB
        ld (hl),0
        call idle_tick          ; once per second
        ld hl,T_SEC
        inc (hl)
        ld a,(hl)
        cp 60
        jr c,nmi_nosec
        ld (hl),0
        ld hl,T_MIN
        inc (hl)
        ld a,(hl)
        cp 60
        jr c,nmi_nosec
        ld (hl),0
        ld hl,T_HRS
        inc (hl)
        ld a,(hl)
        cp 100
        jr c,nmi_nosec
        ld (hl),0
nmi_nosec:
        ld hl,TCB+2
        ld b,MAXT
nmi_dec:
        ld a,(hl)
        or a
        jr z,nmi_nd         ; ready
        cp 0FFH
        jr z,nmi_nd         ; free
        dec (hl)
nmi_nd:
        ld a,l
        add a,TCBSZ
        ld l,a
        djnz nmi_dec
        call poll_pad
        call gfx_flush
nmi_exit:
        pop hl
        pop de
        pop bc
        pop af
        ld sp,(NMI_SP)
        retn
nmi_early:
        in a,(VDP_CTL)
        pop af
        retn

; ------------------------------------------------------------
; VDP setup (Graphics I, 32x24 tiles)
; ------------------------------------------------------------
vdp_init:
        ld hl,vdp_regs
        ld b,8
        ld c,80H
vi_loop:
        ld a,(hl)
        out (VDP_CTL),a
        ld a,c
        out (VDP_CTL),a
        inc hl
        inc c
        djnz vi_loop
        ret

vdp_regs:
        .db 00H             ; R0
        .db 80H             ; R1 16K, display off, NMI off (set later)
        .db 06H             ; R2 name table    1800h
        .db 80H             ; R3 color table   2000h
        .db 00H             ; R4 pattern table 0000h
        .db 36H             ; R5 sprite attr   1B00h
        .db 07H             ; R6 sprite pats   3800h
        .db 11H             ; R7 backdrop black

; HL = VRAM address, set up for writing
vram_addr:
        ld a,l
        out (VDP_CTL),a
        ld a,h
        or 40H
        out (VDP_CTL),a
        ret

vram_clear:
        ld hl,0
        call vram_addr
        ld bc,4000H
vc_loop:
        xor a
        out (VDP_DAT),a
        dec bc
        ld a,b
        or c
        jr nz,vc_loop
        ret

; solid tiles 8, 16, 24 + color table
load_gfx:
        ld hl,0040H         ; pattern of tile 8
        ld d,1
lg_pat:
        call vram_addr
        ld b,8
        ld a,0FFH
lg_b:
        out (VDP_DAT),a
        djnz lg_b
        ld bc,0040H
        add hl,bc           ; next solid tile (+8 tiles = +40h)
        dec d
        jr nz,lg_pat
        ld hl,2000H
        call vram_addr
        ld hl,color_tab
        ld b,4
lg_c1:
        ld a,(hl)
        out (VDP_DAT),a
        inc hl
        djnz lg_c1
        ld b,28
        ld a,0F1H
lg_c2:
        out (VDP_DAT),a
        djnz lg_c2
        ld hl,0100H         ; font: tiles 20h-5Fh
        call vram_addr
        ld hl,font
        ld bc,0200H
lg_font:
        ld a,(hl)
        out (VDP_DAT),a
        inc hl
        dec bc
        ld a,b
        or c
        jr nz,lg_font
        ld hl,0008H         ; window border tiles 1-5
        call vram_addr
        ld hl,border_pat
        ld b,40
lg_bd:
        ld a,(hl)
        out (VDP_DAT),a
        inc hl
        djnz lg_bd
        ld hl,0500H         ; inverted font: tiles A0h-DFh
        call vram_addr
        ld hl,font
        ld bc,0200H
lg_inv:
        ld a,(hl)
        cpl
        out (VDP_DAT),a
        inc hl
        dec bc
        ld a,b
        or c
        jr nz,lg_inv
        ld hl,3800H         ; sprite 0 pattern (arrow)
        call vram_addr
        ld hl,spr_pat
        ld b,8
lg_sp:
        ld a,(hl)
        out (VDP_DAT),a
        inc hl
        djnz lg_sp
        ld hl,1B00H         ; sprite attributes
        call vram_addr
        ld hl,spr_att
        ld b,8
lg_sa:
        ld a,(hl)
        out (VDP_DAT),a
        inc hl
        djnz lg_sa
        ld hl,0800H         ; VRAM storage for terminal + notepad text = spaces
        call vram_addr
        ld bc,0200H
lg_spc:
        ld a,20H
        out (VDP_DAT),a
        dec bc
        ld a,b
        or c
        jr nz,lg_spc
        ret

spr_pat:
        .db 80H,0C0H,0E0H,0F0H,0F8H,0D8H,18H,0CH
spr_att:
        .db 91,124,0,0FH    ; sprite 0: Y-1, X, pattern, white
        .db 0D0H,0,0,0      ; sprite 1: end of list

color_tab:
        .db 0F1H,81H,21H,51H    ; tile groups 0-3 (fg<<4 | bg)

; ------------------------------------------------------------
; Input: read pad 1 (called from NMI, vblank)
;   PAD    = current state, PADEDGE = newly pressed bits
; ------------------------------------------------------------
poll_pad:
        push ix                 ; the BIOS routines may use them
        push iy
        call 1F76H              ; BIOS CONTROLLER_SCAN: read both controllers
        ld hl,0000H             ; H = player 1, L = segment 0 (joystick, left fire)
        call 1F79H              ; BIOS DECODER: L = directions, H = fire (bit 6)
        ld a,h
        and 40H
        rrca
        rrca                    ; -> bit 4
        ld b,a
        ld a,l
        and 0FH                 ; up/right/down/left
        or b
        ld c,a
        push bc
        ld hl,0001H             ; segment 1 (keypad, right fire)
        call 1F79H              ; L = key (0-9, 10 *, 11 #, 15 none), H = arm (bit 6)
        ld a,l
        ld (KEYRAW),a
        ld a,h
        and 40H
        rrca                    ; -> bit 5
        pop bc
        or c
        ld c,a                  ; C = new state
        ld a,(PAD)
        cpl
        and c                   ; newly pressed
        ld hl,PADEDGE
        or (hl)
        ld (hl),a
        ld a,c
        ld (PAD),a
        ld a,(KEYRAW)           ; any button, direction or key restarts the
        cp 15                   ; inactivity timer and wakes a blanked screen
        jr nz,pp_act
        ld a,c
        or a
        jr z,pp_idle
pp_act:
        call idle_wake
pp_idle:
        call snd_service        ; BIOS sound: start a requested song, run the engine
        pop iy
        pop ix
        ret

; ------------------------------------------------------------
; Text
; gfx_text: HL = VRAM addr, DE = 0-terminated string (A-Z, 0-9)
;           clobbers A, HL, DE
; gfx_hex8: HL = VRAM addr, A = value -> 2 hex digits, HL += 2
;           (also clobbers C)
; ------------------------------------------------------------
gfx_text:
        ld a,(de)
        or a
        ret z
        call gfx_put
        inc hl
        inc de
        jr gfx_text

gfx_hex8:
        ld c,a
        rrca
        rrca
        rrca
        rrca
        call gfx_nib
        ld a,c
gfx_nib:
        and 0FH
        add a,30H
        cp 3AH
        jr c,gn_ok
        add a,7
gn_ok:
        call gfx_put
        inc hl
        ret

s_pad:
        .db "PAD:",0
s_frame:
        .db "FRAME:",0

; ------------------------------------------------------------
; Demo tasks
; ------------------------------------------------------------
; ============================================================
; Window manager
;
; Window record (8 bytes): x, y, w, h (tiles), title ptr, descriptor ptr.
; w = 0 means the slot is free. NSLOT slots; ZORD lists the open
; windows bottom -> top, WCOUNT says how many.
;
; App descriptor (4 words, 0 = none):
;   +0 paint  draw the content        (entered with the window loaded)
;   +2 tick   called every 4 frames while the window is on top
;   +4 key    keypad key on top window: A = key 0-9, 10 = *, 11 = #
;   +6 click  click inside the content: B = col, C = row
; While a callback runs, WX/WY/WW/WH describe its window and
;   wm_cell: B = col, C = row (inside the frame) -> HL = VRAM addr
; is available. Callbacks end with RET.
;
; Registry entry: name,0, x, y, w, h, title ptr, descriptor ptr.
; Windows are at least 3x3, in rows 1-23 (row 0 = menu bar).
; The X in the top-left of the focused
; title bar closes the window (the shell cannot be closed).
; Frame tiles: 1 left, 2 right, 3 bottom-left, 4 bottom-right,
; 5 bottom. Title bars use the inverted font (ASCII + 80h).
; ============================================================

; HL = 1800h + WY*32 + WX      clobbers A, DE
wm_rect_addr:
        ld a,(WY)
        ld l,a
        ld h,0
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        ld de,1800H
        add hl,de
        ld a,(WX)
        ld e,a
        ld d,0
        add hl,de
        ret

; B = col, C = row inside the frame -> HL = VRAM addr   clobbers A, DE
wm_cell:
        ld a,(WY)
        inc a
        add a,c
        ld l,a
        ld h,0
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        ld de,1800H
        add hl,de
        ld a,(WX)
        inc a
        add a,b
        ld e,a
        ld d,0
        add hl,de
        ret

; A = window index -> WID, WPTR, WX, WY, WW, WH    clobbers A, HL, DE
wm_load:
        ld (WID),a
        ld l,a
        ld h,0
        add hl,hl
        add hl,hl
        add hl,hl
        ld de,WTAB
        add hl,de
        ld (WPTR),hl
        ld a,(hl)
        ld (WX),a
        inc hl
        ld a,(hl)
        ld (WY),a
        inc hl
        ld a,(hl)
        ld (WW),a
        inc hl
        ld a,(hl)
        ld (WH),a
        ret

; A = index of the top window          clobbers A, HL
wm_top:
        ld hl,ZORD
        ld a,(WCOUNT)
        dec a
        add a,l
        ld l,a
        ld a,(hl)
        ret

; HL += 32 - WW (start of the next window row)   clobbers A, DE
wd_next:
        ld a,(WW)
        cpl
        inc a
        ld e,a
        ld d,0FFH
        add hl,de
        ld de,32
        add hl,de
        ret

; one window row: A = left tile, D = middle tile, E = right tile
; HL = VRAM addr, advances by WW      clobbers A, B
wd_row:
        call gfx_put
        inc hl
        ld a,(WW)
        sub 2
        ld b,a
        jr z,wd_re
wd_rm:
        ld a,d
        call gfx_put
        inc hl
        djnz wd_rm
wd_re:
        ld a,e
        call gfx_put
        inc hl
        ret

; A = offset into the loaded window's descriptor ->
; HL = callback address, Z set if there is none     clobbers A, DE
wm_cb:
        ld hl,(WPTR)
        ld de,6
        add hl,de
        ld e,(hl)
        inc hl
        ld d,(hl)               ; DE = descriptor
        ld l,a
        ld h,0
        add hl,de
        ld e,(hl)
        inc hl
        ld d,(hl)
        ld a,d
        or e                    ; Z if no callback
        ex de,hl
        ret

; paint the loaded window's content
wm_paint_cb:
        xor a
        call wm_cb
        ret z
call_hl:
        jp (hl)

; A = window index: draw frame, title bar and content
wm_draw:
        call wm_load
        call wm_top
        ld (WTOP),a
        call wm_rect_addr
        push hl                 ; row address
        ld hl,(WPTR)
        ld de,4
        add hl,de
        ld e,(hl)
        inc hl
        ld d,(hl)               ; DE = title string
        pop hl
        ld a,(WTOP)             ; marker: X (close) on the focused window
        ld b,a
        ld a,(WID)
        cp b
        ld a,0A0H
        jr nz,wd_mk
        ld a,(WID)
        cp SHELLID
        ld a,0D8H               ; inverted X
        jr nz,wd_mk
        ld a,0AAH               ; inverted * : the shell cannot be closed
wd_mk:
        call gfx_put
        inc hl
        ld a,(WW)
        dec a
        ld b,a
wd_tt:
        ld a,(de)
        or a
        jr z,wd_tf
        add a,80H
        inc de
        jr wd_tp
wd_tf:
        ld a,0A0H
wd_tp:
        call gfx_put
        inc hl
        djnz wd_tt
        ld a,(WH)
        sub 2
        ld c,a
wd_body:
        call wd_next
        ld a,1
        ld d,0
        ld e,2
        call wd_row
        dec c
        jr nz,wd_body
        call wd_next
        ld a,3
        ld d,5
        ld e,4
        call wd_row
        jp wm_paint_cb

; erase the rectangle of the loaded window (tile 0)
wm_erase:
        call wm_rect_addr
        ld a,(WH)
        ld c,a
we_row:
        xor a
        ld d,a
        ld e,a
        call wd_row
        dec c
        ret z
        call wd_next
        jr we_row

; draw every open window, bottom to top
wm_redraw:
        xor a
        ld (HZ),a
wr_loop:
        ld a,(HZ)
        ld e,a
        ld d,0
        ld hl,ZORD
        add hl,de
        ld a,(hl)
        call wm_draw
        ld a,(HZ)
        inc a
        ld (HZ),a
        ld hl,WCOUNT
        cp (hl)
        jr nz,wr_loop
        ret

; A = window index: move it to the top of the z-order
wm_raise:
        ld c,a
        ld hl,ZORD
        ld a,(WCOUNT)
        ld b,a
wr_find:
        ld a,(hl)
        cp c
        jr z,wr_found
        inc hl
        djnz wr_find
        ret
wr_found:
        ld d,h
        ld e,l                  ; DE = destination
        inc hl                  ; HL = source
        dec b                   ; B = entries after this one
        jr z,wr_last
        push bc
        ld c,b
        ld b,0
        ldir
        pop bc                  ; C = index again
wr_last:
        ld a,c
        ld (de),a
        ret

; B = col, C = row (tiles) -> A = window index or 0FFH
; D = row inside the window (0 = title bar). Top window first.
wm_hit:
        ld a,(WCOUNT)
        ld (HZ),a
wh_next:
        ld a,(HZ)
        or a
        jr z,wh_none
        dec a
        ld (HZ),a
        ld e,a
        ld d,0
        ld hl,ZORD
        add hl,de
        ld a,(hl)
        call wm_load
        ld a,(WX)
        ld d,a
        ld a,b
        sub d
        jr c,wh_next
        ld d,a
        ld a,(WW)
        ld e,a
        ld a,d
        cp e
        jr nc,wh_next
        ld a,(WY)
        ld d,a
        ld a,c
        sub d
        jr c,wh_next
        ld d,a
        ld a,(WH)
        ld e,a
        ld a,d
        cp e
        jr nc,wh_next
        ld a,(WID)
        ret
wh_none:
        ld a,0FFH
        ret

; A = window index: close it (erase, free the slot, redraw the rest)
wm_close:
        ld c,a
        ld hl,ZORD
        ld a,(WCOUNT)
        ld b,a
wc_find:
        ld a,(hl)
        cp c
        jr z,wc_found
        inc hl
        djnz wc_find
        ret
wc_found:
        ld d,h
        ld e,l
        inc hl
        dec b                   ; entries after this one
        jr z,wc_done
        push bc
        ld c,b
        ld b,0
        ldir                    ; close the gap in the z-order
        pop bc                  ; C = index again
wc_done:
        ld hl,WCOUNT
        dec (hl)
        ld a,c
        call wm_load
        call wm_erase
        ld hl,(WPTR)
        inc hl
        inc hl
        ld (hl),0               ; w = 0: slot is free
        jp wm_redraw

; HL -> x of a registry entry: open its window on top, or just raise
; it if that app is already open. No redraw.
wm_add:
        ld (OPENP),hl
        ld de,6
        add hl,de
        ld e,(hl)
        inc hl
        ld d,(hl)               ; DE = descriptor
        ld hl,WTAB+2            ; look for an open window of this app
        ld b,0
wa_scan:
        ld a,(hl)
        or a
        jr z,wa_next
        push hl
        inc hl
        inc hl
        inc hl
        inc hl
        ld a,(hl)
        cp e
        jr nz,wa_no
        inc hl
        ld a,(hl)
        cp d
        jr nz,wa_no
        pop hl
        ld a,b
        call wm_raise           ; already open
        and a
        ret
wa_no:
        pop hl
wa_next:
        ld a,l
        add a,8
        ld l,a
        inc b
        ld a,b
        cp NSLOT
        jr nz,wa_scan
        ld hl,WTAB+2            ; find a free slot
        ld b,0
wa_free:
        ld a,(hl)
        or a
        jr z,wa_got
        ld a,l
        add a,8
        ld l,a
        inc b
        ld a,b
        cp NSLOT
        jr nz,wa_free
        scf
        ret                     ; all slots in use
wa_got:
        ld a,b
        ld (OPENSL),a
        dec l
        dec l
        ex de,hl                ; DE = record
        ld hl,(OPENP)
        ld bc,8
        ldir                    ; copy x,y,w,h,title,descriptor
        ld a,(WCOUNT)
        ld e,a
        ld d,0
        ld hl,ZORD
        add hl,de
        ld a,(OPENSL)
        ld (hl),a
        ld hl,WCOUNT
        inc (hl)
        and a
        ret

; HL -> registry entry data: open (or raise) and redraw
wm_open:
        call wm_add
        jp c,wo_full
        jp wm_redraw
wo_full:
        call term_nl
        ld de,s_full
        jp term_puts

; drop the dragged window at the cursor (B = col, C = row)
wm_drop:
        ld a,(DRAGW)
        call wm_load
        ld a,(DRAGDX)           ; new x = col - grab offset, clamped
        ld d,a
        ld a,b
        sub d
        jr nc,wp_x1
        xor a
wp_x1:
        ld d,a
        ld a,(WW)
        ld e,a
        ld a,32
        sub e                   ; max x = 32 - w
        ld e,a
        ld a,d
        cp e
        jr c,wp_x2
        jr z,wp_x2
        ld a,e
wp_x2:
        ld (NX),a
        ld a,c                  ; new y = row, clamped to 1..24-h
        or a
        jr nz,wp_y1
        ld a,1
wp_y1:
        ld d,a
        ld a,(WH)
        ld e,a
        ld a,24
        sub e
        ld e,a
        ld a,d
        cp e
        jr c,wp_y2
        jr z,wp_y2
        ld a,e
wp_y2:
        ld (NY),a
        call wm_erase           ; old rectangle
        ld hl,(WPTR)
        ld a,(NX)
        ld (hl),a
        inc hl
        ld a,(NY)
        ld (hl),a
        ld a,0FFH
        ld (DRAGW),a
        jp wm_redraw

; clear tables, draw the menu bar, open the boot windows
wm_init:
        ld hl,WTAB
        ld de,WTAB+1
        ld bc,47                ; NSLOT * 8 - 1
        ld (hl),0
        ldir
        xor a
        ld (WCOUNT),a
        ld (CLKF),a
        ld (LCLKX),a
        ld (LCLKY),a
        ld a,12
        ld (LASTKEY),a
        call calc_clear
        call note_init
        ld a,15
        call blank_set          ; screen blanks after 15 minutes
        ld a,0FFH
        ld (DRAGW),a
        call shell_init
        ld hl,1800H             ; menu bar, inverted
        ld de,s_bar
        ld b,32
mb_loop:
        ld a,(de)
        or a
        jr z,mb_fill
        add a,80H
        inc de
        jr mb_put
mb_fill:
        ld a,0A0H
mb_put:
        call gfx_put
        inc hl
        djnz mb_loop
        ld hl,e_keys            ; the shell must end up in slot SHELLID
        call wm_add
        ld hl,e_shell
        call wm_add
        jp wm_redraw

; the window manager task
;   B = cursor column, C = cursor row (tiles)
wm_task:
        call wm_init
wm_loop:
        ld a,1
        call sleep
        call mt_tick
        call wm_top
        ld hl,LTOP
        cp (hl)
        jr z,wl_same
        ld (hl),a               ; focus moved: forget half-typed letters
        ld a,0FFH
        ld (MLKEY),a
wl_same:
        call sym_poll
        call shell_poll
        call menu_ind
        ld a,(CURX)
        srl a
        srl a
        srl a
        ld b,a
        ld a,(CURY)
        srl a
        srl a
        srl a
        ld c,a
        ld a,(DRAGW)
        cp 0FFH
        jp nz,wl_drag
        ld a,(PADEDGE)          ; left fire pressed?
        bit 4,a
        jp z,wl_live
        res 4,a
        ld (PADEDGE),a
        call wm_hit
        cp 0FFH
        jp z,wl_live
        ld e,a                  ; E = window index
        ld a,d
        or a
        jr nz,wl_body
        ld a,(WX)               ; title bar row
        cp b
        jr nz,wl_dragstart
        call wm_top             ; close box: only on the focused window
        cp e
        jr nz,wl_raise
        cp SHELLID
        jr z,wl_raise
        call wm_close           ; A = window index
        jp wm_loop
wl_dragstart:
        ld a,e
        ld (DRAGW),a
        ld a,(WX)
        ld d,a
        ld a,b
        sub d
        ld (DRAGDX),a
        jr wl_raise
wl_body:
        ld a,d                  ; remember where inside the window
        dec a
        ld (CLKY),a
        ld a,(WX)
        inc a
        ld d,a
        ld a,b
        sub d
        ld (CLKX),a
        ld a,1
        ld (CLKF),a
wl_raise:
        call wm_top
        cp e
        jr z,wl_clk
        ld a,e
        call wm_raise
        call wm_redraw
wl_clk:
        ld a,(CLKF)             ; deliver a pending click
        or a
        jp z,wm_loop
        xor a
        ld (CLKF),a
        call wm_top
        call wm_load
        ld a,(WW)
        sub 2
        ld b,a
        ld a,(CLKX)
        cp b
        jp nc,wm_loop           ; on the frame, not the content
        ld a,(WH)
        sub 2
        ld b,a
        ld a,(CLKY)
        cp b
        jp nc,wm_loop
        ld a,6
        call wm_cb
        jp z,wm_loop
        ld a,(CLKX)
        ld b,a
        ld a,(CLKY)
        ld c,a
        call call_hl
        jp wm_loop
wl_drag:
        ld a,(PAD)
        bit 4,a
        jp nz,wm_loop           ; still held
        call wm_drop
        jp wm_loop
wl_live:
        ld a,(FRAME)            ; tick the top window every 4 frames
        and 3
        jp nz,wm_loop
        call wm_top
        call wm_load
        ld a,2
        call wm_cb
        jp z,wm_loop
        call call_hl
        jp wm_loop

; ---- window contents ------------------------------------------
paint_status:
        ld b,0
        ld c,0
        call wm_cell
        ld de,s_pad
        call gfx_text
        inc hl
        ld a,(PAD)
        call gfx_hex8
        ld b,0
        ld c,1
        call wm_cell
        ld de,s_frame
        call gfx_text
        inc hl
        ld a,(FRAME)
        call gfx_hex8
        ret

paint_cursor:
        ld b,0
        ld c,0
        call wm_cell
        ld de,s_x
        call gfx_text
        ld a,(CURX)
        call gfx_hex8
        ld b,0
        ld c,1
        call wm_cell
        ld de,s_y
        call gfx_text
        ld a,(CURY)
        call gfx_hex8
        ld b,0
        ld c,2
        call wm_cell
        ld de,s_clk
        call gfx_text           ; last click inside this window
        ld a,(LCLKX)
        call gfx_hex8
        ld a,2CH                ; ','
        call gfx_put
        inc hl
        ld a,(LCLKY)
        jp gfx_hex8

; key legend (normal + FIRE-R symbol layer) and the last key seen
paint_keys:
        ld hl,key_rows
        ld c,0
pk_l:
        push hl
        push bc
        ld b,0
        call wm_cell            ; HL = VRAM address of this row
        pop bc
        ex (sp),hl              ; HL = table pointer, (SP) = VRAM address
        ld e,(hl)
        inc hl
        ld d,(hl)               ; DE = text
        inc hl
        ex (sp),hl              ; HL = VRAM address, (SP) = next table entry
        call gfx_text
        pop hl
        inc c
        ld a,c
        cp 9
        jr nz,pk_l
        ld b,0
        ld c,9
        call wm_cell
        ld de,s_raw
        call gfx_text
        ld a,(KEYRAW)
        call gfx_hex8
        ld de,s_last
        call gfx_text
        push hl
        ld a,(LASTKEY)
        ld e,a
        ld d,0
        ld hl,key_names
        add hl,de
        ld a,(hl)
        pop hl
        jp gfx_put

; ============================================================
; Shell
;   Keypad = phone keys: tap a key repeatedly to cycle its letters,
;   wait (or press another key) to commit. * = delete, # = enter.
;   The terminal is a 6x22 text buffer in RAM, repainted from RAM,
;   so it survives being covered, moved or raised.
; ============================================================

; paint callback: terminal rows 0-5 from TERM, input line on row 6
paint_shell:
        ld de,TERMV
        ld c,0
ps_row:
        push de
        ld b,0
        call wm_cell            ; HL = row address on screen
        pop de
        ex de,hl                ; HL = stored row, DE = screen
        ld b,22
        call gfx_copy
        push bc
        ld bc,22
        add hl,bc
        pop bc
        ex de,hl                ; DE = next stored row
        inc c
        ld a,c
        cp 6
        jr nz,ps_row
        ; fall through to the input line

; draw "CV>" + input + cursor on row 6 (window must be loaded)
shell_input_paint:
        ld b,0
        ld c,6
        call wm_cell
        ld de,s_prompt
        call gfx_text
        ld de,IBUF
        ld b,19
sip_loop:
        ld a,(de)
        or a
        jr z,sip_cur
        call gfx_put
        inc hl
        inc de
        djnz sip_loop
        ret
sip_cur:
        ld a,5FH                ; '_' cursor
        call gfx_put
        inc hl
        dec b
        ret z
sip_pad:
        ld a,20H
        call gfx_put
        inc hl
        djnz sip_pad
        ret

; clear terminal + input state
shell_init:
        xor a
        ld (TCOL),a
        ld (ILEN),a
        ld (IBUF),a
        ld (MLTMR),a
        ld a,0FFH
        ld (MLKEY),a
        ld a,0FH
        ld (KPREV),a
        ld de,s_welcome
        jp term_puts

; ---- terminal output (writes into the TERM buffer only) ---------
; term_nl: scroll up one row, start a new empty row
term_nl:
        ld hl,TERMV+22
        ld de,TERMV
        ld bc,1605H             ; B = 22 bytes per row, C = 5 rows
tn_l:
        call gfx_copy           ; move the rows up (inside VRAM)
        push bc
        ld bc,22
        add hl,bc
        ex de,hl
        add hl,bc
        ex de,hl
        pop bc
        dec c
        jr nz,tn_l
        ld hl,TERMV+132         ; the blank row of spaces
        ld de,TERMV+110
        ld b,22
        call gfx_copy
        xor a
        ld (TCOL),a
        ret

; A = char -> next column of the last row    clobbers A, C, DE, HL
term_putc:
        ld c,a
        ld a,(TCOL)
        cp 22
        ret nc
        ld e,a
        ld d,0
        ld hl,TERMV+110
        add hl,de
        inc a
        ld (TCOL),a
        ld a,c
        jp gfx_put

; DE = 0-terminated string    clobbers A, C, DE, HL
term_puts:
        ld a,(de)
        or a
        ret z
        push de
        call term_putc
        pop de
        inc de
        jr term_puts

; A = value -> two hex digits
term_hex8:
        push af
        rrca
        rrca
        rrca
        rrca
        call th_nib
        pop af
th_nib:
        and 0FH
        add a,30H
        cp 3AH
        jr c,th_ok
        add a,7
th_ok:
        jr term_putc

; ---- keypad input -----------------------------------------------
; B = key (0-9) + MLIDX = tap count -> A = character (wraps)
mt_char:
        ld l,b
        ld h,0
        add hl,hl
        ld de,mt_ptr
        ld a,(SYMACT)
        or a                    ; symbol layer for this letter?
        jr z,mc_n
        ld de,mt_ptr2
mc_n:
        add hl,de
        ld e,(hl)
        inc hl
        ld d,(hl)               ; DE = letters for this key
        ld a,(MLIDX)
        ld c,a
        ld h,d
        ld l,e
        ld b,0
        add hl,bc
        ld a,(hl)
        or a
        ret nz
        xor a                   ; ran off the end: wrap to first
        ld (MLIDX),a
        ld a,(de)
        ret

; called every frame by the window manager task
shell_poll:
        call wm_top
        cp SHELLID
        jp nz,app_poll          ; another window has focus
        ld a,(KEYRAW)
        ld c,a
        ld a,(KPREV)
        cp c
        ret z                   ; no change
        ld a,c
        ld (KPREV),a
        cp 12
        ret nc                  ; 15 = no key
        ld b,a
        call key_click
sp_got:
        ld a,b
        cp 10
        jr z,sp_bksp
        cp 11
        jr z,sp_enter
        ld a,(ILEN)
        or a
        jr z,sp_new             ; nothing typed yet
        ld a,(MLKEY)
        cp b
        jr nz,sp_new
        ld a,(MLIDX)            ; same key again: next letter
        inc a
        ld (MLIDX),a
        call mt_char
        ld c,a
        ld a,(ILEN)
        dec a
        ld e,a
        ld d,0
        ld hl,IBUF
        add hl,de
        ld (hl),c
        jr sp_done
sp_new:
        ld a,(ILEN)
        cp 19
        ret nc
        ld a,b
        ld (MLKEY),a
        xor a
        ld (MLIDX),a
        call sym_latch
        call mt_char
        ld c,a
        ld a,(ILEN)
        ld e,a
        ld d,0
        ld hl,IBUF
        add hl,de
        ld (hl),c
        inc hl
        ld (hl),0
        inc a
        ld (ILEN),a
sp_done:
        ld a,50                 ; about 0.8 s to tap again
        ld (MLTMR),a
sp_repaint:
        ld a,SHELLID
        call wm_load
        jp shell_input_paint
sp_bksp:
        ld a,(ILEN)
        or a
        ret z
        dec a
        ld (ILEN),a
        ld e,a
        ld d,0
        ld hl,IBUF
        add hl,de
        ld (hl),0
        ld a,0FFH
        ld (MLKEY),a
        jr sp_repaint
sp_enter:
        call term_nl            ; echo the line
        ld de,s_prompt
        call term_puts
        ld de,IBUF
        call term_puts
        ld a,(ILEN)
        or a
        call nz,shell_exec
        xor a
        ld (ILEN),a
        ld (IBUF),a
        ld a,0FFH
        ld (MLKEY),a
        call wm_top
        cp SHELLID
        ret nz                  ; a command opened another window
        ld a,SHELLID
        call wm_load
        jp paint_shell

; ---- command interpreter -----------------------------------------
; handlers are entered with DE = argument text, end with RET
shell_exec:
        ld hl,cmd_table
sx_next:
        ld a,(hl)
        or a
        jr z,sx_unknown
        ld de,IBUF
sx_cmp:
        ld a,(hl)
        or a
        jr z,sx_endcmd
        ld b,a
        ld a,(de)
        cp b
        jr nz,sx_skip
        inc hl
        inc de
        jr sx_cmp
sx_endcmd:
        ld a,(de)
        or a
        jr z,sx_found
        cp 20H
        jr nz,sx_skip
sx_found:
        inc hl
        ld c,(hl)
        inc hl
        ld b,(hl)               ; BC = handler
sx_sp:
        ld a,(de)
        cp 20H
        jr nz,sx_go
        inc de
        jr sx_sp
sx_go:
        push bc
        ret                     ; jump to the handler
sx_skip:
        ld a,(hl)
        inc hl
        or a
        jr nz,sx_skip
        inc hl
        inc hl
        jr sx_next
sx_unknown:
        ld de,IBUF              ; maybe it is an app name
        jp cmd_run

cmd_help:
        call term_nl
        ld de,h_1
        call term_puts
        call term_nl
        ld de,h_2
        call term_puts
        call term_nl
        ld de,h_3
        call term_puts
        call term_nl
        ld de,h_4
        call term_puts
        call term_nl
        ld de,h_5
        jp term_puts

cmd_cls:
        ld hl,TERMV+132         ; blank row
        ld de,TERMV
        ld bc,1606H             ; B = 22, C = 6 rows
cl_l:
        call gfx_copy
        ex de,hl
        push bc
        ld bc,22
        add hl,bc
        pop bc
        ex de,hl
        dec c
        jr nz,cl_l
        xor a
        ld (TCOL),a
        ret

cmd_echo:
        push de                 ; term_nl clobbers DE
        call term_nl
        pop de
        jp term_puts

cmd_ver:
        call term_nl
        ld de,s_ver
        jp term_puts

; TASKS: one letter per slot: R ready, S sleeping, - free
cmd_tasks:
        call term_nl
        ld de,s_slots
        call term_puts
        ld hl,TCB+2
        ld b,MAXT
ct_loop:
        ld a,(hl)
        inc a
        ld a,2DH                ; '-'
        jr z,ct_put
        ld a,(hl)
        or a
        ld a,52H                ; 'R'
        jr z,ct_put
        ld a,53H                ; 'S'
ct_put:
        push hl
        push bc
        call term_putc
        pop bc
        pop hl
        ld a,l
        add a,TCBSZ
        ld l,a
        djnz ct_loop
        ret

; PEEK aaaa: show the byte at a hex address
cmd_peek:
        ld hl,0
        ld b,4
cp_dig:
        ld a,(de)
        or a
        jr z,cp_go
        sub 30H
        jr c,cp_bad
        cp 0AH
        jr c,cp_ok
        sub 7
        cp 0AH
        jr c,cp_bad
        cp 10H
        jr nc,cp_bad
cp_ok:
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        or l
        ld l,a
        inc de
        djnz cp_dig
cp_go:
        push hl
        call term_nl
        pop hl
        push hl
        ld a,h
        call term_hex8
        pop hl
        push hl
        ld a,l
        call term_hex8
        ld a,3AH                ; ':'
        call term_putc
        pop hl
        ld a,(hl)
        jp term_hex8
cp_bad:
        call term_nl
        ld de,s_err
        jp term_puts

; ---- app commands ---------------------------------------------
; RUN name (or just the name): open an app's window
cmd_run:
        ld hl,app_table
cr_next:
        ld a,(hl)
        or a
        jr z,cr_unknown
        push de                 ; start of the typed name
cr_cmp:
        ld a,(hl)
        or a
        jr z,cr_end
        ld b,a
        ld a,(de)
        cp b
        jr nz,cr_skip
        inc hl
        inc de
        jr cr_cmp
cr_end:
        ld a,(de)               ; typed name must end here
        or a
        jr z,cr_found
        cp 20H
        jr nz,cr_skip
cr_found:
        pop de
        inc hl                  ; HL -> x of the entry
        jp wm_open
cr_skip:
        ld a,(hl)
        inc hl
        or a
        jr nz,cr_skip
        ld bc,8
        add hl,bc               ; skip x,y,w,h,title,descriptor
        pop de
        jr cr_next
cr_unknown:
        call term_nl
        ld de,s_unk
        jp term_puts

; APPS: list the apps in the registry
cmd_apps:
        ld hl,app_table
ca_loop:
        ld a,(hl)
        or a
        ret z
        push hl
        call term_nl
        pop de
        push de
        call term_puts
        pop hl
ca_skip:
        ld a,(hl)
        inc hl
        or a
        jr nz,ca_skip
        ld bc,8
        add hl,bc
        jr ca_loop

; a keypad key reached a non-shell window: A = key 0-9, 10 = *, 11 = #
app_poll:
        ld a,(KEYRAW)
        ld c,a
        ld a,(KPREV)
        cp c
        ret z
        ld a,c
        ld (KPREV),a
        ld a,c
        cp 12
        ret nc
        ld b,a
        call key_click
ap_got:
        call wm_top
        call wm_load
        ld a,4
        call wm_cb
        ret z
        ld a,b
        jp (hl)                 ; the handler RETs to our caller

; ---- apps ---------------------------------------------------------
; KEYS: remember the last key and repaint
key_keys:
        ld (LASTKEY),a
        jp paint_keys

; CURSOR: remember where the click landed and repaint
click_cursor:
        ld a,b
        ld (LCLKX),a
        ld a,c
        ld (LCLKY),a
        jp paint_cursor

; A = 0-99 -> two decimal digits at HL, HL += 2     clobbers A, B, C
gfx_dec2:
        ld c,30H
gd_t:
        sub 10
        jr c,gd_d
        inc c
        jr gd_t
gd_d:
        add a,10
        add a,30H
        ld b,a                  ; units
        ld a,c
        call gfx_put            ; tens
        inc hl
        ld a,b
        call gfx_put
        inc hl
        ret

; CLOCK: uptime hh:mm:ss
paint_clock:
        ld b,0
        ld c,0
        call wm_cell
        ld de,s_upt
        call gfx_text
        ld b,0
        ld c,1
        call wm_cell
        ld a,(T_HRS)
        call gfx_dec2
        ld a,3AH                ; ':'
        call gfx_put
        inc hl
        ld a,(T_MIN)
        call gfx_dec2
        ld a,3AH
        call gfx_put
        inc hl
        ld a,(T_SEC)
        jp gfx_dec2

; ---- CALC: keypad calculator -----------------------------------
; Digits type a number. * = next operator (+ - X /), the first press
; stores the number; # = equals; # with no operator = clear.
; Numbers are 0-65535; overflow, negative results and /0 show ERROR.

calc_clear:
        ld hl,0
        ld (CALC_ACC),hl
        ld (CALC_ENT),hl
        xor a
        ld (CALC_OP),a
        ld (CALC_ERR),a
        inc a
        ld (CALC_NEW),a
        ret

; ACC op ENT -> ACC and ENT, sets CALC_ERR on error   clobbers all
calc_eval:
        ld hl,(CALC_ACC)
        ld de,(CALC_ENT)
        ld a,(CALC_OP)
        cp 2
        jr c,ce_add
        jr z,ce_sub
        cp 3
        jr z,ce_mul
        call div16
        jr c,ce_err
        jr ce_done
ce_add:
        add hl,de
        jr c,ce_err
        jr ce_done
ce_sub:
        or a
        sbc hl,de
        jr c,ce_err
        jr ce_done
ce_mul:
        ld b,d
        ld c,e                  ; BC = ENT
        ex de,hl                ; DE = ACC
        call mul16
        jr c,ce_err
ce_done:
        ld (CALC_ACC),hl
        ld (CALC_ENT),hl
        ret
ce_err:
        ld a,1
        ld (CALC_ERR),a
        ld hl,0
        jr ce_done

; HL = DE * BC, carry set on overflow
mul16:
        ld hl,0
        ld a,16
m16_l:
        add hl,hl
        jr c,m16_o
        rl c
        rl b
        jr nc,m16_s
        add hl,de
        jr c,m16_o
m16_s:
        dec a
        jr nz,m16_l
        and a
        ret
m16_o:
        scf
        ret

; HL = HL / DE, carry set if DE = 0
div16:
        ld a,d
        or e
        jr z,d16_z
        ld b,h
        ld c,l                  ; BC = dividend, becomes the quotient
        ld hl,0                 ; remainder
        ld a,16
d16_l:
        sla c
        rl b
        adc hl,hl
        jr c,d16_s
        or a
        sbc hl,de
        jr nc,d16_q
        add hl,de
        jr d16_n
d16_s:
        or a
        sbc hl,de
d16_q:
        inc c
d16_n:
        dec a
        jr nz,d16_l
        ld h,b
        ld l,c
        and a
        ret
d16_z:
        scf
        ret

; HL = value, BC = power of ten, DE = output ptr: store one digit
d16_digit:
        ld a,2FH
d16d_l:
        inc a
        or a
        sbc hl,bc
        jr nc,d16d_l
        add hl,bc
        ld (de),a
        inc de
        ret

; DE = value, HL = VRAM addr: print 5 digits (leading zeros blank)
put_dec16:
        push hl
        ex de,hl
        ld de,DBUF
        ld bc,10000
        call d16_digit
        ld bc,1000
        call d16_digit
        ld bc,100
        call d16_digit
        ld bc,10
        call d16_digit
        ld a,l
        add a,30H
        ld (de),a
        ld hl,DBUF
        ld b,4
pd_z:
        ld a,(hl)
        cp 30H
        jr nz,pd_p
        ld (hl),20H
        inc hl
        djnz pd_z
pd_p:
        pop hl
        ld de,DBUF
        ld b,5
pd_l:
        ld a,(de)
        call gfx_put
        inc hl
        inc de
        djnz pd_l
        ret

paint_calc:
        ld b,0
        ld c,0
        call wm_cell
        ld de,s_num
        call gfx_text
        ld de,(CALC_ENT)
        call put_dec16
        ld b,0
        ld c,1
        call wm_cell
        ld de,s_acc
        call gfx_text
        ld de,(CALC_ACC)
        call put_dec16
        inc hl
        ld a,(CALC_OP)
        ld e,a
        ld d,0
        push hl
        ld hl,op_chars
        add hl,de
        ld a,(hl)
        pop hl
        call gfx_put
        ld b,0
        ld c,2
        call wm_cell
        ld a,(CALC_ERR)
        or a
        ld de,s_ok
        jr z,pc_e
        ld de,s_error
pc_e:
        call gfx_text
        ld b,0
        ld c,4
        call wm_cell
        ld de,c_h1
        call gfx_text
        ld b,0
        ld c,5
        call wm_cell
        ld de,c_h2
        jp gfx_text

; A = key: 0-9 digit, 10 = *, 11 = #
key_calc:
        ld c,a
        ld a,(CALC_ERR)
        or a
        jr z,kc_ok
        call calc_clear         ; any key clears an error
kc_ok:
        ld a,c
        cp 10
        jr z,kc_star
        jr nc,kc_hash
        ld a,(CALC_NEW)         ; a digit
        or a
        jr z,kc_app
        ld hl,0
        ld (CALC_ENT),hl
        xor a
        ld (CALC_NEW),a
kc_app:
        ld hl,(CALC_ENT)        ; ENT = ENT * 10 + digit
        ld d,h
        ld e,l
        add hl,hl
        jr c,kc_pnt
        add hl,hl
        jr c,kc_pnt
        add hl,de
        jr c,kc_pnt
        add hl,hl
        jr c,kc_pnt
        ld e,c
        ld d,0
        add hl,de
        jr c,kc_pnt
        ld (CALC_ENT),hl
kc_pnt:
        jp paint_calc
kc_star:
        ld a,(CALC_NEW)
        or a
        jr nz,kc_cycle          ; operator just pressed: only cycle it
        ld a,(CALC_OP)
        or a
        jr z,kc_first
        call calc_eval          ; chain: finish the pending operation
        jr kc_cycle
kc_first:
        ld hl,(CALC_ENT)
        ld (CALC_ACC),hl
kc_cycle:
        ld a,(CALC_OP)
        inc a
        cp 5
        jr c,kc_ops
        ld a,1
kc_ops:
        ld (CALC_OP),a
        ld a,1
        ld (CALC_NEW),a
        jp paint_calc
kc_hash:
        ld a,(CALC_OP)
        or a
        jr z,kc_clr
        call calc_eval
        xor a
        ld (CALC_OP),a
        inc a
        ld (CALC_NEW),a
        jp paint_calc
kc_clr:
        call calc_clear
        jp paint_calc

; ---- RAM probe ---------------------------------------------------
; HL = address: Z set if it holds RAM (write/read 55h and AAh).
; The old byte is put back. Clobbers A, B.
ram_test:
        ld b,(hl)
        ld (hl),055H
        ld a,(hl)
        cp 055H
        jr nz,rt_no
        ld (hl),0AAH
        ld a,(hl)
        cp 0AAH
        jr nz,rt_no
        ld (hl),b
        xor a
        ret
rt_no:
        ld (hl),b
        or 1
        ret

; ---- hex parsing / POKE ---------------------------------------------
; DE -> hex text: HL = value (up to 4 digits), DE after the digits,
; carry set on a bad character. Ends at 0 or a space.
hex_word:
        ld hl,0
        ld b,4
hw_dig:
        ld a,(de)
        or a
        ret z
        cp 20H
        ret z
        sub 30H
        jr c,hw_bad
        cp 0AH
        jr c,hw_ok
        sub 7
        cp 0AH
        jr c,hw_bad
        cp 10H
        jr nc,hw_bad
hw_ok:
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        or l
        ld l,a
        inc de
        djnz hw_dig
        or a
        ret
hw_bad:
        scf
        ret

; POKE aaaa dd: write a byte (try it on 2000h with an SGM or ADAM)
cmd_poke:
        call hex_word
        jr c,cpk_bad
        push hl
cpk_sp:
        ld a,(de)
        cp 20H
        jr nz,cpk_val
        inc de
        jr cpk_sp
cpk_val:
        or a
        jr z,cpk_bad2
        call hex_word
        jr c,cpk_bad2
        ld a,l
        pop hl
        ld (hl),a
        ret
cpk_bad2:
        pop hl
cpk_bad:
        call term_nl
        ld de,s_err
        jp term_puts

; ---- BIOS sound service ---------------------------------------------
; Songs use the BIOS note format (see the Coleco sound manual):
;   note:   header (channel<<6, type 0), freq low, attn<<4 | freq high, length
;   rest:   channel<<6 | 20h | length
;   repeat: channel<<6 | 18h
;   end:    channel<<6 | 10h   (the song stops by itself)
; All BIOS sound calls are made from the NMI. Tasks only leave a request:
;   SNDREQ = song number (1-3), SNDREQT = frames until it is stopped
;   (0 = let it play / loop), or SNDREQ = 0FFH to stop everything.

; called from the NMI (inside poll_pad, IX/IY already saved)
snd_service:
        ld a,(SNDREQ)
        or a
        jr z,ss_tmr
        ld b,a
        xor a
        ld (SNDREQ),a
        ld a,b
        cp 0FFH
        jr z,ss_stop
        ld a,(SNDREQT)
        ld (SNDTMR),a
        ld a,1
        ld (SNDACT),a
        call 1FF1H              ; BIOS PLAY_IT, B = song
        jr ss_run
ss_stop:
        call snd_reset
        jr ss_run
ss_tmr:
        ld a,(SNDTMR)
        or a
        jr z,ss_run
        dec a
        ld (SNDTMR),a
        jr nz,ss_run
        xor a
        ld (SNDACT),a           ; the song ended by itself (END code)
ss_run:
        call 1F61H              ; BIOS PLAY_SONGS
        jp 1FF4H                ; BIOS SOUND_MAN

; silence everything (BIOS SOUND_INIT)
snd_reset:
        xor a
        ld (SNDACT),a
        ld (SNDTMR),a
        ld hl,snd_table
        ld b,4
        jp 1FEEH

; short tick when a key is accepted (only if nothing else is playing)
key_click:
        ld a,(SNDCLK)
        or a
        ret z
        ld a,(SNDACT)
        or a
        ret nz
        ld a,(SNDREQ)
        or a
        ret nz
        ld a,2
        ld (SNDREQT),a
        ld a,2                  ; song 2 = click
        ld (SNDREQ),a
        ret

; SND n: play song n   STOP: silence   CLICK: key clicks on/off
cmd_snd:
        call dec_byte
        jr c,cs_bad
        or a
        jr z,cs_bad
        cp 4
        jr nc,cs_bad
        ld b,a
        ld e,a
        ld d,0
        ld hl,snd_times-1
        add hl,de
        ld a,(hl)
        ld (SNDREQT),a
        ld a,b
        ld (SNDREQ),a
        ret
cs_bad:
        call term_nl
        ld de,s_err
        jp term_puts

cmd_stop:
        ld a,0FFH
        ld (SNDREQ),a
        ret

cmd_click:
        ld a,(SNDCLK)
        xor 1
        ld (SNDCLK),a
        push af
        call term_nl
        pop af
        ld de,s_clkon
        jr nz,cc_p
        ld de,s_clkoff
cc_p:
        jp term_puts

; ---- inactivity blanking ------------------------------------------------
; once per second (NMI): count up; at the limit switch the display off
idle_tick:
        ld a,(BLANKED)
        or a
        ret nz
        ld hl,(IDLELIM)
        ld a,h
        or l
        ret z                   ; 0 = never blank
        ld de,(IDLESEC)
        inc de
        ld (IDLESEC),de
        or a
        sbc hl,de
        jr c,it_blank
        ret nz
it_blank:
        ld a,1
        ld (BLANKED),a
        ld a,0A0H               ; R1: 16K, display OFF, NMI on
        out (VDP_CTL),a
        ld a,81H
        out (VDP_CTL),a
        ret

; activity: restart the timer and switch the display back on   clobbers A, HL
idle_wake:
        ld hl,0
        ld (IDLESEC),hl
        ld a,(BLANKED)
        or a
        ret z
        xor a
        ld (BLANKED),a
        ld a,0E0H               ; R1: 16K, display on, NMI on
        out (VDP_CTL),a
        ld a,81H
        out (VDP_CTL),a
        ret

; A = minutes (0 = never)
blank_set:
        ld (IDLEMIN),a
        ld hl,0
        ld (IDLELIM),hl
        ld (IDLESEC),hl
        or a
        jr z,bs_st
        ld b,a
        ld de,60
bs_l:
        add hl,de
        djnz bs_l
bs_st:
        ld (IDLELIM),hl
        ret

; BLANK [minutes]: show or set the blanking time (0 = off)
cmd_blank:
        ld a,(de)
        or a
        jr z,cb_show
        call dec_byte
        jr c,cb_bad
        call blank_set
        jr cb_show
cb_bad:
        call term_nl
        ld de,s_err
        jp term_puts
cb_show:
        call term_nl
        ld de,s_blank
        call term_puts
        ld a,(IDLEMIN)
        or a
        jr nz,cb_n
        ld de,s_off
        jp term_puts
cb_n:
        call term_dec
        ld de,s_min
        jp term_puts

; DE -> decimal digits: A = value 0-255, carry set if none or too big
dec_byte:
        push de
        ld bc,0
db_l:
        ld a,(de)
        sub 30H
        jr c,db_end
        cp 10
        jr nc,db_end
        ld h,b
        ld l,c
        add hl,hl
        add hl,hl
        add hl,bc
        add hl,hl               ; HL = BC * 10
        ld c,a
        ld b,0
        add hl,bc               ; + digit
        ld b,h
        ld c,l
        inc de
        ld a,b
        or a
        jr z,db_l               ; still below 256
        pop hl
        scf
        ret
db_end:
        pop hl
        or a
        sbc hl,de               ; zero if no digit was read
        jr z,db_none
        ld a,c
        or a
        ret
db_none:
        scf
        ret

; A = 0-255 -> decimal in the terminal, no leading zeros
term_dec:
        ld c,a
        ld b,0
        ld d,100
        call td_dig
        ld d,10
        call td_dig
        ld a,c
        add a,30H
        jp term_putc
td_dig:
        ld e,30H
td_l:
        ld a,c
        cp d
        jr c,td_p
        sub d
        ld c,a
        inc e
        jr td_l
td_p:
        ld a,e
        cp 30H
        jr nz,td_out
        ld a,b
        or a
        ret z                   ; leading zero: skip
        ld a,e
td_out:
        push bc
        push de
        call term_putc
        pop de
        pop bc
        ld b,1
        ret

; BIOS song table: note list, song data area. Song 1 must use area 1.
snd_table:
        .dw snd_hammer,SNDAREA          ; 1 DK hammer (loops until STOP)
        .dw snd_beep,SNDAREA+10         ; 2 key click
        .dw snd_chime,SNDAREA+20        ; 3 boot chime
snd_times:
        .db 0,2,24                      ; auto-stop frames for SND n

snd_beep:
        .db 40H,70H,40H,02H             ; ch1, ~1 kHz, 2 frames
        .db 50H                         ; END code, channel 1
snd_chime:
        .db 40H,0D6H,40H,04H            ; C5
        .db 40H,0AAH,40H,04H            ; E5
        .db 40H,8FH,40H,04H             ; G5
        .db 40H,6BH,40H,0CH             ; C6
        .db 50H                         ; END code, channel 1
; Donkey Kong style hammer loop, taken from hammer.z80 (channel 2)
snd_hammer:
        .db 080H,0E0H,021H,006H,0A6H
        .db 080H,0E0H,021H,003H,0A3H
        .db 080H,0E0H,021H,003H,0A3H
        .db 080H,0E0H,021H,006H,0A6H
        .db 080H,0E0H,021H,006H,0A6H
        .db 080H,07DH,021H,006H,0A6H
        .db 080H,0E0H,021H,006H,0A6H
        .db 080H,07DH,021H,006H,0A6H
        .db 080H,0E0H,021H,006H,0A6H
        .db 080H,07DH,021H,006H,0A6H
        .db 080H,07DH,021H,003H,0A3H
        .db 080H,07DH,021H,003H,0A3H
        .db 080H,07DH,021H,006H,0A6H
        .db 080H,07DH,021H,006H,0A6H
        .db 080H,040H,021H,006H,0A6H
        .db 080H,07DH,021H,006H,0A6H
        .db 080H,040H,021H,006H,0A6H
        .db 080H,07DH,021H,006H,0A6H
        .db 098H

; ---- symbol layer (one-shot) ---------------------------------------
; FIRE-R (or the SYM command) turns the symbol layer on for the NEXT
; letter you start; tapping the same key again cycles inside that layer.
; "SYM" shows in the menu bar while it is armed.
sym_poll:
        ld a,(PADEDGE)
        bit 5,a
        ret z
        res 5,a
        ld (PADEDGE),a
        ld a,(SYMMODE)
        xor 1
        ld (SYMMODE),a
        ret

; a new letter starts: remember its layer, disarm   clobbers A
sym_latch:
        ld a,(SYMMODE)
        ld (SYMACT),a
        xor a
        ld (SYMMODE),a
        ret

; keep the menu bar marker in step with SYMMODE
menu_ind:
        ld a,(SYMMODE)
        ld hl,SYMDRAWN
        cp (hl)
        ret z
        ld (hl),a
        ld de,m_off
        or a
        jr z,mi_go
        ld de,m_sym
mi_go:
        ld hl,181CH             ; row 0, column 28
        ld b,4
mi_l:
        ld a,(de)
        add a,80H
        call gfx_put
        inc hl
        inc de
        djnz mi_l
        ret

cmd_sym:
        ld a,(SYMMODE)
        xor 1
        ld (SYMMODE),a
        ret

m_sym:
        .db "SYM "
m_off:
        .db "    "

; ============================================================
; Link driver (expansion-port board, see CVOS_LINK_PLAN.md)
;   UART (16550)  registers at NETBASE+0..7
;   bit-bang pair at NETBASE+8:  write bit 0 = TX line, read bit 1 = RX line
; Packet: AA 55 len(1-16) data... crc8(len+data, poly 07h)
; Backend is chosen by NETMODE: NET UART, NET BB or NET CP (auto = UART if found).
; Backend 3 uses the player 2 controller port: TX = pin 8 (the joystick
; strobe, driven by writes to ports C0h/80h), RX = pin 6 (read bit 6 of
; port FFh). Idle level is high. See CVOS_LINK_PLAN.md for the cable.
; ============================================================

; C = NETBASE + A                     clobbers A
uart_reg:
        ld c,a
        ld a,(NETBASE)
        add a,c
        ld c,a
        ret

; 8N1, FIFO on, divisor NETDIV, no interrupts, no loopback
uart_init:
        ld a,3
        call uart_reg
        ld a,83H
        out (c),a               ; DLAB = 1
        xor a
        call uart_reg
        ld a,(NETDIV)
        out (c),a               ; divisor low
        ld a,1
        call uart_reg
        xor a
        out (c),a               ; divisor high
        ld a,3
        call uart_reg
        ld a,03H
        out (c),a               ; DLAB = 0, 8 bits, no parity, 1 stop
        ld a,2
        call uart_reg
        ld a,07H
        out (c),a               ; FIFO enable + clear
        ld a,1
        call uart_reg
        xor a
        out (c),a               ; no interrupts
        ld a,4
        call uart_reg
        xor a
        out (c),a               ; no loopback
        ret

; Z set if something answers like a UART (scratch register at +7)
uart_detect:
        ld a,7
        call uart_reg
        ld a,55H
        out (c),a
        in a,(c)
        cp 55H
        ret nz
        ld a,0AAH
        out (c),a
        in a,(c)
        cp 0AAH
        ret

; A = byte. CF set if the transmitter never became ready.
uart_tx:
        push af
        ld a,5
        call uart_reg           ; line status
        ld b,0
ut_w:
        in a,(c)
        bit 5,a                 ; transmitter empty?
        jr nz,ut_go
        djnz ut_w
        pop af
        scf
        ret
ut_go:
        ld a,(NETBASE)
        ld c,a
        pop af
        out (c),a
        or a
        ret

; B = frames to wait. Returns A = byte, CF set on timeout.
uart_rx:
ur_l:
        ld a,5
        call uart_reg
        in a,(c)
        bit 0,a                 ; data ready?
        jr nz,ur_go
        ld a,b
        or a
        jr z,ur_to
        dec b
        ld a,1
        call sleep
        jr ur_l
ur_go:
        ld a,(NETBASE)
        ld c,a
        in a,(c)
        or a
        ret
ur_to:
        scf
        ret

; ---- bit-bang backend (8N1, LSB first; NMI must be off) ----------------
; C = port of the bit-bang pair
bb_port:
        ld a,(NETBASE)
        add a,8
        ld c,a
        ret

bb_dly:
        ld b,BBTXD
bd_l:
        djnz bd_l
        ret

; E = byte, C = port. Clobbers A, B, D, E.
bb_tx:
        xor a                   ; start bit
        out (c),a
        call bb_dly
        ld d,8
bt_l:
        ld a,e
        and 1
        out (c),a
        call bb_dly
        srl e
        dec d
        jr nz,bt_l
        ld a,1                  ; stop bit (line idles high)
        out (c),a
        call bb_dly
        call bb_dly             ; extra idle: the receiver is still busy
        call bb_dly             ; with the previous byte (CRC, store)
        call bb_dly
        ret

; C = port. Returns A = byte, CF set after about 1 s without a start bit.
; Clobbers B, D, E, HL.
bb_rx:
        ld hl,0
br_w:
        in a,(c)
        and 2
        jr z,br_s               ; line went low: start bit
        dec hl
        ld a,h
        or l
        jr nz,br_w
        scf
        ret
br_s:
        ld b,BBHALF             ; to the middle of bit 0
br_d:
        djnz br_d
        ld d,8
        ld e,0
br_b:
        in a,(c)
        and 2
        add a,0FEH              ; carry = line level
        rr e
        ld b,BBRXD
br_e:
        djnz br_e
        dec d
        jr nz,br_b
        ld b,BBSTOP             ; ride out the stop bit
br_f:
        djnz br_f
        ld a,e
        or a
        ret

; ---- controller-port link backend (mode 3, NMI must be off) ------------------
; TX: writing port C0h pulls controller pin 8 low (joystick strobe), writing
; 80h lets it go high (keypad strobe, pin 5 goes low instead). Pin 8 is the
; line, so a 1 bit = write 80h, a 0 bit = write C0h; the value is ignored.
; RX: player 2 is read at port FFh, pin 6 = bit 6 (1 = high).

; E = byte. Clobbers A, B, C, D, E.
cp_tx:
        ld c,0C0H               ; start bit = low
        out (c),a
        call cp_dly
        ld d,8
cpt_l:
        ld a,e
        and 1
        ld c,0C0H
        jr z,cpt_o
        ld c,80H
cpt_o:
        out (c),a
        call cp_dly
        srl e
        dec d
        jr nz,cpt_l
        ld c,80H                ; stop bit = high (idle)
        out (c),a
        call cp_dly
        call cp_dly             ; extra idle, as in bb_tx
        call cp_dly
        call cp_dly
        ret

cp_dly:
        ld b,CPTXD
cd_l:
        djnz cd_l
        ret

; Returns A = byte, CF set after about 1 s without a start bit.
; Clobbers B, D, E, HL.
cp_rx:
        ld hl,0
cr_w:
        in a,(0FFH)
        and 40H
        jr z,cr_s               ; pin 6 went low: start bit
        dec hl
        ld a,h
        or l
        jr nz,cr_w
        scf
        ret
cr_s:
        ld b,CPHALF
cr_d:
        djnz cr_d
        ld d,8
        ld e,0
cr_b:
        in a,(0FFH)
        and 40H
        add a,0C0H              ; carry = line level
        rr e
        ld b,CPRXD
cr_e:
        djnz cr_e
        dec d
        jr nz,cr_b
        ld b,CPSTOP
cr_f:
        djnz cr_f
        ld a,e
        or a
        ret

; one byte through the bit-banged backends (mode 2 or 3)
net_rxb:
        ld a,(NETMODE)
        cp 3
        jr z,cp_rx
        call bb_port
        jp bb_rx

; wait until the draw queue is empty
q_drain:
        ld a,(Q_HEAD)
        ld hl,Q_TAIL
        cp (hl)
        ret z
        call yield
        jr q_drain

; switch the vblank NMI off (done by the NMI itself, so the VDP is idle)
bb_begin:
        call q_drain
        ld a,1
        ld (NETREQ),a
bbg_w:
        halt
        ld a,(NETREQ)
        cp 2
        jr nz,bbg_w
        ; fall through

; NMI is off: drive the TX line high and hold it for about 2 ms, so the
; first start bit has a clean falling edge     clobbers A, B, C
line_idle:
        ld a,(NETMODE)
        cp 3
        jr z,li_cp
        call bb_port
        ld a,1
        out (c),a
        jr li_wait
li_cp:
        out (80H),a             ; pin 8 high
li_wait:
        ld c,2
        ld b,0
li_l:
        djnz li_l
        dec c
        jr nz,li_l
        ret

; switch the NMI back on
bb_end:
        xor a                   ; clear the request BEFORE the NMI comes back:
        ld (NETREQ),a           ; a pending frame interrupt fires at once
        in a,(VDP_CTL)          ; drop the old frame flag, or the next frame
                                ; could nest inside that late interrupt
        ld a,(BLANKED)
        or a
        ld a,0E0H
        jr z,bbe_w
        ld a,0A0H
bbe_w:
        out (VDP_CTL),a
        ld a,81H
        out (VDP_CTL),a
        ret

; ---- byte level, both backends ---------------------------------------------
net_begin:
        ld a,(NETMODE)
        cp 2
        ret c                   ; the UART needs no help
        jp bb_begin
net_end:
        ld a,(NETMODE)
        cp 2
        ret c
        jp bb_end

; A = byte. Keeps BC, DE.
net_tx:
        push bc
        push de
        ld e,a
        ld a,(NETMODE)
        cp 2
        jr c,nt_u
        jr z,nt_b
        call cp_tx
        jr nt_ok
nt_b:
        call bb_port
        call bb_tx
nt_ok:
        or a
        jr nt_x
nt_u:
        ld a,e
        call uart_tx
nt_x:
        pop de
        pop bc
        ret

; wait up to about 4 s for a byte: A, CF = timeout
net_wait:
        ld a,(NETMODE)
        cp 1
        jr nz,nw_bb
        ld b,240
        jp uart_rx
nw_bb:
        ld a,4
        ld (NETTMP),a
nw_l:
        call net_rxb
        ret nc
        ld a,(NETTMP)
        dec a
        ld (NETTMP),a
        jr nz,nw_l
        scf
        ret

; next byte of a packet that has started: A, CF = timeout
net_next:
        ld a,(NETMODE)
        cp 1
        jr nz,nn_bb
        ld b,2
        jp uart_rx
nn_bb:
        jp net_rxb

; A = byte: NETCRC = crc8(NETCRC, A)    clobbers A
crc_upd:
        push hl
        push bc
        ld hl,NETCRC
        xor (hl)
        ld b,8
cr8_l:
        add a,a
        jr nc,cr8_s
        xor 07H
cr8_s:
        djnz cr8_l
        ld (NETCRC),a
        pop bc
        pop hl
        ret

net_putc:
        push af
        call crc_upd
        pop af
        jp net_tx

; ---- packets --------------------------------------------------------------------
; send NETLEN bytes from NETBUF
net_send:
        call net_begin
        xor a
        ld (NETCRC),a
        ld a,0AAH
        call net_tx
        ld a,55H
        call net_tx
        ld a,(NETLEN)
        ld c,a
        call net_putc
        ld de,NETBUF
ns_l:
        ld a,(de)
        call net_putc
        inc de
        dec c
        jr nz,ns_l
        ld a,(NETCRC)
        call net_tx
        jp net_end

; receive one packet into NETBUF. CF set on timeout or bad crc.
net_recv:
        call net_begin
nr_h:
        call net_wait           ; hunt for AA 55
        jr c,nr_fail
        cp 0AAH
        jr nz,nr_h
        call net_next
        jr c,nr_fail
        cp 55H
        jr nz,nr_h
        call net_next           ; length
        jr c,nr_fail
        or a
        jr z,nr_fail
        cp 17
        jr nc,nr_fail
        ld (NETLEN),a
        ld c,a
        xor a
        ld (NETCRC),a
        ld a,c
        call crc_upd
        xor a
        ld (NETIDX),a
nr_d:
        call net_next
        jr c,nr_fail
        push af
        call crc_upd
        ld a,(NETIDX)
        ld e,a
        ld d,0
        ld hl,NETBUF
        add hl,de
        pop af
        ld (hl),a
        ld a,(NETIDX)
        inc a
        ld (NETIDX),a
        ld hl,NETLEN
        cp (hl)
        jr nz,nr_d
        call net_next           ; crc
        jr c,nr_fail
        ld hl,NETCRC
        cp (hl)
        jr nz,nr_fail
        call net_end
        ld a,(NETLEN)
        or a
        ret
nr_fail:
        call net_end
        scf
        ret

; if the mode is still unknown, use a UART when one answers
net_auto:
        ld a,(NETMODE)
        or a
        ret nz
        call uart_detect
        ret nz
        ld a,1
        ld (NETMODE),a
        jp uart_init

; DE -> text, HL -> 0-terminated word: Z if the text starts with that word
; and ends there (0 or space). Keeps DE.
str_eq:
        push de
se_l:
        ld a,(hl)
        or a
        jr z,se_end
        ld b,a
        ld a,(de)
        cp b
        jr nz,se_no
        inc hl
        inc de
        jr se_l
se_end:
        ld a,(de)
        or a
        jr z,se_yes
        cp 20H
        jr z,se_yes
se_no:
        pop de
        or 1
        ret
se_yes:
        pop de
        xor a
        ret

; ---- shell commands ------------------------------------------------------------------------
; NET            show the board and mode      NET UART / NET BB / NET CP   choose the backend
; NET hh         set the base port (hex)
cmd_net:
        ld a,(de)
        or a
        jr z,cn_auto
        ld hl,s_uartw
        call str_eq
        jr nz,cn_n1
        ld a,(NETMODE)
        push af
        xor a
        ld (NETMODE),a
        call net_auto           ; detect
        pop bc
        ld a,(NETMODE)
        or a
        jr nz,cn_show
        ld a,b
        ld (NETMODE),a
        call term_nl
        ld de,s_nouart
        jp term_puts
cn_n1:
        ld hl,s_bbw
        call str_eq
        jr nz,cn_n3
        ld a,2
        ld (NETMODE),a
        jr cn_show
cn_n3:
        ld hl,s_cpw
        call str_eq
        jr nz,cn_n2
        ld a,3
        ld (NETMODE),a
        jr cn_show
cn_n2:
        call hex_word
        jr c,cn_bad
        ld a,l
        ld (NETBASE),a
        xor a
        ld (NETMODE),a
cn_auto:
        call net_auto
cn_show:
        call term_nl
        ld de,s_net
        call term_puts
        ld a,(NETBASE)
        call term_hex8
        ld a,20H
        call term_putc
        ld a,(NETMODE)
        add a,a
        ld e,a
        ld d,0
        ld hl,net_names
        add hl,de
        ld e,(hl)
        inc hl
        ld d,(hl)
        jp term_puts
cn_bad:
        call term_nl
        ld de,s_err
        jp term_puts

; NETTEST: UART = its internal loopback; bit-bang = TX must read back on RX
; (a plug with tip and ring joined in the jack); controller port = a plug
; joining pin 8 to pin 6 in the player 2 socket
cmd_nettest:
        call net_auto
        call term_nl
        ld a,(NETMODE)
        or a
        jr z,nz_none
        cp 1
        jr z,nz_uart
        cp 3
        jr z,nz_cp
        call bb_port
        xor a
        out (c),a
        in a,(c)
        and 2
        jr nz,nz_fail
        ld a,1
        out (c),a
        in a,(c)
        and 2
        jr z,nz_fail
        jr nz_ok
nz_cp:
        out (0C0H),a            ; pin 8 low: pin 6 must read low
        in a,(0FFH)
        and 40H
        jr nz,nz_fail
        out (80H),a             ; pin 8 high: pin 6 must read high
        in a,(0FFH)
        and 40H
        jr z,nz_fail
        jr nz_ok
nz_uart:
        ld a,4
        call uart_reg
        ld a,10H
        out (c),a               ; loopback on
        ld a,0A5H
        call uart_tx
        jr c,nz_uend
        ld b,3
        call uart_rx
        jr c,nz_uend
        cp 0A5H
        jr nz,nz_uend
        ld b,0                  ; remember: passed
        jr nz_uoff
nz_uend:
        ld b,1                  ; failed
nz_uoff:
        push bc
        ld a,4
        call uart_reg
        xor a
        out (c),a               ; loopback off
        pop bc
        ld a,b
        or a
        jr nz,nz_fail
nz_ok:
        ld de,s_lbok
        jp term_puts
nz_fail:
        ld de,s_lbfail
        jp term_puts
nz_none:
        ld de,s_nolink
        jp term_puts

; SEND text: up to 16 characters (the 19-character input line allows 14)
cmd_send:
        ld a,(de)
        or a
        jr z,sd_bad
        push de
        call net_auto
        pop de
        ld a,(NETMODE)
        or a
        jr z,nz_none2
        ld hl,NETBUF
        ld b,0
sd_c:
        ld a,(de)
        or a
        jr z,sd_go
        ld (hl),a
        inc hl
        inc de
        inc b
        ld a,b
        cp 16
        jr nz,sd_c
sd_go:
        ld a,b
        ld (NETLEN),a
        call net_send
        call term_nl
        ld de,s_sent
        jp term_puts
sd_bad:
        call term_nl
        ld de,s_err
        jp term_puts
nz_none2:
        call term_nl
        ld de,s_nolink
        jp term_puts

; RECV: wait up to about 4 s for one packet and print it
cmd_recv:
        call net_auto
        ld a,(NETMODE)
        or a
        jr z,nz_none2
        call term_nl
        ld de,s_wait
        call term_puts
        call net_recv
        jr c,rv_fail
        call term_nl
        ld hl,NETBUF
        ld a,(NETLEN)
        ld b,a
rv_p:
        ld a,(hl)
        push hl
        push bc
        call term_putc
        pop bc
        pop hl
        inc hl
        djnz rv_p
        ret
rv_fail:
        call term_nl
        ld de,s_rxfail
        jp term_puts

net_names:
        .dw s_m0,s_m1,s_m2,s_m3

; ---- shared multi-tap timer ------------------------------------
mt_tick:
        ld a,(MLTMR)
        or a
        ret z
        dec a
        ld (MLTMR),a
        ret nz
        ld a,0FFH               ; timeout: the letter is committed
        ld (MLKEY),a
        ret

; ---- NOTE: notepad -------------------------------------------------
; 8 rows x 20 columns kept in VRAM (survives closing the window).
; Digit keys = multi-tap letters, * = delete, # = new line,
; click = move the caret. The caret is drawn as an inverted cell.

note_init:
        xor a
        ld (NCOL),a
        ld (NROW),a
        ret

; HL = NOTEV + NROW*20 + NCOL (VRAM address of the caret cell)  clobbers A, B, DE
note_addr:
        ld hl,NOTEV
        ld a,(NROW)
        or a
        jr z,na_c
        ld b,a
        ld de,20
na_r:
        add hl,de
        djnz na_r
na_c:
        ld a,(NCOL)
        ld e,a
        ld d,0
        add hl,de
        ret

paint_note:
        ld de,NOTEV
        ld c,0
pn_row:
        push de
        ld b,0
        call wm_cell
        pop de
        ex de,hl                ; HL = stored row, DE = screen
        ld b,20
        call gfx_copy
        push bc
        ld bc,20
        add hl,bc
        pop bc
        ex de,hl                ; DE = next stored row
        inc c
        ld a,c
        cp 8
        jr nz,pn_row
        ld a,(NCOL)             ; caret: inverted copy of the cell
        ld b,a
        ld a,(NROW)
        ld c,a
        call wm_cell
        push hl                 ; screen address
        call note_addr
        pop de
        ld b,1
        jp gfx_copyi

; A = key: 0-9 multi-tap, 10 = *, 11 = #
key_note:
        ld b,a
        cp 10
        jr z,kn_bksp
        jp nc,kn_enter
        ld a,(NCOL)             ; same key again on this row: next letter
        or a
        jr z,kn_new
        ld a,(MLKEY)
        cp b
        jr nz,kn_new
        ld a,(MLIDX)
        inc a
        ld (MLIDX),a
        call mt_char            ; A = letter (B = key)
        ld c,a
        ld a,(NCOL)
        dec a
        ld (NCOL),a             ; step back onto the pending letter
        call note_addr
        ld a,c
        call gfx_put
        ld a,(NCOL)
        inc a
        ld (NCOL),a
        jr kn_done
kn_new:
        ld a,b
        ld (MLKEY),a
        xor a
        ld (MLIDX),a
        call sym_latch
        call mt_char
        ld c,a
        call note_addr
        ld a,c
        call gfx_put
        ld a,(NCOL)
        inc a
        cp 20
        jr c,kn_set
        ld a,(NROW)
        cp 7
        jr nc,kn_last           ; last row is full: stay on its last cell
        inc a
        ld (NROW),a
        xor a
        ld (NCOL),a
        ld a,0FFH
        ld (MLKEY),a
        jr kn_done
kn_last:
        ld a,19
kn_set:
        ld (NCOL),a
        jr kn_done
kn_bksp:
        ld a,0FFH
        ld (MLKEY),a
        ld a,(NCOL)
        or a
        jr nz,kb_col
        ld a,(NROW)
        or a
        jr z,kn_done            ; already at the top-left
        dec a
        ld (NROW),a
        ld a,19
        ld (NCOL),a
        jr kb_clr
kb_col:
        dec a
        ld (NCOL),a
kb_clr:
        call note_addr
        ld a,20H
        call gfx_put
        jr kn_done
kn_enter:
        ld a,0FFH
        ld (MLKEY),a
        xor a
        ld (NCOL),a
        ld a,(NROW)
        cp 7
        jr nc,kn_done
        inc a
        ld (NROW),a
kn_done:
        ld a,50                 ; about 0.8 s to tap the same key again
        ld (MLTMR),a
        jp paint_note

; click inside the notepad: put the caret there
click_note:
        ld a,b
        ld (NCOL),a
        ld a,c
        ld (NROW),a
        ld a,0FFH
        ld (MLKEY),a
        jp paint_note

; ---- MEM: stack monitor -----------------------------------------
; HL = lowest address of a stack, B = its size -> A = bytes ever used
; (stacks were filled with A5h at boot)
stk_used:
su_l:
        ld a,(hl)
        cp 0A5H
        jr nz,su_d
        inc hl
        djnz su_l
su_d:
        ld a,b
        ret

paint_mem:
        xor a
        ld (MEMI),a
pm_loop:
        ld a,(MEMI)
        ld c,a
        ld b,0
        call wm_cell
        ld de,s_t
        call gfx_text           ; "T"
        ld a,(MEMI)
        add a,30H
        call gfx_put            ; slot number
        inc hl
        ld a,20H
        call gfx_put
        inc hl
        push hl
        ld a,(MEMI)             ; stack base = 7200h + slot*64
        rrca
        rrca
        ld l,a
        ld h,72H
        ld b,64
        call stk_used
        pop hl
        call gfx_dec2           ; bytes used
        ld de,s_of64
        call gfx_text
        ld a,(MEMI)
        inc a
        ld (MEMI),a
        cp 2
        jr nz,pm_loop
        ld b,0
        ld c,2
        call wm_cell
        ld de,s_nmi
        call gfx_text
        push hl
        ld hl,72C0H             ; NMI stack
        ld b,64
        call stk_used
        pop hl
        call gfx_dec2
        ld de,s_of32
        call gfx_text
        ld b,0
        ld c,3
        call wm_cell
        ld de,s_win
        call gfx_text
        ld a,(WCOUNT)
        add a,30H
        call gfx_put
        inc hl
        ld de,s_of6
        call gfx_text
        ld b,0
        ld c,4
        call wm_cell
        ld a,(MEMTYPE)
        add a,a
        ld e,a
        ld d,0
        push hl
        ld hl,ram_names
        add hl,de
        ld e,(hl)
        inc hl
        ld d,(hl)
        pop hl
        jp gfx_text

; ---- data -----------------------------------------------------
; app descriptors: paint, tick, key, click
d_status:
        .dw paint_status,paint_status,0,0
d_cursor:
        .dw paint_cursor,paint_cursor,0,click_cursor
d_keys:
        .dw paint_keys,paint_keys,key_keys,0
d_clock:
        .dw paint_clock,paint_clock,0,0
d_calc:
        .dw paint_calc,0,key_calc,0
d_note:
        .dw paint_note,0,key_note,click_note
d_mem:
        .dw paint_mem,paint_mem,0,0
d_shell:
        .dw paint_shell,0,0,0

; app registry (RUN / APPS): name,0 then x,y,w,h,title,descriptor
app_table:
        .db "STATUS",0
e_status:
        .db 1,1,14,6
        .dw t_status,d_status
        .db "CURSOR",0
e_cursor:
        .db 17,1,12,5
        .dw t_cursor,d_cursor
        .db "KEYS",0
e_keys:
        .db 6,1,26,12
        .dw t_keys,d_keys
        .db "CLOCK",0
e_clock:
        .db 19,3,12,5
        .dw t_clock,d_clock
        .db "CALC",0
e_calc:
        .db 17,13,14,8
        .dw t_calc,d_calc
        .db "NOTE",0
e_note:
        .db 8,11,22,10
        .dw t_note,d_note
        .db "MEM",0
e_mem:
        .db 16,1,14,7
        .dw t_mem,d_mem
        .db 0
; the shell is opened at boot and is not in the registry
e_shell:
        .db 1,13,24,9
        .dw t_shell,d_shell

mt_ptr:
        .dw mt0,mt1,mt2,mt3,mt4,mt5,mt6,mt7,mt8,mt9
mt0:
        .db "0 ",0
mt1:
        .db ".,?!1",0
mt2:
        .db "ABC2",0
mt3:
        .db "DEF3",0
mt4:
        .db "GHI4",0
mt5:
        .db "JKL5",0
mt6:
        .db "MNO6",0
mt7:
        .db "PQRS7",0
mt8:
        .db "TUV8",0
mt9:
        .db "WXYZ9",0

; symbol layer: hold FIRE-R while tapping
mt_ptr2:
        .dw ms0,ms1,ms2,ms3,ms4,ms5,ms6,ms7,ms8,ms9
ms0:
        .db 27H,"-",0
ms1:
        .db "()[]",0
ms2:
        .db "+=<>",0
ms3:
        .db ":;",22H,"/",0
ms4:
        .db "$%",0
ms5:
        .db "&*",0
ms6:
        .db "#",5CH,0
ms7:
        .db "^",0
ms8:
        .db "_",0
ms9:
        .db "@",0

cmd_table:
        .db "HELP",0
        .dw cmd_help
        .db "CLS",0
        .dw cmd_cls
        .db "ECHO",0
        .dw cmd_echo
        .db "VER",0
        .dw cmd_ver
        .db "TASKS",0
        .dw cmd_tasks
        .db "PEEK",0
        .dw cmd_peek
        .db "POKE",0
        .dw cmd_poke
        .db "RUN",0
        .dw cmd_run
        .db "APPS",0
        .dw cmd_apps
        .db "SND",0
        .dw cmd_snd
        .db "STOP",0
        .dw cmd_stop
        .db "CLICK",0
        .dw cmd_click
        .db "BLANK",0
        .dw cmd_blank
        .db "SYM",0
        .dw cmd_sym
        .db "NET",0
        .dw cmd_net
        .db "NETTEST",0
        .dw cmd_nettest
        .db "SEND",0
        .dw cmd_send
        .db "RECV",0
        .dw cmd_recv
        .db 0

s_bar:
        .db " CVOS 0.13",0
t_status:
        .db "STATUS",0
t_cursor:
        .db "CURSOR",0
t_keys:
        .db "KEYS",0
t_shell:
        .db "SHELL",0
s_x:
        .db "X:",0
s_y:
        .db "Y:",0
s_raw:
        .db "KEY:",0
key_rows:
        .dw k_1,k_2,k_3,k_4,s_hold,sk_1,sk_2,sk_3,sk_4
k_1:
        .db "1 .,?!   2 ABC   3 DEF",0
k_2:
        .db "4 GHI    5 JKL   6 MNO",0
k_3:
        .db "7 PQRS   8 TUV   9 WXYZ",0
k_4:
        .db "* DEL    0 0/SPC # ENTER",0
s_hold:
        .db "FIRE-R OR SYM, THEN KEY:",0
sk_1:
        .db "1 ()[]   2 +=<>  3 :;",22H,"/",0
sk_2:
        .db "4 $%     5 &*     6 #",5CH,0
sk_3:
        .db "7 ^      8 _      9 @",0
sk_4:
        .db "0 ",27H,"-",0
s_prompt:
        .db "CV>",0
s_welcome:
        .db "CVOS 0.13 READY",0
s_unk:
        .db "UNKNOWN COMMAND",0
s_err:
        .db "BAD ADDRESS",0
s_ver:
        .db "CVOS 0.13 Z80 COOP",0
s_slots:
        .db "SLOTS ",0
key_names:
        .db "0123456789*#",0
t_clock:
        .db "CLOCK",0
s_clk:
        .db "CLK:",0
s_last:
        .db "  LAST:",0
s_upt:
        .db "UPTIME",0
h_3:
        .db "STOP CLICK BLANK SYM",0
h_4:
        .db "RUN APPS OR APP NAME",0
h_5:
        .db "NET NETTEST SEND RECV",0
t_calc:
        .db "CALC",0
s_num:
        .db "NUM ",0
s_acc:
        .db "ACC ",0
s_error:
        .db "ERROR",0
s_ok:
        .db "     ",0
c_h1:
        .db "* NEXT OP",0
c_h2:
        .db "# EQUALS/CLR",0
op_chars:
        .db 20H,2BH,2DH,58H,2FH
t_note:
        .db "NOTES",0
t_mem:
        .db "MEM",0
s_t:
        .db "T",0
s_of64:
        .db "/64",0
s_nmi:
        .db "NMI ",0
s_of32:
        .db "/64",0
s_win:
        .db "WIN ",0
s_of6:
        .db "/6",0
s_full:
        .db "NO FREE WINDOW",0
s_ram0:
        .db "RAM 1K STOCK",0
s_ram1:
        .db "RAM SGM 24K",0
s_ram2:
        .db "RAM ADAM 24K",0
ram_names:
        .dw s_ram0,s_ram1,s_ram2
s_clkon:
        .db "CLICK ON",0
s_clkoff:
        .db "CLICK OFF",0
s_blank:
        .db "BLANK: ",0
s_off:
        .db "OFF",0
s_min:
        .db " MIN",0
s_uartw:
        .db "UART",0
s_bbw:
        .db "BB",0
s_cpw:
        .db "CP",0
s_net:
        .db "NET ",0
s_m0:
        .db "NONE",0
s_m1:
        .db "UART",0
s_m2:
        .db "BITBANG",0
s_m3:
        .db "CTRL PORT",0
s_nouart:
        .db "NO UART FOUND",0
s_nolink:
        .db "NO LINK BOARD",0
s_lbok:
        .db "LOOPBACK OK",0
s_lbfail:
        .db "LOOPBACK FAILED",0
s_sent:
        .db "SENT",0
s_wait:
        .db "WAITING...",0
s_rxfail:
        .db "NO PACKET",0
h_1:
        .db "HELP CLS ECHO VER",0
h_2:
        .db "TASKS PEEK POKE SND",0

border_pat:
        .db 80H,80H,80H,80H,80H,80H,80H,80H     ; 1 left
        .db 01H,01H,01H,01H,01H,01H,01H,01H     ; 2 right
        .db 80H,80H,80H,80H,80H,80H,80H,0FFH    ; 3 bottom-left
        .db 01H,01H,01H,01H,01H,01H,01H,0FFH    ; 4 bottom-right
        .db 00H,00H,00H,00H,00H,00H,00H,0FFH    ; 5 bottom

; cursor: arrow sprite moved by joystick, 2 pixels per frame
;   B = X, C = Y
cursor_task:
        ld b,124
        ld c,92
cur_loop:
        ld a,(PAD)
        ld d,a
        bit 0,d             ; up
        jr z,cu_nup
        ld a,c
        sub 2
        jr c,cu_nup
        ld c,a
cu_nup:
        bit 2,d             ; down
        jr z,cu_ndn
        ld a,c
        cp 182
        jr nc,cu_ndn
        add a,2
        ld c,a
cu_ndn:
        bit 3,d             ; left
        jr z,cu_nlf
        ld a,b
        sub 2
        jr c,cu_nlf
        ld b,a
cu_nlf:
        bit 1,d             ; right
        jr z,cu_nrt
        ld a,b
        cp 246
        jr nc,cu_nrt
        add a,2
        ld b,a
cu_nrt:
        ld a,b
        ld (CURX),a
        ld a,c
        ld (CURY),a
        ld hl,1B00H         ; sprite 0 Y (value = line - 1)
        ld a,c
        dec a
        call gfx_put
        ld hl,1B01H         ; sprite 0 X
        ld a,b
        call gfx_put
        ld a,1
        call sleep
        jr cur_loop

; ------------------------------------------------------------
; 8x8 font, ASCII 20h-5Fh (512 bytes, one glyph per line)
; ------------------------------------------------------------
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

; Optional: pad the image out to a full 32 KB ROM (uncomment)
;       .org 0FFFFH
;       .db 0FFH

        .end
