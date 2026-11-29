/* Manhunt 2: Reborn - Graphics Synthesizer.
 *
 * The GS is the PS2's rasteriser: a register-driven fixed-function pipeline
 * fed by GIF packets. This implementation models the registers, the drawing
 * environment, the framebuffer/Z-buffer and a software rasteriser that
 * reproduces the GS triangle/line/sprite primitives.
 */
#ifndef M2R_GS_H
#define M2R_GS_H

#include "mips_decode.h"

#ifdef __cplusplus
extern "C" {
#endif

#define GS_FB_WORDS   (1024 * 1024)      /* 4 MB as 32-bit words */
#define GS_REG_COUNT  0x1000

typedef struct GSVertex {
    float x, y, z;
    u32   rgba;
    float u, v;
    float q;          /* 1/w for perspective correction */
    float fog;
} GSVertex;

typedef struct GS {
    u64 regs[GS_REG_COUNT / 8];

    u32* fb;           /* 4 MB framebuffer, PSMCT32 view */
    u32* zbuf;         /* 4 MB z-buffer, PSMZ32 view */
    u32* tex;          /* texture buffer, PSMCT32 view */

    /* Transfer state */
    u32 trxpos, trxreg, trxdir;
    u32 transfer_x, transfer_y, transfer_w, transfer_h;
    u32 transfer_pos;
    u8* transfer_buf;

    /* Primitive assembly */
    GSVertex vqueue[3];
    int      vcount;
    u32      prim_type;
    int      prim_expected;

    /* Statistics - used by the tests and the on-screen diagnostics. */
    u64 prim_count;
    u64 triangle_count;
    u64 pixel_count;
    u64 dma_kick_count;

    int frame_drawn;
    int width, height;
} GS;

GS*  gs_create(void);
void gs_destroy(GS* gs);
void gs_reset(GS* gs);

/* Privileged register access from the EE (0x12000000). */
void gs_write_privileged(GS* gs, u32 reg, u64 value);
u64  gs_read_privileged(GS* gs, u32 reg);

/* Direct write to a GS register by register id (0x00..0x7F). This is the
 * path used by the EE's memory-mapped GIF register window at 0x12001000,
 * as opposed to gs_write_gif() which parses a DMA packet stream. */
void gs_write_register(GS* gs, u32 reg, u64 value);

/* GIF packet data: an address plus 128 bits of data. */
void gs_write_gif(GS* gs, u32 addr, u64 lo, u64 hi);

/* Convert the current display buffer into RGBA8888 for the host window. */
void gs_present(GS* gs, u32* rgba_out, int out_w, int out_h);
int  gs_display_width(GS* gs);
int  gs_display_height(GS* gs);

#ifdef __cplusplus
}
#endif

#endif /* M2R_GS_H */
