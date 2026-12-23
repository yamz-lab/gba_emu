# GBA Emulator

A from-scratch Game Boy Advance emulator written in C, built as a learning
project to understand what actually happens under the hood of hardware.

The long-term goal is a portable core: runnable on desktop (Windows, Linux,
macOS) and, eventually, on microcontrollers such as STM32 and ESP32.

> **Status:** early scaffold. Bit/field utilities and the GBA memory map are
> in place; the CPU, memory bus, PPU, APU, and timers are not yet implemented.

---

## Goals

- **Learn by building.** Implement the ARM7TDMI, memory bus, PPU, APU, and
  timers from scratch rather than wrapping an existing library.
- **Stay portable.** Keep the emulator core free of platform-specific code so
  it can be driven by a desktop frontend or an MCU bare-metal loop without
  rewriting the core.
- **Stay readable.** Prefer clear, explicit C over clever macros; document
  non-obvious hardware behavior.

## Non-goals (for now)

- Cycle-accurate emulation
- Full commercial-ROM compatibility
- Save states, cheats, link cable, RTC

---

## Current status

| Component            | Status         | Notes                                      |
|----------------------|----------------|--------------------------------------------|
| Bit/field helpers    | ✅ Done        | `include/gba_bitutils.h`                   |
| Memory map constants | ✅ Done        | `include/gba_memory.h`                     |
| Memory bus           | ⬜ Not started | `read8/16/32`, `write8/16/32` dispatch     |
| ARM7TDMI CPU (ARM)   | ⬜ Not started | 32-bit instruction set                     |
| ARM7TDMI CPU (Thumb) | ⬜ Not started | 16-bit instruction set                     |
| PPU (video)          | ⬜ Not started | Tile modes first, then bitmap/affine       |
| APU (audio)          | ⬜ Not started |                                            |
| Timers / IRQ / DMA   | ⬜ Not started | Needed to boot most commercial ROMs        |
| Input                | ⬜ Not started | Keypad register `0x04000130`               |
| Desktop frontend     | ⬜ Not started | SDL2 planned                               |
| MCU port             | ⬜ Not started | STM32H7 / ESP32-S3 targeted                |

---

## Project structure

```
gba_emu/
├── include/
│   ├── gba_bitutils.h    # bit set/clear/toggle, field get/set helpers
│   └── gba_memory.h      # GBA address-space regions and I/O register offsets
├── src/
│   └── main.c            # entry point / scratch tests
├── Makefile
├── .gitignore
└── README.md
```

As the project grows, the core will move into `core/` and platform glue into
`platform/` (see [Portability](#portability)).

---

## Building

### Requirements

- A C compiler (GCC, Clang, or MSVC)
- GNU Make (or `mingw32-make` on Windows)

On Windows, MinGW-w64 GCC works. On Linux/macOS, the system `gcc`/`clang` and
`make` are sufficient.

### Build and run

```sh
make          # compiles src/main.c -> gba-emu(.exe)
./gba-emu     # on Windows: .\gba-emu.exe
```

Other targets:

```sh
make clean    # remove the binary
make run      # build and run
```

If `make` isn't available on Windows, compile directly:

```powershell
gcc -Wall -Wextra -O2 -Iinclude -o gba-emu.exe src\main.c
.\gba-emu.exe
```

Expected output from the current scaffold:

```
reg = 0x00001F08
bit3 = 1
field[8:12] = 0x1F
EWRAM: 0x02000000 (262144 bytes)
```

---

## Portability

The emulator core is intended to be **platform-agnostic**. It will not touch
the filesystem, allocate memory directly, or call OS APIs. Instead, each
platform provides a small Hardware Abstraction Layer (HAL):

```
gba_emu/
├── core/                 # portable: CPU, bus, PPU, APU, timers
├── platform/
│   ├── platform.h        # HAL interface
│   ├── platform_sdl.c    # desktop (Windows/Linux/macOS)
│   ├── platform_esp32.c  # ESP32-S3
│   └── platform_stm32.c  # STM32H7
└── src/main.c            # thin per-platform entry point
```

---

## Roadmap

1. **Memory bus** — `read8/16/32` and `write8/16/32` dispatching by address
   region, using the constants in `gba_memory.h`.
2. **ARM7TDMI CPU** — ARM (32-bit) instruction set first, then Thumb (16-bit).
   Validate against public ARM7TDMI test ROMs.
3. **Minimal PPU** — mode 0 tiles first, then bitmap modes, affine transforms,
   and sprites. 240×160 output, 15-bit palette.
4. **Timers, interrupts, DMA** — required for most commercial ROMs to get past
   the title screen.
5. **APU and input** — last, since they're least critical for correctness.
6. **Desktop frontend** — SDL2 window, keyboard input, ROM loading.
7. **MCU port** — STM32H7 first, then ESP32-S3.

---


## License

TBD.
