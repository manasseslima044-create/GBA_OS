#include "gba_bios.h"
#include "cpu_arm.h"
#include "cpu_memoria.h"
#include <stdint.h>

#define ENDERECO_FLAGS_INTR  0x03007FF8u   /* flags que o handler do jogo atualiza para IntrWait */

/* --------------------------------------------------------------------------
   Vetores de exceção e tratador de IRQ
   -------------------------------------------------------------------------- */

static void escrever_palavra(uint8_t* bios, uint32_t off, uint32_t valor) {
    bios[off]     = (uint8_t)(valor & 0xFF);
    bios[off + 1] = (uint8_t)((valor >> 8) & 0xFF);
    bios[off + 2] = (uint8_t)((valor >> 16) & 0xFF);
    bios[off + 3] = (uint8_t)((valor >> 24) & 0xFF);
}

void gba_bios_instalar(uint8_t* bios) {
    const uint32_t b_ponto = 0xEAFFFFFEu;   /* b .   (fica parado) */

    /* Vetores 0x00..0x1C: tudo "b ." exceto o IRQ, que salta para 0x128 */
    for (uint32_t v = 0; v < 8; v++) escrever_palavra(bios, v * 4, b_ponto);
    escrever_palavra(bios, 0x18, 0xEA000042u);          /* b 0x128 */

    /* Tratador de IRQ (mesmo protocolo do BIOS real: o jogo instala seu handler em 0x03007FFC) */
    escrever_palavra(bios, 0x128, 0xE92D500Fu);         /* stmfd sp!, {r0-r3, r12, lr} */
    escrever_palavra(bios, 0x12C, 0xE3A00301u);         /* mov   r0, #0x04000000       */
    escrever_palavra(bios, 0x130, 0xE28FE000u);         /* add   lr, pc, #0            */
    escrever_palavra(bios, 0x134, 0xE510F004u);         /* ldr   pc, [r0, #-4]         */
    escrever_palavra(bios, 0x138, 0xE8BD500Fu);         /* ldmfd sp!, {r0-r3, r12, lr} */
    escrever_palavra(bios, 0x13C, 0xE25EF004u);         /* subs  pc, lr, #4            */
}

/* --------------------------------------------------------------------------
   Aritmética
   -------------------------------------------------------------------------- */

static void bios_div(int32_t numerador, int32_t denominador) {
    int32_t quociente, resto;

    if (denominador == 0) {
        /* O BIOS real trava; aqui devolvemos um resultado definido para não congelar o jogo */
        quociente = (numerador < 0) ? -1 : 1;
        resto = numerador;
    } else if (denominador == -1) {
        quociente = (int32_t)(0u - (uint32_t)numerador);   /* evita overflow de INT_MIN / -1 */
        resto = 0;
    } else {
        quociente = numerador / denominador;
        resto = numerador % denominador;
    }

    cpu.registradores[0] = (uint32_t)quociente;
    cpu.registradores[1] = (uint32_t)resto;
    cpu.registradores[3] = (uint32_t)(quociente < 0 ? (0u - (uint32_t)quociente) : (uint32_t)quociente);
}

static uint32_t raiz_inteira(uint32_t n) {
    uint32_t resultado = 0;
    uint32_t bit = 1u << 30;
    while (bit > n) bit >>= 2;
    while (bit != 0) {
        if (n >= resultado + bit) {
            n -= resultado + bit;
            resultado = (resultado >> 1) + bit;
        } else {
            resultado >>= 1;
        }
        bit >>= 2;
    }
    return resultado;
}

/* --------------------------------------------------------------------------
   Cópia / preenchimento
   -------------------------------------------------------------------------- */

static void bios_cpuset(uint32_t src, uint32_t dst, uint32_t modo) {
    uint32_t qtd = modo & 0x1FFFFF;
    int preencher = (modo >> 24) & 1;
    int largo = (modo >> 26) & 1;

    if (largo) {
        src &= ~3u; dst &= ~3u;
        uint32_t valor = gba_memoria_ler32(src);
        for (uint32_t i = 0; i < qtd; i++) {
            if (!preencher) { valor = gba_memoria_ler32(src); src += 4; }
            gba_memoria_escrever32(dst, valor);
            dst += 4;
        }
    } else {
        src &= ~1u; dst &= ~1u;
        uint16_t valor = gba_memoria_ler16(src);
        for (uint32_t i = 0; i < qtd; i++) {
            if (!preencher) { valor = gba_memoria_ler16(src); src += 2; }
            gba_memoria_escrever16(dst, valor);
            dst += 2;
        }
    }
}

static void bios_cpufastset(uint32_t src, uint32_t dst, uint32_t modo) {
    uint32_t qtd = (modo & 0x1FFFFF);
    qtd = (qtd + 7) & ~7u;                 /* sempre múltiplos de 8 palavras */
    int preencher = (modo >> 24) & 1;
    src &= ~3u; dst &= ~3u;

    uint32_t valor = gba_memoria_ler32(src);
    for (uint32_t i = 0; i < qtd; i++) {
        if (!preencher) { valor = gba_memoria_ler32(src); src += 4; }
        gba_memoria_escrever32(dst, valor);
        dst += 4;
    }
}

/* --------------------------------------------------------------------------
   Descompressão (LZ77 e RLE)
   O destino pode ser VRAM, onde só é possível escrever 16 bits por vez.
   -------------------------------------------------------------------------- */

typedef struct {
    uint32_t dst;
    uint32_t saiu;      /* bytes já produzidos */
    int vram;           /* 1 = escreve em unidades de 16 bits */
    uint8_t pendente;   /* byte baixo aguardando o byte alto (modo VRAM) */
} Saida_t;

static void saida_emitir(Saida_t* s, uint8_t b) {
    if (!s->vram) {
        gba_memoria_escrever8(s->dst + s->saiu, b);
    } else if ((s->saiu & 1) == 0) {
        s->pendente = b;
    } else {
        gba_memoria_escrever16(s->dst + s->saiu - 1, (uint16_t)(s->pendente | ((uint16_t)b << 8)));
    }
    s->saiu++;
}

static uint8_t saida_ler(const Saida_t* s, uint32_t indice) {
    if (s->vram && (s->saiu & 1) && indice == s->saiu - 1) return s->pendente;
    return gba_memoria_ler8(s->dst + indice);
}

static void saida_finalizar(Saida_t* s) {
    if (s->vram && (s->saiu & 1)) {
        gba_memoria_escrever16(s->dst + s->saiu - 1, s->pendente);
    }
}

static void bios_lz77(uint32_t src, uint32_t dst, int vram) {
    uint32_t cabecalho = gba_memoria_ler32(src);
    if (((cabecalho >> 4) & 0xF) != 1) return;
    uint32_t tamanho = cabecalho >> 8;
    src += 4;

    Saida_t s = { dst, 0, vram, 0 };
    while (s.saiu < tamanho) {
        uint8_t flags = gba_memoria_ler8(src++);
        for (int bloco = 0; bloco < 8 && s.saiu < tamanho; bloco++, flags <<= 1) {
            if (flags & 0x80) {
                uint8_t b1 = gba_memoria_ler8(src++);
                uint8_t b2 = gba_memoria_ler8(src++);
                uint32_t len = (uint32_t)(b1 >> 4) + 3;
                uint32_t desloc = ((((uint32_t)b1 & 0xF) << 8) | b2) + 1;
                for (uint32_t k = 0; k < len && s.saiu < tamanho; k++) {
                    uint8_t v = (desloc <= s.saiu) ? saida_ler(&s, s.saiu - desloc) : 0;
                    saida_emitir(&s, v);
                }
            } else {
                saida_emitir(&s, gba_memoria_ler8(src++));
            }
        }
    }
    saida_finalizar(&s);
}

static void bios_rle(uint32_t src, uint32_t dst, int vram) {
    uint32_t cabecalho = gba_memoria_ler32(src);
    if (((cabecalho >> 4) & 0xF) != 3) return;
    uint32_t tamanho = cabecalho >> 8;
    src += 4;

    Saida_t s = { dst, 0, vram, 0 };
    while (s.saiu < tamanho) {
        uint8_t flag = gba_memoria_ler8(src++);
        uint32_t len = flag & 0x7F;
        if (flag & 0x80) {
            len += 3;
            uint8_t v = gba_memoria_ler8(src++);
            for (uint32_t k = 0; k < len && s.saiu < tamanho; k++) saida_emitir(&s, v);
        } else {
            len += 1;
            for (uint32_t k = 0; k < len && s.saiu < tamanho; k++) saida_emitir(&s, gba_memoria_ler8(src++));
        }
    }
    saida_finalizar(&s);
}

/* --------------------------------------------------------------------------
   Trigonometria: seno/cosseno (tabela), ArcTan e ArcTan2

   Os resultados são aproximações escritas do zero (tabela de seno em Q14 com 256 passos
   por volta e polinômio de Abramowitz-Stegun para o arco-tangente): NÃO são bit a bit
   iguais aos da BIOS real, cujo código é protegido por direitos autorais.
   -------------------------------------------------------------------------- */

/* sin(i * 2*pi / 256) * 16384 para i = 0..64 (um quarto de volta) */
static const int16_t tabela_seno[65] = {
        0,   402,   804,  1205,  1606,  2006,  2404,  2801,
     3196,  3590,  3981,  4370,  4756,  5139,  5520,  5897,
     6270,  6639,  7005,  7366,  7723,  8076,  8423,  8765,
     9102,  9434,  9760, 10080, 10394, 10702, 11003, 11297,
    11585, 11866, 12140, 12406, 12665, 12916, 13160, 13395,
    13623, 13842, 14053, 14256, 14449, 14635, 14811, 14978,
    15137, 15286, 15426, 15557, 15679, 15791, 15893, 15986,
    16069, 16143, 16207, 16261, 16305, 16340, 16364, 16379,
    16384
};

/* Seno em Q14 (1.0 = 16384) do ângulo `indice` * 2*pi / 256 */
static int32_t seno14(uint32_t indice) {
    indice &= 255;
    uint32_t q = indice & 63;
    switch (indice >> 6) {
        case 0:  return  tabela_seno[q];
        case 1:  return  tabela_seno[64 - q];
        case 2:  return -tabela_seno[q];
        default: return -tabela_seno[64 - q];
    }
}

static int32_t cosseno14(uint32_t indice) { return seno14(indice + 64); }

/* Coeficientes de atan(x) ~ x * (c0 + c1 x^2 + c2 x^4 + c3 x^6 + c4 x^8), 0 <= x <= 1, em Q24 */
#define ATAN_C0   16774968LL
#define ATAN_C1   (-5541506LL)
#define ATAN_C2    3022264LL
#define ATAN_C3   (-1428295LL)
#define ATAN_C4     349555LL
#define RAD_PARA_UNIDADES_Q16 683565276LL   /* (65536 / 2pi) em Q16: 0x4000 = 90 graus */

/* atan(x) para x em Q14 (0..0x4000, ou seja, 0..1), em 1/65536 de volta (0..0x2000) */
static uint32_t atan_unidades(uint32_t x14) {
    int64_t x = (int64_t)x14 << 10;                 /* Q24 */
    int64_t x2 = (x * x) >> 24;
    int64_t p = ATAN_C4;
    p = ATAN_C3 + ((p * x2) >> 24);
    p = ATAN_C2 + ((p * x2) >> 24);
    p = ATAN_C1 + ((p * x2) >> 24);
    p = ATAN_C0 + ((p * x2) >> 24);
    int64_t rad = (x * p) >> 24;                    /* radianos em Q24 */
    return (uint32_t)((rad * RAD_PARA_UNIDADES_Q16 + (1LL << 39)) >> 40);
}

/* SWI 0x09 ArcTan: r0 = tangente (s16, 1.14), devolve o ângulo de -0x4000 a 0x4000 (-90 a 90 graus).
   Entradas com |tan| > 1 usam atan(x) = 90 graus - atan(1/x). */
static void bios_arctan(int32_t entrada) {
    int32_t t = (int16_t)entrada;
    int negativo = t < 0;
    uint32_t a = (uint32_t)(negativo ? -t : t);
    int32_t angulo;
    if (a <= 0x4000u) {
        angulo = (int32_t)atan_unidades(a);
    } else {
        uint32_t inverso = (1u << 28) / a;           /* 1/|tan| em Q14 */
        angulo = 0x4000 - (int32_t)atan_unidades(inverso);
    }
    cpu.registradores[0] = (uint32_t)(negativo ? -angulo : angulo);
}

/* SWI 0x0A ArcTan2: r0 = x, r1 = y (s16); devolve 0..0xFFFF (0x10000 = uma volta), no sentido
   anti-horário a partir do eixo +X. (0, 0) devolve 0. */
static void bios_arctan2(int32_t x_in, int32_t y_in) {
    int32_t x = (int16_t)x_in, y = (int16_t)y_in;
    uint32_t ax = (uint32_t)(x < 0 ? -x : x);
    uint32_t ay = (uint32_t)(y < 0 ? -y : y);
    uint32_t a;                                       /* ângulo do primeiro quadrante, 0..0x4000 */

    if (ax == 0 && ay == 0) { cpu.registradores[0] = 0; return; }
    if (ax >= ay) a = atan_unidades((ay << 14) / ax);
    else          a = 0x4000u - atan_unidades((ax << 14) / ay);

    uint32_t angulo;
    if (x >= 0 && y >= 0)      angulo = a;
    else if (x < 0 && y >= 0)  angulo = 0x8000u - a;
    else if (x < 0)            angulo = 0x8000u + a;
    else                       angulo = 0x10000u - a;
    cpu.registradores[0] = angulo & 0xFFFFu;
}

/* --------------------------------------------------------------------------
   Transformações afins: BgAffineSet (0x0E) e ObjAffineSet (0x0F)
   [ pa pb ]   [ sx  0 ]   [ cos -sin ]
   [ pc pd ] = [  0 sy ] * [ sin  cos ]     (o ângulo usa só o byte alto de theta)
   -------------------------------------------------------------------------- */

static void matriz_afim(int32_t sx, int32_t sy, uint32_t theta,
                        int32_t* pa, int32_t* pb, int32_t* pc, int32_t* pd) {
    int32_t s = seno14(theta >> 8);
    int32_t c = cosseno14(theta >> 8);
    *pa = (sx * c) >> 14;
    *pb = (-sx * s) >> 14;
    *pc = (sy * s) >> 14;
    *pd = (sy * c) >> 14;
}

static void bios_bg_affine_set(uint32_t src, uint32_t dst, uint32_t quantidade) {
    for (uint32_t i = 0; i < quantidade; i++) {
        int32_t ox = (int32_t)gba_memoria_ler32(src);
        int32_t oy = (int32_t)gba_memoria_ler32(src + 4);
        int32_t cx = (int16_t)gba_memoria_ler16(src + 8);
        int32_t cy = (int16_t)gba_memoria_ler16(src + 10);
        int32_t sx = (int16_t)gba_memoria_ler16(src + 12);
        int32_t sy = (int16_t)gba_memoria_ler16(src + 14);
        uint32_t theta = gba_memoria_ler16(src + 16);

        int32_t pa, pb, pc, pd;
        matriz_afim(sx, sy, theta, &pa, &pb, &pc, &pd);

        gba_memoria_escrever16(dst,      (uint16_t)pa);
        gba_memoria_escrever16(dst + 2,  (uint16_t)pb);
        gba_memoria_escrever16(dst + 4,  (uint16_t)pc);
        gba_memoria_escrever16(dst + 6,  (uint16_t)pd);
        /* ponto de partida: centro da imagem menos o centro da tela transformado */
        /* aritmética sem sinal: o resultado dá a volta (como no hardware) em vez de estourar */
        uint32_t dx = (uint32_t)ox - ((uint32_t)pa * (uint32_t)cx + (uint32_t)pb * (uint32_t)cy);
        uint32_t dy = (uint32_t)oy - ((uint32_t)pc * (uint32_t)cx + (uint32_t)pd * (uint32_t)cy);
        gba_memoria_escrever32(dst + 8,  dx);
        gba_memoria_escrever32(dst + 12, dy);
        src += 20;
        dst += 16;
    }
}

static void bios_obj_affine_set(uint32_t src, uint32_t dst, uint32_t quantidade, uint32_t passo) {
    for (uint32_t i = 0; i < quantidade; i++) {
        int32_t sx = (int16_t)gba_memoria_ler16(src);
        int32_t sy = (int16_t)gba_memoria_ler16(src + 2);
        uint32_t theta = gba_memoria_ler16(src + 4);

        int32_t pa, pb, pc, pd;
        matriz_afim(sx, sy, theta, &pa, &pb, &pc, &pd);

        /* `passo` é a distância em bytes entre os parâmetros: 2 = seguidos, 8 = direto na OAM */
        gba_memoria_escrever16(dst,             (uint16_t)pa);
        gba_memoria_escrever16(dst + passo,     (uint16_t)pb);
        gba_memoria_escrever16(dst + passo * 2, (uint16_t)pc);
        gba_memoria_escrever16(dst + passo * 3, (uint16_t)pd);
        src += 8;
        dst += passo * 4;
    }
}

/* --------------------------------------------------------------------------
   BitUnPack (0x10): expande campos de 1/2/4/8 bits para campos de até 32 bits
   -------------------------------------------------------------------------- */

static void bios_bit_unpack(uint32_t src, uint32_t dst, uint32_t info) {
    uint32_t tam_origem = gba_memoria_ler16(info);          /* bytes de origem */
    uint32_t larg_origem = gba_memoria_ler8(info + 2);
    uint32_t larg_destino = gba_memoria_ler8(info + 3);
    uint32_t deslocamento = gba_memoria_ler32(info + 4);    /* bits 0-30 = offset; bit 31 = somar também aos zeros */

    if (larg_origem != 1 && larg_origem != 2 && larg_origem != 4 && larg_origem != 8) return;
    if (larg_destino != 1 && larg_destino != 2 && larg_destino != 4 && larg_destino != 8 &&
        larg_destino != 16 && larg_destino != 32) return;

    uint32_t mascara_origem = (1u << larg_origem) - 1u;
    uint32_t mascara_destino = (larg_destino == 32) ? 0xFFFFFFFFu : ((1u << larg_destino) - 1u);
    uint32_t offset = deslocamento & 0x7FFFFFFFu;
    int somar_zeros = (deslocamento >> 31) & 1;

    uint32_t palavra = 0, bits = 0;
    for (uint32_t i = 0; i < tam_origem; i++) {
        uint32_t byte = gba_memoria_ler8(src + i);
        for (uint32_t pos = 0; pos < 8; pos += larg_origem) {
            uint32_t v = (byte >> pos) & mascara_origem;
            if (v != 0 || somar_zeros) v += offset;
            palavra |= (v & mascara_destino) << bits;
            bits += larg_destino;
            if (bits >= 32) {                                 /* só palavras completas são gravadas */
                gba_memoria_escrever32(dst, palavra);
                dst += 4;
                palavra = 0;
                bits = 0;
            }
        }
    }
}

/* --------------------------------------------------------------------------
   HuffUnComp (0x13)
   Cabeçalho: bits 0-3 = bits por dado (4 ou 8), bits 4-7 = 2, bits 8-31 = tamanho final.
   Depois vem o tamanho da árvore, a árvore e o fluxo de bits (em palavras de 32 bits, MSB primeiro).
   -------------------------------------------------------------------------- */

static void bios_huffman(uint32_t src, uint32_t dst) {
    uint32_t cabecalho = gba_memoria_ler32(src);
    if (((cabecalho >> 4) & 0xF) != 2) return;
    uint32_t bits_dado = cabecalho & 0xF;
    if (bits_dado != 4 && bits_dado != 8) return;
    uint32_t tamanho = cabecalho >> 8;                        /* bytes de saída */

    uint32_t tam_arvore = gba_memoria_ler8(src + 4);
    uint32_t raiz = src + 5;
    uint32_t fluxo = src + 4 + (tam_arvore + 1) * 2;

    uint64_t bits_total = (uint64_t)tamanho * 8;
    uint64_t bits_saida = 0;                                  /* bits já produzidos */
    uint64_t limite = (bits_total / bits_dado + 1) * 256;     /* trava contra árvores malformadas */
    uint64_t consumidos = 0;

    uint32_t palavra = 0, bits_palavra = 0, escritos = 0;
    uint32_t no = raiz;

    while (bits_saida < bits_total && consumidos < limite) {
        uint32_t entrada = gba_memoria_ler32(fluxo);
        fluxo += 4;
        for (int b = 31; b >= 0 && bits_saida < bits_total && consumidos < limite; b--, consumidos++) {
            uint32_t bit = (entrada >> b) & 1u;
            uint32_t valor_no = gba_memoria_ler8(no);
            uint32_t proximo = (no & ~1u) + (valor_no & 0x3Fu) * 2u + 2u + bit;
            uint32_t fim = bit ? (valor_no & 0x40u) : (valor_no & 0x80u);

            if (!fim) { no = proximo; continue; }

            uint32_t dado = gba_memoria_ler8(proximo);
            if (bits_dado == 4) dado &= 0xFu;
            palavra |= dado << bits_palavra;
            bits_palavra += bits_dado;
            bits_saida += bits_dado;
            no = raiz;

            if (bits_palavra == 32) {
                gba_memoria_escrever32(dst + escritos, palavra);
                escritos += 4;
                palavra = 0;
                bits_palavra = 0;
            }
        }
    }
    /* tamanho que não é múltiplo de 4: grava os bytes que sobraram */
    for (uint32_t b = 0; b < bits_palavra / 8; b++) {
        gba_memoria_escrever8(dst + escritos + b, (uint8_t)(palavra >> (8 * b)));
    }
}

/* --------------------------------------------------------------------------
   Filtros de diferença: Diff8bitUnFilterWram/Vram (0x16/0x17) e Diff16bitUnFilter (0x18)
   O primeiro valor é copiado e cada seguinte é somado ao anterior.
   -------------------------------------------------------------------------- */

static void bios_diff8(uint32_t src, uint32_t dst, int vram) {
    uint32_t cabecalho = gba_memoria_ler32(src);
    if (((cabecalho >> 4) & 0xF) != 8) return;
    uint32_t tamanho = cabecalho >> 8;
    src += 4;

    Saida_t s = { dst, 0, vram, 0 };
    uint8_t acumulado = 0;
    for (uint32_t i = 0; i < tamanho; i++) {
        uint8_t d = gba_memoria_ler8(src + i);
        acumulado = (uint8_t)((i == 0) ? d : (acumulado + d));
        saida_emitir(&s, acumulado);
    }
    saida_finalizar(&s);
}

static void bios_diff16(uint32_t src, uint32_t dst) {
    uint32_t cabecalho = gba_memoria_ler32(src);
    if (((cabecalho >> 4) & 0xF) != 8) return;
    uint32_t tamanho = cabecalho >> 8;
    src += 4;
    dst &= ~1u;
    src &= ~1u;

    uint16_t acumulado = 0;
    for (uint32_t i = 0; i + 1 < tamanho; i += 2) {
        uint16_t d = gba_memoria_ler16(src + i);
        acumulado = (uint16_t)((i == 0) ? d : (acumulado + d));
        gba_memoria_escrever16(dst + i, acumulado);
    }
}

/* --------------------------------------------------------------------------
   Reset de RAM e espera de interrupção
   -------------------------------------------------------------------------- */

static void limpar_bloco(uint32_t endereco, uint32_t bytes) {
    for (uint32_t i = 0; i < bytes; i += 2) gba_memoria_escrever16(endereco + i, 0);
}

static void bios_ram_reset(uint32_t flags) {
    if (flags & (1u << 0)) limpar_bloco(0x02000000u, 0x40000u);   /* EWRAM */
    if (flags & (1u << 1)) limpar_bloco(0x03000000u, 0x7E00u);    /* IWRAM (menos os últimos 512 bytes) */
    if (flags & (1u << 2)) limpar_bloco(0x05000000u, 0x400u);     /* paleta */
    if (flags & (1u << 3)) limpar_bloco(0x06000000u, 0x18000u);   /* VRAM */
    if (flags & (1u << 4)) limpar_bloco(0x07000000u, 0x400u);     /* OAM */
}

static int bios_intr_wait(uint32_t descartar, uint32_t mascara) {
    if (!cpu.intr_wait_ativo) {
        /* primeira execução: opcionalmente descarta flags antigas */
        if (descartar) {
            gba_memoria_escrever16(ENDERECO_FLAGS_INTR,
                (uint16_t)(gba_memoria_ler16(ENDERECO_FLAGS_INTR) & ~mascara));
        }
        cpu.intr_wait_ativo = 1;
        gba_io_escrever_cru16(0x208, 1);   /* IntrWait liga o IME */
    }

    uint16_t flags = gba_memoria_ler16(ENDERECO_FLAGS_INTR);
    if (flags & mascara) {
        gba_memoria_escrever16(ENDERECO_FLAGS_INTR, (uint16_t)(flags & ~mascara));
        cpu.intr_wait_ativo = 0;
        return 1;
    }

    cpu_parar();   /* dorme até a próxima interrupção e reexecuta o SWI */
    return 0;
}

/* --------------------------------------------------------------------------
   Despacho
   -------------------------------------------------------------------------- */

int gba_bios_swi(uint8_t numero) {
    uint32_t r0 = cpu.registradores[0];
    uint32_t r1 = cpu.registradores[1];
    uint32_t r2 = cpu.registradores[2];
    uint32_t r3 = cpu.registradores[3];

    switch (numero) {
        case 0x00: /* SoftReset */
            limpar_bloco(0x03007E00u, 0x200u);
            cpu_arm_reset();
            return 2;                       /* PC já aponta para o início da ROM */
        case 0x01: bios_ram_reset(r0); break;
        case 0x02: /* Halt */
        case 0x03: /* Stop (tratado como Halt) */
            cpu_parar();
            break;
        case 0x04: return bios_intr_wait(r0, r1);
        case 0x05: return bios_intr_wait(1, 1);       /* VBlankIntrWait */
        case 0x06: bios_div((int32_t)r0, (int32_t)r1); break;
        case 0x07: bios_div((int32_t)r1, (int32_t)r0); break;   /* DivArm: operandos trocados */
        case 0x08: cpu.registradores[0] = raiz_inteira(r0); break;
        case 0x09: bios_arctan((int32_t)r0); break;
        case 0x0A: bios_arctan2((int32_t)r0, (int32_t)r1); break;
        case 0x0B: bios_cpuset(r0, r1, r2); break;
        case 0x0C: bios_cpufastset(r0, r1, r2); break;
        case 0x0D: cpu.registradores[0] = 0xBAAE187Fu; break;   /* GetBiosChecksum (BIOS do GBA) */
        case 0x0E: bios_bg_affine_set(r0, r1, r2); break;
        case 0x0F: bios_obj_affine_set(r0, r1, r2, r3); break;
        case 0x10: bios_bit_unpack(r0, r1, r2); break;
        case 0x11: bios_lz77(r0, r1, 0); break;
        case 0x12: bios_lz77(r0, r1, 1); break;
        case 0x13: bios_huffman(r0, r1); break;
        case 0x14: bios_rle(r0, r1, 0); break;
        case 0x15: bios_rle(r0, r1, 1); break;
        case 0x16: bios_diff8(r0, r1, 0); break;
        case 0x17: bios_diff8(r0, r1, 1); break;
        case 0x18: bios_diff16(r0, r1); break;
        case 0x19: {                                   /* SoundBiasChange: nível 0 ou 0x200 (sem a rampa gradual) */
            uint16_t bias = gba_io_ler_cru16(0x88);
            gba_io_escrever_cru16(0x88, (uint16_t)((bias & ~0x3FFu) | (r0 ? 0x200u : 0u)));
            break;
        }
        default:   break;                   /* SWI não implementado: ignora */
    }
    return 1;
}
