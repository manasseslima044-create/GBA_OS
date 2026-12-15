# Changelog

Registro das mudanças em relação ao `GBA_OS-main.zip` original. Este arquivo substitui o antigo `CORRECOES.md`.

## Em desenvolvimento (após a v1.4.0)

### Adicionado
- **Vídeo**: janelas (WIN0, WIN1 e janela de objetos), alpha blending, clarear/escurecer, mosaico de fundos e de sprites, e sprites semitransparentes (`ppu.c`, `ppu_sprites.c`).
- **Som**: canais PSG 1-4 (dois quadrados com sweep e envelope, onda com 2 bancos de wave RAM, ruído com LFSR) e sequenciador de quadros de 512 Hz, no novo `gba_psg.c`. O sintetizador agora gera uma amostra estéreo a cada 512 ciclos (32768 Hz), misturando o Direct Sound e o PSG.
- **BIOS (HLE)**: ArcTan, ArcTan2, GetBiosChecksum, BgAffineSet, ObjAffineSet, BitUnPack, HuffUnComp, Diff8bitUnFilter (WRAM/VRAM), Diff16bitUnFilter e SoundBiasChange.
- **Testes**: `test-ppu-fx`, `test-psg` e `test-bios`, mais `tests/teste.h` com as macros em comum. Agora `make test` roda seis grupos.
- `CHANGELOG.md` (este arquivo).

### Alterado
- O estouro de um timer só consome o FIFO e pede DMA; quem gera o áudio é `gba_sintetizador_atualizar()`, chamada por `main.c` a cada passo da CPU.
- `teste_som` em `tests/test_periph.c` foi adaptado ao modelo de saída em taxa fixa (196 verificações).
- O build dos testes do host liga a `libm`.

### Removido
- `CORRECOES.md` (conteúdo incorporado abaixo).

### Limitações conhecidas (não verificadas)
- ArcTan, ArcTan2, BgAffineSet e ObjAffineSet usam tabela/polinômio próprios: ficam a até ~1 unidade do valor exato, mas não são bit a bit iguais aos da BIOS real.
- Não implementados: driver de som da BIOS (0x1A-0x1E, 0x20-0x2A), MidiKey2Freq (0x1F), MultiBoot (0x25). SoundBiasChange muda o nível direto, sem a rampa gradual.
- PSG sem filtro de banda: notas agudas geram aliasing. Os bits de taxa do SOUNDBIAS são ignorados.
- Nada disto foi rodado em um TCL L5 de verdade. Todos os endereços de hardware do MT6739 continuam sendo placeholders.

## Correções anteriores (pacote `corrigido_v2`)

### O que estava quebrado
- **Build**: o ELF perdia as áreas de RAM do emulador (EWRAM/IWRAM) por causa de um conflito com o BIOS emulado; `linker.ld`, `start.S` e `runtime.c` foram refeitos (cópia de `.data`, zeragem de `.bss`, pilha, `memcpy`/`memset`).
- **CPU**: `cpu_arm.c` e `cpu_thumb.c` eram esqueletos. Agora há um interpretador ARM7TDMI completo (ARM + Thumb, registradores com banco, IRQ, HALT).
- **Periféricos** que o README dava como prontos mas eram stubs: memória/espelhos/I-O, IRQ, DMA 0-3, timers com prescaler e cascata, FIFO de som Direct Sound, BIOS (Div, Sqrt, CpuSet, LZ77, RLE, IntrWait, SoftReset...), PPU (texto, afim, bitmap, sprites).
- **Bugs**: estouro de buffer em `armazenamento.c` (`BLOCOS_SAVE` 256 → 64), esperas sem timeout no eMMC, typedef duplicado em `touch.c`, funções declaradas e nunca definidas, leitura dos botões duas vezes por quadro.
- **Segurança**: o build padrão não toca mais em nenhum endereço de hardware inventado (teclado, desligar, tela, áudio, SD). Tudo isso só entra com `make DRIVERS_TCL=1`.

### Testes (`make test`)
- `test-cpu`: ~750 linhas de assembly ARM/Thumb, 30.649 resultados idênticos aos do QEMU (referência em `tests/golden/`).
- `test-periph` e `test-system`: periféricos e SWI/IRQ/HALT/SoftReset/Thumb.
- O CI (`.github/workflows/compilar.yml`) compila as duas variantes, roda os testes e confere com o QEMU.

### O que continua NÃO verificado
- `gba_os.bin` é um binário cru, não uma imagem de boot do Android.
- `power.c`: a etapa "salvar estado" ainda é só uma espera.
- Temporização aproximada (ARM 4 ciclos, Thumb 2) e sem trava em 60 Hz.
- O `LICENSE` é proprietário (uso pessoal) e continua exatamente como estava; este pacote não mexe no texto da licença. Vale o dono conferir se modificações como estas são aceitáveis.
