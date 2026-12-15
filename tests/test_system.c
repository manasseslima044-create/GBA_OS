/* Teste de sistema: executa tests/asm/system.S no emulador, com o mesmo escalonamento
   por linha/quadro do main.c (PPU, HBlank, timers, DMA, IRQ), e confere a tabela de
   resultados que o programa grava em EWRAM.

   O QEMU não tem o BIOS do GBA, então estes casos (SWI via HLE, IRQ pelo tratador do
   BIOS, HALT, SoftReset) só podem ser conferidos contra valores calculados à mão a
   partir da documentação do ARM7TDMI / GBATEK. */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include "cpu_arm.h"
#include "cpu_memoria.h"
#include "ppu.h"
#include "gba_dma.h"
#include "gba_timers.h"
#include "gba_sintetizador.h"

#define RES_BASE        0x02000000u
#define SENTINELA_ADDR  0x02001FF0u
#define SENTINELA_VALOR 0x0000600Du

typedef struct { uint32_t esperado; const char* nome; } Esperado_t;

static const Esperado_t esperado[] = {
    { 0x11223344u, "SWP devolve o valor antigo" },
    { 0xAABBCCDDu, "SWP grava o novo valor" },
    { 0x000000DDu, "SWPB devolve o byte antigo" },
    { 0xAABBCC55u, "SWPB grava só um byte" },
    { 0x11443322u, "LDR desalinhado (+1) rotaciona 8" },
    { 0x22114433u, "LDR desalinhado (+2) rotaciona 16" },
    { 0x33221144u, "LDR desalinhado (+3) rotaciona 24" },
    { 0x11000022u, "LDRH desalinhado rotaciona 8" },
    { 0x00000022u, "LDRSH desalinhado vira LDRSB" },
    { 0xFFFFFFF2u, "LDRSH desalinhado com sinal" },
    { 0xDEADBEEFu, "STR desalinhado grava na palavra alinhada" },
    { 0xBEEFBEEFu, "STRH desalinhado grava na meia-palavra alinhada" },
    { 12u,         "PC com deslocamento por registrador vale +12" },
    { 0x77u,       "LDR PC" },
    { 0x03007FA0u, "SP do modo IRQ" },
    { 0x03007FE0u, "SP do modo SVC" },
    { 0x88u,       "r8 do FIQ" },
    { 0x1234u,     "r8 do System intacto (banco do FIQ)" },
    { 0x1Fu,       "modo System" },
    { 14u,         "SWI Div: quociente" },
    { 2u,          "SWI Div: resto" },
    { 14u,         "SWI Div: |quociente|" },
    { 0xFFFFFFF2u, "SWI Div negativo: quociente" },
    { 0xFFFFFFFEu, "SWI Div negativo: resto" },
    { 14u,         "SWI Div negativo: |quociente|" },
    { 14u,         "SWI DivArm: quociente" },
    { 2u,          "SWI DivArm: resto" },
    { 1000u,       "SWI Sqrt(1000000)" },
    { 9u,          "SWI Sqrt(99)" },
    { 0xFFFFu,     "SWI Sqrt(0xFFFFFFFF)" },
    { 1u, "CpuSet cópia [0]" }, { 2u, "CpuSet cópia [1]" },
    { 3u, "CpuSet cópia [2]" }, { 4u, "CpuSet cópia [3]" },
    { 0xABCDABCDu, "CpuSet preenchimento 16 bits" },
    { 0x0000ABCDu, "CpuSet preenchimento 16 bits (terceira)" },
    { 0u,          "CpuSet não passa da contagem" },
    { 0xDEADBEEFu, "CpuFastSet arredonda para 8 palavras" },
    { 0u,          "CpuFastSet não passa de 8 palavras" },
    { 0x44434241u, "LZ77 WRAM [0]" }, { 0x44434241u, "LZ77 WRAM [1]" }, { 0x44434241u, "LZ77 WRAM [2]" },
    { 0x44434241u, "LZ77 VRAM [0]" }, { 0x44434241u, "LZ77 VRAM [1]" }, { 0x44434241u, "LZ77 VRAM [2]" },
    { 0x41414141u, "LZ77 cópia sobreposta [0]" }, { 0x41414141u, "LZ77 cópia sobreposta [1]" },
    { 0x58585858u, "RLE WRAM [0]" }, { 0x575A5958u, "RLE WRAM [1]" },
    { 0x58585858u, "RLE VRAM [0]" }, { 0x575A5958u, "RLE VRAM [1]" },
    { 0u,          "RegisterRamReset limpa IWRAM" },
    { 0u,          "RegisterRamReset limpa a paleta" },
    { 3u,          "3 IRQs de V-Blank em 3 VBlankIntrWait" },
    { 0x2222u,     "r2 preservado pelo tratador do BIOS" },
    { 0x3333u,     "r3 preservado pelo tratador do BIOS" },
    { 0xCCCCu,     "r12 preservado pelo tratador do BIOS" },
    { 0x1Fu,       "voltou a System com IRQs liberadas" },
    { 1u,          "IRQ de timer acorda o HALT" },
    { 14u,         "SWI Div em Thumb: quociente" },
    { 2u,          "SWI Div em Thumb: resto" },
    { 0x42u,       "POP {PC} permanece em Thumb (ARMv4T)" },
    { 600u,        "laço Thumb completo apesar dos IRQs" },
    { 0x55u,       "r4 preservado no IRQ em Thumb" },
    { 0x66u,       "r5 preservado no IRQ em Thumb" },
    { 1u,          "ao menos 2 IRQs dentro do laço Thumb" },
    { 0x1Fu,       "apos SoftReset: System, IRQs liberadas" },
    { 0x03007F00u, "apos SoftReset: SP" },
    { 0u,          "SoftReset limpa 0x03007E00.." },
    { 0u,          "SoftReset limpa o ponteiro do tratador" },
    { 0x1234u,     "SoftReset preserva IWRAM fora da área" },
};
#define N_ESPERADO ((int)(sizeof(esperado) / sizeof(esperado[0])))

static uint8_t buffer_tela[GBA_LARGURA_TELA * GBA_ALTURA_TELA * 3];

static void executar_ate(uint32_t* ciclos_da_linha, uint32_t limite) {
    while (*ciclos_da_linha < limite) {
        uint32_t c = cpu_executar_passo();
        *ciclos_da_linha += c;
        gba_timers_atualizar(c);
    }
}

int main(int argc, char** argv) {
    if (argc < 2) { fprintf(stderr, "uso: %s system.bin\n", argv[0]); return 2; }
    FILE* f = fopen(argv[1], "rb");
    if (!f) { perror("fopen"); return 2; }
    static uint8_t rom[GBA_ROM_MAX];
    size_t n = fread(rom, 1, sizeof(rom), f);
    fclose(f);

    gba_memoria_reset();
    gba_rom_carregar(rom, (uint32_t)n);
    cpu_arm_reset();
    ppu_init();
    gba_dma_init();
    gba_timers_init();
    gba_sintetizador_init();

    int quadros = 0;
    while (gba_memoria_ler32(SENTINELA_ADDR) != SENTINELA_VALOR && quadros < 300) {
        for (int linha = 0; linha < 228; linha++) {
            ppu_renderizar_linha(linha, buffer_tela);
            uint32_t ciclos = 0;
            executar_ate(&ciclos, 960);
            ppu_hblank(linha);
            executar_ate(&ciclos, 1232);
        }
        quadros++;
    }

    int falhas = 0;
    if (gba_memoria_ler32(SENTINELA_ADDR) != SENTINELA_VALOR) {
        printf("FALHA: o programa não terminou em %d quadros (PC=%08x)\n",
               quadros, cpu.registradores[15]);
        falhas++;
    }

    uint32_t fim = RES_BASE + 4u * (uint32_t)N_ESPERADO;
    if (cpu.registradores[10] != fim) {
        printf("FALHA: o programa gravou %u resultados, esperados %d\n",
               (unsigned)((cpu.registradores[10] - RES_BASE) / 4), N_ESPERADO);
        falhas++;
    }

    for (int i = 0; i < N_ESPERADO; i++) {
        uint32_t obtido = gba_memoria_ler32(RES_BASE + 4u * (uint32_t)i);
        if (obtido != esperado[i].esperado) {
            printf("FALHA #%d (%s): esperado %08x, obtido %08x\n",
                   i + 1, esperado[i].nome, esperado[i].esperado, obtido);
            falhas++;
        }
    }

    printf("test_system: %d verificações, %d falhas (%d quadros)\n", N_ESPERADO, falhas, quadros);
    return falhas ? 1 : 0;
}
