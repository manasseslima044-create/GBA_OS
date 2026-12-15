# =========================================================================
# Testes do núcleo do emulador (rodam no PC, sem hardware)
#
#   make test          roda todos os grupos de testes abaixo
#   make test-cpu      programa de teste ARM/Thumb x resultado de referência (golden)
#   make test-periph   memória, I/O, DMA, timers, som (FIFO), toque, PPU
#   make test-ppu-fx   PPU: janelas, blending, mosaico, objetos semitransparentes
#   make test-psg      som: canais PSG 1-4 e mixagem
#   make test-bios     BIOS: SWIs de matemática, descompressão e transformações afins
#   make test-system   SWI do BIOS, IRQ, HALT, SoftReset (programa em assembly)
#   make test-qemu     (opcional) confere o golden contra o QEMU de verdade
#   make golden        (opcional) regenera tests/golden/cpu_diff.txt.gz.b64 a partir do QEMU
#
# Requisitos: gcc do host e as ferramentas arm-none-eabi (as, ld, objcopy).
# SANITIZE=0 desliga AddressSanitizer/UBSan caso o gcc do host não os tenha.
# =========================================================================

HOSTCC   ?= gcc
SANITIZE ?= 1
QEMU     ?= qemu-system-arm

HOST_BUILD  := build/host
HOST_CFLAGS := -std=c11 -O1 -g -Wall -Wextra -DGBA_OS_HOST -I. -Itests
ifeq ($(SANITIZE),1)
HOST_CFLAGS += -fsanitize=address,undefined -fno-sanitize-recover=undefined
endif

TEST_AS  := $(CROSS)as
TEST_LD  := $(CROSS)ld
TEST_OBJ := $(CROSS)objcopy
# ARM7TDMI = ARMv4T, a CPU do GBA
TEST_ASFLAGS := -mcpu=arm7tdmi

HOST_CORE := $(CORE_SRCS) tests/host_stubs.c
# Referência gerada pelo QEMU: gzip em base64 (arquivo de texto, para caber em qualquer fluxo git)
GOLDEN    := tests/golden/cpu_diff.txt.gz.b64

# ---- Executáveis do host ---------------------------------------------------
$(HOST_BUILD):
	mkdir -p $@

# Recompila tudo se qualquer fonte/cabeçalho do núcleo mudar (poucos arquivos, é rápido)
$(HOST_BUILD)/%: tests/%.c $(HOST_CORE) $(wildcard *.h) $(wildcard tests/*.h) | $(HOST_BUILD)
	$(HOSTCC) $(HOST_CFLAGS) $(HOST_CORE) $< -o $@ -lm

# ---- Programas de teste em assembly (ARMv4T) --------------------------------
# Para o emulador: resultados em EWRAM (0x02000000), código em 0x08000000 (ROM).
$(HOST_BUILD)/cpu_diff.bin: tests/asm/cpu_diff.S | $(HOST_BUILD)
	$(TEST_AS) $(TEST_ASFLAGS) --defsym RES_BASE=0x02000000 -o $(HOST_BUILD)/cpu_diff.o $<
	$(TEST_LD) -Ttext=0x08000000 -o $(HOST_BUILD)/cpu_diff.elf $(HOST_BUILD)/cpu_diff.o
	$(TEST_OBJ) -O binary $(HOST_BUILD)/cpu_diff.elf $@

$(HOST_BUILD)/system.bin: tests/asm/system.S | $(HOST_BUILD)
	$(TEST_AS) $(TEST_ASFLAGS) -o $(HOST_BUILD)/system.o $<
	$(TEST_LD) -Ttext=0x08000000 -o $(HOST_BUILD)/system.elf $(HOST_BUILD)/system.o
	$(TEST_OBJ) -O binary $(HOST_BUILD)/system.elf $@

# Para o QEMU (virt, Cortex-A15): resultados em 0x40100000, saída pela UART.
$(HOST_BUILD)/cpu_diff_qemu.elf: tests/asm/cpu_diff.S | $(HOST_BUILD)
	$(TEST_AS) $(TEST_ASFLAGS) --defsym RES_BASE=0x40100000 --defsym QEMU=1 \
	    -o $(HOST_BUILD)/cpu_diff_qemu.o $<
	$(TEST_LD) -Ttext=0x40000000 -o $@ $(HOST_BUILD)/cpu_diff_qemu.o

# ---- Alvos ---------------------------------------------------------------
test: test-cpu test-periph test-ppu-fx test-psg test-bios test-system
	@echo "== todos os testes passaram =="

test-cpu: $(HOST_BUILD)/cpu_diff_runner $(HOST_BUILD)/cpu_diff.bin $(GOLDEN)
	$(HOST_BUILD)/cpu_diff_runner $(HOST_BUILD)/cpu_diff.bin > $(HOST_BUILD)/cpu_diff_emu.txt
	base64 -d $(GOLDEN) | gzip -dc > $(HOST_BUILD)/cpu_diff_golden.txt
	@if cmp -s $(HOST_BUILD)/cpu_diff_emu.txt $(HOST_BUILD)/cpu_diff_golden.txt; then \
	    echo "test-cpu: $$(wc -l < $(HOST_BUILD)/cpu_diff_emu.txt) resultados idênticos ao golden"; \
	else \
	    echo "test-cpu: FALHOU - diferenças (emulador '<', golden '>'):"; \
	    diff $(HOST_BUILD)/cpu_diff_emu.txt $(HOST_BUILD)/cpu_diff_golden.txt | head -20; \
	    exit 1; \
	fi

test-periph: $(HOST_BUILD)/test_periph
	$(HOST_BUILD)/test_periph

test-ppu-fx: $(HOST_BUILD)/test_ppu_fx
	$(HOST_BUILD)/test_ppu_fx

test-psg: $(HOST_BUILD)/test_psg
	$(HOST_BUILD)/test_psg

test-bios: $(HOST_BUILD)/test_bios
	$(HOST_BUILD)/test_bios

test-system: $(HOST_BUILD)/test_system $(HOST_BUILD)/system.bin
	$(HOST_BUILD)/test_system $(HOST_BUILD)/system.bin

# Gera a saída de referência executando o MESMO programa no QEMU (CPU ARM de verdade).
# A flag -cpu cortex-a15 é a mais próxima que o QEMU oferece; o programa só usa
# instruções ARMv4T com comportamento idêntico nas duas CPUs.
test-qemu: $(HOST_BUILD)/cpu_diff_qemu.elf $(GOLDEN)
	@command -v $(QEMU) >/dev/null || { echo "$(QEMU) não encontrado"; exit 1; }
	timeout 120 $(QEMU) -M virt -cpu cortex-a15 -nographic -semihosting \
	    -kernel $< -serial stdio -monitor none > $(HOST_BUILD)/cpu_diff_qemu.txt 2>/dev/null || true
	base64 -d $(GOLDEN) | gzip -dc > $(HOST_BUILD)/cpu_diff_golden.txt
	@cmp $(HOST_BUILD)/cpu_diff_qemu.txt $(HOST_BUILD)/cpu_diff_golden.txt \
	    && echo "test-qemu: o golden confere com o QEMU"

golden: $(HOST_BUILD)/cpu_diff_qemu.elf
	@command -v $(QEMU) >/dev/null || { echo "$(QEMU) não encontrado"; exit 1; }
	mkdir -p tests/golden
	timeout 120 $(QEMU) -M virt -cpu cortex-a15 -nographic -semihosting \
	    -kernel $< -serial stdio -monitor none > $(HOST_BUILD)/cpu_diff_qemu.txt 2>/dev/null || true
	@test -s $(HOST_BUILD)/cpu_diff_qemu.txt || { echo "o QEMU não produziu saída"; exit 1; }
	gzip -9 -n -c $(HOST_BUILD)/cpu_diff_qemu.txt | base64 -w 76 > $(GOLDEN)
	@echo "golden regenerado: $$(wc -l < $(HOST_BUILD)/cpu_diff_qemu.txt) resultados"

.PHONY: test test-cpu test-periph test-ppu-fx test-psg test-bios test-system test-qemu golden
