@ =========================================================================
@ GBA_OS - cpu_diff.S
@ Programa de teste da CPU (ARMv4T: ARM + Thumb). Roda no emulador E no QEMU;
@ ambos despejam a mesma tabela de resultados e `make test` compara as duas.
@ Convenção: r10 = ponteiro de resultados (não usar r10/r11 nos testes).
@ Símbolos vindos da linha de comando do montador:
@   RES_BASE  endereço da tabela de resultados
@   QEMU      definido só no build de referência (despeja os resultados pela UART)
@ =========================================================================
    .syntax unified
    .arch armv4t
    .arm
    .global _start

    .macro REC reg
    str \reg, [r10], #4
    .endm

    .macro RECF
    mrs r11, cpsr
    and r11, r11, #0xF0000000
    str r11, [r10], #4
    .endm

    @ carrega constante de 32 bits sem usar literal pool (o alcance do pool ARM é de só 4 KB)
    .macro LDC reg, val
    mov \reg, #((\val) & 0x000000FF)
    orr \reg, \reg, #((\val) & 0x0000FF00)
    orr \reg, \reg, #((\val) & 0x00FF0000)
    orr \reg, \reg, #((\val) & 0xFF000000)
    .endm

    .macro SETF f
    msr cpsr_f, #(\f << 28)
    .endm

_start:
    LDC r10, RES_BASE
    LDC sp, (RES_BASE + 0x30000)

@ ------------------------------------------------------------------------
@ 1. Processamento de dados (ARM): todas as operações x valores x carry
@ ------------------------------------------------------------------------
    .irp A, 0x00000000, 0x00000001, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF
    .irp B, 0x00000000, 0x00000001, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF
    .irp F, 0, 2
    LDC r0, \A
    LDC r1, \B
    .irp OP, ands, eors, subs, rsbs, adds, adcs, sbcs, rscs, orrs, bics
    SETF \F
    \OP r2, r0, r1
    REC r2
    RECF
    .endr
    .irp OP, movs, mvns
    SETF \F
    \OP r2, r1
    REC r2
    RECF
    .endr
    .irp OP, tst, teq, cmp, cmn
    SETF \F
    \OP r0, r1
    RECF
    .endr
    .endr
    .endr
    .endr

@ operando 2 deslocado por imediato (inclui os casos especiais #32 e RRX)
    .irp A, 0x00000000, 0x00000001, 0x80000001, 0xFFFFFFFF, 0x12345678
    LDC r1, \A
    .irp F, 0, 2
    .irp SH, "lsl #1", "lsl #31", "lsr #1", "lsr #32", "lsr #31", "asr #1", "asr #32", "asr #31", "ror #1", "ror #31", "ror #8"
    SETF \F
    movs r2, r1, \SH
    REC r2
    RECF
    SETF \F
    adds r2, r1, r1, \SH
    REC r2
    RECF
    .endr
    SETF \F
    rrxs r2, r1
    REC r2
    RECF
    SETF \F
    lsls r2, r1, #0
    REC r2
    RECF
    .endr
    .endr

@ operando 2 deslocado por registrador (quantidade em r3: 0, 1, 31, 32, 33, 255)
    .irp A, 0x00000000, 0x80000001, 0xFFFFFFFF, 0x12345678
    LDC r1, \A
    .irp Q, 0, 1, 31, 32, 33, 64, 255
    LDC r3, \Q
    .irp F, 0, 2
    .irp T, lsl, lsr, asr, ror
    SETF \F
    movs r2, r1, \T r3
    REC r2
    RECF
    .endr
    .endr
    .endr
    .endr

@ imediatos rotacionados
    .irp F, 0, 2
    SETF \F
    movs r2, #0xFF000000
    REC r2
    RECF
    SETF \F
    movs r2, #0x000000FF
    REC r2
    RECF
    SETF \F
    mvns r2, #0xC0000003
    REC r2
    RECF
    LDC r0, 0x7FFFFFFF
    SETF \F
    adds r2, r0, #0x80000000
    REC r2
    RECF
    .endr

@ leitura do PC como operando (+8 normal, +12 com deslocamento por registrador)
    adr r2, 1f
1:  mov r1, pc
    sub r1, r1, r2
    REC r1

@ ------------------------------------------------------------------------
@ 2. Multiplicações
@ ------------------------------------------------------------------------
    .irp A, 0x00000000, 0x00000003, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF, 0x12345678
    .irp B, 0x00000001, 0x00000007, 0xFFFFFFFD, 0x80000000, 0x87654321
    LDC r0, \A
    LDC r1, \B
    LDC r3, 0x1234ABCD
    SETF 0
    mul r2, r0, r1
    REC r2
    SETF 0
    muls r2, r0, r1
    REC r2
    RECF
    mla r2, r0, r1, r3
    REC r2
    SETF 0
    mlas r2, r0, r1, r3
    REC r2
    RECF
    umull r2, r4, r0, r1
    REC r2
    REC r4
    smull r2, r4, r0, r1
    REC r2
    REC r4
    SETF 0
    umulls r2, r4, r0, r1
    REC r2
    REC r4
    RECF
    SETF 0
    smulls r2, r4, r0, r1
    REC r2
    REC r4
    RECF
    LDC r2, 0xFFFFFFF0
    LDC r4, 0x00000002
    umlal r2, r4, r0, r1
    REC r2
    REC r4
    LDC r2, 0xFFFFFFF0
    LDC r4, 0x80000002
    smlal r2, r4, r0, r1
    REC r2
    REC r4
    .endr
    .endr

@ ------------------------------------------------------------------------
@ 3. Load/Store (ARM)
@ ------------------------------------------------------------------------
    LDC r9, (RES_BASE + 0x20000)
    LDC r0, 0x01234567
    LDC r1, 0x89ABCDEF
    LDC r2, 0xFEDCBA98
    LDC r3, 0x76543210
    stmia r9, {r0-r3}               @ área de trabalho: 4 palavras conhecidas
    LDC r1, 0x89ABCDEF

    mov r0, r9
    str r1, [r0]
    str r1, [r0, #4]
    strb r1, [r0, #9]
    strh r1, [r0, #14]
    ldr r2, [r0]
    ldrb r3, [r0, #9]
    ldrh r4, [r0, #14]
    ldrsb r5, [r0, #9]
    ldrsh r6, [r0, #14]
    REC r2
    REC r3
    REC r4
    REC r5
    REC r6
    ldmia r0, {r2-r5}
    REC r2
    REC r3
    REC r4
    REC r5

    @ pré/pós-indexado, writeback e offsets negativos
    mov r0, r9
    ldr r2, [r0, #4]!
    REC r2
    sub r6, r0, r9
    REC r6
    ldr r2, [r0], #4
    REC r2
    sub r6, r0, r9
    REC r6
    ldr r2, [r0, #-4]
    REC r2
    ldr r2, [r0, #-8]!
    REC r2
    sub r6, r0, r9
    REC r6
    mov r0, r9
    mov r5, #2
    ldr r2, [r0, r5, lsl #1]
    REC r2
    ldr r2, [r0, r5, lsl #2]!
    REC r2
    sub r6, r0, r9
    REC r6
    ldr r2, [r0], -r5, lsl #1
    REC r2
    sub r6, r0, r9
    REC r6
    mov r0, r9
    mov r5, #8
    ldr r2, [r0, -r5, lsr #1]
    REC r2
    ldrb r2, [r0], r5
    REC r2
    sub r6, r0, r9
    REC r6

    @ escritas com writeback
    mov r0, r9
    LDC r1, 0xA1B2C3D4
    str r1, [r0, #16]!
    str r1, [r0], #4
    strb r1, [r0, #2]!
    strh r1, [r0, #2]!
    sub r6, r0, r9
    REC r6
    ldr r2, [r9, #16]
    ldr r3, [r9, #20]
    ldr r4, [r9, #24]
    REC r2
    REC r3
    REC r4

    @ halfword/signed com imediato e com registrador, pré/pós
    mov r0, r9
    LDC r1, 0x8081F2F3
    str r1, [r0, #32]
    mov r5, #2
    ldrh r2, [r0, #32]
    ldrh r3, [r0, #34]
    ldrsh r4, [r0, #34]
    ldrsb r6, [r0, #33]
    REC r2
    REC r3
    REC r4
    REC r6
    ldrh r2, [r0, #32]!
    ldrh r3, [r0, r5]
    ldrsh r4, [r0], r5
    ldrsb r6, [r0, -r5]!
    REC r2
    REC r3
    REC r4
    REC r6
    sub r7, r0, r9
    REC r7

    @ LDM/STM nos quatro modos, com e sem writeback
    .irp M, ia, ib, da, db
    add r0, r9, #0x100
    LDC r1, 0x11111111
    LDC r2, 0x22222222
    LDC r3, 0x33333333
    LDC r4, 0x44444444
    stm\M r0!, {r1-r4}
    sub r6, r0, r9
    REC r6
    ldr r1, [r9, #0xF0]
    ldr r2, [r9, #0xF4]
    ldr r3, [r9, #0xF8]
    ldr r4, [r9, #0xFC]
    ldr r5, [r9, #0x100]
    ldr r6, [r9, #0x104]
    ldr r7, [r9, #0x108]
    ldr r8, [r9, #0x10C]
    REC r1
    REC r2
    REC r3
    REC r4
    REC r5
    REC r6
    REC r7
    REC r8
    add r0, r9, #0x100
    mov r1, #0
    mov r2, #0
    mov r3, #0
    mov r4, #0
    ldm\M r0, {r1-r4}
    REC r1
    REC r2
    REC r3
    REC r4
    ldm\M r0!, {r5-r7}
    sub r0, r0, r9
    REC r0
    REC r5
    REC r6
    REC r7
    .endr

    @ PUSH/POP no estilo pilha cheia decrescente
    mov r0, sp
    mov r1, #0x11
    mov r2, #0x22
    stmfd sp!, {r1, r2, lr}
    sub r3, r0, sp
    REC r3
    mov r1, #0
    mov r2, #0
    ldmfd sp!, {r1, r2, lr}
    REC r1
    REC r2
    sub r3, r0, sp
    REC r3

@ ------------------------------------------------------------------------
@ 4. Condições, desvios e interworking
@ ------------------------------------------------------------------------
    .irp F, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
    mov r2, #0
    SETF \F
    orreq r2, r2, #0x0001
    orrne r2, r2, #0x0002
    orrcs r2, r2, #0x0004
    orrcc r2, r2, #0x0008
    orrmi r2, r2, #0x0010
    orrpl r2, r2, #0x0020
    orrvs r2, r2, #0x0040
    orrvc r2, r2, #0x0080
    orrhi r2, r2, #0x0100
    orrls r2, r2, #0x0200
    orrge r2, r2, #0x0400
    orrlt r2, r2, #0x0800
    orrgt r2, r2, #0x1000
    orrle r2, r2, #0x2000
    REC r2
    .endr

    @ soma 1..10 com laço, BL para frente e para trás
    mov r0, #0
    mov r1, #10
3:  add r0, r0, r1
    subs r1, r1, #1
    bne 3b
    REC r0
    bl arm_sub_mais7
    REC r0
    b 4f
arm_sub_mais7:
    add r0, r0, #7
    bx lr
4:

    @ ARM -> Thumb -> ARM
    adr lr, 5f
    ldr r0, =thumb_interwork
    orr r0, r0, #1
    bx r0
    .ltorg
5:  REC r1
    REC r2

@ ------------------------------------------------------------------------
@ 5. Thumb: cada instrução num mini-procedimento chamado do ARM
@    Entradas r0/r1 (e r2/r3), saída r0..r7 + flags
@ ------------------------------------------------------------------------
    .macro CALLT fn, a, b, f
    LDC r0, \a
    LDC r1, \b
    LDC r2, (RES_BASE + 0x20000)
    mov r3, #4
    mov r4, #0
    mov r5, #0
    mov r6, #0
    mov r7, #0
    SETF \f
    bl \fn
    LDC r11, (RES_BASE + 0x20000)
    sub r2, r2, r11                 @ ponteiro -> deslocamento (igual nas duas plataformas)
    stmia r10!, {r0-r7}
    RECF
    .endm

    .macro CALLT_ALL fn
    .irp A, 0x00000000, 0x00000001, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF, 0x12345678
    .irp B, 0x00000000, 0x00000001, 0x0000001F, 0x00000020, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF
    .irp F, 0, 2
    CALLT \fn, \A, \B, \F
    .endr
    .endr
    .endr
    .endm

    @ Formato 1 e 2
    .irp FN, t_lsl0, t_lsl1, t_lsl31, t_lsr0, t_lsr1, t_lsr31, t_asr0, t_asr1, t_asr31
    CALLT_ALL \FN
    .endr
    .irp FN, t_add_rr, t_sub_rr, t_add_i3, t_sub_i3
    CALLT_ALL \FN
    .endr
    @ Formato 3
    .irp FN, t_mov_i8, t_cmp_i8, t_add_i8, t_sub_i8
    CALLT_ALL \FN
    .endr
    @ Formato 4: as 16 operações de ULA
    .irp FN, t_and, t_eor, t_lsl, t_lsr, t_asr, t_adc, t_sbc, t_ror, t_tst, t_neg, t_cmp, t_cmn, t_orr, t_mul, t_bic, t_mvn
    CALLT_ALL \FN
    .endr
    @ Formato 5 (registradores altos)
    .irp FN, t_hi_add, t_hi_cmp, t_hi_mov
    CALLT_ALL \FN
    .endr

    @ Formatos 6 a 15 (não dependem de pares de valores)
    .irp FN, t_pcrel_a, t_pcrel_b, t_ldst_reg, t_ldst_h_reg, t_ldst_imm, t_ldst_h_imm, t_ldst_sp, t_addr_pc, t_addr_sp, t_add_sp, t_push_pop, t_ldm_stm
    CALLT \FN, 0x11223344, 0xFFEEDDCC, 0
    .endr

    @ Formato 16: todas as condições x todos os flags
    .irp C, eq, ne, cs, cc, mi, pl, vs, vc, hi, ls, ge, lt, gt, le
    .irp F, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
    LDC r0, 0xDEAD
    SETF \F
    bl t_b\C
    REC r0
    .endr
    .endr

    @ Formatos 18 e 19 (B e BL longo) e interworking Thumb -> ARM
    CALLT t_loop, 0, 0, 0
    CALLT t_bl_chain, 5, 0, 0
    CALLT t_bx_arm, 0, 0, 0

@ ------------------------------------------------------------------------
@ Fim: despeja (QEMU) ou fica parado (emulador)
@ ------------------------------------------------------------------------
.ifdef QEMU
    ldr r0, =RES_BASE
6:  cmp r0, r10
    bhs 8f
    ldr r1, [r0], #4
    ldr r4, =0x09000000             @ UART PL011 do QEMU virt
    mov r2, #28
7:  mov r3, r1, lsr r2
    and r3, r3, #15
    cmp r3, #10
    addlo r3, r3, #'0'
    addhs r3, r3, #('a' - 10)
    strb r3, [r4]
    subs r2, r2, #4
    bge 7b
    mov r3, #10
    strb r3, [r4]
    b 6b
8:  mov r0, #0x18                   @ semihosting SYS_EXIT
    ldr r1, =0x20026
    svc 0x123456
.endif
9:  b 9b

    .ltorg

@ =========================================================================
@ Procedimentos Thumb
@ =========================================================================
    .thumb
    .thumb_func
thumb_interwork:
    movs r1, #42
    movs r2, #7
    bx lr

    .macro TF name, body:vararg
    .thumb_func
\name:
    \body
    bx lr
    .endm

    @ Formato 1: r0 = r1 <shift> #n
    TF t_lsl0,  lsls r0, r1, #0
    TF t_lsl1,  lsls r0, r1, #1
    TF t_lsl31, lsls r0, r1, #31
    TF t_lsr0,  lsrs r0, r1, #32
    TF t_lsr1,  lsrs r0, r1, #1
    TF t_lsr31, lsrs r0, r1, #31
    TF t_asr0,  asrs r0, r1, #32
    TF t_asr1,  asrs r0, r1, #1
    TF t_asr31, asrs r0, r1, #31

    @ Formato 2
    TF t_add_rr, adds r0, r0, r1
    TF t_sub_rr, subs r0, r0, r1
    TF t_add_i3, adds r0, r1, #5
    TF t_sub_i3, subs r0, r1, #3

    @ Formato 3
    TF t_mov_i8, movs r0, #200
    TF t_cmp_i8, cmp r0, #100
    TF t_add_i8, adds r0, #255
    TF t_sub_i8, subs r0, #1

    @ Formato 4
    TF t_and, ands r0, r1
    TF t_eor, eors r0, r1
    TF t_lsl, lsls r0, r1
    TF t_lsr, lsrs r0, r1
    TF t_asr, asrs r0, r1
    TF t_adc, adcs r0, r1
    TF t_sbc, sbcs r0, r1
    TF t_ror, rors r0, r1
    TF t_tst, tst r0, r1
    TF t_neg, negs r0, r1
    TF t_cmp, cmp r0, r1
    TF t_cmn, cmn r0, r1
    TF t_orr, orrs r0, r1
    TF t_mul, muls r0, r1, r0
    TF t_bic, bics r0, r1
    TF t_mvn, mvns r0, r1

    @ Formato 5
    .thumb_func
t_hi_add:
    mov r8, r1
    add r0, r8
    mov r9, r0
    add r9, r8
    mov r1, r9
    bx lr
    .thumb_func
t_hi_cmp:
    mov r8, r1
    cmp r0, r8
    bx lr
    .thumb_func
t_hi_mov:
    mov r9, r0
    mov r1, r9
    mov r8, r1
    mov r0, r8
    bx lr

    @ Formato 6: LDR rd, [pc, #imm] em endereço múltiplo de 4 e em endereço +2
    .align 2
    .thumb_func
t_pcrel_a:
    ldr r0, t_lit_a
    bx lr
    .align 2
t_lit_a:
    .word 0xCAFEBABE
    .thumb_func
t_pcrel_b:
    nop
    ldr r0, t_lit_b
    bx lr
    .align 2
t_lit_b:
    .word 0x0BADF00D

    @ Formatos 7 e 8: r2 = base, r3 = offset (4)
    .thumb_func
t_ldst_reg:
    str r1, [r2, r3]
    movs r4, #8
    strb r1, [r2, r4]
    ldr r0, [r2, r3]
    ldrb r5, [r2, r4]
    movs r6, #12
    str r0, [r2, r6]
    ldr r7, [r2, r6]
    bx lr
    .thumb_func
t_ldst_h_reg:
    movs r4, #16
    strh r1, [r2, r4]
    ldrh r0, [r2, r4]
    ldrsh r5, [r2, r4]
    ldrsb r6, [r2, r4]
    movs r4, #17
    ldrsb r7, [r2, r4]
    bx lr

    @ Formatos 9, 10 e 11
    .thumb_func
t_ldst_imm:
    str r1, [r2, #20]
    ldr r0, [r2, #20]
    strb r1, [r2, #25]
    ldrb r5, [r2, #25]
    ldrb r6, [r2, #21]
    ldr r7, [r2, #20]
    bx lr
    .thumb_func
t_ldst_h_imm:
    strh r1, [r2, #30]
    ldrh r0, [r2, #30]
    ldrh r5, [r2, #28]
    bx lr
    .thumb_func
t_ldst_sp:
    mov r4, sp
    mov sp, r2
    str r1, [sp, #8]
    ldr r0, [sp, #8]
    ldr r5, [sp, #4]
    mov sp, r4
    movs r4, #0
    bx lr

    @ Formato 12: add rd, pc/sp, #imm  (o resultado de PC é registrado relativo ao endereço da função)
    .align 2
    .thumb_func
t_addr_pc:
    add r0, pc, #8
    add r5, pc, #0
    subs r0, r0, r5
    movs r5, #0
    bx lr
    .thumb_func
t_addr_sp:
    mov r4, sp
    mov sp, r2
    add r0, sp, #12
    subs r0, r0, r2
    mov sp, r4
    movs r4, #0
    bx lr

    @ Formato 13
    .thumb_func
t_add_sp:
    mov r4, sp
    mov r5, sp
    add sp, #16
    mov r0, sp
    subs r0, r0, r5
    sub sp, #24
    mov r1, sp
    subs r1, r1, r5
    mov sp, r4
    movs r4, #0
    movs r5, #0
    bx lr

    @ Formato 14 (sem POP {PC}: o comportamento de interworking difere entre ARMv4T e ARMv5+)
    .thumb_func
t_push_pop:
    mov r4, sp
    movs r5, #0x55
    movs r6, #0x66
    mov r7, lr
    push {r5, r6, r7}
    mov r0, sp
    subs r0, r4, r0
    movs r5, #0
    movs r6, #0
    pop {r5, r6, r7}
    mov lr, r7
    mov r1, sp
    subs r1, r4, r1
    movs r4, #0
    movs r7, #0
    bx lr

    @ Formato 15
    .thumb_func
t_ldm_stm:
    movs r4, #0x11
    movs r5, #0x22
    movs r6, #0x33
    movs r7, r2
    stmia r2!, {r4, r5, r6}
    subs r0, r2, r7
    movs r2, r7
    movs r4, #0
    movs r5, #0
    movs r6, #0
    ldmia r2!, {r4, r5, r6}
    subs r1, r2, r7
    movs r7, #0
    bx lr

    @ Formato 16: um procedimento por condição (r0 = 1 se o desvio foi tomado)
    .irp C, eq, ne, cs, cc, mi, pl, vs, vc, hi, ls, ge, lt, gt, le
    .thumb_func
t_b\C:
    b\C 1f
    movs r0, #0
    bx lr
1:  movs r0, #1
    bx lr
    .endr

    @ Formato 18: B incondicional (frente e trás)
    .thumb_func
t_loop:
    movs r0, #0
    movs r1, #10
    b 2f
1:  adds r0, r0, r1
    subs r1, r1, #1
2:  cmp r1, #0
    bne 1b
    bx lr

    @ Formato 19: BL longo para frente e para trás, encadeado
    .thumb_func
t_bl_chain:
    mov r8, lr
    bl t_inc7
    bl t_inc7
    movs r1, r0
    bx r8
    .thumb_func
t_inc7:
    adds r0, r0, #7
    bx lr

    @ Thumb -> ARM via BX
    .thumb_func
t_bx_arm:
    mov r8, lr
    adr r5, t_arm_part
    bx r5
    .align 2
    .arm
t_arm_part:
    mov r0, #0x99
    mov r1, #0xAA
    mov r5, #0
    bx r8
