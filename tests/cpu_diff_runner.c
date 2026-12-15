/* Executa um binário de teste no emulador e despeja a tabela de resultados
   (uma palavra de 32 bits em hexadecimal por linha), no mesmo formato que o
   build de referência imprime no QEMU. */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include "cpu_arm.h"
#include "cpu_memoria.h"
#include "ppu.h"
#include "gba_dma.h"
#include "gba_timers.h"
#include "gba_sintetizador.h"

#define RES_BASE 0x02000000u

int main(int argc, char** argv) {
    if (argc < 2) { fprintf(stderr, "uso: %s programa.bin\n", argv[0]); return 2; }

    FILE* f = fopen(argv[1], "rb");
    if (!f) { perror("fopen"); return 2; }
    static uint8_t buf[GBA_ROM_MAX];
    size_t n = fread(buf, 1, sizeof(buf), f);
    fclose(f);

    gba_memoria_reset();
    gba_rom_carregar(buf, (uint32_t)n);
    cpu_arm_reset();
    ppu_init();
    gba_dma_init();
    gba_timers_init();
    gba_sintetizador_init();

    for (uint64_t passo = 0; passo < 400000000ull; passo++) {
        uint32_t pc = cpu.registradores[15];
        cpu_executar_passo();
        if (cpu.registradores[15] == pc && !cpu.halted) {
            /* "b ." => terminou */
            for (uint32_t a = RES_BASE; a < cpu.registradores[10]; a += 4) {
                printf("%08x\n", gba_memoria_ler32(a));
            }
            return 0;
        }
    }
    fprintf(stderr, "o programa não terminou\n");
    return 1;
}
