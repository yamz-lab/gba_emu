#include <stdio.h>
#include "gba_memory.h"
#include "gba_bitutils.h"

int main(void) {
    uint32_t reg = 0;

    bit_set(&reg, 3);
    field_set(&reg, 8, 5, 0x1F);

    printf("reg = 0x%08X\n", reg);
    printf("bit3 = %u\n", bit_read(reg, 3));
    printf("field[8:12] = 0x%X\n", field_get(reg, 8, 5));

    printf("EWRAM: 0x%08X (%u bytes)\n",
           GBA_EWRAM_BASE, GBA_EWRAM_SIZE);

    return 0;
}