#include <string.h>
#include "gba_ppu.h"
#include "gba_memory.h"
#include "platform.h"

struct GbaPpu {
    uint16_t fb[GBA_SCREEN_W * GBA_SCREEN_H];
    uint32_t frame_count;

    uint32_t cycles_in_scanline;
    uint16_t scanline;            /* 0–227 */
    int      vblank_flag;
    int      hblank_flag;
};

GbaPpu *ppu_create(void) {
    GbaPpu *ppu = (GbaPpu *)platform_alloc(sizeof(*ppu));
    if (!ppu) return NULL;
    ppu_reset(ppu);
    return ppu;
}

void ppu_destroy(GbaPpu *ppu) {
    platform_free(ppu);
}

void ppu_reset(GbaPpu *ppu) {
    memset(ppu->fb, 0, sizeof(ppu->fb));
    ppu->frame_count = 0;
    ppu->cycles_in_scanline = 0;
    ppu->scanline = 0;
    ppu->vblank_flag = 0;
    ppu->hblank_flag = 0;
}

const uint16_t *ppu_framebuffer(const GbaPpu *ppu) {
    return ppu->fb;
}

static void render_mode3(GbaPpu *ppu, GbaBus *bus) {
    /* Mode 3: VRAM is a direct 240x160 array of BGR555 pixels.
     * Copy it straight into the framebuffer. */
    for (int i = 0; i < GBA_SCREEN_W * GBA_SCREEN_H; i++) {
        ppu->fb[i] = bus_read16(bus, GBA_VRAM_BASE + (uint32_t)i * 2u);
    }
}

static void render_blank(GbaPpu *ppu) {
    for (int i = 0; i < GBA_SCREEN_W * GBA_SCREEN_H; i++) {
        ppu->fb[i] = 0;
    }
}

static void render_mode0(GbaPpu *ppu, GbaBus *bus) {
    uint16_t dispcnt = bus_read16(bus, GBA_IO_REG(GBA_REG_DISPCNT));

    /* Only BG0 for now. If not enabled, show backdrop. */
    if (!(dispcnt & (1u << 8))) {
        render_blank(ppu);
        return;
    }

    uint16_t bg0cnt   = bus_read16(bus, GBA_IO_REG(GBA_REG_BG0CNT));
    uint32_t tile_base = GBA_VRAM_BASE + ((bg0cnt >> 2) & 3u) * 0x4000u;
    uint32_t map_base  = GBA_VRAM_BASE + ((bg0cnt >> 8) & 0x1Fu) * 0x800u;
    uint32_t hofs      = bus_read16(bus, GBA_IO_REG(GBA_REG_BG0HOFS)) & 0x1FFu;
    uint32_t vofs      = bus_read16(bus, GBA_IO_REG(GBA_REG_BG0VOFS)) & 0x1FFu;

    /* TODO: 8bpp (bit 7), 512x512 maps (bits 14-15), other BGs, priority */
    /* This version assumes: 4bpp, 256x256 map, BG0 only. */

    for (int y = 0; y < GBA_SCREEN_H; y++) {
        uint32_t sy = (uint32_t)y + vofs;
        uint32_t ty = (sy >> 3) & 31u;      /* 256px tall = 32 tiles */
        uint32_t py = sy & 7u;

        for (int x = 0; x < GBA_SCREEN_W; x++) {
            uint32_t sx = (uint32_t)x + hofs;
            uint32_t tx = (sx >> 3) & 31u;  /* 256px wide = 32 tiles */
            uint32_t px = sx & 7u;

            /* Tilemap entry: 2 bytes, at map_base + (ty*32 + tx) * 2 */
            uint16_t entry = bus_read16(bus, map_base + (ty * 32u + tx) * 2u);
            uint32_t tile_num  = entry & 0x3FFu;
            uint32_t hflip     = (entry >> 10) & 1u;
            uint32_t vflip     = (entry >> 11) & 1u;
            uint32_t pal_bank  = (entry >> 12) & 0xFu;

            uint32_t px_eff = hflip ? (7u - px) : px;
            uint32_t py_eff = vflip ? (7u - py) : py;

            /* 4bpp tile: 32 bytes; 8 rows of 4 bytes; 2 pixels per byte */
            uint32_t byte_addr = tile_base + tile_num * 32u
                               + py_eff * 4u + (px_eff >> 1);
            uint8_t  byte_val  = bus_read8(bus, byte_addr);
            uint32_t nibble    = (px_eff & 1u) ? (byte_val >> 4) : (byte_val & 0xFu);

            uint32_t color;
            if (nibble == 0) {
                /* Transparent pixel — show backdrop (palette[0]) for now.
                 * Real hardware composites with layers below; we only have one. */
                color = 0;
            } else {
                color = (pal_bank << 4) | nibble;
            }

            ppu->fb[y * GBA_SCREEN_W + x] =
                bus_read16(bus, GBA_PALETTE_BASE + color * 2u);
        }
    }
}

void ppu_render_frame(GbaPpu *ppu, GbaBus *bus) {
    uint16_t dispcnt = bus_read16(bus, GBA_IO_REG(GBA_REG_DISPCNT));
    int mode = dispcnt & 0x7;

    switch (mode) {
    case 0: render_mode0(ppu, bus); break;
    case 3: render_mode3(ppu, bus); break;
    default: render_blank(ppu); break;
    }
    ppu->frame_count++;
}

void ppu_tick(GbaPpu *ppu, GbaBus *bus, uint32_t cycles) {
    ppu->cycles_in_scanline += cycles;

    /* One scanline = 1232 cycles (16.78 MHz / 228 lines / ~60 Hz).
     * Use a while loop in case cycles ever exceeds a scanline's worth
     * (with the 4u fudge this won't happen, but it's safe). */
    while (ppu->cycles_in_scanline >= 1232u) {
        ppu->cycles_in_scanline -= 1232u;
        ppu->scanline = (ppu->scanline + 1u) % 228u;

        ppu->vblank_flag = (ppu->scanline >= 160u);

        /* Build DISPSTAT: preserve the game's IRQ-enable bits (3-5) and
         * VCOUNT-match value (8-15), set the read-only status bits (0-2). */
        uint16_t dispstat = bus_read16(bus, GBA_IO_REG(GBA_REG_DISPSTAT));
        uint16_t match_val = (dispstat >> 8) & 0xFFu;
        uint16_t vcount_hit = (ppu->scanline == match_val) ? 1u : 0u;

        uint16_t new_dispstat = (dispstat & 0xFF38u)   /* preserve R/W bits */
                              | (ppu->vblank_flag ? 1u : 0u)
                              | (ppu->hblank_flag ? 2u : 0u)
                              | (vcount_hit       ? 4u : 0u);

        bus_write16(bus, GBA_IO_REG(GBA_REG_DISPSTAT), new_dispstat);
        bus_write16(bus, GBA_IO_REG(GBA_REG_VCOUNT),   ppu->scanline);
    }
}

/* Run one full frame: 160 visible scanlines + 68 VBlank scanlines = 228.
 * Renders at the end of the visible region (scanline 160) and returns
 * when the scanline counter wraps back to 0. */
void gba_run_frame(GbaCpu *cpu, GbaBus *bus, GbaPpu *ppu) {
    ppu->scanline = 0;
    ppu->cycles_in_scanline = 0;

    /* Run through visible lines (0-159) */
    while (ppu->scanline < 160u) {
        cpu_step(cpu);
        /* TODO: replace 4u with actual per-instruction cycle count.
         * Currently we assume every instruction takes 4 cycles, which is
         * a rough average across ARM's 1-3 cycle instructions. Good enough
         * for VCOUNT/DISPSTAT polling loops; not accurate for sound or DMA
         * timing. When we implement per-instruction cycle counting, this
         * becomes: ppu_tick(ppu, bus, cpu_cycles_this_step); */
        ppu_tick(ppu, bus, 4u);
    }

    /* Render the frame the CPU just finished drawing into VRAM */
    ppu_render_frame(ppu, bus);

    /* Run through VBlank (160-227), wrap to 0 */
    while (ppu->scanline != 0) {
        cpu_step(cpu);
        ppu_tick(ppu, bus, 4u);   /* same TODO as above */
    }
}