/* =========================================================================
   GBA_OS - Sistema Operacional em Metal Puro para TCL L5
   Arquivo de Gráficos: tela.c (Gerenciador da Tela)

   ATENÇÃO: os endereços abaixo são hipotéticos (não verificados no MT6739) e este
   driver só entra no build com `make DRIVERS_TCL=1`. Ele escreve ~1,8 MB a partir de
   REG_DISPLAY_BUFFER_TCL; num endereço errado isso corrompe memória do próprio OS.
   ========================================================================= */

#include "tela.h"

// Endereço físico (hipotético) do controlador de vídeo / framebuffer do TCL L5 (MediaTek)
#define REG_DISPLAY_CONTROL_TCL   ((volatile unsigned int*)0x40001000)
#define REG_DISPLAY_BUFFER_TCL    ((volatile unsigned int*)0x40002000)

// O GBA original tem uma tela pequena de 240x160 pixels.
// O TCL L5 tem uma tela maior de 480x960 pixels.
#define GBA_LARGURA  240
#define GBA_ALTURA   160
#define TCL_LARGURA  480
#define TCL_ALTURA   960

// Ampliação inteira 2x: 240x160 -> 480x320 (cabe na largura; sobra altura, então centralizamos)
#define ESCALA       2
#define DESLOC_Y     ((TCL_ALTURA - GBA_ALTURA * ESCALA) / 2)

// 1. INICIALIZAR A TELA DO CELULAR
void inicializar_tela_tcl(void) {
    // Liga o painel LCD e configura o modo de cor de 32 bits (True Color)
    *REG_DISPLAY_CONTROL_TCL = 0x00000001;
}

// 2. LIMPAR A TELA (deixa tudo preto antes do jogo começar)
void limpar_tela_tcl(void) {
    for (int i = 0; i < TCL_LARGURA * TCL_ALTURA; i++) {
        REG_DISPLAY_BUFFER_TCL[i] = 0x00000000;
    }
}

// 3. DESENHAR O JOGO (ampliação 2x do quadro RGB888 produzido pela PPU)
void tela_enviar_buffer_rgb888(const uint8_t* buffer_rgb888) {
    if (buffer_rgb888 == 0) return;

    for (int y = 0; y < GBA_ALTURA; y++) {
        for (int x = 0; x < GBA_LARGURA; x++) {
            const uint8_t* p = &buffer_rgb888[(y * GBA_LARGURA + x) * 3];
            unsigned int pixel = ((unsigned int)p[0] << 16) | ((unsigned int)p[1] << 8) | p[2];

            // Cada pixel do GBA vira um bloco 2x2 no celular
            for (int dy = 0; dy < ESCALA; dy++) {
                for (int dx = 0; dx < ESCALA; dx++) {
                    int tx = x * ESCALA + dx;
                    int ty = DESLOC_Y + y * ESCALA + dy;
                    REG_DISPLAY_BUFFER_TCL[ty * TCL_LARGURA + tx] = pixel;
                }
            }
        }
    }
}
