/* Testes das SWIs da BIOS (HLE) de matemática, descompressão e transformações afins.
   Os valores esperados vêm de contas feitas à mão (árvores de Huffman, campos de bits, filtros de
   diferença) e da libm do host (ArcTan/ArcTan2/seno/cosseno, com tolerância: esses resultados são
   aproximações, não bit a bit iguais aos da BIOS real). Roda no PC com ASan/UBSan. */
#include <math.h>
#include <string.h>
#include <stdlib.h>
#include "teste.h"
#include "cpu_arm.h"
#include "cpu_memoria.h"
#include "gba_bios.h"

/* -std=c11 não define M_PI */
#define PI_REAL 3.14159265358979323846

#define EWRAM 0x02000000u
#define VRAM  0x06000000u

static void limpar(void) {
    gba_memoria_reset();
    cpu_arm_reset();
}

/* Chama o SWI com r0..r3 e devolve r0 */
static uint32_t swi(uint8_t n, uint32_t r0, uint32_t r1, uint32_t r2, uint32_t r3) {
    cpu.registradores[0] = r0;
    cpu.registradores[1] = r1;
    cpu.registradores[2] = r2;
    cpu.registradores[3] = r3;
    int ret = gba_bios_swi(n);
    CHECK_EQ(ret, 1);
    return cpu.registradores[0];
}

static void w8(uint32_t a, uint8_t v)   { gba_memoria_escrever8(a, v); }
static void w16(uint32_t a, uint16_t v) { gba_memoria_escrever16(a, v); }
static void w32(uint32_t a, uint32_t v) { gba_memoria_escrever32(a, v); }
static uint8_t  r8(uint32_t a)  { return gba_memoria_ler8(a); }
static uint16_t r16(uint32_t a) { return gba_memoria_ler16(a); }
static uint32_t r32(uint32_t a) { return gba_memoria_ler32(a); }

/* Ângulo em unidades de 1/65536 de volta, calculado com a libm */
static int32_t unidades(double rad) { return (int32_t)lround(rad * 65536.0 / (2.0 * PI_REAL)); }

/* Distância entre dois ângulos de 16 bits (circular) */
static int32_t dist_circular(uint32_t a, uint32_t b) {
    int32_t d = (int32_t)((a - b) & 0xFFFFu);
    if (d > 0x8000) d -= 0x10000;
    return d < 0 ? -d : d;
}

/* ---- ArcTan (0x09) ---------------------------------------------------------------------- */
static void teste_arctan(void) {
    limpar();
    CHECK_EQ(swi(0x09, 0, 0, 0, 0), 0);
    CHECK_NEAR(swi(0x09, 0x4000, 0, 0, 0), 0x2000, 1);                   /* tan = 1 -> 45 graus */
    CHECK_NEAR(swi(0x09, 0xC000, 0, 0, 0), -0x2000, 1);                  /* tan = -1 -> -45 graus */
    CHECK_NEAR(swi(0x09, 0x7FFF, 0, 0, 0), 11548, 2);                    /* tan ~ 2: 63,43 graus */
    CHECK(((int32_t)swi(0x09, 0x7FFF, 0, 0, 0)) < 0x4000);               /* nunca passa de 90 graus */

    /* Varre os 65536 valores possíveis (s16) contra atan() da libm */
    int32_t pior = 0;
    for (int32_t t = -32768; t <= 32767; t++) {
        int32_t obtido = (int32_t)swi(0x09, (uint32_t)(uint16_t)t, 0, 0, 0);
        int32_t esperado = unidades(atan((double)t / 16384.0));
        int32_t d = obtido - esperado;
        if (d < 0) d = -d;
        if (d > pior) pior = d;
        if (d > 2) { CHECK_NEAR(obtido, esperado, 2); }
        /* os bits altos de r0 são ignorados (entrada é s16) */
        if ((t & 0xFFF) == 0) CHECK_EQ(swi(0x09, ((uint32_t)(uint16_t)t) | 0xABCD0000u, 0, 0, 0), (uint32_t)obtido);
        /* ímpar: atan(-x) = -atan(x) */
        if (t > 0 && t <= 32767 && (t % 997) == 0) {
            CHECK_EQ(swi(0x09, (uint32_t)(uint16_t)(-t), 0, 0, 0), (uint32_t)(-obtido));
        }
    }
    total++;                                                             /* conta a varredura como uma verificação */
    CHECK(pior <= 2);
    printf("  ArcTan: erro maximo na varredura = %d unidade(s) de 1/65536 de volta\n", pior);
}

/* ---- ArcTan2 (0x0A) --------------------------------------------------------------------- */
static void teste_arctan2(void) {
    limpar();
    CHECK_EQ(swi(0x0A, 0, 0, 0, 0), 0);                                  /* (0,0) -> 0 */
    CHECK_EQ(swi(0x0A, 1, 0, 0, 0), 0x0000);                             /* +X */
    CHECK_EQ(swi(0x0A, 0, 1, 0, 0), 0x4000);                             /* +Y */
    CHECK_EQ(swi(0x0A, 0xFFFF, 0, 0, 0), 0x8000);                        /* -X (x = -1) */
    CHECK_EQ(swi(0x0A, 0, 0xFFFF, 0, 0), 0xC000);                        /* -Y */
    CHECK_NEAR(swi(0x0A, 100, 100, 0, 0), 0x2000, 1);
    CHECK_NEAR(swi(0x0A, (uint16_t)-100, 100, 0, 0), 0x6000, 1);
    CHECK_NEAR(swi(0x0A, (uint16_t)-100, (uint16_t)-100, 0, 0), 0xA000, 1);
    CHECK_NEAR(swi(0x0A, 100, (uint16_t)-100, 0, 0), 0xE000, 1);
    CHECK_EQ(swi(0x0A, 0x8000, 0, 0, 0), 0x8000);                        /* x = -32768 */

    int32_t pior = 0;
    int passos[] = { 1, 2, 3, 7, 50, 255, 1000, 4096, 12345, 32767 };
    int n = (int)(sizeof passos / sizeof passos[0]);
    for (int a = -n; a < n; a++) {
        for (int b = -n; b < n; b++) {
            int32_t x = (a < 0 ? -passos[-a - 1] : passos[a]);
            int32_t y = (b < 0 ? -passos[-b - 1] : passos[b]);
            uint32_t obtido = swi(0x0A, (uint16_t)x, (uint16_t)y, 0, 0);
            uint32_t esperado = (uint32_t)unidades(atan2((double)y, (double)x)) & 0xFFFFu;
            CHECK(obtido <= 0xFFFFu);
            int32_t d = dist_circular(obtido, esperado);
            if (d > pior) pior = d;
            CHECK(d <= 3);
        }
    }
    /* varre uma circunferência inteira com raio grande */
    for (int i = 0; i < 4096; i++) {
        double ang = (double)i * 2.0 * PI_REAL / 4096.0;
        int32_t x = (int32_t)lround(30000.0 * cos(ang)), y = (int32_t)lround(30000.0 * sin(ang));
        uint32_t obtido = swi(0x0A, (uint16_t)x, (uint16_t)y, 0, 0);
        uint32_t esperado = (uint32_t)unidades(atan2((double)y, (double)x)) & 0xFFFFu;
        int32_t d = dist_circular(obtido, esperado);
        if (d > pior) pior = d;
        CHECK(d <= 3);
    }
    printf("  ArcTan2: erro maximo = %d unidade(s)\n", pior);
}

/* ---- BgAffineSet (0x0E) ----------------------------------------------------------------- */
static void bg_origem(uint32_t p, int32_t ox, int32_t oy, int16_t cx, int16_t cy,
                      int16_t sx, int16_t sy, uint16_t theta) {
    w32(p, (uint32_t)ox); w32(p + 4, (uint32_t)oy);
    w16(p + 8, (uint16_t)cx); w16(p + 10, (uint16_t)cy);
    w16(p + 12, (uint16_t)sx); w16(p + 14, (uint16_t)sy);
    w16(p + 16, theta);
}

static void teste_bg_affine(void) {
    limpar();
    const uint32_t src = EWRAM, dst = EWRAM + 0x100;

    /* identidade, escala 1.0 (0x100): pa = pd = 0x100, pb = pc = 0, ponto de partida = origem - centro */
    bg_origem(src, 0x1000, 0x2000, 10, 20, 0x100, 0x100, 0);
    swi(0x0E, src, dst, 1, 0);
    CHECK_EQ(r16(dst), 0x0100);
    CHECK_EQ(r16(dst + 2), 0);
    CHECK_EQ(r16(dst + 4), 0);
    CHECK_EQ(r16(dst + 6), 0x0100);
    CHECK_EQ(r32(dst + 8),  0x1000u - 256u * 10u);
    CHECK_EQ(r32(dst + 12), 0x2000u - 256u * 20u);

    /* 90 graus (theta = 0x4000): pa = pd = 0, pb = -0x100, pc = +0x100 */
    bg_origem(src, 0, 0, 5, 7, 0x100, 0x100, 0x4000);
    swi(0x0E, src, dst, 1, 0);
    CHECK_EQ(r16(dst), 0);
    CHECK_EQ(r16(dst + 2), 0xFF00);
    CHECK_EQ(r16(dst + 4), 0x0100);
    CHECK_EQ(r16(dst + 6), 0);
    CHECK_EQ(r32(dst + 8),  (uint32_t)(0 - (-256 * 7)));                 /* ox - (pa*cx + pb*cy) */
    CHECK_EQ(r32(dst + 12), (uint32_t)(0 - (256 * 5)));                  /* oy - (pc*cx + pd*cy) */

    /* 180 graus: sinal trocado em pa e pd */
    bg_origem(src, 0, 0, 0, 0, 0x100, 0x100, 0x8000);
    swi(0x0E, src, dst, 1, 0);
    CHECK_EQ(r16(dst), 0xFF00);
    CHECK_EQ(r16(dst + 6), 0xFF00);
    CHECK_EQ(r16(dst + 2), 0);
    CHECK_EQ(r16(dst + 4), 0);

    /* escalas diferentes e espelhamento */
    bg_origem(src, 0, 0, 0, 0, (int16_t)-0x200, 0x80, 0);
    swi(0x0E, src, dst, 1, 0);
    CHECK_EQ(r16(dst), 0xFE00);                                          /* -2.0 */
    CHECK_EQ(r16(dst + 6), 0x0080);                                      /* 0.5 */

    /* todos os 256 ângulos x seno/cosseno da libm (tolerância de 1 em 256) */
    for (int i = 0; i < 256; i++) {
        double ang = i * 2.0 * PI_REAL / 256.0;
        bg_origem(src, 0, 0, 0, 0, 0x100, 0x100, (uint16_t)(i << 8));
        swi(0x0E, src, dst, 1, 0);
        CHECK_NEAR((int16_t)r16(dst),      lround(256.0 * cos(ang)), 1);
        CHECK_NEAR((int16_t)r16(dst + 2), -lround(256.0 * sin(ang)), 1);
        CHECK_NEAR((int16_t)r16(dst + 4),  lround(256.0 * sin(ang)), 1);
        CHECK_NEAR((int16_t)r16(dst + 6),  lround(256.0 * cos(ang)), 1);
        /* só o byte alto do ângulo conta */
        bg_origem(src, 0, 0, 0, 0, 0x100, 0x100, (uint16_t)((i << 8) | 0xFF));
        uint16_t a0 = r16(dst), b0 = r16(dst + 2);
        swi(0x0E, src, dst, 1, 0);
        CHECK_EQ(r16(dst), a0);
        CHECK_EQ(r16(dst + 2), b0);
    }

    /* várias entradas seguidas: origem 20 bytes, destino 16 bytes */
    bg_origem(src,      0x100, 0x200, 0, 0, 0x100, 0x100, 0);
    bg_origem(src + 20, 0x300, 0x400, 0, 0, 0x200, 0x200, 0);
    for (int i = 0; i < 48; i++) w8(dst + i, 0xEE);
    swi(0x0E, src, dst, 2, 0);
    CHECK_EQ(r16(dst), 0x0100);
    CHECK_EQ(r32(dst + 8), 0x100);
    CHECK_EQ(r16(dst + 16), 0x0200);
    CHECK_EQ(r32(dst + 24), 0x300);
    CHECK_EQ(r32(dst + 28), 0x400);
    CHECK_EQ(r8(dst + 32), 0xEE);                                        /* nada além das 2 entradas */

    /* ponto de partida com valores extremos não estoura (aritmética com volta) */
    bg_origem(src, (int32_t)0x7FFFFFFF, (int32_t)0x80000000, (int16_t)-32768, 32767, (int16_t)-32768, 32767, 0x2000);
    swi(0x0E, src, dst, 1, 0);
    CHECK(1);
}

/* ---- ObjAffineSet (0x0F) ---------------------------------------------------------------- */
static void teste_obj_affine(void) {
    limpar();
    const uint32_t src = EWRAM, dst = EWRAM + 0x100;

    /* origem: sx, sy (8.8), theta */
    w16(src, 0x100); w16(src + 2, 0x100); w16(src + 4, 0);
    w16(src + 8, 0x200); w16(src + 10, 0x80); w16(src + 12, 0);

    /* passo 2: parâmetros seguidos */
    for (int i = 0; i < 32; i++) w8(dst + i, 0xEE);
    swi(0x0F, src, dst, 2, 2);
    CHECK_EQ(r16(dst), 0x100);   CHECK_EQ(r16(dst + 2), 0);
    CHECK_EQ(r16(dst + 4), 0);   CHECK_EQ(r16(dst + 6), 0x100);
    CHECK_EQ(r16(dst + 8), 0x200); CHECK_EQ(r16(dst + 10), 0);
    CHECK_EQ(r16(dst + 12), 0);    CHECK_EQ(r16(dst + 14), 0x80);
    CHECK_EQ(r8(dst + 16), 0xEE);

    /* passo 8: direto na OAM (um parâmetro a cada 8 bytes, o resto fica intacto) */
    for (int i = 0; i < 96; i++) w8(dst + i, 0xEE);
    swi(0x0F, src, dst, 2, 8);
    CHECK_EQ(r16(dst), 0x100);       CHECK_EQ(r16(dst + 8), 0);
    CHECK_EQ(r16(dst + 16), 0);      CHECK_EQ(r16(dst + 24), 0x100);
    CHECK_EQ(r16(dst + 32), 0x200);  CHECK_EQ(r16(dst + 40), 0);
    CHECK_EQ(r16(dst + 48), 0);      CHECK_EQ(r16(dst + 56), 0x80);
    CHECK_EQ(r16(dst + 2), 0xEEEE);                                      /* atributos da OAM intactos */
    CHECK_EQ(r16(dst + 6), 0xEEEE);
    CHECK_EQ(r16(dst + 34), 0xEEEE);

    /* rotação de 90 graus e espelhamento */
    w16(src, 0x100); w16(src + 2, (uint16_t)-0x100); w16(src + 4, 0x4000);
    swi(0x0F, src, dst, 1, 2);
    CHECK_EQ(r16(dst), 0);                                               /* pa = sx*cos = 0 */
    CHECK_EQ(r16(dst + 2), 0xFF00);                                      /* pb = -sx*sin = -1.0 */
    CHECK_EQ(r16(dst + 4), 0xFF00);                                      /* pc = sy*sin = -1.0 */
    CHECK_EQ(r16(dst + 6), 0);                                           /* pd = sy*cos = 0 */
}

/* ---- BitUnPack (0x10) ------------------------------------------------------------------- */
static void info_unpack(uint32_t p, uint16_t tam, uint8_t larg_origem, uint8_t larg_destino, uint32_t offset) {
    w16(p, tam); w8(p + 2, larg_origem); w8(p + 3, larg_destino); w32(p + 4, offset);
}

static void teste_bit_unpack(void) {
    limpar();
    const uint32_t src = EWRAM, dst = EWRAM + 0x100, info = EWRAM + 0x200;

    /* 1 bpp -> 4 bpp: 0xB1 = bits (do menor) 1,0,0,0,1,1,0,1 */
    w8(src, 0xB1);
    info_unpack(info, 1, 1, 4, 0);
    w32(dst, 0xDEADBEEF);
    swi(0x10, src, dst, info, 0);
    CHECK_EQ(r32(dst), 0x10110001);

    /* offset só nos valores diferentes de zero */
    w8(src, 0x05);                                                       /* bits: 1,0,1,0,0,0,0,0 */
    info_unpack(info, 1, 1, 8, 0x20);
    w32(dst, 0); w32(dst + 4, 0xFFFFFFFF);
    swi(0x10, src, dst, info, 0);
    CHECK_EQ(r32(dst), 0x00210021);
    CHECK_EQ(r32(dst + 4), 0);

    /* bit 31 do offset: soma também aos zeros */
    info_unpack(info, 1, 1, 8, 0x80000020u);
    swi(0x10, src, dst, info, 0);
    CHECK_EQ(r32(dst), 0x20212021);
    CHECK_EQ(r32(dst + 4), 0x20202020);

    /* 2 bpp -> 16 bpp: 0xE4 = campos 0,1,2,3 */
    w8(src, 0xE4);
    info_unpack(info, 1, 2, 16, 0);
    swi(0x10, src, dst, info, 0);
    CHECK_EQ(r32(dst), 0x00010000);
    CHECK_EQ(r32(dst + 4), 0x00030002);

    /* 4 bpp -> 32 bpp, com e sem offset */
    w8(src, 0x21);
    info_unpack(info, 1, 4, 32, 0);
    swi(0x10, src, dst, info, 0);
    CHECK_EQ(r32(dst), 1);
    CHECK_EQ(r32(dst + 4), 2);
    info_unpack(info, 1, 4, 32, 0x100);
    swi(0x10, src, dst, info, 0);
    CHECK_EQ(r32(dst), 0x101);
    CHECK_EQ(r32(dst + 4), 0x102);

    /* 8 bpp -> 8 bpp: cópia, vários bytes de origem */
    for (int i = 0; i < 8; i++) w8(src + i, (uint8_t)(0x10 * i + 1));
    info_unpack(info, 8, 8, 8, 0);
    swi(0x10, src, dst, info, 0);
    CHECK_EQ(r32(dst), 0x31211101);
    CHECK_EQ(r32(dst + 4), 0x71615141);

    /* o resultado do campo é cortado na largura de destino */
    w32(src, 0xFFFFFFFFu);
    info_unpack(info, 4, 4, 4, 0xF);                                     /* 4 -> 4, offset 0xF: 0xF+0xF = 0x1E -> 0xE */
    swi(0x10, src, dst, info, 0);
    CHECK_EQ(r32(dst), 0xEEEEEEEEu);

    /* menos de 32 bits de saída: nenhuma palavra completa, nada é gravado */
    w32(dst, 0x12345678);
    info_unpack(info, 1, 4, 4, 0);
    swi(0x10, src, dst, info, 0);
    CHECK_EQ(r32(dst), 0x12345678);

    /* larguras inválidas não gravam nada */
    w32(dst, 0x12345678);
    info_unpack(info, 1, 3, 8, 0);
    swi(0x10, src, dst, info, 0);
    CHECK_EQ(r32(dst), 0x12345678);
    info_unpack(info, 1, 4, 12, 0);
    swi(0x10, src, dst, info, 0);
    CHECK_EQ(r32(dst), 0x12345678);

    /* grava na VRAM (só escritas de 16 e 32 bits) */
    w8(src, 0xB1);
    info_unpack(info, 1, 1, 4, 0);
    swi(0x10, src, VRAM, info, 0);
    CHECK_EQ(r32(VRAM), 0x10110001);
}

/* ---- HuffUnComp (0x13) ------------------------------------------------------------------ */
/* Árvore: A = 0, B = 10, C = 11. Tabela (8 bytes a partir de src + 4):
   [tamanho=3] [raiz=0x80] [A] [nó X=0xC0] [B] [C] [pad] [pad]. */
static void monta_arvore(uint32_t src, uint8_t a, uint8_t b, uint8_t c) {
    w8(src + 4, 3);
    w8(src + 5, 0x80);
    w8(src + 6, a);
    w8(src + 7, 0xC0);
    w8(src + 8, b);
    w8(src + 9, c);
    w8(src + 10, 0);
    w8(src + 11, 0);
}

static void teste_huffman(void) {
    limpar();
    const uint32_t src = EWRAM, dst = EWRAM + 0x1000;

    /* dados de 8 bits: A B C A A B (6 bytes) -> 0 10 11 0 0 10 = 010110010... */
    w32(src, 0x28 | (6u << 8));
    monta_arvore(src, 0x41, 0x42, 0x43);
    w32(src + 12, 0x59000000u);
    for (int i = 0; i < 12; i++) w8(dst + i, 0xEE);
    swi(0x13, src, dst, 0, 0);
    CHECK_EQ(r32(dst), 0x41434241);                                      /* A B C A */
    CHECK_EQ(r8(dst + 4), 0x41);
    CHECK_EQ(r8(dst + 5), 0x42);
    CHECK_EQ(r8(dst + 6), 0xEE);                                         /* nada além do tamanho pedido */

    /* dados de 4 bits (menor nibble primeiro): 1 2 3 1 1 2 3 3 -> 0 10 11 0 0 10 11 11 */
    w32(src, 0x24 | (4u << 8));
    monta_arvore(src, 0x1, 0x2, 0x3);
    w32(src + 12, 0x59780000u);
    for (int i = 0; i < 12; i++) w8(dst + i, 0xEE);
    swi(0x13, src, dst, 0, 0);
    CHECK_EQ(r32(dst), 0x33211321);
    CHECK_EQ(r8(dst + 4), 0xEE);

    /* fluxo longo, atravessando várias palavras de 32 bits: 200 símbolos pseudoaleatórios */
    {
        uint8_t simbolos[200];
        uint32_t semente = 12345;
        for (int i = 0; i < 200; i++) {
            semente = semente * 1103515245u + 12345u;
            simbolos[i] = (uint8_t)((semente >> 16) % 3);
        }
        uint32_t palavra = 0; int bits = 0; uint32_t fluxo = src + 12;
        for (int i = 0; i < 200; i++) {
            uint32_t codigo = simbolos[i] == 0 ? 0u : (simbolos[i] == 1 ? 2u : 3u);
            int comp = simbolos[i] == 0 ? 1 : 2;
            for (int k = comp - 1; k >= 0; k--) {
                palavra = (palavra << 1) | ((codigo >> k) & 1u);
                if (++bits == 32) { w32(fluxo, palavra); fluxo += 4; palavra = 0; bits = 0; }
            }
        }
        if (bits) w32(fluxo, palavra << (32 - bits));
        w32(src, 0x28 | (200u << 8));
        monta_arvore(src, 'x', 'y', 'z');
        for (int i = 0; i < 208; i++) w8(dst + i, 0xEE);
        swi(0x13, src, dst, 0, 0);
        int ok = 1;
        for (int i = 0; i < 200; i++) if (r8(dst + i) != (uint8_t)("xyz"[simbolos[i]])) ok = 0;
        CHECK(ok);
        CHECK_EQ(r8(dst + 200), 0xEE);
    }

    /* tipo de cabeçalho errado: não grava nada */
    w32(src, 0x18 | (4u << 8));
    w32(dst, 0x77777777);
    swi(0x13, src, dst, 0, 0);
    CHECK_EQ(r32(dst), 0x77777777);
    /* tamanho de dado inválido */
    w32(src, 0x23 | (4u << 8));
    swi(0x13, src, dst, 0, 0);
    CHECK_EQ(r32(dst), 0x77777777);

    /* árvore malformada (todos os nós internos, sem folhas): precisa terminar sem gravar.
       A memória é zerada antes para que a "árvore" não encontre folhas em dados antigos. */
    limpar();
    w32(src, 0x28 | (4u << 8));
    w8(src + 4, 3);
    for (int i = 5; i < 12; i++) w8(src + i, 0x00);
    w32(src + 12, 0);
    w32(dst, 0x77777777);
    swi(0x13, src, dst, 0, 0);
    CHECK_EQ(r32(dst), 0x77777777);
}

/* ---- Diff8 / Diff16 (0x16, 0x17, 0x18) -------------------------------------------------- */
static void teste_diff(void) {
    limpar();
    const uint32_t src = EWRAM, dst = EWRAM + 0x100;

    /* Diff8 -> WRAM: 10, +1, +1, +255 (volta 1), +5 */
    w32(src, 0x81 | (5u << 8));
    const uint8_t d8[5] = { 10, 1, 1, 0xFF, 5 };
    for (int i = 0; i < 5; i++) w8(src + 4 + i, d8[i]);
    for (int i = 0; i < 8; i++) w8(dst + i, 0xEE);
    swi(0x16, src, dst, 0, 0);
    CHECK_EQ(r8(dst), 10);
    CHECK_EQ(r8(dst + 1), 11);
    CHECK_EQ(r8(dst + 2), 12);
    CHECK_EQ(r8(dst + 3), 11);                                           /* 12 + 255 = 267 -> 11 */
    CHECK_EQ(r8(dst + 4), 16);
    CHECK_EQ(r8(dst + 5), 0xEE);                                         /* WRAM: escrita byte a byte */

    /* Diff8 -> VRAM (16 bits por vez), tamanho par */
    w32(src, 0x81 | (4u << 8));
    w8(src + 4, 100); w8(src + 5, 1); w8(src + 6, 2); w8(src + 7, 3);
    swi(0x17, src, VRAM, 0, 0);
    CHECK_EQ(r16(VRAM), (uint16_t)(100 | (101 << 8)));
    CHECK_EQ(r16(VRAM + 2), (uint16_t)(103 | (106 << 8)));

    /* tipo errado: não grava */
    w32(src, 0x41 | (4u << 8));
    w8(dst, 0x55);
    swi(0x16, src, dst, 0, 0);
    CHECK_EQ(r8(dst), 0x55);

    /* tamanho zero não grava e não trava */
    w32(src, 0x81);
    swi(0x16, src, dst, 0, 0);
    CHECK_EQ(r8(dst), 0x55);

    /* Diff16: 1000, +5, -1, +100 */
    w32(src, 0x82 | (8u << 8));
    w16(src + 4, 1000); w16(src + 6, 5); w16(src + 8, 0xFFFF); w16(src + 10, 100);
    for (int i = 0; i < 12; i++) w8(dst + i, 0xEE);
    swi(0x18, src, dst, 0, 0);
    CHECK_EQ(r16(dst), 1000);
    CHECK_EQ(r16(dst + 2), 1005);
    CHECK_EQ(r16(dst + 4), 1004);
    CHECK_EQ(r16(dst + 6), 1104);
    CHECK_EQ(r16(dst + 8), 0xEEEE);

    /* Diff16 com estouro de 16 bits */
    w32(src, 0x82 | (4u << 8));
    w16(src + 4, 0xFFFE); w16(src + 6, 5);
    swi(0x18, src, dst, 0, 0);
    CHECK_EQ(r16(dst), 0xFFFE);
    CHECK_EQ(r16(dst + 2), 3);
}

/* ---- Pequenos: GetBiosChecksum, SoundBiasChange, SWI desconhecido ----------------------- */
static void teste_pequenos(void) {
    limpar();
    CHECK_EQ(swi(0x0D, 0, 0, 0, 0), 0xBAAE187Fu);

    /* SoundBiasChange: r0 != 0 -> nível 0x200, r0 == 0 -> 0 (bits 10-15 preservados) */
    gba_io_escrever_cru16(0x88, 0xC3FF);
    swi(0x19, 1, 0, 0, 0);
    CHECK_EQ(gba_io_ler_cru16(0x88), 0xC200);
    swi(0x19, 0, 0, 0, 0);
    CHECK_EQ(gba_io_ler_cru16(0x88), 0xC000);
    swi(0x19, 0x12345678, 0, 0, 0);
    CHECK_EQ(gba_io_ler_cru16(0x88), 0xC200);

    /* SWI sem implementação: ignorado, registradores intactos, a CPU segue */
    cpu.registradores[0] = 0x1234; cpu.registradores[1] = 0x5678;
    CHECK_EQ(gba_bios_swi(0x1F), 1);
    CHECK_EQ(cpu.registradores[0], 0x1234);
    CHECK_EQ(cpu.registradores[1], 0x5678);
    CHECK_EQ(gba_bios_swi(0x2A), 1);
}

int main(void) {
    teste_arctan();
    teste_arctan2();
    teste_bg_affine();
    teste_obj_affine();
    teste_bit_unpack();
    teste_huffman();
    teste_diff();
    teste_pequenos();

    printf("\ntest_bios: %d verificações, %d falhas\n", total, falhas);
    return falhas ? 1 : 0;
}
