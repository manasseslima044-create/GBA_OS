/* =========================================================================
   GBA_OS - Sistema Operacional em Metal Puro para TCL L5 (5033TP)
   Módulo: gba_sintetizador.h (Sintetizador de áudio: Direct Sound + PSG)

   Emula os dois canais Direct Sound (FIFO A e FIFO B, 32 bytes cada) e os quatro
   canais PSG (veja gba_psg.h). Um sample é consumido do FIFO a cada estouro do timer
   escolhido em SOUNDCNT_H; quando o FIFO esvazia até a metade, pede um DMA especial
   para reabastecê-lo. A saída estéreo (16 bits) é gerada a 32768 Hz por
   gba_sintetizador_atualizar(), independente dos timers.
   Limitação: os bits de taxa de amostragem de SOUNDBIAS são ignorados (sempre 32768 Hz).
   ========================================================================= */

#ifndef GBA_SINTETIZADOR_H
#define GBA_SINTETIZADOR_H

#include <stdint.h>

#define REG_SOUNDCNT_H  0x04000082
#define REG_SOUNDCNT_X  0x04000084

/* Taxa de saída: 16.777.216 Hz / 512 ciclos = 32768 amostras por segundo */
#define GBA_SOM_CICLOS_POR_AMOSTRA 512u

/* Inicializa as estruturas e os buffers FIFO de som */
void gba_sintetizador_init(void);

/* Insere uma amostra de 8 bits assinada (PCM) no FIFO: 0 = canal A, 1 = canal B */
void gba_sintetizador_escrever_fifo(int fifo, int8_t amostra);

/* Atalho para o canal A (mantido por compatibilidade) */
void gba_sintetizador_escrever_fifo_a(int8_t amostra);

/* Esvazia o FIFO (bit de reset do SOUNDCNT_H) */
void gba_sintetizador_resetar_fifo(int fifo);

/* Chamado pelos timers 0 e 1 quando estouram: consome uma amostra do FIFO do canal
   que usa esse timer e pede DMA se o FIFO esvaziou até a metade. Não envia áudio. */
void gba_sintetizador_timer_estouro(int timer);

/* Avança o tempo do som: a cada 512 ciclos acumulados, avança o PSG e envia uma amostra
   estéreo de 16 bits (Direct Sound + PSG) ao driver. Nada é enviado com o master enable
   (SOUNDCNT_X bit 7) desligado. Chame com o delta de ciclos de cada passo da CPU. */
void gba_sintetizador_atualizar(uint32_t ciclos);

#endif /* GBA_SINTETIZADOR_H */
