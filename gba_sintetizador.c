/* =========================================================================
   GBA_OS - Sistema Operacional em Metal Puro para TCL L5 (5033TP)
   Módulo: gba_sintetizador.c (Mixagem dos canais Direct Sound e PSG)

   A saída é gerada a taxa fixa de 32768 Hz (um estéreo de 16 bits a cada 512 ciclos),
   como no hardware: os estouros dos timers só consomem o FIFO e pedem DMA; a mixagem
   usa a última amostra de cada FIFO somada à saída atual do PSG.
   ========================================================================= */

#include "gba_sintetizador.h"
#include "gba_psg.h"
#include "gba_dma.h"
#include "cpu_memoria.h"
#include "som.h" /* Interface com o driver de som físico do TCL L5 */
#include <stdint.h>

#define FIFO_TAM 32

typedef struct {
    int8_t dados[FIFO_TAM];
    uint8_t leitura;
    uint8_t escrita;
    uint8_t contagem;
    int8_t ultima;         /* última amostra entregue (mantida enquanto o FIFO estiver vazio) */
} Fifo_t;

static Fifo_t fifos[2];
static uint32_t ciclos_acumulados;       /* ciclos desde a última amostra de saída */

static void fifo_resetar(Fifo_t* f) {
    f->leitura = 0;
    f->escrita = 0;
    f->contagem = 0;
    f->ultima = 0;
    for (int i = 0; i < FIFO_TAM; i++) f->dados[i] = 0;
}

void gba_sintetizador_init(void) {
    fifo_resetar(&fifos[0]);
    fifo_resetar(&fifos[1]);
    ciclos_acumulados = 0;
    gba_psg_init();
}

void gba_sintetizador_resetar_fifo(int fifo) {
    fifo_resetar(&fifos[fifo ? 1 : 0]);
}

void gba_sintetizador_escrever_fifo(int fifo, int8_t amostra) {
    Fifo_t* f = &fifos[fifo ? 1 : 0];
    if (f->contagem >= FIFO_TAM) return;       /* FIFO cheio: descarta */
    f->dados[f->escrita] = amostra;
    f->escrita = (uint8_t)((f->escrita + 1) & (FIFO_TAM - 1)); /* máscara para buffer circular de 32 posições */
    f->contagem++;
}

void gba_sintetizador_escrever_fifo_a(int8_t amostra) {
    gba_sintetizador_escrever_fifo(0, amostra);
}

static int16_t limitar16(int32_t v) {
    if (v > 32767) return 32767;
    if (v < -32768) return -32768;
    return (int16_t)v;
}

void gba_sintetizador_timer_estouro(int timer) {
    uint16_t soundcnt_h = gba_io_ler_cru16(REG_SOUNDCNT_H & 0x3FF);

    for (int f = 0; f < 2; f++) {
        int timer_do_canal = (soundcnt_h >> (f ? 14 : 10)) & 1;
        if (timer_do_canal != timer) continue;

        Fifo_t* fifo = &fifos[f];
        if (fifo->contagem > 0) {
            fifo->ultima = fifo->dados[fifo->leitura];
            fifo->leitura = (uint8_t)((fifo->leitura + 1) & (FIFO_TAM - 1));
            fifo->contagem--;
        }

        if (fifo->contagem <= 16) gba_dma_fifo(f);   /* pede mais 16 bytes via DMA especial */
    }
}

/* Mistura Direct Sound + PSG e envia uma amostra estéreo ao driver */
static void emitir_amostra(void) {
    uint16_t soundcnt_h = gba_io_ler_cru16(REG_SOUNDCNT_H & 0x3FF);

    /* O Direct Sound é de 8 bits assinado (-128 a 127). Expandimos para 16 bits e
       aplicamos o volume do canal (bit 2/3 de SOUNDCNT_H: 0 = 50%, 1 = 100%). */
    int32_t a = (int32_t)fifos[0].ultima * ((soundcnt_h & (1u << 2)) ? 256 : 128);
    int32_t b = (int32_t)fifos[1].ultima * ((soundcnt_h & (1u << 3)) ? 256 : 128);

    int32_t esquerda = 0;
    int32_t direita = 0;
    if (soundcnt_h & (1u << 9))  esquerda += a;     /* canal A -> esquerda */
    if (soundcnt_h & (1u << 8))  direita += a;      /* canal A -> direita */
    if (soundcnt_h & (1u << 13)) esquerda += b;     /* canal B -> esquerda */
    if (soundcnt_h & (1u << 12)) direita += b;      /* canal B -> direita */

    gba_psg_misturar(&esquerda, &direita);

    som_escrever_amostra_estereo(limitar16(esquerda), limitar16(direita));
}

void gba_sintetizador_atualizar(uint32_t ciclos) {
    ciclos_acumulados += ciclos;
    while (ciclos_acumulados >= GBA_SOM_CICLOS_POR_AMOSTRA) {
        ciclos_acumulados -= GBA_SOM_CICLOS_POR_AMOSTRA;
        if (!gba_psg_ligado()) continue;            /* som desligado (master enable): nada é enviado */
        gba_psg_avancar(GBA_SOM_CICLOS_POR_AMOSTRA);
        emitir_amostra();
    }
}
