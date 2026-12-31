#include <stdlib.h>
#include <string.h>
#include "gba_bus.h"
#include "gba_memory.h"
#include "platform.h"

static uint32_t vram_offset(uint32_t addr);
static void vram_write(GbaBus *bus, uint32_t addr, uint32_t val, int n);

struct GbaBus {
    uint8_t *bios;       /* 16 KB  */
    uint8_t *ewram;      /* 256 KB */
    uint8_t *iwram;      /* 32 KB  */
    uint8_t *io;         /* 1 KB   */
    uint8_t *palette;    /* 1 KB   */
    uint8_t *vram;       /* 128 KB window, 96 KB used */
    uint8_t *oam;        /* 1 KB   */
    uint8_t *rom;        /* up to 32 MB */
    uint32_t rom_size;
    uint32_t rom_mask;   /* power-of-two mask for mirroring */
    uint8_t *sram;       /* 64 KB  */
    uint32_t sram_size;
};

/* ---- lifecycle ---- */

GbaBus *bus_create(void) {
    GbaBus *bus = platform_alloc(sizeof(*bus));
    if (!bus) return NULL;

    bus->bios    = platform_alloc(GBA_BIOS_SIZE);
    bus->ewram   = platform_alloc(GBA_EWRAM_SIZE);
    bus->iwram   = platform_alloc(GBA_IWRAM_SIZE);
    bus->io      = platform_alloc(GBA_IO_SIZE);
    bus->palette = platform_alloc(GBA_PALETTE_SIZE);
    bus->vram    = platform_alloc(GBA_VRAM_SIZE);
    bus->oam     = platform_alloc(GBA_OAM_SIZE);
    bus->sram    = platform_alloc(GBA_SRAM_SIZE);

    if (!bus->bios || !bus->ewram || !bus->iwram || !bus->io ||
        !bus->palette || !bus->vram || !bus->oam || !bus->sram) {
        bus_destroy(bus);   /* frees whatever did get allocated */
        return NULL;
    }
    bus->rom_size  = 0;
    bus->rom_mask  = 0;
    bus->sram_size = GBA_SRAM_SIZE;
    return bus;
}

void bus_destroy(GbaBus *bus) {
    if (!bus) return;
    platform_free(bus->bios);
    platform_free(bus->ewram);
    platform_free(bus->iwram);
    platform_free(bus->io);
    platform_free(bus->palette);
    platform_free(bus->vram);
    platform_free(bus->oam);
    platform_free(bus->rom);
    platform_free(bus->sram);
    platform_free(bus);
}

/* ---- helpers ---- */

static uint32_t next_pow2(uint32_t v) {
    if (v <= 1) return 1;
    v--;
    v |= v >> 1;  v |= v >> 2;  v |= v >> 4;
    v |= v >> 8;  v |= v >> 16;
    return v + 1;
}

/* VRAM: 96 KB at 0x06000000-0x06017FFF. The last 32 KB of the 128 KB window
 * (0x06018000-0x0601FFFF) mirrors the first 32 KB. */
static uint32_t vram_offset(uint32_t addr) 
{
    uint32_t off = addr & 0x1FFFFu;              /* 128 KB window */
    if (off >= GBA_VRAM_SIZE) 
        off -= GBA_VRAM_SIZE;  /* 0x18000 → 0x0000 */
    return off;
}

static void vram_write(GbaBus *bus, uint32_t addr, uint32_t val, int n) 
{
    for (int i = 0; i < n; i++)
        bus->vram[vram_offset(addr + i)] = (uint8_t)((val >> (8 * i)) & 0xFF);
}

uint8_t bus_read8(GbaBus *bus, uint32_t addr)
{
    switch (addr >> 24) {
    case 0x00: return bus->bios[addr & 0x3FFF];        /* 16 KB  */
    case 0x02: return bus->ewram[addr & 0x3FFFF];      /* 256 KB */
    case 0x03: return bus->iwram[addr & 0x7FFF];       /* 32 KB  */
    case 0x04: return bus->io[addr & 0x3FF];           /* 1 KB   */
    case 0x05: return bus->palette[addr & 0x3FF];      /* 1 KB   */
    case 0x06: return bus->vram[vram_offset(addr)];       /* 128 KB window */
    case 0x07: return bus->oam[addr & 0x3FF];          /* 1 KB   */
    case 0x08: case 0x09: case 0x0A: case 0x0B:
    case 0x0C: case 0x0D:
        return bus->rom[addr & bus->rom_mask];
    case 0x0E: return bus->sram[addr & 0xFFFF];        /* 64 KB  */
    default:   return 0;   /* open bus — TODO: return last bus value */
    }
}

uint16_t bus_read16(GbaBus *bus, uint32_t addr) {
    return (uint16_t)bus_read8(bus, addr)
         | ((uint16_t)bus_read8(bus, addr + 1) << 8);
}

uint32_t bus_read32(GbaBus *bus, uint32_t addr) {
    return (uint32_t)bus_read8(bus, addr)
         | ((uint32_t)bus_read8(bus, addr + 1) << 8)
         | ((uint32_t)bus_read8(bus, addr + 2) << 16)
         | ((uint32_t)bus_read8(bus, addr + 3) << 24);
}

int bus_load_rom(GbaBus *bus, const uint8_t *data, uint32_t size) {
    if (!bus || !data || size == 0 || size > GBA_ROM_MAX_SIZE) return -1;

    //uint8_t *buf = calloc(1, size);
    uint8_t *buf = platform_alloc(size);
    if (!buf) return -1;
    memcpy(buf, data, size);

    platform_free(bus->rom);
    bus->rom      = buf;
    bus->rom_size = size;
    bus->rom_mask = next_pow2(size) - 1;
    return 0;
}

int bus_load_bios(GbaBus *bus, const uint8_t *data, uint32_t size) {
    if (!bus || !data || size == 0 || size > GBA_BIOS_SIZE) return -1;
    memcpy(bus->bios, data, size);
    return 0;
}

/* ---- writes ---- */

/* 8-bit path: palette and VRAM ignore these per hardware */
void bus_write8(GbaBus *bus, uint32_t addr, uint8_t val) {
    switch (addr >> 24) {
    case 0x02: bus->ewram[addr & 0x3FFFF] = val; break;
    case 0x03: bus->iwram[addr & 0x7FFF]  = val; break;
    case 0x04: bus->io[addr & 0x3FF]      = val; break;
    case 0x05: /* palette: 8-bit writes ignored */ break;
    case 0x06: /* VRAM:    8-bit writes ignored */ break;
    case 0x07: bus->oam[addr & 0x3FF]     = val; break;
    case 0x08: case 0x09: case 0x0A: case 0x0B:
    case 0x0C: case 0x0D: /* ROM: read-only */ break;
    case 0x0E: bus->sram[addr & 0xFFFF]   = val; break;
    default: break;
    }
}

/* helper: write n bytes through a power-of-two mask (for palette/VRAM) */
static void write_bytes(uint8_t *buf, uint32_t addr, uint32_t mask,
                        uint32_t val, int n) {
    for (int i = 0; i < n; i++)
        buf[(addr + i) & mask] = (uint8_t)((val >> (8 * i)) & 0xFF);
}

void bus_write16(GbaBus *bus, uint32_t addr, uint16_t val) {
    switch (addr >> 24) {
    case 0x05: write_bytes(bus->palette, addr, 0x3FF,   val, 2); break;
    case 0x06: vram_write(bus, addr, val, 2); break;
    default:
        bus_write8(bus, addr,     (uint8_t)(val & 0xFF));
        bus_write8(bus, addr + 1, (uint8_t)(val >> 8));
        break;
    }
}

void bus_write32(GbaBus *bus, uint32_t addr, uint32_t val) {
    switch (addr >> 24) {
    case 0x05: write_bytes(bus->palette, addr, 0x3FF,   val, 4); break;
    case 0x06: vram_write(bus, addr, val, 4); break;
    default:
        bus_write8(bus, addr,     (uint8_t)( val        & 0xFF));
        bus_write8(bus, addr + 1, (uint8_t)((val >> 8)  & 0xFF));
        bus_write8(bus, addr + 2, (uint8_t)((val >> 16) & 0xFF));
        bus_write8(bus, addr + 3, (uint8_t)( val >> 24));
        break;
    }
}

