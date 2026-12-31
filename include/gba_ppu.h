#ifndef GBA_PPU_H
#define GBA_PPU_H

#include <stdint.h>
#include "gba_bus.h"
#include "gba_cpu.h"

#define GBA_SCREEN_W 240
#define GBA_SCREEN_H 160

typedef struct GbaPpu GbaPpu;

GbaPpu *ppu_create(void);
void     ppu_destroy(GbaPpu *ppu);
void     ppu_reset(GbaPpu *ppu);

/* Render the current frame based on DISPCNT and VRAM. */
void ppu_render_frame(GbaPpu *ppu, GbaBus *bus);

/* Accessor for the BGR555 framebuffer (GBA_SCREEN_W * GBA_SCREEN_H). */
const uint16_t *ppu_framebuffer(const GbaPpu *ppu);

void ppu_tick(GbaPpu *ppu, GbaBus *bus, uint32_t cycles);

void gba_run_frame(GbaCpu *cpu, GbaBus *bus, GbaPpu *ppu);


#endif /* GBA_PPU_H */