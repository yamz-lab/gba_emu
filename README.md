# GBA Emulator

A Game Boy Advance emulator I'm writing from scratch in C. Main reason is
to learn how this hardware actually works — the ARM7TDMI, the memory map,
the video hardware, all of it.

Long-term I'd like the core to be portable enough to run on a desktop and
maybe eventually on an STM32 or ESP32. That's a stretch goal though. For
now it's a desktop thing.

> **Status:** memory bus and most of the ARM instruction set work.
> Thumb, video, timers, sound — none of that yet.

## What works so far

- Memory map constants and bit/field helpers
- Memory bus — region dispatch, mirroring, VRAM/palette 8-bit write rule
- Platform HAL (`platform_alloc` / `platform_free`) so the core doesn't
  call `calloc` directly
- ARM7TDMI CPU skeleton — fetch, condition codes, barrel shifter
- ARM data processing (all 16 opcodes, logical + arithmetic + flags)
- ARM branch, load/store, block transfer, multiply
- SWI stubbed out — needs BIOS or HLE, deferred for now
- Small test harness in `main.c` covering the above

## What's left

- `BX` — the ARM↔Thumb switch
- Halfword transfers (`LDRH`/`STRH`/`LDRSB`/`LDRSH`)
- Thumb decoder (16-bit instructions) — this is a whole second decoder,
  and most GBA game code is Thumb, so it matters
- PPU — video. Tile modes first, then bitmap, affine, sprites
- Timers, interrupts, DMA
- APU — sound
- SWI HLE — implement the BIOS services in C instead of running BIOS code
- Desktop frontend — SDL2 window, keyboard input, load a ROM from a file
- MCU port — way off in the future

## Layout
