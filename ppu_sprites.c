/* =========================================================================
   GBA_OS - ppu_sprites.c (camada de objetos)

   Implementado: sprites normais e afins (com "double size"), 4/8 bpp, flip, prioridade,
                 mapeamento 1D/2D, mosaico de objetos, objetos semitransparentes
                 (sinalizados para o compositor) e janela de objetos (modo 2).
   ========================================================================= */

#include "ppu_sprites.h"
#include "cpu_memoria.h"
#include <stdint.h>

#define VRAM_TAM      0x18000u
#define OBJ_VRAM_BASE 0x10000u
#define REG_MOSAIC    0x4Cu

/* Dimensões [forma][tamanho] em pixels */
static const uint8_t obj_largura[3][4] = { {8, 16, 32, 64}, {16, 32, 32, 64}, {8, 8, 16, 32} };
static const uint8_t obj_altura [3][4] = { {8, 16, 32, 64}, {8, 8, 16, 32}, {16, 32, 32, 64} };

static inline uint16_t oam16(uint32_t off) {
    return (uint16_t)(gba_oam[off & 0x3FE] | (gba_oam[(off & 0x3FE) + 1] << 8));
}

static inline uint16_t pal16(uint32_t indice) {
    indice &= 0x1FF;
    return (uint16_t)(gba_paleta[indice * 2] | (gba_paleta[indice * 2 + 1] << 8));
}

/* Lê o índice de cor (0-15 ou 0-255) do pixel (px,py) de um sprite. Retorna -1 se fora da VRAM. */
static int ler_pixel_obj(uint32_t tile, int cor_8bpp, int mapeamento_1d,
                         int largura, int px, int py) {
    uint32_t unidade_x = (uint32_t)(px >> 3) * (cor_8bpp ? 2u : 1u);
    uint32_t unidade;
    if (mapeamento_1d) unidade = tile + (uint32_t)(py >> 3) * (uint32_t)(largura >> 3) * (cor_8bpp ? 2u : 1u) + unidade_x;
    else               unidade = tile + (uint32_t)(py >> 3) * 32u + unidade_x;

    uint32_t endereco;
    if (cor_8bpp) endereco = OBJ_VRAM_BASE + unidade * 32u + (uint32_t)(py & 7) * 8u + (uint32_t)(px & 7);
    else          endereco = OBJ_VRAM_BASE + unidade * 32u + (uint32_t)(py & 7) * 4u + (uint32_t)((px & 7) >> 1);

    /* a VRAM de objetos é espelhada nos 32 KB; fora disso não há dados */
    endereco = OBJ_VRAM_BASE + ((endereco - OBJ_VRAM_BASE) & 0x7FFFu);
    if (endereco >= VRAM_TAM) return -1;

    uint8_t b = vram_do_gba[endereco];
    if (cor_8bpp) return b;
    return (px & 1) ? (b >> 4) : (b & 0xF);
}

void ppu_sprites_renderizar_linha_ex(int linha_atual, uint16_t* linha_cor,
                                     uint8_t* linha_prio, uint8_t* linha_flags) {
    uint16_t dispcnt = gba_io_ler_cru16(0);
    uint16_t mosaico = gba_io_ler_cru16(REG_MOSAIC);
    int mosaico_h = ((mosaico >> 8) & 0xF) + 1;
    int mosaico_v = ((mosaico >> 12) & 0xF) + 1;
    int mapeamento_1d = (dispcnt >> 6) & 1;
    int modo_bitmap = (dispcnt & 7) >= 3;

    for (int x = 0; x < 240; x++) {
        linha_cor[x] = PPU_PIXEL_TRANSPARENTE;
        linha_prio[x] = 4;
        linha_flags[x] = 0;
    }

    for (int i = 0; i < 128; i++) {
        uint16_t a0 = oam16((uint32_t)i * 8 + 0);
        uint16_t a1 = oam16((uint32_t)i * 8 + 2);
        uint16_t a2 = oam16((uint32_t)i * 8 + 4);

        int afim = (a0 >> 8) & 1;
        if (!afim && ((a0 >> 9) & 1)) continue;          /* sprite desativado */
        int modo_obj = (a0 >> 10) & 3;                   /* 0 normal, 1 semitransparente, 2 janela, 3 proibido */
        if (modo_obj == 3) continue;
        int janela = (modo_obj == 2);

        int forma = (a0 >> 14) & 3;
        if (forma == 3) continue;
        int tam = (a1 >> 14) & 3;
        int w = obj_largura[forma][tam];
        int h = obj_altura[forma][tam];
        int dobro = afim && ((a0 >> 9) & 1);
        int caixa_w = dobro ? w * 2 : w;
        int caixa_h = dobro ? h * 2 : h;

        int topo = a0 & 0xFF;
        int dy = (linha_atual - topo) & 0xFF;            /* sprites dão a volta em 256 linhas */
        if (dy >= caixa_h) continue;

        int x0 = a1 & 0x1FF;
        if (x0 >= 256) x0 -= 512;

        int cor_8bpp = (a0 >> 13) & 1;
        uint32_t tile = a2 & 0x3FF;
        int prio = (a2 >> 10) & 3;
        int banco = (a2 >> 12) & 0xF;
        if (modo_bitmap && tile < 512) continue;         /* nos modos 3-5 os tiles 0-511 não existem */

        int mosaico_obj = (a0 >> 12) & 1;
        int dy_m = mosaico_obj ? dy - (dy % mosaico_v) : dy;

        int32_t pa = 0, pb = 0, pc = 0, pd = 0;
        if (afim) {
            uint32_t g = (uint32_t)((a1 >> 9) & 0x1F) * 32;
            pa = (int16_t)oam16(g + 6);
            pb = (int16_t)oam16(g + 14);
            pc = (int16_t)oam16(g + 22);
            pd = (int16_t)oam16(g + 30);
        }

        for (int bx = 0; bx < caixa_w; bx++) {
            int tela_x = x0 + bx;
            if (tela_x < 0 || tela_x >= 240) continue;

            if (janela) {
                if (linha_flags[tela_x] & PPU_OBJ_JANELA) continue;
            } else if (linha_cor[tela_x] != PPU_PIXEL_TRANSPARENTE && linha_prio[tela_x] <= prio) {
                continue;
            }

            int bx_m = mosaico_obj ? bx - (bx % mosaico_h) : bx;

            int px, py;
            if (afim) {
                int32_t ddx = bx_m - caixa_w / 2;
                int32_t ddy = dy_m - caixa_h / 2;
                px = ((pa * ddx + pb * ddy) >> 8) + w / 2;
                py = ((pc * ddx + pd * ddy) >> 8) + h / 2;
                if (px < 0 || px >= w || py < 0 || py >= h) continue;
            } else {
                px = (a1 & 0x1000) ? (w - 1 - bx_m) : bx_m;
                py = (a1 & 0x2000) ? (h - 1 - dy_m) : dy_m;
            }

            int idx = ler_pixel_obj(tile, cor_8bpp, mapeamento_1d, w, px, py);
            if (idx <= 0) continue;                      /* 0 = transparente; -1 = sem dados */

            if (janela) {
                linha_flags[tela_x] |= PPU_OBJ_JANELA;   /* só marca a janela; não desenha */
                continue;
            }

            linha_cor[tela_x] = cor_8bpp ? pal16(0x100u + (uint32_t)idx)
                                         : pal16(0x100u + (uint32_t)banco * 16u + (uint32_t)idx);
            linha_prio[tela_x] = (uint8_t)prio;
            linha_flags[tela_x] = (uint8_t)((linha_flags[tela_x] & ~PPU_OBJ_SEMITRANSPARENTE) |
                                            (modo_obj == 1 ? PPU_OBJ_SEMITRANSPARENTE : 0));
        }
    }
}

void ppu_sprites_renderizar_linha(int linha_atual, uint16_t* linha_cor, uint8_t* linha_prio) {
    uint8_t flags[240];
    ppu_sprites_renderizar_linha_ex(linha_atual, linha_cor, linha_prio, flags);
}
