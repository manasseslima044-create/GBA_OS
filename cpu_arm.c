/* =========================================================================
   GBA_OS - Módulo: cpu_arm.c (Interpretador ARM7TDMI - conjunto ARM de 32 bits)

   Cobre o ARMv4T completo: processamento de dados, MUL/MLA/UMULL/SMULL/UMLAL/SMLAL,
   LDR/STR/LDRB/STRB, LDRH/STRH/LDRSB/LDRSH, LDM/STM, SWP, B/BL/BX, MRS/MSR, SWI
   (via BIOS HLE) e exceção de IRQ. Coprocessadores e instruções indefinidas são
   ignorados (avançam o PC), pois o GBA não os possui.
   ========================================================================= */

#include "cpu_arm.h"
#include "cpu_thumb.h"
#include "cpu_memoria.h"
#include "gba_irq.h"
#include "gba_bios.h"
#include <stdint.h>

GBA_CPU_t cpu;

/* --------------------------------------------------------------------------
   Utilidades
   -------------------------------------------------------------------------- */

static inline uint32_t ror32(uint32_t v, uint32_t n) {
    n &= 31;
    return n ? ((v >> n) | (v << (32 - n))) : v;
}

static int indice_modo(uint32_t modo) {
    switch (modo & 0x1F) {
        case MODO_FIQ: return 1;
        case MODO_IRQ: return 2;
        case MODO_SVC: return 3;
        case MODO_ABT: return 4;
        case MODO_UND: return 5;
        default:       return 0;   /* usr e sys compartilham registradores */
    }
}

/* --------------------------------------------------------------------------
   Modos, CPSR e SPSR
   -------------------------------------------------------------------------- */

void cpu_trocar_modo(uint32_t novo_modo) {
    int antigo = indice_modo(cpu.cpsr);
    int novo = indice_modo(novo_modo);

    if (antigo != novo) {
        cpu.banco_sp[antigo] = cpu.registradores[13];
        cpu.banco_lr[antigo] = cpu.registradores[14];
        cpu.banco_spsr[antigo] = cpu.spsr;

        if (antigo == 1) {          /* saindo de FIQ: devolve r8-r12 comuns */
            for (int i = 0; i < 5; i++) {
                cpu.banco_fiq_r8_12[i] = cpu.registradores[8 + i];
                cpu.registradores[8 + i] = cpu.banco_usr_r8_12[i];
            }
        } else if (novo == 1) {     /* entrando em FIQ */
            for (int i = 0; i < 5; i++) {
                cpu.banco_usr_r8_12[i] = cpu.registradores[8 + i];
                cpu.registradores[8 + i] = cpu.banco_fiq_r8_12[i];
            }
        }

        cpu.registradores[13] = cpu.banco_sp[novo];
        cpu.registradores[14] = cpu.banco_lr[novo];
        cpu.spsr = cpu.banco_spsr[novo];
    }
    cpu.cpsr = (cpu.cpsr & ~0x1Fu) | (novo_modo & 0x1Fu);
}

void cpu_definir_cpsr(uint32_t valor) {
    cpu_trocar_modo(valor & 0x1F);
    cpu.cpsr = valor;
}

uint32_t cpu_obter_spsr(void) {
    int idx = indice_modo(cpu.cpsr);
    return (idx == 0) ? cpu.cpsr : cpu.spsr;   /* usr/sys não têm SPSR */
}

void cpu_restaurar_cpsr_do_spsr(void) {
    cpu_definir_cpsr(cpu_obter_spsr());
}

/* Lê/escreve registradores do banco USER mesmo estando em outro modo (LDM/STM com ^) */
static uint32_t ler_reg_usuario(int i) {
    int idx = indice_modo(cpu.cpsr);
    if (idx == 0 || i < 8) return cpu.registradores[i];
    if (i < 13) return (idx == 1) ? cpu.banco_usr_r8_12[i - 8] : cpu.registradores[i];
    return (i == 13) ? cpu.banco_sp[0] : cpu.banco_lr[0];
}

static void escrever_reg_usuario(int i, uint32_t v) {
    int idx = indice_modo(cpu.cpsr);
    if (idx == 0 || i < 8) { cpu.registradores[i] = v; return; }
    if (i < 13) {
        if (idx == 1) cpu.banco_usr_r8_12[i - 8] = v; else cpu.registradores[i] = v;
        return;
    }
    if (i == 13) cpu.banco_sp[0] = v; else cpu.banco_lr[0] = v;
}

/* --------------------------------------------------------------------------
   Flags e ULA
   -------------------------------------------------------------------------- */

void cpu_definir_nz(uint32_t r) {
    cpu.cpsr = (cpu.cpsr & ~(CPSR_N | CPSR_Z)) | (r & CPSR_N) | (r == 0 ? CPSR_Z : 0);
}

static void definir_c(uint32_t c) {
    cpu.cpsr = (cpu.cpsr & ~CPSR_C) | (c ? CPSR_C : 0);
}

uint32_t cpu_alu_add(uint32_t a, uint32_t b, uint32_t carry_in, int atualizar) {
    uint64_t soma = (uint64_t)a + b + carry_in;
    uint32_t r = (uint32_t)soma;
    if (atualizar) {
        cpu_definir_nz(r);
        cpu.cpsr = (cpu.cpsr & ~(CPSR_C | CPSR_V))
                 | ((soma >> 32) ? CPSR_C : 0)
                 | (((~(a ^ b) & (a ^ r)) >> 31) ? CPSR_V : 0);
    }
    return r;
}

/* a - b - (1 - carry_in)  ==  a + ~b + carry_in   (SUB/CMP usam carry_in = 1) */
uint32_t cpu_alu_sub(uint32_t a, uint32_t b, uint32_t carry_in, int atualizar) {
    return cpu_alu_add(a, ~b, carry_in, atualizar);
}

uint32_t cpu_shift_imm(uint32_t tipo, uint32_t v, uint32_t q, uint32_t* c) {
    switch (tipo & 3) {
        case 0: /* LSL */
            if (q == 0) return v;
            *c = (v >> (32 - q)) & 1;
            return v << q;
        case 1: /* LSR (#0 significa #32) */
            if (q == 0) { *c = v >> 31; return 0; }
            *c = (v >> (q - 1)) & 1;
            return v >> q;
        case 2: /* ASR (#0 significa #32) */
            if (q == 0) { *c = v >> 31; return (v & 0x80000000u) ? 0xFFFFFFFFu : 0; }
            *c = (v >> (q - 1)) & 1;
            return (uint32_t)((int32_t)v >> q);
        default: { /* ROR (#0 significa RRX) */
            if (q == 0) {
                uint32_t r = (*c << 31) | (v >> 1);
                *c = v & 1;
                return r;
            }
            uint32_t r = ror32(v, q);
            *c = r >> 31;
            return r;
        }
    }
}

uint32_t cpu_shift_reg(uint32_t tipo, uint32_t v, uint32_t q, uint32_t* c) {
    if (q == 0) return v;               /* quantidade 0: valor e carry inalterados */
    switch (tipo & 3) {
        case 0:
            if (q < 32)  { *c = (v >> (32 - q)) & 1; return v << q; }
            *c = (q == 32) ? (v & 1) : 0;
            return 0;
        case 1:
            if (q < 32)  { *c = (v >> (q - 1)) & 1; return v >> q; }
            *c = (q == 32) ? (v >> 31) : 0;
            return 0;
        case 2:
            if (q < 32)  { *c = (v >> (q - 1)) & 1; return (uint32_t)((int32_t)v >> q); }
            *c = v >> 31;
            return (v & 0x80000000u) ? 0xFFFFFFFFu : 0;
        default: {
            if ((q & 31) == 0) { *c = v >> 31; return v; }
            uint32_t r = ror32(v, q & 31);
            *c = r >> 31;
            return r;
        }
    }
}

int cpu_condicao_ok(uint32_t cond) {
    uint32_t n = (cpu.cpsr >> 31) & 1;
    uint32_t z = (cpu.cpsr >> 30) & 1;
    uint32_t c = (cpu.cpsr >> 29) & 1;
    uint32_t v = (cpu.cpsr >> 28) & 1;
    switch (cond) {
        case 0x0: return z;
        case 0x1: return !z;
        case 0x2: return c;
        case 0x3: return !c;
        case 0x4: return n;
        case 0x5: return !n;
        case 0x6: return v;
        case 0x7: return !v;
        case 0x8: return c && !z;
        case 0x9: return !c || z;
        case 0xA: return n == v;
        case 0xB: return n != v;
        case 0xC: return !z && (n == v);
        case 0xD: return z || (n != v);
        case 0xE: return 1;
        default:  return 0;
    }
}

/* --------------------------------------------------------------------------
   Instruções ARM
   `pc` = endereço da instrução; o PC já foi avançado para pc+4 antes de chamar.
   -------------------------------------------------------------------------- */

static void arm_processamento_dados(uint32_t instr, uint32_t pc) {
    uint32_t opcode = (instr >> 21) & 0xF;
    uint32_t s = (instr >> 20) & 1;
    uint32_t rn = (instr >> 16) & 0xF;
    uint32_t rd = (instr >> 12) & 0xF;
    uint32_t carry = (cpu.cpsr & CPSR_C) ? 1 : 0;
    int imediato = (instr >> 25) & 1;
    int por_registrador = !imediato && (instr & 0x10);
    uint32_t pc_lido = pc + (por_registrador ? 12 : 8);

    uint32_t op1 = (rn == 15) ? pc_lido : cpu.registradores[rn];
    uint32_t op2;
    uint32_t c_shift = carry;

    if (imediato) {
        uint32_t rot = ((instr >> 8) & 0xF) * 2;
        op2 = ror32(instr & 0xFF, rot);
        if (rot) c_shift = op2 >> 31;
    } else {
        uint32_t rm = instr & 0xF;
        uint32_t vm = (rm == 15) ? pc_lido : cpu.registradores[rm];
        uint32_t tipo = (instr >> 5) & 3;
        if (por_registrador) {
            uint32_t quant = cpu.registradores[(instr >> 8) & 0xF] & 0xFF;
            op2 = cpu_shift_reg(tipo, vm, quant, &c_shift);
        } else {
            op2 = cpu_shift_imm(tipo, vm, (instr >> 7) & 0x1F, &c_shift);
        }
    }

    int teste = (opcode >= 0x8 && opcode <= 0xB);
    int flags = teste || (s && rd != 15);
    int escreve = !teste;
    int logica = 0;
    uint32_t res = 0;

    switch (opcode) {
        case 0x0: case 0x8: res = op1 & op2; logica = 1; break;       /* AND / TST */
        case 0x1: case 0x9: res = op1 ^ op2; logica = 1; break;       /* EOR / TEQ */
        case 0x2: res = cpu_alu_sub(op1, op2, 1, flags); break;       /* SUB */
        case 0x3: res = cpu_alu_sub(op2, op1, 1, flags); break;       /* RSB */
        case 0x4: res = cpu_alu_add(op1, op2, 0, flags); break;       /* ADD */
        case 0x5: res = cpu_alu_add(op1, op2, carry, flags); break;   /* ADC */
        case 0x6: res = cpu_alu_sub(op1, op2, carry, flags); break;   /* SBC */
        case 0x7: res = cpu_alu_sub(op2, op1, carry, flags); break;   /* RSC */
        case 0xA: res = cpu_alu_sub(op1, op2, 1, flags); break;       /* CMP */
        case 0xB: res = cpu_alu_add(op1, op2, 0, flags); break;       /* CMN */
        case 0xC: res = op1 | op2; logica = 1; break;                 /* ORR */
        case 0xD: res = op2; logica = 1; break;                       /* MOV */
        case 0xE: res = op1 & ~op2; logica = 1; break;                /* BIC */
        default:  res = ~op2; logica = 1; break;                      /* MVN */
    }

    if (logica && flags) {
        cpu_definir_nz(res);
        definir_c(c_shift);
    }

    if (!escreve) return;

    if (rd == 15) {
        if (s) cpu_restaurar_cpsr_do_spsr();       /* MOVS PC, LR etc.: retorno de exceção */
        cpu.registradores[15] = (cpu.cpsr & CPSR_T) ? (res & ~1u) : (res & ~3u);
    } else {
        cpu.registradores[rd] = res;
    }
}

static void arm_mrs(uint32_t instr) {
    uint32_t rd = (instr >> 12) & 0xF;
    uint32_t v = (instr & (1u << 22)) ? cpu_obter_spsr() : cpu.cpsr;
    if (rd != 15) cpu.registradores[rd] = v;
}

static void arm_msr(uint32_t instr) {
    uint32_t valor;
    if (instr & (1u << 25)) {
        valor = ror32(instr & 0xFF, ((instr >> 8) & 0xF) * 2);
    } else {
        valor = cpu.registradores[instr & 0xF];
    }

    uint32_t mascara = 0;
    if (instr & (1u << 19)) mascara |= 0xFF000000u;   /* campo f: flags */
    if (instr & (1u << 16)) mascara |= 0x000000DFu;   /* campo c: I, F e modo (T não é alterável) */

    if (instr & (1u << 22)) {                         /* escreve no SPSR */
        if (indice_modo(cpu.cpsr) != 0) cpu.spsr = (cpu.spsr & ~mascara) | (valor & mascara);
        return;
    }

    if (indice_modo(cpu.cpsr) == 0 && (cpu.cpsr & 0x1F) == MODO_USR) {
        mascara &= 0xFF000000u;                       /* modo usuário só altera flags */
    }
    cpu_definir_cpsr((cpu.cpsr & ~mascara) | (valor & mascara));
}

static void arm_bx(uint32_t instr, uint32_t pc) {
    uint32_t rm = instr & 0xF;
    uint32_t destino = (rm == 15) ? pc + 8 : cpu.registradores[rm];
    if (destino & 1) {
        cpu.cpsr |= CPSR_T;
        cpu.registradores[15] = destino & ~1u;
    } else {
        cpu.cpsr &= ~CPSR_T;
        cpu.registradores[15] = destino & ~3u;
    }
}

static void arm_branch(uint32_t instr, uint32_t pc) {
    int32_t offset = (int32_t)(instr << 8) >> 6;      /* 24 bits com sinal, vezes 4 */
    if (instr & (1u << 24)) cpu.registradores[14] = pc + 4;   /* BL */
    cpu.registradores[15] = pc + 8 + (uint32_t)offset;
}

static void arm_multiplicacao(uint32_t instr) {
    uint32_t rd = (instr >> 16) & 0xF;
    uint32_t rn = (instr >> 12) & 0xF;
    uint32_t rs = (instr >> 8) & 0xF;
    uint32_t rm = instr & 0xF;
    uint32_t res = cpu.registradores[rm] * cpu.registradores[rs];
    if (instr & (1u << 21)) res += cpu.registradores[rn];
    cpu.registradores[rd] = res;
    if (instr & (1u << 20)) cpu_definir_nz(res);
}

static void arm_multiplicacao_longa(uint32_t instr) {
    uint32_t rdhi = (instr >> 16) & 0xF;
    uint32_t rdlo = (instr >> 12) & 0xF;
    uint32_t rs = (instr >> 8) & 0xF;
    uint32_t rm = instr & 0xF;
    int com_sinal = (instr >> 22) & 1;
    int acumula = (instr >> 21) & 1;

    uint64_t res;
    if (com_sinal) {
        res = (uint64_t)((int64_t)(int32_t)cpu.registradores[rm] * (int64_t)(int32_t)cpu.registradores[rs]);
    } else {
        res = (uint64_t)cpu.registradores[rm] * (uint64_t)cpu.registradores[rs];
    }
    if (acumula) {
        res += ((uint64_t)cpu.registradores[rdhi] << 32) | cpu.registradores[rdlo];
    }
    cpu.registradores[rdlo] = (uint32_t)res;
    cpu.registradores[rdhi] = (uint32_t)(res >> 32);

    if (instr & (1u << 20)) {
        cpu.cpsr = (cpu.cpsr & ~(CPSR_N | CPSR_Z))
                 | ((res >> 63) ? CPSR_N : 0) | (res == 0 ? CPSR_Z : 0);
    }
}

static void arm_swp(uint32_t instr, uint32_t pc) {
    (void)pc;
    uint32_t rn = (instr >> 16) & 0xF;
    uint32_t rd = (instr >> 12) & 0xF;
    uint32_t rm = instr & 0xF;
    uint32_t endereco = cpu.registradores[rn];
    uint32_t novo = cpu.registradores[rm];
    uint32_t antigo;

    if (instr & (1u << 22)) {
        antigo = gba_memoria_ler8(endereco);
        gba_memoria_escrever8(endereco, (uint8_t)novo);
    } else {
        antigo = ror32(gba_memoria_ler32(endereco & ~3u), (endereco & 3) * 8);
        gba_memoria_escrever32(endereco & ~3u, novo);
    }
    cpu.registradores[rd] = antigo;
}

static void arm_ldr_str(uint32_t instr, uint32_t pc) {
    int reg_offset = (instr >> 25) & 1;
    int pre = (instr >> 24) & 1;
    int soma = (instr >> 23) & 1;
    int byte = (instr >> 22) & 1;
    int wb = (instr >> 21) & 1;
    int load = (instr >> 20) & 1;
    uint32_t rn = (instr >> 16) & 0xF;
    uint32_t rd = (instr >> 12) & 0xF;

    uint32_t base = (rn == 15) ? pc + 8 : cpu.registradores[rn];
    uint32_t offset;
    if (!reg_offset) {
        offset = instr & 0xFFF;
    } else {
        uint32_t rm = instr & 0xF;
        uint32_t vm = (rm == 15) ? pc + 8 : cpu.registradores[rm];
        uint32_t c = (cpu.cpsr & CPSR_C) ? 1 : 0;
        offset = cpu_shift_imm((instr >> 5) & 3, vm, (instr >> 7) & 0x1F, &c);
    }

    uint32_t com_offset = soma ? base + offset : base - offset;
    uint32_t endereco = pre ? com_offset : base;
    int grava_base = (!pre || wb) && rn != 15;

    if (load) {
        uint32_t v;
        if (byte) v = gba_memoria_ler8(endereco);
        else      v = ror32(gba_memoria_ler32(endereco & ~3u), (endereco & 3) * 8);

        if (grava_base) cpu.registradores[rn] = com_offset;   /* o valor carregado tem prioridade */
        if (rd == 15) cpu.registradores[15] = v & ~3u;
        else          cpu.registradores[rd] = v;
    } else {
        uint32_t v = (rd == 15) ? pc + 12 : cpu.registradores[rd];
        if (byte) gba_memoria_escrever8(endereco, (uint8_t)v);
        else      gba_memoria_escrever32(endereco & ~3u, v);
        if (grava_base) cpu.registradores[rn] = com_offset;
    }
}

static void arm_ldrh_strh(uint32_t instr, uint32_t pc) {
    int pre = (instr >> 24) & 1;
    int soma = (instr >> 23) & 1;
    int imediato = (instr >> 22) & 1;
    int wb = (instr >> 21) & 1;
    int load = (instr >> 20) & 1;
    uint32_t rn = (instr >> 16) & 0xF;
    uint32_t rd = (instr >> 12) & 0xF;
    uint32_t sh = (instr >> 5) & 3;

    uint32_t base = (rn == 15) ? pc + 8 : cpu.registradores[rn];
    uint32_t offset;
    if (imediato) {
        offset = ((instr >> 4) & 0xF0) | (instr & 0xF);
    } else {
        uint32_t rm = instr & 0xF;
        offset = (rm == 15) ? pc + 8 : cpu.registradores[rm];
    }

    uint32_t com_offset = soma ? base + offset : base - offset;
    uint32_t endereco = pre ? com_offset : base;
    int grava_base = (!pre || wb) && rn != 15;

    if (load) {
        uint32_t v;
        if (sh == 1) {                                   /* LDRH: desalinhado rotaciona */
            v = ror32(gba_memoria_ler16(endereco & ~1u), (endereco & 1) * 8);
        } else if (sh == 2) {                            /* LDRSB */
            v = (uint32_t)(int32_t)(int8_t)gba_memoria_ler8(endereco);
        } else {                                         /* LDRSH (desalinhado vira LDRSB no ARM7) */
            if (endereco & 1) v = (uint32_t)(int32_t)(int8_t)gba_memoria_ler8(endereco);
            else              v = (uint32_t)(int32_t)(int16_t)gba_memoria_ler16(endereco);
        }
        if (grava_base) cpu.registradores[rn] = com_offset;
        if (rd == 15) cpu.registradores[15] = v & ~3u;
        else          cpu.registradores[rd] = v;
    } else {
        uint32_t v = (rd == 15) ? pc + 12 : cpu.registradores[rd];
        gba_memoria_escrever16(endereco & ~1u, (uint16_t)v);
        if (grava_base) cpu.registradores[rn] = com_offset;
    }
}

static void arm_ldm_stm(uint32_t instr, uint32_t pc) {
    int pre = (instr >> 24) & 1;
    int soma = (instr >> 23) & 1;
    int s = (instr >> 22) & 1;
    int wb = (instr >> 21) & 1;
    int load = (instr >> 20) & 1;
    uint32_t rn = (instr >> 16) & 0xF;
    uint32_t lista = instr & 0xFFFF;

    uint32_t base = cpu.registradores[rn];
    uint32_t n = 0;
    for (int i = 0; i < 16; i++) if (lista & (1u << i)) n++;

    uint32_t bytes = n * 4;
    if (lista == 0) {            /* lista vazia (quirk do ARMv4): transfere só o R15, base muda 0x40 */
        lista = 1u << 15;
        bytes = 0x40;
    }

    uint32_t inicio, nova_base;
    if (soma) {
        inicio = base + (pre ? 4 : 0);
        nova_base = base + bytes;
    } else {
        inicio = base - bytes + (pre ? 0 : 4);
        nova_base = base - bytes;
    }
    inicio &= ~3u;

    int banco_usuario = s && !(load && (lista & (1u << 15)));
    int primeiro = 1;
    uint32_t endereco = inicio;

    for (int i = 0; i < 16; i++) {
        if (!(lista & (1u << i))) continue;

        if (load) {
            uint32_t v = gba_memoria_ler32(endereco);
            if (banco_usuario) escrever_reg_usuario(i, v);
            else if (i == 15) cpu.registradores[15] = v & ~3u;
            else cpu.registradores[i] = v;
        } else {
            uint32_t v;
            if (i == 15) v = pc + 12;
            else v = banco_usuario ? ler_reg_usuario(i) : cpu.registradores[i];
            gba_memoria_escrever32(endereco, v);
            if (primeiro && wb) cpu.registradores[rn] = nova_base;   /* base gravada após a 1ª transferência */
        }
        primeiro = 0;
        endereco += 4;
    }

    if (load) {
        if (wb && !(lista & (1u << rn))) cpu.registradores[rn] = nova_base;
        if (s && (lista & (1u << 15))) {
            uint32_t destino = cpu.registradores[15];
            cpu_restaurar_cpsr_do_spsr();
            cpu.registradores[15] = (cpu.cpsr & CPSR_T) ? (destino & ~1u) : (destino & ~3u);
        }
    }
}

static void arm_swi(uint32_t instr, uint32_t pc) {
    int r = gba_bios_swi((uint8_t)((instr >> 16) & 0xFF));
    if (r == 0) cpu.registradores[15] = pc;        /* reexecuta (IntrWait ainda esperando) */
}

void cpu_arm_executar_instrucao(uint32_t instr) {
    uint32_t pc = cpu.registradores[15];
    cpu.registradores[15] = pc + 4;                /* padrão; desvios sobrescrevem */

    if (!cpu_condicao_ok(instr >> 28)) return;

    switch ((instr >> 25) & 7) {
        case 0:
            if ((instr & 0x0FFFFFF0u) == 0x012FFF10u) {
                arm_bx(instr, pc);
            } else if ((instr & 0x90) == 0x90) {
                if ((instr & 0x60) != 0) {
                    arm_ldrh_strh(instr, pc);
                } else if ((instr & 0x0FC000F0u) == 0x00000090u) {
                    arm_multiplicacao(instr);
                } else if ((instr & 0x0F8000F0u) == 0x00800090u) {
                    arm_multiplicacao_longa(instr);
                } else if ((instr & 0x0FB00FF0u) == 0x01000090u) {
                    arm_swp(instr, pc);
                }
            } else if ((instr & 0x0FBF0FFFu) == 0x010F0000u) {
                arm_mrs(instr);
            } else if ((instr & 0x0FB0FFF0u) == 0x0120F000u) {
                arm_msr(instr);
            } else if (((instr >> 21) & 0xF) >= 8 && ((instr >> 21) & 0xF) <= 11 && !(instr & (1u << 20))) {
                /* TST/TEQ/CMP/CMN sem S e que não é MRS/MSR: indefinido, ignora */
            } else {
                arm_processamento_dados(instr, pc);
            }
            break;
        case 1:
            if ((instr & 0x0FB0F000u) == 0x0320F000u) {
                arm_msr(instr);
            } else if (((instr >> 21) & 0xF) >= 8 && ((instr >> 21) & 0xF) <= 11 && !(instr & (1u << 20))) {
                /* indefinido, ignora */
            } else {
                arm_processamento_dados(instr, pc);
            }
            break;
        case 2:
            arm_ldr_str(instr, pc);
            break;
        case 3:
            if (!(instr & 0x10)) arm_ldr_str(instr, pc);   /* bit 4 = 1 é indefinido */
            break;
        case 4:
            arm_ldm_stm(instr, pc);
            break;
        case 5:
            arm_branch(instr, pc);
            break;
        case 7:
            if (instr & (1u << 24)) arm_swi(instr, pc);
            break;
        default:
            break;                                         /* coprocessador: ignora */
    }
}

/* --------------------------------------------------------------------------
   Reset, HALT, IRQ e passo de execução
   -------------------------------------------------------------------------- */

void cpu_arm_reset(void) {
    for (int i = 0; i < 16; i++) cpu.registradores[i] = 0;
    for (int i = 0; i < 6; i++) {
        cpu.banco_sp[i] = 0;
        cpu.banco_lr[i] = 0;
        cpu.banco_spsr[i] = 0;
    }
    for (int i = 0; i < 5; i++) {
        cpu.banco_fiq_r8_12[i] = 0;
        cpu.banco_usr_r8_12[i] = 0;
    }
    cpu.spsr = 0;
    cpu.cpsr = MODO_SYS;
    cpu.halted = 0;
    cpu.intr_wait_ativo = 0;

    /* Valores deixados pelo BIOS real do GBA ao entregar o controle ao jogo */
    cpu.banco_sp[2] = 0x03007FA0;      /* IRQ */
    cpu.banco_sp[3] = 0x03007FE0;      /* SVC */
    cpu.registradores[13] = 0x03007F00;/* usr/sys */
    cpu.registradores[15] = 0x08000000;
}

void cpu_parar(void) {
    cpu.halted = 1;
}

static void entrar_irq(void) {
    uint32_t cpsr_antigo = cpu.cpsr;
    uint32_t retorno = cpu.registradores[15] + 4;      /* LR_irq = próxima instrução + 4 */

    cpu_trocar_modo(MODO_IRQ);
    cpu.spsr = cpsr_antigo;
    cpu.registradores[14] = retorno;
    cpu.cpsr = (cpu.cpsr & ~CPSR_T) | CPSR_I;          /* estado ARM, IRQs mascaradas */
    cpu.registradores[15] = 0x00000018;                /* vetor de IRQ no BIOS */
}

uint32_t cpu_executar_passo(void) {
    if (cpu.halted) {
        if (!gba_irq_pendente()) return 4;             /* dormindo */
        cpu.halted = 0;
    }

    if (!(cpu.cpsr & CPSR_I) && gba_irq_disparavel()) {
        entrar_irq();
        return 4;
    }

    uint32_t pc = cpu.registradores[15];
    if (cpu.cpsr & CPSR_T) {
        cpu_thumb_executar_instrucao(gba_memoria_ler16(pc));
        return 2;
    }
    cpu_arm_executar_instrucao(gba_memoria_ler32(pc));
    return 4;
}
