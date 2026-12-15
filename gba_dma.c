#include "gba_dma.h"
#include "cpu_memoria.h"
#include "gba_irq.h"
#include <stdint.h>

#define DMA_BASE         0x0B0
#define DMA_CANAL_TAM    12

#define FIFO_A_ENDERECO  0x040000A0u
#define FIFO_B_ENDERECO  0x040000A4u

typedef struct {
    uint32_t src;     /* endereço interno de origem (já mascarado) */
    uint32_t dst;     /* endereço interno de destino */
    uint32_t count;   /* unidades restantes */
    uint16_t ctrl;    /* DMAxCNT_H */
} Canal_t;

static Canal_t canais[4];

static uint32_t ler_endereco_cru(int n, int dst) {
    uint32_t base = DMA_BASE + (uint32_t)n * DMA_CANAL_TAM + (dst ? 4u : 0u);
    return (uint32_t)gba_io_ler_cru16(base) | ((uint32_t)gba_io_ler_cru16(base + 2) << 16);
}

static uint32_t ler_contagem_cru(int n) {
    uint32_t c = gba_io_ler_cru16(DMA_BASE + (uint32_t)n * DMA_CANAL_TAM + 8);
    if (n != 3) c &= 0x3FFF;
    if (c == 0) c = (n == 3) ? 0x10000u : 0x4000u;
    return c;
}

static uint32_t mascarar_src(int n, uint32_t a) {
    return a & ((n == 0) ? 0x07FFFFFFu : 0x0FFFFFFFu);
}

static uint32_t mascarar_dst(int n, uint32_t a) {
    return a & ((n == 3) ? 0x0FFFFFFFu : 0x07FFFFFFu);
}

static void carregar_canal(int n) {
    Canal_t* c = &canais[n];
    c->src = mascarar_src(n, ler_endereco_cru(n, 0));
    c->dst = mascarar_dst(n, ler_endereco_cru(n, 1));
    c->count = ler_contagem_cru(n);
}

static void executar_canal(int n, int modo_fifo) {
    Canal_t* c = &canais[n];
    uint16_t ctrl = c->ctrl;

    int tam32    = (ctrl >> 10) & 1;
    int dst_ctrl = (ctrl >> 5) & 3;   /* 0 inc, 1 dec, 2 fixo, 3 inc+recarrega */
    int src_ctrl = (ctrl >> 7) & 3;   /* 0 inc, 1 dec, 2 fixo, 3 proibido (= inc) */
    uint32_t qtd = c->count;

    if (modo_fifo) { /* DMA especial de som: sempre 4 palavras de 32 bits, destino fixo */
        qtd = 4;
        tam32 = 1;
        dst_ctrl = 2;
    }

    int32_t passo = tam32 ? 4 : 2;

    for (uint32_t i = 0; i < qtd; i++) {
        if (tam32) {
            gba_memoria_escrever32(c->dst, gba_memoria_ler32(c->src));
        } else {
            gba_memoria_escrever16(c->dst, gba_memoria_ler16(c->src));
        }

        if (src_ctrl == 1) c->src -= (uint32_t)passo;
        else if (src_ctrl != 2) c->src += (uint32_t)passo;

        if (dst_ctrl == 1) c->dst -= (uint32_t)passo;
        else if (dst_ctrl != 2) c->dst += (uint32_t)passo;
    }

    if (ctrl & (1u << 14)) {
        gba_irq_solicitar((uint16_t)(GBA_IRQ_DMA0 << n));
    }

    int temporizacao = (ctrl >> 12) & 3;
    if ((ctrl & (1u << 9)) && temporizacao != 0) {
        /* Repetição: recarrega contagem (e destino, se pedido) e continua habilitado */
        if (!modo_fifo) c->count = ler_contagem_cru(n);
        if (dst_ctrl == 3) c->dst = mascarar_dst(n, ler_endereco_cru(n, 1));
    } else {
        c->ctrl &= (uint16_t)~0x8000u;
        gba_io_escrever_cru16(DMA_BASE + (uint32_t)n * DMA_CANAL_TAM + 10, c->ctrl);
    }
}

void gba_dma_init(void) {
    for (int i = 0; i < 4; i++) {
        canais[i].src = 0;
        canais[i].dst = 0;
        canais[i].count = 0;
        canais[i].ctrl = 0;
    }
}

uint16_t gba_dma_ler16(uint32_t offset) {
    if (offset < DMA_BASE) return 0;
    uint32_t rel = offset - DMA_BASE;
    uint32_t n = rel / DMA_CANAL_TAM;
    uint32_t reg = rel % DMA_CANAL_TAM;
    if (n > 3) return 0;
    /* Só DMAxCNT_H é legível; endereços e contagem são somente escrita */
    return (reg == 10) ? canais[n].ctrl : 0;
}

void gba_dma_escrever16(uint32_t offset, uint16_t valor) {
    if (offset < DMA_BASE) return;
    uint32_t rel = offset - DMA_BASE;
    uint32_t n = rel / DMA_CANAL_TAM;
    uint32_t reg = rel % DMA_CANAL_TAM;
    if (n > 3 || reg != 10) return; /* o valor cru já foi guardado por cpu_memoria.c */

    Canal_t* c = &canais[n];
    uint16_t antigo = c->ctrl;

    /* Somente DMA3 tem o bit 11 (Game Pak DRQ); nos demais é ignorado */
    if (n != 3) valor &= (uint16_t)~(1u << 11);
    c->ctrl = valor;

    if ((valor & 0x8000) && !(antigo & 0x8000)) {
        carregar_canal((int)n);
        if (((valor >> 12) & 3) == 0) {
            executar_canal((int)n, 0);
        }
    }
}

static void disparar(int temporizacao) {
    for (int n = 0; n < 4; n++) {
        if ((canais[n].ctrl & 0x8000) && (((canais[n].ctrl >> 12) & 3) == temporizacao)) {
            executar_canal(n, 0);
        }
    }
}

void gba_dma_vblank(void) { disparar(1); }
void gba_dma_hblank(void) { disparar(2); }

void gba_dma_fifo(int fifo) {
    uint32_t alvo = fifo ? FIFO_B_ENDERECO : FIFO_A_ENDERECO;
    for (int n = 1; n <= 2; n++) {
        if ((canais[n].ctrl & 0x8000) && (((canais[n].ctrl >> 12) & 3) == 3) &&
            (canais[n].dst & ~3u) == alvo) {
            executar_canal(n, 1);
        }
    }
}
