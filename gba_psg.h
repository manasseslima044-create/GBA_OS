/* =========================================================================
   GBA_OS - Sistema Operacional em Metal Puro para TCL L5 (5033TP)
   Módulo: gba_psg.h (canais PSG do GBA: quadrado 1 e 2, onda e ruído)

   Os registradores continuam guardados em io_regs (cpu_memoria.c); este módulo
   mantém só o estado interno dos canais (contadores, fase, envelope, sweep, LFSR)
   e a RAM de onda. Offsets são relativos a 0x04000000.

     0x60 SOUND1CNT_L  sweep            0x62 SOUND1CNT_H  duty/comprimento/envelope
     0x64 SOUND1CNT_X  frequência       0x68 SOUND2CNT_L  duty/comprimento/envelope
     0x6C SOUND2CNT_H  frequência       0x70 SOUND3CNT_L  banco/dimensão/ligado
     0x72 SOUND3CNT_H  comprimento/vol  0x74 SOUND3CNT_X  frequência
     0x78 SOUND4CNT_L  compr./envelope  0x7C SOUND4CNT_H  ruído
     0x80 SOUNDCNT_L   volume mestre e roteamento L/R dos 4 canais
     0x82 SOUNDCNT_H   (bits 0-1: volume do PSG)   0x84 SOUNDCNT_X (bit 7 liga tudo)
     0x90-0x9F         RAM de onda (2 bancos de 16 bytes)

   Modelo de tempo: o sintetizador chama gba_psg_avancar() em blocos de 512 ciclos
   (32768 Hz) e pede uma amostra por bloco. Cada canal vale de -15 a +15 e a soma
   dos quatro é escalada pelo volume mestre e pelo volume do PSG.
   ========================================================================= */

#ifndef GBA_PSG_H
#define GBA_PSG_H

#include <stdint.h>

#define PSG_REG_INICIO 0x60u
#define PSG_REG_FIM    0x7Eu     /* último offset par dos registradores dos canais */
#define PSG_WAVE_INICIO 0x90u
#define PSG_WAVE_FIM    0x9Fu

/* Zera o estado de todos os canais e a RAM de onda */
void gba_psg_init(void);

/* O PSG está ligado (bit 7 de SOUNDCNT_X)? Com ele desligado os registradores 0x60-0x81
   não aceitam escrita. */
int gba_psg_ligado(void);

/* SOUNDCNT_X bit 7: liga/desliga. Ao desligar, para os canais (o chamador zera os registradores). */
void gba_psg_mestre(int ligado);

/* Máscaras de bits gravados / legíveis de cada registrador (0 = offset sem registrador) */
uint16_t gba_psg_mascara_escrita(uint32_t off);
uint16_t gba_psg_mascara_leitura(uint32_t off);

/* Chamado depois que o valor cru foi guardado em io_regs. `valor` é o registrador inteiro
   (inclusive o bit 15 de disparo, que não fica guardado) e `bytes` diz quais bytes a
   escrita atingiu (bit 0 = byte baixo, bit 1 = byte alto; 3 numa escrita de 16 bits).
   Só uma escrita no byte baixo recarrega o contador de comprimento. */
void gba_psg_registrador_escrito(uint32_t off, uint16_t valor, unsigned bytes);

/* Bits 0-3 de SOUNDCNT_X: quais canais estão tocando */
uint8_t gba_psg_status(void);

/* RAM de onda: a CPU acessa o banco que NÃO está tocando (bit 6 de SOUND3CNT_L inverte) */
uint16_t gba_psg_wave_ler16(uint32_t off);
void gba_psg_wave_escrever16(uint32_t off, uint16_t valor);
void gba_psg_wave_escrever8(uint32_t off, uint8_t valor);

/* Avança o PSG `ciclos` ciclos de CPU (16,78 MHz). Use blocos de até alguns milhares de ciclos. */
void gba_psg_avancar(uint32_t ciclos);

/* Soma a saída atual do PSG (já com volume mestre, roteamento e volume do PSG) em *esq / *dir.
   Escala: um canal a 100% no volume máximo chega a +-7680; os quatro, a +-30720. */
void gba_psg_misturar(int32_t* esq, int32_t* dir);

#endif /* GBA_PSG_H */
