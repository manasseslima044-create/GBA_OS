#include "cpu_memoria.h"
#include "cpu_arm.h"
#include "ppu.h"
#include "gba_irq.h"
#include "gba_dma.h"
#include "gba_bios.h"
#include "gba_timers.h"
#include "gba_sintetizador.h"
#include "gba_psg.h"
#include "gba_controles.h"
#include <stdint.h>

/* --------------------------------------------------------------------------
   Memórias do GBA
   -------------------------------------------------------------------------- */

/* VRAM global compartilhada com a PPU */
unsigned char vram_do_gba[0x18000];

/* ROM do jogo (32 MB). No alvo bare-metal fica numa seção própria do linker
   (.rom_buffer), fora do .bss, para não ser zerada no boot. */
#ifdef GBA_OS_HOST
unsigned char rom_do_jogo[GBA_ROM_MAX];
#else
unsigned char rom_do_jogo[GBA_ROM_MAX] __attribute__((section(".rom_buffer"), aligned(16)));
#endif

unsigned char sram_do_gba[GBA_SRAM_TAM] __attribute__((aligned(4)));
uint8_t gba_paleta[0x400];
uint8_t gba_oam[0x400];

static uint8_t bios[0x4000];
static uint8_t ewram[0x40000];
static uint8_t iwram[0x8000];
static uint8_t io_regs[0x400];

/* --------------------------------------------------------------------------
   Utilidades
   -------------------------------------------------------------------------- */

/* VRAM tem 96 KB mas ocupa 128 KB de espaço de endereços: os últimos 32 KB
   espelham 0x10000-0x17FFF. */
static inline uint32_t vram_offset(uint32_t endereco) {
    uint32_t off = endereco & 0x1FFFF;
    if (off >= 0x18000) off -= 0x8000;
    return off;
}

void gba_memoria_reset(void) {
    for (uint32_t i = 0; i < sizeof(bios); i++)       bios[i] = 0;
    for (uint32_t i = 0; i < sizeof(ewram); i++)      ewram[i] = 0;
    for (uint32_t i = 0; i < sizeof(iwram); i++)      iwram[i] = 0;
    for (uint32_t i = 0; i < sizeof(io_regs); i++)    io_regs[i] = 0;
    for (uint32_t i = 0; i < sizeof(gba_paleta); i++) gba_paleta[i] = 0;
    for (uint32_t i = 0; i < sizeof(gba_oam); i++)    gba_oam[i] = 0;
    for (uint32_t i = 0; i < sizeof(vram_do_gba); i++) vram_do_gba[i] = 0;
    gba_bios_instalar(bios);
}

int gba_rom_carregar(const uint8_t* dados, uint32_t tamanho) {
    if (dados == 0 || tamanho > GBA_ROM_MAX) return 0;
    for (uint32_t i = 0; i < tamanho; i++)      rom_do_jogo[i] = dados[i];
    for (uint32_t i = tamanho; i < GBA_ROM_MAX; i++) rom_do_jogo[i] = 0;
    return 1;
}

uint16_t gba_io_ler_cru16(uint32_t offset) {
    offset &= 0x3FE;
    return (uint16_t)(io_regs[offset] | (io_regs[offset + 1] << 8));
}

void gba_io_escrever_cru16(uint32_t offset, uint16_t valor) {
    offset &= 0x3FE;
    io_regs[offset]     = (uint8_t)(valor & 0xFF);
    io_regs[offset + 1] = (uint8_t)(valor >> 8);
}

/* --------------------------------------------------------------------------
   Registradores de I/O (offset relativo a 0x04000000, sempre par)
   -------------------------------------------------------------------------- */

static uint16_t io_ler16(uint32_t off) {
    off &= 0x3FE;

    if (off <= 0x006) {
        return ppu_ler_registador(0x04000000u + off);
    }
    if (off >= 0x0B0 && off <= 0x0DE) {
        return gba_dma_ler16(off);
    }
    if (off >= 0x100 && off <= 0x10E) {
        return gba_timers_ler16(0x04000000u + off);
    }
    if (off == 0x130) {
        return gba_controles_obter_estado() & 0x03FF;
    }
    /* FIFOs de som são somente escrita */
    if (off >= 0x0A0 && off <= 0x0A6) {
        return 0;
    }
    /* PSG: só alguns bits de cada registrador são legíveis (comprimento e frequência não são) */
    if (off >= PSG_REG_INICIO && off <= 0x080) {
        return (uint16_t)(gba_io_ler_cru16(off) & gba_psg_mascara_leitura(off));
    }
    if (off == 0x084) {                       /* SOUNDCNT_X: bit 7 = ligado; bits 0-3 = canais tocando */
        return (uint16_t)((gba_io_ler_cru16(off) & 0x80) | gba_psg_status());
    }
    if (off >= PSG_WAVE_INICIO && off <= PSG_WAVE_FIM) {
        return gba_psg_wave_ler16(off);
    }
    return gba_io_ler_cru16(off);
}

/* Escrita em registrador do PSG (0x60-0x80). `bytes`: bit 0 = byte baixo, bit 1 = byte alto. */
static void psg_escrever(uint32_t off, uint16_t valor, unsigned bytes) {
    if (!gba_psg_ligado()) return;                     /* com o som desligado os registradores ficam bloqueados */
    gba_io_escrever_cru16(off, (uint16_t)(valor & gba_psg_mascara_escrita(off)));
    if (off <= PSG_REG_FIM) gba_psg_registrador_escrito(off, valor, bytes);
}

/* SOUNDCNT_X: só o bit 7 é gravável. Desligar zera os registradores 0x60-0x81 e para os canais. */
static void soundcnt_x_escrever(uint16_t valor) {
    int ligar = (valor >> 7) & 1;
    if (!ligar) {
        for (uint32_t o = PSG_REG_INICIO; o <= 0x080; o += 2) gba_io_escrever_cru16(o, 0);
    }
    gba_psg_mestre(ligar);
    gba_io_escrever_cru16(0x084, (uint16_t)(valor & 0x80));
}

static void io_escrever16(uint32_t off, uint16_t valor) {
    off &= 0x3FE;

    if (off <= 0x006) {
        gba_io_escrever_cru16(off, valor);
        ppu_escrever_registador(0x04000000u + off, valor);
        return;
    }

    /* Som: FIFO A (0x0A0) e FIFO B (0x0A4) recebem 2 amostras por escrita de 16 bits */
    if (off >= 0x0A0 && off <= 0x0A6) {
        int fifo = (off < 0x0A4) ? 0 : 1;
        gba_sintetizador_escrever_fifo(fifo, (int8_t)(valor & 0xFF));
        gba_sintetizador_escrever_fifo(fifo, (int8_t)(valor >> 8));
        return;
    }
    if (off >= PSG_REG_INICIO && off <= 0x080) {
        psg_escrever(off, valor, 3);
        return;
    }
    if (off == 0x084) {
        soundcnt_x_escrever(valor);
        return;
    }
    if (off >= PSG_WAVE_INICIO && off <= PSG_WAVE_FIM) {
        gba_psg_wave_escrever16(off, valor);
        return;
    }
    if (off == 0x082) { /* SOUNDCNT_H */
        gba_io_escrever_cru16(off, (uint16_t)(valor & ~((1u << 11) | (1u << 15))));
        if (valor & (1u << 11)) gba_sintetizador_resetar_fifo(0);
        if (valor & (1u << 15)) gba_sintetizador_resetar_fifo(1);
        return;
    }

    if (off >= 0x0B0 && off <= 0x0DE) {
        gba_io_escrever_cru16(off, valor);
        gba_dma_escrever16(off, valor);
        return;
    }
    if (off >= 0x100 && off <= 0x10E) {
        gba_io_escrever_cru16(off, valor);
        gba_timers_escrever16(0x04000000u + off, valor);
        return;
    }

    /* Controle de interrupções */
    if (off == 0x202) { /* IF: escrever 1 limpa o bit */
        gba_irq_reconhecer(valor);
        return;
    }
    if (off == 0x208) { /* IME */
        gba_io_escrever_cru16(off, (uint16_t)(valor & 1));
        return;
    }

    if (off == 0x130) { /* KEYINPUT é somente leitura */
        return;
    }

    /* 0x300 (POSTFLG/HALTCNT): o jogo só dispara HALT por escrita de byte em 0x301,
       tratada em io_escrever8(). Uma escrita de 16 bits aqui só guarda o valor. */
    gba_io_escrever_cru16(off, valor);
}

static uint8_t io_ler8(uint32_t off) {
    uint16_t v = io_ler16(off & ~1u);
    return (uint8_t)((off & 1) ? (v >> 8) : (v & 0xFF));
}

static void io_escrever8(uint32_t off, uint8_t valor) {
    off &= 0x3FF;

    if (off == 0x301) { /* HALTCNT: bit 7 = 0 -> HALT, 1 -> STOP (tratado como HALT) */
        io_regs[off] = valor;
        cpu_parar();
        return;
    }

    /* FIFOs de som aceitam escrita de bytes (cada byte é uma amostra) */
    if (off >= 0x0A0 && off <= 0x0A7) {
        gba_sintetizador_escrever_fifo((off < 0x0A4) ? 0 : 1, (int8_t)valor);
        return;
    }

    /* RAM de onda: cada byte vai direto ao banco que a CPU enxerga */
    if (off >= PSG_WAVE_INICIO && off <= PSG_WAVE_FIM) {
        gba_psg_wave_escrever8(off, valor);
        return;
    }

    /* Escrita de byte em registrador de 16 bits: lê o valor cru, troca o byte e regrava */
    uint32_t par = off & ~1u;
    uint16_t atual = gba_io_ler_cru16(par);
    uint16_t novo = (off & 1) ? (uint16_t)((atual & 0x00FF) | ((uint16_t)valor << 8))
                              : (uint16_t)((atual & 0xFF00) | valor);

    /* IF: escrita de byte também é "escrever 1 para limpar" apenas nos bits escritos */
    if (par == 0x202) {
        gba_irq_reconhecer((uint16_t)((off & 1) ? ((uint16_t)valor << 8) : valor));
        return;
    }
    if (par >= PSG_REG_INICIO && par <= 0x080) {      /* PSG: o hook precisa saber qual byte foi escrito */
        psg_escrever(par, novo, (off & 1) ? 2u : 1u);
        return;
    }
    io_escrever16(par, novo);
}

/* --------------------------------------------------------------------------
   Leitura
   -------------------------------------------------------------------------- */

uint8_t gba_memoria_ler8(uint32_t endereco) {
    switch (endereco >> 24) {
        case 0x00: return (endereco < 0x4000) ? bios[endereco] : 0;
        case 0x02: return ewram[endereco & 0x3FFFF];
        case 0x03: return iwram[endereco & 0x7FFF];
        case 0x04: return ((endereco & 0xFFFFFF) < 0x400) ? io_ler8(endereco & 0x3FF) : 0;
        case 0x05: return gba_paleta[endereco & 0x3FF];
        case 0x06: return vram_do_gba[vram_offset(endereco)];
        case 0x07: return gba_oam[endereco & 0x3FF];
        case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x0C: case 0x0D:
            return rom_do_jogo[endereco & (GBA_ROM_MAX - 1)];
        case 0x0E: case 0x0F:
            return sram_do_gba[endereco & (GBA_SRAM_TAM - 1)];
        default:   return 0;
    }
}

uint16_t gba_memoria_ler16(uint32_t endereco) {
    endereco &= ~1u;
    if ((endereco >> 24) == 0x04) {
        return ((endereco & 0xFFFFFF) < 0x400) ? io_ler16(endereco & 0x3FF) : 0;
    }
    return (uint16_t)(gba_memoria_ler8(endereco) |
                      (gba_memoria_ler8(endereco + 1) << 8));
}

uint32_t gba_memoria_ler32(uint32_t endereco) {
    endereco &= ~3u;
    uint16_t low = gba_memoria_ler16(endereco);
    uint16_t high = gba_memoria_ler16(endereco + 2);
    return ((uint32_t)high << 16) | low;
}

/* --------------------------------------------------------------------------
   Escrita
   -------------------------------------------------------------------------- */

void gba_memoria_escrever8(uint32_t endereco, uint8_t valor) {
    switch (endereco >> 24) {
        case 0x02: ewram[endereco & 0x3FFFF] = valor; return;
        case 0x03: iwram[endereco & 0x7FFF] = valor; return;
        case 0x04:
            if ((endereco & 0xFFFFFF) < 0x400) io_escrever8(endereco & 0x3FF, valor);
            return;
        case 0x05: {
            /* Escrita de byte na paleta duplica o byte nas duas metades */
            uint32_t off = endereco & 0x3FE;
            gba_paleta[off] = valor;
            gba_paleta[off + 1] = valor;
            return;
        }
        case 0x06: {
            /* Escrita de byte na VRAM de BG duplica o byte; na área de OBJ é ignorada */
            uint32_t off = vram_offset(endereco);
            uint32_t limite_bg = ((gba_io_ler_cru16(0) & 7) >= 3) ? 0x14000u : 0x10000u;
            if (off < limite_bg) {
                off &= ~1u;
                vram_do_gba[off] = valor;
                vram_do_gba[off + 1] = valor;
            }
            return;
        }
        case 0x07: return; /* byte em OAM é ignorado */
        case 0x0E: case 0x0F:
            sram_do_gba[endereco & (GBA_SRAM_TAM - 1)] = valor;
            return;
        default: return;   /* BIOS e ROM são somente leitura */
    }
}

void gba_memoria_escrever16(uint32_t endereco, uint16_t valor) {
    endereco &= ~1u;
    switch (endereco >> 24) {
        case 0x02: {
            uint32_t o = endereco & 0x3FFFF;
            ewram[o] = (uint8_t)valor; ewram[o + 1] = (uint8_t)(valor >> 8);
            return;
        }
        case 0x03: {
            uint32_t o = endereco & 0x7FFF;
            iwram[o] = (uint8_t)valor; iwram[o + 1] = (uint8_t)(valor >> 8);
            return;
        }
        case 0x04:
            if ((endereco & 0xFFFFFF) < 0x400) io_escrever16(endereco & 0x3FF, valor);
            return;
        case 0x05: {
            uint32_t o = endereco & 0x3FF;
            gba_paleta[o] = (uint8_t)valor; gba_paleta[o + 1] = (uint8_t)(valor >> 8);
            return;
        }
        case 0x06: {
            uint32_t o = vram_offset(endereco);
            vram_do_gba[o] = (uint8_t)valor; vram_do_gba[o + 1] = (uint8_t)(valor >> 8);
            return;
        }
        case 0x07: {
            uint32_t o = endereco & 0x3FF;
            gba_oam[o] = (uint8_t)valor; gba_oam[o + 1] = (uint8_t)(valor >> 8);
            return;
        }
        case 0x0E: case 0x0F:
            sram_do_gba[endereco & (GBA_SRAM_TAM - 1)] = (uint8_t)valor;
            return;
        default: return;
    }
}

void gba_memoria_escrever32(uint32_t endereco, uint32_t valor) {
    endereco &= ~3u;
    gba_memoria_escrever16(endereco, (uint16_t)(valor & 0xFFFF));
    gba_memoria_escrever16(endereco + 2, (uint16_t)(valor >> 16));
}
