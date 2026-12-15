#ifndef GBA_IRQ_H
#define GBA_IRQ_H

#include <stdint.h>

/* Registradores de interrupção do GBA */
#define REG_IE    0x04000200   /* Interrupt Enable */
#define REG_IF    0x04000202   /* Interrupt Flags (escrever 1 limpa o bit) */
#define REG_IME   0x04000208   /* Interrupt Master Enable (bit 0) */

/* Bits de IE/IF */
#define GBA_IRQ_VBLANK   (1u << 0)
#define GBA_IRQ_HBLANK   (1u << 1)
#define GBA_IRQ_VCOUNT   (1u << 2)
#define GBA_IRQ_TIMER0   (1u << 3)
#define GBA_IRQ_TIMER1   (1u << 4)
#define GBA_IRQ_TIMER2   (1u << 5)
#define GBA_IRQ_TIMER3   (1u << 6)
#define GBA_IRQ_DMA0     (1u << 8)
#define GBA_IRQ_DMA1     (1u << 9)
#define GBA_IRQ_DMA2     (1u << 10)
#define GBA_IRQ_DMA3     (1u << 11)
#define GBA_IRQ_KEYPAD   (1u << 12)

/* Levanta flags de interrupção (chamado pela PPU, timers e DMA) */
void gba_irq_solicitar(uint16_t mascara);

/* Escrita no registrador IF: cada bit 1 limpa a flag correspondente */
void gba_irq_reconhecer(uint16_t mascara);

/* Existe alguma interrupção habilitada em IE e sinalizada em IF? (acorda o HALT) */
int gba_irq_pendente(void);

/* A CPU deve entrar em IRQ agora? (IME = 1 e há interrupção pendente) */
int gba_irq_disparavel(void);

#endif
