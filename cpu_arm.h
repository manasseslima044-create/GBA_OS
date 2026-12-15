/* =========================================================================
   GBA_OS - Módulo: cpu_arm.h (Estado da CPU ARM7TDMI emulada)
   ========================================================================= */

#ifndef CPU_ARM_H
#define CPU_ARM_H

#include <stdint.h>

/* Bits do CPSR */
#define CPSR_N   0x80000000u
#define CPSR_Z   0x40000000u
#define CPSR_C   0x20000000u
#define CPSR_V   0x10000000u
#define CPSR_I   0x00000080u   /* IRQs mascaradas */
#define CPSR_F   0x00000040u   /* FIQs mascaradas */
#define CPSR_T   0x00000020u   /* 1 = estado Thumb */

/* Modos do processador */
#define MODO_USR 0x10u
#define MODO_FIQ 0x11u
#define MODO_IRQ 0x12u
#define MODO_SVC 0x13u
#define MODO_ABT 0x17u
#define MODO_UND 0x1Bu
#define MODO_SYS 0x1Fu

/* Estado da CPU.
   Convenção do PC: registradores[15] guarda o endereço da instrução que está
   sendo (ou será) executada, SEM o avanço de pipeline. Quando uma instrução lê
   o PC como operando, os interpretadores somam +8 (ARM) ou +4 (Thumb). */
typedef struct {
    uint32_t registradores[16];
    uint32_t cpsr;
    uint32_t spsr;                  /* SPSR do modo atual */

    /* Registradores com banco: índice 0 = usr/sys, 1 = fiq, 2 = irq, 3 = svc, 4 = abt, 5 = und */
    uint32_t banco_sp[6];
    uint32_t banco_lr[6];
    uint32_t banco_spsr[6];
    uint32_t banco_fiq_r8_12[5];    /* r8-r12 do modo FIQ enquanto fora dele */
    uint32_t banco_usr_r8_12[5];    /* r8-r12 comuns enquanto em FIQ */

    uint8_t halted;                 /* 1 = dormindo até uma interrupção (HALT) */
    uint8_t intr_wait_ativo;        /* 1 = SWI IntrWait/VBlankIntrWait em andamento */
} GBA_CPU_t;

/* Torna a variável global 'cpu' visível para os outros módulos */
extern GBA_CPU_t cpu;

/* ---- API pública ---- */

/* Estado pós-BIOS: modo System, PC = 0x08000000, pilhas padrão do GBA */
void cpu_arm_reset(void);

/* Executa UMA instrução ARM de 32 bits (o PC já deve apontar para ela) */
void cpu_arm_executar_instrucao(uint32_t instrucao);

/* Executa um passo completo: acorda do HALT, atende IRQ, busca e executa uma
   instrução (ARM ou Thumb, conforme o bit T). Retorna os ciclos consumidos. */
uint32_t cpu_executar_passo(void);

/* Coloca a CPU em HALT até que uma interrupção habilitada seja sinalizada */
void cpu_parar(void);

/* ---- Interno: usado também por cpu_thumb.c ---- */

void cpu_trocar_modo(uint32_t novo_modo);
void cpu_definir_cpsr(uint32_t valor);      /* escreve o CPSR inteiro, trocando de banco se preciso */
uint32_t cpu_obter_spsr(void);              /* SPSR do modo atual (CPSR em usr/sys) */
void cpu_restaurar_cpsr_do_spsr(void);

int cpu_condicao_ok(uint32_t cond);          /* avalia o campo de condição (4 bits) contra o CPSR */
void cpu_definir_nz(uint32_t resultado);
uint32_t cpu_alu_add(uint32_t a, uint32_t b, uint32_t carry_in, int atualizar_flags);
uint32_t cpu_alu_sub(uint32_t a, uint32_t b, uint32_t carry_in, int atualizar_flags);
uint32_t cpu_shift_imm(uint32_t tipo, uint32_t valor, uint32_t quant, uint32_t* carry);
uint32_t cpu_shift_reg(uint32_t tipo, uint32_t valor, uint32_t quant, uint32_t* carry);

#endif
