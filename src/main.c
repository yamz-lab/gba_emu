#include <stdio.h>
#include <stdint.h>
#include <assert.h>
#include <stdlib.h>
#include "gba_bus.h"
#include "gba_cpu.h"
#include "gba_ppu.h"
#include "gba_memory.h"

static void write_ppm(const char *path, const uint16_t *fb, int w, int h) {
    FILE *f = fopen(path, "wb");
    if (!f) { perror("fopen"); return; }
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int i = 0; i < w * h; i++) {
        uint16_t c = fb[i];
        fputc((int)((c >>  0) & 0x1Fu) << 3, f);   /* R: bits 0-4  */
        fputc((int)((c >>  5) & 0x1Fu) << 3, f);   /* G: bits 5-9  */
        fputc((int)((c >> 10) & 0x1Fu) << 3, f);   /* B: bits 10-14 */
    }
    fclose(f);
}

static void test_swi_div(void) {
    static const uint32_t rom[] = {
        0xE3A0000Au,   /* MOV R0, #10 */
        0xE3A01003u,   /* MOV R1, #3  */
        0xEF060000u,   /* SWI 0x060000 (Div) */
        0xEAFFFFFEu,
    };

    GbaBus *bus = bus_create();
    GbaCpu *cpu = cpu_create(bus);
    assert(bus && cpu);
    assert(bus_load_rom(bus, (const uint8_t *)rom, sizeof(rom)) == 0);

    for (int i = 0; i < 3; i++) cpu_step(cpu);

    printf("SWI Div: R0=%u (expect 3), R1=%u (expect 1)\n",
           cpu_get_reg(cpu, 0), cpu_get_reg(cpu, 1));
    assert(cpu_get_reg(cpu, 0) == 3u);
    assert(cpu_get_reg(cpu, 1) == 1u);

    cpu_destroy(cpu);
    bus_destroy(bus);
}

static void test_swi_cpuset(void) {
    //static const uint32_t rom[] = {
    //    0xE3A00000u,        /* MOV R0, #0x02000000  -> not possible as imm */
    //    /* Better: use a literal pool. Or set registers via cpu_set_reg. */
    //    0xEF0B0000u,        /* SWI 0x0B */
    //    0xEAFFFFFEu,
    //};

    GbaBus *bus = bus_create();
    GbaCpu *cpu = cpu_create(bus);
    assert(bus && cpu);

    /* Skip the MOVs — just set registers directly, then run SWI. */
    cpu_set_reg(cpu, 0, 0x02000000u);   /* src = EWRAM */
    cpu_set_reg(cpu, 1, 0x02000100u);   /* dst = EWRAM + 0x100 */
    cpu_set_reg(cpu, 2, 0x04000004u);   /* count=4, word=1 (32-bit), fill=0 */

    bus_write32(bus, 0x02000000u, 0xDEADBEEFu);
    bus_write32(bus, 0x02000004u, 0xCAFEBABEu);

    /* Replace ROM with just the SWI + infinite loop */
    static const uint32_t swi_rom[] = {
        0xEF0B0000u,
        0xEAFFFFFEu,
    };
    bus_load_rom(bus, (const uint8_t *)swi_rom, sizeof(swi_rom));

    cpu_step(cpu);   /* SWI */

    printf("SWI CpuSet: dst[0]=0x%08X (expect DEADBEEF), dst[1]=0x%08X (expect CAFEBABE)\n",
           bus_read32(bus, 0x02000100u), bus_read32(bus, 0x02000104u));
    assert(bus_read32(bus, 0x02000100u) == 0xDEADBEEFu);
    assert(bus_read32(bus, 0x02000104u) == 0xCAFEBABEu);

    cpu_destroy(cpu);
    bus_destroy(bus);
}

static void test_swi_cpufastset(void) {
    GbaBus *bus = bus_create();
    GbaCpu *cpu = cpu_create(bus);
    assert(bus && cpu);

    static const uint32_t swi_rom[] = {
        0xEF0C0000u,   /* SWI 0x0C (CpuFastSet) */
        0xEAFFFFFEu,
    };
    bus_load_rom(bus, (const uint8_t *)swi_rom, sizeof(swi_rom));

    /* Set up: copy 8 words from EWRAM[0..32] to EWRAM[0x100..0x120] */
    cpu_set_reg(cpu, 0, 0x02000000u);   /* src */
    cpu_set_reg(cpu, 1, 0x02000100u);   /* dst */
    cpu_set_reg(cpu, 2, 8u);            /* count = 8 words, no fill */

    for (int i = 0; i < 8; i++)
        bus_write32(bus, 0x02000000u + (uint32_t)i * 4u, 0xA0000000u + (uint32_t)i);

    cpu_step(cpu);

    printf("SWI CpuFastSet: dst[0]=0x%08X (expect A0000000), dst[7]=0x%08X (expect A0000007)\n",
           bus_read32(bus, 0x02000100u), bus_read32(bus, 0x0200011Cu));
    assert(bus_read32(bus, 0x02000100u) == 0xA0000000u);
    assert(bus_read32(bus, 0x0200011Cu) == 0xA0000007u);

    cpu_destroy(cpu);
    bus_destroy(bus);
}

static void test_ppu_vcount_progress(void) {
    GbaBus *bus = bus_create();
    GbaPpu *ppu = ppu_create();
    assert(bus && ppu);

    assert(bus_read16(bus, GBA_IO_REG(GBA_REG_VCOUNT)) == 0u);

    ppu_tick(ppu, bus, 1232u * 5u);
    uint16_t vc = bus_read16(bus, GBA_IO_REG(GBA_REG_VCOUNT));
    printf("VCOUNT after 5 lines: %u (expect 5)\n", vc);
    assert(vc == 5u);

    ppu_tick(ppu, bus, 1232u * 155u);   /* 5 → 160 = VBlank starts */
    uint16_t ds = bus_read16(bus, GBA_IO_REG(GBA_REG_DISPSTAT));
    printf("DISPSTAT at VBlank: 0x%04X (expect bit 0 set)\n", ds);
    assert((ds & 1u) == 1u);

    ppu_tick(ppu, bus, 1232u * 68u);    /* 160 → 228 → 0 */
    vc = bus_read16(bus, GBA_IO_REG(GBA_REG_VCOUNT));
    ds = bus_read16(bus, GBA_IO_REG(GBA_REG_DISPSTAT));
    printf("After wrap: VCOUNT=%u (expect 0), DISPSTAT=0x%04X (expect bit 0 clear)\n",
           vc, ds);
    assert(vc == 0u);
    assert((ds & 1u) == 0u);

    ppu_destroy(ppu);
    bus_destroy(bus);
}

static void test_gba_run_frame(void) {
    /* ROM: infinite loop (B .). CPU spins while PPU ticks through the frame. */
    static const uint32_t rom[] = {
        0xEAFFFFFEu,   /* B . */
    };

    GbaBus *bus = bus_create();
    GbaPpu *ppu = ppu_create();
    assert(bus && ppu);

    assert(bus_load_rom(bus, (const uint8_t *)rom, sizeof(rom)) == 0);
    GbaCpu *cpu = cpu_create(bus);
    assert(cpu);

    /* Mode 3 red fill so the render produces something checkable */
    bus_write16(bus, GBA_IO_REG(GBA_REG_DISPCNT), 0x0403u);
    for (int i = 0; i < GBA_SCREEN_W * GBA_SCREEN_H; i++)
        bus_write16(bus, GBA_VRAM_BASE + (uint32_t)i * 2u, 0x001Fu);

    gba_run_frame(cpu, bus, ppu);

    const uint16_t *fb = ppu_framebuffer(ppu);
    uint16_t vc = bus_read16(bus, GBA_IO_REG(GBA_REG_VCOUNT));
    printf("gba_run_frame: fb[0]=0x%04X (expect 0x001F), VCOUNT=%u (expect 0)\n",
           fb[0], vc);
    assert(fb[0] == 0x001Fu);
    assert(vc == 0u);   /* ended back at start of next frame */

    cpu_destroy(cpu);
    ppu_destroy(ppu);
    bus_destroy(bus);
}

static void test_ppu_mode0_scroll(void) {
    GbaBus *bus = bus_create();
    GbaPpu *ppu = ppu_create();
    assert(bus && ppu);

    /* Tiles: tile 0 = red (0x11), tile 1 = green (0x22) */
    for (int i = 0; i < 16; i++) {
        bus_write16(bus, GBA_VRAM_BASE + (uint32_t)i * 2u,       0x1111u);
        bus_write16(bus, GBA_VRAM_BASE + (uint32_t)i * 2u + 32u, 0x2222u);
    }
    bus_write16(bus, GBA_PALETTE_BASE + 2u, 0x001Fu);   /* red   */
    bus_write16(bus, GBA_PALETTE_BASE + 4u, 0x03E0u);   /* green */

    uint32_t map = 0x06008000u;
    /* Full row of tile 1 across the top, so scrolling shifts green in */
    for (int tx = 0; tx < 32; tx++)
        bus_write16(bus, map + (uint32_t)tx * 2u, 0x0001u);
    /* Second row all tile 0 (red) */
    for (int tx = 0; tx < 32; tx++)
        bus_write16(bus, map + (32u + (uint32_t)tx) * 2u, 0x0000u);

    bus_write16(bus, GBA_IO_REG(GBA_REG_DISPCNT), 0x0100u);
    bus_write16(bus, GBA_IO_REG(GBA_REG_BG0CNT),  0x1000u);

    /* Scroll down by 8 → row 1 (red) shows at the top of the screen */
    bus_write16(bus, GBA_IO_REG(GBA_REG_BG0VOFS), 8u);

    ppu_render_frame(ppu, bus);

    const uint16_t *fb = ppu_framebuffer(ppu);
    printf("PPU mode0 scroll: fb[0,0]=0x%04X (expect 0x001F red)\n", fb[0]);
    assert(fb[0] == 0x001Fu);

    ppu_destroy(ppu);
    bus_destroy(bus);
}

static void test_ppu_mode0(void) {
    GbaBus *bus = bus_create();
    GbaPpu *ppu = ppu_create();
    assert(bus && ppu);

    /* Tile 0 = solid palette index 1 (0x11 per byte)
     * Tile 1 = solid palette index 2 (0x22 per byte)
     * VRAM ignores 8-bit writes — must use 16-bit. */
    for (int i = 0; i < 16; i++) {
        bus_write16(bus, GBA_VRAM_BASE + (uint32_t)i * 2u,       0x1111u);
        bus_write16(bus, GBA_VRAM_BASE + (uint32_t)i * 2u + 32u, 0x2222u);
    }

    bus_write16(bus, GBA_PALETTE_BASE + 0u, 0x0000u);
    bus_write16(bus, GBA_PALETTE_BASE + 2u, 0x001Fu);   /* red   */
    bus_write16(bus, GBA_PALETTE_BASE + 4u, 0x03E0u);   /* green */

    uint32_t map = 0x06008000u;
    bus_write16(bus, map + 0u, 0x0000u);   /* tile 0, no flip, bank 0 */
    bus_write16(bus, map + 2u, 0x0001u);   /* tile 1, no flip, bank 0 */

    bus_write16(bus, GBA_IO_REG(GBA_REG_DISPCNT), 0x0100u);   /* mode 0, BG0 on */
    bus_write16(bus, GBA_IO_REG(GBA_REG_BG0CNT),  0x1000u);   /* map base 16 */

    ppu_render_frame(ppu, bus);

    const uint16_t *fb = ppu_framebuffer(ppu);
    printf("PPU mode0: fb[0,0]=0x%04X (expect 0x001F), fb[8,0]=0x%04X (expect 0x03E0)\n",
           fb[0], fb[8]);
    assert(fb[0] == 0x001Fu);
    assert(fb[8] == 0x03E0u);

    write_ppm("test_mode0.ppm", fb, GBA_SCREEN_W, GBA_SCREEN_H);

    ppu_destroy(ppu);
    bus_destroy(bus);
}

static void test_ppu_mode3(void) {
    GbaBus *bus = bus_create();
    assert(bus != NULL);
    GbaPpu *ppu = ppu_create();
    assert(ppu != NULL);

    /* DISPCNT: mode 3, BG2 enable */
    bus_write16(bus, GBA_IO_REG(GBA_REG_DISPCNT), 0x0403);

    /* Fill VRAM with red (BGR555 0x001F = pure red) */
    for (int i = 0; i < GBA_SCREEN_W * GBA_SCREEN_H; i++) {
        bus_write16(bus, GBA_VRAM_BASE + (uint32_t)i * 2u, 0x001F);
    }

    ppu_render_frame(ppu, bus);

    const uint16_t *fb = ppu_framebuffer(ppu);
    printf("PPU mode3: fb[0]=0x%04X (expect 0x001F), fb[last]=0x%04X (expect 0x001F)\n",
           fb[0], fb[GBA_SCREEN_W * GBA_SCREEN_H - 1]);
    assert(fb[0] == 0x001Fu);
    assert(fb[GBA_SCREEN_W * GBA_SCREEN_H - 1] == 0x001Fu);

    write_ppm("test_mode3.ppm", fb, GBA_SCREEN_W, GBA_SCREEN_H);

    ppu_destroy(ppu);
    bus_destroy(bus);
}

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

/* 24-bit BMP: 54-byte header + BGR rows, bottom-up (BMP rows are reversed) */
static void write_bmp(const char *path, const uint16_t *fb, int w, int h) {
    FILE *f = fopen(path, "wb");
    if (!f) { perror("fopen"); return; }

    uint32_t row_size = (uint32_t)((w * 3 + 3) & ~3);   /* pad to 4 bytes */
    uint32_t pixel_size = row_size * (uint32_t)h;
    uint32_t file_size = 54u + pixel_size;

    /* File header (14 bytes) */
    uint8_t hdr[54] = {0};
    hdr[0] = 'B'; hdr[1] = 'M';
    hdr[2] = (uint8_t)(file_size      ); hdr[3] = (uint8_t)(file_size >>  8);
    hdr[4] = (uint8_t)(file_size >> 16); hdr[5] = (uint8_t)(file_size >> 24);
    hdr[10] = 54;   /* offset to pixel data */

    /* Info header (40 bytes) */
    hdr[14] = 40;
    hdr[18] = (uint8_t)(w      ); hdr[19] = (uint8_t)(w >>  8);
    hdr[20] = (uint8_t)(w >> 16); hdr[21] = (uint8_t)(w >> 24);
    hdr[22] = (uint8_t)(h      ); hdr[23] = (uint8_t)(h >>  8);
    hdr[24] = (uint8_t)(h >> 16); hdr[25] = (uint8_t)(h >> 24);
    hdr[26] = 1;    /* planes */
    hdr[28] = 24;   /* bits per pixel */

    fwrite(hdr, 1, 54, f);

    /* Pixel rows, bottom-up */
    for (int y = h - 1; y >= 0; y--) {
        uint32_t pad = row_size - (uint32_t)(w * 3);
        for (int x = 0; x < w; x++) {
            uint16_t c = fb[y * w + x];
            uint8_t r = (uint8_t)(((c >>  0) & 0x1F) << 3);
            uint8_t g = (uint8_t)(((c >>  5) & 0x1F) << 3);
            uint8_t b = (uint8_t)(((c >> 10) & 0x1F) << 3);
            fputc(b, f); fputc(g, f); fputc(r, f);   /* BMP is BGR */
        }
        for (uint32_t i = 0; i < pad; i++) fputc(0, f);
    }
    fclose(f);
}

static int run_rom(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) { perror("fopen"); return 1; }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *rom = (uint8_t *)malloc((size_t)size);
    fread(rom, 1, (size_t)size, f);
    fclose(f);

    /* --- ROM sanity check --- */
    printf("ROM loaded: %ld bytes\n", size);
    printf("  first word (should be ARM branch): 0x%08X\n",
           (unsigned)(rom[0] | (rom[1]<<8) | (rom[2]<<16) | (rom[3]<<24)));
    printf("  title: %.12s\n", (const char *)(rom + 0xA0));

    GbaBus *bus = bus_create();
    GbaPpu *ppu = ppu_create();
    bus_load_rom(bus, rom, (uint32_t)size);
    GbaCpu *cpu = cpu_create(bus);
    free(rom);

    for (int frame = 0; frame < 60; frame++) {
        gba_run_frame(cpu, bus, ppu);
        char name[64];
        if (frame % 10 == 0 || frame == 59) {
        printf("frame %2d: PC=0x%08X DISPCNT=0x%04X mode=%u\n",
               frame, cpu_get_reg(cpu, 15),
               bus_read16(bus, GBA_IO_REG(GBA_REG_DISPCNT)),
               bus_read16(bus, GBA_IO_REG(GBA_REG_DISPCNT)) & 7u);
        }
        snprintf(name, sizeof(name), "frame_%04d.bmp", frame);
        write_bmp(name, ppu_framebuffer(ppu), GBA_SCREEN_W, GBA_SCREEN_H);
    }

    printf("\nCPU state after 60 frames:\n");
    printf("  PC  = 0x%08X  (thumb=%d)\n",
            cpu_get_reg(cpu, 15), cpu_is_thumb(cpu));
    printf("  R0  = 0x%08X  R1  = 0x%08X\n",
            cpu_get_reg(cpu, 0), cpu_get_reg(cpu, 1));
    printf("  R2  = 0x%08X  R3  = 0x%08X\n",
            cpu_get_reg(cpu, 2), cpu_get_reg(cpu, 3));
    printf("  SP  = 0x%08X  LR  = 0x%08X\n",
            cpu_get_reg(cpu, 13), cpu_get_reg(cpu, 14));
    printf("  DISPCNT = 0x%04X (mode=%u)\n",
            bus_read16(bus, GBA_IO_REG(GBA_REG_DISPCNT)),
            bus_read16(bus, GBA_IO_REG(GBA_REG_DISPCNT)) & 7u);

    printf("rendered 60 frames\n");
    cpu_destroy(cpu);
    ppu_destroy(ppu);
    bus_destroy(bus);
    return 0;
}

int main(int argc, char **argv)
{
    if(argc > 1)
    {
        return run_rom(argv[1]);
    }

    test_mov_b();
    test_ldr_str();
    test_mul();
    test_ldm_stm();
    test_bx();
    test_bx_stay_arm();
    test_thumb_mov_cmp();
    test_thumb_branch();
    test_halfword();

    test_ppu_mode3();
    test_ppu_mode0();
    test_ppu_mode0_scroll();
    test_ppu_vcount_progress();
    test_gba_run_frame();

    test_swi_div();
    test_swi_cpuset();
    test_swi_cpufastset();
    
    printf("all tests passed\n");
    return 0;
}