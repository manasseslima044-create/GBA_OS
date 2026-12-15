/* =========================================================================
   GBA_OS - Sistema Operacional em Metal Puro para TCL L5 (5033TP)
   Módulo: ppu_sprites.h (Definições e Atributos de Objetos Gráficos)
   ========================================================================= */

#ifndef PPU_SPRITES_H
#define PPU_SPRITES_H

#include <stdint.h>

/* Valor de `linha_cor[x]` que indica "nenhum sprite neste pixel" */
#define PPU_PIXEL_TRANSPARENTE 0x8000

/* Bits de `linha_flags[x]` (saída de ppu_sprites_renderizar_linha_ex) */
#define PPU_OBJ_SEMITRANSPARENTE 0x01   /* o sprite visível neste pixel é semitransparente (modo 1) */
#define PPU_OBJ_JANELA           0x02   /* este pixel pertence à janela de objetos (modo 2) */

/* Estrutura nativa de atributos de Sprite do GBA (OAM - Object Attribute Memory) */
typedef struct {
    uint16_t attribute0; /* Y, modo de rotação/escala, modo de objeto, mosaico, cor 4/8 bits, forma */
    uint16_t attribute1; /* X, espelhamento (ou grupo afim) e tamanho */
    uint16_t attribute2; /* índice do tile, prioridade e banco de paleta */
    uint16_t preenchimento; /* Também guarda os parâmetros afins (intercalados a cada 4 sprites) */
} __attribute__((packed)) GBA_Sprite_OAM_t;

/* Renderiza a camada de sprites de UMA linha, lendo a OAM, a VRAM, a paleta e o
   registrador MOSAIC reais.
   Saída (240 posições cada):
     linha_cor[x]   = cor BGR555, ou PPU_PIXEL_TRANSPARENTE se não há sprite
     linha_prio[x]  = prioridade (0 = mais alta) do sprite que ficou no pixel
     linha_flags[x] = combinação de PPU_OBJ_SEMITRANSPARENTE / PPU_OBJ_JANELA
   Sprites em modo 2 (janela de objetos) não são desenhados: só marcam PPU_OBJ_JANELA
   nos pixels em que têm cor opaca. Sprites com o bit de mosaico (atributo 0, bit 12)
   usam o tamanho de mosaico de objetos do registrador MOSAIC, alinhado ao canto do
   sprite (aproximação: o hardware real pode alinhar à tela). */
void ppu_sprites_renderizar_linha_ex(int linha_atual, uint16_t* linha_cor,
                                     uint8_t* linha_prio, uint8_t* linha_flags);

/* Versão sem flags (mantida por compatibilidade) */
void ppu_sprites_renderizar_linha(int linha_atual, uint16_t* linha_cor, uint8_t* linha_prio);

#endif /* PPU_SPRITES_H */
