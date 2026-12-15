#ifndef GBA_DMA_H
#define GBA_DMA_H

#include <stdint.h>

/* Canais DMA 0-3 do GBA (registradores em 0x040000B0-0x040000DE).
   Suporta transferência de 16/32 bits, endereços incrementando/decrementando/fixos,
   disparo imediato, em V-Blank, em H-Blank e "especial" (FIFO de som nos canais 1 e 2). */

void gba_dma_init(void);

/* Funções de ponte chamadas por cpu_memoria.c. `offset` é relativo a 0x04000000. */
uint16_t gba_dma_ler16(uint32_t offset);
void gba_dma_escrever16(uint32_t offset, uint16_t valor);

/* Gatilhos de temporização, chamados pela PPU / sintetizador */
void gba_dma_vblank(void);
void gba_dma_hblank(void);
void gba_dma_fifo(int fifo); /* 0 = FIFO A, 1 = FIFO B */

#endif
