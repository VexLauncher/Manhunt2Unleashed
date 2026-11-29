/* Manhunt 2: Reborn - MMI (multimedia) instruction semantics.
 *
 * The R5900 adds 128-bit SIMD to MIPS III. Game code uses the packed
 * integer ops heavily for vertex, animation and matrix math, so these are
 * implemented rather than trapped. Each primitive works on one 64-bit half
 * and is applied to both halves by the ee_* wrappers.
 */
#ifndef M2R_EE_OPS_MMI_H
#define M2R_EE_OPS_MMI_H

#include "ee_ops.h"

/* ------------------------------------------------------------- saturating */
static inline s32 sat_s32(s64 v) { return v > 2147483647LL ? 2147483647 : (v < -2147483648LL ? (s32)-2147483648LL : (s32)v); }
static inline s16 sat_s16(s32 v) { return v > 32767 ? 32767 : (v < -32768 ? -32768 : (s16)v); }
static inline s8  sat_s8 (s32 v) { return v > 127 ? 127 : (v < -128 ? -128 : (s8)v); }
static inline u32 sat_u32(s64 v) { return v > 4294967295LL ? 0xFFFFFFFFu : (v < 0 ? 0 : (u32)v); }
static inline u16 sat_u16(s32 v) { return v > 65535 ? 65535 : (v < 0 ? 0 : (u16)v); }
static inline u8  sat_u8 (s32 v) { return v > 255 ? 255 : (v < 0 ? 0 : (u8)v); }

/* ------------------------------------------------------------ word lanes */
static inline u64 pk_addw(u64 a, u64 b)
{
    u64 r = 0;
    for (int i = 0; i < 2; i++) r |= (u64)(u32)((a >> (32 * i)) + (b >> (32 * i))) << (32 * i);
    return r;
}
static inline u64 pk_subw(u64 a, u64 b)
{
    u64 r = 0;
    for (int i = 0; i < 2; i++) r |= (u64)(u32)((a >> (32 * i)) - (b >> (32 * i))) << (32 * i);
    return r;
}
static inline u64 pk_cgtw(u64 a, u64 b)
{
    u64 r = 0;
    for (int i = 0; i < 2; i++)
        if ((s32)(a >> (32 * i)) > (s32)(b >> (32 * i))) r |= 0xFFFFFFFFull << (32 * i);
    return r;
}
static inline u64 pk_maxw(u64 a, u64 b)
{
    u64 r = 0;
    for (int i = 0; i < 2; i++) {
        s32 x = (s32)(a >> (32 * i)), y = (s32)(b >> (32 * i));
        r |= (u64)(u32)(x > y ? x : y) << (32 * i);
    }
    return r;
}
static inline u64 pk_minw(u64 a, u64 b)
{
    u64 r = 0;
    for (int i = 0; i < 2; i++) {
        s32 x = (s32)(a >> (32 * i)), y = (s32)(b >> (32 * i));
        r |= (u64)(u32)(x < y ? x : y) << (32 * i);
    }
    return r;
}
static inline u64 pk_ceqw(u64 a, u64 b)
{
    u64 r = 0;
    for (int i = 0; i < 2; i++)
        if (((u32)(a >> (32 * i))) == ((u32)(b >> (32 * i)))) r |= 0xFFFFFFFFull << (32 * i);
    return r;
}
static inline u64 pk_addsw(u64 a, u64 b)
{
    u64 r = 0;
    for (int i = 0; i < 2; i++)
        r |= (u64)(u32)sat_s32((s64)(s32)(a >> (32 * i)) + (s64)(s32)(b >> (32 * i))) << (32 * i);
    return r;
}
static inline u64 pk_subsw(u64 a, u64 b)
{
    u64 r = 0;
    for (int i = 0; i < 2; i++)
        r |= (u64)(u32)sat_s32((s64)(s32)(a >> (32 * i)) - (s64)(s32)(b >> (32 * i))) << (32 * i);
    return r;
}
static inline u64 pk_adduw(u64 a, u64 b)
{
    u64 r = 0;
    for (int i = 0; i < 2; i++)
        r |= (u64)sat_u32((s64)(u32)(a >> (32 * i)) + (s64)(u32)(b >> (32 * i))) << (32 * i);
    return r;
}
static inline u64 pk_subuw(u64 a, u64 b)
{
    u64 r = 0;
    for (int i = 0; i < 2; i++)
        r |= (u64)sat_u32((s64)(u32)(a >> (32 * i)) - (s64)(u32)(b >> (32 * i))) << (32 * i);
    return r;
}
static inline u64 pk_absw(u64 a)
{
    u64 r = 0;
    for (int i = 0; i < 2; i++) {
        s32 x = (s32)(a >> (32 * i));
        r |= (u64)(u32)(x < 0 ? -x : x) << (32 * i);
    }
    return r;
}

/* ---------------------------------------------------------- halfword lanes */
static inline u64 pk_addh(u64 a, u64 b)
{
    u64 r = 0;
    for (int i = 0; i < 4; i++) r |= (u64)(u16)((a >> (16 * i)) + (b >> (16 * i))) << (16 * i);
    return r;
}
static inline u64 pk_subh(u64 a, u64 b)
{
    u64 r = 0;
    for (int i = 0; i < 4; i++) r |= (u64)(u16)((a >> (16 * i)) - (b >> (16 * i))) << (16 * i);
    return r;
}
static inline u64 pk_cgth(u64 a, u64 b)
{
    u64 r = 0;
    for (int i = 0; i < 4; i++)
        if ((s16)(a >> (16 * i)) > (s16)(b >> (16 * i))) r |= 0xFFFFull << (16 * i);
    return r;
}
static inline u64 pk_maxh(u64 a, u64 b)
{
    u64 r = 0;
    for (int i = 0; i < 4; i++) {
        s16 x = (s16)(a >> (16 * i)), y = (s16)(b >> (16 * i));
        r |= (u64)(u16)(x > y ? x : y) << (16 * i);
    }
    return r;
}
static inline u64 pk_minh(u64 a, u64 b)
{
    u64 r = 0;
    for (int i = 0; i < 4; i++) {
        s16 x = (s16)(a >> (16 * i)), y = (s16)(b >> (16 * i));
        r |= (u64)(u16)(x < y ? x : y) << (16 * i);
    }
    return r;
}
static inline u64 pk_ceqh(u64 a, u64 b)
{
    u64 r = 0;
    for (int i = 0; i < 4; i++)
        if ((u16)(a >> (16 * i)) == (u16)(b >> (16 * i))) r |= 0xFFFFull << (16 * i);
    return r;
}
static inline u64 pk_addsh(u64 a, u64 b)
{
    u64 r = 0;
    for (int i = 0; i < 4; i++)
        r |= (u64)(u16)sat_s16((s32)(s16)(a >> (16 * i)) + (s32)(s16)(b >> (16 * i))) << (16 * i);
    return r;
}
static inline u64 pk_subsh(u64 a, u64 b)
{
    u64 r = 0;
    for (int i = 0; i < 4; i++)
        r |= (u64)(u16)sat_s16((s32)(s16)(a >> (16 * i)) - (s32)(s16)(b >> (16 * i))) << (16 * i);
    return r;
}
static inline u64 pk_adduh(u64 a, u64 b)
{
    u64 r = 0;
    for (int i = 0; i < 4; i++)
        r |= (u64)(u16)sat_u16((s32)(u16)(a >> (16 * i)) + (s32)(u16)(b >> (16 * i))) << (16 * i);
    return r;
}
static inline u64 pk_subuh(u64 a, u64 b)
{
    u64 r = 0;
    for (int i = 0; i < 4; i++)
        r |= (u64)(u16)sat_u16((s32)(u16)(a >> (16 * i)) - (s32)(u16)(b >> (16 * i))) << (16 * i);
    return r;
}
static inline u64 pk_absh(u64 a)
{
    u64 r = 0;
    for (int i = 0; i < 4; i++) {
        s16 x = (s16)(a >> (16 * i));
        r |= (u64)(u16)(x < 0 ? -x : x) << (16 * i);
    }
    return r;
}

/* -------------------------------------------------------------- byte lanes */
static inline u64 pk_addb(u64 a, u64 b)
{
    u64 r = 0;
    for (int i = 0; i < 8; i++) r |= (u64)(u8)((a >> (8 * i)) + (b >> (8 * i))) << (8 * i);
    return r;
}
static inline u64 pk_subb(u64 a, u64 b)
{
    u64 r = 0;
    for (int i = 0; i < 8; i++) r |= (u64)(u8)((a >> (8 * i)) - (b >> (8 * i))) << (8 * i);
    return r;
}
static inline u64 pk_cgtb(u64 a, u64 b)
{
    u64 r = 0;
    for (int i = 0; i < 8; i++)
        if ((s8)(a >> (8 * i)) > (s8)(b >> (8 * i))) r |= 0xFFull << (8 * i);
    return r;
}
static inline u64 pk_ceqb(u64 a, u64 b)
{
    u64 r = 0;
    for (int i = 0; i < 8; i++)
        if ((u8)(a >> (8 * i)) == (u8)(b >> (8 * i))) r |= 0xFFull << (8 * i);
    return r;
}
static inline u64 pk_addsb(u64 a, u64 b)
{
    u64 r = 0;
    for (int i = 0; i < 8; i++)
        r |= (u64)(u8)sat_s8((s32)(s8)(a >> (8 * i)) + (s32)(s8)(b >> (8 * i))) << (8 * i);
    return r;
}
static inline u64 pk_subsb(u64 a, u64 b)
{
    u64 r = 0;
    for (int i = 0; i < 8; i++)
        r |= (u64)(u8)sat_s8((s32)(s8)(a >> (8 * i)) - (s32)(s8)(b >> (8 * i))) << (8 * i);
    return r;
}
static inline u64 pk_addub(u64 a, u64 b)
{
    u64 r = 0;
    for (int i = 0; i < 8; i++)
        r |= (u64)(u8)sat_u8((s32)(u8)(a >> (8 * i)) + (s32)(u8)(b >> (8 * i))) << (8 * i);
    return r;
}
static inline u64 pk_subub(u64 a, u64 b)
{
    u64 r = 0;
    for (int i = 0; i < 8; i++)
        r |= (u64)(u8)sat_u8((s32)(u8)(a >> (8 * i)) - (s32)(u8)(b >> (8 * i))) << (8 * i);
    return r;
}
static inline u64 pk_absb(u64 a)
{
    u64 r = 0;
    for (int i = 0; i < 8; i++) {
        s8 x = (s8)(a >> (8 * i));
        r |= (u64)(u8)(x < 0 ? -x : x) << (8 * i);
    }
    return r;
}

/* ------------------------------------------------------------- interleave */
static inline u64 pk_extlw(u64 a, u64 b) { return (a & 0xFFFFFFFFull) | (b << 32); }
static inline u64 pk_extuw(u64 a, u64 b) { return (a >> 32) | ((b >> 32) << 32); }
static inline u64 pk_extlh(u64 a, u64 b)
{
    u64 r = 0;
    for (int i = 0; i < 2; i++) {
        r |= (u64)(u16)(a >> (16 * i)) << (32 * i);
        r |= (u64)(u16)(b >> (16 * i)) << (32 * i + 16);
    }
    return r;
}
static inline u64 pk_extuh(u64 a, u64 b)
{
    u64 r = 0;
    for (int i = 0; i < 2; i++) {
        r |= (u64)(u16)(a >> (16 * (i + 2))) << (32 * i);
        r |= (u64)(u16)(b >> (16 * (i + 2))) << (32 * i + 16);
    }
    return r;
}
static inline u64 pk_extlb(u64 a, u64 b)
{
    u64 r = 0;
    for (int i = 0; i < 4; i++) {
        r |= (u64)(u8)(a >> (8 * i)) << (16 * i);
        r |= (u64)(u8)(b >> (8 * i)) << (16 * i + 8);
    }
    return r;
}
static inline u64 pk_extub(u64 a, u64 b)
{
    u64 r = 0;
    for (int i = 0; i < 4; i++) {
        r |= (u64)(u8)(a >> (8 * (i + 4))) << (16 * i);
        r |= (u64)(u8)(b >> (8 * (i + 4))) << (16 * i + 8);
    }
    return r;
}
static inline u64 pk_pcpyh(u64 a) { return (a & 0xFFFFull) * 0x0001000100010001ull; }
static inline u64 pk_pcpyb(u64 a) { return (a & 0xFFull) * 0x0101010101010101ull; }

/* ------------------------------------------------------------ 128-bit ops */
static inline void ee_paddw(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr128(c, rd, pk_addw(c->r[rs], c->r[rt]), pk_addw(c->rhi[rs], c->rhi[rt])); }
static inline void ee_psubw(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr128(c, rd, pk_subw(c->r[rs], c->r[rt]), pk_subw(c->rhi[rs], c->rhi[rt])); }
static inline void ee_pcgtw(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr128(c, rd, pk_cgtw(c->r[rs], c->r[rt]), pk_cgtw(c->rhi[rs], c->rhi[rt])); }
static inline void ee_pmaxw(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr128(c, rd, pk_maxw(c->r[rs], c->r[rt]), pk_maxw(c->rhi[rs], c->rhi[rt])); }
static inline void ee_pminw(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr128(c, rd, pk_minw(c->r[rs], c->r[rt]), pk_minw(c->rhi[rs], c->rhi[rt])); }
static inline void ee_pceqw(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr128(c, rd, pk_ceqw(c->r[rs], c->r[rt]), pk_ceqw(c->rhi[rs], c->rhi[rt])); }
static inline void ee_paddsw(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr128(c, rd, pk_addsw(c->r[rs], c->r[rt]), pk_addsw(c->rhi[rs], c->rhi[rt])); }
static inline void ee_psubsw(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr128(c, rd, pk_subsw(c->r[rs], c->r[rt]), pk_subsw(c->rhi[rs], c->rhi[rt])); }
static inline void ee_padduw(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr128(c, rd, pk_adduw(c->r[rs], c->r[rt]), pk_adduw(c->rhi[rs], c->rhi[rt])); }
static inline void ee_psubuw(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr128(c, rd, pk_subuw(c->r[rs], c->r[rt]), pk_subuw(c->rhi[rs], c->rhi[rt])); }
static inline void ee_pabsw(EE_Core* c, u32 rd, u32 rs) { ee_wr128(c, rd, pk_absw(c->r[rs]), pk_absw(c->rhi[rs])); }

static inline void ee_paddh(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr128(c, rd, pk_addh(c->r[rs], c->r[rt]), pk_addh(c->rhi[rs], c->rhi[rt])); }
static inline void ee_psubh(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr128(c, rd, pk_subh(c->r[rs], c->r[rt]), pk_subh(c->rhi[rs], c->rhi[rt])); }
static inline void ee_pcgth(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr128(c, rd, pk_cgth(c->r[rs], c->r[rt]), pk_cgth(c->rhi[rs], c->rhi[rt])); }
static inline void ee_pmaxh(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr128(c, rd, pk_maxh(c->r[rs], c->r[rt]), pk_maxh(c->rhi[rs], c->rhi[rt])); }
static inline void ee_pminh(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr128(c, rd, pk_minh(c->r[rs], c->r[rt]), pk_minh(c->rhi[rs], c->rhi[rt])); }
static inline void ee_pceqh(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr128(c, rd, pk_ceqh(c->r[rs], c->r[rt]), pk_ceqh(c->rhi[rs], c->rhi[rt])); }
static inline void ee_paddsh(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr128(c, rd, pk_addsh(c->r[rs], c->r[rt]), pk_addsh(c->rhi[rs], c->rhi[rt])); }
static inline void ee_psubsh(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr128(c, rd, pk_subsh(c->r[rs], c->r[rt]), pk_subsh(c->rhi[rs], c->rhi[rt])); }
static inline void ee_padduh(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr128(c, rd, pk_adduh(c->r[rs], c->r[rt]), pk_adduh(c->rhi[rs], c->rhi[rt])); }
static inline void ee_psubuh(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr128(c, rd, pk_subuh(c->r[rs], c->r[rt]), pk_subuh(c->rhi[rs], c->rhi[rt])); }
static inline void ee_pabsh(EE_Core* c, u32 rd, u32 rs) { ee_wr128(c, rd, pk_absh(c->r[rs]), pk_absh(c->rhi[rs])); }

static inline void ee_paddb(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr128(c, rd, pk_addb(c->r[rs], c->r[rt]), pk_addb(c->rhi[rs], c->rhi[rt])); }
static inline void ee_psubb(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr128(c, rd, pk_subb(c->r[rs], c->r[rt]), pk_subb(c->rhi[rs], c->rhi[rt])); }
static inline void ee_pcgtb(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr128(c, rd, pk_cgtb(c->r[rs], c->r[rt]), pk_cgtb(c->rhi[rs], c->rhi[rt])); }
static inline void ee_pceqb(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr128(c, rd, pk_ceqb(c->r[rs], c->r[rt]), pk_ceqb(c->rhi[rs], c->rhi[rt])); }
static inline void ee_paddsb(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr128(c, rd, pk_addsb(c->r[rs], c->r[rt]), pk_addsb(c->rhi[rs], c->rhi[rt])); }
static inline void ee_psubsb(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr128(c, rd, pk_subsb(c->r[rs], c->r[rt]), pk_subsb(c->rhi[rs], c->rhi[rt])); }
static inline void ee_paddub(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr128(c, rd, pk_addub(c->r[rs], c->r[rt]), pk_addub(c->rhi[rs], c->rhi[rt])); }
static inline void ee_psubub(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr128(c, rd, pk_subub(c->r[rs], c->r[rt]), pk_subub(c->rhi[rs], c->rhi[rt])); }
static inline void ee_pabsb(EE_Core* c, u32 rd, u32 rs) { ee_wr128(c, rd, pk_absb(c->r[rs]), pk_absb(c->rhi[rs])); }

static inline void ee_pextlw(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr128(c, rd, pk_extlw(c->r[rs], c->r[rt]), pk_extlw(c->rhi[rs], c->rhi[rt])); }
static inline void ee_pextuw(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr128(c, rd, pk_extuw(c->r[rs], c->r[rt]), pk_extuw(c->rhi[rs], c->rhi[rt])); }
static inline void ee_pextlh(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr128(c, rd, pk_extlh(c->r[rs], c->r[rt]), pk_extlh(c->rhi[rs], c->rhi[rt])); }
static inline void ee_pextuh(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr128(c, rd, pk_extuh(c->r[rs], c->r[rt]), pk_extuh(c->rhi[rs], c->rhi[rt])); }
static inline void ee_pextlb(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr128(c, rd, pk_extlb(c->r[rs], c->r[rt]), pk_extlb(c->rhi[rs], c->rhi[rt])); }
static inline void ee_pextub(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr128(c, rd, pk_extub(c->r[rs], c->r[rt]), pk_extub(c->rhi[rs], c->rhi[rt])); }
static inline void ee_ppacw(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_pextlw(c, rd, rs, rt); }
static inline void ee_ppacb(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_pextlb(c, rd, rs, rt); }
static inline void ee_pcpyw(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_pextlw(c, rd, rs, rt); }
static inline void ee_pcpyh(EE_Core* c, u32 rd, u32 rs) { ee_wr128(c, rd, pk_pcpyh(c->r[rs]), pk_pcpyh(c->rhi[rs])); }
static inline void ee_pcpyb(EE_Core* c, u32 rd, u32 rs) { ee_wr128(c, rd, pk_pcpyb(c->r[rs]), pk_pcpyb(c->rhi[rs])); }
static inline void ee_pcpyl d_dummy(void) { }

static inline void ee_pand(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr128(c, rd, c->r[rs] & c->r[rt], c->rhi[rs] & c->rhi[rt]); }
static inline void ee_pxor(EE_Core* c, u32 rd, u32 rs, u32 rt) { ee_wr128(c, rd, c->r[rs] ^ c->r[rt], c->rhi[rs] ^ c->rhi[rt]); }

/* Shift the 128-bit value formed by rs:rt right by (sa), i.e. the MMI
 * funnel shift used to build unaligned vertex streams. */
static inline void ee_psllw(EE_Core* c, u32 rd, u32 rt, u32 sa)
{
    u32 s = sa & 63;
    ee_wr128(c, rd, s >= 64 ? 0 : (c->r[rt] << s), s >= 64 ? 0 : ((c->rhi[rt] << s) | (s ? (c->r[rt] >> (64 - s)) : 0)));
}
static inline void ee_psrlw(EE_Core* c, u32 rd, u32 rt, u32 sa)
{
    u32 s = sa & 63;
    ee_wr128(c, rd, s >= 64 ? 0 : ((c->r[rt] >> s) | (s ? (c->rhi[rt] << (64 - s)) : 0)), s >= 64 ? 0 : (c->rhi[rt] >> s));
}

static inline void ee_pmfhi(EE_Core* c, u32 rd) { ee_wr128(c, rd, c->hi, 0); }
static inline void ee_pmflo(EE_Core* c, u32 rd) { ee_wr128(c, rd, c->lo, 0); }
static inline void ee_pmthi(EE_Core* c, u32 rs) { c->hi = c->r[rs]; }
static inline void ee_pmtlo(EE_Core* c, u32 rs) { c->lo = c->r[rs]; }

/* Multiply-accumulate into the 128-bit accumulator pair. */
static inline void ee_pmaddw(EE_Core* c, u32 rd, u32 rs, u32 rt)
{
    s64 a = (s64)(s32)c->r[rs];
    s64 b = (s64)(s32)c->r[rt];
    /* 64x64 -> 128 accumulate is only needed for the low 64 bits in practice. */
    u64 prod = (u64)(a * b);
    u64 sum_lo = c->lo + prod;
    u64 carry = (sum_lo < c->lo) ? 1 : 0;
    c->lo = sum_lo;
    c->hi = c->hi + carry;
    ee_wr128(c, rd, c->lo, c->hi);
}
static inline void ee_pmaddh(EE_Core* c, u32 rd, u32 rs, u32 rt)
{
    u64 sum_lo = c->lo, sum_hi = c->hi;
    for (int i = 0; i < 4; i++) {
        s32 p = (s32)(s16)(c->r[rs] >> (16 * i)) * (s32)(s16)(c->r[rt] >> (16 * i));
        u64 add = (u64)(s64)p;
        u64 lo = sum_lo + add;
        if (lo < sum_lo) sum_hi++;
        sum_lo = lo;
        sum_hi += (u64)((s64)p < 0 ? ~0ull : 0ull);
    }
    c->lo = sum_lo;
    c->hi = sum_hi;
    ee_wr128(c, rd, c->lo, c->hi);
}

static inline void ee_pmultw(EE_Core* c, u32 rd, u32 rs, u32 rt)
{
    s64 a = (s64)(s32)c->r[rs];
    s64 b = (s64)(s32)c->r[rt];
    /* Full 128-bit product. */
    __int128 p = (__int128)a * (__int128)b;
    c->lo = (u64)p;
    c->hi = (u64)(p >> 64);
    ee_wr128(c, rd, c->lo, c->hi);
}

static inline void ee_plzcw(EE_Core* c, u32 rd, u32 rs)
{
    u64 out = 0;
    for (int i = 0; i < 2; i++) {
        u32 v = (u32)(c->r[rs] >> (32 * i));
        u32 n = 0;
        u32 bit = v & 0x80000000u;
        while (n < 32 && ((v & (0x80000000u >> n)) != 0) == (bit != 0)) n++;
        out |= (u64)n << (32 * i);
    }
    ee_wr128(c, rd, out, 0);
}

/* Pipeline-1 (secondary) multiply/divide. */
static inline void ee_mult1(EE_Core* c, u32 rs, u32 rt)
{
    s64 p = (s64)(s32)ee_rd(c, rs) * (s64)(s32)ee_rd(c, rt);
    c->lo1 = (u64)(s64)(s32)(p & 0xFFFFFFFFll);
    c->hi1 = (u64)(s64)(s32)((p >> 32) & 0xFFFFFFFFll);
}
static inline void ee_multu1(EE_Core* c, u32 rs, u32 rt)
{
    u64 p = (u64)(u32)ee_rd(c, rs) * (u64)(u32)ee_rd(c, rt);
    c->lo1 = (u64)(u32)(p & 0xFFFFFFFFu);
    c->hi1 = (u64)(u32)((p >> 32) & 0xFFFFFFFFu);
}
static inline void ee_div1(EE_Core* c, u32 rs, u32 rt)
{
    s32 a = (s32)ee_rd(c, rs), b = (s32)ee_rd(c, rt);
    if (b == 0) { c->lo1 = (u64)(s64)(s32)((a >= 0) ? -1 : 1); c->hi1 = (u64)(s64)(s32)a; }
    else { c->lo1 = (u64)(s64)(s32)(a / b); c->hi1 = (u64)(s64)(s32)(a % b); }
}
static inline void ee_divu1(EE_Core* c, u32 rs, u32 rt)
{
    u32 a = (u32)ee_rd(c, rs), b = (u32)ee_rd(c, rt);
    if (b == 0) { c->lo1 = 0xFFFFFFFFFFFFFFFFull; c->hi1 = (u64)a; }
    else { c->lo1 = (u64)(u32)(a / b); c->hi1 = (u64)(u32)(a % b); }
}
static inline void ee_madd(EE_Core* c, u32 rs, u32 rt)
{
    s64 p = (s64)(s32)ee_rd(c, rs) * (s64)(s32)ee_rd(c, rt);
    u64 lo = c->lo + (u64)p;
    if (lo < c->lo) c->hi++;
    c->lo = lo;
    if (p < 0) c->hi += ~0ull;
}
static inline void ee_maddu(EE_Core* c, u32 rs, u32 rt)
{
    u64 p = (u64)(u32)ee_rd(c, rs) * (u64)(u32)ee_rd(c, rt);
    u64 lo = c->lo + p;
    if (lo < c->lo) c->hi++;
    c->lo = lo;
}
static inline void ee_madd1(EE_Core* c, u32 rs, u32 rt)
{
    s64 p = (s64)(s32)ee_rd(c, rs) * (s64)(s32)ee_rd(c, rt);
    u64 lo = c->lo1 + (u64)p;
    if (lo < c->lo1) c->hi1++;
    c->lo1 = lo;
    if (p < 0) c->hi1 += ~0ull;
}
static inline void ee_maddu1(EE_Core* c, u32 rs, u32 rt)
{
    u64 p = (u64)(u32)ee_rd(c, rs) * (u64)(u32)ee_rd(c, rt);
    u64 lo = c->lo1 + p;
    if (lo < c->lo1) c->hi1++;
    c->lo1 = lo;
}

#endif /* M2R_EE_OPS_MMI_H */
