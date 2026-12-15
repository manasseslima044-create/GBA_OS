/* Testes dos canais PSG (quadrado 1 e 2, onda, ruído) e da mixagem.
   As sequências esperadas foram derivadas à mão a partir da documentação (GBATEK / Pan Docs),
   não copiadas da saída do emulador. Roda no PC com ASan/UBSan (veja tests/tests.mk).

   Convenções: o sintetizador gera uma amostra a cada 512 ciclos. Com volume mestre 7/7, PSG a
   100% e o canal ligado nos dois lados, um nível de canal de +-1 vale +-U = +-(7+1)*64 = 512.
   Um quadrado com 2048-X = 32 avança exatamente um passo de duty por amostra (16*32 = 512 ciclos). */
#include <string.h>
#include <stdlib.h>
#include "teste.h"
#include "cpu_arm.h"
#include "cpu_memoria.h"
#include "gba_irq.h"
#include "gba_dma.h"
#include "gba_timers.h"
#include "gba_sintetizador.h"
#include "gba_psg.h"
#include "ppu.h"

extern int host_som_amostras;
extern int16_t host_som_ultima_esq;
extern int16_t host_som_ultima_dir;

#define U 512

#define SOUNDCNT_L 0x04000080u
#define SOUNDCNT_H 0x04000082u
#define SOUNDCNT_X 0x04000084u

static void limpar(void) {
    gba_memoria_reset();
    cpu_arm_reset();
    ppu_init();
    gba_dma_init();
    gba_timers_init();
    gba_sintetizador_init();
    host_som_amostras = 0;
    host_som_ultima_esq = host_som_ultima_dir = 0;
}

static void w16(uint32_t a, uint16_t v) { gba_memoria_escrever16(a, v); }
static uint16_t r16(uint32_t a) { return gba_memoria_ler16(a); }

/* Liga o som: todos os canais nos dois lados, volume mestre 7, PSG a 100% */
static void ligar_som(void) {
    limpar();
    w16(SOUNDCNT_X, 0x0080);
    w16(SOUNDCNT_L, 0xFF77);
    w16(SOUNDCNT_H, 0x0002);
}

static int16_t esq, dir;

/* Gera uma amostra de saída (512 ciclos) e guarda os dois lados */
static void amostra(void) {
    int antes = host_som_amostras;
    gba_sintetizador_atualizar(GBA_SOM_CICLOS_POR_AMOSTRA);
    CHECK_EQ(host_som_amostras, antes + 1);
    esq = host_som_ultima_esq;
    dir = host_som_ultima_dir;
}

static int amplitude(void) { return esq < 0 ? -esq : esq; }
static int status(void) { return r16(SOUNDCNT_X) & 0x0F; }

/* ------------------------------------------------------------------------ */
static void teste_registradores(void) {
    printf("PSG: registradores, máscaras e master enable\n");
    limpar();

    /* Desligado: os registradores 0x60-0x81 não aceitam escrita */
    w16(0x04000062, 0xF080);
    CHECK_EQ(r16(0x04000062), 0);
    CHECK_EQ(r16(SOUNDCNT_X), 0);

    w16(SOUNDCNT_X, 0x00FF);                                   /* só o bit 7 é gravável */
    CHECK_EQ(r16(SOUNDCNT_X), 0x80);

    /* Ligado: o comprimento (bits 0-5) e a frequência são somente escrita */
    w16(0x04000062, 0xF0BF);
    CHECK_EQ(r16(0x04000062), 0xF080);
    w16(0x04000064, 0x47FF);                                   /* frequência + comprimento ligado, sem disparo */
    CHECK_EQ(r16(0x04000064), 0x4000);
    w16(0x04000060, 0xFFFF);
    CHECK_EQ(r16(0x04000060), 0x007F);
    w16(0x04000070, 0xFFFF);
    CHECK_EQ(r16(0x04000070), 0x00E0);
    w16(0x04000072, 0xFFFF);
    CHECK_EQ(r16(0x04000072), 0xE000);
    w16(0x04000078, 0xFFFF);
    CHECK_EQ(r16(0x04000078), 0xFF00);
    w16(0x0400007C, 0x7FFF);
    CHECK_EQ(r16(0x0400007C), 0x40FF);
    w16(SOUNDCNT_L, 0xFFFF);
    CHECK_EQ(r16(SOUNDCNT_L), 0xFF77);

    /* O bit de disparo não fica guardado e o status (bits 0-3 de SOUNDCNT_X) reflete os canais */
    w16(0x04000068, 0xF080);
    w16(0x0400006C, 0x8000 | 100);
    CHECK_EQ(r16(0x0400006C), 0);
    CHECK_EQ(r16(SOUNDCNT_X), 0x82);

    /* Desligar o master zera os registradores e para os canais */
    w16(SOUNDCNT_X, 0);
    CHECK_EQ(r16(0x04000062), 0);
    CHECK_EQ(r16(0x04000068), 0);
    CHECK_EQ(r16(SOUNDCNT_L), 0);
    CHECK_EQ(r16(SOUNDCNT_X), 0);
    w16(0x04000062, 0xF080);                                   /* e volta a ignorar escritas */
    CHECK_EQ(r16(0x04000062), 0);

    /* Escrita em byte nos registradores do PSG */
    w16(SOUNDCNT_X, 0x80);
    gba_memoria_escrever8(0x04000069, 0xF0);                   /* byte alto de SOUND2CNT_L */
    CHECK_EQ(r16(0x04000068), 0xF000);
    gba_memoria_escrever8(0x04000068, 0x80);
    CHECK_EQ(r16(0x04000068), 0xF080);
    CHECK_EQ(gba_memoria_ler8(0x04000068), 0x80);
    CHECK_EQ(gba_memoria_ler8(0x04000069), 0xF0);

    /* SOUNDCNT_H: o PSG e o Direct Sound dividem o registrador; a escrita não mexe nos bits dos FIFOs */
    w16(SOUNDCNT_H, 0x0302);
    CHECK_EQ(r16(SOUNDCNT_H), 0x0302);
}

static void teste_quadrado_duty(void) {
    printf("PSG: quadrado - duty e frequência\n");

    /* Um passo de duty por amostra: X = 2048 - 32 = 2016. Padrões (passo 0 a 7):
       12,5%: só o 7 | 25%: 0 e 7 | 50%: 0, 5, 6, 7 | 75%: 1 a 6.
       A amostra k (1, 2, ...) cai no passo k mod 8, então a sequência é k = 1..8 -> passos 1..7, 0. */
    static const int alto_por_duty[4][8] = {
        { 0, 0, 0, 0, 0, 0, 1, 0 },     /* 12,5%: amostra 7 (passo 7) */
        { 0, 0, 0, 0, 0, 0, 1, 1 },     /* 25%: passos 7 e 0 */
        { 0, 0, 0, 0, 1, 1, 1, 1 },     /* 50%: passos 5, 6, 7 e 0 */
        { 1, 1, 1, 1, 1, 1, 0, 0 },     /* 75%: passos 1 a 6 */
    };
    for (int duty = 0; duty < 4; duty++) {
        ligar_som();
        w16(0x04000068, (uint16_t)(0xF000 | (duty << 6)));      /* volume 15, sem envelope */
        w16(0x0400006C, 0x8000 | 2016);
        CHECK_EQ(status(), 2);
        for (int k = 0; k < 16; k++) {                           /* duas voltas completas */
            amostra();
            int esperado = alto_por_duty[duty][k & 7] ? 15 * U : -15 * U;
            CHECK_EQ(esq, esperado);
            CHECK_EQ(dir, esperado);
        }
    }

    /* Um passo a cada duas amostras (X = 2048 - 64 = 1984), duty 50%: passo = floor(k/2) */
    ligar_som();
    w16(0x04000068, 0xF080);
    w16(0x0400006C, 0x8000 | 1984);
    int16_t lista[40];
    for (int k = 1; k <= 18; k++) { amostra(); lista[k] = esq; }
    CHECK_EQ(lista[1], 15 * U);                                  /* passo 0: alto */
    for (int k = 2; k <= 9; k++) CHECK_EQ(lista[k], -15 * U);    /* passos 1 a 4: baixo */
    for (int k = 10; k <= 17; k++) CHECK_EQ(lista[k], 15 * U);   /* passos 5, 6, 7 e 0 */
    CHECK_EQ(lista[18], -15 * U);                                /* passo 1 de novo */

    /* O volume do canal escala a amplitude: volume 5 -> +-5 */
    ligar_som();
    w16(0x04000068, 0x5080);
    w16(0x0400006C, 0x8000 | 2016);
    amostra();
    CHECK_EQ(amplitude(), 5 * U);

    /* Volume inicial 0 com envelope decrescente desliga o DAC: o canal nem liga */
    ligar_som();
    w16(0x04000068, 0x0080);
    w16(0x0400006C, 0x8000 | 2016);
    CHECK_EQ(status(), 0);
    amostra();
    CHECK_EQ(esq, 0);

    /* Canal 1 tem o mesmo comportamento (registradores 0x62 e 0x64) */
    ligar_som();
    w16(0x04000062, 0xF080);
    w16(0x04000064, 0x8000 | 2016);
    CHECK_EQ(status(), 1);
    for (int k = 1; k <= 8; k++) {
        amostra();
        CHECK_EQ(esq, (k >= 5) ? 15 * U : -15 * U);
    }
}

static void teste_envelope(void) {
    printf("PSG: envelope\n");

    /* O envelope é clockado a 64 Hz = a cada 512 amostras (o 8º passo do sequenciador). */

    /* Decrescente, período 1: volume 15 até a amostra 511, 14 na 512, 13 na 1024... */
    ligar_som();
    w16(0x04000068, 0xF180);
    w16(0x0400006C, 0x8000 | 0);                                 /* X = 0: nível quase constante */
    for (int k = 1; k <= 1030; k++) {
        amostra();
        if (k == 511) CHECK_EQ(amplitude(), 15 * U);
        if (k == 512) CHECK_EQ(amplitude(), 14 * U);
        if (k == 1023) CHECK_EQ(amplitude(), 14 * U);
        if (k == 1024) CHECK_EQ(amplitude(), 13 * U);
    }

    /* Decrescente, período 3: um passo a cada 3 clocks */
    ligar_som();
    w16(0x04000068, 0xF380);
    w16(0x0400006C, 0x8000 | 0);
    for (int k = 1; k <= 1540; k++) {
        amostra();
        if (k == 1535) CHECK_EQ(amplitude(), 15 * U);
        if (k == 1536) CHECK_EQ(amplitude(), 14 * U);
    }

    /* Crescente: parte de 0, sobe 1 por clock e satura em 15 */
    ligar_som();
    w16(0x04000068, 0x0980);                                     /* volume 0, bit 11 = aumentar, período 1 */
    w16(0x0400006C, 0x8000 | 0);
    CHECK_EQ(status(), 2);                                       /* o DAC está ligado (bit 11 é 1) */
    for (int k = 1; k <= 8300; k++) {
        amostra();
        if (k == 511) CHECK_EQ(amplitude(), 0);
        if (k == 512) CHECK_EQ(amplitude(), 1 * U);
        if (k == 1024) CHECK_EQ(amplitude(), 2 * U);
        if (k == 15 * 512) CHECK_EQ(amplitude(), 15 * U);
        if (k == 8200) CHECK_EQ(amplitude(), 15 * U);            /* não passa de 15 */
    }

    /* Decrescente satura em 0: o canal continua "ligado" mas mudo */
    ligar_som();
    w16(0x04000068, 0x1180);                                     /* volume 1, diminuir, período 1 */
    w16(0x0400006C, 0x8000 | 0);
    for (int k = 1; k <= 1100; k++) amostra();
    CHECK_EQ(amplitude(), 0);
    CHECK_EQ(status(), 2);

    /* Período 0 desliga o envelope */
    ligar_som();
    w16(0x04000068, 0xF080);
    w16(0x0400006C, 0x8000 | 0);
    for (int k = 1; k <= 2000; k++) amostra();
    CHECK_EQ(amplitude(), 15 * U);
}

static void teste_comprimento(void) {
    printf("PSG: contador de comprimento\n");

    /* Comprimento 62 -> contador 2. Clock a 256 Hz nos passos 0, 2, 4, 6 do sequenciador:
       o 1º clock vem na amostra 64 (contador 1) e o 2º na 192 (contador 0, canal desliga). */
    ligar_som();
    w16(0x04000068, 0xF0BE);                                     /* duty 50%, comprimento 62 */
    w16(0x0400006C, 0xC000 | 0);                                 /* dispara com o comprimento ligado */
    for (int k = 1; k <= 191; k++) amostra();
    CHECK_EQ(status(), 2);
    amostra();                                                   /* amostra 192 */
    CHECK_EQ(status(), 0);
    amostra();
    CHECK_EQ(esq, 0);
    CHECK_EQ(dir, 0);

    /* Disparar de novo com o contador zerado recarrega 64. A amostra 192 está alinhada ao passo 2,
       então os próximos clocks de comprimento vêm nas amostras 320, 448, ... (a cada 128). O contador
       chega a zero no 64º clock: amostra 320 + 63 * 128 = 8384. */
    ligar_som();
    w16(0x04000068, 0xF0BE);
    w16(0x0400006C, 0xC000 | 0);
    for (int k = 1; k <= 192; k++) amostra();
    CHECK_EQ(status(), 0);
    w16(0x0400006C, 0xC000 | 0);
    CHECK_EQ(status(), 2);
    for (int k = 193; k <= 8383; k++) amostra();
    CHECK_EQ(status(), 2);
    amostra();                                                   /* amostra 8384 */
    CHECK_EQ(status(), 0);

    /* Sem o bit de comprimento ligado, o canal toca para sempre */
    ligar_som();
    w16(0x04000068, 0xF0BE);
    w16(0x0400006C, 0x8000 | 0);
    for (int k = 1; k <= 1000; k++) amostra();
    CHECK_EQ(status(), 2);

    /* Escrever só o byte ALTO de SOUND2CNT_L não recarrega o comprimento.
       Contador 2: depois do 1º clock (amostra 64) vale 1; um byte alto escrito agora
       não pode devolvê-lo a 2, então o canal ainda desliga na amostra 192. */
    ligar_som();
    w16(0x04000068, 0xF0BE);
    w16(0x0400006C, 0xC000 | 0);
    for (int k = 1; k <= 100; k++) amostra();
    gba_memoria_escrever8(0x04000069, 0xF0);
    for (int k = 101; k <= 192; k++) amostra();
    CHECK_EQ(status(), 0);

    /* Escrever o comprimento com o canal tocando o reinicia: 63 -> contador 1 */
    ligar_som();
    w16(0x04000068, 0xF080);                                     /* comprimento 0 -> contador 64 */
    w16(0x0400006C, 0xC000 | 0);
    for (int k = 1; k <= 10; k++) amostra();
    w16(0x04000068, 0xF0BF);                                     /* comprimento 63 -> contador 1 */
    for (int k = 11; k <= 63; k++) amostra();
    CHECK_EQ(status(), 2);
    amostra();                                                   /* amostra 64: 1º clock de comprimento */
    CHECK_EQ(status(), 0);

    /* Desligar o DAC (volume 0 + diminuir) com o canal tocando o para na hora */
    ligar_som();
    w16(0x04000068, 0xF080);
    w16(0x0400006C, 0x8000 | 0);
    CHECK_EQ(status(), 2);
    w16(0x04000068, 0x0080);
    CHECK_EQ(status(), 0);
}

static void teste_sweep(void) {
    printf("PSG: canal 1 - sweep\n");

    /* Sweep de diminuir (bit 3), deslocamento 1, tempo 1, a partir de X = 1984 (2 amostras por passo).
       O sweep é clockado a 128 Hz, nos passos 2 e 6 do sequenciador: amostras 192 e 448.
       No clock da amostra 192, X vira 1984 - 992 = 992, e o passo passa a durar
       16 * (2048 - 992) = 16896 ciclos = 33 amostras. */
    ligar_som();
    w16(0x04000060, 0x0019);
    w16(0x04000062, 0xF080);
    w16(0x04000064, 0x8000 | 1984);
    int16_t lista[400];
    for (int k = 1; k <= 360; k++) { amostra(); lista[k] = esq; }
    CHECK_EQ(lista[191], 15 * U);                                /* antes: passo 95 & 7 = 7 (alto) */
    CHECK_EQ(lista[192], 15 * U);                                /* passo 0 (alto), o sweep age depois da amostragem do passo */
    CHECK_EQ(lista[224], 15 * U);                                /* ainda no passo 0: o passo durou 33 amostras */
    CHECK_EQ(lista[225], -15 * U);                               /* passo 1 */
    CHECK_EQ(lista[356], -15 * U);                               /* passo 4 (de 324 até 356) */
    CHECK_EQ(lista[357], 15 * U);                                /* passo 5 */

    /* Aumentar a partir de X = 600, deslocamento 1, tempo 1: a cada clock (amostras 192, 448, 704, ...)
       a frequência soma metade de si mesma: 600 -> 900 -> 1350 -> 2025. Logo depois de gravar a nova
       frequência o hardware calcula de novo, só para testar overflow: 2025 + 1012 = 3037 > 2047,
       então o canal desliga no 3º clock (amostra 704), um clock antes de a frequência passar do limite. */
    ligar_som();
    w16(0x04000060, 0x0011);
    w16(0x04000062, 0xF080);
    w16(0x04000064, 0x8000 | 600);
    CHECK_EQ(status(), 1);
    for (int k = 1; k <= 703; k++) amostra();
    CHECK_EQ(status(), 1);
    amostra();
    CHECK_EQ(status(), 0);

    /* No disparo, com deslocamento != 0, o overflow é testado na hora */
    ligar_som();
    w16(0x04000060, 0x0011);
    w16(0x04000062, 0xF080);
    w16(0x04000064, 0x8000 | 1500);                              /* 1500 + 750 = 2250 */
    CHECK_EQ(status(), 0);

    /* Tempo 0 desliga o sweep: a frequência não muda e o canal não desliga */
    ligar_som();
    w16(0x04000060, 0x0001);                                     /* tempo 0, deslocamento 1, aumentar */
    w16(0x04000062, 0xF080);
    w16(0x04000064, 0x8000 | 1000);
    for (int k = 1; k <= 2000; k++) amostra();
    CHECK_EQ(status(), 1);
}

static void teste_onda(void) {
    printf("PSG: canal 3 - onda\n");

    /* A CPU escreve no banco que NÃO está tocando. Com o bit 6 = 1 toca o banco 1 e a CPU enxerga o 0. */
    ligar_som();
    w16(0x04000070, 0x0040);
    for (uint32_t i = 0; i < 16; i++) {
        uint8_t alto = (uint8_t)((2 * i) & 0xF), baixo = (uint8_t)((2 * i + 1) & 0xF);
        gba_memoria_escrever8(0x04000090 + i, (uint8_t)((alto << 4) | baixo));   /* amostras 0..15, 0..15 */
    }
    CHECK_EQ(r16(0x04000090), 0x2301);                           /* bytes 0x01 e 0x23 (o nibble alto toca primeiro) */
    w16(0x04000070, 0x0080);                                     /* toca o banco 0, DAC ligado, 32 amostras */
    CHECK_EQ(r16(0x04000090), 0);                                /* a CPU agora enxerga o banco 1 (vazio) */
    w16(0x04000072, 0x2000);                                     /* volume 100%, sem comprimento */
    w16(0x04000074, 0x8000 | 1984);                              /* uma amostra de onda por 512 ciclos */
    CHECK_EQ(status(), 4);

    /* A amostra k toca a posição k mod 32, cujo valor é k mod 16; saída = (2*nibble - 15) * U */
    for (int k = 1; k <= 40; k++) {
        amostra();
        int nib = k % 16;
        CHECK_EQ(esq, (2 * nib - 15) * U);
        CHECK_EQ(dir, (2 * nib - 15) * U);
    }

    /* Volumes (o resultado é truncado em direção a zero): 50% e 25% */
    ligar_som();
    w16(0x04000070, 0x0040);
    for (uint32_t i = 0; i < 16; i++) gba_memoria_escrever8(0x04000090 + i, 0xFF);   /* tudo nibble 15 */
    w16(0x04000070, 0x0080);
    w16(0x04000072, 0x4000);                                     /* 50% */
    w16(0x04000074, 0x8000 | 1984);
    amostra();
    CHECK_EQ(esq, ((2 * 15 - 15) * 2 / 4) * U);                  /* 15 * 2 / 4 = 7 (truncado) */
    w16(0x04000072, 0x6000);                                     /* 25% */
    amostra();
    CHECK_EQ(esq, ((2 * 15 - 15) * 1 / 4) * U);                  /* 15 / 4 = 3 */
    w16(0x04000072, 0xA000);                                     /* força 75% (bit 15), ignora os bits 13-14 */
    amostra();
    CHECK_EQ(esq, ((2 * 15 - 15) * 3 / 4) * U);                  /* 45 / 4 = 11 */
    w16(0x04000072, 0x0000);                                     /* mudo */
    amostra();
    CHECK_EQ(esq, 0);

    /* Modo de 64 amostras (bit 5): toca o banco 0 e depois o 1 */
    ligar_som();
    w16(0x04000070, 0x0040);
    for (uint32_t i = 0; i < 16; i++) gba_memoria_escrever8(0x04000090 + i, (uint8_t)(((2 * i) & 0xF) << 4 | ((2 * i + 1) & 0xF)));
    w16(0x04000070, 0x0080);                                     /* a CPU enxerga o banco 1 */
    for (uint32_t i = 0; i < 16; i++) gba_memoria_escrever8(0x04000090 + i, 0xFF);   /* banco 1: nibble 15 */
    w16(0x04000070, 0x00A0);                                     /* DAC ligado + 64 amostras, começando no banco 0 */
    w16(0x04000072, 0x2000);
    w16(0x04000074, 0x8000 | 1984);
    for (int k = 1; k <= 64; k++) {
        amostra();
        int nib = (k & 63) < 32 ? (k & 63) % 16 : 15;            /* 0..31: banco 0; 32..63: banco 1 */
        CHECK_EQ(esq, (2 * nib - 15) * U);
    }

    /* Com o bit 6 em 64 amostras, começa pelo banco 1 */
    ligar_som();
    w16(0x04000070, 0x0040);
    for (uint32_t i = 0; i < 16; i++) gba_memoria_escrever8(0x04000090 + i, 0x00);   /* banco 0: nibble 0 */
    w16(0x04000070, 0x0080);
    for (uint32_t i = 0; i < 16; i++) gba_memoria_escrever8(0x04000090 + i, 0xFF);   /* banco 1: nibble 15 */
    w16(0x04000070, 0x00E0);                                     /* DAC + 64 amostras + começa no banco 1 */
    w16(0x04000072, 0x2000);
    w16(0x04000074, 0x8000 | 1984);
    amostra();
    CHECK_EQ(esq, 15 * U);                                       /* amostra 1: banco 1 */
    for (int k = 2; k <= 31; k++) amostra();
    amostra();                                                   /* amostra 32: posição 32 -> banco 0 */
    CHECK_EQ(esq, -15 * U);

    /* DAC desligado (bit 7 de SOUND3CNT_L): o disparo não liga o canal, e desligar o DAC o para */
    ligar_som();
    w16(0x04000070, 0x0000);
    w16(0x04000074, 0x8000 | 1984);
    CHECK_EQ(status(), 0);
    w16(0x04000070, 0x0080);
    w16(0x04000074, 0x8000 | 1984);
    CHECK_EQ(status(), 4);
    w16(0x04000070, 0x0000);
    CHECK_EQ(status(), 0);

    /* Comprimento do canal 3: 8 bits, contador = 256 - L. L = 254 -> 2 clocks (amostras 64 e 192) */
    ligar_som();
    w16(0x04000070, 0x0080);
    w16(0x04000072, 0x20FE);
    w16(0x04000074, 0xC000 | 1984);
    for (int k = 1; k <= 191; k++) amostra();
    CHECK_EQ(status(), 4);
    amostra();
    CHECK_EQ(status(), 0);

    /* RAM de onda: acesso por 8 e 16 bits e espelhamento por banco */
    ligar_som();
    w16(0x04000070, 0x0080);                                     /* CPU -> banco 1 */
    w16(0x04000090, 0x1234);
    CHECK_EQ(r16(0x04000090), 0x1234);
    CHECK_EQ(gba_memoria_ler8(0x04000090), 0x34);
    CHECK_EQ(gba_memoria_ler8(0x04000091), 0x12);
    gba_memoria_escrever8(0x0400009F, 0xAB);
    CHECK_EQ(gba_memoria_ler8(0x0400009F), 0xAB);
    w16(0x04000070, 0x00C0);                                     /* CPU -> banco 0 */
    CHECK_EQ(r16(0x04000090), 0);                                /* banco 0 está vazio */
    w16(0x04000070, 0x0080);                                     /* de volta ao banco 1: os dados continuam lá */
    CHECK_EQ(r16(0x04000090), 0x1234);
    CHECK_EQ(gba_memoria_ler8(0x0400009F), 0xAB);

    /* A RAM de onda aceita escrita mesmo com o som desligado */
    limpar();
    w16(0x04000090, 0xBEEF);
    CHECK_EQ(r16(0x04000090), 0xBEEF);
}

/* LFSR de referência (Pan Docs): bit = b0 ^ b1; reg >>= 1; reg |= bit << 14; no modo de 7 bits o
   bit também vai para a posição 6. Estado inicial: todos 1. Devolve a saída (alta quando b0 = 0). */
static int ruido_referencia(unsigned* lfsr, int modo_curto) {
    unsigned l = *lfsr;
    unsigned bit = (l ^ (l >> 1)) & 1;
    l = (l >> 1) | (bit << 14);
    if (modo_curto) l = (l & ~0x40u) | (bit << 6);
    *lfsr = l;
    return (l & 1) ? 0 : 1;
}

static void teste_ruido(void) {
    printf("PSG: canal 4 - ruído\n");

    /* LFSR de 15 bits. Começo derivado à mão (reg depois de k passos; saída alta quando b0 = 0):
         k = 1..14   reg = 0x3FFF, 0x1FFF, ... 0x0001      b0 = 1  -> baixo
         k = 15      reg = 0x4000 (b0^b1 de 0x0001 é 1)   b0 = 0  -> alto
         k = 16..28  reg = 0x2000, ... 0x0002              b0 = 0  -> alto
         k = 29      reg = 0x4001 (b0^b1 de 0x0002 é 1)   b0 = 1  -> baixo
         k = 30      reg = 0x6000                          b0 = 0  -> alto
       O resto da sequência é conferido contra o LFSR de referência acima. */
    static const int periodos[][2] = {            /* {r, s} que dão 512 ciclos por passo */
        { 1, 3 },                                  /* 32*1 << 4 = 512 */
        { 2, 2 },                                  /* 32*2 << 3 = 512 */
        { 4, 1 },                                  /* 32*4 << 2 = 512 */
        { 0, 4 },                                  /* r = 0 vale 0,5: 16 << 5 = 512 */
    };
    for (unsigned t = 0; t < sizeof(periodos) / sizeof(periodos[0]); t++) {
        ligar_som();
        w16(0x04000078, 0xF000);                                 /* volume 15, sem envelope */
        w16(0x0400007C, (uint16_t)(0x8000 | (periodos[t][1] << 4) | periodos[t][0]));
        CHECK_EQ(status(), 8);
        unsigned ref = 0x7FFF;
        for (int k = 1; k <= 400; k++) {
            amostra();
            int alto = ruido_referencia(&ref, 0);
            if (k <= 30) {                                       /* âncora derivada à mão */
                int alto_a_mao = (k >= 15 && k <= 28) || k == 30;
                CHECK_EQ(alto, alto_a_mao);
            }
            CHECK_EQ(esq, alto ? 15 * U : -15 * U);
        }
    }

    /* Modo de 7 bits (bit 3): o bit realimentado também vai para o bit 6, então os bits 0-6 formam um
       LFSR de 7 bits. Começo derivado à mão (bits 0-6 depois de k passos):
         0x3F 0x1F 0x0F 0x07 0x03 0x01      k = 1..6    b0 = 1 -> baixo
         0x40 0x20 0x10 0x08 0x04 0x02      k = 7..12   b0 = 0 -> alto
         0x41                               k = 13      b0 = 1 -> baixo   (0x02: b0^b1 = 1)
         0x60 0x30 0x18 0x0C 0x06           k = 14..18  b0 = 0 -> alto
         0x43 0x21                          k = 19, 20  b0 = 1 -> baixo   (0x06: b0^b1 = 1)
         0x50 0x28                          k = 21, 22  b0 = 0 -> alto */
    ligar_som();
    w16(0x04000078, 0xF000);
    w16(0x0400007C, 0x8000 | (3 << 4) | 1 | 8);
    unsigned ref7 = 0x7FFF;
    for (int k = 1; k <= 400; k++) {
        amostra();
        int alto = ruido_referencia(&ref7, 1);
        if (k <= 22) {
            int alto_a_mao = (k >= 7 && k <= 12) || (k >= 14 && k <= 18) || k == 21 || k == 22;
            CHECK_EQ(alto, alto_a_mao);
        }
        CHECK_EQ(esq, alto ? 15 * U : -15 * U);
    }

    /* Mais rápido: período 32 ciclos (r = 0, s = 0) = 16 passos por amostra. A amplitude é a do
       volume e o canal continua ligado */
    ligar_som();
    w16(0x04000078, 0x7000);
    w16(0x0400007C, 0x8000);
    for (int k = 1; k <= 50; k++) { amostra(); CHECK_EQ(amplitude(), 7 * U); }
    CHECK_EQ(status(), 8);

    /* Comprimento do ruído: 62 -> contador 2 -> desliga na amostra 192 */
    ligar_som();
    w16(0x04000078, 0xF03E);
    w16(0x0400007C, 0xC000 | (3 << 4) | 1);
    for (int k = 1; k <= 191; k++) amostra();
    CHECK_EQ(status(), 8);
    amostra();
    CHECK_EQ(status(), 0);

    /* Sem volume (DAC desligado) o ruído não liga */
    ligar_som();
    w16(0x04000078, 0x0000);
    w16(0x0400007C, 0x8000);
    CHECK_EQ(status(), 0);
}

static void teste_mixagem(void) {
    printf("PSG: mixagem (volume mestre, lados, volume do PSG, Direct Sound)\n");

    /* Canal 2 parado no passo 0 (alto) por 63 amostras: X = 0 -> passo de 32768 ciclos */
    ligar_som();
    w16(SOUNDCNT_L, 0x2235);                                     /* canal 2 em L (bit 13) e R (bit 9); vol L = 3, R = 5 */
    w16(0x04000068, 0xF080);
    w16(0x0400006C, 0x8000 | 0);
    amostra();
    CHECK_EQ(esq, 15 * (3 + 1) * 64);                            /* 3840 */
    CHECK_EQ(dir, 15 * (5 + 1) * 64);                            /* 5760 */

    /* Roteamento: só à esquerda, só à direita, nenhum */
    w16(SOUNDCNT_L, 0x2035);
    amostra();
    CHECK_EQ(esq, 3840);
    CHECK_EQ(dir, 0);
    w16(SOUNDCNT_L, 0x0235);
    amostra();
    CHECK_EQ(esq, 0);
    CHECK_EQ(dir, 5760);
    w16(SOUNDCNT_L, 0x0077);
    amostra();
    CHECK_EQ(esq, 0);
    CHECK_EQ(dir, 0);

    /* Volume do PSG (SOUNDCNT_H bits 0-1): 25%, 50%, 100% */
    w16(SOUNDCNT_L, 0x2235);
    w16(SOUNDCNT_H, 0x0000);
    amostra();
    CHECK_EQ(esq, 15 * 4 * 16);                                  /* 960 */
    w16(SOUNDCNT_H, 0x0001);
    amostra();
    CHECK_EQ(esq, 15 * 4 * 32);                                  /* 1920 */
    w16(SOUNDCNT_H, 0x0002);
    amostra();
    CHECK_EQ(esq, 15 * 4 * 64);                                  /* 3840 */

    /* Dois canais somam: canal 1 e canal 2 com nível +15 cada */
    ligar_som();
    w16(0x04000062, 0xF080);
    w16(0x04000064, 0x8000 | 0);
    w16(0x04000068, 0xF080);
    w16(0x0400006C, 0x8000 | 0);
    amostra();
    CHECK_EQ(esq, 2 * 15 * U);
    CHECK_EQ(dir, 2 * 15 * U);
    CHECK_EQ(status(), 3);

    /* Um canal fora do roteamento não soma */
    w16(SOUNDCNT_L, 0xFF77 & ~0x1100);                           /* tira o canal 1 de L e R */
    amostra();
    CHECK_EQ(esq, 15 * U);

    /* O PSG soma com o Direct Sound e o resultado é limitado a 16 bits */
    ligar_som();
    w16(SOUNDCNT_H, 0x0306);                                     /* PSG 100% + canal A (timer 0) em L e R a 100% */
    w16(0x04000068, 0xF080);
    w16(0x0400006C, 0x8000 | 0);
    gba_sintetizador_escrever_fifo(0, 40);
    gba_sintetizador_timer_estouro(0);
    amostra();
    CHECK_EQ(esq, 40 * 256 + 15 * U);                            /* 10240 + 7680 */
    gba_sintetizador_escrever_fifo(0, 127);
    gba_sintetizador_timer_estouro(0);
    amostra();
    CHECK_EQ(esq, 32767);                                        /* 32512 + 7680 satura */
    gba_sintetizador_escrever_fifo(0, -128);
    gba_sintetizador_timer_estouro(0);
    amostra();
    CHECK_EQ(esq, -32768 + 7680);

    /* Sem o master enable, nada sai nem avança */
    ligar_som();
    w16(0x04000068, 0xF080);
    w16(0x0400006C, 0x8000 | 0);
    w16(SOUNDCNT_X, 0);
    int antes = host_som_amostras;
    gba_sintetizador_atualizar(512 * 10);
    CHECK_EQ(host_som_amostras, antes);
    CHECK_EQ(status(), 0);
}

int main(void) {
    teste_registradores();
    teste_quadrado_duty();
    teste_envelope();
    teste_comprimento();
    teste_sweep();
    teste_onda();
    teste_ruido();
    teste_mixagem();

    printf("\ntest_psg: %d verificações, %d falhas\n", total, falhas);
    return falhas ? 1 : 0;
}
