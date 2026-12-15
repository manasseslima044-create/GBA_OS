/* =========================================================================
   GBA_OS - runtime.c
   Funções mínimas que o GCC pode exigir mesmo em modo -ffreestanding
   (cópia/zeragem de structs, loops convertidos em memset/memcpy etc.).
   Só entra no build bare-metal; nos testes do host usa-se a libc normal.
   ========================================================================= */

#include <stddef.h>
#include <stdint.h>

void* memcpy(void* destino, const void* origem, size_t n) {
    uint8_t* d = (uint8_t*)destino;
    const uint8_t* s = (const uint8_t*)origem;
    while (n--) *d++ = *s++;
    return destino;
}

void* memmove(void* destino, const void* origem, size_t n) {
    uint8_t* d = (uint8_t*)destino;
    const uint8_t* s = (const uint8_t*)origem;
    if (d == s || n == 0) return destino;
    if (d < s) {
        while (n--) *d++ = *s++;
    } else {
        d += n;
        s += n;
        while (n--) *--d = *--s;
    }
    return destino;
}

void* memset(void* destino, int valor, size_t n) {
    uint8_t* d = (uint8_t*)destino;
    while (n--) *d++ = (uint8_t)valor;
    return destino;
}

int memcmp(const void* a, const void* b, size_t n) {
    const uint8_t* pa = (const uint8_t*)a;
    const uint8_t* pb = (const uint8_t*)b;
    while (n--) {
        if (*pa != *pb) return (int)*pa - (int)*pb;
        pa++;
        pb++;
    }
    return 0;
}
