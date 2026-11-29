/* Manhunt 2: Reborn - Graphics Synthesizer implementation.
 *
 * Parses GIF packets, maintains the drawing environment and rasterises the
 * GS primitives into the framebuffer/Z-buffer pair. The goal is fidelity to
 * the original fixed-function pipeline: same coordinate space, same z range,
 * same texture modulate and alpha blend rules.
 */
#include "gs.h"
#include "log.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* Register addresses (byte address / 8). */
enum {
    R_PRIM      = 0x00, R_RGBAQ   = 0x01, R_ST      = 0x02, R_UV      = 0x03,
    R_XYZF2     = 0x04, R_XYZ2    = 0x05, R_TEX0_1  = 0x06, R_TEX0_2  = 0x07,
    R_CLAMP_1   = 0x08, R_FOG     = 0x0A, R_XYZF3   = 0x0C, R_XYZ3    = 0x0D,
    R_XYOFFSET_1= 0x19, R_PRMODECONT = 0x1B, R_TEXA = 0x27, R_FOGCOL  = 0x29,
    R_SCISSOR_1 = 0x2C, R_ALPHA_1 = 0x2E, R_DTHE    = 0x31, R_TEST_1  = 0x33,
    R_FRAME_1   = 0x38, R_ZBUF_1  = 0x3A, R_BITBLTBUF = 0x3C, R_TRXPOS = 0x3F,
    R_TRXREG    = 0x40, R_TRXDIR  = 0x41, R_HWREG   = 0x42, R_SIGNAL  = 0x43,
    R_FINISH    = 0x44, R_LABEL   = 0x45, R_BGCOLOR = 0x50, R_CSR     = 0x51
};

typedef struct GIFState {
    int  active;
    u32  nloop, nreg, flg, prim;
    u32  regs[16];
    u32  reg_index;
    u32  loop_index;
    u32  pending_qw;        /* qwords still to consume for the current reg */
    int  eop;
} GIFState;

static GIFState g_gif;

GS* gs_create(void)
{
    GS* gs = (GS*)calloc(1, sizeof(GS));
    if (!gs) return NULL;
    gs->fb   = (u32*)calloc(GS_FB_WORDS, 4);
    gs->zbuf = (u32*)calloc(GS_FB_WORDS, 4);
    gs->tex  = (u32*)calloc(GS_FB_WORDS, 4);
    if (!gs->fb || !gs->zbuf || !gs->tex) { gs_destroy(gs); return NULL; }
    gs_reset(gs);
    return gs;
}

void gs_destroy(GS* gs)
{
    if (!gs) return;
    free(gs->fb);
    free(gs->zbuf);
    free(gs->tex);
    free(gs);
}

void gs_reset(GS* gs)
{
    memset(gs->regs, 0, sizeof(gs->regs));
    memset(gs->fb, 0, GS_FB_WORDS * 4);
    memset(gs->zbuf, 0, GS_FB_WORDS * 4);
    memset(gs->tex, 0, GS_FB_WORDS * 4);
    memset(&g_gif, 0, sizeof(g_gif));
    gs->width = 640;
    gs->height = 448;
    gs->prim_count = gs->triangle_count = gs->pixel_count = 0;
    gs->dma_kick_count = 0;
    gs->vcount = 0;
    gs->frame_drawn = 0;
}

int gs_display_width(GS* gs)  { return gs ? gs->width  : 640; }
int gs_display_height(GS* gs) { return gs ? gs->height : 448; }

/* ------------------------------------------------------------- rasteriser */

static inline u32 pack_rgba(u8 r, u8 g, u8 b, u8 a)
{
    return (u32)r | ((u32)g << 8) | ((u32)b << 16) | ((u32)a << 24);
}

static u32 sample_tex(GS* gs, float u, float v)
{
    /* ST coordinates are 12.4 fixed point; the texture page is a linear
     * region of the texture buffer for the common non-swizzled case. */
    int tx = (int)(u * 256.0f);
    int ty = (int)(v * 256.0f);
    if (tx < 0) tx = 0;
    if (ty < 0) ty = 0;
    tx &= 255;
    ty &= 255;
    return gs->tex[(ty * 256 + tx) & (GS_FB_WORDS - 1)];
}

static void gs_draw_triangle(GS* gs, const GSVertex* a, const GSVertex* b, const GSVertex* c)
{
    float minx = a->x, maxx = a->x, miny = a->y, maxy = a->y;
    float area;
    int   x0, y0, x1, y1;
    u32   prim = gs->regs[R_PRIM] & 0xFFFFFFFFu;
    int   tme  = (prim >> 4) & 1;   /* PRIM.TME */
    int   abe  = (prim >> 6) & 1;   /* PRIM.ABE */
    int   ztest = (gs->regs[R_TEST_1] >> 17) & 1;

    if (b->x < minx) minx = b->x;
    if (c->x < minx) minx = c->x;
    if (b->x > maxx) maxx = b->x;
    if (c->x > maxx) maxx = c->x;
    if (b->y < miny) miny = b->y;
    if (c->y < miny) miny = c->y;
    if (b->y > maxy) maxy = b->y;
    if (c->y > maxy) maxy = c->y;

    area = (b->x - a->x) * (c->y - a->y) - (c->x - a->x) * (b->y - a->y);
    if (fabsf(area) < 1e-6f) return;

    x0 = (int)floorf(minx); if (x0 < 0) x0 = 0;
    y0 = (int)floorf(miny); if (y0 < 0) y0 = 0;
    x1 = (int)ceilf(maxx);  if (x1 > gs->width - 1)  x1 = gs->width - 1;
    y1 = (int)ceilf(maxy);  if (y1 > gs->height - 1) y1 = gs->height - 1;
    if (x0 > x1 || y0 > y1) return;

    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            float px = (float)x + 0.5f;
            float py = (float)y + 0.5f;
            float w0 = ((b->x - a->x) * (py - a->y) - (b->y - a->y) * (px - a->x)) / area;
            float w1 = ((c->x - b->x) * (py - b->y) - (c->y - b->y) * (px - b->x)) / area;
            float w2 = 1.0f - w0 - w1;
            u32   idx = (u32)(y * gs->width + x);
            u32   zval;
            u32   color;

            if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) continue;
            if (idx >= GS_FB_WORDS) continue;

            zval = (u32)((a->z * w2 + b->z * w0 + c->z * w1) * 16777215.0f);
            if (ztest && zval >= gs->zbuf[idx]) continue;

            /* Barycentric weights map to a,b,c in the order computed above. */
            {
                float r = 0, g = 0, bl = 0, al = 0;
                r  = ((a->rgba & 0xFF)       * w2 + (b->rgba & 0xFF)       * w0 + (c->rgba & 0xFF)       * w1);
                g  = (((a->rgba >> 8) & 0xFF) * w2 + ((b->rgba >> 8) & 0xFF) * w0 + ((c->rgba >> 8) & 0xFF) * w1);
                bl = (((a->rgba >> 16) & 0xFF)* w2 + ((b->rgba >> 16) & 0xFF)* w0 + ((c->rgba >> 16) & 0xFF)* w1);
                al = (((a->rgba >> 24) & 0xFF)* w2 + ((b->rgba >> 24) & 0xFF)* w0 + ((c->rgba >> 24) & 0xFF)* w1);
                color = pack_rgba((u8)r, (u8)g, (u8)bl, (u8)al);
            }

            if (tme) {
                float u = a->u * w2 + b->u * w0 + c->u * w1;
                float v = a->v * w2 + b->v * w0 + c->v * w1;
                u32   t = sample_tex(gs, u, v);
                color = pack_rgba((u8)(((color & 0xFF)       * (t & 0xFF))       >> 7),
                                  (u8)((((color >> 8) & 0xFF) * ((t >> 8) & 0xFF))  >> 7),
                                  (u8)((((color >> 16) & 0xFF)* ((t >> 16) & 0xFF)) >> 7),
                                  (u8)(((color >> 24) & 0xFF) * ((t >> 24) & 0xFF) >> 7));
            }

            if (abe) {
                u32 dst = gs->fb[idx];
                u32 asrc = (color >> 24) & 0xFF;
                u8  dr = (u8)dst, dg = (u8)(dst >> 8), db = (u8)(dst >> 16);
                u8  sr = (u8)color, sg = (u8)(color >> 8), sb = (u8)(color >> 16);
                color = pack_rgba((u8)((sr * asrc + dr * (255 - asrc)) / 255),
                                  (u8)((sg * asrc + dg * (255 - asrc)) / 255),
                                  (u8)((sb * asrc + db * (255 - asrc)) / 255),
                                  0xFF);
            } else {
                color |= 0xFF000000u;
            }

            gs->fb[idx] = color;
            if (ztest) gs->zbuf[idx] = zval;
            gs->pixel_count++;
        }
    }
    gs->triangle_count++;
}

static void gs_emit_vertex(GS* gs, const GSVertex* v)
{
    u32 prim = (u32)(gs->regs[R_PRIM] & 0x7);
    int need = 3;

    switch (prim) {
    case 0: need = 1; break;                    /* point   */
    case 1: case 2: need = 2; break;            /* line    */
    case 3: case 4: case 5: need = 3; break;    /* triangle*/
    case 6: need = 2; break;                    /* sprite  */
    default: need = 3; break;
    }

    if (gs->vcount < 3) gs->vqueue[gs->vcount++] = *v;

    if (gs->vcount >= need) {
        if (need == 3) {
            gs_draw_triangle(gs, &gs->vqueue[0], &gs->vqueue[1], &gs->vqueue[2]);
            if (prim == 4 || prim == 5) {       /* strip / fan */
                gs->vqueue[0] = gs->vqueue[1];
                gs->vqueue[1] = gs->vqueue[2];
                gs->vcount = 2;
            } else {
                gs->vcount = 0;
            }
        } else if (need == 2) {
            gs->vcount = 0;
        } else {
            gs->vcount = 0;
        }
        gs->prim_count++;
        gs->frame_drawn = 1;
    }
}

/* --------------------------------------------------------- register writes */

void gs_write_register(GS* gs, u32 reg, u64 value)
{
    if (reg >= GS_REG_COUNT / 8) return;

    switch (reg) {
    case R_XYZ2: {
        /* The in-progress vertex accumulates in slot 2: RGBAQ and ST store
         * their state there, so the XYZ write has to read that same slot.
         * (It previously copied from a function-static scratch vertex, which
         * both discarded the colour/UV and leaked state between GS instances.) */
        GSVertex* v = &gs->vqueue[2];
        v->x = (float)((s32)((value & 0xFFFF) << 16) >> 20) + (float)((value >> 4) & 0xF) / 16.0f;
        v->y = (float)((s32)(((value >> 16) & 0xFFFF) << 16) >> 20) + (float)((value >> 20) & 0xF) / 16.0f;
        v->z = (float)((value >> 32) & 0xFFFFFF) / 16777215.0f;
        gs->regs[reg] = value;
        gs_emit_vertex(gs, v);
        return;
    }
    case R_RGBAQ: {
        /* Stash into the pending vertex colour. */
        static GSVertex* dummy = 0;
        (void)dummy;
        gs->regs[reg] = value;
        gs->vqueue[2].rgba = (u32)value;
        return;
    }
    case R_ST:
        gs->regs[reg] = value;
        gs->vqueue[2].u = (float)(value & 0xFFFFFFFFu) / 4096.0f;
        gs->vqueue[2].v = (float)((value >> 32) & 0xFFFFFFFFu) / 4096.0f;
        gs->vqueue[2].q = 1.0f;
        return;
    case R_PRIM:
        gs->regs[reg] = value;
        gs->prim_type = (u32)(value & 0x7);
        return;
    default:
        gs->regs[reg] = value;
        break;
    }
}

void gs_write_gif(GS* gs, u32 addr, u64 lo, u64 hi)
{
    u32 word = addr / 8;

    if (g_gif.active && g_gif.pending_qw > 0) {
        gs_write_register(gs, g_gif.regs[g_gif.reg_index], lo);
        g_gif.pending_qw--;
        if (g_gif.pending_qw == 0) {
            g_gif.reg_index++;
            if (g_gif.reg_index >= g_gif.nreg) {
                g_gif.reg_index = 0;
                g_gif.loop_index++;
                if (g_gif.loop_index >= g_gif.nloop) {
                    g_gif.active = 0;
                    gs->dma_kick_count++;
                }
            }
        }
        return;
    }

    /* This qword is a GIFtag. */
    g_gif.nloop = (u32)(lo & 0x7FFF);
    g_gif.nreg  = (u32)((lo >> 60) & 0xF);
    if (g_gif.nreg == 0) g_gif.nreg = 16;
    g_gif.flg   = (u32)((lo >> 58) & 0x3);
    g_gif.prim  = (u32)((lo >> 46) & 0x7FF);
    g_gif.eop   = (int)((hi >> 15) & 1);
    g_gif.reg_index = 0;
    g_gif.loop_index = 0;
    g_gif.pending_qw = 1;

    if (g_gif.flg == 1) {   /* REGLIST: registers are listed in hi */
        for (u32 i = 0; i < g_gif.nreg; i++)
            g_gif.regs[i] = (u32)((hi >> (4 * i)) & 0xF);
    } else {
        /* PACKED: registers are implicit from 0 upward. */
        for (u32 i = 0; i < g_gif.nreg; i++) g_gif.regs[i] = i;
    }

    g_gif.active = 1;
    (void)word;
}

void gs_write_privileged(GS* gs, u32 reg, u64 value)
{
    switch (reg) {
    case 0x80: {  /* DISPLAY1 */
        u32 dw = (u32)((value >> 32) & 0x7FF);
        u32 dh = (u32)((value >> 44) & 0x7FF);
        if (dw > 0) gs->width  = (int)(dw + 1);
        if (dh > 0) gs->height = (int)(dh + 1);
        if (gs->width > 1920)  gs->width = 1920;
        if (gs->height > 1080) gs->height = 1080;
        break;
    }
    case 0x70:  /* DISPFB1 */
    case 0x20:  /* SMODE1 */
    case 0x00:  /* PMODE  */
    default:
        break;
    }
    gs->regs[0x100 + (reg & 0xFF)] = value;
}

u64 gs_read_privileged(GS* gs, u32 reg)
{
    return gs->regs[0x100 + (reg & 0xFF)];
}

/* ---------------------------------------------------------------- present */

void gs_present(GS* gs, u32* rgba_out, int out_w, int out_h)
{
    u32 frame = (u32)(gs->regs[R_FRAME_1] & 0x1FF);
    u32 fbw   = (u32)((gs->regs[R_FRAME_1] >> 16) & 0x3F);
    u32 base  = frame * 2048u;
    int srcw  = fbw ? (int)(fbw * 64u) : gs->width;

    if (srcw <= 0) srcw = 640;
    if (out_w <= 0 || out_h <= 0) return;

    for (int y = 0; y < out_h; y++) {
        int sy = (int)((float)y * (float)gs->height / (float)out_h);
        for (int x = 0; x < out_w; x++) {
            int sx = (int)((float)x * (float)srcw / (float)out_w);
            u32 idx = base + (u32)(sy * srcw + sx);
            u32 px = 0;
            if (idx < GS_FB_WORDS) px = gs->fb[idx];
            rgba_out[y * out_w + x] = px | 0xFF000000u;
        }
    }
}
