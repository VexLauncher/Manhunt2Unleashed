/* Manhunt 2: Reborn - EE instruction semantics.
 *
 * Every operation the R5900 can perform is implemented here exactly once, as a
 * `static inline` function. The static recompiler emits calls to these
 * functions and the runtime interpreter calls the same ones, which makes the
 * two execution paths semantically identical by construction.
 */
#ifndef M2R_EE_OPS_H
#define M2R_EE_OPS_H

#include "ee_core.h"
#include "vu.h"

#include <math.h>

/* ------------------------------------------------------------- registers */

static inline u64 ee_rd(EE_Core* c, u32 n)       { return c->r[n & 31]; }
static inline u64 ee_rdhi(EE_Core* c, u32 n)     { return c->rhi[n & 31]; }

/* Scalar results on the R5900 are sign extended from bit 63 into the upper
 * 64 bits of the 128-bit GPR. */
static inline void ee_wr(EE_Core* c, u32 n, u64 v)
{
    if (!n) return;
    c->r[n] = v;
    c->rhi[n] = ((s64)v < 0) ? ~0ull : 0ull;
}

static inline void ee_wr128(EE_Core* c, u32 n, u64 lo, u64 hi)
{
    if (!n) return;
    c->r[n] = lo;
    c->rhi[n] = hi;
}

static inline u64 ee_sext32(u32 v) { return (u64)(s64)(s32)v; }

/* ---------------------------------------------------------------- memory */

static inline u32 ee_addr(EE_Core* c, u32 rs, s32 off)
{
    return (u32)(ee_rd(c, rs) + (u64)(s64)off);
}

static inline void ee_lb (EE_Core* c, u32 rt, u32 rs, s32 off) { ee_wr(c, rt, (u64)(s64)(s8) ee_read8 (c, ee_addr(c, rs, off))); }
static inline void ee_lbu(EE_Core* c, u32 rt, u32 rs, s32 off) { ee_wr(c, rt, (u64)ee_read8 (c, ee_addr(c, rs, off))); }
static inline void ee_lh (EE_Core* c, u32 rt, u32 rs, s32 off) { ee_wr(c, rt, (u64)(s64)(s16)ee_read16(c, ee_addr(c, rs, off))); }
static inline void ee_lhu(EE_Core* c, u32 rt, u32 rs, s32 off) { ee_wr(c, rt, (u64)ee_read16(c, ee_addr(c, rs, off))); }
static inline void ee_lw (EE_Core* c, u32 rt, u32 rs, s32 off) { ee_wr(c, rt, ee_sext32(ee_read32(c, ee_addr(c, rs, off)))); }
static inline void ee_lwu(EE_Core* c, u32 rt, u32 rs, s32 off) { ee_wr(c, rt, (u64)ee_read32(c, ee_addr(c, rs, off))); }
static inline void ee_ld (EE_Core* c, u32 rt, u32 rs, s32 off) { ee_wr(c, rt, ee_read64(c, ee_addr(c, rs, off))); }

static inline void ee_lq (EE_Core* c, u32 rt, u32 rs, s32 off)
{
    u32 a = ee_addr(c, rs, off);
    ee_wr128(c, rt, ee_read64(c, a), ee_read64(c, a + 8));
}

static inline void ee_sb (EE_Core* c, u32 rt, u32 rs, s32 off) { ee_write8 (c, ee_addr(c, rs, off), (u8) ee_rd(c, rt)); }
static inline void ee_sh (EE_Core* c, u32 rt, u32 rs, s32 off) { ee_write16(c, ee_addr(c, rs, off), (u16)ee_rd(c, rt)); }
static inline void ee_sw (EE_Core* c, u32 rt, u32 rs, s32 off) { ee_write32(c, ee_addr(c, rs, off), (u32)ee_rd(c, rt)); }
static inline void ee_sd (EE_Core* c, u32 rt, u32 rs, s32 off) { ee_write64(c, ee_addr(c, rs, off), ee_rd(c, rt)); }

static inline void ee_sq (EE_Core* c, u32 rt, u32 rs, s32 off)
{
    u32 a = ee_addr(c, rs, off);
    ee_write64(c, a, ee_rd(c, rt));
    ee_write64(c, a + 8, ee_rdhi(c, rt));
}

/* Unaligned accesses. On a little-endian MIPS the LWL/LWR roles are mirrored
 * relative to big-endian: the canonical unaligned load is
 *     lwl rt, 3(addr) ; lwr rt, 0(addr)  */
static inline void ee_lwl(EE_Core* c, u32 rt, u32 rs, s32 off)
{
    u32 addr = ee_addr(c, rs, off);
    u32 word = ee_read32(c, addr & ~3u);
    u32 b    = addr & 3u;
    u32 sh   = 8u * (3u - b);
    u64 mask = (sh == 0) ? 0ull : ((1ull << sh) - 1ull);
    ee_wr(c, rt, ee_sext32((u32)(((u64)word << sh) | (ee_rd(c, rt) & mask))));
}

static inline void ee_lwr(EE_Core* c, u32 rt, u32 rs, s32 off)
{
    u32 addr = ee_addr(c, rs, off);
    u32 word = ee_read32(c, addr & ~3u);
    u32 b    = addr & 3u;
    u32 v;
    if (b == 0) {
        v = word;
    } else {
        u32 sh = 8u * b;
        v = (u32)((ee_rd(c, rt) & ~(0xFFFFFFFFu >> sh)) | (word >> sh));
    }
    ee_wr(c, rt, ee_sext32(v));
}

static inline void ee_swl(EE_Core* c, u32 rt, u32 rs, s32 off)
{
    u32 addr = ee_addr(c, rs, off);
    u32 b    = addr & 3u;
    u32 mem  = ee_read32(c, addr & ~3u);
    u32 val  = (u32)ee_rd(c, rt);
    switch (b) {
    case 0: mem = (mem & 0xFFFFFF00u) | (val >> 24); break;
    case 1: mem = (mem & 0xFFFF0000u) | (val >> 16); break;
    case 2: mem = (mem & 0xFF000000u) | (val >> 8);  break;
    default: mem = val; break;
    }
    ee_write32(c, addr & ~3u, mem);
}

static inline void ee_swr(EE_Core* c, u32 rt, u32 rs, s32 off)
{
    u32 addr = ee_addr(c, rs, off);
    u32 b    = addr & 3u;
    u32 mem  = ee_read32(c, addr & ~3u);
    u32 val  = (u32)ee_rd(c, rt);
    switch (b) {
    case 0: mem = val; break;
    case 1: mem = (mem & 0x000000FFu) | (val << 8);  break;
    case 2: mem = (mem & 0x0000FFFFu) | (val << 16); break;
    default: mem = (mem & 0x00FFFFFFu) | (val << 24); break;
    }
    ee_write32(c, addr & ~3u, mem);
}

static inline void ee_ldl(EE_Core* c, u32 rt, u32 rs, s32 off)
{
    u32 addr = ee_addr(c, rs, off);
    u64 word = ee_read64(c, addr & ~7u);
    u32 b    = addr & 7u;
    u32 sh   = 8u * (7u - b);
    u64 mask = (sh == 0) ? 0ull : ((1ull << sh) - 1ull);
    ee_wr(c, rt, (word << sh) | (ee_rd(c, rt) & mask));
}

static inline void ee_ldr(EE_Core* c, u32 rt, u32 rs, s32 off)
{
    u32 addr = ee_addr(c, rs, off);
    u64 word = ee_read64(c, addr & ~7u);
    u32 b    = addr & 7u;
    u64 v;
    if (b == 0) {
        v = word;
    } else {
        u32 sh = 8u * b;
        v = (ee_rd(c, rt) & ~(0xFFFFFFFFFFFFFFFFull >> sh)) | (word >> sh);
    }
    ee_wr(c, rt, v);
}

static inline void ee_sdl(EE_Core* c, u32 rt, u32 rs, s32 off)
{
    u32 addr = ee_addr(c, rs, off);
    u32 b    = addr & 7u;
    u64 mem  = ee_read64(c, addr & ~7u);
    u64 val  = ee_rd(c, rt);
    u32 sh   = 8u * (7u - b);
    u64 mask = (sh == 0) ? 0ull : ((1ull << sh) - 1ull);
    mem = (mem & mask) | (val >> sh);
    ee_write64(c, addr & ~7u, mem);
}

static inline void ee_sdr(EE_Core* c, u32 rt, u32 rs, s32 off)
{
    u32 addr = ee_addr(c, rs, off);
    u32 b    = addr & 7u;
    u64 mem  = ee_read64(c, addr & ~7u);
    u64 val  = ee_rd(c, rt);
    if (b == 0) {
        mem = val;
    } else {
        u32 sh = 8u * b;
        mem = (mem & ~(0xFFFFFFFFFFFFFFFFull >> sh)) | (val << sh);
    }
    ee_write64(c, addr & ~7u, mem);
}

/* COP1 loads/stores. */
static inline void ee_lwc1(EE_Core* c, u32 ft, u32 rs, s32 off)
{
    u32 bits = ee_read32(c, ee_addr(c, rs, off));
    memcpy(&c->f[ft & 31], &bits, 4);
}
static inline void ee_swc1(EE_Core* c, u32 ft, u32 rs, s32 off)
{
    u32 bits;
    memcpy(&bits, &c->f[ft & 31], 4);
    ee_write32(c, ee_addr(c, rs, off), bits);
}
static inline void ee_ldc1(EE_Core* c, u32 ft, u32 rs, s32 off)
{
    u32 a = ee_addr(c, rs, off);
    u32 lo = ee_read32(c, a);
    u32 hi = ee_read32(c, a + 4);
    memcpy(&c->f[ft & 31], &lo, 4);
    memcpy(&c->f[(ft + 1) & 31], &hi, 4);
}
static inline void ee_sdc1(EE_Core* c, u32 ft, u32 rs, s32 off)
{
    u32 a = ee_addr(c, rs, off);
    u32 lo, hi;
    memcpy(&lo, &c->f[ft & 31], 4);
    memcpy(&hi, &c->f[(ft + 1) & 31], 4);
    ee_write32(c, a, lo);
    ee_write32(c, a + 4, hi);
}

/* ------------------------------------------------------------ arithmetic */

static inline void ee_addu (EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr(c, rd, ee_sext32((u32)ee_rd(c, rs) + (u32)ee_rd(c, rt))); }
static inline void ee_subu (EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr(c, rd, ee_sext32((u32)ee_rd(c, rs) - (u32)ee_rd(c, rt))); }
static inline void ee_daddu(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr(c, rd, ee_rd(c, rs) + ee_rd(c, rt)); }
static inline void ee_dsubu(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr(c, rd, ee_rd(c, rs) - ee_rd(c, rt)); }

static inline void ee_and (EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr(c, rd, ee_rd(c, rs) & ee_rd(c, rt)); }
static inline void ee_or  (EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr(c, rd, ee_rd(c, rs) | ee_rd(c, rt)); }
static inline void ee_xor_ (EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr(c, rd, ee_rd(c, rs) ^ ee_rd(c, rt)); }
static inline void ee_nor (EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr(c, rd, ~(ee_rd(c, rs) | ee_rd(c, rt))); }

static inline void ee_slt (EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr(c, rd, ((s64)ee_rd(c, rs) < (s64)ee_rd(c, rt)) ? 1u : 0u); }
static inline void ee_sltu(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr(c, rd, (ee_rd(c, rs) < ee_rd(c, rt)) ? 1u : 0u); }

static inline void ee_addi (EE_Core* c, u32 rt, u32 rs, s32 imm) { ee_wr(c, rt, ee_sext32((u32)ee_rd(c, rs) + (u32)imm)); }
static inline void ee_addiu(EE_Core* c, u32 rt, u32 rs, s32 imm) { ee_wr(c, rt, ee_sext32((u32)ee_rd(c, rs) + (u32)imm)); }
static inline void ee_daddi (EE_Core* c, u32 rt, u32 rs, s32 imm) { ee_wr(c, rt, ee_rd(c, rs) + (u64)(s64)imm); }
static inline void ee_daddiu(EE_Core* c, u32 rt, u32 rs, s32 imm) { ee_wr(c, rt, ee_rd(c, rs) + (u64)(s64)imm); }
static inline void ee_slti (EE_Core* c, u32 rt, u32 rs, s32 imm) { ee_wr(c, rt, ((s64)ee_rd(c, rs) < (s64)imm) ? 1u : 0u); }
static inline void ee_sltiu(EE_Core* c, u32 rt, u32 rs, s32 imm) { ee_wr(c, rt, (ee_rd(c, rs) < (u64)(s64)imm) ? 1u : 0u); }
static inline void ee_andi (EE_Core* c, u32 rt, u32 rs, u32 imm) { ee_wr(c, rt, ee_rd(c, rs) & (u64)imm); }
static inline void ee_ori  (EE_Core* c, u32 rt, u32 rs, u32 imm) { ee_wr(c, rt, ee_rd(c, rs) | (u64)imm); }
static inline void ee_xori (EE_Core* c, u32 rt, u32 rs, u32 imm) { ee_wr(c, rt, ee_rd(c, rs) ^ (u64)imm); }
static inline void ee_lui  (EE_Core* c, u32 rt, u32 imm)         { ee_wr(c, rt, ee_sext32(imm << 16)); }

/* ---------------------------------------------------------------- shifts */

static inline void ee_sll (EE_Core* c, u32 rd, u32 rt, u32 sa) { ee_wr(c, rd, ee_sext32((u32)ee_rd(c, rt) << (sa & 31))); }
static inline void ee_srl (EE_Core* c, u32 rd, u32 rt, u32 sa) { ee_wr(c, rd, ee_sext32((u32)ee_rd(c, rt) >> (sa & 31))); }
static inline void ee_sra (EE_Core* c, u32 rd, u32 rt, u32 sa) { ee_wr(c, rd, (u64)(s64)((s32)ee_rd(c, rt) >> (sa & 31))); }
static inline void ee_sllv(EE_Core* c, u32 rd, u32 rt, u32 rs) { ee_sll(c, rd, rt, (u32)ee_rd(c, rs) & 31); }
static inline void ee_srlv(EE_Core* c, u32 rd, u32 rt, u32 rs) { ee_srl(c, rd, rt, (u32)ee_rd(c, rs) & 31); }
static inline void ee_srav(EE_Core* c, u32 rd, u32 rt, u32 rs) { ee_sra(c, rd, rt, (u32)ee_rd(c, rs) & 31); }

static inline void ee_dsll(EE_Core* c, u32 rd, u32 rt, u32 sa)
{
    u32 s = sa & 63;
    ee_wr(c, rd, s ? (ee_rd(c, rt) << s) : ee_rd(c, rt));
}
static inline void ee_dsrl(EE_Core* c, u32 rd, u32 rt, u32 sa)
{
    u32 s = sa & 63;
    ee_wr(c, rd, s ? (ee_rd(c, rt) >> s) : ee_rd(c, rt));
}
static inline void ee_dsra(EE_Core* c, u32 rd, u32 rt, u32 sa)
{
    u32 s = sa & 63;
    ee_wr(c, rd, s ? (u64)((s64)ee_rd(c, rt) >> s) : ee_rd(c, rt));
}
static inline void ee_dsll32(EE_Core* c, u32 rd, u32 rt, u32 sa)
{
    u32 s = (sa & 31) + 32;
    ee_wr(c, rd, s >= 64 ? 0ull : (ee_rd(c, rt) << s));
}
static inline void ee_dsrl32(EE_Core* c, u32 rd, u32 rt, u32 sa)
{
    u32 s = (sa & 31) + 32;
    ee_wr(c, rd, s >= 64 ? 0ull : (ee_rd(c, rt) >> s));
}
static inline void ee_dsra32(EE_Core* c, u32 rd, u32 rt, u32 sa)
{
    u32 s = (sa & 31) + 32;
    ee_wr(c, rd, s >= 64 ? (((s64)ee_rd(c, rt) < 0) ? ~0ull : 0ull) : (u64)((s64)ee_rd(c, rt) >> s));
}
static inline void ee_dsllv(EE_Core* c, u32 rd, u32 rt, u32 rs) { ee_dsll(c, rd, rt, (u32)ee_rd(c, rs) & 63); }
static inline void ee_dsrlv(EE_Core* c, u32 rd, u32 rt, u32 rs) { ee_dsrl(c, rd, rt, (u32)ee_rd(c, rs) & 63); }
static inline void ee_dsrav(EE_Core* c, u32 rd, u32 rt, u32 rs) { ee_dsra(c, rd, rt, (u32)ee_rd(c, rs) & 63); }

static inline void ee_movz(EE_Core* c, u32 rd, u32 rs, u32 rt) { if (ee_rd(c, rt) == 0) ee_wr(c, rd, ee_rd(c, rs)); }
static inline void ee_movn(EE_Core* c, u32 rd, u32 rs, u32 rt) { if (ee_rd(c, rt) != 0) ee_wr(c, rd, ee_rd(c, rs)); }

/* ------------------------------------------------------- multiply/divide */

static inline void ee_mult(EE_Core* c, u32 rs, u32 rt)
{
    s64 p = (s64)(s32)ee_rd(c, rs) * (s64)(s32)ee_rd(c, rt);
    c->lo = (u64)(s64)(s32)(p & 0xFFFFFFFFll);
    c->hi = (u64)(s64)(s32)((p >> 32) & 0xFFFFFFFFll);
}

static inline void ee_multu(EE_Core* c, u32 rs, u32 rt)
{
    u64 p = (u64)(u32)ee_rd(c, rs) * (u64)(u32)ee_rd(c, rt);
    c->lo = (u64)(u32)(p & 0xFFFFFFFFu);
    c->hi = (u64)(u32)((p >> 32) & 0xFFFFFFFFu);
}

static inline void ee_div(EE_Core* c, u32 rs, u32 rt)
{
    s32 a = (s32)ee_rd(c, rs), b = (s32)ee_rd(c, rt);
    if (b == 0) {
        c->lo = (u64)(s64)(s32)((a >= 0) ? -1 : 1);
        c->hi = (u64)(s64)(s32)a;
    } else if (a == (s32)0x80000000 && b == -1) {
        c->lo = (u64)(s64)(s32)0x80000000;
        c->hi = 0;
    } else {
        c->lo = (u64)(s64)(s32)(a / b);
        c->hi = (u64)(s64)(s32)(a % b);
    }
}

static inline void ee_divu(EE_Core* c, u32 rs, u32 rt)
{
    u32 a = (u32)ee_rd(c, rs), b = (u32)ee_rd(c, rt);
    if (b == 0) {
        c->lo = (u64)0xFFFFFFFFFFFFFFFFull;
        c->hi = (u64)(u32)a;
    } else {
        c->lo = (u64)(u32)(a / b);
        c->hi = (u64)(u32)(a % b);
    }
}

static inline void ee_mfhi(EE_Core* c, u32 rd) { ee_wr(c, rd, c->hi); }
static inline void ee_mflo(EE_Core* c, u32 rd) { ee_wr(c, rd, c->lo); }
static inline void ee_mthi(EE_Core* c, u32 rs) { c->hi = ee_rd(c, rs); }
static inline void ee_mtlo(EE_Core* c, u32 rs) { c->lo = ee_rd(c, rs); }
static inline void ee_mfsa(EE_Core* c, u32 rd) { ee_wr(c, rd, (u64)c->sa); }
static inline void ee_mtsa(EE_Core* c, u32 rs) { c->sa = (u32)ee_rd(c, rs) & 31; }

/* ------------------------------------------------------------- COP0 core */

static inline u32 ee_mfc0(EE_Core* c, u32 rt, u32 rd)
{
    u32 v = 0;
    switch (rd) {
    case 0:  v = c->cp0_index;    break;
    case 1:  v = c->cp0_random;   break;
    case 2:  v = c->cp0_entrylo0; break;
    case 3:  v = c->cp0_entrylo1; break;
    case 4:  v = c->cp0_context;  break;
    case 5:  v = c->cp0_pagemask; break;
    case 6:  v = c->cp0_wired;    break;
    case 8:  v = c->cp0_badvaddr; break;
    case 9:  v = c->cp0_count;    break;
    case 10: v = c->cp0_entryhi;  break;
    case 11: v = c->cp0_compare;  break;
    case 12: v = c->cp0_status;   break;
    case 13: v = c->cp0_cause;    break;
    case 14: v = c->cp0_epc;      break;
    case 15: v = c->cp0_prid;     break;
    case 16: v = c->cp0_config;   break;
    case 28: v = c->cp0_taglo;    break;
    case 29: v = c->cp0_taghi;    break;
    case 30: v = c->cp0_errorepc; break;
    default: v = 0; break;
    }
    return v;
}

static inline void ee_mtc0(EE_Core* c, u32 rt, u32 rd, u32 v)
{
    switch (rd) {
    case 0:  c->cp0_index    = v; break;
    case 2:  c->cp0_entrylo0 = v; break;
    case 3:  c->cp0_entrylo1 = v; break;
    case 4:  c->cp0_context  = v; break;
    case 5:  c->cp0_pagemask = v; break;
    case 6:  c->cp0_wired    = v; break;
    case 9:  c->cp0_count    = v; break;
    case 10: c->cp0_entryhi  = v; break;
    case 11: c->cp0_compare  = v; break;
    case 12: c->cp0_status   = v; break;
    case 13: c->cp0_cause    = v; break;
    case 14: c->cp0_epc      = v; break;
    case 16: c->cp0_config   = v; break;
    case 28: c->cp0_taglo    = v; break;
    case 29: c->cp0_taghi    = v; break;
    case 30: c->cp0_errorepc = v; break;
    default: break;
    }
    (void)rt;
}

void ee_tlb_write(EE_Core* c, int index, int random);
void ee_tlb_read(EE_Core* c);

/* ------------------------------------------------------------- COP1 FPU */

static inline void ee_fpu_add(EE_Core* c, u32 fd, u32 fs, u32 ft) { c->f[fd] = c->f[fs] + c->f[ft]; }
static inline void ee_fpu_sub(EE_Core* c, u32 fd, u32 fs, u32 ft) { c->f[fd] = c->f[fs] - c->f[ft]; }
static inline void ee_fpu_mul(EE_Core* c, u32 fd, u32 fs, u32 ft) { c->f[fd] = c->f[fs] * c->f[ft]; }
static inline void ee_fpu_div(EE_Core* c, u32 fd, u32 fs, u32 ft)
{
    if (c->f[ft] == 0.0f) {
        c->fpu_acc |= 0x10;  /* divide by zero flag */
        c->f[fd] = (c->f[fs] == 0.0f) ? 0.0f : ((c->f[fs] > 0.0f) ? 3.4e38f : -3.4e38f);
        return;
    }
    c->f[fd] = c->f[fs] / c->f[ft];
}
static inline void ee_fpu_sqrt(EE_Core* c, u32 fd, u32 ft)
{
    if (c->f[ft] < 0.0f) { c->fpu_acc |= 0x10; c->f[fd] = 0.0f; return; }
    c->f[fd] = sqrtf(c->f[ft]);
}
static inline void ee_fpu_abs(EE_Core* c, u32 fd, u32 fs) { c->f[fd] = fabsf(c->f[fs]); }
static inline void ee_fpu_mov(EE_Core* c, u32 fd, u32 fs) { c->f[fd] = c->f[fs]; }
static inline void ee_fpu_neg(EE_Core* c, u32 fd, u32 fs) { c->f[fd] = -c->f[fs]; }
static inline void ee_fpu_max(EE_Core* c, u32 fd, u32 fs, u32 ft) { c->f[fd] = (c->f[fs] > c->f[ft]) ? c->f[fs] : c->f[ft]; }
static inline void ee_fpu_min(EE_Core* c, u32 fd, u32 fs, u32 ft) { c->f[fd] = (c->f[fs] < c->f[ft]) ? c->f[fs] : c->f[ft]; }

static inline void ee_fpu_cvt_w(EE_Core* c, u32 fd, u32 fs)
{
    float v = c->f[fs];
    s32 out;
    if (!(v == v)) out = 0;                          /* NaN */
    else if (v >= 2147483647.0f) out = 0x7FFFFFFF;
    else if (v <= -2147483648.0f) out = (s32)0x80000000;
    else out = (s32)(v < 0.0f ? (v - 0.5f) : (v + 0.5f));
    memcpy(&c->f[fd], &out, 4);
}

static inline void ee_fpu_cvt_s(EE_Core* c, u32 fd, u32 fs)
{
    s32 bits;
    memcpy(&bits, &c->f[fs], 4);
    c->f[fd] = (float)bits;
}

/* Conditional compare: sets the FPU condition code in FCR31. */
static inline void ee_fpu_cond(EE_Core* c, u32 cond, u32 fs, u32 ft)
{
    float a = c->f[fs], b = c->f[ft];
    int unordered = (a != a) || (b != b);
    int r = 0;
    switch (cond & 0x3F) {
    case 0x00: r = 0; break;                        /* F   */
    case 0x01: r = unordered; break;                /* UN  */
    case 0x02: r = !unordered && a == b; break;     /* EQ  */
    case 0x03: r = unordered || a == b; break;      /* UEQ */
    case 0x04: r = !unordered && a < b; break;      /* OLT */
    case 0x05: r = unordered || a < b; break;       /* ULT */
    case 0x06: r = !unordered && a <= b; break;     /* OLE */
    case 0x07: r = unordered || a <= b; break;      /* ULE */
    case 0x08: r = unordered; break;                /* SF  */
    case 0x09: r = !unordered; break;               /* NGLE*/
    case 0x0A: r = !unordered && a == b; break;     /* SEQ */
    case 0x0B: r = unordered || a == b; break;      /* NGL */
    case 0x0C: r = !unordered && a < b; break;      /* LT  */
    case 0x0D: r = unordered || a < b; break;       /* NGE */
    case 0x0E: r = !unordered && a <= b; break;     /* LE  */
    case 0x0F: r = unordered || a <= b; break;      /* NGT */
    default:   r = 0; break;
    }
    if (r) c->fcr[31] |= 0x00800000u;
    else   c->fcr[31] &= ~0x00800000u;
}

static inline u32 ee_cfc1(EE_Core* c, u32 rd) { return c->fcr[rd & 31]; }
static inline void ee_ctc1(EE_Core* c, u32 rd, u32 v) { c->fcr[rd & 31] = v; }
static inline u32 ee_mfc1(EE_Core* c, u32 fs) { u32 v; memcpy(&v, &c->f[fs], 4); return v; }
static inline void ee_mtc1(EE_Core* c, u32 fs, u32 v) { memcpy(&c->f[fs], &v, 4); }

/* ------------------------------------------------------ unaligned helpers
 * `ee_trap_unsupported` is emitted by the recompiler for encodings that are
 * not implemented. It never silently produces a wrong result. */
void ee_trap_unsupported(EE_Core* c, u32 pc, u32 insn);

#endif /* M2R_EE_OPS_H */
