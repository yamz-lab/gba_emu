#ifndef GBA_CPU_H
#define GBA_CPU_H

#include <stdint.h>
#include "gba_bus.h"

typedef struct GbaCpu GbaCpu;

/*
typedef enum
{
    SHIFT_LSL,
    SHIFT_LSR,
    SHIFT_ASR,
    SHIFT_ROR
} ShiftType_e;
*/

GbaCpu *cpu_create(GbaBus *bus);
void    cpu_destroy(GbaCpu *cpu);
void    cpu_reset(GbaCpu *cpu);
void    cpu_step(GbaCpu *cpu);

/* For testing : Delete after */
/*
uint32_t barrel_shift(uint32_t value, ShiftType_e type, uint32_t amount,
                            int is_immediate, int old_carry, int *carry_out);
*/

uint32_t cpu_get_reg(const GbaCpu *cpu, int n);
void     cpu_set_reg(GbaCpu *cpu, int n, uint32_t val);

#endif /* GBA_CPU_H */