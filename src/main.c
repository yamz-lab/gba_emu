#include <stdio.h>
#include <stdint.h>
#include <assert.h>
#include "gba_bus.h"
#include "gba_cpu.h"

static void test_halfword(void) 
{
    static const uint32_t rom[] = {
        0xE59F0014u,   /* LDR R0, [PC, #20] — literal at 0x0800001C */
        0xE3A01C80u,   /* MOV R1, #0x8000 */
        0xE1C010B0u,   /* STRH R1, [R0]          — EWRAM[0..1] = 0x8000 */
        0xE1D020B0u,   /* LDRH R2, [R0]          — expect 0x8000 */
        0xE1D040F0u,   /* LDRSH R4, [R0]         — expect 0xFFFF8000 */
        0xE1D030D1u,   /* LDRSB R3, [R0, #1]     — byte 0x80 at EWRAM[1], expect 0xFFFFFF80 */
        0xEAFFFFFEu,   /* B . */
        0x02000000u,   /* literal: EWRAM base */
    };

    GbaBus *bus = bus_create();
    assert(bus != NULL);
    assert(bus_load_rom(bus, (const uint8_t *)rom, sizeof(rom)) == 0);
    GbaCpu *cpu = cpu_create(bus);
    assert(cpu != NULL);

    for (int i = 0; i < 6; i++) cpu_step(cpu);

    printf("LDRH:  R2=0x%08X (expect 0x8000)\n",   cpu_get_reg(cpu, 2));
    printf("LDRSH: R4=0x%08X (expect 0xFFFF8000)\n", cpu_get_reg(cpu, 4));
    printf("LDRSB: R3=0x%08X (expect 0xFFFFFF80)\n", cpu_get_reg(cpu, 3));
    assert(cpu_get_reg(cpu, 2) == 0x00008000u);
    assert(cpu_get_reg(cpu, 4) == 0xFFFF8000u);
    assert(cpu_get_reg(cpu, 3) == 0xFFFFFF80u);

    cpu_destroy(cpu);
    bus_destroy(bus);
}

/* Thumb MOV R0, #42; CMP R0, #42; B . — exercises format 3 + 18 */
static void test_thumb_mov_cmp(void) {
    static const uint32_t rom[] = {
        0xE28F0001u,  /* ARM: ADD R0, PC, #1 -> R0 = 0x08000009 */
        0xE12FFF10u,  /* ARM: BX R0 -> Thumb, PC = 0x08000008 */
        0x282A202Au,  /* Thumb @0x08: MOV R0,#42 ; @0x0A: CMP R0,#42 */
        0x0000E7FEu,  /* Thumb @0x0C: B . */
    };

    GbaBus *bus = bus_create();
    assert(bus != NULL);
    assert(bus_load_rom(bus, (const uint8_t *)rom, sizeof(rom)) == 0);
    GbaCpu *cpu = cpu_create(bus);
    assert(cpu != NULL);

    cpu_step(cpu);  /* ARM ADD */
    cpu_step(cpu);  /* ARM BX -> Thumb */
    assert(cpu_get_reg(cpu, 15) == 0x08000008u);

    cpu_step(cpu);  /* Thumb MOV R0, #42 */
    printf("Thumb MOV: R0=%u (expect 42), PC=0x%08X\n",
           cpu_get_reg(cpu, 0), cpu_get_reg(cpu, 15));
    assert(cpu_get_reg(cpu, 0) == 42u);
    assert(cpu_get_reg(cpu, 15) == 0x0800000Au);

    cpu_step(cpu);  /* Thumb CMP R0, #42 — R0 unchanged, PC +2 */
    printf("Thumb CMP: R0=%u (expect 42), PC=0x%08X (expect 0x0800000C)\n",
           cpu_get_reg(cpu, 0), cpu_get_reg(cpu, 15));
    assert(cpu_get_reg(cpu, 0) == 42u);
    assert(cpu_get_reg(cpu, 15) == 0x0800000Cu);

    cpu_destroy(cpu);
    bus_destroy(bus);
}

/* Thumb B +4 (skip next instr); the skipped MOV must not execute */
static void test_thumb_branch(void) {
    static const uint32_t rom[] = {
        0xE28F0001u,  /* ARM: ADD R0, PC, #1 -> R0 = 0x08000009 */
        0xE12FFF10u,  /* ARM: BX R0 -> Thumb, PC = 0x08000008 */
        0x2007E000u,  /* Thumb @0x08: B +4 (skip) ; @0x0A: MOV R0, #7 */
        0x00002015u,  /* Thumb @0x0C: MOV R0, #21 */
    };

    GbaBus *bus = bus_create();
    assert(bus != NULL);
    assert(bus_load_rom(bus, (const uint8_t *)rom, sizeof(rom)) == 0);
    GbaCpu *cpu = cpu_create(bus);
    assert(cpu != NULL);

    cpu_step(cpu);  /* ARM ADD */
    cpu_step(cpu);  /* ARM BX -> Thumb */
    cpu_step(cpu);  /* Thumb B +4 — skips the MOV R0,#7 at 0x0800000A */
    printf("Thumb B: PC=0x%08X (expect 0x0800000C)\n",
           cpu_get_reg(cpu, 15));
    assert(cpu_get_reg(cpu, 15) == 0x0800000Cu);

    cpu_step(cpu);  /* Thumb MOV R0, #21 */
    printf("Thumb after skip: R0=%u (expect 21), PC=0x%08X (expect 0x0800000E)\n",
           cpu_get_reg(cpu, 0), cpu_get_reg(cpu, 15));
    assert(cpu_get_reg(cpu, 0) == 21u);
    assert(cpu_get_reg(cpu, 15) == 0x0800000Eu);

    cpu_destroy(cpu);
    bus_destroy(bus);
}

static void test_bx(void) {
    /* ADD R0, PC, #1  ->  R0 = instr_addr + 8 + 1 = 0x08000009
     * BX R0           ->  target 0x08000009, bit0=1 -> Thumb, PC = 0x08000008
     * 0x46C0 0x46C0   ->  two Thumb NOPs (fetch only, decode still stubbed)
     */
    static const uint32_t rom[] = {
        0xE28F0001u,   /* ADD R0, PC, #1  */
        0xE12FFF10u,   /* BX R0           */
        0x46C046C0u,   /* two Thumb NOPs  */
    };

    GbaBus *bus = bus_create();
    assert(bus != NULL);
    assert(bus_load_rom(bus, (const uint8_t *)rom, sizeof(rom)) == 0);

    GbaCpu *cpu = cpu_create(bus);
    assert(cpu != NULL);

    cpu_step(cpu);   /* ADD */
    assert(cpu_get_reg(cpu, 0) == 0x08000009u);

    cpu_step(cpu);   /* BX */
    printf("BX after ARM: PC=0x%08X (expect 0x08000008), R0=0x%08X\n",
           cpu_get_reg(cpu, 15), cpu_get_reg(cpu, 0));
    assert(cpu_get_reg(cpu, 15) == 0x08000008u);

    /* One Thumb step: fetch 16-bit, PC += 2 */
    cpu_step(cpu);
    printf("BX after Thumb step: PC=0x%08X (expect 0x0800000A)\n",
           cpu_get_reg(cpu, 15));
    assert(cpu_get_reg(cpu, 15) == 0x0800000Au);

    cpu_destroy(cpu);
    bus_destroy(bus);
}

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

/* BX to an even address -> stay in ARM mode, PC word-aligned.
 * Proof that we stayed ARM: the MOV at 0x08000008 is a 4-byte ARM instruction
 * and executes correctly. If the CPU had slipped into Thumb, the 16-bit fetch
 * would have taken a different path and R0 would not end up as 42. */
static void test_bx_stay_arm(void) {
    static const uint32_t rom[] = {
        0xE28F0000u,   /* ADD R0, PC, #0  -> R0 = 0x08000008 */
        0xE12FFF10u,   /* BX R0           -> bit0=0 -> stay ARM, PC = 0x08000008 */
        0xE3A0002Au,   /* MOV R0, #42     (ARM instruction) */
    };

    GbaBus *bus = bus_create();
    assert(bus != NULL);
    assert(bus_load_rom(bus, (const uint8_t *)rom, sizeof(rom)) == 0);

    GbaCpu *cpu = cpu_create(bus);
    assert(cpu != NULL);

    cpu_step(cpu);   /* ADD */
    assert(cpu_get_reg(cpu, 0) == 0x08000008u);

    cpu_step(cpu);   /* BX — stays ARM */
    printf("BX stay-ARM: PC=0x%08X (expect 0x08000008)\n",
           cpu_get_reg(cpu, 15));
    assert(cpu_get_reg(cpu, 15) == 0x08000008u);

    cpu_step(cpu);   /* MOV R0, #42 (ARM) */
    printf("BX stay-ARM after MOV: R0=%u (expect 42)\n",
           cpu_get_reg(cpu, 0));
    assert(cpu_get_reg(cpu, 0) == 42u);

    cpu_destroy(cpu);
    bus_destroy(bus);
}

int main(void) {
    test_mov_b();
    test_ldr_str();
    test_mul();
    test_ldm_stm();
    test_bx();
    test_bx_stay_arm();
    test_thumb_mov_cmp();
    test_thumb_branch();
    test_halfword();
    printf("all tests passed\n");
    return 0;
}