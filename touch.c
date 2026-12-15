#include "touch.h"
#include "ppu.h"          // Para saber as dimensões da tela
#include "gba_controles.h" // Para enviar os comandos de botões simulados
#include <stdint.h>

// Regiões dos botões virtuais na tela (coordenadas X, Y). O tipo BotaoVirtual_t vem de touch.h.
// Mapeamento dos botões (configurado para tela de 240x160).
// As máscaras vêm de gba_controles.h para não divergirem do registrador KEYINPUT do GBA.
static BotaoVirtual_t botoes_virtuais[] = {
    {25,  72,  65,  99,  GBA_BUTTON_UP,     "UP"},     // D-Pad Cima
    {10,  100, 40,  130, GBA_BUTTON_LEFT,   "LEFT"},   // D-Pad Esquerda
    {50,  100, 80,  130, GBA_BUTTON_RIGHT,  "RIGHT"},  // D-Pad Direita
    {25,  131, 65,  158, GBA_BUTTON_DOWN,   "DOWN"},   // D-Pad Baixo
    {180, 110, 205, 135, GBA_BUTTON_B,      "B"},      // Botão B
    {210, 110, 235, 135, GBA_BUTTON_A,      "A"},      // Botão A
    {90,  145, 120, 155, GBA_BUTTON_SELECT, "SELECT"}, // SELECT
    {130, 145, 160, 155, GBA_BUTTON_START,  "START"}   // START
};

#define TOTAL_BOTOES ((int)(sizeof(botoes_virtuais) / sizeof(botoes_virtuais[0])))

// Variáveis globais para armazenar o estado do toque
static int toque_ativo = 0;
static int toque_x = 0;
static int toque_y = 0;

// ============================================================================
// INICIALIZAR TOUCHSCREEN
// ============================================================================
void touch_inicializar(void) {
    // Configurar o barramento I2C para comunicação com o chip FT6206 do MT6739
    // Em um sistema bare-metal real, isso incluiria:
    // - Habilitar clock do I2C
    // - Configurar pinos de SDA e SCL
    // - Definir velocidade da comunicação (400kHz típico)
    
    // Para este emulador, apenas resetamos o estado
    toque_ativo = 0;
    toque_x = 0;
    toque_y = 0;
}

// ============================================================================
// LER DADOS DO TOUCHSCREEN
// ============================================================================
void touch_ler_dados(int *out_x, int *out_y, int *detectado) {
    // Em bare-metal real, leríamos os registradores do barramento I2C:
    // uint8_t dados[4];
    // i2c_ler_registradores(TOUCH_I2C_ADDR, REG_TOUCH_STATUS, dados, 4);
    // 
    // Extrairíamos:
    // - dados[0]: número de pontos tocados
    // - dados[1-2]: coordenada X (12 bits)
    // - dados[3-4]: coordenada Y (12 bits)
    
    // Simulação: retorna os dados armazenados
    *detectado = toque_ativo;
    *out_x = toque_x;
    *out_y = toque_y;
}

// ============================================================================
// ATUALIZAR CONTROLES BASEADO NO TOQUE
// ============================================================================
uint16_t touch_atualizar_controles(void) {
    int x = 0, y = 0, tocado = 0;
    uint16_t mascara_retorno = 0xFFFF; // No GBA, 1 = solto, 0 = pressionado

    touch_ler_dados(&x, &y, &tocado);

    if (tocado) {
        for (int i = 0; i < TOTAL_BOTOES; i++) {
            // Verifica se o ponto tocado está dentro do quadrado do botão
            if (x >= botoes_virtuais[i].x_min && x <= botoes_virtuais[i].x_max &&
                y >= botoes_virtuais[i].y_min && y <= botoes_virtuais[i].y_max) {
                
                // Limpa o bit correspondente para simular o botão pressionado
                mascara_retorno &= ~(botoes_virtuais[i].gba_button_mask);
            }
        }
    }

    return mascara_retorno;
}

// ============================================================================
// DESENHAR INTERFACE DOS BOTÕES VIRTUAIS NA TELA
// ============================================================================
// Cores em BGR 5-5-5 (mesmo formato do GBA)
#define COR_CINZA    0x42A4
#define COR_VERMELHO 0x001F
#define COR_VERDE    0x03E0
#define COR_AZUL     0x7C00

static void touch_pixel(uint8_t* buffer, int x, int y, uint16_t cor) {
    if (x < 0 || x >= 240 || y < 0 || y >= 160) return;
    uint32_t r = cor & 0x1F, g = (cor >> 5) & 0x1F, b = (cor >> 10) & 0x1F;
    uint8_t* p = &buffer[((uint32_t)y * 240u + (uint32_t)x) * 3u];
    p[0] = (uint8_t)((r << 3) | (r >> 2));
    p[1] = (uint8_t)((g << 3) | (g >> 2));
    p[2] = (uint8_t)((b << 3) | (b >> 2));
}

void touch_desenhar_interface(uint8_t* buffer_tela_tcl) {
    if (buffer_tela_tcl == 0) return;

    for (int i = 0; i < TOTAL_BOTOES; i++) {
        const BotaoVirtual_t* bt = &botoes_virtuais[i];

        // Cor baseada no tipo de botão
        uint16_t cor = COR_CINZA;
        if (bt->label[0] == 'A') cor = COR_VERMELHO;
        else if (bt->label[0] == 'B') cor = COR_VERDE;
        else if (bt->label[0] == 'S' && bt->label[1] == 'T') cor = COR_AZUL;

        // Só o contorno, para não esconder a imagem do jogo
        for (int x = bt->x_min; x <= bt->x_max; x++) {
            touch_pixel(buffer_tela_tcl, x, bt->y_min, cor);
            touch_pixel(buffer_tela_tcl, x, bt->y_max, cor);
        }
        for (int y = bt->y_min; y <= bt->y_max; y++) {
            touch_pixel(buffer_tela_tcl, bt->x_min, y, cor);
            touch_pixel(buffer_tela_tcl, bt->x_max, y, cor);
        }
    }
}

// ============================================================================
// SIMULAR TOQUE NA TELA (Para testes)
// ============================================================================
void touch_simular_toque(int x, int y) {
    toque_x = x;
    toque_y = y;
    toque_ativo = 1;
}

// ============================================================================
// LIBERAR TOQUE NA TELA
// ============================================================================
void touch_liberar_toque(void) {
    toque_ativo = 0;
    toque_x = 0;
    toque_y = 0;
}

// ============================================================================
// VERIFICAR SE TOQUE ESTÁ ATIVO
// ============================================================================
int touch_esta_ativo(void) {
    return toque_ativo;
}
