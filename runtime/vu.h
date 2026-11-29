/* Manhunt 2: Reborn - VU (Vector Unit) interface.
 *
 * VU0 is used by the EE in "macro mode": the CPU issues vector instructions
 * directly through COP2. VU1 runs its own microprogram fed by VIF1 and is
 * where RenderWare's transform/lighting pipeline lives.
 */
#ifndef M2R_VU_H
#define M2R_VU_H

#include "mips_decode.h"

#ifdef __cplusplus
extern "C" {
#endif

struct EE_Core;

typedef struct VU {
    int index;            /* 0 = VU0, 1 = VU1 */
    u8* code;
    u8* data;
    u32 code_size;
    u32 data_size;

    float vf[32][4];
    u32   vi[16];
    float acc[4];
    float q;
    float p[4];
    u32   i;
    float r;

    u32 status_flag;
    u32 mac_flag;
    u32 clip_flag;

    u32 pc;
    int running;
    int branch_pending;
    u32 branch_target;
    u32 branch_delay;
    int tpc;
    u64 cycle_count;
} VU;

VU*  vu_create(int index, u8* code, u8* data, u32 code_size, u32 data_size);
void vu_destroy(VU* v);
void vu_reset(VU* v);

/* --- VU0 macro mode (COP2) --------------------------------------------- */
void vu0_vadd(struct EE_Core* c, u32 fd, u32 fs, u32 ft, u32 mask);
void vu0_vsub(struct EE_Core* c, u32 fd, u32 fs, u32 ft, u32 mask);
void vu0_vmul(struct EE_Core* c, u32 fd, u32 fs, u32 ft, u32 mask);
void vu0_vmadd(struct EE_Core* c, u32 fd, u32 fs, u32 ft, u32 mask);
void vu0_vmaddq(struct EE_Core* c, u32 fd, u32 fs, u32 ft, u32 mask);
void vu0_vmax(struct EE_Core* c, u32 fd, u32 fs, u32 ft, u32 mask);
void vu0_vmin(struct EE_Core* c, u32 fd, u32 fs, u32 ft, u32 mask);
void vu0_vabs(struct EE_Core* c, u32 fd, u32 fs, u32 ft, u32 mask);
void vu0_vopmula(struct EE_Core* c, u32 fs, u32 ft);
void vu0_vopmsub(struct EE_Core* c, u32 fd, u32 fs, u32 ft);
void vu0_vdiv(struct EE_Core* c, u32 fs, u32 ft, u32 mask);
void vu0_vsqrt(struct EE_Core* c, u32 ft, u32 mask);
void vu0_vrsqrt(struct EE_Core* c, u32 fs, u32 ft, u32 mask);
void vu0_vrcp(struct EE_Core* c, u32 fs, u32 ft, u32 mask);
void vu0_vwaitq(struct EE_Core* c);
void vu0_vmr32(struct EE_Core* c, u32 fd, u32 ft, u32 mask);
void vu0_vitof0(struct EE_Core* c, u32 fd, u32 ft, u32 mask);
void vu0_vftoi0(struct EE_Core* c, u32 fd, u32 ft, u32 mask);
void vu0_vftoi4(struct EE_Core* c, u32 fd, u32 ft, u32 mask);
void vu0_vitof4(struct EE_Core* c, u32 fd, u32 ft, u32 mask);
void vu0_vitof12(struct EE_Core* c, u32 fd, u32 ft, u32 mask);
void vu0_vitof15(struct EE_Core* c, u32 fd, u32 ft, u32 mask);
void vu0_vftoi12(struct EE_Core* c, u32 fd, u32 ft, u32 mask);
void vu0_vftoi15(struct EE_Core* c, u32 fd, u32 ft, u32 mask);
void vu0_vcallms(struct EE_Core* c, u32 addr);
void vu0_viadd(struct EE_Core* c, u32 id, u32 is, u32 it);
void vu0_visub(struct EE_Core* c, u32 id, u32 is, u32 it);
void vu0_viaddi(struct EE_Core* c, u32 it, u32 is, s32 imm);
void vu0_viand(struct EE_Core* c, u32 id, u32 is, u32 it);
void vu0_vior(struct EE_Core* c, u32 id, u32 is, u32 it);
void vu0_vixor(struct EE_Core* c, u32 id, u32 is, u32 it);
void vu0_visll(struct EE_Core* c, u32 id, u32 is, u32 it);
void vu0_visrl(struct EE_Core* c, u32 id, u32 is, u32 it);
void vu0_visra(struct EE_Core* c, u32 id, u32 is, u32 it);
void vu0_vmfir(struct EE_Core* c, u32 fd, u32 is, u32 mask);
void vu0_vmfp(struct EE_Core* c, u32 fd, u32 mask);
void vu0_vmove(struct EE_Core* c, u32 fd, u32 fs, u32 mask);
void vu0_vmulq(struct EE_Core* c, u32 fd, u32 fs, u32 ft, u32 mask);
void vu0_vmaddq_acc(struct EE_Core* c, u32 fd, u32 fs, u32 ft, u32 mask);

u32  vu0_read_status(struct EE_Core* c);
void vu0_write_status(struct EE_Core* c, u32 value);

/* --- VU1 micro mode ----------------------------------------------------- */
void vu1_execute(struct EE_Core* c, int cycles);
void vu1_reset_pc(struct EE_Core* c, u32 pc);

/* VIF1 DMA: unpack a DMA chain into VU1 memory. */
void vif1_dma_transfer(struct EE_Core* c, u32 ee_addr, u32 qwc);

#ifdef __cplusplus
}
#endif

#endif /* M2R_VU_H */
