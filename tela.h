#ifndef TELA_H
#define TELA_H

#include <stdint.h>

// Inicializa o painel LCD do TCL L5 (endereços de hardware NÃO verificados)
void inicializar_tela_tcl(void);

// Deixa a tela toda preta
void limpar_tela_tcl(void);

// Envia um quadro do GBA (RGB888, 240x160, 3 bytes por pixel) para o framebuffer do
// celular, ampliando 2x (480x320) e centralizando verticalmente na tela de 480x960.
void tela_enviar_buffer_rgb888(const uint8_t* buffer_rgb888);

#endif // TELA_H
