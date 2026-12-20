# GBA_OS - Game Boy Advance Emulator for TCL L5

<div align="center">

<img src="assets/gbaos-logo.ico" alt="GBA_OS logo" width="64" height="64">

![Status](https://img.shields.io/badge/status-Active%20Development-brightgreen.svg)
![Platform](https://img.shields.io/badge/platform-ARM%20Cortex--A53-orange.svg)

A bare-metal Game Boy Advance emulator operating system for TCL L5 (5033TP) smartphones

[Overview](#-overview) • [Features](#-features) • [Getting Started](#-getting-started) • [Releases](#-releases)

</div>

---

## 📱 Overview

**GBA_OS** is a custom operating system that emulates the Nintendo Game Boy Advance (GBA) on the TCL L5 (5033TP) smartphone. It runs in bare-metal mode without relying on the Android kernel, provi[...]

This is a GBA emulator operating system for the TCL L5 5033TP. **It has never been run on real hardware.** The emulator core (CPU, memory, DMA, timers, interrupts, BIOS calls, video) is verified on a PC by the automated tests described below; everything that touches the phone itself (screen, audio, buttons, SD/eMMC, power-off) uses addresses that are **not verified** for the MT6739 and is disabled in the default build.

---

## 🚀 Getting Started

### Prerequisites

```bash
# Install ARM cross-compiler toolchain
sudo apt-get install gcc-arm-none-eabi binutils-arm-none-eabi

# Verify installation
arm-none-eabi-gcc --version
```

### Installation

1. **Clone the repository:**
```bash
git clone https://github.com/oticadiotica-sys/GBA_OS.git
cd GBA_OS
```

2. **Compile the project:**
```bash
make clean
make                 # default build: emulator core only, touches no phone hardware
make DRIVERS_TCL=1   # also builds the UNVERIFIED screen / audio / keypad / SD / power-off drivers
```

3. **Output:**
```
gba_os.bin          # Raw bare-metal binary (NOT an Android boot image, see INSTALLATION.md)
gba_os.elf          # Executable with debug symbols
```

The link addresses are configurable (the defaults are GBA-style placeholders, **not** verified for the MT6739):

```bash
make ROM_BASE=0x... RAM_BASE=0x... RAM_SIZE=0x... STACK_SIZE=0x...
```

### Running the tests (on your PC, no phone needed)

```bash
make test            # CPU vs reference output, peripherals, video effects, PSG sound, BIOS calls, system
make test-qemu       # optional: re-checks the reference output against QEMU (needs qemu-system-arm)
make test SANITIZE=0 # if your host gcc has no AddressSanitizer/UBSan
```

- `test-cpu` runs a ~750-line ARM/Thumb program on the interpreter and compares ~30,000 results with a reference produced by a real ARM core (QEMU), stored in `tests/golden/`.
- `test-periph` has 196 checks for memory/mirrors, I/O, DMA, timers, sound FIFO and the PPU.
- `test-ppu-fx` has 101 checks for windows, alpha blending, brighten/darken, mosaic and semi-transparent / object-window sprites (expected pixels computed by hand).
- `test-psg` has ~32,000 checks for PSG channels 1-4 (duty, envelope, length, sweep, wave RAM banks, noise LFSR) and the mixer.
- `test-bios` has ~77,000 checks for ArcTan/ArcTan2 (swept against the C math library), BgAffineSet/ObjAffineSet, BitUnPack, HuffUnComp and the difference filters.
- `test-system` has 71 checks for BIOS calls, IRQ/HALT, SoftReset, banked registers, unaligned accesses and Thumb behaviour of the ARM7TDMI.

---

## 📋 Project Structure

Status legend: ✅ implemented and tested on the PC · ⚠️ implemented but NOT verified on the phone · 🟡 partial

| Module | Purpose | Status |
|--------|---------|--------|
| `cpu_arm.c` | ARM7TDMI ARM-state interpreter (all instruction classes, banked registers, IRQ entry) | ✅ matches QEMU on ~30,000 results |
| `cpu_thumb.c` | Thumb interpreter (all 19 formats) | ✅ matches QEMU |
| `cpu_memoria.c` | GBA memory map, mirrors, I/O dispatch, ROM/SRAM | ✅ |
| `gba_bios.c` | BIOS replacement (high-level): Div, DivArm, Sqrt, ArcTan, ArcTan2, CpuSet, CpuFastSet, BgAffineSet, ObjAffineSet, BitUnPack, LZ77, Huffman, RLE, Diff8/16, GetBiosChecksum, SoundBiasChange, Halt, IntrWait, VBlankIntrWait, RegisterRamReset, SoftReset | 🟡 ArcTan / affine results are close approximations, not bit-exact to the real BIOS. The BIOS sound driver, MidiKey2Freq and MultiBoot are ignored |
| `gba_irq.c` | IE / IF / IME interrupt controller | ✅ |
| `gba_dma.c` | DMA 0-3 (immediate, V-Blank, H-Blank, sound FIFO) | ✅ |
| `gba_timers.c` | 4 timers with prescaler, cascade and IRQ | ✅ |
| `gba_sintetizador.c` | Sound mixer: Direct Sound FIFO A/B (timers + DMA) plus PSG, output at a fixed 32768 Hz | ✅ SOUNDBIAS sample-rate bits are ignored |
| `gba_psg.c` | PSG channels 1-4: two square waves (sweep, envelope), wave RAM (2 banks), noise (LFSR), 512 Hz frame sequencer | ✅ no band-limiting, so high notes alias |
| `ppu.c`, `ppu_sprites.c` | Video modes 0-5, text/affine backgrounds, bitmap modes, sprites, windows (WIN0/WIN1/OBJ), alpha blending, brighten/darken, BG and sprite mosaic, semi-transparent sprites | ✅ sprite mosaic is anchored to each sprite's own corner (approximation) |
| `gba_controles.c`, `touch.c` | GBA key register, on-screen touch buttons | ✅ logic · ⚠️ touch panel reading |
| `controles.c` | Physical phone buttons | ⚠️ hypothetical keypad address (read only with `DRIVERS_TCL=1`) |
| `som.c` | Audio output to the MT6739 | ⚠️ hypothetical addresses (only with `DRIVERS_TCL=1`) |
| `tela.c` | Screen output (RGB888, 2x upscale) | ⚠️ hypothetical addresses (only with `DRIVERS_TCL=1`) |
| `armazenamento.c`, `sdcard.c` | eMMC / SD card access for ROM and save | ⚠️ skeleton only (only with `DRIVERS_TCL=1`). **Raw eMMC writes can destroy the phone's data** |
| `power.c` | Power-button state machine | ⚠️ the "save state" step is a placeholder (it only waits) and the power-off register address is hypothetical (written only with `DRIVERS_TCL=1`) |
| `start.S`, `linker.ld`, `runtime.c` | Boot code, memory layout, minimal libc | ⚠️ addresses unverified on the MT6739 |

Timing is approximate: an ARM instruction costs 4 cycles and a Thumb one 2, and the main loop is not locked to 60 Hz.

---

## 🔧 Configuration

### Power Management (v1.1+)

Customize shutdown behavior:

```c
#include "power.h"

// Configure 2-second confirmation timeout
PowerConfig_t config = {
    .tempo_confirmacao_ms = 2000,      // Confirmation time
    .timeout_salvamento_ms = 5000,     // Max save time
    .habilitado = 1                    // Enable power management
};

power_configurar(&config);
```

---

## 📊 Releases

| Version | Date | Status | Changes |
|---------|------|--------|---------|
| [v1.5.0](https://github.com/oticadiotica-sys/GBA_OS/releases/tag/1.5.0) | 2026-12-15 | stable | finally somewhat stable |
| [v1.4.0](https://github.com/oticadiotica-sys/GBA_OS/releases/tag/1.4.0) | 2026-10-21 | experimental | mode 1, mode 2, and mode 3 added |
| [v1.3.0](https://github.com/oticadiotica-sys/GBA_OS/releases/tag/1.3.0) | 2026-08-18 | experimental | no changes |
| [v1.2.0](https://github.com/oticadiotica-sys/GBA_OS/releases/tag/1.2.0) | 2026-07-31 | experimental | touchpad |
| [v1.1.0](https://github.com/oticadiotica-sys/GBA_OS/releases/tag/1.1.0) | 2026-07-22 | experimental | Power Management System |
| [v1.0.0](https://github.com/oticadiotica-sys/GBA_OS/releases/tag/1.0.0) | 2026-07-17 | experimental | Initial Release |

**[View all releases →](https://github.com/oticadiotica-sys/GBA_OS/releases)**

---

## 🎮 Controls

| GBA Button | TCL L5 Button |
|-----------|---------------|
| D-Pad | Volume Up/Down + Back |
| A | Physical A Button |
| B | Physical B Button |
| L | Left shoulder |
| R | Right shoulder |
| START | Menu Button |
| SELECT | Back Button |
| POWER | Power Button (3s hold) |

---

## 📝 Technical Details

- **Target CPU:** ARM Cortex-A53 (MediaTek MT6739)
- **Compiler:** arm-none-eabi-gcc
- **Language:** C + ARM Assembly
- **Memory:** 2GB RAM, 16GB eMMC
- **Display:** the GBA image is 240x160; `tela.c` upscales it 2x into a 480x960 framebuffer (unverified geometry)

---

## 🤝 Contributing

We welcome contributions! Fork the repository and submit a pull request with your improvements.

### Guidelines
- Follow existing code style
- Write clear commit messages
- Run `make test` before sending changes, and test on actual hardware when possible
- Update documentation for new features

---

## 🐛 Known Issues

- Not yet tested on an actual TCL L5 device. All MT6739 register addresses and link addresses are unverified.
- The default build deliberately does not drive the screen, audio, keypad, SD/eMMC or power-off hardware (see `DRIVERS_TCL`).
- The BIOS sound driver, MidiKey2Freq and MultiBoot are not emulated, and the ArcTan / affine SWIs are approximations (see the table above).
- Cycle timing is approximate and frame pacing is not locked to 60 Hz.
- Audio synthesis (Direct Sound + PSG) may be CPU-intensive

[Report a bug →](https://github.com/oticadiotica-sys/GBA_OS/issues)

---

## 📄 License

Copyright (c) 2026 oticadiotica-sys and manasseslima044-create. All rights reserved.

This project is licensed under a strict Proprietary Personal-Use License. 
Any unauthorized public replication, creation of forks, modification, or redistribution of this code and its binaries is strictly prohibited. 

You are only permitted to download and run this software on your personal hardware for educational and non-commercial emulation testing. For full terms, see the root [LICENSE](LICENSE) file.


---

## 👥 Authors

- **oticadiotica-sys** - Project Creator & Maintainer

- **manasseslima-create** - Helper

---

## 🔗 Useful Links

- [GBA Technical Reference](https://github.com/gbdev/awesome-gbdev)
- [ARM Cortex-A53 Documentation](https://developer.arm.com/documentation/ddi0500/)
- [Game Boy Advance Hardware Specs](https://www.gbadev.org/)

---

<div align="center">

**Made with ❤️ for Game Boy Advance enthusiasts**

⭐ Star us on GitHub if you like this project!

⭐Leave your feedback

[📥 Download Latest Release](https://github.com/oticadiotica-sys/GBA_OS/releases)

</div>
