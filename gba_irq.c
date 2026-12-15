#include "gba_irq.h"
#include "cpu_memoria.h"

#define OFF_IE   0x200
#define OFF_IF   0x202
#define OFF_IME  0x208

void gba_irq_solicitar(uint16_t mascara) {
    gba_io_escrever_cru16(OFF_IF, (uint16_t)(gba_io_ler_cru16(OFF_IF) | mascara));
}

void gba_irq_reconhecer(uint16_t mascara) {
    gba_io_escrever_cru16(OFF_IF, (uint16_t)(gba_io_ler_cru16(OFF_IF) & ~mascara));
}

int gba_irq_pendente(void) {
    return (gba_io_ler_cru16(OFF_IE) & gba_io_ler_cru16(OFF_IF) & 0x3FFF) != 0;
}

int gba_irq_disparavel(void) {
    return (gba_io_ler_cru16(OFF_IME) & 1) && gba_irq_pendente();
}
