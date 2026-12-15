/* Testes dos periféricos do emulador: memória, I/O, DMA, timers, som, controles e PPU.
   Roda no PC com ASan/UBSan (veja tests/tests.mk). */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "cpu_arm.h"
#include "cpu_memoria.h"
#include "gba_irq.h"
#include "gba_dma.h"
#include "gba_timers.h"
#include "gba_sintetizador.h"
#include "gba_controles.h"
#include "controles.h"
#include "ppu.h"
#include "ppu_sprites.h"
#include "touch.h"

extern uint32_t host_botoes;
extern int host_som_amostras;
extern int16_t host_som_ultima_esq;
extern int16_t host_som_ultima_dir;

static int falhas = 0;
static int total = 0;

#define CHECK(cond) do { total++; if (!(cond)) { falhas++; \
    printf("  FALHOU %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_EQ(a, b) do { total++; uint32_t _a = (uint32_t)(a), _b = (uint32_t)(b); \
    if (_a != _b) { falhas++; printf("  FALHOU %s:%d: %s = 0x%X, esperado 0x%X\n", __FILE__, __LINE__, #a, _a, _b); } } while (0)

static uint8_t quadro[240 * 160 * 3];

static void limpar(void) {
    gba_memoria_reset();
    cpu_arm_reset();
    ppu_init();
    gba_dma_init();
    gba_timers_init();
    gba_sintetizador_init();
    touch_inicializar();
    host_botoes = 0;
    host_som_amostras = 0;
    host_som_ultima_esq = host_som_ultima_dir = 0;
    memset(quadro, 0xEE, sizeof(quadro));
}

static void w16(uint32_t a, uint16_t v) { gba_memoria_escrever16(a, v); }
static void w32(uint32_t a, uint32_t v) { gba_memoria_escrever32(a, v); }
static void pal(int i, uint16_t v)   { w16(0x05000000u + (uint32_t)i * 2, v); }
static void vram(uint32_t off, uint16_t v) { w16(0x06000000u + off, v); }
static void oam(uint32_t off, uint16_t v)  { w16(0x07000000u + off, v); }

static void renderizar(int linha) { ppu_renderizar_linha(linha, quadro); }

static int px_ok(int x, int y, int r, int g, int b) {
    const uint8_t* p = &quadro[(y * 240 + x) * 3];
    return p[0] == r && p[1] == g && p[2] == b;
}
#define CHECK_PX(x, y, r, g, b) do { total++; if (!px_ok(x, y, r, g, b)) { falhas++; \
    const uint8_t* _p = &quadro[((y) * 240 + (x)) * 3]; \
    printf("  FALHOU %s:%d: pixel(%d,%d) = (%u,%u,%u), esperado (%d,%d,%d)\n", __FILE__, __LINE__, \
           x, y, _p[0], _p[1], _p[2], r, g, b); } } while (0)

#define AZUL     0x7C00
#define VERDE    0x03E0
#define VERMELHO 0x001F

/* ------------------------------------------------------------------------ */
static void teste_memoria(void) {
    printf("memória\n");
    limpar();

    /* Regressão: o antigo "if (endereco < 0x04000000) return bios[...]" escondia EWRAM e IWRAM */
    w32(0x02000000, 0x12345678);
    CHECK_EQ(gba_memoria_ler32(0x02000000), 0x12345678);
    w32(0x03000010, 0xCAFEBABE);
    CHECK_EQ(gba_memoria_ler32(0x03000010), 0xCAFEBABE);
    CHECK_EQ(gba_memoria_ler8(0x03000011), 0xBA);
    CHECK_EQ(gba_memoria_ler16(0x03000012), 0xCAFE);

    /* Espelhos */
    CHECK_EQ(gba_memoria_ler32(0x02040000), 0x12345678);      /* EWRAM a cada 256 KB */
    w32(0x03007FFC, 0xA5A5A5A5);
    CHECK_EQ(gba_memoria_ler32(0x03FFFFFC), 0xA5A5A5A5);      /* IWRAM a cada 32 KB */
    vram(0x10000, 0x1234);
    CHECK_EQ(gba_memoria_ler16(0x06018000), 0x1234);          /* últimos 32 KB da VRAM espelham 0x10000 */
    pal(0, 0x4321);
    CHECK_EQ(gba_memoria_ler16(0x05000400), 0x4321);

    /* Escrita de byte: paleta duplica, OAM ignora */
    gba_memoria_escrever8(0x05000002, 0xAB);
    CHECK_EQ(gba_memoria_ler16(0x05000002), 0xABAB);
    gba_memoria_escrever8(0x07000000, 0x77);
    CHECK_EQ(gba_memoria_ler8(0x07000000), 0x00);

    /* Leitura desalinhada alinha para baixo */
    w32(0x02000100, 0x44332211);
    CHECK_EQ(gba_memoria_ler32(0x02000102), 0x44332211);
    CHECK_EQ(gba_memoria_ler16(0x02000101), 0x2211);

    /* ROM: leitura, espelhos e somente leitura */
    uint8_t rom[16] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 };
    CHECK(gba_rom_carregar(rom, sizeof(rom)));
    CHECK_EQ(gba_memoria_ler32(0x08000000), 0x04030201);
    CHECK_EQ(gba_memoria_ler8(0x0A00000F), 16);
    CHECK_EQ(gba_memoria_ler8(0x0C000001), 2);
    gba_memoria_escrever8(0x08000000, 0xFF);
    CHECK_EQ(gba_memoria_ler8(0x08000000), 1);
    CHECK(!gba_rom_carregar(rom, GBA_ROM_MAX + 1));

    /* SRAM com espelho de 32 KB */
    gba_memoria_escrever8(0x0E000010, 0x5A);
    CHECK_EQ(gba_memoria_ler8(0x0E000010), 0x5A);
    CHECK_EQ(gba_memoria_ler8(0x0E008010), 0x5A);

    /* BIOS: o stub de IRQ está instalado e é somente leitura */
    CHECK_EQ(gba_memoria_ler32(0x00000018), 0xEA000042);
    CHECK_EQ(gba_memoria_ler32(0x00000128), 0xE92D500F);
    gba_memoria_escrever32(0x00000018, 0);
    CHECK_EQ(gba_memoria_ler32(0x00000018), 0xEA000042);

    /* Região sem mapeamento devolve 0 */
    CHECK_EQ(gba_memoria_ler32(0x10000000), 0);
}

static void teste_io(void) {
    printf("registradores de I/O\n");
    limpar();

    w16(0x04000000, 0x0403);
    CHECK_EQ(gba_memoria_ler16(0x04000000), 0x0403);
    gba_memoria_escrever8(0x04000001, 0x12);                  /* byte alto */
    CHECK_EQ(gba_memoria_ler16(0x04000000), 0x1203);

    /* Registrador genérico guarda o valor */
    w16(0x04000008, 0xABCD);
    CHECK_EQ(gba_memoria_ler16(0x04000008), 0xABCD);

    /* IME só tem o bit 0; IF limpa escrevendo 1 */
    w16(0x04000208, 0xFFFF);
    CHECK_EQ(gba_memoria_ler16(0x04000208), 1);
    gba_irq_solicitar(GBA_IRQ_VBLANK | GBA_IRQ_TIMER0);
    CHECK_EQ(gba_memoria_ler16(0x04000202), 0x0009);
    w16(0x04000202, GBA_IRQ_VBLANK);
    CHECK_EQ(gba_memoria_ler16(0x04000202), 0x0008);
    gba_memoria_escrever8(0x04000202, 0x08);                  /* escrita de byte também limpa só o que foi escrito */
    CHECK_EQ(gba_memoria_ler16(0x04000202), 0);

    /* Pendência de interrupção depende de IE & IF */
    gba_irq_solicitar(GBA_IRQ_HBLANK);
    CHECK(!gba_irq_pendente());
    w16(0x04000200, GBA_IRQ_HBLANK);
    CHECK(gba_irq_pendente());
    w16(0x04000208, 0);
    CHECK(!gba_irq_disparavel());
    w16(0x04000208, 1);
    CHECK(gba_irq_disparavel());

    /* HALTCNT: escrita de byte em 0x301 coloca a CPU em HALT */
    CHECK(!cpu.halted);
    gba_memoria_escrever8(0x04000301, 0x00);
    CHECK(cpu.halted);

    /* KEYINPUT: sem botões = 0x3FF; VOL_UP = A (bit 0) */
    CHECK_EQ(gba_memoria_ler16(0x04000130), 0x03FF);
    host_botoes = BOTAO_VOL_UP;
    CHECK_EQ(gba_memoria_ler16(0x04000130), 0x03FE);
    host_botoes = BOTAO_VOL_UP | BOTAO_VOL_DOWN | BOTAO_POWER;
    CHECK_EQ(gba_memoria_ler16(0x04000130), 0x03FF & ~(1 | 2 | 8));
    w16(0x04000130, 0);                                       /* somente leitura */
    CHECK_EQ(gba_memoria_ler16(0x04000130), 0x03FF & ~(1 | 2 | 8));
}

static void teste_touch(void) {
    printf("touch e botões virtuais\n");
    limpar();

    CHECK_EQ(touch_atualizar_controles(), 0xFFFF);
    touch_simular_toque(220, 120);                            /* A */
    CHECK_EQ(touch_atualizar_controles(), 0xFFFF & ~GBA_BUTTON_A);
    touch_simular_toque(190, 120);                            /* B */
    CHECK_EQ(touch_atualizar_controles(), 0xFFFF & ~GBA_BUTTON_B);
    /* Regressão: LEFT/RIGHT/SELECT usavam máscaras erradas (0x4, 0x1, 0x40) */
    touch_simular_toque(20, 115);                             /* LEFT = bit 5 */
    CHECK_EQ(touch_atualizar_controles(), 0xFFFF & ~GBA_BUTTON_LEFT);
    touch_simular_toque(60, 115);                             /* RIGHT = bit 4 */
    CHECK_EQ(touch_atualizar_controles(), 0xFFFF & ~GBA_BUTTON_RIGHT);
    touch_simular_toque(40, 80);                              /* UP = bit 6 */
    CHECK_EQ(touch_atualizar_controles(), 0xFFFF & ~GBA_BUTTON_UP);
    touch_simular_toque(40, 140);                             /* DOWN = bit 7 */
    CHECK_EQ(touch_atualizar_controles(), 0xFFFF & ~GBA_BUTTON_DOWN);
    touch_simular_toque(100, 150);                            /* SELECT = bit 2 */
    CHECK_EQ(touch_atualizar_controles(), 0xFFFF & ~GBA_BUTTON_SELECT);
    touch_simular_toque(140, 150);                            /* START = bit 3 */
    CHECK_EQ(touch_atualizar_controles(), 0xFFFF & ~GBA_BUTTON_START);
    touch_simular_toque(120, 20);                             /* fora de qualquer botão */
    CHECK_EQ(touch_atualizar_controles(), 0xFFFF);

    /* O toque chega ao registrador KEYINPUT junto com os botões físicos */
    touch_simular_toque(220, 120);
    host_botoes = BOTAO_VOL_DOWN;
    CHECK_EQ(gba_memoria_ler16(0x04000130), 0x03FF & ~(GBA_BUTTON_A | GBA_BUTTON_B));
    touch_liberar_toque();
    CHECK(!touch_esta_ativo());

    /* A interface desenha o contorno dos botões sem estourar o buffer */
    touch_desenhar_interface(quadro);
    CHECK(!px_ok(10, 100, 0xEE, 0xEE, 0xEE));                 /* canto do botão LEFT */
    CHECK(px_ok(20, 115, 0xEE, 0xEE, 0xEE));                  /* interior continua intocado */
}

/* ------------------------------------------------------------------------ */
static void dma_config(int n, uint32_t src, uint32_t dst, uint16_t cnt, uint16_t ctrl) {
    uint32_t base = 0x040000B0u + (uint32_t)n * 12;
    w32(base, src);
    w32(base + 4, dst);
    w16(base + 8, cnt);
    w16(base + 10, ctrl);
}

static void teste_dma(void) {
    printf("DMA\n");
    limpar();

    for (uint32_t i = 0; i < 8; i++) w32(0x02000000 + i * 4, 0x11110000u + i);

    /* DMA3 imediato, 32 bits */
    dma_config(3, 0x02000000, 0x03000000, 8, 0x8000 | (1 << 10));
    for (uint32_t i = 0; i < 8; i++) CHECK_EQ(gba_memoria_ler32(0x03000000 + i * 4), 0x11110000u + i);
    CHECK_EQ(gba_memoria_ler16(0x040000DE) & 0x8000, 0);       /* bit de enable cai ao terminar */
    CHECK_EQ(gba_memoria_ler32(0x040000D4), 0);                /* registradores de endereço são somente escrita */

    /* 16 bits com origem fixa (preenchimento) */
    w16(0x02000100, 0xBEEF);
    dma_config(3, 0x02000100, 0x03000100, 4, 0x8000 | (2 << 7));
    for (uint32_t i = 0; i < 4; i++) CHECK_EQ(gba_memoria_ler16(0x03000100 + i * 2), 0xBEEF);
    CHECK_EQ(gba_memoria_ler16(0x03000108), 0);

    /* Destino decrementando */
    dma_config(3, 0x02000000, 0x03000210, 3, 0x8000 | (1 << 10) | (1 << 5));
    CHECK_EQ(gba_memoria_ler32(0x03000210), 0x11110000);
    CHECK_EQ(gba_memoria_ler32(0x0300020C), 0x11110001);
    CHECK_EQ(gba_memoria_ler32(0x03000208), 0x11110002);

    /* Contagem 0 = máximo; DMA0 limita endereço a 27 bits */
    limpar();
    w32(0x02000000, 0x12121212);
    dma_config(0, 0x02000000, 0x03000000, 1, 0x8000 | (1 << 10) | (1 << 14));
    CHECK_EQ(gba_memoria_ler32(0x03000000), 0x12121212);

    /* IRQ ao final (bit 14) vira IF bit 8 + n */
    CHECK_EQ(gba_memoria_ler16(0x04000202) & GBA_IRQ_DMA0, GBA_IRQ_DMA0);

    /* Disparo em V-Blank: não roda enquanto o gatilho não ocorre */
    limpar();
    w32(0x02000000, 0xAAAA5555);
    dma_config(3, 0x02000000, 0x03000000, 1, 0x8000 | (1 << 10) | (1 << 12));
    CHECK_EQ(gba_memoria_ler32(0x03000000), 0);
    gba_dma_hblank();
    CHECK_EQ(gba_memoria_ler32(0x03000000), 0);
    gba_dma_vblank();
    CHECK_EQ(gba_memoria_ler32(0x03000000), 0xAAAA5555);

    /* Repetição em H-Blank continua habilitada e recarrega a contagem */
    limpar();
    w32(0x02000000, 0x01010101);
    w32(0x02000004, 0x02020202);
    dma_config(3, 0x02000000, 0x03000000, 1, 0x8000 | (1 << 10) | (2 << 12) | (1 << 9));
    gba_dma_hblank();
    gba_dma_hblank();
    CHECK_EQ(gba_memoria_ler32(0x03000000), 0x01010101);
    CHECK_EQ(gba_memoria_ler32(0x03000004), 0x02020202);
    CHECK(gba_memoria_ler16(0x040000DE) & 0x8000);

    /* Escrever a mesma configuração com o DMA ligado não reinicia o canal */
    uint16_t ctrl = gba_memoria_ler16(0x040000DE);
    w16(0x040000DE, ctrl);
    CHECK_EQ(gba_memoria_ler32(0x03000000), 0x01010101);
}

/* ------------------------------------------------------------------------ */
static void teste_timers(void) {
    printf("timers\n");
    limpar();

    /* Timer 0, prescaler 1, recarga 0xFFF0, IRQ habilitada */
    w16(0x04000100, 0xFFF0);
    w16(0x04000102, 0x80 | 0x40);
    CHECK_EQ(gba_memoria_ler16(0x04000100), 0xFFF0);
    gba_timers_atualizar(15);
    CHECK_EQ(gba_memoria_ler16(0x04000100), 0xFFFF);
    CHECK_EQ(gba_memoria_ler16(0x04000202) & GBA_IRQ_TIMER0, 0);
    gba_timers_atualizar(1);                                   /* estoura */
    CHECK_EQ(gba_memoria_ler16(0x04000202) & GBA_IRQ_TIMER0, GBA_IRQ_TIMER0);
    CHECK_EQ(gba_memoria_ler16(0x04000100), 0xFFF0);

    /* Regressão: o main passava o total acumulado da linha; aqui só o delta importa */
    limpar();
    w16(0x04000100, 0x0000);
    w16(0x04000102, 0x80);
    for (int i = 0; i < 100; i++) gba_timers_atualizar(4);     /* 100 passos de 4 ciclos */
    CHECK_EQ(gba_memoria_ler16(0x04000100), 400);

    /* Prescaler /64: a fração de ciclos fica no acumulador (antes: 2 >> 6 = 0 e o timer nunca andava) */
    limpar();
    w16(0x04000100, 0);
    w16(0x04000102, 0x80 | 1);
    for (int i = 0; i < 32; i++) gba_timers_atualizar(2);      /* 64 ciclos no total */
    CHECK_EQ(gba_memoria_ler16(0x04000100), 1);
    for (int i = 0; i < 31; i++) gba_timers_atualizar(2);
    CHECK_EQ(gba_memoria_ler16(0x04000100), 1);
    gba_timers_atualizar(2);
    CHECK_EQ(gba_memoria_ler16(0x04000100), 2);

    /* Escrever o controle com o timer já ligado não zera o contador */
    limpar();
    w16(0x04000100, 100);
    w16(0x04000102, 0x80);
    gba_timers_atualizar(10);
    w16(0x04000102, 0x80);
    CHECK_EQ(gba_memoria_ler16(0x04000100), 110);
    w16(0x04000100, 5);                                        /* altera só a recarga */
    CHECK_EQ(gba_memoria_ler16(0x04000100), 110);

    /* Cascata: timer 1 conta os estouros do timer 0 */
    limpar();
    w16(0x04000100, 0xFFFE);                                   /* timer 0 estoura a cada 2 ciclos */
    w16(0x04000104, 0x0000);
    w16(0x04000106, 0x80 | 0x04 | 0x40);                       /* timer 1 em cascata com IRQ */
    w16(0x04000102, 0x80);
    gba_timers_atualizar(2);
    CHECK_EQ(gba_memoria_ler16(0x04000104), 1);
    gba_timers_atualizar(6);
    CHECK_EQ(gba_memoria_ler16(0x04000104), 4);
    CHECK_EQ(gba_memoria_ler16(0x04000202) & GBA_IRQ_TIMER1, 0);

    /* Endereços fora da faixa dos timers não causam acesso inválido */
    CHECK_EQ(gba_timers_ler16(0x040000FC), 0);
    CHECK_EQ(gba_timers_ler16(0x04000110), 0);
    gba_timers_escrever16(0x04000110, 0x1234);
}

/* A saída de áudio sai a 32768 Hz de gba_sintetizador_atualizar(), não mais do estouro do timer */
static void amostrar(void) { gba_sintetizador_atualizar(GBA_SOM_CICLOS_POR_AMOSTRA); }

static void teste_som(void) {
    printf("som (FIFO + DMA especial)\n");
    limpar();

    w16(0x04000084, 0x0080);                                   /* master enable */
    w16(0x04000082, 0x0304);                                   /* A: L+R, timer 0, volume 100% */

    for (uint32_t i = 0; i < 32; i++) gba_memoria_escrever8(0x02000200 + i, (uint8_t)(i + 1));
    dma_config(1, 0x02000200, 0x040000A0, 4, 0x8000 | (3 << 12) | (1 << 9) | (1 << 10));

    gba_sintetizador_timer_estouro(0);                         /* FIFO vazio: não há amostra, mas pede DMA */
    amostrar();
    CHECK_EQ(host_som_amostras, 1);
    CHECK_EQ(host_som_ultima_esq, 0);

    gba_sintetizador_timer_estouro(0);                         /* 1ª amostra do DMA (valor 1) */
    amostrar();
    CHECK_EQ(host_som_ultima_esq, 1 * 256);
    CHECK_EQ(host_som_ultima_dir, 1 * 256);

    /* depois de 16 amostras o FIFO pede o 2º bloco do DMA (valores 17..32) */
    for (int i = 0; i < 16; i++) gba_sintetizador_timer_estouro(0);   /* consome valores 2..17 */
    amostrar();
    CHECK_EQ(host_som_ultima_esq, 17 * 256);

    /* Timer 1 não afeta o canal A (que usa o timer 0): o FIFO não é consumido */
    gba_sintetizador_timer_estouro(1);
    amostrar();
    CHECK_EQ(host_som_ultima_esq, 17 * 256);
    gba_sintetizador_timer_estouro(0);
    amostrar();
    CHECK_EQ(host_som_ultima_esq, 18 * 256);

    /* A saída é uma amostra a cada 512 ciclos, independente dos estouros de timer */
    int antes = host_som_amostras;
    gba_sintetizador_atualizar(511);
    CHECK_EQ(host_som_amostras, antes);
    gba_sintetizador_atualizar(1);
    CHECK_EQ(host_som_amostras, antes + 1);
    gba_sintetizador_atualizar(512 * 3 + 100);
    CHECK_EQ(host_som_amostras, antes + 4);

    /* Volume 50% e canal só à direita */
    limpar();
    w16(0x04000084, 0x0080);
    w16(0x04000082, 0x0100);                                   /* A só à direita, volume 50% */
    w32(0x040000A0, 0x00000040);                               /* primeira amostra = 0x40 */
    gba_sintetizador_timer_estouro(0);
    amostrar();
    CHECK_EQ(host_som_ultima_esq, 0);
    CHECK_EQ(host_som_ultima_dir, 0x40 * 128);

    /* Amostra negativa e limite do FIFO (32 bytes) */
    limpar();
    w16(0x04000084, 0x0080);
    w16(0x04000082, 0x0304);
    w32(0x040000A0, 0x000000F0);                               /* -16 */
    gba_sintetizador_timer_estouro(0);
    amostrar();
    CHECK_EQ(host_som_ultima_esq, -16 * 256);
    for (int i = 0; i < 100; i++) w32(0x040000A0, 0x01010101); /* encher além do limite não corrompe memória */

    /* Som desligado no master enable: nada é enviado */
    limpar();
    w16(0x04000082, 0x0304);
    w32(0x040000A0, 0x01010101);
    gba_sintetizador_timer_estouro(0);
    amostrar();
    CHECK_EQ(host_som_amostras, 0);
}

/* ------------------------------------------------------------------------ */
static void teste_ppu_basico(void) {
    printf("PPU: backdrop, bitmap e flags\n");
    limpar();

    /* Backdrop (cor 0 da paleta) quando nenhuma camada está ligada */
    pal(0, AZUL);
    w16(0x04000000, 0x0000);
    renderizar(0);
    CHECK_PX(0, 0, 0, 0, 255);
    CHECK_PX(239, 0, 0, 0, 255);

    /* Forced blank = branco */
    w16(0x04000000, 0x0080);
    renderizar(1);
    CHECK_PX(5, 1, 255, 255, 255);

    /* Modo 3: cor direta de 15 bits */
    w16(0x04000000, 0x0403);
    vram(((2 * 240) + 5) * 2, VERDE);
    renderizar(2);
    CHECK_PX(5, 2, 0, 255, 0);
    CHECK_PX(6, 2, 0, 0, 0);                                   /* VRAM zerada é preto, não o backdrop */

    /* Modo 4: índices de 8 bits + paleta; índice 0 é transparente */
    limpar();
    pal(0, AZUL);
    pal(5, VERMELHO);
    w16(0x04000000, 0x0404);
    vram(1 * 240 + 2, 0x0500);                                  /* pixels (2,1) = 0 e (3,1) = 5 */
    renderizar(1);
    CHECK_PX(3, 1, 255, 0, 0);
    CHECK_PX(4, 1, 0, 0, 255);
    /* troca de página (bit 4) lê de 0xA000 */
    w16(0x04000000, 0x0414);
    vram(0xA000 + 1 * 240 + 6, 0x0500);                         /* pixel (7,1) = 5 */
    renderizar(1);
    CHECK_PX(7, 1, 255, 0, 0);
    CHECK_PX(3, 1, 0, 0, 255);

    /* Modo 5: 160x128, fora disso mostra o backdrop */
    limpar();
    pal(0, AZUL);
    w16(0x04000000, 0x0405);
    vram((10 * 160 + 4) * 2, VERDE);
    renderizar(10);
    CHECK_PX(4, 10, 0, 255, 0);
    CHECK_PX(170, 10, 0, 0, 255);
    renderizar(140);
    CHECK_PX(4, 140, 0, 0, 255);

    /* Flags e IRQs de V-Blank, H-Blank e V-Count */
    limpar();
    w16(0x04000004, (50 << 8) | (1 << 3) | (1 << 4) | (1 << 5));
    renderizar(10);
    CHECK_EQ(gba_memoria_ler16(0x04000006), 10);
    CHECK_EQ(gba_memoria_ler16(0x04000004) & 7, 0);
    renderizar(50);
    CHECK_EQ(gba_memoria_ler16(0x04000004) & 4, 4);
    CHECK_EQ(gba_memoria_ler16(0x04000202) & GBA_IRQ_VCOUNT, GBA_IRQ_VCOUNT);
    renderizar(51);
    CHECK_EQ(gba_memoria_ler16(0x04000004) & 4, 0);
    ppu_hblank(51);
    CHECK_EQ(gba_memoria_ler16(0x04000004) & 2, 2);
    CHECK_EQ(gba_memoria_ler16(0x04000202) & GBA_IRQ_HBLANK, GBA_IRQ_HBLANK);
    renderizar(160);
    CHECK_EQ(gba_memoria_ler16(0x04000004) & 1, 1);
    CHECK_EQ(gba_memoria_ler16(0x04000004) & 2, 0);            /* H-Blank vale só para a linha anterior */
    CHECK_EQ(gba_memoria_ler16(0x04000202) & GBA_IRQ_VBLANK, GBA_IRQ_VBLANK);
    renderizar(227);
    CHECK_EQ(gba_memoria_ler16(0x04000004) & 1, 0);            /* V-Blank cai na última linha */
    /* bits 0-2 do DISPSTAT são somente leitura */
    w16(0x04000004, 0x0007);
    CHECK_EQ(gba_memoria_ler16(0x04000004) & 7, 0);

    /* V-Blank sem o bit de IRQ habilitado não levanta IF */
    limpar();
    renderizar(160);
    CHECK_EQ(gba_memoria_ler16(0x04000202), 0);

    /* DMA de V-Blank é disparado na linha 160, e o de H-Blank só nas linhas visíveis */
    limpar();
    w32(0x02000000, 0x77777777);
    dma_config(3, 0x02000000, 0x03000000, 1, 0x8000 | (1 << 10) | (1 << 12));
    renderizar(159);
    CHECK_EQ(gba_memoria_ler32(0x03000000), 0);
    renderizar(160);
    CHECK_EQ(gba_memoria_ler32(0x03000000), 0x77777777);
    limpar();
    w32(0x02000000, 0x66666666);
    dma_config(3, 0x02000000, 0x03000000, 1, 0x8000 | (1 << 10) | (2 << 12));
    ppu_hblank(170);
    CHECK_EQ(gba_memoria_ler32(0x03000000), 0);
    ppu_hblank(10);
    CHECK_EQ(gba_memoria_ler32(0x03000000), 0x66666666);
}

static void teste_ppu_texto(void) {
    printf("PPU: fundos de texto\n");
    limpar();

    pal(0, AZUL);
    pal(1, VERDE);
    w16(0x04000000, 0x0100);                                   /* modo 0, BG0 */
    w16(0x04000008, (8 << 8));                                 /* mapa em 0x4000, tiles em 0, 4bpp, prioridade 0 */
    for (int i = 0; i < 16; i++) vram(32 + i * 2, 0x1111);     /* tile 1 inteiro com índice 1 */
    vram(0x4000, 1);                                           /* mapa(0,0) = tile 1 */

    renderizar(0);
    CHECK_PX(0, 0, 0, 255, 0);
    CHECK_PX(7, 0, 0, 255, 0);
    CHECK_PX(8, 0, 0, 0, 255);                                 /* tile 0 é transparente: aparece o backdrop */
    renderizar(7);
    CHECK_PX(0, 7, 0, 255, 0);
    renderizar(8);
    CHECK_PX(0, 8, 0, 0, 255);                                 /* mapa(0,1) = tile 0 */

    /* Scroll horizontal e vertical */
    w16(0x04000010, 4);
    renderizar(0);
    CHECK_PX(3, 0, 0, 255, 0);
    CHECK_PX(4, 0, 0, 0, 255);
    w16(0x04000010, 0);
    w16(0x04000012, 4);                                        /* VOFS = 4: a linha 3 mostra a linha 7 do tile */
    renderizar(3);
    CHECK_PX(0, 3, 0, 255, 0);
    renderizar(4);
    CHECK_PX(0, 4, 0, 0, 255);
    w16(0x04000012, 0);

    /* Flip horizontal + banco de paleta 3: pixel (0,0) do tile 2 vai para x = 7 */
    pal(3 * 16 + 2, VERMELHO);
    vram(64, 0x0002);                                          /* tile 2: primeiro pixel da linha 0 tem índice 2 */
    vram(0x4000, 2 | 0x0400 | (3 << 12));
    renderizar(0);
    CHECK_PX(7, 0, 255, 0, 0);
    CHECK_PX(0, 0, 0, 0, 255);
    vram(0x4000, 2 | (3 << 12));                               /* sem flip: fica em x = 0 */
    renderizar(0);
    CHECK_PX(0, 0, 255, 0, 0);
    CHECK_PX(7, 0, 0, 0, 255);
    /* Flip vertical: a linha 0 do tile aparece na linha 7 */
    vram(0x4000, 2 | 0x0800 | (3 << 12));
    renderizar(7);
    CHECK_PX(0, 7, 255, 0, 0);
    renderizar(0);
    CHECK_PX(0, 0, 0, 0, 255);

    /* 8 bpp */
    limpar();
    pal(0, AZUL);
    pal(7, VERMELHO);
    w16(0x04000000, 0x0100);
    w16(0x04000008, (8 << 8) | 0x80);
    vram(0, 0x0007);                                           /* tile 0, pixel (0,0) = índice 7 */
    renderizar(0);
    CHECK_PX(0, 0, 255, 0, 0);
    CHECK_PX(1, 0, 0, 0, 255);

    /* Mapa 512x256: o segundo bloco de 32 colunas fica em screenbase + 0x800 */
    limpar();
    pal(0, AZUL);
    pal(1, VERDE);
    w16(0x04000000, 0x0100);
    w16(0x04000008, (8 << 8) | (1 << 14));                     /* tamanho 512x256 */
    for (int i = 0; i < 16; i++) vram(32 + i * 2, 0x1111);
    vram(0x4000 + 0x800, 1);                                   /* bloco 1, entrada (0,0) = coluna 32 */
    w16(0x04000010, 256);                                      /* HOFS = 256 pixels -> começa na coluna 32 */
    renderizar(0);
    CHECK_PX(0, 0, 0, 255, 0);
    CHECK_PX(8, 0, 0, 0, 255);

    /* Camada desabilitada no DISPCNT não aparece */
    limpar();
    pal(0, AZUL);
    pal(1, VERDE);
    w16(0x04000000, 0x0000);
    w16(0x04000008, (8 << 8));
    for (int i = 0; i < 16; i++) vram(32 + i * 2, 0x1111);
    vram(0x4000, 1);
    renderizar(0);
    CHECK_PX(0, 0, 0, 0, 255);
}

static void teste_ppu_afim(void) {
    printf("PPU: fundo afim (modo 2)\n");
    limpar();

    pal(0, AZUL);
    pal(9, VERDE);
    w16(0x04000000, 0x0402);                                   /* modo 2, BG2 */
    w16(0x0400000C, (8 << 8));                                 /* BG2CNT: mapa 0x4000, tiles 0, 128x128 */
    w16(0x04000020, 0x100);                                    /* PA = 1.0 */
    w16(0x04000026, 0x100);                                    /* PD = 1.0 */
    for (int i = 0; i < 4; i++) vram(64 + i * 2, 0x0909);      /* tile 1 (8bpp): primeira linha com índice 9 */
    vram(0x4000, 0x0001);                                      /* mapa: [0] = 1, [1] = 0 */

    renderizar(0);
    CHECK_PX(0, 0, 0, 255, 0);
    CHECK_PX(7, 0, 0, 255, 0);
    CHECK_PX(8, 0, 0, 0, 255);
    CHECK_PX(130, 0, 0, 0, 255);                               /* além de 128 pixels e sem wrap: transparente */

    /* Escala 2x: cada pixel da tela avança 2 texels */
    w16(0x04000020, 0x200);
    renderizar(0);
    CHECK_PX(3, 0, 0, 255, 0);                                 /* texel 6 */
    CHECK_PX(4, 0, 0, 0, 255);                                 /* texel 8 */

    /* Com wrap (bit 13) o fundo se repete a cada 128 pixels */
    w16(0x04000020, 0x100);
    w16(0x0400000C, (8 << 8) | (1 << 13));
    renderizar(0);
    CHECK_PX(128, 0, 0, 255, 0);
    CHECK_PX(136, 0, 0, 0, 255);

    /* Ponto de referência negativo (28 bits com sinal): desloca o fundo 8 pixels para a direita */
    w32(0x04000028, (uint32_t)(-8 * 256) & 0x0FFFFFFFu);
    renderizar(0);
    CHECK_PX(8, 0, 0, 255, 0);                                 /* x = 8 enxerga o texel 0 */
    CHECK_PX(15, 0, 0, 255, 0);
    CHECK_PX(16, 0, 0, 0, 255);                                /* texel 8: tile 0, transparente */
    CHECK_PX(0, 0, 0, 0, 255);                                 /* com wrap, x = 0 enxerga o texel -8 == 120 (transparente) */
    CHECK_PX(136, 0, 0, 255, 0);                               /* x = 136 -> texel 128 == 0 (wrap de 128 pixels) */
}

static void teste_ppu_sprites(void) {
    printf("PPU: sprites\n");
    limpar();

    pal(0, AZUL);
    pal(0x100 + 1, VERMELHO);                                  /* paleta de objetos, índice 1 */
    w16(0x04000000, 0x1040);                                   /* modo 0 + OBJ + mapeamento 1D (sem BG) */
    for (int i = 0; i < 16; i++) vram(0x10000 + i * 2, 0x1111);/* tile 0 do OBJ */

    /* Esconde todos os sprites e liga só o 0 (no hardware real o jogo faz isso na inicialização) */
    for (int i = 0; i < 128; i++) oam((uint32_t)i * 8, 0x0200);
    oam(0, 10);                                                /* Y = 10, 4bpp, quadrado */
    oam(2, 20);                                                /* X = 20, tamanho 8x8 */
    oam(4, 0);                                                 /* tile 0, prioridade 0, paleta 0 */

    renderizar(9);
    CHECK_PX(20, 9, 0, 0, 255);
    renderizar(10);
    CHECK_PX(19, 10, 0, 0, 255);
    CHECK_PX(20, 10, 255, 0, 0);
    CHECK_PX(27, 10, 255, 0, 0);
    CHECK_PX(28, 10, 0, 0, 255);
    renderizar(17);
    CHECK_PX(20, 17, 255, 0, 0);
    renderizar(18);
    CHECK_PX(20, 18, 0, 0, 255);

    /* Objeto desativado (bit 9 do atributo 0) */
    oam(0, 10 | 0x0200);
    renderizar(10);
    CHECK_PX(20, 10, 0, 0, 255);
    oam(0, 10);

    /* X negativo (9 bits com sinal): sprite parcialmente fora da tela à esquerda */
    oam(2, 0x1FC);                                             /* X = -4 */
    renderizar(10);
    CHECK_PX(0, 10, 255, 0, 0);
    CHECK_PX(3, 10, 255, 0, 0);
    CHECK_PX(4, 10, 0, 0, 255);
    oam(2, 20);

    /* Sprite 16x16 (tamanho 1) com flip horizontal: só o primeiro tile-pixel é opaco */
    limpar();
    pal(0, AZUL);
    pal(0x100 + 1, VERMELHO);
    w16(0x04000000, 0x1040);
    for (int i = 0; i < 128; i++) oam((uint32_t)i * 8, 0x0200);
    vram(0x10000, 0x0001);                                     /* tile 0: pixel (0,0) = índice 1 */
    oam(0, 0);
    oam(2, (1 << 14) | (1 << 12) | 40);                        /* 16x16, hflip, X = 40 */
    oam(4, 0);
    renderizar(0);
    CHECK_PX(55, 0, 255, 0, 0);                                /* pixel (0,0) foi para x = 40 + 15 */
    CHECK_PX(40, 0, 0, 0, 255);

    /* Sprite afim com matriz identidade desenha igual ao normal */
    limpar();
    pal(0, AZUL);
    pal(0x100 + 1, VERMELHO);
    w16(0x04000000, 0x1040);
    for (int i = 0; i < 128; i++) oam((uint32_t)i * 8, 0x0200);
    for (int i = 0; i < 16; i++) vram(0x10000 + i * 2, 0x1111);
    oam(0, 0x0100 | 5);                                        /* afim, Y = 5 */
    oam(2, 30);                                                /* grupo 0, X = 30 */
    oam(4, 0);
    oam(0x06, 0x100);                                          /* PA */
    oam(0x0E, 0);                                              /* PB */
    oam(0x16, 0);                                              /* PC */
    oam(0x1E, 0x100);                                          /* PD */
    renderizar(5);
    CHECK_PX(30, 5, 255, 0, 0);
    CHECK_PX(37, 5, 255, 0, 0);
    CHECK_PX(38, 5, 0, 0, 255);
    renderizar(12);
    CHECK_PX(30, 12, 255, 0, 0);
    renderizar(13);
    CHECK_PX(30, 13, 0, 0, 255);

    /* Prioridade entre sprite e fundo */
    limpar();
    pal(0, AZUL);
    pal(1, VERDE);
    pal(0x100 + 1, VERMELHO);
    w16(0x04000000, 0x1140);                                   /* BG0 + OBJ */
    w16(0x04000008, (8 << 8));                                 /* BG0 prioridade 0 */
    for (int i = 0; i < 16; i++) vram(32 + i * 2, 0x1111);     /* tile 1 do BG (verde) */
    vram(0x4000, 1);
    for (int i = 0; i < 16; i++) vram(0x10000 + i * 2, 0x1111);/* tile 0 do OBJ (vermelho) */
    for (int i = 0; i < 128; i++) oam((uint32_t)i * 8, 0x0200);
    oam(0, 0);
    oam(2, 0);
    oam(4, (1 << 10));                                         /* sprite com prioridade 1 */
    renderizar(0);
    CHECK_PX(0, 0, 0, 255, 0);                                 /* BG (prio 0) vence o sprite (prio 1) */
    oam(4, 0);                                                 /* mesma prioridade: sprite vence */
    renderizar(0);
    CHECK_PX(0, 0, 255, 0, 0);
    w16(0x04000008, (8 << 8) | 1);                             /* BG com prioridade 1 */
    oam(4, (1 << 10));                                         /* sprite prio 1 também: sprite vence */
    renderizar(0);
    CHECK_PX(0, 0, 255, 0, 0);

    /* Sprites desligados no DISPCNT não aparecem */
    w16(0x04000000, 0x0140);
    renderizar(0);
    CHECK_PX(0, 0, 0, 255, 0);
}

int main(void) {
    teste_memoria();
    teste_io();
    teste_touch();
    teste_dma();
    teste_timers();
    teste_som();
    teste_ppu_basico();
    teste_ppu_texto();
    teste_ppu_afim();
    teste_ppu_sprites();

    printf("\n%d verificações, %d falhas\n", total, falhas);
    return falhas ? 1 : 0;
}
