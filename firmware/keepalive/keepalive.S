@ RAM-only RDA5981 test. Never touches flash. Load at 0x00100000 with the ROM loader.
@ Host sends 'T': flip GPIO24 and reply with its new level ('0' or '1').
@ Host sends 'P': reply 'P' without touching the pin.
.syntax unified
.cpu cortex-m4
.thumb
.global _start
_start:
    cpsid i
    ldr r4, =0x40001000         @ GPIO block
    ldr r5, =0x40012000         @ UART0, left at 921600 by the ROM
    movs r6, #1
    lsls r6, r6, #24            @ GPIO24 mask

    ldr r0, [r4, #0x08]         @ start low
    bics r0, r6
    str r0, [r4, #0x08]
    ldr r0, [r4, #0x60]         @ MODE3: clear PD_2 pull mode
    bic r0, r0, #3
    str r0, [r4, #0x60]
    ldr r0, [r4, #0x58]         @ MUX3: PD_2 function 0 = GPIO24
    bic r0, r0, #(7 << 6)
    str r0, [r4, #0x58]
    ldr r0, [r4, #0x10]         @ DIR: 0 = output for GPIO24
    bics r0, r6
    str r0, [r4, #0x10]

loop:
    ldr r0, [r5, #0x14]         @ LSR bit 0: byte received
    lsls r0, r0, #31
    beq loop
    ldr r0, [r5]
    uxtb r0, r0
    cmp r0, #'P'
    beq send
    cmp r0, #'T'
    bne loop
    ldr r1, [r4, #0x08]
    eors r1, r6
    str r1, [r4, #0x08]
    tst r1, r6
    ite ne
    movne r0, #'1'
    moveq r0, #'0'
send:
    ldr r1, [r5, #0x14]         @ LSR bit 5: transmitter ready
    lsls r1, r1, #26
    bpl send
    str r0, [r5]
    b loop
.ltorg
.balign 256
