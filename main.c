/* Copyright (c) 2026 oticadiotica-sys. Todos os direitos reservados. Uso pessoal apenas. */

/* =========================================================================
   GBA_OS - Sistema Operacional em Metal Puro para TCL L5 (5033TP)
   Módulo: main.c (Loop Principal e Sincronização do Sistema)
   ========================================================================= */

#include "cpu_arm.h"
#include "cpu_memoria.h"
#include "ppu.h"
#include "gba_timers.h"
#include "gba_sintetizador.h"
#include "gba_dma.h"
#include "touch.h"
#include "power.h"
#include <stdint.h>

#ifdef GBA_OS_DRIVERS_TCL
#include "sdcard.h"
#endif

// Buffer de vídeo temporário para compor a imagem de saída para o ecrã do telemóvel (240x160 RGB)
static uint8_t buffer_tela_tcl[240 * 160 * 3];

// Drivers de baixo nível do TCL L5 (veja tcl_l5_stub.c)
extern void tcl_l5_inicializar_hardware(void);
extern void tcl_l5_enviar_buffer_tela(uint8_t* buffer);

// Temporização do GBA: 228 linhas por quadro (160 visíveis + 68 de V-Blank),
// cada linha com 1232 ciclos (960 de desenho + 272 de H-Blank)
#define LINHAS_POR_QUADRO   228
#define CICLOS_ATE_HBLANK   960
#define CICLOS_POR_LINHA    1232

// Executa a CPU até `limite` ciclos desta linha, mantendo os timers sincronizados
static uint32_t executar_ate(uint32_t ciclos_da_linha, uint32_t limite) {
    while (ciclos_da_linha < limite) {
        uint32_t ciclos = cpu_executar_passo();
        ciclos_da_linha += ciclos;
        gba_timers_atualizar(ciclos);   // sempre o DELTA do passo, nunca o total da linha
        gba_sintetizador_atualizar(ciclos);   // PSG + mixagem a 32768 Hz
    }
    return ciclos_da_linha;
}

int main(void) {
    // 1. Inicializa o hardware físico do telemóvel (Drivers de ecrã, som e botões)
    tcl_l5_inicializar_hardware();

    // 2. Inicializa todos os subsistemas emulados
    gba_memoria_reset();      // Zera RAM/VRAM/paleta/OAM e instala o BIOS HLE
    cpu_arm_reset();          // Zera registradores e aponta para 0x08000000
    ppu_init();               // Zera os registradores de vídeo
    gba_dma_init();           // Zera os 4 canais de DMA
    gba_timers_init();        // Configura os 4 temporizadores virtuais
    gba_sintetizador_init();  // Limpa os FIFOs de som e os canais PSG
    touch_inicializar();      // Zera o estado da tela de toque
    power_init();             // Inicializa o sistema de gerenciamento de energia

#ifdef GBA_OS_DRIVERS_TCL
    sdcard_carregar_jogo_e_save();   // Carrega a ROM e o save do cartão (driver ainda não verificado)
#endif

    // Loop principal de execução Bare-Metal
    while (1) {
        for (int linha = 0; linha < LINHAS_POR_QUADRO; linha++) {
            // Atualiza VCOUNT/V-Blank e renderiza os gráficos se estiver no período ativo
            ppu_renderizar_linha(linha, buffer_tela_tcl);

            // Executa as instruções da CPU equivalentes ao tempo de uma linha de varrimento
            uint32_t ciclos_da_linha = executar_ate(0, CICLOS_ATE_HBLANK);
            ppu_hblank(linha);
            executar_ate(ciclos_da_linha, CICLOS_POR_LINHA);
        }

        power_atualizar();
        touch_desenhar_interface(buffer_tela_tcl);
        tcl_l5_enviar_buffer_tela(buffer_tela_tcl);
    }
}
