#include <stdio.h>
#include <stdint.h>
#include <assert.h>
#include "gba_bus.h"
#include "gba_cpu.h"

static void test_mov_b(void) {
    static const uint32_t rom[] = {
        0xE3A0002Au,   /* MOV R0, #42 */
        0xEAFFFFFEu,   /* B .         */
    };

    GbaBus *bus = bus_create();
    assert(bus != NULL);
    assert(bus_load_rom(bus, (const uint8_t *)rom, sizeof(rom)) == 0);

    GbaCpu *cpu = cpu_create(bus);
    assert(cpu != NULL);

    printf("MOV/B start  PC=0x%08X R0=%u\n",
           cpu_get_reg(cpu, 15), cpu_get_reg(cpu, 0));

    cpu_step(cpu);
    printf("MOV/B after1 PC=0x%08X R0=%u\n",
           cpu_get_reg(cpu, 15), cpu_get_reg(cpu, 0));
    assert(cpu_get_reg(cpu, 0) == 42u);

    cpu_step(cpu);
    printf("MOV/B after2 PC=0x%08X R0=%u\n",
           cpu_get_reg(cpu, 15), cpu_get_reg(cpu, 0));
    assert(cpu_get_reg(cpu, 15) == 0x08000004u);

    cpu_destroy(cpu);
    bus_destroy(bus);
}

static void test_ldr_str(void) {
    static const uint32_t rom[] = {
        0xE3A01042u,   /* MOV R1, #0x42        */
        0xE59F0008u,   /* LDR R0, [PC, #8]     */
        0xE5801000u,   /* STR R1, [R0]         */
        0xE5902000u,   /* LDR R2, [R0]         */
        0xEAFFFFFEu,   /* B .                  */
        0x02000000u,   /* literal: EWRAM base  */
    };

    GbaBus *bus = bus_create();
    assert(bus != NULL);
    assert(bus_load_rom(bus, (const uint8_t *)rom, sizeof(rom)) == 0);

    GbaCpu *cpu = cpu_create(bus);
    assert(cpu != NULL);

    for (int i = 0; i < 4; i++) cpu_step(cpu);

    printf("LDR/STR: R2=0x%08X (expect 0x42), bus[0x02000000]=0x%08X (expect 0x42)\n",
           cpu_get_reg(cpu, 2), bus_read32(bus, 0x02000000u));
    assert(cpu_get_reg(cpu, 2) == 0x42u);
    assert(bus_read32(bus, 0x02000000u) == 0x42u);

    cpu_destroy(cpu);
    bus_destroy(bus);
}

static void test_mul(void) {
    static const uint32_t rom[] = {
        0xE3A00007u,   /* MOV R0, #7     */
        0xE3A01006u,   /* MOV R1, #6     */
        0xE0020190u,   /* MUL R2, R0, R1 */
        0xEAFFFFFEu,   /* B .            */
    };

    GbaBus *bus = bus_create();
    assert(bus != NULL);
    assert(bus_load_rom(bus, (const uint8_t *)rom, sizeof(rom)) == 0);

    GbaCpu *cpu = cpu_create(bus);
    assert(cpu != NULL);

    for (int i = 0; i < 3; i++) cpu_step(cpu);

    printf("MUL: R2=%u (expect 42)\n", cpu_get_reg(cpu, 2));
    assert(cpu_get_reg(cpu, 2) == 42u);

    cpu_destroy(cpu);
    bus_destroy(bus);
}

static void test_ldm_stm(void) {
    static const uint32_t rom[] = {
        0xE59F0018u,   /* LDR R0, [PC, #24]   */
        0xE3A01011u,   /* MOV R1, #0x11       */
        0xE3A02022u,   /* MOV R2, #0x22       */
        0xE8800006u,   /* STMIA R0, {R1, R2}  */
        0xE3A03000u,   /* MOV R3, #0          */
        0xE3A04000u,   /* MOV R4, #0          */
        0xE8900018u,   /* LDMIA R0, {R3, R4}  */
        0xEAFFFFFEu,   /* B .                 */
        0x02000000u,   /* literal: EWRAM base */
    };

    GbaBus *bus = bus_create();
    assert(bus != NULL);
    assert(bus_load_rom(bus, (const uint8_t *)rom, sizeof(rom)) == 0);

    GbaCpu *cpu = cpu_create(bus);
    assert(cpu != NULL);

    for (int i = 0; i < 7; i++) cpu_step(cpu);

    printf("LDM/STM: R3=0x%X (expect 0x11), R4=0x%X (expect 0x22)\n",
           cpu_get_reg(cpu, 3), cpu_get_reg(cpu, 4));
    assert(cpu_get_reg(cpu, 3) == 0x11u);
    assert(cpu_get_reg(cpu, 4) == 0x22u);

    cpu_destroy(cpu);
    bus_destroy(bus);
}

int main(void) {
    test_mov_b();
    test_ldr_str();
    test_mul();
    test_ldm_stm();
    printf("all tests passed\n");
    return 0;
}