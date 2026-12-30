# GBA Emulator

A Game Boy Advance emulator I'm writing from scratch in C. Main reason is
to learn how this hardware actually works — the ARM7TDMI, the memory map,
the video hardware, all of it.

Long-term I'd like the core to be portable enough to run on a desktop and
maybe eventually on an STM32 or ESP32. That's a stretch goal though. For
now it's a desktop thing.

> **Status:** CPU is in good shape — ARM and Thumb decoders both work,
> memory bus is solid. No video, timers, sound, or BIOS services yet.

## What works so far

**Infrastructure**
- Memory map constants and bit/field helpers
- Memory bus — region dispatch, mirroring, VRAM/palette 8-bit write rule
- Platform HAL (`platform_alloc` / `platform_free`) so the core doesn't
  call `calloc` directly
- Test harness in `main.c` covering most of the above

**ARM7TDMI — ARM state (32-bit instructions)**
- CPU skeleton — fetch, condition codes, barrel shifter
- All 16 data processing opcodes (logical + arithmetic + flag updates)
- Branches: `B`, `BL`, `BX`
- Load/store: `LDR`/`STR`/`LDRB`/`STRB`, `LDM`/`STM`, `MUL`/`MLA`
- Halfword and signed-byte transfers: `LDRH`/`STRH`/`LDRSB`/`LDRSH`
- SWI stubbed (needs BIOS or HLE — deferred)

**ARM7TDMI — Thumb state (16-bit instructions)**
- Full decoder implemented (formats 1–19)
- Tested directly: format 3 (MOV/CMP/ADD/SUB immediate), format 5
  (hi-reg / BX), format 18 (unconditional branch)
- Remaining formats (1, 2, 4, 6–17, 19) implemented but not yet exercised
  by tests — will surface bugs as real ROMs exercise them
- ARM↔Thumb switching via `BX` verified in both directions

## What's left

- **PPU** — video. Mode 3 (bitmap) first for a quick sanity check, then
  mode 0 tiles (what most games use), then bitmap/affine/sprites
- **Timers, interrupts, DMA** — needed to boot most commercial ROMs;
  all software-modeled in `core/` and portable
- **SWI HLE** — implement the BIOS services in C instead of running
  BIOS code (Div, CpuSet, CpuFastSet, LZ77 decompression, VBlankIntrWait)
- **Desktop frontend** — SDL2 window, keyboard input, load a ROM from a file
- **APU** — sound
- **MCU port** — way off in the future

## What's deferred (mentioned for completeness)

- **`MRS`/`MSR`** — CPSR read/write, needed for mode switching. Add when
  interrupts / BIOS HLE start requiring it
- **`SWP`/`SWPB`** — atomic swap, rare in GBA code, can skip
- **Undefined-instruction logging** — helpful for debugging, cosmetic
- **Cycle accuracy** — not a goal; non-cycle-accurate is fine for now

## Notes

No BIOS, ROMs, or Nintendo assets in here. `.gba` / `.rom` / `.bin` / BIOS
files are gitignored. Test ROMs are small hand-assembled instruction
sequences in `main.c` for now.