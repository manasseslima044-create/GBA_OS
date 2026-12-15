/* Macros e utilidades comuns aos programas de teste do host (test_ppu_fx, test_psg, test_bios).
   Cada programa de teste inclui este arquivo uma única vez. */
#ifndef TESTE_H
#define TESTE_H

#include <stdio.h>
#include <stdint.h>

static int falhas = 0;
static int total = 0;

#define CHECK(cond) do { total++; if (!(cond)) { falhas++; \
    printf("  FALHOU %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

#define CHECK_EQ(a, b) do { total++; uint32_t _a = (uint32_t)(a), _b = (uint32_t)(b); \
    if (_a != _b) { falhas++; printf("  FALHOU %s:%d: %s = 0x%X, esperado 0x%X\n", \
                                     __FILE__, __LINE__, #a, _a, _b); } } while (0)

/* Compara com tolerância absoluta (valores inteiros com sinal) */
#define CHECK_NEAR(a, b, tol) do { total++; int32_t _a = (int32_t)(a), _b = (int32_t)(b); \
    int32_t _d = _a - _b; if (_d < 0) _d = -_d; \
    if (_d > (int32_t)(tol)) { falhas++; printf("  FALHOU %s:%d: %s = %d, esperado %d (+-%d)\n", \
                                                __FILE__, __LINE__, #a, _a, _b, (int)(tol)); } } while (0)

/* Expande um canal de 5 bits para 8 bits, como o compositor da PPU faz */
#define E5(v) ((((v) << 3) | ((v) >> 2)) & 0xFF)

/* Cor BGR555 a partir dos canais de 5 bits */
#define BGR(r, g, b) ((uint16_t)((r) | ((g) << 5) | ((b) << 10)))

#endif /* TESTE_H */
