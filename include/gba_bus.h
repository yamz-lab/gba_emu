#ifndef GBA_BUS_H
#define GBA_BUS_H

#include <stdint.h>

typedef struct GbaBus GbaBus;

GbaBus *bus_create(void);
void    bus_destroy(GbaBus *bus);

/* Copy ROM/BIOS into the bus. Returns 0 on success, -1 on error. */
int bus_load_rom (GbaBus *bus, const uint8_t *data, uint32_t size);
int bus_load_bios(GbaBus *bus, const uint8_t *data, uint32_t size);

/* addr is a full 32-bit GBA address (e.g. 0x02000000). */
//static uint8_t  bus_read8 (GbaBus *bus, uint32_t addr);
uint16_t bus_read16(GbaBus *bus, uint32_t addr);
uint32_t bus_read32(GbaBus *bus, uint32_t addr);

void bus_write8 (GbaBus *bus, uint32_t addr, uint8_t  val);
void bus_write16(GbaBus *bus, uint32_t addr, uint16_t val);
void bus_write32(GbaBus *bus, uint32_t addr, uint32_t val);

#endif