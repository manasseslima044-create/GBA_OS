#ifndef GBA_TIMERS_H
#define GBA_TIMERS_H

#include <stdint.h>

/* Endereço base dos Registradores de Timer do GBA (4 timers, 4 bytes cada) */
#define REG_TM0CNT_L        0x04000100 /* Timer 0 - Valor Atual (leitura) / Recarga (escrita) */
#define REG_TM0CNT_H        0x04000102 /* Timer 0 - Controle */

typedef struct {
    uint16_t valor_inicial;      /* valor de recarga */
    uint32_t contador_atual;
    uint16_t controle;
    uint8_t ativo;
    uint16_t frequencia_shift;   /* prescaler: 0, 6, 8 ou 10 (divisor 1, 64, 256, 1024) */
    uint32_t acumulador_ciclos;  /* ciclos que ainda não completaram um tick do prescaler */
} GBA_Timer_t;

/* Inicializa os sub-sistemas de temporização */
void gba_timers_init(void);

/* Avança os timers. `ciclos_passados` é o número de ciclos de CPU decorridos DESDE A
   ÚLTIMA CHAMADA (não o total acumulado). */
void gba_timers_atualizar(uint32_t ciclos_passados);

/* Funções de leitura e escrita para o cpu_memoria.c (endereço completo, ex.: 0x04000102) */
uint16_t gba_timers_ler16(uint32_t endereco);
void gba_timers_escrever16(uint32_t endereco, uint16_t valor);

#endif /* GBA_TIMERS_H */
