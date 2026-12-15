#ifndef CPU_MEMORIA_H
#define CPU_MEMORIA_H

#include <stdint.h>

/* =========================================================================
   Mapa de memória do GBA (emulado em software)

     0x00000000  BIOS          16 KB  (somente leitura)
     0x02000000  EWRAM        256 KB  (espelhada a cada 256 KB)
     0x03000000  IWRAM         32 KB  (espelhada a cada 32 KB)
     0x04000000  Registradores de I/O
     0x05000000  Paleta         1 KB  (espelhada)
     0x06000000  VRAM          96 KB  (espelhada a cada 128 KB)
     0x07000000  OAM            1 KB  (espelhada)
     0x08000000  ROM do jogo   até 32 MB (espelhada em 0x0A.. e 0x0C..)
     0x0E000000  SRAM          32 KB  (espelhada)
   ========================================================================= */

#define GBA_ROM_MAX   0x2000000u   /* 32 MB */
#define GBA_SRAM_TAM  0x8000u      /* 32 KB */

/* Memórias compartilhadas com a PPU, o carregador de ROM e o gerenciador de saves */
extern unsigned char vram_do_gba[0x18000];
extern unsigned char rom_do_jogo[GBA_ROM_MAX];
extern unsigned char sram_do_gba[GBA_SRAM_TAM];
extern uint8_t gba_paleta[0x400];
extern uint8_t gba_oam[0x400];

/* Zera toda a memória emulada e reinstala o stub de BIOS */
void gba_memoria_reset(void);

/* Copia uma ROM para a memória do jogo (o restante é zerado). Retorna 0 se não couber. */
int gba_rom_carregar(const uint8_t* dados, uint32_t tamanho);

/* Acesso direto ao "espelho" cru dos registradores de I/O (offset 0x000-0x3FE) */
uint16_t gba_io_ler_cru16(uint32_t offset);
void gba_io_escrever_cru16(uint32_t offset, uint16_t valor);

/* Leitura em 8, 16 e 32 bits (endereços desalinhados são alinhados para baixo;
   a rotação de dados desalinhados é responsabilidade da CPU) */
uint8_t gba_memoria_ler8(uint32_t endereco);
uint16_t gba_memoria_ler16(uint32_t endereco);
uint32_t gba_memoria_ler32(uint32_t endereco);

/* Escrita em 8, 16 e 32 bits */
void gba_memoria_escrever8(uint32_t endereco, uint8_t valor);
void gba_memoria_escrever16(uint32_t endereco, uint16_t valor);
void gba_memoria_escrever32(uint32_t endereco, uint32_t valor);

#endif
