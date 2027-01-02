#include <string.h>
#include <stdio.h>
#include "gba_cpu.h"
#include "platform.h"

typedef enum
{
    SHIFT_LSL,
    SHIFT_LSR,
    SHIFT_ASR,
    SHIFT_ROR
} ShiftType_e;

#define REG_SP 13
#define REG_LR 14
#define REG_PC 15

/* Private function declaration */
static int cond_passes(uint32_t cpsr, uint32_t cond);
static uint32_t barrel_shift(uint32_t value, ShiftType_e type, uint32_t amount,
                            int is_immediate, int old_carry, int *carry_out);
static uint32_t read_reg(GbaCpu *cpu, int n); 

static void set_flags(GbaCpu *cpu, uint32_t result, int carry, int overflow);
static void set_nz_flags(GbaCpu *cpu, uint32_t result); 
static void set_nzc_flags(GbaCpu *cpu, uint32_t result, int carry);

static void cpu_execute_arm(GbaCpu *cpu, uint32_t instr); 

static void exec_data_processing(GbaCpu *cpu, uint32_t instr);
static void exec_branch(GbaCpu *cpu, uint32_t instr);
static void exec_load_store(GbaCpu *cpu, uint32_t instr);
static void exec_block_load_store(GbaCpu *cpu, uint32_t instr);
static void exec_multiply(GbaCpu *cpu, uint32_t instr);
static void exec_bx(GbaCpu *cpu, uint32_t instr);
static void exec_swi(GbaCpu *cpu, uint32_t instr);
static void exec_halfword_transfer(GbaCpu *cpu, uint32_t instr);

static void cpu_execute_thumb(GbaCpu *cpu, uint16_t instr);

static void thumb_shift(GbaCpu *cpu, uint16_t instr); /* Format 1 */
static void thumb_add_sub(GbaCpu *cpu, uint16_t instr); /* Format 2 */
static void thumb_imm_ops(GbaCpu *cpu, uint16_t instr); /* Format 3 */
static void thumb_alu(GbaCpu *cpu, uint16_t instr); /* Format 4 */
static void thumb_hi_reg_bx(GbaCpu *cpu, uint16_t instr); /* Format 5 */
static void thumb_pc_load(GbaCpu *cpu, uint16_t instr); /* Format 6 */
static void thumb_load_store_reg(GbaCpu *cpu, uint16_t instr); /* Format 7 & 8 */
static void thumb_load_store_imm(GbaCpu *cpu, uint16_t instr); /* Format 9 */
static void thumb_load_store_half(GbaCpu *cpu, uint16_t instr); /* Format 10 */ 
static void thumb_sp_load_store(GbaCpu *cpu, uint16_t instr); /* Format 11 */
static void thumb_load_addr(GbaCpu *cpu, uint16_t instr); /* Format 12 */ 
static void thumb_add_sp(GbaCpu *cpu, uint16_t instr); /* Format 13 */
static void thumb_push_pop(GbaCpu *cpu, uint16_t instr); /* Format 14 */
static void thumb_ldm_stm(GbaCpu *cpu, uint16_t instr); /* Format 15 */
static void thumb_cond_branch(GbaCpu *cpu, uint16_t instr); /* Format 16 */
static void thumb_swi(GbaCpu *cpu, uint16_t instr); /* Format 17 */
static void thumb_branch(GbaCpu *cpu, uint16_t instr); /* Format 18 */
static void thumb_bl(GbaCpu *cpu, uint16_t instr); /* Format 19 */

static void swi_div(GbaCpu *cpu);
static void swi_cpuset(GbaCpu *cpu);
static void swi_cpufastset(GbaCpu *cpu);
static void swi_halt(GbaCpu *cpu);
static void swi_vblank_intr_wait(GbaCpu *cpu);

struct GbaCpu {
    GbaBus  *bus;
    uint32_t reg[16];
    uint32_t cpsr;
    uint32_t spsr;
    uint8_t  thumb;     /* 0 = ARM, 1 = Thumb */
    uint64_t cycles;
};

int cpu_is_thumb(const GbaCpu *cpu) { return cpu->thumb; }

GbaCpu *cpu_create(GbaBus *bus) 
{
    GbaCpu *cpu = (GbaCpu *)platform_alloc(sizeof(*cpu));
    if (!cpu) 
    {
        return NULL;
    }
    cpu->bus = bus;
    cpu_reset(cpu);
    return cpu;
}

void cpu_destroy(GbaCpu *cpu) 
{
    platform_free(cpu);
}

void cpu_reset(GbaCpu *cpu) 
{
    memset(cpu->reg, 0, sizeof(cpu->reg));
    cpu->cpsr   = 0x0000001F;   /* System mode, ARM state */
    cpu->spsr   = 0;
    cpu->thumb  = 0;
    cpu->cycles = 0;
    /* For now start at ROM entry. Real GBA would boot via BIOS reset vector. */
    cpu->reg[REG_PC] = 0x08000000;
}

uint32_t cpu_get_reg(const GbaCpu *cpu, int n)
{ 
    return cpu->reg[n & 15]; 
}

void cpu_set_reg(GbaCpu *cpu, int n, uint32_t v) 
{
    cpu->reg[n & 15] = v; 
}

/* Fetch helpers. PC is bumped as a side effect, matching ARM pipeline behavior
 * closely enough for first tests. Real pipeline quirks (PC+8 reads) come later. */
static uint32_t cpu_fetch32(GbaCpu *cpu) 
{
    uint32_t pc = cpu->reg[REG_PC];
    uint32_t instr = bus_read32(cpu->bus, pc);
    cpu->reg[REG_PC] = pc + 4;
    cpu->cycles += 1;
    return instr;
}

static uint16_t cpu_fetch16(GbaCpu *cpu) 
{
    uint32_t pc = cpu->reg[REG_PC];
    uint16_t instr = bus_read16(cpu->bus, pc);
    cpu->reg[REG_PC] = pc + 2;
    cpu->cycles += 1;
    return instr;
}

void cpu_step(GbaCpu *cpu) 
{
    if (cpu->thumb) 
    {
        uint16_t instr = cpu_fetch16(cpu);
        cpu_execute_thumb(cpu, instr);
    } 
    else
    {
        uint32_t instr = cpu_fetch32(cpu);
        uint32_t cond = instr >> 28;
        /* Checks condition flag for cond */
        if (cond_passes(cpu->cpsr, cond)) {
            cpu_execute_arm(cpu, instr);
        }
        /* TODO: condition flags for cond != AL */
    }
}

/* Decode: Verify full instruction path. */
static void cpu_execute_arm(GbaCpu *cpu, uint32_t instr) 
{
    switch ((instr >> 26) & 3u) 
    {
    case 0:   /* bits 27-26 = 00 */
        if (((instr & 0x0FC00000u) == 0x00000000u)
            && ((instr & 0x000000F0u) == 0x00000090u))
        {
            exec_multiply(cpu, instr);
        }
        else if ((instr & 0x0FFFFFF0u) == 0x012FFF10u)
        {
            exec_bx(cpu, instr);
        }
        else if ((instr & 0x0E000090u) == 0x00000090u)
        {
            exec_halfword_transfer(cpu, instr);
        }
        else
        {
            exec_data_processing(cpu, instr);
        }
        break;

    case 1:   /* bits 27-26 = 01 — single data transfer */
        exec_load_store(cpu, instr);
        break;

    case 2:   /* bits 27-26 = 10 */
        if ((instr >> 25) & 1u)
            exec_branch(cpu, instr);          /* bits 27-25 = 101 */
        else
            exec_block_load_store(cpu, instr); /* bits 27-25 = 100 */
        break;

    case 3:   /* bits 27-26 = 11 */
        if ((instr & 0x0F000000u) == 0x0F000000u)
            exec_swi(cpu, instr);              /* bits 27-24 = 1111 */
        /* else: coprocessor / undefined — TODO */
        break;
    }
}

static void exec_data_processing(GbaCpu *cpu, uint32_t instr) 
{
    uint32_t opcode = (instr >> 21) & 0xFu;
    uint32_t S      = (instr >> 20) & 1u;
    uint32_t rn     = read_reg(cpu, (instr >> 16) & 0xFu);
    uint32_t rd_idx = (instr >> 12) & 0xFu;
    int old_c = (int)((cpu->cpsr >> 29) & 1u);
    int old_v = (int)((cpu->cpsr >> 28) & 1u);
    int c_out = old_c;
    int v_out = old_v;
    uint32_t op2;

    if ((instr >> 25) & 1u) {
        uint32_t imm8   = instr & 0xFFu;
        uint32_t rotate = ((instr >> 8) & 0xFu) * 2u;
        if (rotate == 0) {
            op2 = imm8;
        } else {
            op2 = (imm8 >> rotate) | (imm8 << (32u - rotate));
            c_out = (int)((op2 >> 31) & 1u);
        }
    } else {
        uint32_t rm = read_reg(cpu, instr & 0xFu);
        ShiftType_e type = (ShiftType_e)((instr >> 5) & 3u);
        uint32_t amount;
        int is_imm;
        if ((instr >> 4) & 1u) {
            amount = read_reg(cpu, (instr >> 8) & 0xFu) & 0xFFu;
            is_imm = 0;
        } else {
            amount = (instr >> 7) & 0x1Fu;
            is_imm = 1;
        }
        op2 = barrel_shift(rm, type, amount, is_imm, old_c, &c_out);
    }

    uint32_t result = 0;
    int write_rd = 1;

    switch (opcode) {
    case 0x0: result = rn & op2; break;             /* AND */
    case 0x1: result = rn ^ op2; break;             /* EOR */
    case 0x2: {                                     /* SUB */
        uint64_t s = (uint64_t)rn + (uint64_t)(~op2) + 1u;
        result = (uint32_t)s;
        c_out = (int)((s >> 32) & 1u);
        v_out = (int)(((rn ^ op2) & (rn ^ result)) >> 31) & 1;
        break;
    }
    case 0x3: {                                     /* RSB */
        uint64_t s = (uint64_t)op2 + (uint64_t)(~rn) + 1u;
        result = (uint32_t)s;
        c_out = (int)((s >> 32) & 1u);
        v_out = (int)(((rn ^ op2) & (op2 ^ result)) >> 31) & 1;
        break;
    }
    case 0x4: {                                     /* ADD */
        uint64_t s = (uint64_t)rn + (uint64_t)op2;
        result = (uint32_t)s;
        c_out = (int)((s >> 32) & 1u);
        v_out = (int)((~(rn ^ op2) & (rn ^ result)) >> 31) & 1;
        break;
    }
    case 0x5: {                                     /* ADC */
        uint64_t s = (uint64_t)rn + (uint64_t)op2 + (uint64_t)old_c;
        result = (uint32_t)s;
        c_out = (int)((s >> 32) & 1u);
        v_out = (int)((~(rn ^ op2) & (rn ^ result)) >> 31) & 1;
        break;
    }
    case 0x6: {                                     /* SBC */
        uint64_t s = (uint64_t)rn + (uint64_t)(~op2) + (uint64_t)old_c;
        result = (uint32_t)s;
        c_out = (int)((s >> 32) & 1u);
        v_out = (int)(((rn ^ op2) & (rn ^ result)) >> 31) & 1;
        break;
    }
    case 0x7: {                                     /* RSC */
        uint64_t s = (uint64_t)op2 + (uint64_t)(~rn) + (uint64_t)old_c;
        result = (uint32_t)s;
        c_out = (int)((s >> 32) & 1u);
        v_out = (int)(((rn ^ op2) & (op2 ^ result)) >> 31) & 1;
        break;
    }
    case 0x8: result = rn & op2; write_rd = 0; break;   /* TST */
    case 0x9: result = rn ^ op2; write_rd = 0; break;   /* TEQ */
    case 0xA: {                                         /* CMP */
        uint64_t s = (uint64_t)rn + (uint64_t)(~op2) + 1u;
        result = (uint32_t)s;
        c_out = (int)((s >> 32) & 1u);
        v_out = (int)(((rn ^ op2) & (rn ^ result)) >> 31) & 1;
        write_rd = 0;
        break;
    }
    case 0xB: {                                         /* CMN */
        uint64_t s = (uint64_t)rn + (uint64_t)op2;
        result = (uint32_t)s;
        c_out = (int)((s >> 32) & 1u);
        v_out = (int)((~(rn ^ op2) & (rn ^ result)) >> 31) & 1;
        write_rd = 0;
        break;
    }
    case 0xC: result = rn | op2; break;                 /* ORR */
    case 0xD: result = op2;      break;                 /* MOV */
    case 0xE: result = rn & ~op2; break;                /* BIC */
    case 0xF: result = ~op2;     break;                 /* MVN */
    }

    if (write_rd) {
        cpu->reg[rd_idx] = result;
    }
    if (S) {
        set_flags(cpu, result, c_out, v_out);
    }
}

static void exec_branch(GbaCpu *cpu, uint32_t instr) 
{
    uint32_t L  = (instr >> 24) & 1u;          /* BL? */
    uint32_t off = instr & 0x00FFFFFFu;
    if (off & 0x00800000u) off |= 0xFF000000u; /* sign-extend */
    int32_t byte_off = (int32_t)off * 4;

    if (L) {
        cpu->reg[14] = cpu->reg[15];           /* LR = instr_addr + 4 */
    }
    /* After fetch, PC = instr_addr + 4.
     * ARM target = instr_addr + 8 + byte_off = PC + 4 + byte_off. */
    cpu->reg[15] += 4u + (uint32_t)byte_off;
}

static void exec_load_store(GbaCpu *cpu, uint32_t instr) 
{
    uint32_t I = (instr >> 25) & 1u;   /* register offset? */
    uint32_t P = (instr >> 24) & 1u;   /* pre/post index   */
    uint32_t U = (instr >> 23) & 1u;   /* up/down          */
    uint32_t B = (instr >> 22) & 1u;   /* byte/word        */
    uint32_t W = (instr >> 21) & 1u;   /* write-back       */
    uint32_t L = (instr >> 20) & 1u;   /* load/store       */
    uint32_t rn_idx = (instr >> 16) & 0xFu;
    uint32_t rd_idx = (instr >> 12) & 0xFu;

    uint32_t rn = read_reg(cpu, rn_idx);
    uint32_t offset;

    if (I == 0) {
        offset = instr & 0xFFFu;
    } else {
        uint32_t rm = read_reg(cpu, instr & 0xFu);
        ShiftType_e type = (ShiftType_e)((instr >> 5) & 3u);
        uint32_t amount = (instr >> 7) & 0x1Fu;
        int dummy;
        offset = barrel_shift(rm, type, amount, 1,
                              (int)((cpu->cpsr >> 29) & 1u), &dummy);
    }

    uint32_t base = U ? (rn + offset) : (rn - offset);
    uint32_t addr = P ? base : rn;

    if (L) {
        uint32_t val = B ? (uint32_t)bus_read8(cpu->bus, addr)
                         : bus_read32(cpu->bus, addr);
        cpu->reg[rd_idx] = val;
    } else {
        uint32_t val = read_reg(cpu, rd_idx);
        if (B) bus_write8(cpu->bus, addr, (uint8_t)val);
        else   bus_write32(cpu->bus, addr, val);
    }

    if (!P || W) {
        cpu->reg[rn_idx] = base;
    }
}

static void exec_block_load_store(GbaCpu *cpu, uint32_t instr) 
{
    uint32_t P = (instr >> 24) & 1u;
    uint32_t U = (instr >> 23) & 1u;
    uint32_t S = (instr >> 22) & 1u;   /* PSR / force user — TODO */
    uint32_t W = (instr >> 21) & 1u;
    uint32_t L = (instr >> 20) & 1u;
    uint32_t rn_idx = (instr >> 16) & 0xFu;
    uint32_t reglist = instr & 0xFFFFu;

    (void)S;   /* TODO */

    uint32_t count = 0;
    for (int i = 0; i < 16; i++)
        if (reglist & (1u << i)) count++;
    if (count == 0) return;   /* unpredictable */

    uint32_t rn = read_reg(cpu, rn_idx);
    uint32_t addr;

    if (U) addr = P ? (rn + 4)              : rn;
    else   addr = P ? (rn - 4u * count)     : (rn - 4u * count + 4u);

    if (L) {
        for (int i = 0; i < 16; i++) {
            if (reglist & (1u << i)) {
                cpu->reg[i] = bus_read32(cpu->bus, addr);
                addr += 4u;
            }
        }
    } else {
        for (int i = 0; i < 16; i++) {
            if (reglist & (1u << i)) {
                uint32_t v = read_reg(cpu, i);
                bus_write32(cpu->bus, addr, v);
                addr += 4u;
            }
        }
    }

    if (W) {
        cpu->reg[rn_idx] = U ? (rn + 4u * count) : (rn - 4u * count);
    }
}

static void exec_multiply(GbaCpu *cpu, uint32_t instr) 
{
    uint32_t A      = (instr >> 21) & 1u;    /* accumulate */
    uint32_t S      = (instr >> 20) & 1u;    /* set flags  */
    uint32_t rd_idx = (instr >> 16) & 0xFu;
    uint32_t rn_idx = (instr >> 12) & 0xFu;
    uint32_t rs_idx = (instr >> 8)  & 0xFu;
    uint32_t rm_idx = instr & 0xFu;

    uint32_t rm = read_reg(cpu, rm_idx);
    uint32_t rs = read_reg(cpu, rs_idx);

    uint32_t result = rm * rs;
    if (A) result += read_reg(cpu, rn_idx);

    cpu->reg[rd_idx] = result;

    if (S) {
        /* On ARM7TDMI, MUL updates N and Z; C and V are unchanged. */
        cpu->cpsr &= 0x3FFFFFFFu;             /* clear N, Z */
        if (result & 0x80000000u) cpu->cpsr |= 0x80000000u;
        if (result == 0u)         cpu->cpsr |= 0x40000000u;
    }
}

static void exec_bx(GbaCpu *cpu, uint32_t instr) 
{
    uint32_t rn = instr & 0xFu;
    uint32_t target = read_reg(cpu, rn);

    if (target & 1u) 
    {
        cpu->thumb     = 1;
        cpu->reg[15]   = target & ~1u;    /* clear bit 0 */
    } 
    else 
    {
        cpu->thumb     = 0;
        cpu->reg[15]   = target & ~3u;    /* word-align */
    }
}

static void exec_halfword_transfer(GbaCpu *cpu, uint32_t instr)
{
    uint32_t P      = (instr >> 24) & 1u;
    uint32_t U      = (instr >> 23) & 1u;
    uint32_t I      = (instr >> 22) & 1u;
    uint32_t W      = (instr >> 21) & 1u;
    uint32_t L      = (instr >> 20) & 1u;
    uint32_t rn_idx = (instr >> 16) & 0xFu;
    uint32_t rd_idx = (instr >> 12) & 0xFu;
    uint32_t S      = (instr >> 6)  & 1u;
    uint32_t H      = (instr >> 5)  & 1u;

    /* S=0, H=0 is SWP/SWPB — not implemented yet */
    if (S == 0 && H == 0) 
    {
        return;   /* TODO: SWP */
    }

    uint32_t rn = read_reg(cpu, rn_idx);
    uint32_t offset;
    if (I) 
    {
        /* immediate: 8-bit offset split across bits 11-8 (hi) and 3-0 (lo) */
        offset = (((instr >> 8) & 0xFu) << 4) | (instr & 0xFu);
    } 
    else 
    {
        offset = read_reg(cpu, instr & 0xFu);   /* register offset, no shift */
    }

    //uint32_t base = U ? (rn + offset) : (rn - offset);
    //uint32_t addr = P ? base : rn;
    uint32_t base, addr;

    if(U)
    {
        base = (rn + offset);
    }
    else
    {
        base = (rn - offset);
    }

    if(P)
    {
        addr = base;
    }
    else
    {
        addr = rn;
    }

    if (L) 
    {
        uint32_t val;
        if (H) 
        {
            val = bus_read16(cpu->bus, addr);
            if (S) val = (uint32_t)(int32_t)(int16_t)val;   /* LDRSH */
        } 
        else 
        {
            val = (uint32_t)bus_read8(cpu->bus, addr);
            if (S) val = (uint32_t)(int32_t)(int8_t)val;    /* LDRSB */
        }
        cpu->reg[rd_idx] = val;   /* TODO: rd==15 is a branch */
    } 
    else 
    {
        /* STRH (S must be 0, H must be 1) */
        bus_write16(cpu->bus, addr, (uint16_t)read_reg(cpu, rd_idx));
    }

    if (!P || W) 
    {
        cpu->reg[rn_idx] = base;   /* write-back */
    }
}

/* Add BIOS support functions */
static void exec_swi(GbaCpu *cpu, uint32_t instr) 
{
    uint32_t num = cpu->thumb
                 ? (instr & 0xFFu)
                 : ((instr >> 16) & 0xFFu);

    switch (num) 
    {
    case 0x02: 
        swi_halt(cpu);              
        break;
    case 0x05: 
        swi_vblank_intr_wait(cpu);  
        break;
    case 0x06: 
        swi_div(cpu);               
        break;
    case 0x0B: 
        swi_cpuset(cpu);            
        break;
    case 0x0C: 
        swi_cpufastset(cpu);        
        break;
    default:
        fprintf(stderr, "unimplemented SWI 0x%02X at PC=0x%08X (thumb=%d)\n",
            num, cpu->reg[15] - (cpu->thumb ? 2u : 4u), cpu->thumb);
        cpu->reg[15] -= cpu->thumb ? 2u : 4u;   /* halt on unknown SWI */
        break;
    }    
}

static void cpu_execute_thumb(GbaCpu *cpu, uint16_t instr) 
{
    uint16_t top = instr >> 13;   /* bits 15-13: 0..7 */

    switch (top) 
    {
    case 0:   /* 000 — formats 1 and 2 */
        if ((instr & 0x1800u) == 0x1800u)
            thumb_add_sub(cpu, instr);      /* format 2 */
        else
            thumb_shift(cpu, instr);         /* format 1 */
        return;

    case 1:   /* 001 — format 3 */
        thumb_imm_ops(cpu, instr);
        return;

    case 2:   /* 010 */
        if ((instr & 0xFC00u) == 0x4000u)
            thumb_alu(cpu, instr);           /* format 4 */
        else if ((instr & 0xFC00u) == 0x4400u)
            thumb_hi_reg_bx(cpu, instr);     /* format 5 */ 
        else if ((instr & 0xF800u) == 0x4800u)
            thumb_pc_load(cpu, instr);       /* format 6 */ 
        else
            thumb_load_store_reg(cpu, instr); /* formats 7/8 */
        return;

    case 3:   /* 011 — format 9 */
        thumb_load_store_imm(cpu, instr);
        return;

    case 4:   /* 100 — formats 10 and 11 */
        if ((instr & 0x1000u) == 0x1000u)
            thumb_sp_load_store(cpu, instr);   /* format 11 */
        else
            thumb_load_store_half(cpu, instr); /* format 10 */
        return;

    case 5:   /* 101 — formats 12 and 13 */
        if ((instr & 0xF000u) == 0xA000u)
            thumb_load_addr(cpu, instr);     /* format 12 */
        else
            thumb_add_sp(cpu, instr);        /* format 13 */
        return;

    case 6:   /* 110 — formats 14, 15, 16, 17 */
        if ((instr & 0xFE00u) == 0xB400u || (instr & 0xFE00u) == 0xBC00u)
            thumb_push_pop(cpu, instr);      /* format 14 */
        else if ((instr & 0xF000u) == 0xC000u)
            thumb_ldm_stm(cpu, instr);       /* format 15 */
        else if ((instr & 0xF000u) == 0xD000u)
            thumb_cond_branch(cpu, instr);   /* format 16 */
        else
            thumb_swi(cpu, instr);           /* format 17 (0xDF) */
        return;

    case 7:   /* 111 — formats 18 and 19 */
        if ((instr & 0xF800u) == 0xE000u)
            thumb_branch(cpu, instr);        /* format 18 */
        else
            thumb_bl(cpu, instr);            /* format 19 */
        return;
    }
}

static uint32_t thumb_add(uint32_t a, uint32_t b, int carry_in,
                          int *c_out, int *v_out) {
    uint64_t s = (uint64_t)a + (uint64_t)b + (uint64_t)carry_in;
    *c_out = (int)((s >> 32) & 1u);
    *v_out = (int)((~(a ^ b) & (a ^ (uint32_t)s)) >> 31) & 1;
    return (uint32_t)s;
}

static uint32_t thumb_sub(uint32_t a, uint32_t b, int carry_in,
                          int *c_out, int *v_out) {
    uint64_t s = (uint64_t)a + (uint64_t)(~b) + (uint64_t)carry_in;
    *c_out = (int)((s >> 32) & 1u);
    *v_out = (int)(((a ^ b) & (a ^ (uint32_t)s)) >> 31) & 1;
    return (uint32_t)s;
}

static uint32_t popcount8(uint32_t v) {
    uint32_t c = 0;
    while (v) { c += v & 1u; v >>= 1; }
    return c;
}

/* ---------- Format 1: move shifted register ---------- */

static void thumb_shift(GbaCpu *cpu, uint16_t instr) 
{
    uint32_t op      = (instr >> 11) & 3u;   /* 0=LSL 1=LSR 2=ASR */
    uint32_t offset5 = (instr >> 6) & 0x1Fu;
    uint32_t rs      = (instr >> 3) & 7u;
    uint32_t rd      = instr & 7u;
    int old_c = (int)((cpu->cpsr >> 29) & 1u);
    int c;

    uint32_t result = barrel_shift(cpu->reg[rs], (ShiftType_e)op, offset5,
                                   1, old_c, &c);
    cpu->reg[rd] = result;
    set_nzc_flags(cpu, result, c);
}

/* ---------- Format 2: add/subtract ---------- */

static void thumb_add_sub(GbaCpu *cpu, uint16_t instr) 
{
    uint32_t I        = (instr >> 10) & 1u;
    uint32_t op       = (instr >> 9) & 1u;   /* 0=ADD 1=SUB */
    uint32_t rn_off   = (instr >> 6) & 7u;
    uint32_t rs       = (instr >> 3) & 7u;
    uint32_t rd       = instr & 7u;

    uint32_t a = cpu->reg[rs];
    uint32_t b = I ? rn_off : cpu->reg[rn_off];
    int c, v;
    uint32_t result = op ? thumb_sub(a, b, 1, &c, &v)
                         : thumb_add(a, b, 0, &c, &v);

    cpu->reg[rd] = result;
    set_flags(cpu, result, c, v);
}

/* ---------- Format 3: move/compare/add/subtract immediate ---------- */

static void thumb_imm_ops(GbaCpu *cpu, uint16_t instr) 
{
    uint32_t op  = (instr >> 11) & 3u;   /* 0=MOV 1=CMP 2=ADD 3=SUB */
    uint32_t rd  = (instr >> 8) & 7u;
    uint32_t imm = instr & 0xFFu;
    int c, v;
    uint32_t result;

    switch (op) {
    case 0:  /* MOV */
        cpu->reg[rd] = imm;
        set_nz_flags(cpu, imm);
        break;
    case 1:  /* CMP */
        result = thumb_sub(cpu->reg[rd], imm, 1, &c, &v);
        set_flags(cpu, result, c, v);
        break;
    case 2:  /* ADD */
        result = thumb_add(cpu->reg[rd], imm, 0, &c, &v);
        cpu->reg[rd] = result;
        set_flags(cpu, result, c, v);
        break;
    case 3:  /* SUB */
        result = thumb_sub(cpu->reg[rd], imm, 1, &c, &v);
        cpu->reg[rd] = result;
        set_flags(cpu, result, c, v);
        break;
    }
}

/* ---------- Format 4: ALU operations ---------- */

static void thumb_alu(GbaCpu *cpu, uint16_t instr) 
{
    uint32_t op = (instr >> 6) & 0xFu;
    uint32_t rs = (instr >> 3) & 7u;
    uint32_t rd = instr & 7u;
    uint32_t a = cpu->reg[rd];
    uint32_t b = cpu->reg[rs];
    int old_c = (int)((cpu->cpsr >> 29) & 1u);
    int c = old_c, v = 0;
    uint32_t result = 0;
    int write_rd = 1;

    switch (op) {
    case 0x0: result = a & b; set_nz_flags(cpu, result); break;             /* AND */
    case 0x1: result = a ^ b; set_nz_flags(cpu, result); break;             /* EOR */
    case 0x2: result = barrel_shift(a, SHIFT_LSL, b & 0xFFu, 0, old_c, &c);
              set_nzc_flags(cpu, result, c); break;                         /* LSL */
    case 0x3: result = barrel_shift(a, SHIFT_LSR, b & 0xFFu, 0, old_c, &c);
              set_nzc_flags(cpu, result, c); break;                         /* LSR */
    case 0x4: result = barrel_shift(a, SHIFT_ASR, b & 0xFFu, 0, old_c, &c);
              set_nzc_flags(cpu, result, c); break;                         /* ASR */
    case 0x5: result = thumb_add(a, b, old_c, &c, &v);
              set_flags(cpu, result, c, v); break;                          /* ADC */
    case 0x6: result = thumb_sub(a, b, old_c, &c, &v);
              set_flags(cpu, result, c, v); break;                          /* SBC */
    case 0x7: result = barrel_shift(a, SHIFT_ROR, b & 0xFFu, 0, old_c, &c);
              set_nzc_flags(cpu, result, c); break;                         /* ROR */
    case 0x8: result = a & b; set_nz_flags(cpu, result); write_rd = 0; break; /* TST */
    case 0x9: result = thumb_sub(0, b, 1, &c, &v);
              set_flags(cpu, result, c, v); break;                          /* NEG */
    case 0xA: result = thumb_sub(a, b, 1, &c, &v);
              set_flags(cpu, result, c, v); write_rd = 0; break;            /* CMP */
    case 0xB: result = thumb_add(a, b, 0, &c, &v);
              set_flags(cpu, result, c, v); write_rd = 0; break;            /* CMN */
    case 0xC: result = a | b; set_nz_flags(cpu, result); break;             /* ORR */
    case 0xD: result = a * b; set_nz_flags(cpu, result); break;             /* MUL */
    case 0xE: result = a & ~b; set_nz_flags(cpu, result); break;            /* BIC */
    case 0xF: result = ~b; set_nz_flags(cpu, result); break;                /* MVN */
    }

    if (write_rd) cpu->reg[rd] = result;
}

/* ---------- Format 5: hi register ops / BX ---------- */

static void thumb_hi_reg_bx(GbaCpu *cpu, uint16_t instr) 
{
    uint32_t op = (instr >> 8) & 3u;
    uint32_t H1 = (instr >> 7) & 1u;
    uint32_t H2 = (instr >> 6) & 1u;
    uint32_t rs = (H2 << 3) | ((instr >> 3) & 7u);
    uint32_t rd = (H1 << 3) | (instr & 7u);

    switch (op) {
    case 0:  /* ADD */
        cpu->reg[rd] += read_reg(cpu, rs);
        break;
    case 1:  /* CMP */
        {
            int c, v;
            uint32_t result = thumb_sub(read_reg(cpu, rd), read_reg(cpu, rs), 1, &c, &v);
            set_flags(cpu, result, c, v);
        }
        break;
    case 2:  /* MOV */
        cpu->reg[rd] = read_reg(cpu, rs);
        break;
    case 3:  /* BX */
        {
            uint32_t target = read_reg(cpu, rs);
            if (target & 1u) {
                cpu->thumb     = 1u;
                cpu->reg[15]   = target & ~1u;
            } else {
                cpu->thumb     = 0u;
                cpu->reg[15]   = target & ~3u;
            }
        }
        break;
    }
}

/* ---------- Format 6: PC-relative load ---------- */

static void thumb_pc_load(GbaCpu *cpu, uint16_t instr) 
{
    uint32_t rd      = (instr >> 8) & 7u;
    uint32_t offset8 = instr & 0xFFu;
    uint32_t addr    = (read_reg(cpu, 15) & ~3u) + (offset8 << 2);
    cpu->reg[rd] = bus_read32(cpu->bus, addr);
}

/* ---------- Formats 7 & 8: load/store with register offset ---------- */

static void thumb_load_store_reg(GbaCpu *cpu, uint16_t instr) 
{
    uint32_t b11 = (instr >> 11) & 1u;
    uint32_t b10 = (instr >> 10) & 1u;
    uint32_t b9  = (instr >> 9) & 1u;
    uint32_t ro  = (instr >> 6) & 7u;
    uint32_t rb  = (instr >> 3) & 7u;
    uint32_t rd  = instr & 7u;
    uint32_t addr = cpu->reg[rb] + cpu->reg[ro];

    if (b9 == 0) 
    {
        /* Format 7: LDR/STR/LDRB/STRB */
        uint32_t L = b11, B = b10;
        if (L) 
        {
            if (B) 
                cpu->reg[rd] = bus_read8(cpu->bus, addr);
            else   
                cpu->reg[rd] = bus_read32(cpu->bus, addr);
        } 
        else 
        {
            if (B) 
                bus_write8(cpu->bus, addr, (uint8_t)cpu->reg[rd]);
            else   
                bus_write32(cpu->bus, addr, cpu->reg[rd]);
        }
    } 
    else 
    {
        /* Format 8: STRH/LDRSB/LDRH/LDRSH */
        uint32_t H = b11, S = b10;
        if (H == 0 && S == 0) 
        {
            bus_write16(cpu->bus, addr, (uint16_t)cpu->reg[rd]);
        } 
        else if (H == 0 && S == 1) 
        {
            cpu->reg[rd] = (uint32_t)(int32_t)(int8_t)bus_read8(cpu->bus, addr);
        } 
        else if (H == 1 && S == 0) 
        {
            cpu->reg[rd] = bus_read16(cpu->bus, addr);
        } 
        else 
        {
            cpu->reg[rd] = (uint32_t)(int32_t)(int16_t)bus_read16(cpu->bus, addr);
        }
    }
}

/* ---------- Format 9: load/store with immediate offset ---------- */

static void thumb_load_store_imm(GbaCpu *cpu, uint16_t instr) 
{
    uint32_t B       = (instr >> 12) & 1u;
    uint32_t L       = (instr >> 11) & 1u;
    uint32_t offset5 = (instr >> 6) & 0x1Fu;
    uint32_t rb      = (instr >> 3) & 7u;
    uint32_t rd      = instr & 7u;
    uint32_t offset  = B ? offset5 : (offset5 << 2);
    uint32_t addr    = cpu->reg[rb] + offset;

    if (L) {
        if (B) cpu->reg[rd] = bus_read8(cpu->bus, addr);
        else   cpu->reg[rd] = bus_read32(cpu->bus, addr);
    } else {
        if (B) bus_write8(cpu->bus, addr, (uint8_t)cpu->reg[rd]);
        else   bus_write32(cpu->bus, addr, cpu->reg[rd]);
    }
}

/* ---------- Format 10: load/store halfword ---------- */

static void thumb_load_store_half(GbaCpu *cpu, uint16_t instr) 
{
    uint32_t L       = (instr >> 11) & 1u;
    uint32_t offset5 = (instr >> 6) & 0x1Fu;
    uint32_t rb      = (instr >> 3) & 7u;
    uint32_t rd      = instr & 7u;
    uint32_t addr    = cpu->reg[rb] + (offset5 << 1);

    if (L) 
    {
        cpu->reg[rd] = bus_read16(cpu->bus, addr);
    }
    else   
    {
        bus_write16(cpu->bus, addr, (uint16_t)cpu->reg[rd]);
    }
}

/* ---------- Format 11: SP-relative load/store ---------- */

static void thumb_sp_load_store(GbaCpu *cpu, uint16_t instr) 
{
    uint32_t L       = (instr >> 11) & 1u;
    uint32_t rd      = (instr >> 8) & 7u;
    uint32_t offset8 = instr & 0xFFu;
    uint32_t addr    = cpu->reg[13] + (offset8 << 2);

    if (L)
    { 
        cpu->reg[rd] = bus_read32(cpu->bus, addr);
    }
    else
    {
        bus_write32(cpu->bus, addr, cpu->reg[rd]);
    }
}

/* ---------- Format 12: load address ---------- */

static void thumb_load_addr(GbaCpu *cpu, uint16_t instr) 
{
    uint32_t SP      = (instr >> 11) & 1u;
    uint32_t rd      = (instr >> 8) & 7u;
    uint32_t offset8 = instr & 0xFFu;
    //uint32_t base    = SP ? cpu->reg[13] : (read_reg(cpu, 15) & ~3u);
    uint32_t base;

    if(SP)
    {
        base = cpu->reg[13];
    }
    else
    {
        base = (read_reg(cpu, 15) & ~3u);
    }

    cpu->reg[rd] = base + (offset8 << 2);
}

/* ---------- Format 13: add offset to SP ---------- */

static void thumb_add_sp(GbaCpu *cpu, uint16_t instr) 
{
    uint32_t S       = (instr >> 7) & 1u;
    uint32_t offset7 = instr & 0x7Fu;
    uint32_t delta   = offset7 << 2;

    if (S) 
    {
        cpu->reg[13] -= delta;
    }
    else
    {   
        cpu->reg[13] += delta;
    }
}

/* ---------- Format 14: push/pop registers ---------- */

static void thumb_push_pop(GbaCpu *cpu, uint16_t instr) 
{
    uint32_t L       = (instr >> 11) & 1u;   /* 0=PUSH 1=POP */
    uint32_t R       = (instr >> 8) & 1u;    /* LR for PUSH, PC for POP */
    uint32_t reglist = instr & 0xFFu;

    if (L == 0) 
    {
        /* PUSH */
        uint32_t count = popcount8(reglist) + R;
        cpu->reg[13] -= count * 4u;
        uint32_t addr = cpu->reg[13];
        for (int i = 0; i < 8; i++) 
        {
            if (reglist & (1u << i)) 
            {
                bus_write32(cpu->bus, addr, cpu->reg[i]);
                addr += 4u;
            }
        }
        if (R) bus_write32(cpu->bus, addr, cpu->reg[14]);
    } 
    else 
    {
        /* POP */
        uint32_t addr = cpu->reg[13];
        for (int i = 0; i < 8; i++) 
        {
            if (reglist & (1u << i)) 
            {
                cpu->reg[i] = bus_read32(cpu->bus, addr);
                addr += 4u;
            }
        }
        if (R) 
        {
            cpu->reg[15] = bus_read32(cpu->bus, addr) & ~1u;
            addr += 4u;
        }
        cpu->reg[13] = addr;
    }
}

/* ---------- Format 15: multiple load/store ---------- */

static void thumb_ldm_stm(GbaCpu *cpu, uint16_t instr) 
{
    uint32_t L       = (instr >> 11) & 1u;
    uint32_t rb      = (instr >> 8) & 7u;
    uint32_t reglist = instr & 0xFFu;
    uint32_t addr    = cpu->reg[rb];

    if (L) 
    {
        for (int i = 0; i < 8; i++) 
        {
            if (reglist & (1u << i)) 
            {
                cpu->reg[i] = bus_read32(cpu->bus, addr);
                addr += 4u;
            }
        }
    } 
    else 
    {
        for (int i = 0; i < 8; i++) 
        {
            if (reglist & (1u << i)) 
            {
                bus_write32(cpu->bus, addr, cpu->reg[i]);
                addr += 4u;
            }
        }
    }
    cpu->reg[rb] = addr;
}

/* ---------- Format 16: conditional branch ---------- */

static void thumb_cond_branch(GbaCpu *cpu, uint16_t instr) 
{
    uint32_t cond    = (instr >> 8) & 0xFu;
    uint32_t offset8 = instr & 0xFFu;

    if (cond_passes(cpu->cpsr, cond)) 
    {
        int32_t off = (int32_t)(int8_t)offset8;
        cpu->reg[15] += 2u + (uint32_t)(off * 2);
    }
}

/* ---------- Format 17: software interrupt ---------- */

static void thumb_swi(GbaCpu *cpu, uint16_t instr) 
{
    exec_swi(cpu, (uint32_t)instr);
}

/* ---------- Format 18: unconditional branch ---------- */

static void thumb_branch(GbaCpu *cpu, uint16_t instr) 
{
    uint32_t offset11 = instr & 0x7FFu;
    int32_t off = (int32_t)(offset11 << 21) >> 21;   /* sign-extend 11 bits */
    cpu->reg[15] += 2u + (uint32_t)(off * 2);
}

/* ---------- Format 19: long branch with link ---------- */

static void thumb_bl(GbaCpu *cpu, uint16_t instr) 
{
    uint32_t H        = (instr >> 11) & 1u;
    uint32_t offset11 = instr & 0x7FFu;

    if (H == 0) 
    {
        int32_t off = (int32_t)(offset11 << 21) >> 21;
        cpu->reg[14] = cpu->reg[15] + 2u + (uint32_t)(off << 12);
    } 
    else 
    {
        uint32_t target = cpu->reg[14] + (offset11 << 1);
        cpu->reg[14] = cpu->reg[15] | 1u;   /* return address with Thumb bit */
        cpu->reg[15] = target & ~1u;
    }
}

/* SWI functions */
static void swi_div(GbaCpu *cpu) 
{
    int32_t num = (int32_t)cpu->reg[0];
    int32_t den = (int32_t)cpu->reg[1];
    if (den == 0) 
    {              
        /* real BIOS returns specific magic values */
        cpu->reg[0] = 0;
        cpu->reg[1] = (num < 0) ? 1u : (uint32_t)-1;
        return;
    }
    cpu->reg[0] = (uint32_t)(num / den);   /* quotient  */
    cpu->reg[1] = (uint32_t)(num % den);   /* remainder */
}

static void swi_cpuset(GbaCpu *cpu) 
{
    uint32_t src = cpu->reg[0];
    uint32_t dst = cpu->reg[1];
    uint32_t info = cpu->reg[2];
    uint32_t count = info & 0x1FFFFFu;
    int fill   = (info >> 24) & 1u;
    int word   = (info >> 26) & 1u;

    for (uint32_t i = 0; i < count; i++) 
    {
        uint32_t val = word ? bus_read32(cpu->bus, src)
                            : bus_read16(cpu->bus, src);
        if (word) bus_write32(cpu->bus, dst, val);
        else      bus_write16(cpu->bus, dst, (uint16_t)val);
        if (!fill) src += word ? 4 : 2;
        dst += word ? 4 : 2;
    }
}

/* SWI 0x0C — CpuFastSet: fast 32-bit copy or fill.
 * R0 = source, R1 = dest, R2 = count_words | (fill<<24) */
static void swi_cpufastset(GbaCpu *cpu) 
{
    uint32_t src   = cpu->reg[0];
    uint32_t dst   = cpu->reg[1];
    uint32_t info  = cpu->reg[2];
    uint32_t count = info & 0x1FFFFFu;
    int fill = (int)((info >> 24) & 1u);

    for (uint32_t i = 0; i < count; i++) 
    {
        uint32_t val = bus_read32(cpu->bus, src);
        bus_write32(cpu->bus, dst, val);
        if (!fill) src += 4u;
        dst += 4u;
    }
}

/* SWI 0x02 — Halt: sleep until next interrupt.
 * Without IRQ, the game will spin on DISPSTAT anyway. TODO when IRQ lands. */
static void swi_halt(GbaCpu *cpu) 
{
    (void)cpu;
}

/* SWI 0x05 — VBlankIntrWait: wait for VBlank IRQ.
 * Needs IRQ + IE/IF/IME. Rewind PC to stay here (visible halt). */
static void swi_vblank_intr_wait(GbaCpu *cpu) 
{
    cpu->reg[15] -= cpu->thumb ? 2u : 4u;
}

static uint32_t read_reg(GbaCpu *cpu, int n) 
{
    uint32_t v = cpu->reg[n & 0xF];
    if ((n & 0xF) == 15)
    { 
        /* Determine the CPU mode */
        if(cpu->thumb)
        {
            v+= 2u;
        }
        else 
        {
            v+= 4u;
        }
    }
    return v;
}

static int cond_passes(uint32_t cpsr, uint32_t cond) 
{
    int N = (cpsr >> 31) & 1;
    int Z = (cpsr >> 30) & 1;
    int C = (cpsr >> 29) & 1;
    int V = (cpsr >> 28) & 1;

    switch (cond) 
    {
        case 0x0: 
            return Z == 1;              /* EQ  equal            */
        case 0x1: 
            return Z == 0;              /* NE  not equal        */
        case 0x2:   
            return C == 1;              /* CS/HS carry set      */
        case 0x3: 
            return C == 0;              /* CC/LO carry clear    */
        case 0x4: 
            return N == 1;              /* MI  minus/negative   */
        case 0x5: 
            return N == 0;              /* PL  plus/positive    */
        case 0x6:   
            return V == 1;              /* VS  overflow set     */
        case 0x7: 
            return V == 0;              /* VC  overflow clear   */
        case 0x8: 
            return C == 1 && Z == 0;    /* HI  unsigned higher  */
        case 0x9: 
            return C == 0 || Z == 1;    /* LS  unsigned lower/same */
        case 0xA: 
            return N == V;              /* GE  signed >=        */
        case 0xB: 
            return N != V;              /* LT  signed <         */
        case 0xC: 
            return Z == 0 && N == V;    /* GT  signed >         */
        case 0xD: 
            return Z == 1 || N != V;    /* LE  signed <=        */
        case 0xE: 
            return 1;                   /* AL  always           */
        case 0xF:   
            return 0;                   /* NV  never            */
    }
    return 0;
}

/* value       : the Rm register value (or rotated immediate)
 * type        : shift direction
 * amount      : 0..31 (immediate) or 0..255 (register)
 * is_immediate: 1 if amount came from bits 11-7 of the instruction
 * old_carry   : current CPSR C flag (for RRX and no-shift cases)
 * carry_out   : set to the resulting carry flag
 */
static uint32_t barrel_shift(uint32_t value, ShiftType_e type, uint32_t amount,
                            int is_immediate, int old_carry, int *carry_out)
{
    *carry_out = old_carry;   /* default: carry unchanged */

    /* Immediate form: amount = 0 has special meanings */
    if (is_immediate && amount == 0) {
        if (type == SHIFT_LSR || type == SHIFT_ASR) {
            amount = 32;   /* encoded shift-by-32 */
        } else if (type == SHIFT_ROR) {
            /* RRX: rotate right through carry */
            *carry_out = (int)(value & 1u);
            return (value >> 1) | ((uint32_t)old_carry << 31);
        }
        /* LSL #0: amount stays 0, handled below as no-shift */
    }

    if (amount == 0) {
        return value;   /* no shift, carry unchanged */
    }

    switch (type) {
    case SHIFT_LSL:
        if (amount < 32) {
            *carry_out = (int)((value >> (32 - amount)) & 1u);
            return value << amount;
        }
        *carry_out = (amount == 32) ? (int)(value & 1u) : 0;
        return 0;

    case SHIFT_LSR:
        if (amount < 32) {
            *carry_out = (int)((value >> (amount - 1)) & 1u);
            return value >> amount;
        }
        *carry_out = (amount == 32) ? (int)((value >> 31) & 1u) : 0;
        return 0;

    case SHIFT_ASR:
        if (amount < 32) {
            *carry_out = (int)((value >> (amount - 1)) & 1u);
            if (value & 0x80000000u)
                return (value >> amount) | ~(0xFFFFFFFFu >> amount);
            return value >> amount;
        }
        *carry_out = (int)((value >> 31) & 1u);
        return (value & 0x80000000u) ? 0xFFFFFFFFu : 0u;

    case SHIFT_ROR: {
        uint32_t n = amount & 31u;
        if (n == 0) {
            *carry_out = (int)((value >> 31) & 1u);
            return value;
        }
        *carry_out = (int)((value >> (n - 1)) & 1u);
        return (value >> n) | (value << (32u - n));
    }
    }
    return value;
}

static void set_flags(GbaCpu *cpu, uint32_t result, int carry, int overflow) 
{
    /* Clear the four flag bits (bits 31..28), keep everything else */
    uint32_t cpsr = cpu->cpsr & 0x0FFFFFFFu;

    if (result & 0x80000000u) 
        cpsr |= 0x80000000u;   /* N: bit 31 of result */
    if (result == 0u)         
        cpsr |= 0x40000000u;   /* Z: result is zero   */
    if (carry)                
        cpsr |= 0x20000000u;   /* C: from c_out       */
    if (overflow)             
        cpsr |= 0x10000000u;   /* V: from overflow    */

    cpu->cpsr = cpsr;
}

static void set_nz_flags(GbaCpu *cpu, uint32_t result) 
{
    cpu->cpsr &= ~0xC0000000u;
    if (result & 0x80000000u) 
        cpu->cpsr |= 0x80000000u;
    if (result == 0u)         
        cpu->cpsr |= 0x40000000u;
}

static void set_nzc_flags(GbaCpu *cpu, uint32_t result, int carry) 
{
    cpu->cpsr &= ~0xE0000000u;
    if (result & 0x80000000u) 
        cpu->cpsr |= 0x80000000u;
    if (result == 0u)         
        cpu->cpsr |= 0x40000000u;
    if (carry)                
        cpu->cpsr |= 0x20000000u;
}