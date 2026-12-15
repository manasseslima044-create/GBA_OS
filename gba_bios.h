#ifndef GBA_BIOS_H
#define GBA_BIOS_H

#include <stdint.h>

/* =========================================================================
   BIOS do GBA em modo HLE (High Level Emulation)

   O BIOS original da Nintendo é protegido por copyright e não acompanha o
   projeto. Em vez dele:
     - o vetor de IRQ (0x18) recebe um pequeno tratador escrito do zero que
       salva registradores, chama o handler do jogo em [0x03007FFC] e retorna;
     - as chamadas SWI mais usadas são emuladas diretamente em C.

   SWIs implementados: 0x00 SoftReset, 0x01 RegisterRamReset (RAM/VRAM/paleta/OAM),
   0x02 Halt, 0x03 Stop (como Halt), 0x04 IntrWait, 0x05 VBlankIntrWait,
   0x06 Div, 0x07 DivArm, 0x08 Sqrt, 0x09 ArcTan, 0x0A ArcTan2, 0x0B CpuSet, 0x0C CpuFastSet,
   0x0D GetBiosChecksum, 0x0E BgAffineSet, 0x0F ObjAffineSet, 0x10 BitUnPack,
   0x11/0x12 LZ77UnComp (WRAM/VRAM), 0x13 HuffUnComp, 0x14/0x15 RLUnComp (WRAM/VRAM),
   0x16/0x17 Diff8bitUnFilter (WRAM/VRAM), 0x18 Diff16bitUnFilter, 0x19 SoundBiasChange.
   ArcTan, ArcTan2, BgAffineSet e ObjAffineSet usam tabela/polinômio próprios: o resultado é
   uma boa aproximação, mas não é bit a bit idêntico ao da BIOS real.
   NÃO implementados (ignorados): MidiKey2Freq (0x1F), o driver de som da BIOS
   (0x1A-0x1E, 0x20-0x2A), MultiBoot (0x25) e SoundBiasChange sem a rampa gradual.
   ========================================================================= */

/* Escreve vetores de exceção e o tratador de IRQ nos 16 KB de BIOS */
void gba_bios_instalar(uint8_t* bios);

/* Executa o SWI `numero`. Retorno:
     1 = a CPU segue para a próxima instrução
     0 = o SWI deve ser reexecutado (IntrWait ainda esperando a interrupção)
     2 = o PC já foi alterado pelo próprio SWI (SoftReset) */
int gba_bios_swi(uint8_t numero);

#endif
