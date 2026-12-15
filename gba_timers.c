#include "gba_timers.h"
#include "gba_irq.h"
#include "gba_sintetizador.h"

static GBA_Timer_t timers[4];

static void avancar_timer(int i, uint32_t ticks);

void gba_timers_init(void) {
    for (int i = 0; i < 4; i++) {
        timers[i].valor_inicial = 0;
        timers[i].contador_atual = 0;
        timers[i].controle = 0;
        timers[i].ativo = 0;
        timers[i].frequencia_shift = 0;
        timers[i].acumulador_ciclos = 0;
    }
}

/* Estouro do timer i: recarrega, levanta IRQ, alimenta o som e propaga em cascata */
static void timer_estourou(int i) {
    if (timers[i].controle & (1u << 6)) {
        gba_irq_solicitar((uint16_t)(GBA_IRQ_TIMER0 << i));
    }
    if (i == 0 || i == 1) {
        gba_sintetizador_timer_estouro(i);
    }
    if (i < 3 && timers[i + 1].ativo && (timers[i + 1].controle & (1u << 2))) {
        avancar_timer(i + 1, 1);
    }
}

static void avancar_timer(int i, uint32_t ticks) {
    GBA_Timer_t* t = &timers[i];
    t->contador_atual += ticks;

    /* O timer tem 16 bits: ao passar de 0xFFFF recomeça do valor de recarga */
    while (t->contador_atual > 0xFFFF) {
        t->contador_atual = t->contador_atual - 0x10000u + t->valor_inicial;
        timer_estourou(i);
    }
}

void gba_timers_atualizar(uint32_t ciclos_passados) {
    for (int i = 0; i < 4; i++) {
        GBA_Timer_t* t = &timers[i];
        if (!t->ativo) continue;
        if (i > 0 && (t->controle & (1u << 2))) continue;   /* modo cascata: só conta no estouro do anterior */

        /* O prescaler pode ser maior que os ciclos de uma instrução, então a fração sobra no acumulador */
        t->acumulador_ciclos += ciclos_passados;
        uint32_t ticks = t->acumulador_ciclos >> t->frequencia_shift;
        t->acumulador_ciclos &= (1u << t->frequencia_shift) - 1u;
        if (ticks) avancar_timer(i, ticks);
    }
}

uint16_t gba_timers_ler16(uint32_t endereco) {
    if (endereco < REG_TM0CNT_L || endereco >= REG_TM0CNT_L + 16) return 0;
    uint32_t timer_idx = (endereco - REG_TM0CNT_L) / 4;

    if ((endereco & 2) == 0) {
        return (uint16_t)timers[timer_idx].contador_atual;
    }
    return timers[timer_idx].controle;
}

void gba_timers_escrever16(uint32_t endereco, uint16_t valor) {
    if (endereco < REG_TM0CNT_L || endereco >= REG_TM0CNT_L + 16) return;
    uint32_t timer_idx = (endereco - REG_TM0CNT_L) / 4;
    GBA_Timer_t* t = &timers[timer_idx];

    if ((endereco & 2) == 0) {
        t->valor_inicial = valor;           /* escrever aqui só muda a recarga, não o contador */
        return;
    }

    uint8_t estava_ativo = t->ativo;
    t->controle = (uint16_t)(valor & 0x00C7);
    t->ativo = (valor >> 7) & 1;

    /* Divisor de frequência (prescaler) */
    switch (valor & 0x3) {
        case 0: t->frequencia_shift = 0; break;    /* clock / 1 */
        case 1: t->frequencia_shift = 6; break;    /* clock / 64 */
        case 2: t->frequencia_shift = 8; break;    /* clock / 256 */
        default: t->frequencia_shift = 10; break;  /* clock / 1024 */
    }

    /* O contador só é recarregado na transição desligado -> ligado */
    if (t->ativo && !estava_ativo) {
        t->contador_atual = t->valor_inicial;
        t->acumulador_ciclos = 0;
    }
}
