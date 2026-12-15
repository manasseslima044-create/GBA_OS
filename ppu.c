/* =========================================================================
   GBA_OS - ppu.c (Unidade de Processamento de Vídeo emulada)

   Implementado:  modos 0, 1, 2 (BG de texto e BG afim), 3, 4 e 5 (bitmap),
                  scroll, flip, 4/8 bpp, prioridades BG/OBJ, sprites normais e afins,
                  flags/IRQs de V-Blank, H-Blank e V-Count, DMA de V/H-Blank,
                  janelas (WIN0, WIN1 e janela de objetos), blending (alfa, clarear,
                  escurecer), mosaico de fundos e de objetos, objetos semitransparentes.
   Limitações:    o mosaico de objetos é alinhado ao canto do sprite; os pontos de
                  referência dos fundos afins são relidos a cada linha (sem o latch do
                  hardware); nenhuma temporização de acesso à VRAM é emulada.
   ========================================================================= */

#include "ppu.h"
#include "ppu_sprites.h"
#include "cpu_memoria.h"
#include "gba_irq.h"
#include "gba_dma.h"
#include <stdint.h>

#define VRAM_TAM  0x18000u

/* Offsets (relativos a 0x04000000) dos registradores de janela, mosaico e efeitos */
#define IO_WIN0H     0x40u
#define IO_WIN1H     0x42u
#define IO_WIN0V     0x44u
#define IO_WIN1V     0x46u
#define IO_WININ     0x48u
#define IO_WINOUT    0x4Au
#define IO_MOSAIC    0x4Cu
#define IO_BLDCNT    0x50u
#define IO_BLDALPHA  0x52u
#define IO_BLDY      0x54u

/* Identificadores de camada usados na composição (os bits de BLDCNT seguem a mesma ordem) */
#define CAMADA_OBJ   4
#define CAMADA_FUNDO 5     /* backdrop (cor 0 da paleta) */

/* Armazenamento interno dos registradores de vídeo emulados */
static uint16_t dispcnt = 0;
static uint16_t dispstat = 0;
static uint16_t vcount = 0;

/* --------------------------------------------------------------------------
   Acesso à memória de vídeo (sempre com checagem de limites)
   -------------------------------------------------------------------------- */

static inline uint8_t vram8(uint32_t off) {
    return (off < VRAM_TAM) ? vram_do_gba[off] : 0;
}

static inline uint16_t vram16(uint32_t off) {
    return (off + 1 < VRAM_TAM) ? (uint16_t)(vram_do_gba[off] | (vram_do_gba[off + 1] << 8)) : 0;
}

static inline uint16_t pal16(uint32_t indice) {
    indice &= 0x1FF;
    return (uint16_t)(gba_paleta[indice * 2] | (gba_paleta[indice * 2 + 1] << 8));
}

static inline uint16_t reg16(uint32_t off) {
    return gba_io_ler_cru16(off);
}

static inline uint32_t reg32(uint32_t off) {
    return (uint32_t)reg16(off) | ((uint32_t)reg16(off + 2) << 16);
}

/* --------------------------------------------------------------------------
   Camadas de fundo. Cada função preenche `saida[240]` com cores BGR555,
   ou PPU_PIXEL_TRANSPARENTE onde o fundo não cobre o pixel.
   -------------------------------------------------------------------------- */

static void renderizar_bg_texto(int n, int y, uint16_t* saida) {
    uint16_t cnt = reg16(0x08u + (uint32_t)n * 2);
    uint32_t base_tiles = (uint32_t)((cnt >> 2) & 3) * 0x4000u;
    uint32_t base_mapa = (uint32_t)((cnt >> 8) & 0x1F) * 0x800u;
    int cor_8bpp = (cnt >> 7) & 1;
    int tamanho = (cnt >> 14) & 3;
    uint32_t largura = (tamanho & 1) ? 512u : 256u;
    uint32_t altura = (tamanho & 2) ? 512u : 256u;
    uint32_t hofs = reg16(0x10u + (uint32_t)n * 4) & 0x1FF;
    uint32_t vofs = reg16(0x12u + (uint32_t)n * 4) & 0x1FF;

    uint32_t py = ((uint32_t)y + vofs) & (altura - 1);

    for (int x = 0; x < 240; x++) {
        uint32_t px = ((uint32_t)x + hofs) & (largura - 1);
        uint32_t col = px >> 3;
        uint32_t lin = py >> 3;

        /* cada bloco de mapa tem 32x32 entradas (0x800 bytes) */
        uint32_t bloco = 0;
        if (tamanho == 1)      bloco = col >> 5;
        else if (tamanho == 2) bloco = lin >> 5;
        else if (tamanho == 3) bloco = (col >> 5) + 2 * (lin >> 5);

        uint16_t entrada = vram16(base_mapa + bloco * 0x800u + (((lin & 31) * 32) + (col & 31)) * 2);
        uint32_t tile = entrada & 0x3FF;
        uint32_t tx = px & 7;
        uint32_t ty = py & 7;
        if (entrada & 0x0400) tx = 7 - tx;
        if (entrada & 0x0800) ty = 7 - ty;

        uint32_t idx;
        if (cor_8bpp) {
            idx = vram8(base_tiles + tile * 64u + ty * 8u + tx);
            saida[x] = idx ? pal16(idx) : PPU_PIXEL_TRANSPARENTE;
        } else {
            uint8_t b = vram8(base_tiles + tile * 32u + ty * 4u + (tx >> 1));
            idx = (tx & 1) ? (uint32_t)(b >> 4) : (uint32_t)(b & 0xF);
            saida[x] = idx ? pal16(((uint32_t)(entrada >> 12) << 4) + idx) : PPU_PIXEL_TRANSPARENTE;
        }
    }
}

static int32_t estender_sinal_28(uint32_t v) {
    v &= 0x0FFFFFFFu;
    return (int32_t)((v & 0x08000000u) ? (v | 0xF0000000u) : v);
}

static void renderizar_bg_afim(int n, int y, uint16_t* saida) {
    /* BG2: parâmetros em 0x20-0x2F; BG3: em 0x30-0x3F */
    uint32_t b = (n == 2) ? 0x20u : 0x30u;
    uint16_t cnt = reg16(0x08u + (uint32_t)n * 2);
    uint32_t base_tiles = (uint32_t)((cnt >> 2) & 3) * 0x4000u;
    uint32_t base_mapa = (uint32_t)((cnt >> 8) & 0x1F) * 0x800u;
    int repetir = (cnt >> 13) & 1;
    uint32_t tam = 128u << ((cnt >> 14) & 3);         /* 128, 256, 512 ou 1024 pixels */
    uint32_t tiles_por_linha = tam >> 3;

    int32_t pa = (int16_t)reg16(b + 0);
    int32_t pb = (int16_t)reg16(b + 2);
    int32_t pc = (int16_t)reg16(b + 4);
    int32_t pd = (int16_t)reg16(b + 6);
    int32_t ref_x = estender_sinal_28(reg32(b + 8));
    int32_t ref_y = estender_sinal_28(reg32(b + 12));

    int32_t x_linha = ref_x + pb * y;
    int32_t y_linha = ref_y + pd * y;

    for (int x = 0; x < 240; x++) {
        int32_t tx = (x_linha + pa * x) >> 8;
        int32_t ty = (y_linha + pc * x) >> 8;

        if (repetir) {
            tx &= (int32_t)(tam - 1);
            ty &= (int32_t)(tam - 1);
        } else if (tx < 0 || ty < 0 || tx >= (int32_t)tam || ty >= (int32_t)tam) {
            saida[x] = PPU_PIXEL_TRANSPARENTE;
            continue;
        }

        uint32_t tile = vram8(base_mapa + (uint32_t)(ty >> 3) * tiles_por_linha + (uint32_t)(tx >> 3));
        uint32_t idx = vram8(base_tiles + tile * 64u + (uint32_t)(ty & 7) * 8u + (uint32_t)(tx & 7));
        saida[x] = idx ? pal16(idx) : PPU_PIXEL_TRANSPARENTE;
    }
}

static void renderizar_bitmap(int modo, int y, uint16_t* saida) {
    uint32_t quadro = (dispcnt & 0x10) ? 0xA000u : 0u;   /* seleção de página nos modos 4 e 5 */

    for (int x = 0; x < 240; x++) {
        if (modo == 3) {
            saida[x] = (uint16_t)(vram16(((uint32_t)y * 240u + (uint32_t)x) * 2u) & 0x7FFF);
        } else if (modo == 4) {
            uint32_t idx = vram8(quadro + (uint32_t)y * 240u + (uint32_t)x);
            saida[x] = idx ? pal16(idx) : PPU_PIXEL_TRANSPARENTE;
        } else { /* modo 5: 160x128 em 15 bpp */
            if (x < 160 && y < 128) {
                saida[x] = (uint16_t)(vram16(quadro + ((uint32_t)y * 160u + (uint32_t)x) * 2u) & 0x7FFF);
            } else {
                saida[x] = PPU_PIXEL_TRANSPARENTE;
            }
        }
    }
}

/* Mosaico horizontal: cada bloco de `tam` pixels repete o primeiro pixel do bloco */
static void mosaico_horizontal(uint16_t* saida, int tam) {
    if (tam <= 1) return;
    for (int x = 0; x < 240; x++) saida[x] = saida[x - (x % tam)];
}

/* --------------------------------------------------------------------------
   Efeitos de cor (cores BGR555)
   -------------------------------------------------------------------------- */

static uint16_t misturar_alfa(uint16_t a, uint16_t b, uint32_t eva, uint32_t evb) {
    uint32_t r = (((uint32_t)(a & 0x1F)) * eva + ((uint32_t)(b & 0x1F)) * evb) >> 4;
    uint32_t g = (((uint32_t)((a >> 5) & 0x1F)) * eva + ((uint32_t)((b >> 5) & 0x1F)) * evb) >> 4;
    uint32_t bl = (((uint32_t)((a >> 10) & 0x1F)) * eva + ((uint32_t)((b >> 10) & 0x1F)) * evb) >> 4;
    if (r > 31) r = 31;
    if (g > 31) g = 31;
    if (bl > 31) bl = 31;
    return (uint16_t)(r | (g << 5) | (bl << 10));
}

static uint16_t clarear(uint16_t c, uint32_t evy) {
    uint32_t r = c & 0x1F, g = (c >> 5) & 0x1F, b = (c >> 10) & 0x1F;
    r += ((31 - r) * evy) >> 4;
    g += ((31 - g) * evy) >> 4;
    b += ((31 - b) * evy) >> 4;
    return (uint16_t)(r | (g << 5) | (b << 10));
}

static uint16_t escurecer(uint16_t c, uint32_t evy) {
    uint32_t r = c & 0x1F, g = (c >> 5) & 0x1F, b = (c >> 10) & 0x1F;
    r -= (r * evy) >> 4;
    g -= (g * evy) >> 4;
    b -= (b * evy) >> 4;
    return (uint16_t)(r | (g << 5) | (b << 10));
}

/* --------------------------------------------------------------------------
   Janelas
   -------------------------------------------------------------------------- */

typedef struct {
    int x1, x2, y1, y2;
} Janela_t;

/* Limites de uma janela a partir de WINxH / WINxV. Como no hardware, um limite
   final fora da tela, ou menor que o inicial, vale "até a borda". */
static Janela_t janela_limites(uint16_t h, uint16_t v) {
    Janela_t j;
    j.x1 = h >> 8;
    j.x2 = h & 0xFF;
    if (j.x2 > GBA_LARGURA_TELA || j.x1 > j.x2) j.x2 = GBA_LARGURA_TELA;
    j.y1 = v >> 8;
    j.y2 = v & 0xFF;
    if (j.y2 > GBA_ALTURA_TELA || j.y1 > j.y2) j.y2 = GBA_ALTURA_TELA;
    return j;
}

static inline int janela_contem(const Janela_t* j, int x, int y) {
    return x >= j->x1 && x < j->x2 && y >= j->y1 && y < j->y2;
}

/* --------------------------------------------------------------------------
   Composição da linha
   -------------------------------------------------------------------------- */

static inline void escrever_pixel(uint8_t* destino, uint16_t cor) {
    uint32_t r = cor & 0x1F;
    uint32_t g = (cor >> 5) & 0x1F;
    uint32_t b = (cor >> 10) & 0x1F;
    destino[0] = (uint8_t)((r << 3) | (r >> 2));      /* expande 5 bits para 8 com replicação */
    destino[1] = (uint8_t)((g << 3) | (g >> 2));
    destino[2] = (uint8_t)((b << 3) | (b >> 2));
}

static void renderizar_linha_visivel(int y, uint8_t* linha_destino) {
    if (dispcnt & 0x80) {                              /* forced blank: tela branca */
        for (int x = 0; x < 240 * 3; x++) linha_destino[x] = 0xFF;
        return;
    }

    uint16_t camada[4][240];
    uint8_t prio_bg[4] = { 4, 4, 4, 4 };
    int ativo[4] = { 0, 0, 0, 0 };
    int modo = dispcnt & 7;

    uint16_t mosaico = reg16(IO_MOSAIC);
    int mosaico_bg_h = (mosaico & 0xF) + 1;
    int mosaico_bg_v = ((mosaico >> 4) & 0xF) + 1;

    for (int n = 0; n < 4; n++) {
        if (!(dispcnt & (0x100u << n))) continue;

        int tipo;   /* 0 = texto, 1 = afim, 2 = bitmap, -1 = não existe neste modo */
        switch (modo) {
            case 0:  tipo = 0; break;
            case 1:  tipo = (n < 2) ? 0 : (n == 2 ? 1 : -1); break;
            case 2:  tipo = (n >= 2) ? 1 : -1; break;
            case 3: case 4: case 5: tipo = (n == 2) ? 2 : -1; break;
            default: tipo = -1; break;
        }
        if (tipo < 0) continue;

        uint16_t cnt = reg16(0x08u + (uint32_t)n * 2);

        /* Mosaico (BGxCNT bit 6): a linha vem do topo do bloco vertical e cada bloco
           horizontal repete o seu primeiro pixel. */
        int mosaico_ligado = (cnt >> 6) & 1;
        int y_fonte = mosaico_ligado ? y - (y % mosaico_bg_v) : y;

        if (tipo == 0)      renderizar_bg_texto(n, y_fonte, camada[n]);
        else if (tipo == 1) renderizar_bg_afim(n, y_fonte, camada[n]);
        else                renderizar_bitmap(modo, y_fonte, camada[n]);
        if (mosaico_ligado) mosaico_horizontal(camada[n], mosaico_bg_h);

        ativo[n] = 1;
        prio_bg[n] = (uint8_t)(cnt & 3);
    }

    uint16_t obj_cor[240];
    uint8_t obj_prio[240];
    uint8_t obj_flags[240];
    int obj_ativo = (dispcnt & 0x1000) != 0;
    if (obj_ativo) ppu_sprites_renderizar_linha_ex(y, obj_cor, obj_prio, obj_flags);

    /* Janelas: WIN0 (bit 13), WIN1 (bit 14), janela de objetos (bit 15) */
    int usa_win0 = (dispcnt & 0x2000) != 0;
    int usa_win1 = (dispcnt & 0x4000) != 0;
    int usa_winobj = (dispcnt & 0x8000) != 0 && obj_ativo;
    int usa_janelas = usa_win0 || usa_win1 || (dispcnt & 0x8000) != 0;
    Janela_t win0 = janela_limites(reg16(IO_WIN0H), reg16(IO_WIN0V));
    Janela_t win1 = janela_limites(reg16(IO_WIN1H), reg16(IO_WIN1V));
    uint16_t winin = reg16(IO_WININ);
    uint16_t winout = reg16(IO_WINOUT);

    /* Efeitos de cor (BLDCNT / BLDALPHA / BLDY) */
    uint16_t bldcnt = reg16(IO_BLDCNT);
    uint16_t bldalpha = reg16(IO_BLDALPHA);
    uint32_t efeito = (bldcnt >> 6) & 3;               /* 0 nenhum, 1 alfa, 2 clarear, 3 escurecer */
    uint32_t alvo1 = bldcnt & 0x3F;
    uint32_t alvo2 = (bldcnt >> 8) & 0x3F;
    uint32_t eva = bldalpha & 0x1F;
    uint32_t evb = (bldalpha >> 8) & 0x1F;
    uint32_t evy = reg16(IO_BLDY) & 0x1F;
    if (eva > 16) eva = 16;
    if (evb > 16) evb = 16;
    if (evy > 16) evy = 16;

    uint16_t fundo = (uint16_t)(pal16(0) & 0x7FFF);

    for (int x = 0; x < 240; x++) {
        /* máscara de camadas visíveis neste pixel: bits 0-3 = BG0-3, bit 4 = OBJ, bit 5 = efeitos */
        uint32_t mascara = 0x3F;
        if (usa_janelas) {
            if (usa_win0 && janela_contem(&win0, x, y))       mascara = winin & 0x3F;
            else if (usa_win1 && janela_contem(&win1, x, y))  mascara = (winin >> 8) & 0x3F;
            else if (usa_winobj && (obj_flags[x] & PPU_OBJ_JANELA)) mascara = (winout >> 8) & 0x3F;
            else                                              mascara = winout & 0x3F;
        }

        /* Procura as duas camadas visíveis mais altas (a de baixo é o alvo 2 do blending) */
        int achadas = 0;
        int id[2] = { CAMADA_FUNDO, CAMADA_FUNDO };
        uint16_t cor[2] = { fundo, fundo };
        int topo_semitransparente = 0;

        for (int prio = 0; prio < 4 && achadas < 2; prio++) {
            if (obj_ativo && (mascara & 0x10) && obj_cor[x] != PPU_PIXEL_TRANSPARENTE && obj_prio[x] == prio) {
                if (achadas == 0) topo_semitransparente = (obj_flags[x] & PPU_OBJ_SEMITRANSPARENTE) != 0;
                id[achadas] = CAMADA_OBJ;
                cor[achadas] = obj_cor[x];
                achadas++;
                if (achadas == 2) break;
            }
            for (int n = 0; n < 4 && achadas < 2; n++) {
                if (ativo[n] && (mascara & (1u << n)) && prio_bg[n] == prio &&
                    camada[n][x] != PPU_PIXEL_TRANSPARENTE) {
                    id[achadas] = n;
                    cor[achadas] = camada[n][x];
                    achadas++;
                }
            }
        }
        /* O backdrop sempre existe: é o topo se nada foi achado, ou a camada de baixo se só uma foi */
        if (achadas == 0) { id[0] = CAMADA_FUNDO; cor[0] = fundo; }
        else if (achadas == 1) { id[1] = CAMADA_FUNDO; cor[1] = fundo; }
        int tem_segundo = (achadas >= 1);

        uint16_t saida = cor[0];
        if (mascara & 0x20) {                           /* a janela permite efeitos de cor aqui */
            int segundo_valido = tem_segundo && ((alvo2 >> id[1]) & 1);
            if (topo_semitransparente && id[0] == CAMADA_OBJ) {
                /* objeto semitransparente: força o alfa com o que está embaixo (BLDCNT define só os alvos) */
                if (segundo_valido) saida = misturar_alfa(cor[0], cor[1], eva, evb);
            } else if (efeito != 0 && ((alvo1 >> id[0]) & 1)) {
                if (efeito == 1)      { if (segundo_valido) saida = misturar_alfa(cor[0], cor[1], eva, evb); }
                else if (efeito == 2) saida = clarear(cor[0], evy);
                else                  saida = escurecer(cor[0], evy);
            }
        }
        escrever_pixel(&linha_destino[x * 3], saida);
    }
}

/* --------------------------------------------------------------------------
   Registradores, sincronização e API pública
   -------------------------------------------------------------------------- */

void ppu_init(void) {
    dispcnt = 0;
    dispstat = 0;
    vcount = 0;
}

uint16_t ppu_ler_registador(uint32_t endereco) {
    switch (endereco) {
        case REG_DISPCNT:  return dispcnt;
        case REG_DISPSTAT: return dispstat;
        case REG_VCOUNT:   return vcount;
        default:           return 0;
    }
}

void ppu_escrever_registador(uint32_t endereco, uint16_t valor) {
    switch (endereco) {
        case REG_DISPCNT:
            dispcnt = valor;
            break;
        case REG_DISPSTAT:
            /* bits 0-2 são somente leitura (status); 3-5 habilitam IRQs; 8-15 = linha do V-Count */
            dispstat = (uint16_t)((dispstat & 0x0007) | (valor & 0xFFF8));
            break;
        default:
            break;
    }
}

void ppu_renderizar_linha(int linha_atual, uint8_t* buffer_tela_tcl) {
    vcount = (uint16_t)linha_atual;

    /* o flag de H-Blank vale só para a linha anterior */
    dispstat &= (uint16_t)~(1u << 1);

    /* V-Blank: linhas 160-226 (o flag cai na linha 227) */
    if (linha_atual >= 160 && linha_atual != 227) {
        if (!(dispstat & 1u)) {
            dispstat |= 1u;
            if (dispstat & (1u << 3)) gba_irq_solicitar(GBA_IRQ_VBLANK);
            if (linha_atual == 160) gba_dma_vblank();
        }
    } else {
        dispstat &= (uint16_t)~1u;
    }

    /* V-Count: compara com a linha configurada em DISPSTAT bits 8-15 */
    if (linha_atual == (dispstat >> 8)) {
        if (!(dispstat & (1u << 2))) {
            dispstat |= (1u << 2);
            if (dispstat & (1u << 5)) gba_irq_solicitar(GBA_IRQ_VCOUNT);
        }
    } else {
        dispstat &= (uint16_t)~(1u << 2);
    }

    if (linha_atual < GBA_ALTURA_TELA && buffer_tela_tcl != 0) {
        renderizar_linha_visivel(linha_atual, &buffer_tela_tcl[(uint32_t)linha_atual * 240u * 3u]);
    }
}

void ppu_hblank(int linha_atual) {
    dispstat |= (1u << 1);
    if (dispstat & (1u << 4)) gba_irq_solicitar(GBA_IRQ_HBLANK);
    if (linha_atual < GBA_ALTURA_TELA) gba_dma_hblank();
}
