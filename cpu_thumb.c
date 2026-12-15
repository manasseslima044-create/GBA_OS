/* =========================================================================
   GBA_OS - Módulo: cpu_thumb.c (Interpretador ARM7TDMI - conjunto Thumb de 16 bits)

   Implementa os 19 formatos de instrução Thumb do ARMv4T.
   Convenção do PC: registradores[15] = endereço da instrução; ao ler o PC como
   operando soma-se +4. Deslocamentos de desvio usam o PC já "adiantado" (pc + 4).
   ========================================================================= */

#include "cpu_thumb.h"
#include "cpu_arm.h"     /* estado global 'cpu' e ULA compartilhada */
#include "cpu_memoria.h" /* leitura e escrita de dados/saves */
#include "gba_bios.h"
#include <stdint.h>

static inline uint32_t ror32(uint32_t v, uint32_t n) {
    n &= 31;
    return n ? ((v >> n) | (v << (32 - n))) : v;
}

static inline void definir_c(uint32_t c) {
    cpu.cpsr = (cpu.cpsr & ~CPSR_C) | (c ? CPSR_C : 0);
}

/* Formato 4: operações de ULA entre registradores baixos */
static void thumb_ula(uint32_t instr) {
    uint32_t op = (instr >> 6) & 0xF;
    uint32_t rd = instr & 7;
    uint32_t rs = (instr >> 3) & 7;
    uint32_t a = cpu.registradores[rd];
    uint32_t b = cpu.registradores[rs];
    uint32_t carry = (cpu.cpsr & CPSR_C) ? 1 : 0;
    uint32_t c = carry;
    uint32_t r = 0;

    switch (op) {
        case 0x0: r = a & b;  cpu_definir_nz(r); break;                         /* AND */
        case 0x1: r = a ^ b;  cpu_definir_nz(r); break;                         /* EOR */
        case 0x2: r = cpu_shift_reg(0, a, b & 0xFF, &c); cpu_definir_nz(r); definir_c(c); break; /* LSL */
        case 0x3: r = cpu_shift_reg(1, a, b & 0xFF, &c); cpu_definir_nz(r); definir_c(c); break; /* LSR */
        case 0x4: r = cpu_shift_reg(2, a, b & 0xFF, &c); cpu_definir_nz(r); definir_c(c); break; /* ASR */
        case 0x5: r = cpu_alu_add(a, b, carry, 1); break;                       /* ADC */
        case 0x6: r = cpu_alu_sub(a, b, carry, 1); break;                       /* SBC */
        case 0x7: r = cpu_shift_reg(3, a, b & 0xFF, &c); cpu_definir_nz(r); definir_c(c); break; /* ROR */
        case 0x8: cpu_definir_nz(a & b); return;                                /* TST */
        case 0x9: r = cpu_alu_sub(0, b, 1, 1); break;                           /* NEG */
        case 0xA: cpu_alu_sub(a, b, 1, 1); return;                              /* CMP */
        case 0xB: cpu_alu_add(a, b, 0, 1); return;                              /* CMN */
        case 0xC: r = a | b;  cpu_definir_nz(r); break;                         /* ORR */
        case 0xD: r = a * b;  cpu_definir_nz(r); break;                         /* MUL */
        case 0xE: r = a & ~b; cpu_definir_nz(r); break;                         /* BIC */
        default:  r = ~b;     cpu_definir_nz(r); break;                         /* MVN */
    }
    cpu.registradores[rd] = r;
}

/* Formato 5: operações com registradores altos e BX */
static void thumb_registradores_altos(uint32_t instr, uint32_t pc) {
    uint32_t op = (instr >> 8) & 3;
    uint32_t rd = (instr & 7) | ((instr >> 4) & 8);
    uint32_t rs = ((instr >> 3) & 7) | ((instr >> 3) & 8);
    uint32_t vs = (rs == 15) ? pc + 4 : cpu.registradores[rs];
    uint32_t vd = (rd == 15) ? pc + 4 : cpu.registradores[rd];

    switch (op) {
        case 0: {                                   /* ADD (não altera flags) */
            uint32_t r = vd + vs;
            if (rd == 15) cpu.registradores[15] = r & ~1u; else cpu.registradores[rd] = r;
            break;
        }
        case 1:                                     /* CMP */
            cpu_alu_sub(vd, vs, 1, 1);
            break;
        case 2:                                     /* MOV (não altera flags) */
            if (rd == 15) cpu.registradores[15] = vs & ~1u; else cpu.registradores[rd] = vs;
            break;
        default:                                    /* BX */
            if (vs & 1) {
                cpu.registradores[15] = vs & ~1u;
            } else {
                cpu.cpsr &= ~CPSR_T;
                cpu.registradores[15] = vs & ~3u;
            }
            break;
    }
}

/* Formatos 7 e 8: load/store com offset em registrador */
static void thumb_ldst_registrador(uint32_t instr) {
    uint32_t ro = (instr >> 6) & 7;
    uint32_t rb = (instr >> 3) & 7;
    uint32_t rd = instr & 7;
    uint32_t endereco = cpu.registradores[rb] + cpu.registradores[ro];

    if (!(instr & 0x0200)) {                        /* Formato 7 */
        int load = (instr >> 11) & 1;
        int byte = (instr >> 10) & 1;
        if (!load) {
            if (byte) gba_memoria_escrever8(endereco, (uint8_t)cpu.registradores[rd]);
            else      gba_memoria_escrever32(endereco & ~3u, cpu.registradores[rd]);
        } else if (byte) {
            cpu.registradores[rd] = gba_memoria_ler8(endereco);
        } else {
            cpu.registradores[rd] = ror32(gba_memoria_ler32(endereco & ~3u), (endereco & 3) * 8);
        }
    } else {                                        /* Formato 8 */
        switch ((instr >> 10) & 3) {
            case 0: gba_memoria_escrever16(endereco & ~1u, (uint16_t)cpu.registradores[rd]); break; /* STRH */
            case 1: cpu.registradores[rd] = (uint32_t)(int32_t)(int8_t)gba_memoria_ler8(endereco); break; /* LDSB */
            case 2: cpu.registradores[rd] = ror32(gba_memoria_ler16(endereco & ~1u), (endereco & 1) * 8); break; /* LDRH */
            default:                                                                                /* LDSH */
                if (endereco & 1) cpu.registradores[rd] = (uint32_t)(int32_t)(int8_t)gba_memoria_ler8(endereco);
                else              cpu.registradores[rd] = (uint32_t)(int32_t)(int16_t)gba_memoria_ler16(endereco);
                break;
        }
    }
}

/* Formato 9: load/store com offset imediato */
static void thumb_ldst_imediato(uint32_t instr) {
    int byte = (instr >> 12) & 1;
    int load = (instr >> 11) & 1;
    uint32_t offset = (instr >> 6) & 0x1F;
    uint32_t rb = (instr >> 3) & 7;
    uint32_t rd = instr & 7;
    uint32_t base = cpu.registradores[rb];

    if (byte) {
        uint32_t endereco = base + offset;
        if (load) cpu.registradores[rd] = gba_memoria_ler8(endereco);
        else      gba_memoria_escrever8(endereco, (uint8_t)cpu.registradores[rd]);
    } else {
        uint32_t endereco = base + (offset << 2);
        if (load) cpu.registradores[rd] = ror32(gba_memoria_ler32(endereco & ~3u), (endereco & 3) * 8);
        else      gba_memoria_escrever32(endereco & ~3u, cpu.registradores[rd]);
    }
}

/* Formato 14: PUSH / POP */
static void thumb_push_pop(uint32_t instr) {
    int load = (instr >> 11) & 1;
    int extra = (instr >> 8) & 1;                   /* LR no PUSH, PC no POP */
    uint32_t lista = instr & 0xFF;
    uint32_t n = extra ? 1 : 0;
    for (int i = 0; i < 8; i++) if (lista & (1u << i)) n++;

    if (!load) {
        uint32_t sp = cpu.registradores[13] - 4 * n;
        uint32_t endereco = sp;
        cpu.registradores[13] = sp;
        for (int i = 0; i < 8; i++) {
            if (lista & (1u << i)) { gba_memoria_escrever32(endereco, cpu.registradores[i]); endereco += 4; }
        }
        if (extra) gba_memoria_escrever32(endereco, cpu.registradores[14]);
    } else {
        uint32_t endereco = cpu.registradores[13];
        for (int i = 0; i < 8; i++) {
            if (lista & (1u << i)) { cpu.registradores[i] = gba_memoria_ler32(endereco); endereco += 4; }
        }
        if (extra) {
            cpu.registradores[15] = gba_memoria_ler32(endereco) & ~1u;
            endereco += 4;
        }
        cpu.registradores[13] += 4 * n;
    }
}

/* Formato 15: STMIA / LDMIA com writeback */
static void thumb_ldm_stm(uint32_t instr, uint32_t pc) {
    int load = (instr >> 11) & 1;
    uint32_t rb = (instr >> 8) & 7;
    uint32_t lista = instr & 0xFF;
    uint32_t base = cpu.registradores[rb];
    uint32_t bytes = 0;
    for (int i = 0; i < 8; i++) if (lista & (1u << i)) bytes += 4;

    uint32_t nova_base = base + (lista ? bytes : 0x40);
    uint32_t endereco = base & ~3u;

    if (lista == 0) {                               /* lista vazia: transfere só R15, base += 0x40 */
        if (load) cpu.registradores[15] = gba_memoria_ler32(endereco) & ~1u;
        else      gba_memoria_escrever32(endereco, pc + 6);
        cpu.registradores[rb] = nova_base;
        return;
    }

    int primeiro = 1;
    for (int i = 0; i < 8; i++) {
        if (!(lista & (1u << i))) continue;
        if (load) {
            cpu.registradores[i] = gba_memoria_ler32(endereco);
        } else {
            gba_memoria_escrever32(endereco, cpu.registradores[i]);
            if (primeiro) cpu.registradores[rb] = nova_base;   /* base atualizada após a 1ª escrita */
        }
        primeiro = 0;
        endereco += 4;
    }
    if (load && !(lista & (1u << rb))) cpu.registradores[rb] = nova_base;
}

void cpu_thumb_executar_instrucao(uint16_t instrucao) {
    uint32_t instr = instrucao;
    uint32_t pc = cpu.registradores[15];
    cpu.registradores[15] = pc + 2;                 /* padrão; desvios sobrescrevem */

    switch (instr >> 13) {
        case 0: {
            if (((instr >> 11) & 3) == 3) {
                /* Formato 2: ADD/SUB com registrador ou imediato de 3 bits */
                uint32_t rd = instr & 7;
                uint32_t a = cpu.registradores[(instr >> 3) & 7];
                uint32_t n = (instr >> 6) & 7;
                uint32_t b = (instr & 0x0400) ? n : cpu.registradores[n];
                cpu.registradores[rd] = (instr & 0x0200) ? cpu_alu_sub(a, b, 1, 1)
                                                          : cpu_alu_add(a, b, 0, 1);
            } else {
                /* Formato 1: LSL/LSR/ASR com imediato de 5 bits */
                uint32_t rd = instr & 7;
                uint32_t c = (cpu.cpsr & CPSR_C) ? 1 : 0;
                uint32_t r = cpu_shift_imm((instr >> 11) & 3, cpu.registradores[(instr >> 3) & 7],
                                           (instr >> 6) & 0x1F, &c);
                cpu.registradores[rd] = r;
                cpu_definir_nz(r);
                definir_c(c);
            }
            break;
        }

        case 1: {
            /* Formato 3: MOV/CMP/ADD/SUB com imediato de 8 bits (todos atualizam flags) */
            uint32_t rd = (instr >> 8) & 7;
            uint32_t imed = instr & 0xFF;
            switch ((instr >> 11) & 3) {
                case 0: cpu.registradores[rd] = imed; cpu_definir_nz(imed); break;
                case 1: cpu_alu_sub(cpu.registradores[rd], imed, 1, 1); break;
                case 2: cpu.registradores[rd] = cpu_alu_add(cpu.registradores[rd], imed, 0, 1); break;
                default: cpu.registradores[rd] = cpu_alu_sub(cpu.registradores[rd], imed, 1, 1); break;
            }
            break;
        }

        case 2:
            if ((instr >> 10) == 0x10) {
                thumb_ula(instr);
            } else if ((instr >> 10) == 0x11) {
                thumb_registradores_altos(instr, pc);
            } else if ((instr >> 11) == 0x09) {
                /* Formato 6: LDR Rd, [PC, #imm8*4] */
                uint32_t endereco = ((pc + 4) & ~3u) + ((instr & 0xFF) << 2);
                cpu.registradores[(instr >> 8) & 7] = gba_memoria_ler32(endereco);
            } else {
                thumb_ldst_registrador(instr);
            }
            break;

        case 3:
            thumb_ldst_imediato(instr);
            break;

        case 4:
            if (!(instr & 0x1000)) {
                /* Formato 10: STRH/LDRH com imediato */
                uint32_t endereco = cpu.registradores[(instr >> 3) & 7] + (((instr >> 6) & 0x1F) << 1);
                uint32_t rd = instr & 7;
                if (instr & 0x0800) cpu.registradores[rd] = ror32(gba_memoria_ler16(endereco & ~1u), (endereco & 1) * 8);
                else                gba_memoria_escrever16(endereco & ~1u, (uint16_t)cpu.registradores[rd]);
            } else {
                /* Formato 11: LDR/STR relativo ao SP */
                uint32_t rd = (instr >> 8) & 7;
                uint32_t endereco = cpu.registradores[13] + ((instr & 0xFF) << 2);
                if (instr & 0x0800) cpu.registradores[rd] = ror32(gba_memoria_ler32(endereco & ~3u), (endereco & 3) * 8);
                else                gba_memoria_escrever32(endereco & ~3u, cpu.registradores[rd]);
            }
            break;

        case 5:
            if (!(instr & 0x1000)) {
                /* Formato 12: ADD Rd, PC/SP, #imm8*4 */
                uint32_t base = (instr & 0x0800) ? cpu.registradores[13] : ((pc + 4) & ~3u);
                cpu.registradores[(instr >> 8) & 7] = base + ((instr & 0xFF) << 2);
            } else if ((instr & 0x0F00) == 0x0000) {
                /* Formato 13: ADD SP, #±imm7*4 */
                uint32_t imed = (instr & 0x7F) << 2;
                if (instr & 0x80) cpu.registradores[13] -= imed; else cpu.registradores[13] += imed;
            } else if ((instr & 0x0600) == 0x0400) {
                thumb_push_pop(instr);              /* Formato 14 */
            }
            break;

        case 6:
            if (!(instr & 0x1000)) {
                thumb_ldm_stm(instr, pc);           /* Formato 15 */
            } else {
                uint32_t cond = (instr >> 8) & 0xF;
                if (cond == 0xF) {
                    /* Formato 17: SWI */
                    if (gba_bios_swi((uint8_t)(instr & 0xFF)) == 0) cpu.registradores[15] = pc;
                } else if (cond != 0xE && cpu_condicao_ok(cond)) {
                    /* Formato 16: desvio condicional */
                    int32_t offset = (int32_t)(int8_t)(instr & 0xFF) * 2;
                    cpu.registradores[15] = pc + 4 + (uint32_t)offset;
                }
            }
            break;

        default:
            if ((instr >> 11) == 0x1C) {
                /* Formato 18: desvio incondicional */
                int32_t offset = (int32_t)((instr & 0x7FF) << 21) >> 20;
                cpu.registradores[15] = pc + 4 + (uint32_t)offset;
            } else if ((instr >> 11) == 0x1E) {
                /* Formato 19, 1ª metade: LR = PC + (offset << 12) */
                int32_t offset = (int32_t)((instr & 0x7FF) << 21) >> 9;
                cpu.registradores[14] = pc + 4 + (uint32_t)offset;
            } else if ((instr >> 11) == 0x1F) {
                /* Formato 19, 2ª metade: PC = LR + (offset << 1); LR = próxima instrução | 1 */
                uint32_t destino = cpu.registradores[14] + ((instr & 0x7FF) << 1);
                cpu.registradores[14] = (pc + 2) | 1;
                cpu.registradores[15] = destino & ~1u;
            }
            break;
    }
}
