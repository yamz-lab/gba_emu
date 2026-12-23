#ifndef GBA_BITUTILS_H
#define GBA_BITUTILS_H

#include <stdint.h>

static inline uint32_t bit_mask(unsigned width) {
    if (width == 0) return 0u;
    if (width >= 32) return 0xFFFFFFFFu;
    return (1u << width) - 1u;
}

static inline void bit_set(uint32_t *reg, unsigned bit) {
    *reg |= (1u << bit);
}

static inline void bit_clear(uint32_t *reg, unsigned bit) {
    *reg &= ~(1u << bit);
}

static inline void bit_toggle(uint32_t *reg, unsigned bit) {
    *reg ^= (1u << bit);
}

static inline uint32_t bit_read(uint32_t reg, unsigned bit) {
    return (reg >> bit) & 1u;
}

static inline uint32_t field_get(uint32_t reg, unsigned shift, unsigned width) {
    return (reg >> shift) & bit_mask(width);
}

static inline void field_set(uint32_t *reg, unsigned shift, unsigned width,
                             uint32_t value) {
    uint32_t mask = bit_mask(width) << shift;
    *reg = (*reg & ~mask) | ((value & bit_mask(width)) << shift);
}

static inline void field_insert(uint32_t *reg, unsigned shift, unsigned width,
                                uint32_t value) {
    field_set(reg, shift, width, value);
}

#endif /* GBA_BITUTILS_H */