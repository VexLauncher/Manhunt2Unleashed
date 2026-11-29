/* Manhunt 2: Reborn - static recompiler.
 *
 * Reads a PlayStation 2 ELF (Emotion Engine, MIPS R5900) and emits native C
 * that the runtime links in place of interpretation.
 *
 * Design
 * ------
 * For every function entry the tool walks reachable basic blocks, then emits
 * one C function per game function with a label per reachable address. Control
 * flow becomes native `goto`/call; the delay slot is emitted with the correct
 * hardware ordering (operands for the branch are captured *before* the delay
 * slot executes, which is what the R5900 does).
 *
 * Instructions the code generator does not translate are emitted as a call
 * into the interpreter for exactly that instruction, then a return to the
 * dispatcher. That keeps output correct for the whole instruction set while
 * the integer core, branches, loads/stores and packed math run natively.
 */
#include "mips_decode.h"
#include "elf_loader.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>
#include <vector>
#include <algorithm>

static ElfImage       g_img;
static std::set<u32>  g_funcs;      /* known function entries            */
static FILE*          g_out = NULL;

static u32  g_native = 0;
static u32  g_fallback = 0;
static u32  g_func_count = 0;

/* ------------------------------------------------------------- image access */

static const ElfSegment* seg_for(u32 addr)
{
    for (int i = 0; i < g_img.segments_count; i++) {
        const ElfSegment* s = &g_img.segments[i];
        if (addr >= s->vaddr && addr < s->vaddr + s->filesz) return s;
    }
    return NULL;
}

static bool in_code(u32 addr)
{
    if (addr & 3) return false;
    for (int i = 0; i < g_img.segments_count; i++) {
        const ElfSegment* s = &g_img.segments[i];
        if (!s->executable) continue;
        if (addr >= s->vaddr && addr + 4 <= s->vaddr + s->filesz) return true;
    }
    return false;
}

static u32 rd32(u32 addr)
{
    const ElfSegment* s = seg_for(addr);
    if (!s) return 0;
    u32 off = s->offset + (addr - s->vaddr);
    if (off + 4 > g_img.size) return 0;
    const u8* p = g_img.data + off;
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

/* --------------------------------------------------------- control classify */

struct Ctrl {
    bool is_ctrl;
    bool uncond;      /* j */
    bool call;        /* jal / jalr */
    bool indirect;    /* jr / jalr */
    bool likely;
    bool link;        /* writes $ra */
};

static Ctrl classify(const MipsInsn& in)
{
    Ctrl k = { false, false, false, false, false, false };

    switch (in.op) {
    case OP_J:   k.is_ctrl = true; k.uncond = true;  break;
    case OP_JAL: k.is_ctrl = true; k.uncond = true; k.call = true; k.link = true; break;
    case OP_BEQ: case OP_BNE: case OP_BLEZ: case OP_BGTZ:
        k.is_ctrl = true; break;
    case OP_BEQL: case OP_BNEL: case OP_BLEZL: case OP_BGTZL:
        k.is_ctrl = true; k.likely = true; break;
    case OP_REGIMM:
        k.is_ctrl = true;
        if (in.rt == R_BLTZL || in.rt == R_BGEZL || in.rt == R_BLTZALL || in.rt == R_BGEZALL)
            k.likely = true;
        if (in.rt == R_BLTZAL || in.rt == R_BGEZAL || in.rt == R_BLTZALL || in.rt == R_BGEZALL)
            { k.link = true; }
        break;
    case OP_SPECIAL:
        if (in.funct == F_JR)        { k.is_ctrl = true; k.uncond = true; k.indirect = true; }
        else if (in.funct == F_JALR) { k.is_ctrl = true; k.uncond = true; k.indirect = true;
                                       k.call = true; k.link = true; }
        break;
    default:
        break;
    }
    return k;
}

/* ------------------------------------------------------------- discovery */

static void discover(u32 entry, std::set<u32>& addrs)
{
    std::vector<u32> work;
    work.push_back(entry);

    u32 guard = 0;

    while (!work.empty() && guard++ < 200000u) {
        u32 a = work.back();
        work.pop_back();

        for (;;) {
            if (!in_code(a)) break;
            if (!addrs.insert(a).second) break;

            MipsInsn in = mips_decode(rd32(a));
            Ctrl k = classify(in);

            if (!k.is_ctrl) { a += 4; continue; }

            u32 ds = a + 4;
            if (in_code(ds)) addrs.insert(ds);

            if (k.indirect) {
                /* Target unknown at compile time: the dispatcher resolves it. */
                break;
            }

            if (k.uncond && !k.call) {
                u32 t = mips_jump_target(a, in.target);
                if (in_code(t) && t != entry && !g_funcs.count(t)) work.push_back(t);
                break;
            }

            if (k.call) {
                /* Call: keep scanning the fall-through path. */
                a = ds + 4;
                continue;
            }

            /* Conditional branch: both paths are reachable. */
            {
                u32 t = mips_branch_target(a, in.simm);
                if (in_code(t) && !g_funcs.count(t)) work.push_back(t);
            }
            a = ds + 4;
        }
    }
}

/* ------------------------------------------------------------- emission */

static void emit_transfer(u32 target, const std::set<u32>& addrs)
{
    if (addrs.count(target))
        fprintf(g_out, "    goto L_%08X;\n", target);
    else
        fprintf(g_out, "    c->pc = 0x%08Xu; c->npc = 0x%08Xu; return;\n", target, target + 4);
}

/* Emit one non-control instruction. Returns false when it must fall back. */
static bool emit_simple(u32 pc, const MipsInsn& in)
{
    switch (in.op) {
    case OP_LUI:   fprintf(g_out, "    ee_lui(c, %u, 0x%04Xu);\n", in.rt, in.uimm); return true;
    case OP_ADDI:  fprintf(g_out, "    ee_addi(c, %u, %u, %d);\n", in.rt, in.rs, in.simm); return true;
    case OP_ADDIU: fprintf(g_out, "    ee_addiu(c, %u, %u, %d);\n", in.rt, in.rs, in.simm); return true;
    case OP_SLTI:  fprintf(g_out, "    ee_slti(c, %u, %u, %d);\n", in.rt, in.rs, in.simm); return true;
    case OP_SLTIU: fprintf(g_out, "    ee_sltiu(c, %u, %u, %d);\n", in.rt, in.rs, in.simm); return true;
    case OP_ANDI:  fprintf(g_out, "    ee_andi(c, %u, %u, 0x%04Xu);\n", in.rt, in.rs, in.uimm); return true;
    case OP_ORI:   fprintf(g_out, "    ee_ori(c, %u, %u, 0x%04Xu);\n", in.rt, in.rs, in.uimm); return true;
    case OP_XORI:  fprintf(g_out, "    ee_xori(c, %u, %u, 0x%04Xu);\n", in.rt, in.rs, in.uimm); return true;
    case OP_DADDI: fprintf(g_out, "    ee_daddi(c, %u, %u, %d);\n", in.rt, in.rs, in.simm); return true;
    case OP_DADDIU:fprintf(g_out, "    ee_daddiu(c, %u, %u, %d);\n", in.rt, in.rs, in.simm); return true;

    case OP_LB:  fprintf(g_out, "    ee_lb(c, %u, %u, %d);\n", in.rt, in.rs, in.simm); return true;
    case OP_LBU: fprintf(g_out, "    ee_lbu(c, %u, %u, %d);\n", in.rt, in.rs, in.simm); return true;
    case OP_LH:  fprintf(g_out, "    ee_lh(c, %u, %u, %d);\n", in.rt, in.rs, in.simm); return true;
    case OP_LHU: fprintf(g_out, "    ee_lhu(c, %u, %u, %d);\n", in.rt, in.rs, in.simm); return true;
    case OP_LW:  fprintf(g_out, "    ee_lw(c, %u, %u, %d);\n", in.rt, in.rs, in.simm); return true;
    case OP_LWU: fprintf(g_out, "    ee_lwu(c, %u, %u, %d);\n", in.rt, in.rs, in.simm); return true;
    case OP_LD:  fprintf(g_out, "    ee_ld(c, %u, %u, %d);\n", in.rt, in.rs, in.simm); return true;
    case OP_LQ:  fprintf(g_out, "    ee_lq(c, %u, %u, %d);\n", in.rt, in.rs, in.simm); return true;
    case OP_SB:  fprintf(g_out, "    ee_sb(c, %u, %u, %d);\n", in.rt, in.rs, in.simm); return true;
    case OP_SH:  fprintf(g_out, "    ee_sh(c, %u, %u, %d);\n", in.rt, in.rs, in.simm); return true;
    case OP_SW:  fprintf(g_out, "    ee_sw(c, %u, %u, %d);\n", in.rt, in.rs, in.simm); return true;
    case OP_SD:  fprintf(g_out, "    ee_sd(c, %u, %u, %d);\n", in.rt, in.rs, in.simm); return true;
    case OP_SQ:  fprintf(g_out, "    ee_sq(c, %u, %u, %d);\n", in.rt, in.rs, in.simm); return true;
    case OP_LWL: fprintf(g_out, "    ee_lwl(c, %u, %u, %d);\n", in.rt, in.rs, in.simm); return true;
    case OP_LWR: fprintf(g_out, "    ee_lwr(c, %u, %u, %d);\n", in.rt, in.rs, in.simm); return true;
    case OP_SWL: fprintf(g_out, "    ee_swl(c, %u, %u, %d);\n", in.rt, in.rs, in.simm); return true;
    case OP_SWR: fprintf(g_out, "    ee_swr(c, %u, %u, %d);\n", in.rt, in.rs, in.simm); return true;
    case OP_LDL: fprintf(g_out, "    ee_ldl(c, %u, %u, %d);\n", in.rt, in.rs, in.simm); return true;
    case OP_LDR: fprintf(g_out, "    ee_ldr(c, %u, %u, %d);\n", in.rt, in.rs, in.simm); return true;
    case OP_SDL: fprintf(g_out, "    ee_sdl(c, %u, %u, %d);\n", in.rt, in.rs, in.simm); return true;
    case OP_SDR: fprintf(g_out, "    ee_sdr(c, %u, %u, %d);\n", in.rt, in.rs, in.simm); return true;

    case OP_LWC1: fprintf(g_out, "    ee_lwc1(c, %u, %u, %d);\n", in.rt, in.rs, in.simm); return true;
    case OP_SWC1: fprintf(g_out, "    ee_swc1(c, %u, %u, %d);\n", in.rt, in.rs, in.simm); return true;
    case OP_LDC1: fprintf(g_out, "    ee_ldc1(c, %u, %u, %d);\n", in.rt, in.rs, in.simm); return true;
    case OP_SDC1: fprintf(g_out, "    ee_sdc1(c, %u, %u, %d);\n", in.rt, in.rs, in.simm); return true;

    case OP_CACHE: return true;   /* coherent host: nothing to do */

    case OP_COP1:
        switch (in.rs) {
        case C1_MFC1: fprintf(g_out, "    ee_wr(c, %u, (u64)ee_mfc1(c, %u));\n", in.rt, in.fs_field); return true;
        case C1_MTC1: fprintf(g_out, "    ee_mtc1(c, %u, ee_rd(c, %u));\n", in.fs_field, in.rt); return true;
        case C1_CFC1: fprintf(g_out, "    ee_wr(c, %u, (u64)ee_cfc1(c, %u));\n", in.rt, in.fs_field); return true;
        case C1_CTC1: fprintf(g_out, "    ee_ctc1(c, %u, (u32)ee_rd(c, %u));\n", in.fs_field, in.rt); return true;
        case C1_S:
            switch (in.funct) {
            case S1_ADD:   fprintf(g_out, "    ee_fpu_add(c, %u, %u, %u);\n", in.sa, in.ft, in.fs_field); return true;
            case S1_SUB:   fprintf(g_out, "    ee_fpu_sub(c, %u, %u, %u);\n", in.sa, in.ft, in.fs_field); return true;
            case S1_MUL:   fprintf(g_out, "    ee_fpu_mul(c, %u, %u, %u);\n", in.sa, in.ft, in.fs_field); return true;
            case S1_DIV:   fprintf(g_out, "    ee_fpu_div(c, %u, %u, %u);\n", in.sa, in.ft, in.fs_field); return true;
            case S1_SQRT:  fprintf(g_out, "    ee_fpu_sqrt(c, %u, %u);\n", in.sa, in.ft); return true;
            case S1_ABS:   fprintf(g_out, "    ee_fpu_abs(c, %u, %u);\n", in.sa, in.fs_field); return true;
            case S1_MOV:   fprintf(g_out, "    ee_fpu_mov(c, %u, %u);\n", in.sa, in.fs_field); return true;
            case S1_NEG:   fprintf(g_out, "    ee_fpu_neg(c, %u, %u);\n", in.sa, in.fs_field); return true;
            case S1_MAX:   fprintf(g_out, "    ee_fpu_max(c, %u, %u, %u);\n", in.sa, in.ft, in.fs_field); return true;
            case S1_MIN:   fprintf(g_out, "    ee_fpu_min(c, %u, %u, %u);\n", in.sa, in.ft, in.fs_field); return true;
            case S1_CVTW:  fprintf(g_out, "    ee_fpu_cvt_w(c, %u, %u);\n", in.sa, in.fs_field); return true;
            case S1_CVT:   fprintf(g_out, "    ee_fpu_cvt_s(c, %u, %u);\n", in.sa, in.fs_field); return true;
            default: break;
            }
            break;
        default: break;
        }
        break;

    case OP_SPECIAL:
        switch (in.funct) {
        case F_SLL:  fprintf(g_out, "    ee_sll(c, %u, %u, %u);\n", in.rd, in.rt, in.sa); return true;
        case F_SRL:  fprintf(g_out, "    ee_srl(c, %u, %u, %u);\n", in.rd, in.rt, in.sa); return true;
        case F_SRA:  fprintf(g_out, "    ee_sra(c, %u, %u, %u);\n", in.rd, in.rt, in.sa); return true;
        case F_SLLV: fprintf(g_out, "    ee_sllv(c, %u, %u, %u);\n", in.rd, in.rt, in.rs); return true;
        case F_SRLV: fprintf(g_out, "    ee_srlv(c, %u, %u, %u);\n", in.rd, in.rt, in.rs); return true;
        case F_SRAV: fprintf(g_out, "    ee_srav(c, %u, %u, %u);\n", in.rd, in.rt, in.rs); return true;
        case F_DSLL: fprintf(g_out, "    ee_dsll(c, %u, %u, %u);\n", in.rd, in.rt, in.sa); return true;
        case F_DSRL: fprintf(g_out, "    ee_dsrl(c, %u, %u, %u);\n", in.rd, in.rt, in.sa); return true;
        case F_DSRA: fprintf(g_out, "    ee_dsra(c, %u, %u, %u);\n", in.rd, in.rt, in.sa); return true;
        case F_DSLL32: fprintf(g_out, "    ee_dsll32(c, %u, %u, %u);\n", in.rd, in.rt, in.sa); return true;
        case F_DSRL32: fprintf(g_out, "    ee_dsrl32(c, %u, %u, %u);\n", in.rd, in.rt, in.sa); return true;
        case F_DSRA32: fprintf(g_out, "    ee_dsra32(c, %u, %u, %u);\n", in.rd, in.rt, in.sa); return true;
        case F_DSLLV: fprintf(g_out, "    ee_dsllv(c, %u, %u, %u);\n", in.rd, in.rt, in.rs); return true;
        case F_DSRLV: fprintf(g_out, "    ee_dsrlv(c, %u, %u, %u);\n", in.rd, in.rt, in.rs); return true;
        case F_DSRAV: fprintf(g_out, "    ee_dsrav(c, %u, %u, %u);\n", in.rd, in.rt, in.rs); return true;
        case F_ADDU: fprintf(g_out, "    ee_addu(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
        case F_SUBU: fprintf(g_out, "    ee_subu(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
        case F_DADD: fprintf(g_out, "    ee_daddu(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
        case F_DADDU:fprintf(g_out, "    ee_daddu(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
        case F_DSUB: fprintf(g_out, "    ee_dsubu(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
        case F_DSUBU:fprintf(g_out, "    ee_dsubu(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
        case F_AND:  fprintf(g_out, "    ee_and(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
        case F_OR:   fprintf(g_out, "    ee_or(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
        case F_XOR:  fprintf(g_out, "    ee_xor_(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
        case F_NOR:  fprintf(g_out, "    ee_nor(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
        case F_SLT:  fprintf(g_out, "    ee_slt(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
        case F_SLTU: fprintf(g_out, "    ee_sltu(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
        case F_MOVZ: fprintf(g_out, "    ee_movz(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
        case F_MOVN: fprintf(g_out, "    ee_movn(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
        case F_MULT: fprintf(g_out, "    ee_mult(c, %u, %u);\n", in.rs, in.rt); return true;
        case F_MULTU:fprintf(g_out, "    ee_multu(c, %u, %u);\n", in.rs, in.rt); return true;
        case F_DIV:  fprintf(g_out, "    ee_div(c, %u, %u);\n", in.rs, in.rt); return true;
        case F_DIVU: fprintf(g_out, "    ee_divu(c, %u, %u);\n", in.rs, in.rt); return true;
        case F_MFHI: fprintf(g_out, "    ee_mfhi(c, %u);\n", in.rd); return true;
        case F_MFLO: fprintf(g_out, "    ee_mflo(c, %u);\n", in.rd); return true;
        case F_MTHI: fprintf(g_out, "    ee_mthi(c, %u);\n", in.rs); return true;
        case F_MTLO: fprintf(g_out, "    ee_mtlo(c, %u);\n", in.rs); return true;
        case F_MFSA: fprintf(g_out, "    ee_mfsa(c, %u);\n", in.rd); return true;
        case F_MTSA: fprintf(g_out, "    ee_mtsa(c, %u);\n", in.rs); return true;
        case F_SYNC: return true;
        default: break;
        }
        break;

    case OP_MMI:
        switch (in.funct) {
        case M_MADD:   fprintf(g_out, "    ee_madd(c, %u, %u);\n", in.rs, in.rt); return true;
        case M_MADDU:  fprintf(g_out, "    ee_maddu(c, %u, %u);\n", in.rs, in.rt); return true;
        case M_PLZCW:  fprintf(g_out, "    ee_plzcw(c, %u, %u);\n", in.rd, in.rs); return true;
        case M_MULT1:  fprintf(g_out, "    ee_mult1(c, %u, %u);\n", in.rs, in.rt); return true;
        case M_MULTU1: fprintf(g_out, "    ee_multu1(c, %u, %u);\n", in.rs, in.rt); return true;
        case M_DIV1:   fprintf(g_out, "    ee_div1(c, %u, %u);\n", in.rs, in.rt); return true;
        case M_DIVU1:  fprintf(g_out, "    ee_divu1(c, %u, %u);\n", in.rs, in.rt); return true;
        case M_MADD1:  fprintf(g_out, "    ee_madd1(c, %u, %u);\n", in.rs, in.rt); return true;
        case M_MADDU1: fprintf(g_out, "    ee_maddu1(c, %u, %u);\n", in.rs, in.rt); return true;
        case M_PMFLO:  fprintf(g_out, "    ee_pmflo(c, %u);\n", in.rd); return true;
        case M_PMFHI:  fprintf(g_out, "    ee_pmfhi(c, %u);\n", in.rd); return true;

        /* MMI0: funct 0x08, operation in sa */
        case 0x08:
            switch (in.sa) {
            case 0x00: fprintf(g_out, "    ee_paddw(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x01: fprintf(g_out, "    ee_psubw(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x02: fprintf(g_out, "    ee_pcgtw(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x03: fprintf(g_out, "    ee_pmaxw(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x04: fprintf(g_out, "    ee_paddh(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x05: fprintf(g_out, "    ee_psubh(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x06: fprintf(g_out, "    ee_pcgth(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x07: fprintf(g_out, "    ee_pmaxh(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x08: fprintf(g_out, "    ee_paddb(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x09: fprintf(g_out, "    ee_psubb(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x0A: fprintf(g_out, "    ee_pcgtb(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x10: fprintf(g_out, "    ee_paddsw(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x11: fprintf(g_out, "    ee_psubsw(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x12: fprintf(g_out, "    ee_pextlw(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x13: fprintf(g_out, "    ee_ppacw(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x14: fprintf(g_out, "    ee_paddsh(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x15: fprintf(g_out, "    ee_psubsh(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x16: fprintf(g_out, "    ee_pextlh(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x17: fprintf(g_out, "    ee_ppacb(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x18: fprintf(g_out, "    ee_paddsb(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x19: fprintf(g_out, "    ee_psubsb(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x1A: fprintf(g_out, "    ee_pextlb(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            default: break;
            }
            break;

        /* MMI1: funct 0x28 */
        case 0x28:
            switch (in.sa) {
            case 0x01: fprintf(g_out, "    ee_pabsw(c, %u, %u);\n", in.rd, in.rs); return true;
            case 0x02: fprintf(g_out, "    ee_pceqw(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x03: fprintf(g_out, "    ee_pminw(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x05: fprintf(g_out, "    ee_pabsh(c, %u, %u);\n", in.rd, in.rs); return true;
            case 0x06: fprintf(g_out, "    ee_pceqh(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x07: fprintf(g_out, "    ee_pminh(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x09: fprintf(g_out, "    ee_pabsb(c, %u, %u);\n", in.rd, in.rs); return true;
            case 0x0A: fprintf(g_out, "    ee_pceqb(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x10: fprintf(g_out, "    ee_padduw(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x11: fprintf(g_out, "    ee_psubuw(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x12: fprintf(g_out, "    ee_pextuw(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x13: fprintf(g_out, "    ee_pcpyw(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x14: fprintf(g_out, "    ee_padduh(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x15: fprintf(g_out, "    ee_psubuh(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x16: fprintf(g_out, "    ee_pextuh(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x17: fprintf(g_out, "    ee_pcpyh(c, %u, %u);\n", in.rd, in.rs); return true;
            case 0x18: fprintf(g_out, "    ee_paddub(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x19: fprintf(g_out, "    ee_psubub(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x1A: fprintf(g_out, "    ee_pextub(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x1B: fprintf(g_out, "    ee_pcpyb(c, %u, %u);\n", in.rd, in.rs); return true;
            default: break;
            }
            break;

        /* MMI2: funct 0x09 */
        case 0x09:
            switch (in.sa) {
            case 0x00: fprintf(g_out, "    ee_pmaddw(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x04: fprintf(g_out, "    ee_psllw(c, %u, %u, %u);\n", in.rd, in.rt, in.rs); return true;
            case 0x05: fprintf(g_out, "    ee_psrlw(c, %u, %u, %u);\n", in.rd, in.rt, in.rs); return true;
            case 0x0C: fprintf(g_out, "    ee_pand(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x0D: fprintf(g_out, "    ee_pxor(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            default: break;
            }
            break;

        /* MMI3: funct 0x29 */
        case 0x29:
            switch (in.sa) {
            case 0x05: fprintf(g_out, "    ee_pmfhi(c, %u);\n", in.rd); return true;
            case 0x06: fprintf(g_out, "    ee_pmflo(c, %u);\n", in.rd); return true;
            case 0x10: fprintf(g_out, "    ee_pmaddh(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            case 0x09: fprintf(g_out, "    ee_pmultw(c, %u, %u, %u);\n", in.rd, in.rs, in.rt); return true;
            default: break;
            }
            break;

        default: break;
        }
        break;

    default:
        break;
    }

    return false;
}

static void emit_insn(u32 pc, const MipsInsn& in)
{
    if (emit_simple(pc, in)) { g_native++; return; }

    /* Fall back to the interpreter for exactly this instruction. */
    fprintf(g_out,
            "    c->pc = 0x%08Xu; c->npc = 0x%08Xu; ee_step_interp(c); return;   /* %08X */\n",
            pc, pc + 4, in.raw);
    g_fallback++;
}

static void emit_function(u32 entry, const std::set<u32>& addrs)
{
    std::set<u32> consumed;

    fprintf(g_out, "static void blk_%08X(EE_Core* c)\n{\n", entry);
    fprintf(g_out, "    int _taken;\n    u32 _tgt;\n    (void)_taken; (void)_tgt;\n");

    u32 last = entry;

    for (std::set<u32>::const_iterator it = addrs.begin(); it != addrs.end(); ++it) {
        u32 a = *it;
        last = a;

        if (consumed.count(a)) continue;

        fprintf(g_out, "L_%08X:;\n", a);

        MipsInsn in = mips_decode(rd32(a));
        Ctrl k = classify(in);

        if (!k.is_ctrl) { emit_insn(a, in); continue; }

        /* ---- control flow, delay-slot correct ---- */
        u32 ds = a + 4;

        if (k.indirect) {
            /* jr / jalr: capture the target before the delay slot runs. */
            fprintf(g_out, "    _tgt = (u32)ee_rd(c, %u);\n", in.rs);

            if (ds < last || addrs.count(ds)) {
                consumed.insert(ds);
                fprintf(g_out, "L_%08X:;\n", ds);
                MipsInsn dsi = mips_decode(rd32(ds));
                emit_insn(ds, dsi);
            }

            /* jalr links into $rd; jr links nowhere. */
            if (k.link) fprintf(g_out, "    ee_wr(c, %u, 0x%08Xu);\n", in.rd, a + 8);
            fprintf(g_out, "    c->pc = _tgt; c->npc = _tgt + 4; return;\n");
            continue;
        }

        if (k.uncond && !k.call) {
            u32 t = mips_jump_target(a, in.target);
            if (addrs.count(ds)) {
                consumed.insert(ds);
                fprintf(g_out, "L_%08X:;\n", ds);
                emit_insn(ds, mips_decode(rd32(ds)));
            }
            emit_transfer(t, addrs);
            continue;
        }

        if (k.call) {
            u32 t = mips_jump_target(a, in.target);
            if (addrs.count(ds)) {
                consumed.insert(ds);
                fprintf(g_out, "L_%08X:;\n", ds);
                emit_insn(ds, mips_decode(rd32(ds)));
            }
            fprintf(g_out, "    ee_wr(c, 31, 0x%08Xu);\n", a + 8);
            if (g_funcs.count(t)) {
                fprintf(g_out, "    c->pc = 0x%08Xu; c->npc = 0x%08Xu; blk_%08X(c);\n",
                        t, t + 4, t);
                fprintf(g_out, "    c->pc = 0x%08Xu; c->npc = 0x%08Xu;\n", a + 8, a + 12);
            } else {
                fprintf(g_out, "    c->pc = 0x%08Xu; c->npc = 0x%08Xu; return;\n", t, t + 4);
            }
            continue;
        }

        /* Conditional branch: evaluate the condition BEFORE the delay slot,
         * which is what the hardware does. */
        {
            const char* cond = "1";
            char buf[128];

            switch (in.op) {
            case OP_BEQ:  cond = NULL; snprintf(buf, sizeof buf, "ee_rd(c, %u) == ee_rd(c, %u)", in.rs, in.rt); break;
            case OP_BNE:  cond = NULL; snprintf(buf, sizeof buf, "ee_rd(c, %u) != ee_rd(c, %u)", in.rs, in.rt); break;
            case OP_BLEZ: cond = NULL; snprintf(buf, sizeof buf, "(s64)ee_rd(c, %u) <= 0", in.rs); break;
            case OP_BGTZ: cond = NULL; snprintf(buf, sizeof buf, "(s64)ee_rd(c, %u) > 0", in.rs); break;
            case OP_BEQL: cond = NULL; snprintf(buf, sizeof buf, "ee_rd(c, %u) == ee_rd(c, %u)", in.rs, in.rt); break;
            case OP_BNEL: cond = NULL; snprintf(buf, sizeof buf, "ee_rd(c, %u) != ee_rd(c, %u)", in.rs, in.rt); break;
            case OP_BLEZL:cond = NULL; snprintf(buf, sizeof buf, "(s64)ee_rd(c, %u) <= 0", in.rs); break;
            case OP_BGTZL:cond = NULL; snprintf(buf, sizeof buf, "(s64)ee_rd(c, %u) > 0", in.rs); break;
            case OP_REGIMM:
                cond = NULL;
                if (in.rt == R_BLTZ || in.rt == R_BLTZL || in.rt == R_BLTZAL || in.rt == R_BLTZALL)
                    snprintf(buf, sizeof buf, "(s64)ee_rd(c, %u) < 0", in.rs);
                else
                    snprintf(buf, sizeof buf, "(s64)ee_rd(c, %u) >= 0", in.rs);
                break;
            default:
                snprintf(buf, sizeof buf, "1");
                break;
            }

            u32 t = (in.op == OP_REGIMM) ? mips_branch_target(a, in.simm)
                                         : mips_branch_target(a, in.simm);

            fprintf(g_out, "    _taken = (%s);\n", cond ? cond : buf);

            if (k.likely) {
                /* Delay slot runs only when the branch is taken. */
                fprintf(g_out, "    if (_taken) {\n");
                if (addrs.count(ds)) {
                    consumed.insert(ds);
                    MipsInsn dsi = mips_decode(rd32(ds));
                    fprintf(g_out, "L_%08X:;\n", ds);
                    emit_insn(ds, dsi);
                }
                if (k.link) fprintf(g_out, "        ee_wr(c, 31, 0x%08Xu);\n", a + 8);
                if (addrs.count(t)) fprintf(g_out, "        goto L_%08X;\n", t);
                else fprintf(g_out, "        c->pc = 0x%08Xu; c->npc = 0x%08Xu; return;\n", t, t + 4);
                fprintf(g_out, "    }\n");
                /* Not taken: skip the delay slot and fall through. */
                if (addrs.count(a + 8)) fprintf(g_out, "    goto L_%08X;\n", a + 8);
                else fprintf(g_out, "    c->pc = 0x%08Xu; c->npc = 0x%08Xu; return;\n", a + 8, a + 12);
            } else {
                if (addrs.count(ds)) {
                    consumed.insert(ds);
                    fprintf(g_out, "L_%08X:;\n", ds);
                    emit_insn(ds, mips_decode(rd32(ds)));
                }
                if (k.link) fprintf(g_out, "    if (_taken) ee_wr(c, 31, 0x%08Xu);\n", a + 8);
                if (addrs.count(t)) fprintf(g_out, "    if (_taken) goto L_%08X;\n", t);
                else fprintf(g_out, "    if (_taken) { c->pc = 0x%08Xu; c->npc = 0x%08Xu; return; }\n", t, t + 4);
            }
        }
    }

    fprintf(g_out, "    c->pc = 0x%08Xu; c->npc = 0x%08Xu; return;\n", last + 4, last + 8);
    fprintf(g_out, "}\n\n");
    g_func_count++;
}

/* ------------------------------------------------------------------ main */

static void collect_functions(void)
{
    g_funcs.insert(g_img.entry);

    for (int i = 0; i < g_img.symbols_count; i++) {
        const ElfSymbol* s = &g_img.symbols[i];
        if ((s->info & 0xF) != 2) continue;      /* STT_FUNC */
        if (!s->value) continue;
        if (!in_code(s->value)) continue;
        g_funcs.insert(s->value);
    }

    /* Every direct call target is a function entry even without a symbol. */
    for (int i = 0; i < g_img.segments_count; i++) {
        const ElfSegment* s = &g_img.segments[i];
        if (!s->executable) continue;
        for (u32 a = s->vaddr; a + 4 <= s->vaddr + s->filesz; a += 4) {
            MipsInsn in = mips_decode(rd32(a));
            if (in.op == OP_JAL) {
                u32 t = mips_jump_target(a, in.target);
                if (in_code(t)) g_funcs.insert(t);
            }
        }
    }
}

int main(int argc, char** argv)
{
    if (argc < 3) {
        fprintf(stderr, "usage: %s <input.elf> <output.cpp> [--symbols out.txt]\n", argv[0]);
        return 2;
    }

    if (elf_load_file(&g_img, argv[1]) != 0) {
        fprintf(stderr, "error: %s\n", g_img.error);
        return 1;
    }

    if (!g_img.is_elf || g_img.machine != 8) {
        fprintf(stderr, "error: not a MIPS ELF32 image\n");
        return 1;
    }

    collect_functions();

    g_out = fopen(argv[2], "w");
    if (!g_out) { fprintf(stderr, "error: cannot write %s\n", argv[2]); return 1; }

    fprintf(g_out, "/* Generated by m2r-recompile from %s - do not edit. */\n", argv[1]);
    fprintf(g_out, "#include \"ee_core.h\"\n#include \"ee_ops.h\"\n#include \"ee_ops_mmi.h\"\n#include \"vu.h\"\n\n");

    /* Forward declarations so calls between functions resolve. */
    for (std::set<u32>::const_iterator it = g_funcs.begin(); it != g_funcs.end(); ++it)
        fprintf(g_out, "static void blk_%08X(EE_Core* c);\n", *it);
    fprintf(g_out, "\n");

    for (std::set<u32>::const_iterator it = g_funcs.begin(); it != g_funcs.end(); ++it) {
        std::set<u32> addrs;
        discover(*it, addrs);
        if (addrs.empty()) continue;
        emit_function(*it, addrs);
    }

    fprintf(g_out, "void ee_register_generated_blocks(EE_Core* c)\n{\n");
    for (std::set<u32>::const_iterator it = g_funcs.begin(); it != g_funcs.end(); ++it)
        fprintf(g_out, "    ee_map_block(c, 0x%08Xu, blk_%08X);\n", *it, *it);
    fprintf(g_out, "}\n");

    fclose(g_out);

    printf("recompiled %s\n", argv[1]);
    printf("  entry      : 0x%08X\n", g_img.entry);
    printf("  functions  : %u\n", g_func_count);
    printf("  native insn: %u\n", g_native);
    printf("  fallback   : %u\n", g_fallback);
    if (g_native + g_fallback)
        printf("  native %%   : %.1f\n",
               100.0 * (double)g_native / (double)(g_native + g_fallback));

    elf_free(&g_img);
    return 0;
}
