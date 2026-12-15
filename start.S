/* =========================================================================
   GBA_OS - start.S (ponto de entrada bare-metal, AArch32 / ARM state)

   O que este código faz, na ordem:
     1. Mascara IRQ/FIQ (o OS ainda não instalou nenhum tratador de interrupção)
     2. Configura a pilha (SP) no topo do RAM
     3. Copia .data da ROM para o RAM
     4. Zera .bss
     5. Chama main()
     6. Se main() retornar, fica parado em loop (WFI)
   ========================================================================= */

    .syntax unified
    .arm

    .section .vectors, "ax", %progbits
    .global _start
    .type _start, %function

_start:
    cpsid   if                      @ desabilita IRQ e FIQ
    ldr     sp, =__stack_top__      @ pilha cheia-decrescente, alinhada em 8

    @ ---- copia .data (LMA na ROM -> VMA no RAM) -----------------------
    ldr     r0, =__data_load__
    ldr     r1, =__data_start__
    ldr     r2, =__data_end__
1:  cmp     r1, r2
    ldrlo   r3, [r0], #4
    strlo   r3, [r1], #4
    blo     1b

    @ ---- zera .bss ---------------------------------------------------
    ldr     r0, =__bss_start__
    ldr     r1, =__bss_end__
    mov     r2, #0
2:  cmp     r0, r1
    strlo   r2, [r0], #4
    blo     2b

    bl      main

    @ main() nunca deveria retornar
3:  wfi
    b       3b

    .pool
    .size _start, . - _start
