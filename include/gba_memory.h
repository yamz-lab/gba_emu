#ifndef GBA_MEMORY_H
#define GBA_MEMORY_H

#include <stdint.h>

/* GBA address-space regions */
#define GBA_BIOS_BASE        0x00000000u
#define GBA_BIOS_SIZE        0x00004000u /* 16 KiB */

#define GBA_EWRAM_BASE       0x02000000u
#define GBA_EWRAM_SIZE       0x00040000u /* 256 KiB */

#define GBA_IWRAM_BASE       0x03000000u
#define GBA_IWRAM_SIZE       0x00008000u /* 32 KiB */

#define GBA_IO_BASE          0x04000000u
#define GBA_IO_SIZE          0x00000400u /* 1 KiB */

#define GBA_PALETTE_BASE     0x05000000u
#define GBA_PALETTE_SIZE     0x00000400u /* 1 KiB */

#define GBA_VRAM_BASE        0x06000000u
#define GBA_VRAM_SIZE        0x00018000u /* 96 KiB */

#define GBA_OAM_BASE         0x07000000u
#define GBA_OAM_SIZE         0x00000400u /* 1 KiB */

#define GBA_ROM_BASE         0x08000000u
#define GBA_ROM_MAX_SIZE     0x02000000u /* up to 32 MiB */

#define GBA_SRAM_BASE        0x0E000000u
#define GBA_SRAM_SIZE        0x00010000u /* 64 KiB max */

/* Common I/O register offsets from GBA_IO_BASE */
#define GBA_REG_DISPCNT      0x0000u
#define GBA_REG_DISPSTAT     0x0004u
#define GBA_REG_VCOUNT       0x0006u
#define GBA_REG_BG0CNT       0x0008u
#define GBA_REG_BG1CNT       0x000Au
#define GBA_REG_BG2CNT       0x000Cu
#define GBA_REG_BG3CNT       0x000Eu
#define GBA_REG_BG0HOFS      0x0010u
#define GBA_REG_BG0VOFS      0x0012u
#define GBA_REG_KEYINPUT     0x0130u
#define GBA_REG_KEYCNT       0x0132u
#define GBA_REG_IE           0x0200u
#define GBA_REG_IF           0x0202u
#define GBA_REG_IME          0x0208u

#define GBA_IO_REG(offset)   (GBA_IO_BASE + (offset))

#endif /* GBA_MEMORY_H */