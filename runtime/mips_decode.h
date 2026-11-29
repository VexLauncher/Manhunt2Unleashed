/* Manhunt 2: Reborn - PlayStation 2 Emotion Engine (R5900) instruction decoder.
 *
 * This decoder is the single source of truth for instruction layout. Both the
 * static recompiler (which turns instructions into native C) and the runtime
 * interpreter (which executes code the recompiler could not translate) use it,
 * so the two execution paths can never disagree about what a word means.
 */
#ifndef M2R_MIPS_DECODE_H
#define M2R_MIPS_DECODE_H

#include <stdint.h>

typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t   s8;
typedef int16_t  s16;
typedef int32_t  s32;
typedef int64_t  s64;

/* Primary opcodes (R5900 EE core). */
enum {
    OP_SPECIAL = 0x00, OP_REGIMM = 0x01, OP_J     = 0x02, OP_JAL    = 0x03,
    OP_BEQ     = 0x04, OP_BNE    = 0x05, OP_BLEZ  = 0x06, OP_BGTZ   = 0x07,
    OP_ADDI    = 0x08, OP_ADDIU  = 0x09, OP_SLTI  = 0x0A, OP_SLTIU  = 0x0B,
    OP_ANDI    = 0x0C, OP_ORI    = 0x0D, OP_XORI  = 0x0E, OP_LUI    = 0x0F,
    OP_COP0    = 0x10, OP_COP1   = 0x11, OP_COP2  = 0x12, OP_COP3   = 0x13,
    OP_BEQL    = 0x14, OP_BNEL   = 0x15, OP_BLEZL = 0x16, OP_BGTZL  = 0x17,
    OP_DADDI   = 0x18, OP_DADDIU = 0x19, OP_LDL   = 0x1A, OP_LDR    = 0x1B,
    OP_MMI     = 0x1C, OP_LQ     = 0x1E, OP_SQ    = 0x1F,
    OP_LB      = 0x20, OP_LH     = 0x21, OP_LWL   = 0x22, OP_LW     = 0x23,
    OP_LBU     = 0x24, OP_LHU    = 0x25, OP_LWR   = 0x26, OP_LWU    = 0x27,
    OP_SB      = 0x28, OP_SH     = 0x29, OP_SWL   = 0x2A, OP_SW     = 0x2B,
    OP_SDL     = 0x2C, OP_SDR    = 0x2D, OP_SWR   = 0x2E, OP_CACHE  = 0x2F,
    OP_LWC1    = 0x31, OP_LDC1   = 0x35, OP_LD    = 0x37,
    OP_SWC1    = 0x39, OP_SDC1   = 0x3D, OP_SD    = 0x3F
};

/* SPECIAL funct field. */
enum {
    F_SLL = 0x00, F_SRL = 0x02, F_SRA = 0x03, F_SLLV = 0x04, F_SRLV = 0x06,
    F_SRAV = 0x07, F_JR = 0x08, F_JALR = 0x09, F_MOVZ = 0x0A, F_MOVN = 0x0B,
    F_SYSCALL = 0x0C, F_BREAK = 0x0D, F_SYNC = 0x0F, F_MFHI = 0x10,
    F_MTHI = 0x11, F_MFLO = 0x12, F_MTLO = 0x13, F_DSLLV = 0x14,
    F_DSRLV = 0x16, F_DSRAV = 0x17, F_MULT = 0x18, F_MULTU = 0x19,
    F_DIV = 0x1A, F_DIVU = 0x1B, F_ADDU = 0x21, F_SUBU = 0x23, F_AND = 0x24,
    F_OR = 0x25, F_XOR = 0x26, F_NOR = 0x27, F_MFSA = 0x28, F_MTSA = 0x29,
    F_SLT = 0x2A, F_SLTU = 0x2B, F_DADD = 0x2C, F_DADDU = 0x2D, F_DSUB = 0x2E,
    F_DSUBU = 0x2F, F_TGE = 0x30, F_TGEU = 0x31, F_TLT = 0x32, F_TLTU = 0x33,
    F_TEQ = 0x34, F_TNE = 0x36, F_DSLL = 0x38, F_DSRL = 0x3A, F_DSRA = 0x3B,
    F_DSLL32 = 0x3C, F_DSRL32 = 0x3E, F_DSRA32 = 0x3F
};

/* MMI (opcode 0x1C) funct field. */
enum {
    M_MADD = 0x00, M_MADDU = 0x01, M_PLZCW = 0x04, M_MFHI1 = 0x10,
    M_MTHI1 = 0x11, M_MFLO1 = 0x12, M_MTLO1 = 0x13, M_MULT1 = 0x18,
    M_MULTU1 = 0x19, M_DIV1 = 0x1A, M_DIVU1 = 0x1B, M_MADD1 = 0x20,
    M_MADDU1 = 0x21, M_PMFHL = 0x30, M_PMTHL = 0x31, M_PMFLO = 0x32,
    M_PMFHI = 0x33
};

/* MMI0 / MMI1 / MMI2 / MMI3 sub-opcodes occupy the sa field of MMI functs
 * 0x08/0x28/0x09/0x29 respectively. */
enum {
    MMI0_PADDW = 0x00, MMI0_PSUBW = 0x01, MMI0_PCGTW = 0x02, MMI0_PMAXW = 0x03,
    MMI0_PADDH = 0x04, MMI0_PSUBH = 0x05, MMI0_PCGTH = 0x06, MMI0_PMAXH = 0x07,
    MMI0_PADDB = 0x08, MMI0_PSUBB = 0x09, MMI0_PCGTB = 0x0A,
    MMI0_PADDSW = 0x10, MMI0_PSUBSW = 0x11, MMI0_PEXTLW = 0x12, MMI0_PPACW = 0x13,
    MMI0_PADDSH = 0x14, MMI0_PSUBSH = 0x15, MMI0_PEXTLH = 0x16, MMI0_PPACB = 0x17,
    MMI0_PADDSB = 0x18, MMI0_PSUBSB = 0x19, MMI0_PEXTLB = 0x1A, MMI0_PPAC5 = 0x1B,
    MMI0_PMAXH_ALT = 0x1F
};

enum {
    MMI1_PABSW = 0x01, MMI1_PCEQW = 0x02, MMI1_PMINW = 0x03, MMI1_PADSBH = 0x04,
    MMI1_PABSH = 0x05, MMI1_PCEQH = 0x06, MMI1_PMINH = 0x07, MMI1_PADSB = 0x08,
    MMI1_PABSB = 0x09, MMI1_PCEQB = 0x0A, MMI1_PADDUW = 0x10, MMI1_PSUBUW = 0x11,
    MMI1_PEXTUW = 0x12, MMI1_PCPYW = 0x13, MMI1_PADDUH = 0x14, MMI1_PSUBUH = 0x15,
    MMI1_PEXTUH = 0x16, MMI1_PCPYH = 0x17, MMI1_PADDUB = 0x18, MMI1_PSUBUB = 0x19,
    MMI1_PEXTUB = 0x1A, MMI1_PCPYB = 0x1B, MMI1_QFSRV = 0x1F
};

enum {
    MMI2_PMADDW = 0x00, MMI2_PSLLW = 0x04, MMI2_PSRLW = 0x05, MMI2_PMULTH = 0x08,
    MMI2_PMULT = 0x09, MMI2_PAND = 0x0C, MMI2_PXOR = 0x0D, MMI2_PEXEW = 0x0E,
    MMI2_PMADDH = 0x10, MMI2_PHMSBH = 0x14, MMI2_PEXEH = 0x16, MMI2_PREVH = 0x17,
    MMI2_PMULTHU = 0x18, MMI2_PMULHU = 0x19, MMI2_PINTH = 0x1A, MMI2_PMULTU = 0x1B,
    MMI2_PEXCH = 0x1E, MMI2_PCPYLD = 0x1F
};

enum {
    MMI3_PMADDUW = 0x00, MMI3_PSLLVW = 0x02, MMI3_PSRLVW = 0x03, MMI3_PMSUBW = 0x04,
    MMI3_PMFHI = 0x05, MMI3_PMFLO = 0x06, MMI3_PINTH = 0x08, MMI3_PMULTW = 0x09,
    MMI3_PADDH = 0x0C, MMI3_PSUBH = 0x0D, MMI3_PCGTW = 0x0E, MMI3_PMULTH = 0x0F,
    MMI3_PMADDH = 0x10, MMI3_PHMSBH = 0x14, MMI3_PEXEH = 0x16, MMI3_PREVH = 0x17,
    MMI3_PMULTHU = 0x18, MMI3_PMULHU = 0x19, MMI3_PINTH2 = 0x1A, MMI3_PMULTU = 0x1B,
    MMI3_PEXCH = 0x1E, MMI3_PCPYUD = 0x1F
};

/* REGIMM (opcode 0x01) rt field. */
enum {
    R_BLTZ = 0x00, R_BGEZ = 0x01, R_BLTZL = 0x02, R_BGEZL = 0x03,
    R_BLTZAL = 0x10, R_BGEZAL = 0x11, R_BLTZALL = 0x12, R_BGEZALL = 0x13
};

/* COP1 (opcode 0x11) rs field. */
enum {
    C1_MFC1 = 0x00, C1_CFC1 = 0x02, C1_MTC1 = 0x04, C1_CTC1 = 0x06,
    C1_BC1 = 0x08, C1_S = 0x10, C1_W = 0x14
};

/* COP1 S-format funct. */
enum {
    S1_ADD = 0x00, S1_SUB = 0x01, S1_MUL = 0x02, S1_DIV = 0x03, S1_SQRT = 0x04,
    S1_ABS = 0x05, S1_MOV = 0x06, S1_NEG = 0x07, S1_RND = 0x0C, S1_TRUNC = 0x0D,
    S1_CEIL = 0x0E, S1_FLOOR = 0x0F, S1_CVTW = 0x20, S1_MAX = 0x28, S1_MIN = 0x29,
    S1_CF = 0x30, S1_CVT = 0x24
};

/* COP2 (opcode 0x12) rs field. VU0 macro mode. */
enum {
    C2_MFC2 = 0x01, C2_CFC2 = 0x02, C2_MTC2 = 0x05, C2_CTC2 = 0x06,
    C2_BC2 = 0x08, C2_QMFC2 = 0x03, C2_QMTC2 = 0x07, C2_SPECIAL2 = 0x10
};

typedef struct MipsInsn {
    u32 raw;
    u32 op;       /* primary opcode                         */
    u32 rs, rt, rd, sa;
    u32 funct;    /* low 6 bits (SPECIAL/COP/VU functions)  */
    s32 simm;     /* sign extended immediate                */
    u32 uimm;     /* zero extended immediate                */
    u32 target;   /* j/jal target already shifted left by 2 */
    int valid;
} MipsInsn;

static inline MipsInsn mips_decode(u32 raw)
{
    MipsInsn in;
    in.raw    = raw;
    in.op     = (raw >> 26) & 0x3F;
    in.rs     = (raw >> 21) & 0x1F;
    in.rt     = (raw >> 16) & 0x1F;
    in.rd     = (raw >> 11) & 0x1F;
    in.sa     = (raw >> 6) & 0x1F;
    in.funct  = raw & 0x3F;
    in.uimm   = raw & 0xFFFF;
    in.simm   = (s32)(s16)(raw & 0xFFFF);
    in.target = (raw & 0x03FFFFFF) << 2;
    in.valid  = 1;
    return in;
}

/* Branch target: relative to the delay slot, not to the branch itself. */
static inline u32 mips_branch_target(u32 pc, s32 simm)
{
    return (u32)(pc + 4u + ((u32)simm << 2));
}

static inline u32 mips_jump_target(u32 pc, u32 target)
{
    return (pc & 0xF0000000u) | target;
}

#endif /* M2R_MIPS_DECODE_H */
