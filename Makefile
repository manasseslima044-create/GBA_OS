# =========================================================================
# Makefile para GBA_OS
#
#   make                 -> compila o OS bare-metal (gba_os.elf + gba_os.bin)
#   make test            -> compila o núcleo do emulador no PC e roda os testes
#   make DRIVERS_TCL=1   -> inclui drivers de hardware NÃO VERIFICADOS
#                           (tela, áudio, cartão SD). Veja INSTALLATION.md.
#   make clean
#
# Endereços de link configuráveis (veja linker.ld):
#   make ROM_BASE=0x... RAM_BASE=0x... RAM_SIZE=0x... STACK_SIZE=0x...
# =========================================================================

CROSS   ?= arm-none-eabi-
CC      := $(CROSS)gcc
OBJCOPY := $(CROSS)objcopy
AS      := $(CROSS)gcc
SIZE    := $(CROSS)size

# ---- Configuração de memória do binário (ver linker.ld) -----------------
ROM_BASE   ?= 0x08000000
RAM_BASE   ?= 0x03000000
RAM_SIZE   ?= 0x04000000
STACK_SIZE ?= 0x10000

# ---- Drivers de hardware opcionais (desligados por padrão) --------------
DRIVERS_TCL ?= 0

# O alvo documentado é o Cortex-A53 do MT6739 (AArch32, sem FPU).
ARCH_FLAGS := -mcpu=cortex-a53 -marm -mfloat-abi=soft

CFLAGS := -Wall -Wextra -std=c11 -O2 \
          -ffreestanding -fno-builtin -fno-stack-protector \
          -fno-tree-loop-distribute-patterns \
          -ffunction-sections -fdata-sections \
          -MMD -MP \
          $(ARCH_FLAGS)

ifeq ($(DRIVERS_TCL),1)
CFLAGS += -DGBA_OS_DRIVERS_TCL
endif

LDFLAGS := $(ARCH_FLAGS) -nostdlib -nostartfiles -T linker.ld \
           -Wl,--gc-sections -Wl,-Map,gba_os.map \
           -Wl,--defsym=ROM_BASE=$(ROM_BASE) \
           -Wl,--defsym=RAM_BASE=$(RAM_BASE) \
           -Wl,--defsym=RAM_SIZE=$(RAM_SIZE) \
           -Wl,--defsym=STACK_SIZE=$(STACK_SIZE)
LIBS := -lgcc

# ---- Fontes --------------------------------------------------------------
# Núcleo do emulador: não toca hardware, é o que os testes do host compilam.
CORE_SRCS := cpu_arm.c cpu_thumb.c cpu_memoria.c \
             gba_irq.c gba_dma.c gba_bios.c gba_timers.c \
             gba_sintetizador.c gba_psg.c gba_controles.c touch.c \
             ppu.c ppu_sprites.c

# Camada de plataforma (TCL L5): acessa registradores de hardware.
PLAT_SRCS := main.c controles.c som.c power.c tcl_l5_stub.c \
             sdcard.c armazenamento.c tela.c runtime.c

ASM_SRCS  := start.S

BUILD := build/arm
OBJS  := $(addprefix $(BUILD)/,$(CORE_SRCS:.c=.o) $(PLAT_SRCS:.c=.o) $(ASM_SRCS:.S=.o))
DEPS  := $(OBJS:.o=.d)

TARGET := gba_os.elf
BIN    := gba_os.bin

all: $(TARGET) $(BIN)
	@$(SIZE) $(TARGET)

$(TARGET): $(OBJS) linker.ld
	$(CC) $(LDFLAGS) -o $@ $(OBJS) $(LIBS)

$(BIN): $(TARGET)
	$(OBJCOPY) -O binary $< $@

$(BUILD)/%.o: %.c | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/%.o: %.S | $(BUILD)
	$(AS) $(ARCH_FLAGS) -MMD -MP -x assembler-with-cpp -c $< -o $@

$(BUILD):
	mkdir -p $@

# ---- Testes no host ------------------------------------------------------
include tests/tests.mk

clean:
	rm -rf build $(TARGET) $(BIN) gba_os.map

-include $(DEPS)

.PHONY: all clean test
