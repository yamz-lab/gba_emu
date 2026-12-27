#include <stdio.h>
#include "gba_bus.h"
#include "gba_memory.h"

int main(void) {
    GbaBus *bus = bus_create();
    if (!bus) { fprintf(stderr, "bus_create failed\n"); return 1; }

    /* EWRAM round-trip */
    bus_write32(bus, GBA_EWRAM_BASE + 0x100, 0xDEADBEEF);
    printf("EWRAM[0x100] = 0x%08X\n",
           bus_read32(bus, GBA_EWRAM_BASE + 0x100));

    /* Mirror test: EWRAM mirrors every 256 KB */
    printf("EWRAM mirror  = 0x%08X\n",
           bus_read32(bus, GBA_EWRAM_BASE + 0x40100));

    /* VRAM 8-bit write must be ignored */
    bus_write16(bus, GBA_VRAM_BASE, 0x1234);
    bus_write8 (bus, GBA_VRAM_BASE, 0xFF);
    printf("VRAM after 8-bit write = 0x%04X (expect 0x1234)\n",
           bus_read16(bus, GBA_VRAM_BASE));

    bus_destroy(bus);
    return 0;
}