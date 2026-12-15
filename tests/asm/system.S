@ =========================================================================
@ GBA_OS - system.S
@ Testes de sistema que só fazem sentido no emulador (o QEMU não tem BIOS do GBA):
@ SWI via BIOS HLE, IRQ com o tratador do BIOS, HALT, troca de modo/bancos,
@ SWP, acessos desalinhados e POP {PC} em Thumb.
@ Resultados em EWRAM (0x02000000), conferidos por tests/test_system.c.
@ =========================================================================
    .syntax unified
    .arch armv4t
    .arm
    .global _start

    .macro REC reg
    str \reg, [r10], #4
    .endm

_start:
    ldr r0, =0x02001FE0
    ldr r1, [r0]
    ldr r2, =0x00C0FFEE
    cmp r1, r2
    beq apos_reset                      @ segunda passagem (depois do SoftReset)
    ldr r10, =0x02000000

@ ---- SWP / SWPB --------------------------------------------------------
    ldr r0, =0x02001000
    ldr r1, =0x11223344
    str r1, [r0]
    ldr r2, =0xAABBCCDD
    swp r3, r2, [r0]
    REC r3                              @ 1: 0x11223344
    ldr r4, [r0]
    REC r4                              @ 2: 0xAABBCCDD
    mov r2, #0x55
    swpb r3, r2, [r0]
    REC r3                              @ 3: 0xDD
    ldr r4, [r0]
    REC r4                              @ 4: 0xAABBCC55

@ ---- acessos desalinhados ----------------------------------------------
    ldr r1, =0x44332211
    str r1, [r0]
    ldr r2, [r0, #1]
    REC r2                              @ 5: 0x11443322
    ldr r2, [r0, #2]
    REC r2                              @ 6: 0x22114433
    ldr r2, [r0, #3]
    REC r2                              @ 7: 0x33221144
    ldrh r2, [r0, #1]
    REC r2                              @ 8: 0x11000022
    ldrsh r2, [r0, #1]
    REC r2                              @ 9: 0x00000022 (LDRSH desalinhado vira LDRSB)
    ldr r1, =0x0000F2F1
    str r1, [r0, #0x10]
    ldrsh r2, [r0, #0x11]
    REC r2                              @ 10: 0xFFFFFFF2
    ldr r1, =0xDEADBEEF
    str r1, [r0, #2]                    @ STR desalinhado grava na palavra alinhada
    ldr r2, [r0]
    REC r2                              @ 11: 0xDEADBEEF
    strh r1, [r0, #3]                   @ STRH desalinhado grava na meia-palavra alinhada (+2)
    ldr r2, [r0]
    REC r2                              @ 12: 0xBEEFBEEF

@ ---- PC lido com deslocamento por registrador vale +12 -------------------
    mov r3, #0
    adr r2, 1f
1:  .word 0xE1A0131F                  @ mov r1, pc, lsl r3  (escrito em hexadecimal: o assembler avisa sobre PC)
    sub r1, r1, r2
    REC r1                              @ 12

@ ---- LDR PC ------------------------------------------------------------
    ldr pc, =ldr_pc_alvo
    mov r1, #0xBA
    REC r1                              @ (pulado)
ldr_pc_alvo:
    mov r1, #0x77
    REC r1                              @ 14: 0x77

@ ---- modos do processador e registradores com banco ----------------------
    mov r8, #0x1200
    orr r8, r8, #0x34
    msr cpsr_c, #0xD2                   @ IRQ (I e F mascaradas)
    mov r1, sp
    msr cpsr_c, #0xD3                   @ SVC
    mov r2, sp
    msr cpsr_c, #0xD1                   @ FIQ
    mov r8, #0x88
    mov r6, r8
    msr cpsr_c, #0x1F                   @ System, IRQs liberadas
    mov r3, r8
    mrs r4, cpsr
    and r4, r4, #0x1F
    REC r1                              @ 15: 0x03007FA0 (SP do modo IRQ)
    REC r2                              @ 16: 0x03007FE0 (SP do modo SVC)
    REC r6                              @ 17: 0x88 (r8 do FIQ)
    REC r3                              @ 18: 0x1234 (r8 do System ficou intacto)
    REC r4                              @ 19: 0x1F

@ ---- SWI do BIOS (HLE) -------------------------------------------------
    mov r0, #100
    mov r1, #7
    swi 0x060000                        @ Div
    REC r0                              @ 20: 14
    REC r1                              @ 21: 2
    REC r3                              @ 22: 14
    ldr r0, =-100
    mov r1, #7
    swi 0x060000
    REC r0                              @ 23: 0xFFFFFFF2 (-14)
    REC r1                              @ 24: 0xFFFFFFFE (-2)
    REC r3                              @ 25: 14
    mov r0, #7
    mov r1, #100
    swi 0x070000                        @ DivArm (denominador em r0)
    REC r0                              @ 26: 14
    REC r1                              @ 27: 2
    ldr r0, =1000000
    swi 0x080000                        @ Sqrt
    REC r0                              @ 28: 1000
    mov r0, #99
    swi 0x080000
    REC r0                              @ 29: 9
    ldr r0, =0xFFFFFFFF
    swi 0x080000
    REC r0                              @ 30: 0xFFFF

    @ CpuSet: cópia de 4 palavras
    ldr r0, =0x02002000
    mov r1, #1
    mov r2, #2
    mov r3, #3
    mov r4, #4
    stmia r0, {r1-r4}
    ldr r1, =0x02002100
    ldr r2, =(4 | (1 << 26))
    swi 0x0B0000
    ldr r1, =0x02002100
    ldmia r1, {r5-r8}
    REC r5                              @ 31: 1
    REC r6                              @ 32: 2
    REC r7                              @ 33: 3
    REC r8                              @ 34: 4
    @ CpuSet: preenchimento de 3 meias-palavras
    ldr r0, =0x02002200
    ldr r1, =0xABCD
    strh r1, [r0]
    ldr r1, =0x02002300
    ldr r2, =(3 | (1 << 24))
    swi 0x0B0000
    ldr r1, =0x02002300
    ldr r5, [r1]
    ldr r6, [r1, #4]
    ldr r7, [r1, #8]
    REC r5                              @ 35: 0xABCDABCD
    REC r6                              @ 36: 0x0000ABCD
    REC r7                              @ 37: 0
    @ CpuFastSet: preenchimento (contagem 5 vira 8 palavras)
    ldr r0, =0x02002400
    ldr r1, =0xDEADBEEF
    str r1, [r0]
    ldr r1, =0x02002500
    ldr r2, =(5 | (1 << 24))
    swi 0x0C0000
    ldr r1, =0x02002500
    ldr r5, [r1, #28]
    ldr r6, [r1, #32]
    REC r5                              @ 38: 0xDEADBEEF
    REC r6                              @ 39: 0

    @ LZ77 para WRAM (0x11) e VRAM (0x12), mais o caso de cópia sobreposta (disp = 1)
    ldr r0, =lz_abcd
    ldr r1, =0x02003000
    swi 0x110000
    ldr r1, =0x02003000
    ldmia r1, {r5-r7}
    REC r5                              @ 40: 0x44434241
    REC r6                              @ 41: 0x44434241
    REC r7                              @ 42: 0x44434241
    ldr r0, =lz_abcd
    ldr r1, =0x06000000
    swi 0x120000
    ldr r1, =0x06000000
    ldmia r1, {r5-r7}
    REC r5                              @ 43: 0x44434241
    REC r6                              @ 44: 0x44434241
    REC r7                              @ 45: 0x44434241
    ldr r0, =lz_aaaa
    ldr r1, =0x02003100
    swi 0x110000
    ldr r1, =0x02003100
    ldmia r1, {r5, r6}
    REC r5                              @ 46: 0x41414141
    REC r6                              @ 47: 0x41414141

    @ RLE para WRAM (0x14) e VRAM (0x15)
    ldr r0, =rle_xyz
    ldr r1, =0x02003200
    swi 0x140000
    ldr r1, =0x02003200
    ldmia r1, {r5, r6}
    REC r5                              @ 50: 0x58585858
    REC r6                              @ 0x575A5958
    ldr r0, =rle_xyz
    ldr r1, =0x06000200
    swi 0x150000
    ldr r1, =0x06000200
    ldmia r1, {r5, r6}
    REC r5                              @ 52: 0x58585858
    REC r6                              @ 0x575A5958

    @ RegisterRamReset: limpa IWRAM (bit 1) e paleta (bit 2)
    ldr r0, =0x03000000
    ldr r1, =0x1234
    strh r1, [r0]
    ldr r0, =0x05000000
    ldr r1, =0x4321
    strh r1, [r0]
    mov r0, #6
    swi 0x010000
    ldr r0, =0x03000000
    ldrh r5, [r0]
    ldr r0, =0x05000000
    ldrh r6, [r0]
    REC r5                              @ 54: 0
    REC r6                              @ 55: 0

@ ---- IRQ: tratador do jogo em 0x03007FFC + VBlankIntrWait ----------------
    ldr r0, =irq_handler
    ldr r1, =0x03007FFC
    str r0, [r1]
    ldr r6, =0x02001F00
    mov r5, #0
    str r5, [r6]
    ldr r0, =0x04000004
    mov r1, #8
    strh r1, [r0]                       @ DISPSTAT: IRQ de V-Blank
    ldr r0, =0x04000200
    mov r1, #1
    strh r1, [r0]                       @ IE: V-Blank
    ldr r0, =0x04000208
    mov r1, #1
    strh r1, [r0]                       @ IME
    ldr r2, =0x2222
    ldr r3, =0x3333
    ldr r12, =0xCCCC
    mov r7, #3
1:  mov r0, #1
    mov r1, #1
    swi 0x050000                        @ VBlankIntrWait
    subs r7, r7, #1
    bne 1b
    ldr r8, [r6]
    REC r8                              @ 56: 3 (um IRQ por V-Blank)
    REC r2                              @ 57: 0x2222 (r2 preservado pelo tratador do BIOS)
    REC r3                              @ 58: 0x3333
    REC r12                             @ 59: 0xCCCC
    mrs r4, cpsr
    and r4, r4, #0x9F
    REC r4                              @ 60: 0x1F (voltou a System com IRQs liberadas)

@ ---- IRQ de timer acordando o HALT -----------------------------------
    ldr r0, =0x04000004
    mov r1, #0
    strh r1, [r0]                       @ desliga o IRQ de V-Blank
    ldr r0, =0x04000200
    mov r1, #8
    strh r1, [r0]                       @ IE: Timer 0
    mov r5, #0
    str r5, [r6]
    ldr r0, =0x04000100
    ldr r1, =0x00C0FF00                 @ recarga 0xFF00, habilitado, com IRQ
    str r1, [r0]
    swi 0x020000                        @ Halt
    ldr r8, [r6]
    REC r8                              @ 61: 1
    ldr r0, =0x04000102
    mov r1, #0
    strh r1, [r0]                       @ para o timer
    ldr r0, =0x04000208
    strh r1, [r0]                       @ IME = 0

@ ---- Thumb: SWI e POP {PC} -------------------------------------------
    adr lr, 2f
    ldr r0, =thumb_sistema
    orr r0, r0, #1
    bx r0
2:  REC r0                              @ 14
    REC r1                              @ 2
    REC r2                              @ 0x42

@ ---- IRQ no meio de um laço Thumb: registradores e estado Thumb preservados ----
    ldr r0, =0x04000200
    mov r1, #8
    strh r1, [r0]                       @ IE: Timer 0
    mov r5, #0
    str r5, [r6]                        @ zera o contador de IRQs
    ldr r0, =0x04000208
    mov r1, #1
    strh r1, [r0]                       @ IME
    ldr r0, =0x04000100
    ldr r1, =0x00C0FC00                 @ estouro a cada 1024 ciclos, com IRQ
    str r1, [r0]
    adr lr, 4f
    ldr r0, =thumb_irq
    orr r0, r0, #1
    bx r0
4:  REC r3                              @ 600 (o laço terminou, nenhuma iteração perdida)
    REC r4                              @ 0x55
    REC r5                              @ 0x66 (r5 preservado)
    ldr r8, [r6]
    cmp r8, #2
    movge r9, #1
    movlt r9, #0
    REC r9                              @ 1 (ao menos 2 IRQs ocorreram dentro do laço)
    ldr r0, =0x04000102
    mov r1, #0
    strh r1, [r0]                       @ para o timer
    ldr r0, =0x04000208
    strh r1, [r0]                       @ IME = 0

@ ---- SoftReset ---------------------------------------------------------
    ldr r0, =0x02001FE4
    str r10, [r0]                       @ guarda o ponteiro de resultados (SoftReset zera os registradores)
    ldr r0, =0x03007E10
    ldr r1, =0x5A5A5A5A
    str r1, [r0]                        @ dentro da área que o SoftReset limpa
    ldr r0, =0x03000010
    ldr r1, =0x00001234
    str r1, [r0]                        @ fora dela
    ldr r0, =0x02001FE0
    ldr r1, =0x00C0FFEE
    str r1, [r0]                        @ marca a segunda passagem
    swi 0x000000                        @ SoftReset: reinicia em 0x08000000

apos_reset:
    ldr r0, =0x02001FE4
    ldr r10, [r0]
    mrs r1, cpsr
    and r1, r1, #0x9F
    REC r1                              @ 0x1F (System, IRQs liberadas)
    REC sp                              @ 0x03007F00
    ldr r0, =0x03007E10
    ldr r1, [r0]
    REC r1                              @ 0 (área limpa)
    ldr r0, =0x03007FFC
    ldr r1, [r0]
    REC r1                              @ 0 (ponteiro do tratador limpo)
    ldr r0, =0x03000010
    ldr r1, [r0]
    REC r1                              @ 0x1234 (fora da área, preservado)
    ldr r0, =0x02001FF0
    ldr r1, =0x0000600D
    str r1, [r0]                        @ fim dos testes

done:
    b done

    .ltorg

irq_handler:
    ldr r0, =0x04000202
    ldrh r1, [r0]                       @ flags pendentes
    strh r1, [r0]                       @ reconhece
    ldr r0, =0x03007FF8
    ldrh r2, [r0]
    orr r2, r2, r1
    strh r2, [r0]                       @ espelho lido por IntrWait
    ldr r0, =0x02001F00
    ldr r2, [r0]
    add r2, r2, #1
    str r2, [r0]
    bx lr
    .ltorg

    .align 2
lz_abcd:                                @ "ABCDABCDABCD"
    .byte 0x10, 0x0C, 0x00, 0x00, 0x08
    .byte 'A', 'B', 'C', 'D', 0x50, 0x03
    .align 2
lz_aaaa:                                @ "AAAAAAAA" (cópia sobreposta, deslocamento 1)
    .byte 0x10, 0x08, 0x00, 0x00, 0x40
    .byte 'A', 0x40, 0x00
    .align 2
rle_xyz:                                @ "XXXXXYZW"
    .byte 0x30, 0x08, 0x00, 0x00
    .byte 0x82, 'X', 0x02, 'Y', 'Z', 'W'
    .align 2

    .thumb
    .thumb_func
thumb_sistema:
    mov r8, lr
    movs r0, #100
    movs r1, #7
    swi 6                               @ Div em Thumb
    @ POP {PC} em ARMv4T ignora o bit 0 e permanece em Thumb (em ARMv5 trocaria para ARM)
    adr r2, 3f
    push {r2}
    pop {pc}
    movs r2, #0xEE                      @ (pulado)
    bx r8
    .align 2
3:  movs r2, #0x42
    bx r8

    .thumb
    .thumb_func
thumb_irq:
    mov r8, lr
    movs r3, #0
    movs r4, #0x55
    movs r5, #0x66
    ldr r2, =600
5:  adds r3, #1
    cmp r3, r2
    bne 5b
    bx r8
    .ltorg
