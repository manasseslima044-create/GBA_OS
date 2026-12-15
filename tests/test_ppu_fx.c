/* Testes dos efeitos da PPU: janelas (WIN0, WIN1, janela de objetos), blending (alfa,
   clarear, escurecer), mosaico de fundos e de objetos, objetos semitransparentes.
   Os valores esperados foram calculados à mão a partir da documentação (GBATEK),
   não copiados da saída do emulador. Roda no PC com ASan/UBSan (veja tests.mk). */
#include <string.h>
#include "teste.h"
#include "cpu_arm.h"
#include "cpu_memoria.h"
#include "gba_irq.h"
#include "gba_dma.h"
#include "gba_timers.h"
#include "gba_sintetizador.h"
#include "ppu.h"
#include "ppu_sprites.h"

static uint8_t quadro[240 * 160 * 3];

static void limpar(void) {
    gba_memoria_reset();
    cpu_arm_reset();
    ppu_init();
    gba_dma_init();
    gba_timers_init();
    gba_sintetizador_init();
    memset(quadro, 0xEE, sizeof(quadro));
}

static void w16(uint32_t a, uint16_t v) { gba_memoria_escrever16(a, v); }
static void pal(int i, uint16_t v)      { w16(0x05000000u + (uint32_t)i * 2, v); }
static void vram(uint32_t off, uint16_t v) { w16(0x06000000u + off, v); }
static void oam(uint32_t off, uint16_t v)  { w16(0x07000000u + off, v); }
static void renderizar(int linha) { ppu_renderizar_linha(linha, quadro); }

#define CHECK_PX(x, y, r, g, b) do { total++; \
    const uint8_t* _p = &quadro[((y) * 240 + (x)) * 3]; \
    if (_p[0] != (r) || _p[1] != (g) || _p[2] != (b)) { falhas++; \
        printf("  FALHOU %s:%d: pixel(%d,%d) = (%u,%u,%u), esperado (%d,%d,%d)\n", __FILE__, __LINE__, \
               (x), (y), _p[0], _p[1], _p[2], (r), (g), (b)); } } while (0)

/* Registradores */
#define R_DISPCNT   0x04000000u
#define R_BG0CNT    0x04000008u
#define R_BG1CNT    0x0400000Au
#define R_BG2CNT    0x0400000Cu
#define R_WIN0H     0x04000040u
#define R_WIN1H     0x04000042u
#define R_WIN0V     0x04000044u
#define R_WIN1V     0x04000046u
#define R_WININ     0x04000048u
#define R_WINOUT    0x0400004Au
#define R_MOSAIC    0x0400004Cu
#define R_BLDCNT    0x04000050u
#define R_BLDALPHA  0x04000052u
#define R_BLDY      0x04000054u

#define VERMELHO 0x001F
#define VERDE    0x03E0
#define AZUL     0x7C00

/* Cena padrão: modo 0, BG0 (prioridade 0, tiles de índice 1) sobre BG1 (prioridade 1,
   tiles de índice 2). As duas camadas cobrem as linhas 0-15 inteiras.
   Paleta: 1 = cor do BG0, 2 = cor do BG1, 0 = backdrop. */
static void cena_dois_fundos(uint16_t cor_bg0, uint16_t cor_bg1, uint16_t backdrop) {
    limpar();
    pal(0, backdrop);
    pal(1, cor_bg0);
    pal(2, cor_bg1);
    for (int i = 0; i < 16; i++) vram(32 + i * 2, 0x1111);     /* tile 1: tudo índice 1 */
    for (int i = 0; i < 16; i++) vram(64 + i * 2, 0x2222);     /* tile 2: tudo índice 2 */
    w16(R_BG0CNT, (8 << 8) | 0);                               /* mapa 0x4000, prioridade 0 */
    w16(R_BG1CNT, (9 << 8) | 1);                               /* mapa 0x4800, prioridade 1 */
    for (int i = 0; i < 64; i++) vram(0x4000 + (uint32_t)i * 2, 1);
    for (int i = 0; i < 64; i++) vram(0x4800 + (uint32_t)i * 2, 2);
    w16(R_DISPCNT, 0x0300);                                    /* modo 0, BG0 + BG1 */
}

/* ------------------------------------------------------------------------ */
static void teste_alfa(void) {
    printf("PPU: blending alfa\n");

    /* BG0 = (10,20,30) sobre BG1 = (4,8,2). EVA = 6, EVB = 10:
       r = (10*6 + 4*10) >> 4 = 6, g = (20*6 + 8*10) >> 4 = 12, b = (30*6 + 2*10) >> 4 = 12 */
    cena_dois_fundos(BGR(10, 20, 30), BGR(4, 8, 2), 0);
    w16(R_BLDCNT, (1 << 6) | (1 << 0) | (1 << 9));             /* alfa, alvo 1 = BG0, alvo 2 = BG1 */
    w16(R_BLDALPHA, (10 << 8) | 6);
    renderizar(0);
    CHECK_PX(0, 0, E5(6), E5(12), E5(12));
    renderizar(5);
    CHECK_PX(200, 5, E5(6), E5(12), E5(12));

    /* EVA = EVB = 16: r = 14, g = 28, b = 32 -> satura em 31 */
    w16(R_BLDALPHA, (16 << 8) | 16);
    renderizar(0);
    CHECK_PX(0, 0, E5(14), E5(28), E5(31));

    /* Coeficientes acima de 16 valem 16 */
    w16(R_BLDALPHA, (31 << 8) | 31);
    renderizar(0);
    CHECK_PX(0, 0, E5(14), E5(28), E5(31));

    /* EVA = 16, EVB = 0: só a camada de cima. EVA = 0, EVB = 16: só a de baixo */
    w16(R_BLDALPHA, (0 << 8) | 16);
    renderizar(0);
    CHECK_PX(0, 0, E5(10), E5(20), E5(30));
    w16(R_BLDALPHA, (16 << 8) | 0);
    renderizar(0);
    CHECK_PX(0, 0, E5(4), E5(8), E5(2));

    /* O topo precisa ser alvo 1: com alvo 1 = BG1 (e não BG0) o pixel não é misturado */
    w16(R_BLDALPHA, (10 << 8) | 6);
    w16(R_BLDCNT, (1 << 6) | (1 << 1) | (1 << 9));
    renderizar(0);
    CHECK_PX(0, 0, E5(10), E5(20), E5(30));

    /* A camada de baixo precisa ser alvo 2: com alvo 2 = BG2 também não */
    w16(R_BLDCNT, (1 << 6) | (1 << 0) | (1 << 10));
    renderizar(0);
    CHECK_PX(0, 0, E5(10), E5(20), E5(30));

    /* Sem modo de efeito (bits 6-7 = 0), os alvos não fazem nada */
    w16(R_BLDCNT, (1 << 0) | (1 << 9));
    renderizar(0);
    CHECK_PX(0, 0, E5(10), E5(20), E5(30));

    /* O backdrop pode ser o alvo 2: BG0 sobre o backdrop quando o BG1 não cobre o pixel */
    cena_dois_fundos(BGR(10, 20, 30), BGR(4, 8, 2), BGR(2, 4, 6));
    vram(0x4800, 0);                                           /* BG1: tile 0 (transparente) nas colunas 0 */
    w16(R_BLDCNT, (1 << 6) | (1 << 0) | (1 << 13));            /* alvo 2 = backdrop */
    w16(R_BLDALPHA, (8 << 8) | 8);
    renderizar(0);
    /* r = (10*8 + 2*8) >> 4 = 6, g = (20*8 + 4*8) >> 4 = 12, b = (30*8 + 6*8) >> 4 = 18 */
    CHECK_PX(0, 0, E5(6), E5(12), E5(18));
    CHECK_PX(8, 0, E5(10), E5(20), E5(30));                    /* aqui o BG1 cobre: alvo 2 não é o backdrop */

    /* Sem nada embaixo do topo além do backdrop, e backdrop fora dos alvos 2: sem mistura */
    w16(R_BLDCNT, (1 << 6) | (1 << 0));
    renderizar(0);
    CHECK_PX(0, 0, E5(10), E5(20), E5(30));
}

static void teste_brilho(void) {
    printf("PPU: clarear e escurecer\n");

    /* Clarear (10,20,30) com EVY = 8: r = 10 + (21*8>>4) = 20, g = 20 + (11*8>>4) = 25, b = 30 + (1*8>>4) = 30 */
    cena_dois_fundos(BGR(10, 20, 30), BGR(4, 8, 2), 0);
    w16(R_BLDCNT, (2 << 6) | (1 << 0));
    w16(R_BLDY, 8);
    renderizar(0);
    CHECK_PX(0, 0, E5(20), E5(25), E5(30));

    /* EVY = 16: tudo branco. EVY acima de 16 vale 16 */
    w16(R_BLDY, 16);
    renderizar(0);
    CHECK_PX(0, 0, 255, 255, 255);
    w16(R_BLDY, 31);
    renderizar(0);
    CHECK_PX(0, 0, 255, 255, 255);

    /* Escurecer com EVY = 4: r = 10 - (40>>4) = 8, g = 20 - (80>>4) = 15, b = 30 - (120>>4) = 23 */
    w16(R_BLDCNT, (3 << 6) | (1 << 0));
    w16(R_BLDY, 4);
    renderizar(0);
    CHECK_PX(0, 0, E5(8), E5(15), E5(23));

    /* EVY = 16: tudo preto */
    w16(R_BLDY, 16);
    renderizar(0);
    CHECK_PX(0, 0, 0, 0, 0);

    /* Só afeta as camadas marcadas como alvo 1: BG0 não está marcado, então fica intacto */
    w16(R_BLDCNT, (3 << 6) | (1 << 1));
    renderizar(0);
    CHECK_PX(0, 0, E5(10), E5(20), E5(30));

    /* O backdrop também pode ser escurecido (bit 5) quando nada o cobre */
    limpar();
    pal(0, BGR(10, 20, 30));
    w16(R_DISPCNT, 0x0000);
    w16(R_BLDCNT, (3 << 6) | (1 << 5));
    w16(R_BLDY, 4);
    renderizar(0);
    CHECK_PX(0, 0, E5(8), E5(15), E5(23));
}

static void teste_janelas(void) {
    printf("PPU: janelas\n");

    /* WIN0 em x 16..31, y 4..11: dentro só BG0, fora só BG1 */
    cena_dois_fundos(VERMELHO, AZUL, 0);
    w16(R_DISPCNT, 0x0300 | 0x2000);
    w16(R_WIN0H, (16 << 8) | 32);
    w16(R_WIN0V, (4 << 8) | 12);
    w16(R_WININ, 0x0001);
    w16(R_WINOUT, 0x0002);

    renderizar(5);
    CHECK_PX(20, 5, 255, 0, 0);                                /* dentro: BG0 */
    CHECK_PX(16, 5, 255, 0, 0);                                /* limite esquerdo é inclusivo */
    CHECK_PX(31, 5, 255, 0, 0);
    CHECK_PX(32, 5, 0, 0, 255);                                /* limite direito é exclusivo */
    CHECK_PX(15, 5, 0, 0, 255);
    CHECK_PX(100, 5, 0, 0, 255);                               /* fora: BG1 */
    renderizar(3);
    CHECK_PX(20, 3, 0, 0, 255);                                /* acima da janela */
    renderizar(4);
    CHECK_PX(20, 4, 255, 0, 0);                                /* Y1 inclusivo */
    renderizar(11);
    CHECK_PX(20, 11, 255, 0, 0);
    renderizar(12);
    CHECK_PX(20, 12, 0, 0, 255);                               /* Y2 exclusivo */

    /* Janela desligada no DISPCNT: WININ/WINOUT são ignorados, as duas camadas aparecem (BG0 por cima) */
    w16(R_DISPCNT, 0x0300);
    renderizar(5);
    CHECK_PX(20, 5, 255, 0, 0);
    CHECK_PX(100, 5, 255, 0, 0);

    /* Limite direito fora da tela ou menor que o esquerdo vale "até a borda" */
    w16(R_DISPCNT, 0x0300 | 0x2000);
    w16(R_WIN0H, (200 << 8) | 255);
    w16(R_WIN0V, (0 << 8) | 16);
    renderizar(5);
    CHECK_PX(199, 5, 0, 0, 255);
    CHECK_PX(200, 5, 255, 0, 0);
    CHECK_PX(239, 5, 255, 0, 0);
    w16(R_WIN0H, (100 << 8) | 50);                             /* X1 > X2 */
    renderizar(5);
    CHECK_PX(99, 5, 0, 0, 255);
    CHECK_PX(100, 5, 255, 0, 0);
    CHECK_PX(239, 5, 255, 0, 0);
    w16(R_WIN0H, (30 << 8) | 60);
    w16(R_WIN0V, (200 << 8) | 20);                             /* Y2 válido, Y1 depois do fim da tela */
    renderizar(5);
    CHECK_PX(40, 5, 0, 0, 255);                                /* janela vazia */

    /* WIN1 e prioridade da WIN0 sobre a WIN1 */
    w16(R_DISPCNT, 0x0300 | 0x2000 | 0x4000);
    w16(R_WIN0H, (10 << 8) | 30);
    w16(R_WIN0V, (0 << 8) | 16);
    w16(R_WIN1H, (20 << 8) | 50);
    w16(R_WIN1V, (0 << 8) | 16);
    w16(R_WININ, (0x0002 << 8) | 0x0001);                      /* WIN0 mostra BG0; WIN1 mostra BG1 */
    w16(R_WINOUT, 0x0000);                                     /* fora: nada além do backdrop */
    renderizar(5);
    CHECK_PX(15, 5, 255, 0, 0);                                /* só WIN0 */
    CHECK_PX(25, 5, 255, 0, 0);                                /* sobreposição: WIN0 vence */
    CHECK_PX(40, 5, 0, 0, 255);                                /* só WIN1 */
    CHECK_PX(80, 5, 0, 0, 0);                                  /* fora de ambas: backdrop (preto) */

    /* Bit 5 da janela desliga os efeitos de cor dentro dela */
    cena_dois_fundos(BGR(10, 20, 30), BGR(4, 8, 2), 0);
    w16(R_DISPCNT, 0x0300 | 0x2000);
    w16(R_BLDCNT, (1 << 6) | (1 << 0) | (1 << 9));
    w16(R_BLDALPHA, (10 << 8) | 6);
    w16(R_WIN0H, (0 << 8) | 40);
    w16(R_WIN0V, (0 << 8) | 16);
    w16(R_WININ, 0x0003);                                      /* BG0 + BG1, sem efeitos */
    w16(R_WINOUT, 0x003F);                                     /* fora: tudo, com efeitos */
    renderizar(2);
    CHECK_PX(10, 2, E5(10), E5(20), E5(30));                   /* dentro: sem mistura */
    CHECK_PX(100, 2, E5(6), E5(12), E5(12));                   /* fora: misturado */
    w16(R_WININ, 0x0023);                                      /* agora com o bit de efeitos */
    renderizar(2);
    CHECK_PX(10, 2, E5(6), E5(12), E5(12));

    /* Camada escondida pela janela deixa a de baixo virar o alvo 2 do blending */
    w16(R_WININ, 0x0023);
    renderizar(2);
    CHECK_PX(10, 2, E5(6), E5(12), E5(12));
}

static void preparar_sprite_solido(uint16_t cor_obj) {
    pal(0x100 + 1, cor_obj);
    for (int i = 0; i < 16; i++) vram(0x10000 + (uint32_t)i * 2, 0x1111);   /* tile 0 do OBJ */
    for (int i = 0; i < 128; i++) oam((uint32_t)i * 8, 0x0200);              /* todos desativados */
}

static void teste_janela_de_objetos(void) {
    printf("PPU: janela de objetos\n");

    cena_dois_fundos(VERMELHO, AZUL, 0);
    preparar_sprite_solido(VERDE);
    w16(R_DISPCNT, 0x0300 | 0x1000 | 0x8000 | 0x0040);         /* BG0 + BG1 + OBJ + janela de OBJ + 1D */
    w16(R_WINOUT, (0x0001 << 8) | 0x0002);                     /* dentro da janela de OBJ: BG0; fora: BG1 */
    oam(0, 0 | 0x0800);                                        /* Y = 0, modo 2 (janela de objetos) */
    oam(2, 20);                                                /* X = 20, 8x8 */
    oam(4, 0);

    renderizar(0);
    CHECK_PX(22, 0, 255, 0, 0);                                /* dentro: BG0, e o sprite verde NÃO é desenhado */
    CHECK_PX(20, 0, 255, 0, 0);
    CHECK_PX(27, 0, 255, 0, 0);
    CHECK_PX(28, 0, 0, 0, 255);                                /* fora: BG1 */
    CHECK_PX(19, 0, 0, 0, 255);
    renderizar(8);
    CHECK_PX(22, 8, 0, 0, 255);                                /* abaixo do sprite */

    /* Sem o bit 15 do DISPCNT, o sprite em modo 2 não vira janela (e continua invisível) */
    w16(R_DISPCNT, 0x0300 | 0x1000 | 0x0040);
    renderizar(0);
    CHECK_PX(22, 0, 255, 0, 0);                                /* BG0 por cima */

    /* Janela de objetos e WIN0 juntas: WIN0 tem prioridade */
    w16(R_DISPCNT, 0x0300 | 0x1000 | 0x8000 | 0x2000 | 0x0040);
    w16(R_WIN0H, (0 << 8) | 24);
    w16(R_WIN0V, (0 << 8) | 8);
    w16(R_WININ, 0x0002);                                      /* WIN0: BG1 */
    renderizar(0);
    CHECK_PX(22, 0, 0, 0, 255);                                /* WIN0 (BG1) vence a janela de objetos (BG0) */
    CHECK_PX(26, 0, 255, 0, 0);                                /* só janela de objetos: BG0 */
}

static void teste_objetos_semitransparentes(void) {
    printf("PPU: objetos semitransparentes\n");

    /* BG0 azul (prioridade 1) com sprite vermelho semitransparente por cima (prioridade 0) */
    limpar();
    pal(0, 0);
    pal(1, AZUL);
    for (int i = 0; i < 16; i++) vram(32 + i * 2, 0x1111);
    w16(R_BG0CNT, (8 << 8) | 1);
    for (int i = 0; i < 64; i++) vram(0x4000 + (uint32_t)i * 2, 1);
    preparar_sprite_solido(VERMELHO);
    w16(R_DISPCNT, 0x0100 | 0x1000 | 0x0040);
    oam(0, 0 | 0x0400);                                        /* modo 1: semitransparente */
    oam(2, 20);
    oam(4, 0);                                                 /* prioridade 0 */

    /* alvo 2 = BG0, EVA = EVB = 8: r = 31*8>>4 = 15, b = 31*8>>4 = 15 (o BLDCNT não precisa ter o OBJ como alvo 1) */
    w16(R_BLDCNT, (1 << 8));
    w16(R_BLDALPHA, (8 << 8) | 8);
    renderizar(0);
    CHECK_PX(22, 0, E5(15), 0, E5(15));
    CHECK_PX(40, 0, 0, 0, 255);                                /* fora do sprite: BG0 puro */

    /* Se o que está embaixo não é alvo 2, o sprite aparece normal */
    w16(R_BLDCNT, 0);
    renderizar(0);
    CHECK_PX(22, 0, 255, 0, 0);

    /* Sprite normal só mistura se o OBJ for alvo 1 no BLDCNT em modo alfa */
    oam(0, 0);                                                 /* modo 0 */
    w16(R_BLDCNT, (1 << 8));
    renderizar(0);
    CHECK_PX(22, 0, 255, 0, 0);
    w16(R_BLDCNT, (1 << 6) | (1 << 4) | (1 << 8));
    renderizar(0);
    CHECK_PX(22, 0, E5(15), 0, E5(15));

    /* Sprite semitransparente sobre o backdrop (alvo 2 = backdrop) */
    oam(0, 0 | 0x0400);
    pal(0, VERDE);
    w16(R_DISPCNT, 0x1000 | 0x0040);                           /* só OBJ */
    w16(R_BLDCNT, (1 << 13));
    renderizar(0);
    /* r = 31*8>>4 = 15, g = 31*8>>4 = 15 */
    CHECK_PX(22, 0, E5(15), E5(15), 0);
}

static void teste_mosaico(void) {
    printf("PPU: mosaico\n");

    /* --- fundo de texto: tile 3 com colunas alternadas, 4 linhas diferentes --- */
    limpar();
    pal(0, 0);
    pal(1, VERMELHO);
    pal(2, AZUL);
    vram(96 + 0, 0x2121); vram(96 + 2, 0x2121);                /* linha 0: 1,2,1,2,... */
    vram(96 + 4, 0x1212); vram(96 + 6, 0x1212);                /* linha 1: 2,1,2,1,... */
    vram(96 + 8, 0x1212); vram(96 + 10, 0x1212);               /* linha 2: 2,1,2,1,... */
    vram(96 + 12, 0x2121); vram(96 + 14, 0x2121);              /* linha 3: 1,2,1,2,... */
    vram(0x4000, 3);
    w16(R_DISPCNT, 0x0100);
    w16(R_BG0CNT, (8 << 8));

    /* Sem mosaico: padrão normal */
    renderizar(0);
    CHECK_PX(0, 0, 255, 0, 0);
    CHECK_PX(1, 0, 0, 0, 255);
    renderizar(1);
    CHECK_PX(0, 1, 0, 0, 255);

    /* Tamanho 2x2, mas o BG0CNT ainda sem o bit de mosaico: nada muda */
    w16(R_MOSAIC, 0x0011);
    renderizar(0);
    CHECK_PX(1, 0, 0, 0, 255);

    /* Com o bit 6 do BG0CNT: cada bloco de 2x2 repete o pixel do canto superior esquerdo */
    w16(R_BG0CNT, (8 << 8) | 0x40);
    renderizar(0);
    CHECK_PX(0, 0, 255, 0, 0);
    CHECK_PX(1, 0, 255, 0, 0);                                 /* repetiu o pixel 0 */
    CHECK_PX(2, 0, 255, 0, 0);
    CHECK_PX(3, 0, 255, 0, 0);
    renderizar(1);
    CHECK_PX(0, 1, 255, 0, 0);                                 /* linha 1 repete a linha 0 */
    CHECK_PX(1, 1, 255, 0, 0);
    renderizar(2);
    CHECK_PX(0, 2, 0, 0, 255);                                 /* linha 2 é a nova origem do bloco */
    CHECK_PX(1, 2, 0, 0, 255);
    renderizar(3);
    CHECK_PX(0, 3, 0, 0, 255);                                 /* linha 3 repete a 2 (sem mosaico seria vermelho) */

    /* Tamanho 4x1: horizontal 4, vertical 1 (MOSAIC bits 0-3 = 3, 4-7 = 0) */
    w16(R_MOSAIC, 0x0003);
    renderizar(1);
    CHECK_PX(0, 1, 0, 0, 255);                                 /* vertical 1: linha 1 é a própria */
    CHECK_PX(3, 1, 0, 0, 255);                                 /* horizontal 4: pixels 0-3 repetem o 0 */
    CHECK_PX(4, 1, 0, 0, 255);                                 /* bloco seguinte começa no pixel 4 (índice 2, azul) */

    /* --- bitmap (modo 3, BG2) --- */
    limpar();
    w16(R_DISPCNT, 0x0403);
    vram((0 * 240 + 0) * 2, VERMELHO);
    vram((0 * 240 + 1) * 2, VERDE);
    vram((0 * 240 + 2) * 2, AZUL);
    vram((0 * 240 + 4) * 2, VERDE);
    vram((0 * 240 + 5) * 2, AZUL);
    vram((1 * 240 + 0) * 2, AZUL);
    vram((4 * 240 + 0) * 2, AZUL);
    w16(R_BG2CNT, 0x0040);
    w16(R_MOSAIC, 0x0033);                                     /* 4x4 */
    renderizar(0);
    CHECK_PX(0, 0, 255, 0, 0);
    CHECK_PX(1, 0, 255, 0, 0);
    CHECK_PX(3, 0, 255, 0, 0);
    CHECK_PX(4, 0, 0, 255, 0);                                 /* novo bloco */
    CHECK_PX(5, 0, 0, 255, 0);
    renderizar(1);
    CHECK_PX(0, 1, 255, 0, 0);                                 /* linhas 1-3 repetem a linha 0 */
    renderizar(3);
    CHECK_PX(0, 3, 255, 0, 0);
    renderizar(4);
    CHECK_PX(0, 4, 0, 0, 255);                                 /* linha 4 começa um novo bloco vertical */
    w16(R_BG2CNT, 0x0000);                                     /* sem o bit: sem mosaico */
    renderizar(0);
    CHECK_PX(1, 0, 0, 255, 0);

    /* --- fundo afim (modo 2, BG2, matriz identidade) --- */
    limpar();
    pal(0, 0);
    pal(9, VERDE);
    pal(10, VERMELHO);
    w16(R_DISPCNT, 0x0402);
    w16(R_BG2CNT, (8 << 8) | 0x40);
    w16(0x04000020, 0x100);
    w16(0x04000026, 0x100);
    for (int i = 0; i < 4; i++) vram(64 + (uint32_t)i * 2, 0x0A09);   /* tile 1 (8bpp), linha 0: 9,10,9,10,... */
    vram(0x4000, 0x0001);
    w16(R_MOSAIC, 0x0001);                                     /* 2x1 */
    renderizar(0);
    CHECK_PX(0, 0, 0, 255, 0);
    CHECK_PX(1, 0, 0, 255, 0);                                 /* repete o pixel 0 (verde) em vez de mostrar o 10 (vermelho) */
    CHECK_PX(2, 0, 0, 255, 0);
    w16(R_MOSAIC, 0x0000);
    renderizar(0);
    CHECK_PX(1, 0, 255, 0, 0);
}

static void teste_mosaico_de_objetos(void) {
    printf("PPU: mosaico de objetos\n");

    limpar();
    pal(0, 0);
    pal(0x100 + 1, VERMELHO);
    pal(0x100 + 2, AZUL);
    for (int i = 0; i < 128; i++) oam((uint32_t)i * 8, 0x0200);
    vram(0x10000 + 0, 0x2121); vram(0x10000 + 2, 0x2121);      /* linha 0: 1,2,1,2,... */
    vram(0x10000 + 4, 0x1212); vram(0x10000 + 6, 0x1212);      /* linha 1: 2,1,2,1,... */
    w16(R_DISPCNT, 0x1040);
    oam(0, 0);
    oam(2, 20);
    oam(4, 0);

    renderizar(0);
    CHECK_PX(20, 0, 255, 0, 0);
    CHECK_PX(21, 0, 0, 0, 255);
    renderizar(1);
    CHECK_PX(20, 1, 0, 0, 255);

    /* Bit de mosaico no sprite, mas tamanho 1x1: sem efeito */
    w16(R_MOSAIC, 0x0000);
    oam(0, 0 | 0x1000);
    renderizar(0);
    CHECK_PX(21, 0, 0, 0, 255);

    /* Tamanho 2x2 para objetos (MOSAIC bits 8-15) */
    w16(R_MOSAIC, 0x1100);
    renderizar(0);
    CHECK_PX(20, 0, 255, 0, 0);
    CHECK_PX(21, 0, 255, 0, 0);                                /* repetiu o pixel 0 */
    CHECK_PX(22, 0, 255, 0, 0);
    renderizar(1);
    CHECK_PX(20, 1, 255, 0, 0);                                /* linha 1 repete a linha 0 */
    CHECK_PX(21, 1, 255, 0, 0);

    /* O mosaico de fundos (bits 0-7) não afeta objetos */
    w16(R_MOSAIC, 0x0033);
    renderizar(0);
    CHECK_PX(21, 0, 0, 0, 255);

    /* Sprite sem o bit de mosaico não é afetado mesmo com o tamanho configurado */
    w16(R_MOSAIC, 0x1100);
    oam(0, 0);
    renderizar(0);
    CHECK_PX(21, 0, 0, 0, 255);
}

int main(void) {
    teste_alfa();
    teste_brilho();
    teste_janelas();
    teste_janela_de_objetos();
    teste_objetos_semitransparentes();
    teste_mosaico();
    teste_mosaico_de_objetos();

    printf("\ntest_ppu_fx: %d verificações, %d falhas\n", total, falhas);
    return falhas ? 1 : 0;
}
