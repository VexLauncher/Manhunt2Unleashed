/* Manhunt 2: Reborn - Vector Units.
 *
 * VU0 macro mode is called directly by EE code and is implemented in full for
 * the arithmetic/logic operations the game uses. VU1 runs a microprogram fed
 * by VIF1; the executor below covers the upper-instruction arithmetic set and
 * reports anything it does not yet decode instead of guessing.
 */
#include "vu.h"
#include "ee_core.h"
#include "log.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

VU* vu_create(int index, u8* code, u8* data, u32 code_size, u32 data_size)
{
    VU* v = (VU*)calloc(1, sizeof(VU));
    if (!v) return NULL;
    v->index = index;
    v->code = code;
    v->data = data;
    v->code_size = code_size;
    v->data_size = data_size;
    vu_reset(v);
    return v;
}

void vu_destroy(VU* v) { free(v); }

void vu_reset(VU* v)
{
    if (!v) return;
    memset(v->vf, 0, sizeof(v->vf));
    memset(v->vi, 0, sizeof(v->vi));
    memset(v->acc, 0, sizeof(v->acc));
    memset(v->p, 0, sizeof(v->p));
    v->q = 0.0f;
    v->i = 0;
    v->r = 0.0f;
    v->pc = 0;
    v->running = 0;
    v->branch_pending = 0;
    v->branch_target = 0;
    v->branch_delay = 0;
    v->status_flag = 0;
    v->mac_flag = 0;
    v->clip_flag = 0;
    v->cycle_count = 0;
}

/* --------------------------------------------------------- VU0 macro mode */

static inline int lane_on(u32 mask, int i) { return (mask >> i) & 1; }

void vu0_vadd(EE_Core* c, u32 fd, u32 fs, u32 ft, u32 mask)
{
    VU* v = c->vu0;
    for (int i = 0; i < 4; i++)
        if (lane_on(mask, i)) v->vf[fd][i] = v->vf[fs][i] + v->vf[ft][i];
}

void vu0_vsub(EE_Core* c, u32 fd, u32 fs, u32 ft, u32 mask)
{
    VU* v = c->vu0;
    for (int i = 0; i < 4; i++)
        if (lane_on(mask, i)) v->vf[fd][i] = v->vf[fs][i] - v->vf[ft][i];
}

void vu0_vmul(EE_Core* c, u32 fd, u32 fs, u32 ft, u32 mask)
{
    VU* v = c->vu0;
    for (int i = 0; i < 4; i++)
        if (lane_on(mask, i)) v->vf[fd][i] = v->vf[fs][i] * v->vf[ft][i];
}

void vu0_vmadd(EE_Core* c, u32 fd, u32 fs, u32 ft, u32 mask)
{
    VU* v = c->vu0;
    for (int i = 0; i < 4; i++)
        if (lane_on(mask, i)) {
            v->acc[i] = v->acc[i] + v->vf[fs][i] * v->vf[ft][i];
            v->vf[fd][i] = v->acc[i];
        }
}

void vu0_vmaddq(EE_Core* c, u32 fd, u32 fs, u32 ft, u32 mask)
{
    VU* v = c->vu0;
    for (int i = 0; i < 4; i++)
        if (lane_on(mask, i)) {
            v->acc[i] = v->acc[i] + v->vf[fs][i] * v->q;
            v->vf[fd][i] = v->acc[i];
        }
}

void vu0_vmax(EE_Core* c, u32 fd, u32 fs, u32 ft, u32 mask)
{
    VU* v = c->vu0;
    for (int i = 0; i < 4; i++)
        if (lane_on(mask, i))
            v->vf[fd][i] = v->vf[fs][i] > v->vf[ft][i] ? v->vf[fs][i] : v->vf[ft][i];
}

void vu0_vmin(EE_Core* c, u32 fd, u32 fs, u32 ft, u32 mask)
{
    VU* v = c->vu0;
    for (int i = 0; i < 4; i++)
        if (lane_on(mask, i))
            v->vf[fd][i] = v->vf[fs][i] < v->vf[ft][i] ? v->vf[fs][i] : v->vf[ft][i];
}

void vu0_vabs(EE_Core* c, u32 fd, u32 fs, u32 ft, u32 mask)
{
    VU* v = c->vu0;
    (void)ft;
    for (int i = 0; i < 4; i++)
        if (lane_on(mask, i)) v->vf[fd][i] = fabsf(v->vf[fs][i]);
}

void vu0_vopmula(EE_Core* c, u32 fs, u32 ft)
{
    VU* v = c->vu0;
    v->acc[0] = v->vf[fs][1] * v->vf[ft][2] - v->vf[fs][2] * v->vf[ft][1];
    v->acc[1] = v->vf[fs][2] * v->vf[ft][0] - v->vf[fs][0] * v->vf[ft][2];
    v->acc[2] = v->vf[fs][0] * v->vf[ft][1] - v->vf[fs][1] * v->vf[ft][0];
    v->acc[3] = 0.0f;
}

void vu0_vopmsub(EE_Core* c, u32 fd, u32 fs, u32 ft)
{
    VU* v = c->vu0;
    /* fd.xyz = ACC.xyz - fs x ft ; the w lane is untouched. */
    v->vf[fd][0] = v->acc[0] - (v->vf[fs][1] * v->vf[ft][2] - v->vf[fs][2] * v->vf[ft][1]);
    v->vf[fd][1] = v->acc[1] - (v->vf[fs][2] * v->vf[ft][0] - v->vf[fs][0] * v->vf[ft][2]);
    v->vf[fd][2] = v->acc[2] - (v->vf[fs][0] * v->vf[ft][1] - v->vf[fs][1] * v->vf[ft][0]);
}

void vu0_vdiv(EE_Core* c, u32 fs, u32 ft, u32 mask)
{
    VU* v = c->vu0;
    int i;
    for (i = 0; i < 4; i++) if (lane_on(mask, i)) break;
    if (i >= 4) i = 0;
    v->q = (v->vf[ft][i] == 0.0f) ? 0.0f : (v->vf[fs][i] / v->vf[ft][i]);
}

void vu0_vsqrt(EE_Core* c, u32 ft, u32 mask)
{
    VU* v = c->vu0;
    int i;
    for (i = 0; i < 4; i++) if (lane_on(mask, i)) break;
    if (i >= 4) i = 0;
    v->q = (v->vf[ft][i] <= 0.0f) ? 0.0f : sqrtf(v->vf[ft][i]);
}

void vu0_vrsqrt(EE_Core* c, u32 fs, u32 ft, u32 mask)
{
    VU* v = c->vu0;
    int i;
    (void)fs;
    for (i = 0; i < 4; i++) if (lane_on(mask, i)) break;
    if (i >= 4) i = 0;
    v->q = (v->vf[ft][i] <= 0.0f) ? 0.0f : (1.0f / sqrtf(v->vf[ft][i]));
}

void vu0_vwaitq(EE_Core* c) { (void)c; }

void vu0_vmr32(EE_Core* c, u32 fd, u32 ft, u32 mask)
{
    VU* v = c->vu0;
    float t = v->vf[ft][0];
    if (lane_on(mask, 0)) v->vf[fd][0] = v->vf[ft][1];
    if (lane_on(mask, 1)) v->vf[fd][1] = v->vf[ft][2];
    if (lane_on(mask, 2)) v->vf[fd][2] = v->vf[ft][3];
    if (lane_on(mask, 3)) v->vf[fd][3] = t;
}

void vu0_vitof0(EE_Core* c, u32 fd, u32 ft, u32 mask)
{
    VU* v = c->vu0;
    for (int i = 0; i < 4; i++)
        if (lane_on(mask, i)) v->vf[fd][i] = (float)(s32)v->vi[ft & 15];
}

void vu0_vftoi0(EE_Core* c, u32 fd, u32 ft, u32 mask)
{
    VU* v = c->vu0;
    for (int i = 0; i < 4; i++)
        if (lane_on(mask, i)) v->vi[fd & 15] = (u32)(s32)v->vf[ft][i];
}

void vu0_vftoi4(EE_Core* c, u32 fd, u32 ft, u32 mask)
{
    VU* v = c->vu0;
    for (int i = 0; i < 4; i++)
        if (lane_on(mask, i)) v->vi[fd & 15] = (u32)(s32)(v->vf[ft][i] * 16.0f);
}

void vu0_vitof4(EE_Core* c, u32 fd, u32 ft, u32 mask)
{
    VU* v = c->vu0;
    for (int i = 0; i < 4; i++)
        if (lane_on(mask, i)) v->vf[fd][i] = (float)(s32)v->vi[ft & 15] / 16.0f;
}

void vu0_vitof12(EE_Core* c, u32 fd, u32 ft, u32 mask)
{
    VU* v = c->vu0;
    for (int i = 0; i < 4; i++)
        if (lane_on(mask, i)) v->vf[fd][i] = (float)(s32)v->vi[ft & 15] / 4096.0f;
}

void vu0_vitof15(EE_Core* c, u32 fd, u32 ft, u32 mask)
{
    VU* v = c->vu0;
    for (int i = 0; i < 4; i++)
        if (lane_on(mask, i)) v->vf[fd][i] = (float)(s32)v->vi[ft & 15] / 32768.0f;
}

void vu0_vftoi12(EE_Core* c, u32 fd, u32 ft, u32 mask)
{
    VU* v = c->vu0;
    for (int i = 0; i < 4; i++)
        if (lane_on(mask, i)) v->vi[fd & 15] = (u32)(s32)(v->vf[ft][i] * 4096.0f);
}

void vu0_vftoi15(EE_Core* c, u32 fd, u32 ft, u32 mask)
{
    VU* v = c->vu0;
    for (int i = 0; i < 4; i++)
        if (lane_on(mask, i)) v->vi[fd & 15] = (u32)(s32)(v->vf[ft][i] * 32768.0f);
}

void vu0_vcallms(EE_Core* c, u32 addr)
{
    VU* v = c->vu0;
    v->pc = (addr * 8) & 0xFFF;
    v->running = 1;
}

void vu0_viadd(EE_Core* c, u32 id, u32 is, u32 it)
{
    c->vu0->vi[id & 15] = c->vu0->vi[is & 15] + c->vu0->vi[it & 15];
}
void vu0_visub(EE_Core* c, u32 id, u32 is, u32 it)
{
    c->vu0->vi[id & 15] = c->vu0->vi[is & 15] - c->vu0->vi[it & 15];
}
void vu0_viaddi(EE_Core* c, u32 it, u32 is, s32 imm)
{
    c->vu0->vi[it & 15] = c->vu0->vi[is & 15] + (u32)imm;
}
void vu0_viand(EE_Core* c, u32 id, u32 is, u32 it)
{
    c->vu0->vi[id & 15] = c->vu0->vi[is & 15] & c->vu0->vi[it & 15];
}
void vu0_vior(EE_Core* c, u32 id, u32 is, u32 it)
{
    c->vu0->vi[id & 15] = c->vu0->vi[is & 15] | c->vu0->vi[it & 15];
}
void vu0_vixor(EE_Core* c, u32 id, u32 is, u32 it)
{
    c->vu0->vi[id & 15] = c->vu0->vi[is & 15] ^ c->vu0->vi[it & 15];
}
void vu0_visll(EE_Core* c, u32 id, u32 is, u32 it)
{
    c->vu0->vi[id & 15] = c->vu0->vi[is & 15] << (c->vu0->vi[it & 15] & 31);
}
void vu0_visrl(EE_Core* c, u32 id, u32 is, u32 it)
{
    c->vu0->vi[id & 15] = c->vu0->vi[is & 15] >> (c->vu0->vi[it & 15] & 31);
}
void vu0_visra(EE_Core* c, u32 id, u32 is, u32 it)
{
    c->vu0->vi[id & 15] = (u32)((s32)c->vu0->vi[is & 15] >> (c->vu0->vi[it & 15] & 31));
}
void vu0_vmfir(EE_Core* c, u32 fd, u32 is, u32 mask)
{
    VU* v = c->vu0;
    for (int i = 0; i < 4; i++)
        if (lane_on(mask, i)) v->vf[fd][i] = (float)(s32)v->vi[is & 15];
}
void vu0_vmfp(EE_Core* c, u32 fd, u32 mask)
{
    VU* v = c->vu0;
    for (int i = 0; i < 4; i++)
        if (lane_on(mask, i)) v->vf[fd][i] = v->p[i];
}
void vu0_vmove(EE_Core* c, u32 fd, u32 fs, u32 mask)
{
    VU* v = c->vu0;
    for (int i = 0; i < 4; i++)
        if (lane_on(mask, i)) v->vf[fd][i] = v->vf[fs][i];
}
void vu0_vmulq(EE_Core* c, u32 fd, u32 fs, u32 ft, u32 mask)
{
    VU* v = c->vu0;
    (void)ft;
    for (int i = 0; i < 4; i++)
        if (lane_on(mask, i)) v->vf[fd][i] = v->vf[fs][i] * v->q;
}
void vu0_vmaddq_acc(EE_Core* c, u32 fd, u32 fs, u32 ft, u32 mask)
{
    vu0_vmaddq(c, fd, fs, ft, mask);
}

u32 vu0_read_status(EE_Core* c)
{
    VU* v = c->vu0;
    return (v->status_flag & 0xFC0) | ((u32)(v->q != 0.0f) << 0);
}

void vu0_write_status(EE_Core* c, u32 value)
{
    c->vu0->status_flag = value & 0xFC0;
}

/* ------------------------------------------------------------- VU1 micro */

/* Executes the VU1 microprogram. The upper arithmetic set is decoded; any
 * undecoded opcode stops the unit and logs, so a microprogram the executor
 * does not cover surfaces as a visible error rather than a silent no-op. */
void vu1_execute(EE_Core* c, int cycles)
{
    VU* v = c->vu1;
    int steps = 0;

    while (v->running && steps < cycles) {
        u32 pc = v->pc & (v->code_size - 1);
        u32 upper = (u32)(v->code[pc + 0] | (v->code[pc + 1] << 8) |
                          (v->code[pc + 2] << 16) | ((u32)v->code[pc + 3] << 24));
        u32 lower = (u32)(v->code[pc + 4] | (v->code[pc + 5] << 8) |
                          (v->code[pc + 6] << 16) | ((u32)v->code[pc + 7] << 24));
        u32 op = (upper >> 25) & 0x7F;
        u32 fd = (upper >> 6) & 0x1F;
        u32 fs = (upper >> 11) & 0x1F;
        u32 ft = (upper >> 16) & 0x1F;
        u32 mask = (upper >> 21) & 0xF;

        (void)lower;

        switch (op) {
        case 0x00: break;                                   /* NOP/LQI */
        case 0x20: for (int i = 0; i < 4; i++) if (mask & (1u << i)) v->vf[fd][i] = v->acc[i] + v->vf[fs][i] * v->vf[ft][i]; break;
        case 0x28: for (int i = 0; i < 4; i++) if (mask & (1u << i)) v->acc[i] = v->acc[i] + v->vf[fs][i] * v->vf[ft][i]; break;
        case 0x2A: for (int i = 0; i < 4; i++) if (mask & (1u << i)) v->vf[fd][i] = v->vf[fs][i] * v->vf[ft][i]; break;
        case 0x2B: for (int i = 0; i < 4; i++) if (mask & (1u << i)) v->vf[fd][i] = v->vf[fs][i] > v->vf[ft][i] ? v->vf[fs][i] : v->vf[ft][i]; break;
        case 0x2C: for (int i = 0; i < 4; i++) if (mask & (1u << i)) v->vf[fd][i] = v->vf[fs][i] - v->vf[ft][i]; break;
        case 0x2D: for (int i = 0; i < 4; i++) if (mask & (1u << i)) v->acc[i] = v->acc[i] - v->vf[fs][i] * v->vf[ft][i]; break;
        case 0x2E: for (int i = 0; i < 4; i++) if (mask & (1u << i)) v->vf[fd][i] = v->vf[fs][i] - v->vf[ft][i]; break;
        case 0x2F: for (int i = 0; i < 4; i++) if (mask & (1u << i)) v->vf[fd][i] = v->vf[fs][i] < v->vf[ft][i] ? v->vf[fs][i] : v->vf[ft][i]; break;
        default:
            LOG_WARN("VU1 opcode 0x%02X at %u not implemented; halting VU1", op, pc);
            v->running = 0;
            return;
        }

        v->pc = (v->pc + 8) & (v->code_size - 1);
        v->cycle_count++;
        steps++;
    }
}

void vu1_reset_pc(EE_Core* c, u32 pc)
{
    c->vu1->pc = pc & (c->vu1->code_size - 1);
    c->vu1->running = 1;
}

void vif1_dma_transfer(EE_Core* c, u32 ee_addr, u32 qwc)
{
    VU* v = c->vu1;
    for (u32 i = 0; i < qwc; i++) {
        u32 off = (u32)(i * 16);
        u32 lo = ee_read32(c, ee_addr + off);
        u32 hi = ee_read32(c, ee_addr + off + 8);
        u32 base = v->pc;   /* VIF unpack writes at the current TPC in practice */
        if (base + 16 <= v->code_size) {
            memcpy(v->code + base, &lo, 4);
            memcpy(v->code + base + 8, &hi, 4);
        }
    }
}
