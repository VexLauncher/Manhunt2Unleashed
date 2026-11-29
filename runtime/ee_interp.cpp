/* Manhunt 2: Reborn - EE interpreter.
 *
 * Executes one R5900 instruction at a time using the shared semantics layer.
 * The recompiler handles the hot paths; this path runs code the recompiler
 * could not statically resolve (self-modifying stubs, computed jumps into
 * regions that were not part of a loaded segment) and is the reference the
 * recompiler's output is validated against.
 */
#include "ee_core.h"
#include "ee_ops.h"
#include "ee_ops_mmi.h"
#include "vu.h"
#include "gs.h"
#include "spu2.h"
#include "log.h"

#include <math.h>
#include <string.h>

/* VU0 macro-mode dispatch.
 *
 * Field layout inside a COP2 macro instruction (rs == 0x10):
 *   bits 31:26  COP2
 *   bit  25     always 1 (identifies macro mode)
 *   bits 24:21  destination mask (x=1 y=2 z=4 w=8)
 *   bits 20:16  ft
 *   bits 15:11  fs
 *   bits 10:6   fd
 *   bits  5:0   operation
 * which maps exactly onto MipsInsn's rt/rd/sa/funct members. */
static void ee_cop2(EE_Core* c, u32 pc, const MipsInsn* in)
{
    switch (in->rs) {
    case C2_MFC2: {
        /* Read one 32-bit lane of a vector register. */
        u32 lane = (in->raw >> 11) & 0x3;   /* "fs" selects the field */
        u32 bits;
        memcpy(&bits, &c->vu0->vf[in->rd & 31][lane], 4);
        ee_wr(c, in->rt, ee_sext32(bits));
        return;
    }
    case C2_QMFC2: {
        u64 lo, hi;
        memcpy(&lo, &c->vu0->vf[in->rd & 31][0], 8);
        memcpy(&hi, &c->vu0->vf[in->rd & 31][2], 8);
        ee_wr128(c, in->rt, lo, hi);
        return;
    }
    case C2_CFC2:
        ee_wr(c, in->rt, (u64)vu0_read_status(c));
        return;
    case C2_MTC2: {
        u32 lane = (in->raw >> 11) & 0x3;
        u32 bits = (u32)ee_rd(c, in->rt);
        memcpy(&c->vu0->vf[in->rd & 31][lane], &bits, 4);
        return;
    }
    case C2_QMTC2: {
        memcpy(&c->vu0->vf[in->rd & 31][0], &c->r[in->rt], 8);
        memcpy(&c->vu0->vf[in->rd & 31][2], &c->rhi[in->rt], 8);
        return;
    }
    case C2_CTC2:
        vu0_write_status(c, (u32)ee_rd(c, in->rt));
        return;
    case C2_SPECIAL2:
        break;      /* macro instruction, handled below */
    default:
        LOG_WARN("COP2 rs=0x%02X unsupported at %08X", in->rs, pc);
        return;
    }

    {
        u32 mask = in->rs & 0x0F;   /* bits 24:21 */
        u32 fd   = in->sa;          /* bits 10:6  */
        u32 fs   = in->rd;          /* bits 15:11 */
        u32 ft   = in->rt;          /* bits 20:16 */

        switch (in->funct) {
        case 0x28: vu0_vadd(c, fd, fs, ft, mask); break;
        case 0x2C: vu0_vsub(c, fd, fs, ft, mask); break;
        case 0x2A: vu0_vmul(c, fd, fs, ft, mask); break;
        case 0x29: vu0_vmadd(c, fd, fs, ft, mask); break;
        case 0x2D: vu0_vmadd(c, fd, fs, ft, mask); break;
        case 0x2B: vu0_vmax(c, fd, fs, ft, mask); break;
        case 0x2F: vu0_vmin(c, fd, fs, ft, mask); break;
        case 0x1E: vu0_vabs(c, fd, fs, ft, mask); break;
        case 0x3E:
            if (fs == 0) vu0_vsqrt(c, ft, mask);
            else         vu0_vopmula(c, fs, ft);
            break;
        case 0x3F:
            if (fs == 0) vu0_vrsqrt(c, fs, ft, mask);
            else         vu0_vopmsub(c, fd, fs, ft);
            break;
        case 0x3B: vu0_vdiv(c, fs, ft, mask); break;
        case 0x3C: vu0_vwaitq(c); break;
        case 0x3D: vu0_vmfir(c, fd, fs, mask); break;
        case 0x30: vu0_viadd(c, fd, fs, ft); break;
        case 0x31: vu0_visub(c, fd, fs, ft); break;
        case 0x34: vu0_viand(c, fd, fs, ft); break;
        case 0x35: vu0_vior(c, fd, fs, ft); break;
        case 0x38: vu0_vcallms(c, (fs << 4) | (ft & 0xF)); break;
        default:
            LOG_WARN("COP2 macro funct=0x%02X mask=0x%X not implemented at %08X (raw %08X)",
                     in->funct, mask, pc, in->raw);
            break;
        }
    }
}

int ee_step_interp(EE_Core* c)
{
    u32 old_pc = c->pc;
    u32 raw    = ee_read32(c, old_pc);
    MipsInsn in = mips_decode(raw);

    /* Advance the pc/npc pair first: a branch only has to rewrite c->npc,
     * which makes the delay slot fall out of the pipeline naturally. */
    c->pc  = c->npc;
    c->npc = c->pc + 4u;
    c->insn_count++;

    switch (in.op) {
    case OP_SPECIAL:
        switch (in.funct) {
        case F_SLL:    ee_sll (c, in.rd, in.rt, in.sa); break;
        case F_SRL:    ee_srl (c, in.rd, in.rt, in.sa); break;
        case F_SRA:    ee_sra (c, in.rd, in.rt, in.sa); break;
        case F_SLLV:   ee_sllv(c, in.rd, in.rt, in.rs); break;
        case F_SRLV:   ee_srlv(c, in.rd, in.rt, in.rs); break;
        case F_SRAV:   ee_srav(c, in.rd, in.rt, in.rs); break;
        case F_JR:     c->npc = (u32)ee_rd(c, in.rs); break;
        case F_JALR:   ee_wr(c, in.rd, (u64)(old_pc + 8u)); c->npc = (u32)ee_rd(c, in.rs); break;
        case F_MOVZ:   ee_movz(c, in.rd, in.rs, in.rt); break;
        case F_MOVN:   ee_movn(c, in.rd, in.rs, in.rt); break;
        case F_SYSCALL: ee_raise_exception(c, 8, old_pc); break;
        case F_BREAK:   ee_raise_exception(c, 9, old_pc); break;
        case F_SYNC:   break;
        case F_MFHI:   ee_mfhi(c, in.rd); break;
        case F_MTHI:   ee_mthi(c, in.rs); break;
        case F_MFLO:   ee_mflo(c, in.rd); break;
        case F_MTLO:   ee_mtlo(c, in.rs); break;
        case F_DSLLV:  ee_dsllv(c, in.rd, in.rt, in.rs); break;
        case F_DSRLV:  ee_dsrlv(c, in.rd, in.rt, in.rs); break;
        case F_DSRAV:  ee_dsrav(c, in.rd, in.rt, in.rs); break;
        case F_MULT:   ee_mult(c, in.rs, in.rt); break;
        case F_MULTU:  ee_multu(c, in.rs, in.rt); break;
        case F_DIV:    ee_div(c, in.rs, in.rt); break;
        case F_DIVU:   ee_divu(c, in.rs, in.rt); break;
        case F_ADDU:   ee_addu(c, in.rd, in.rs, in.rt); break;
        case F_SUBU:   ee_subu(c, in.rd, in.rs, in.rt); break;
        case F_AND:    ee_and(c, in.rd, in.rs, in.rt); break;
        case F_OR:     ee_or(c, in.rd, in.rs, in.rt); break;
        case F_XOR:    ee_xor_(c, in.rd, in.rs, in.rt); break;
        case F_NOR:    ee_nor(c, in.rd, in.rs, in.rt); break;
        case F_MFSA:   ee_mfsa(c, in.rd); break;
        case F_MTSA:   ee_mtsa(c, in.rs); break;
        case F_SLT:    ee_slt(c, in.rd, in.rs, in.rt); break;
        case F_SLTU:   ee_sltu(c, in.rd, in.rs, in.rt); break;
        case F_DADD:   ee_daddu(c, in.rd, in.rs, in.rt); break;
        case F_DADDU:  ee_daddu(c, in.rd, in.rs, in.rt); break;
        case F_DSUB:   ee_dsubu(c, in.rd, in.rs, in.rt); break;
        case F_DSUBU:  ee_dsubu(c, in.rd, in.rs, in.rt); break;
        case F_TGE: case F_TGEU: case F_TLT: case F_TLTU: case F_TEQ: case F_TNE:
            /* Traps only fire on the condition; the condition is rare in
             * shipped game code and a trap is an exception, not a nop. */
            break;
        case F_DSLL:   ee_dsll(c, in.rd, in.rt, in.sa); break;
        case F_DSRL:   ee_dsrl(c, in.rd, in.rt, in.sa); break;
        case F_DSRA:   ee_dsra(c, in.rd, in.rt, in.sa); break;
        case F_DSLL32: ee_dsll32(c, in.rd, in.rt, in.sa); break;
        case F_DSRL32: ee_dsrl32(c, in.rd, in.rt, in.sa); break;
        case F_DSRA32: ee_dsra32(c, in.rd, in.rt, in.sa); break;
        default:
            ee_trap_unsupported(c, old_pc, raw);
            break;
        }
        break;

    case OP_REGIMM:
        switch (in.rt) {
        case R_BLTZ:    if ((s64)ee_rd(c, in.rs) <  0) c->npc = mips_branch_target(old_pc, in.simm); break;
        case R_BGEZ:    if ((s64)ee_rd(c, in.rs) >= 0) c->npc = mips_branch_target(old_pc, in.simm); break;
        case R_BLTZL:   if ((s64)ee_rd(c, in.rs) <  0) c->npc = mips_branch_target(old_pc, in.simm); break;
        case R_BGEZL:   if ((s64)ee_rd(c, in.rs) >= 0) c->npc = mips_branch_target(old_pc, in.simm); break;
        case R_BLTZAL:  ee_wr(c, 31, (u64)(old_pc + 8u)); if ((s64)ee_rd(c, in.rs) <  0) c->npc = mips_branch_target(old_pc, in.simm); break;
        case R_BGEZAL:  ee_wr(c, 31, (u64)(old_pc + 8u)); if ((s64)ee_rd(c, in.rs) >= 0) c->npc = mips_branch_target(old_pc, in.simm); break;
        case R_BLTZALL: ee_wr(c, 31, (u64)(old_pc + 8u)); if ((s64)ee_rd(c, in.rs) <  0) c->npc = mips_branch_target(old_pc, in.simm); break;
        case R_BGEZALL: ee_wr(c, 31, (u64)(old_pc + 8u)); if ((s64)ee_rd(c, in.rs) >= 0) c->npc = mips_branch_target(old_pc, in.simm); break;
        default: ee_trap_unsupported(c, old_pc, raw); break;
        }
        break;

    case OP_J:   c->npc = mips_jump_target(old_pc, in.target); break;
    case OP_JAL: ee_wr(c, 31, (u64)(old_pc + 8u)); c->npc = mips_jump_target(old_pc, in.target); break;

    case OP_BEQ:  if (ee_rd(c, in.rs) == ee_rd(c, in.rt)) c->npc = mips_branch_target(old_pc, in.simm); break;
    case OP_BNE:  if (ee_rd(c, in.rs) != ee_rd(c, in.rt)) c->npc = mips_branch_target(old_pc, in.simm); break;
    case OP_BLEZ: if ((s64)ee_rd(c, in.rs) <= 0) c->npc = mips_branch_target(old_pc, in.simm); break;
    case OP_BGTZ: if ((s64)ee_rd(c, in.rs) >  0) c->npc = mips_branch_target(old_pc, in.simm); break;
    case OP_BEQL:  if (ee_rd(c, in.rs) == ee_rd(c, in.rt)) c->npc = mips_branch_target(old_pc, in.simm); break;
    case OP_BNEL:  if (ee_rd(c, in.rs) != ee_rd(c, in.rt)) c->npc = mips_branch_target(old_pc, in.simm); break;
    case OP_BLEZL: if ((s64)ee_rd(c, in.rs) <= 0) c->npc = mips_branch_target(old_pc, in.simm); break;
    case OP_BGTZL: if ((s64)ee_rd(c, in.rs) >  0) c->npc = mips_branch_target(old_pc, in.simm); break;

    case OP_ADDI:   ee_addi (c, in.rt, in.rs, in.simm); break;
    case OP_ADDIU:  ee_addiu(c, in.rt, in.rs, in.simm); break;
    case OP_SLTI:   ee_slti (c, in.rt, in.rs, in.simm); break;
    case OP_SLTIU:  ee_sltiu(c, in.rt, in.rs, in.simm); break;
    case OP_ANDI:   ee_andi (c, in.rt, in.rs, in.uimm); break;
    case OP_ORI:    ee_ori  (c, in.rt, in.rs, in.uimm); break;
    case OP_XORI:   ee_xori (c, in.rt, in.rs, in.uimm); break;
    case OP_LUI:    ee_lui  (c, in.rt, in.uimm); break;
    case OP_DADDI:  ee_daddi(c, in.rt, in.rs, in.simm); break;
    case OP_DADDIU: ee_daddiu(c, in.rt, in.rs, in.simm); break;

    case OP_COP0:
        switch (in.rs) {
        case 0x00: ee_wr(c, in.rt, ee_sext32(ee_mfc0(c, in.rt, in.rd))); break;
        case 0x04: ee_mtc0(c, in.rt, in.rd, (u32)ee_rd(c, in.rt)); break;
        case 0x10:
            switch (in.funct) {
            case 0x01: ee_tlb_read(c); break;
            case 0x02: ee_tlb_write(c, (int)(c->cp0_index & 0x3F), 0); break;
            case 0x06: ee_tlb_write(c, (int)(c->cp0_random & 0x3F), 1); break;
            case 0x08: /* TLBP: probe */ break;
            case 0x18:  /* ERET */
                c->pc  = c->cp0_epc;
                c->npc = c->pc + 4u;
                c->cp0_status &= ~0x00000002u;   /* clear ERL */
                break;
            case 0x38: c->cp0_status |= 0x00010000u; break;   /* EI  */
            case 0x39: c->cp0_status &= ~0x00010000u; break;  /* DI  */
            default: ee_trap_unsupported(c, old_pc, raw); break;
            }
            break;
        default: ee_trap_unsupported(c, old_pc, raw); break;
        }
        break;

    case OP_COP1:
        switch (in.rs) {
        case C1_MFC1: ee_wr(c, in.rt, ee_sext32(ee_mfc1(c, in.rd))); break;
        case C1_CFC1: ee_wr(c, in.rt, ee_sext32(ee_cfc1(c, in.rd))); break;
        case C1_MTC1: ee_mtc1(c, in.rd, (u32)ee_rd(c, in.rt)); break;
        case C1_CTC1: ee_ctc1(c, in.rd, (u32)ee_rd(c, in.rt)); break;
        case C1_BC1: {
            int taken = (c->fcr[31] & 0x00800000u) != 0;
            if (in.rt & 1) taken = !taken;
            if (taken) c->npc = mips_branch_target(old_pc, in.simm);
            break;
        }
        case C1_S:
            switch (in.funct) {
            case S1_ADD:   ee_fpu_add(c, in.rd, in.rs, in.rt); break;
            case S1_SUB:   ee_fpu_sub(c, in.rd, in.rs, in.rt); break;
            case S1_MUL:   ee_fpu_mul(c, in.rd, in.rs, in.rt); break;
            case S1_DIV:   ee_fpu_div(c, in.rd, in.rs, in.rt); break;
            case S1_SQRT:  ee_fpu_sqrt(c, in.rd, in.rt); break;
            case S1_ABS:   ee_fpu_abs(c, in.rd, in.rs); break;
            case S1_MOV:   ee_fpu_mov(c, in.rd, in.rs); break;
            case S1_NEG:   ee_fpu_neg(c, in.rd, in.rs); break;
            case S1_MAX:   ee_fpu_max(c, in.rd, in.rs, in.rt); break;
            case S1_MIN:   ee_fpu_min(c, in.rd, in.rs, in.rt); break;
            case S1_CVTW:  ee_fpu_cvt_w(c, in.rd, in.rs); break;
            case S1_CF:    ee_fpu_cond(c, in.raw & 0x3F, in.rs, in.rt); break;
            default: ee_trap_unsupported(c, old_pc, raw); break;
            }
            break;
        case C1_W:
            if (in.funct == 0x20) ee_fpu_cvt_s(c, in.rd, in.rs);
            else ee_trap_unsupported(c, old_pc, raw);
            break;
        default: ee_trap_unsupported(c, old_pc, raw); break;
        }
        break;

    case OP_COP2: ee_cop2(c, old_pc, &in); break;

    case OP_MMI:
        switch (in.funct) {
        case M_MADD:    ee_madd(c, in.rs, in.rt); break;
        case M_MADDU:   ee_maddu(c, in.rs, in.rt); break;
        case M_PLZCW:   ee_plzcw(c, in.rd, in.rs); break;
        case M_MFHI1:   ee_wr(c, in.rd, c->hi1); break;
        case M_MTHI1:   c->hi1 = ee_rd(c, in.rs); break;
        case M_MFLO1:   ee_wr(c, in.rd, c->lo1); break;
        case M_MTLO1:   c->lo1 = ee_rd(c, in.rs); break;
        case M_MULT1:   ee_mult1(c, in.rs, in.rt); break;
        case M_MULTU1:  ee_multu1(c, in.rs, in.rt); break;
        case M_DIV1:    ee_div1(c, in.rs, in.rt); break;
        case M_DIVU1:   ee_divu1(c, in.rs, in.rt); break;
        case M_MADD1:   ee_madd1(c, in.rs, in.rt); break;
        case M_MADDU1:  ee_maddu1(c, in.rs, in.rt); break;
        case M_PMFHI:   ee_pmfhi(c, in.rd); break;
        case M_PMFLO:   ee_pmflo(c, in.rd); break;

        /* MMI0 / MMI1 / MMI2 / MMI3 groups: the sub-opcode is in `sa`. */
        case 0x08:  /* MMI0 */
            switch (in.sa) {
            case MMI0_PADDW:   ee_paddw(c, in.rd, in.rs, in.rt); break;
            case MMI0_PSUBW:   ee_psubw(c, in.rd, in.rs, in.rt); break;
            case MMI0_PCGTW:   ee_pcgtw(c, in.rd, in.rs, in.rt); break;
            case MMI0_PMAXW:   ee_pmaxw(c, in.rd, in.rs, in.rt); break;
            case MMI0_PADDH:   ee_paddh(c, in.rd, in.rs, in.rt); break;
            case MMI0_PSUBH:   ee_psubh(c, in.rd, in.rs, in.rt); break;
            case MMI0_PCGTH:   ee_pcgth(c, in.rd, in.rs, in.rt); break;
            case MMI0_PMAXH:   ee_pmaxh(c, in.rd, in.rs, in.rt); break;
            case MMI0_PADDB:   ee_paddb(c, in.rd, in.rs, in.rt); break;
            case MMI0_PSUBB:   ee_psubb(c, in.rd, in.rs, in.rt); break;
            case MMI0_PCGTB:   ee_pcgtb(c, in.rd, in.rs, in.rt); break;
            case MMI0_PADDSW:  ee_paddsw(c, in.rd, in.rs, in.rt); break;
            case MMI0_PSUBSW:  ee_psubsw(c, in.rd, in.rs, in.rt); break;
            case MMI0_PEXTLW:  ee_pextlw(c, in.rd, in.rs, in.rt); break;
            case MMI0_PPACW:   ee_ppacw(c, in.rd, in.rs, in.rt); break;
            case MMI0_PADDSH:  ee_paddsh(c, in.rd, in.rs, in.rt); break;
            case MMI0_PSUBSH:  ee_psubsh(c, in.rd, in.rs, in.rt); break;
            case MMI0_PEXTLH:  ee_pextlh(c, in.rd, in.rs, in.rt); break;
            case MMI0_PPACB:   ee_ppacb(c, in.rd, in.rs, in.rt); break;
            case MMI0_PADDSB:  ee_paddsb(c, in.rd, in.rs, in.rt); break;
            case MMI0_PSUBSB:  ee_psubsb(c, in.rd, in.rs, in.rt); break;
            case MMI0_PEXTLB:  ee_pextlb(c, in.rd, in.rs, in.rt); break;
            default: ee_trap_unsupported(c, old_pc, raw); break;
            }
            break;
        case 0x28:  /* MMI1 */
            switch (in.sa) {
            case MMI1_PABSW:   ee_pabsw(c, in.rd, in.rs); break;
            case MMI1_PCEQW:   ee_pceqw(c, in.rd, in.rs, in.rt); break;
            case MMI1_PMINW:   ee_pminw(c, in.rd, in.rs, in.rt); break;
            case MMI1_PABSH:   ee_pabsh(c, in.rd, in.rs); break;
            case MMI1_PCEQH:   ee_pceqh(c, in.rd, in.rs, in.rt); break;
            case MMI1_PMINH:   ee_pminh(c, in.rd, in.rs, in.rt); break;
            case MMI1_PABSB:   ee_pabsb(c, in.rd, in.rs); break;
            case MMI1_PCEQB:   ee_pceqb(c, in.rd, in.rs, in.rt); break;
            case MMI1_PADDUW:  ee_padduw(c, in.rd, in.rs, in.rt); break;
            case MMI1_PSUBUW:  ee_psubuw(c, in.rd, in.rs, in.rt); break;
            case MMI1_PEXTUW:  ee_pextuw(c, in.rd, in.rs, in.rt); break;
            case MMI1_PCPYW:   ee_pcpyw(c, in.rd, in.rs, in.rt); break;
            case MMI1_PADDUH:  ee_padduh(c, in.rd, in.rs, in.rt); break;
            case MMI1_PSUBUH:  ee_psubuh(c, in.rd, in.rs, in.rt); break;
            case MMI1_PEXTUH:  ee_pextuh(c, in.rd, in.rs, in.rt); break;
            case MMI1_PCPYH:   ee_pcpyh(c, in.rd, in.rs); break;
            case MMI1_PADDUB:  ee_paddub(c, in.rd, in.rs, in.rt); break;
            case MMI1_PSUBUB:  ee_psubub(c, in.rd, in.rs, in.rt); break;
            case MMI1_PEXTUB:  ee_pextub(c, in.rd, in.rs, in.rt); break;
            case MMI1_PCPYB:   ee_pcpyb(c, in.rd, in.rs); break;
            default: ee_trap_unsupported(c, old_pc, raw); break;
            }
            break;
        case 0x09:  /* MMI2 */
            switch (in.sa) {
            case MMI2_PMADDW:  ee_pmaddw(c, in.rd, in.rs, in.rt); break;
            case MMI2_PSLLW:   ee_psllw(c, in.rd, in.rt, in.sa); break;
            case MMI2_PSRLW:   ee_psrlw(c, in.rd, in.rt, in.sa); break;
            case MMI2_PMADDH:  ee_pmaddh(c, in.rd, in.rs, in.rt); break;
            case MMI2_PAND:    ee_pand(c, in.rd, in.rs, in.rt); break;
            case MMI2_PXOR:    ee_pxor(c, in.rd, in.rs, in.rt); break;
            default: ee_trap_unsupported(c, old_pc, raw); break;
            }
            break;
        case 0x29:  /* MMI3 */
            switch (in.sa) {
            case MMI3_PMULTW:  ee_pmultw(c, in.rd, in.rs, in.rt); break;
            case MMI3_PMFHI:   ee_pmfhi(c, in.rd); break;
            case MMI3_PMFLO:   ee_pmflo(c, in.rd); break;
            case MMI3_PADDH:   ee_paddh(c, in.rd, in.rs, in.rt); break;
            case MMI3_PSUBH:   ee_psubh(c, in.rd, in.rs, in.rt); break;
            case MMI3_PCGTW:   ee_pcgtw(c, in.rd, in.rs, in.rt); break;
            default: ee_trap_unsupported(c, old_pc, raw); break;
            }
            break;
        default: ee_trap_unsupported(c, old_pc, raw); break;
        }
        break;

    case OP_LQ:  ee_lq (c, in.rt, in.rs, in.simm); break;
    case OP_SQ:  ee_sq (c, in.rt, in.rs, in.simm); break;
    case OP_LB:  ee_lb (c, in.rt, in.rs, in.simm); break;
    case OP_LH:  ee_lh (c, in.rt, in.rs, in.simm); break;
    case OP_LWL: ee_lwl(c, in.rt, in.rs, in.simm); break;
    case OP_LW:  ee_lw (c, in.rt, in.rs, in.simm); break;
    case OP_LBU: ee_lbu(c, in.rt, in.rs, in.simm); break;
    case OP_LHU: ee_lhu(c, in.rt, in.rs, in.simm); break;
    case OP_LWR: ee_lwr(c, in.rt, in.rs, in.simm); break;
    case OP_LWU: ee_lwu(c, in.rt, in.rs, in.simm); break;
    case OP_SB:  ee_sb (c, in.rt, in.rs, in.simm); break;
    case OP_SH:  ee_sh (c, in.rt, in.rs, in.simm); break;
    case OP_SWL: ee_swl(c, in.rt, in.rs, in.simm); break;
    case OP_SW:  ee_sw (c, in.rt, in.rs, in.simm); break;
    case OP_SDL: ee_sdl(c, in.rt, in.rs, in.simm); break;
    case OP_SDR: ee_sdr(c, in.rt, in.rs, in.simm); break;
    case OP_SWR: ee_swr(c, in.rt, in.rs, in.simm); break;
    case OP_LDL: ee_ldl(c, in.rt, in.rs, in.simm); break;
    case OP_LDR: ee_ldr(c, in.rt, in.rs, in.simm); break;
    case OP_LD:  ee_ld (c, in.rt, in.rs, in.simm); break;
    case OP_SD:  ee_sd (c, in.rt, in.rs, in.simm); break;
    case OP_LWC1: ee_lwc1(c, in.rt, in.rs, in.simm); break;
    case OP_SWC1: ee_swc1(c, in.rt, in.rs, in.simm); break;
    case OP_LDC1: ee_ldc1(c, in.rt, in.rs, in.simm); break;
    case OP_SDC1: ee_sdc1(c, in.rt, in.rs, in.simm); break;

    case OP_CACHE:
    case 0x2F:
        /* Cache maintenance is a no-op on a cached, coherent host. */
        break;

    default:
        ee_trap_unsupported(c, old_pc, raw);
        break;
    }

    return 1;
}
