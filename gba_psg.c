/* =========================================================================
   GBA_OS - gba_psg.c (canais PSG: quadrado 1 com sweep, quadrado 2, onda e ruído)

   Segue o comportamento documentado do Game Boy/GBA (GBATEK):
     - sequenciador de quadros a 512 Hz: comprimento (256 Hz), sweep (128 Hz), envelope (64 Hz)
     - quadrado: passo de duty a cada 16*(2048-f) ciclos; ondas 12,5% / 25% / 50% / 75%
     - onda: amostra de 4 bits a cada 8*(2048-f) ciclos; 32 ou 64 amostras; volume 100/50/25/75%
     - ruído: LFSR de 15 ou 7 bits; período 32*r*2^(s+1) ciclos (r = 0 vale 0,5)
   Limitações: a saída de cada canal é amostrada uma vez a cada 512 ciclos, sem filtro
   passa-baixa (pode haver aliasing em frequências agudas); as peculiaridades do "zombie
   mode" do envelope e do overflow de sweep em modo de decremento não são emuladas.
   ========================================================================= */

#include "gba_psg.h"
#include "cpu_memoria.h"
#include <stdint.h>

#define CICLOS_SEQUENCIADOR 32768u   /* 16.777.216 Hz / 512 Hz */

/* Offsets dos registradores */
#define R_NR10 0x60u
#define R_NR11 0x62u
#define R_NR13 0x64u
#define R_NR21 0x68u
#define R_NR23 0x6Cu
#define R_NR30 0x70u
#define R_NR31 0x72u
#define R_NR33 0x74u
#define R_NR41 0x78u
#define R_NR43 0x7Cu
#define R_SOUNDCNT_L 0x80u
#define R_SOUNDCNT_H 0x82u
#define R_SOUNDCNT_X 0x84u

/* Padrões de duty: o bit i vale 1 se o passo i da onda está em nível alto.
   12,5%: passo 7 | 25%: passos 0 e 7 | 50%: passos 0, 5, 6 e 7 | 75%: passos 1 a 6 */
static const uint8_t duty_padrao[4] = { 0x80, 0x81, 0xE1, 0x7E };

typedef struct {
    uint8_t  ativo;
    uint16_t comprimento;     /* contador de comprimento restante */
    uint16_t freq;            /* 11 bits, valor "X" do registrador */
    uint32_t fase;            /* ciclos acumulados dentro do passo atual */
    uint8_t  passo;           /* quadrado: 0-7; onda: 0-63 */
    uint8_t  volume;          /* envelope atual (0-15) */
    uint8_t  env_contador;
    /* sweep (só canal 1) */
    uint16_t sombra;
    uint8_t  sweep_ativo;
    uint8_t  sweep_contador;
    /* ruído */
    uint16_t lfsr;
} Canal_t;

static Canal_t canal[4];
static uint8_t wave_ram[2][16];
static uint8_t sequenciador_passo;
static uint32_t sequenciador_ciclos;
static uint8_t mestre;

static uint16_t reg(uint32_t off) { return gba_io_ler_cru16(off); }

void gba_psg_init(void) {
    for (int i = 0; i < 4; i++) {
        Canal_t* c = &canal[i];
        c->ativo = 0; c->comprimento = 0; c->freq = 0; c->fase = 0; c->passo = 0;
        c->volume = 0; c->env_contador = 0; c->sombra = 0; c->sweep_ativo = 0;
        c->sweep_contador = 0; c->lfsr = 0x7FFF;
    }
    for (int b = 0; b < 2; b++)
        for (int i = 0; i < 16; i++) wave_ram[b][i] = 0;
    sequenciador_passo = 0;
    sequenciador_ciclos = 0;
    mestre = 0;
}

int gba_psg_ligado(void) { return mestre; }

void gba_psg_mestre(int ligado) {
    ligado = ligado ? 1 : 0;
    if (!ligado && mestre) {
        for (int i = 0; i < 4; i++) {
            canal[i].ativo = 0;
            canal[i].comprimento = 0;
            canal[i].sweep_ativo = 0;
        }
    }
    if (ligado && !mestre) {
        sequenciador_passo = 0;       /* o sequenciador recomeça ao ligar */
        sequenciador_ciclos = 0;
    }
    mestre = (uint8_t)ligado;
}

/* ------------------------------------------------------------------------ */
/* Máscaras                                                                  */
/* ------------------------------------------------------------------------ */

uint16_t gba_psg_mascara_escrita(uint32_t off) {
    switch (off) {
        case 0x60: return 0x007F;
        case 0x62: return 0xFFFF;
        case 0x64: return 0x47FF;     /* o bit 15 (disparo) não fica guardado */
        case 0x68: return 0xFFFF;
        case 0x6C: return 0x47FF;
        case 0x70: return 0x00E0;
        case 0x72: return 0xE0FF;
        case 0x74: return 0x47FF;
        case 0x78: return 0xFF3F;
        case 0x7C: return 0x40FF;
        case 0x80: return 0xFF77;
        default:   return 0;
    }
}

uint16_t gba_psg_mascara_leitura(uint32_t off) {
    switch (off) {
        case 0x60: return 0x007F;
        case 0x62: return 0xFFC0;     /* o comprimento é somente escrita */
        case 0x64: return 0x4000;     /* a frequência é somente escrita */
        case 0x68: return 0xFFC0;
        case 0x6C: return 0x4000;
        case 0x70: return 0x00E0;
        case 0x72: return 0xE000;
        case 0x74: return 0x4000;
        case 0x78: return 0xFF00;
        case 0x7C: return 0x40FF;
        case 0x80: return 0xFF77;
        default:   return 0;
    }
}

/* ------------------------------------------------------------------------ */
/* Disparo dos canais                                                        */
/* ------------------------------------------------------------------------ */

static int dac_desligado(uint16_t envelope_reg) {
    return (envelope_reg >> 11) == 0;       /* volume inicial 0 com direção "diminuir" */
}

static uint32_t sweep_nova_freq(const Canal_t* c, uint16_t nr10) {
    uint32_t delta = (uint32_t)c->sombra >> (nr10 & 7);
    return (nr10 & 8) ? (uint32_t)c->sombra - delta : (uint32_t)c->sombra + delta;
}

static void disparar_quadrado(int n) {
    Canal_t* c = &canal[n];
    uint16_t env = reg(n == 0 ? R_NR11 : R_NR21);

    c->ativo = 1;
    if (c->comprimento == 0) c->comprimento = 64;
    c->fase = 0;
    c->passo = 0;
    c->volume = (uint8_t)(env >> 12);
    c->env_contador = (uint8_t)((env >> 8) & 7);

    if (n == 0) {
        uint16_t nr10 = reg(R_NR10);
        uint8_t periodo = (uint8_t)((nr10 >> 4) & 7);
        c->sombra = c->freq;
        c->sweep_contador = periodo ? periodo : 8;
        c->sweep_ativo = (periodo != 0 || (nr10 & 7) != 0);
        if ((nr10 & 7) != 0 && sweep_nova_freq(c, nr10) > 2047) c->ativo = 0;   /* teste imediato de overflow */
    }
    if (dac_desligado(env)) c->ativo = 0;
}

static void disparar_onda(void) {
    Canal_t* c = &canal[2];
    c->ativo = 1;
    if (c->comprimento == 0) c->comprimento = 256;
    c->fase = 0;
    c->passo = 0;
    if (!(reg(R_NR30) & 0x80)) c->ativo = 0;             /* DAC do canal 3 desligado */
}

static void disparar_ruido(void) {
    Canal_t* c = &canal[3];
    uint16_t env = reg(R_NR41);
    c->ativo = 1;
    if (c->comprimento == 0) c->comprimento = 64;
    c->fase = 0;
    c->lfsr = 0x7FFF;
    c->volume = (uint8_t)(env >> 12);
    c->env_contador = (uint8_t)((env >> 8) & 7);
    if (dac_desligado(env)) c->ativo = 0;
}

void gba_psg_registrador_escrito(uint32_t off, uint16_t v, unsigned bytes) {
    switch (off) {
        case R_NR11:
            if (bytes & 1) canal[0].comprimento = (uint16_t)(64 - (v & 0x3F));
            if ((bytes & 2) && dac_desligado(v)) canal[0].ativo = 0;
            break;
        case R_NR13:
            canal[0].freq = v & 0x7FF;
            if ((bytes & 2) && (v & 0x8000)) disparar_quadrado(0);
            break;
        case R_NR21:
            if (bytes & 1) canal[1].comprimento = (uint16_t)(64 - (v & 0x3F));
            if ((bytes & 2) && dac_desligado(v)) canal[1].ativo = 0;
            break;
        case R_NR23:
            canal[1].freq = v & 0x7FF;
            if ((bytes & 2) && (v & 0x8000)) disparar_quadrado(1);
            break;
        case R_NR30:
            if (!(v & 0x80)) canal[2].ativo = 0;
            break;
        case R_NR31:
            if (bytes & 1) canal[2].comprimento = (uint16_t)(256 - (v & 0xFF));
            break;
        case R_NR33:
            canal[2].freq = v & 0x7FF;
            if ((bytes & 2) && (v & 0x8000)) disparar_onda();
            break;
        case R_NR41:
            if (bytes & 1) canal[3].comprimento = (uint16_t)(64 - (v & 0x3F));
            if ((bytes & 2) && dac_desligado(v)) canal[3].ativo = 0;
            break;
        case R_NR43:
            if ((bytes & 2) && (v & 0x8000)) disparar_ruido();
            break;
        default:
            break;
    }
}

uint8_t gba_psg_status(void) {
    return (uint8_t)((canal[0].ativo ? 1 : 0) | (canal[1].ativo ? 2 : 0) |
                     (canal[2].ativo ? 4 : 0) | (canal[3].ativo ? 8 : 0));
}

/* ------------------------------------------------------------------------ */
/* RAM de onda                                                               */
/* ------------------------------------------------------------------------ */

/* Banco que a CPU enxerga: o oposto ao que está tocando (bit 6 de SOUND3CNT_L) */
static int banco_da_cpu(void) { return ((reg(R_NR30) >> 6) & 1) ^ 1; }

uint16_t gba_psg_wave_ler16(uint32_t off) {
    uint32_t i = (off - PSG_WAVE_INICIO) & 0xE;
    const uint8_t* b = wave_ram[banco_da_cpu()];
    return (uint16_t)(b[i] | (b[i + 1] << 8));
}

void gba_psg_wave_escrever16(uint32_t off, uint16_t valor) {
    uint32_t i = (off - PSG_WAVE_INICIO) & 0xE;
    uint8_t* b = wave_ram[banco_da_cpu()];
    b[i] = (uint8_t)(valor & 0xFF);
    b[i + 1] = (uint8_t)(valor >> 8);
}

void gba_psg_wave_escrever8(uint32_t off, uint8_t valor) {
    wave_ram[banco_da_cpu()][(off - PSG_WAVE_INICIO) & 0xF] = valor;
}

/* ------------------------------------------------------------------------ */
/* Sequenciador de quadros                                                   */
/* ------------------------------------------------------------------------ */

static void clock_comprimento(int n, uint16_t reg_controle) {
    Canal_t* c = &canal[n];
    if ((reg_controle & 0x4000) && c->comprimento > 0) {
        c->comprimento--;
        if (c->comprimento == 0) c->ativo = 0;
    }
}

static void clock_envelope(int n, uint16_t env) {
    Canal_t* c = &canal[n];
    uint8_t periodo = (uint8_t)((env >> 8) & 7);
    if (!c->ativo || periodo == 0) return;
    if (c->env_contador > 0) c->env_contador--;
    if (c->env_contador == 0) {
        c->env_contador = periodo;
        if ((env & 0x0800) && c->volume < 15) c->volume++;
        else if (!(env & 0x0800) && c->volume > 0) c->volume--;
    }
}

static void clock_sweep(void) {
    Canal_t* c = &canal[0];
    uint16_t nr10 = reg(R_NR10);
    if (!c->ativo || !c->sweep_ativo) return;
    if (c->sweep_contador > 0) c->sweep_contador--;
    if (c->sweep_contador != 0) return;

    uint8_t periodo = (uint8_t)((nr10 >> 4) & 7);
    c->sweep_contador = periodo ? periodo : 8;
    if (periodo == 0) return;

    uint32_t nova = sweep_nova_freq(c, nr10);
    if (nova > 2047) { c->ativo = 0; return; }
    if ((nr10 & 7) != 0) {
        c->sombra = (uint16_t)nova;
        c->freq = (uint16_t)nova;
        if (sweep_nova_freq(c, nr10) > 2047) c->ativo = 0;     /* segundo teste de overflow */
    }
}

static void passo_sequenciador(void) {
    uint8_t p = sequenciador_passo;
    if ((p & 1) == 0) {                         /* passos 0, 2, 4, 6: comprimento (256 Hz) */
        clock_comprimento(0, reg(R_NR13));
        clock_comprimento(1, reg(R_NR23));
        clock_comprimento(2, reg(R_NR33));
        clock_comprimento(3, reg(R_NR43));
    }
    if (p == 2 || p == 6) clock_sweep();         /* 128 Hz */
    if (p == 7) {                                /* 64 Hz */
        clock_envelope(0, reg(R_NR11));
        clock_envelope(1, reg(R_NR21));
        clock_envelope(3, reg(R_NR41));
    }
    sequenciador_passo = (uint8_t)((p + 1) & 7);
}

/* ------------------------------------------------------------------------ */
/* Avanço dos canais                                                         */
/* ------------------------------------------------------------------------ */

static uint32_t periodo_ruido(uint16_t nr43) {
    uint32_t r = nr43 & 7;
    uint32_t s = (nr43 >> 4) & 0xF;
    uint32_t base = r ? r * 32u : 16u;
    return base << (s + 1);
}

void gba_psg_avancar(uint32_t ciclos) {
    if (!mestre) return;

    /* quadrados 1 e 2 */
    for (int n = 0; n < 2; n++) {
        Canal_t* c = &canal[n];
        if (!c->ativo) continue;
        uint32_t periodo = (uint32_t)(2048 - c->freq) * 16u;
        c->fase += ciclos;
        uint32_t passos = c->fase / periodo;
        c->fase -= passos * periodo;
        c->passo = (uint8_t)((c->passo + passos) & 7);
    }

    /* onda */
    {
        Canal_t* c = &canal[2];
        if (c->ativo) {
            uint32_t periodo = (uint32_t)(2048 - c->freq) * 8u;
            c->fase += ciclos;
            uint32_t passos = c->fase / periodo;
            c->fase -= passos * periodo;
            c->passo = (uint8_t)((c->passo + passos) & 63);
        }
    }

    /* ruído */
    {
        Canal_t* c = &canal[3];
        if (c->ativo) {
            uint16_t nr43 = reg(R_NR43);
            uint32_t periodo = periodo_ruido(nr43);
            c->fase += ciclos;
            uint32_t passos = c->fase / periodo;
            c->fase -= passos * periodo;
            int curto = (nr43 >> 3) & 1;
            while (passos--) {
                uint16_t bit = (uint16_t)((c->lfsr ^ (c->lfsr >> 1)) & 1);
                c->lfsr = (uint16_t)((c->lfsr >> 1) | (bit << 14));
                if (curto) c->lfsr = (uint16_t)((c->lfsr & ~0x40u) | (bit << 6));
            }
        }
    }

    /* sequenciador de quadros (comprimento, sweep e envelope) */
    sequenciador_ciclos += ciclos;
    while (sequenciador_ciclos >= CICLOS_SEQUENCIADOR) {
        sequenciador_ciclos -= CICLOS_SEQUENCIADOR;
        passo_sequenciador();
    }
}

/* ------------------------------------------------------------------------ */
/* Mixagem                                                                   */
/* ------------------------------------------------------------------------ */

/* Saída atual do canal n, de -15 a +15 (0 se o canal não está tocando) */
static int saida_canal(int n) {
    const Canal_t* c = &canal[n];
    if (!c->ativo) return 0;

    switch (n) {
        case 0:
        case 1: {
            uint16_t env = reg(n == 0 ? R_NR11 : R_NR21);
            int duty = (env >> 6) & 3;
            int alto = (duty_padrao[duty] >> c->passo) & 1;
            return alto ? (int)c->volume : -(int)c->volume;
        }
        case 2: {
            uint16_t nr30 = reg(R_NR30);
            uint16_t nr32 = reg(R_NR31);
            uint32_t pos = c->passo;
            int banco;
            if (nr30 & 0x20) {                                     /* 64 amostras: toca os dois bancos em sequência */
                banco = (int)(((pos >> 5) ^ ((nr30 >> 6) & 1)) & 1);
            } else {                                               /* 32 amostras: só o banco escolhido */
                banco = (nr30 >> 6) & 1;
            }
            pos &= 31;                                             /* posição dentro do banco (16 bytes = 32 nibbles) */
            uint8_t byte = wave_ram[banco][pos >> 1];
            int nibble = (pos & 1) ? (byte & 0xF) : (byte >> 4);   /* o nibble alto toca primeiro */
            int centrado = nibble * 2 - 15;
            int mult;                                              /* em quartos de volume */
            if (nr32 & 0x8000) mult = 3;                           /* força 75% */
            else switch ((nr32 >> 13) & 3) {
                case 0: mult = 0; break;                           /* mudo */
                case 1: mult = 4; break;                           /* 100% */
                case 2: mult = 2; break;                           /* 50% */
                default: mult = 1; break;                          /* 25% */
            }
            return centrado * mult / 4;
        }
        default: {
            int alto = (~c->lfsr) & 1;
            return alto ? (int)c->volume : -(int)c->volume;
        }
    }
}

void gba_psg_misturar(int32_t* esq, int32_t* dir) {
    if (!mestre) return;

    uint16_t cnt_l = reg(R_SOUNDCNT_L);
    uint16_t cnt_h = reg(R_SOUNDCNT_H);

    int32_t soma_dir = 0, soma_esq = 0;
    for (int n = 0; n < 4; n++) {
        int s = saida_canal(n);
        if (s == 0) continue;
        if (cnt_l & (0x0100u << n)) soma_dir += s;
        if (cnt_l & (0x1000u << n)) soma_esq += s;
    }

    static const int32_t escala_psg[4] = { 16, 32, 64, 64 };     /* 25%, 50%, 100% (3 é proibido) */
    int32_t escala = escala_psg[cnt_h & 3];
    int32_t vol_dir = (cnt_l & 7) + 1;
    int32_t vol_esq = ((cnt_l >> 4) & 7) + 1;

    *dir += soma_dir * vol_dir * escala;
    *esq += soma_esq * vol_esq * escala;
}
