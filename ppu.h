#ifndef PPU_H
#define PPU_H

#include <stdint.h>

/* Registradores de controle gráfico nativos do hardware GBA */
#define REG_DISPCNT            0x04000000 /* Controle do Display (modo de vídeo, camadas ativas) */
#define REG_DISPSTAT           0x04000004 /* Status do Display (V-Blank / H-Blank / V-Count + IRQs) */
#define REG_VCOUNT             0x04000006 /* Linha de varredura vertical atual (0-227) */

#define GBA_LARGURA_TELA       240
#define GBA_ALTURA_TELA        160

/* Inicializa a PPU e limpa o estado dos registradores de vídeo */
void ppu_init(void);

/* Início de uma linha de varredura (0-227): atualiza VCOUNT / flags / IRQs / DMA de
   V-Blank e, nas linhas visíveis (0-159), renderiza a linha em `buffer_tela_tcl`
   (RGB888, 240 pixels por linha, buffer completo de 240x160x3 bytes). */
void ppu_renderizar_linha(int linha_atual, uint8_t* buffer_tela_tcl);

/* Início do H-Blank da linha atual: sinaliza flag/IRQ e dispara DMA de H-Blank */
void ppu_hblank(int linha_atual);

/* Funções de ponte chamadas por cpu_memoria.c */
uint16_t ppu_ler_registador(uint32_t endereco);
void ppu_escrever_registador(uint32_t endereco, uint16_t valor);

#endif /* PPU_H */
