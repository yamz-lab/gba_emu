#include <string.h>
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
static void cpu_execute_arm(GbaCpu *cpu, uint32_t instr); 
static int cond_passes(uint32_t cpsr, uint32_t cond);
static uint32_t barrel_shift(uint32_t value, ShiftType_e type, uint32_t amount,
                            int is_immediate, int old_carry, int *carry_out);
static uint32_t read_reg(GbaCpu *cpu, int n); 
static void set_flags(GbaCpu *cpu, uint32_t result, int carry, int overflow);
static void exec_data_processing(GbaCpu *cpu, uint32_t instr);
static void exec_branch(GbaCpu *cpu, uint32_t instr);
static void exec_load_store(GbaCpu *cpu, uint32_t instr);
static void exec_block_load_store(GbaCpu *cpu, uint32_t instr);
static void exec_multiply(GbaCpu *cpu, uint32_t instr);
static void exec_swi(GbaCpu *cpu, uint32_t instr);

struct GbaCpu {
    GbaBus  *bus;
    uint32_t reg[16];
    uint32_t cpsr;
    uint32_t spsr;
    int      thumb;     /* 0 = ARM, 1 = Thumb */
    uint64_t cycles;
};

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
        (void)instr;   /* TODO: Thumb decode */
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
            exec_multiply(cpu, instr);
        else
            exec_data_processing(cpu, instr);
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

static uint32_t read_reg(GbaCpu *cpu, int n) 
{
    uint32_t v = cpu->reg[n & 0xF];
    if ((n & 0xF) == 15)
    { 
        v += 4;   /* ARM PC+8 rule; fetch already added 4 */
    }
    return v;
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

/* Add BIOS support */
static void exec_swi(GbaCpu *cpu, uint32_t instr) {
    /* TODO: jump to 0x00000008, save CPSR to SPSR_svc, switch mode.
     * Needs BIOS, which isn't loaded yet. For now: halt the CPU. */
    uint32_t swi_num = instr & 0x00FFFFFFu;
    (void)swi_num;
    cpu->reg[15] -= 4;   /* undo fetch advance — stop on this instruction */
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