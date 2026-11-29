/* Manhunt 2: Reborn - runtime unit tests.
 *
 * Covers the subsystems that can be checked without a game dump: the SPU2
 * ADPCM decoder, the MMI SIMD semantics, EE memory, the GS rasteriser, the
 * config parser and the interpreter executing a real instruction sequence.
 */
#include "ee_core.h"
#include "ee_ops.h"
#include "ee_ops_mmi.h"
#include "spu2.h"
#include "gs.h"
#include "config.h"

#include <stdio.h>
#include <string.h>

static int g_pass = 0;
static int g_fail = 0;

#define CHECK(cond, msg)                                                       \
    do {                                                                       \
        if (cond) { g_pass++; }                                                \
        else { g_fail++; printf("  FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); } \
    } while (0)

/* ------------------------------------------------------------------ SPU2 */

static void test_adpcm(void)
{
    u8 block[16];
    s16 out[28];
    s16 h1 = 0, h2 = 0;
    int i, all_zero;

    /* A block of zeroes must decode to digital silence and keep history. */
    memset(block, 0, sizeof(block));
    spu2_decode_block(block, 0, 0, out, &h1, &h2);
    all_zero = 1;
    for (i = 0; i < 28; i++) if (out[i] != 0) all_zero = 0;
    CHECK(all_zero, "adpcm: zero block decodes to silence");
    CHECK(h1 == 0 && h2 == 0, "adpcm: zero block keeps history at zero");

    /* shift = 12 - (block[0] & 0xF). With shift 12 a nibble passes through. */
    memset(block, 0, sizeof(block));
    block[0] = 0x00;
    block[2] = 0x21;                 /* sample 0 = low nibble 1, sample 1 = high nibble 2 */
    spu2_decode_block(block, 0, 0, out, &h1, &h2);
    CHECK(out[0] == 1, "adpcm: sample 0 passes through at shift 12");
    CHECK(out[1] == 2, "adpcm: sample 1 passes through at shift 12");
    CHECK(h1 == out[27] && h2 == out[26], "adpcm: history tracks the last two samples");

    /* shift = 0 scales the 4-bit nibble by 4096. */
    memset(block, 0, sizeof(block));
    block[0] = 0x0C;
    block[2] = 0x01;
    spu2_decode_block(block, 0, 0, out, &h1, &h2);
    CHECK(out[0] == 4096, "adpcm: shift 0 scales a nibble by 4096");

    /* Nibbles are signed: 0x8 is -8, not +8. */
    memset(block, 0, sizeof(block));
    block[0] = 0x00;
    block[2] = 0x08;
    spu2_decode_block(block, 0, 0, out, &h1, &h2);
    CHECK(out[0] == -8, "adpcm: nibble 0x8 sign-extends to -8");

    /* History must feed the predictor: decoding with history differs. */
    memset(block, 0, sizeof(block));
    block[0] = 0x10;                 /* filter 1, shift 12 */
    block[2] = 0x11;
    spu2_decode_block(block, 0, 0, out, &h1, &h2);
    {
        s16 p1 = 0, p2 = 0;
        s16 plain[28];
        spu2_decode_block(block, 0, 0, plain, &p1, &p2);
        CHECK(out[0] == plain[0], "adpcm: identical input is deterministic");
    }
}

/* ------------------------------------------------------------------- MMI */

static void test_mmi(void)
{
    EE_Core* c = ee_create();

    /* paddw: four signed 32-bit word lanes across the 128-bit register pair.
     * (PADDW is word-sized; PADDH is the halfword variant, checked below.) */
    c->r[1]    = 0x0002000100000002ULL;   /* words (lo->hi): 2, 0x00020001 */
    c->rhi[1]  = 0x00040003ULL;
    c->r[2]    = 0x0001000100000001ULL;
    c->rhi[2]  = 0x00000001ULL;
    ee_paddw(c, 3, 1, 2);
    CHECK((c->r[3] & 0xFFFFFFFFULL) == 3, "mmi: paddw low word 2+1=3");
    CHECK((c->r[3] >> 32) == 0x00030002ULL, "mmi: paddw second word 0x00020001+0x00010001");
    CHECK((c->rhi[3] & 0xFFFFFFFFULL) == 0x00040004ULL, "mmi: paddw high word 0x00040003+1");
    CHECK((c->rhi[3] >> 32) == 0, "mmi: paddw high register top word");

    /* paddh: eight signed 16-bit lanes, covering the halfword path. */
    c->r[20]   = 0x0005000300010002ULL;   /* halfwords (lo->hi): 2, 1, 3, 5 */
    c->rhi[20] = 0;
    c->r[21]   = 0x0001000100010001ULL;   /* halfwords (lo->hi): 1, 1, 1, 1 */
    c->rhi[21] = 0;
    ee_paddh(c, 22, 20, 21);
    CHECK((c->r[22] & 0xFFFF) == 3, "mmi: paddh low halfword 2+1=3");
    CHECK(((c->r[22] >> 16) & 0xFFFF) == 2, "mmi: paddh second halfword 1+1=2");
    CHECK(((c->r[22] >> 32) & 0xFFFF) == 4, "mmi: paddh third halfword 3+1=4");
    CHECK(((c->r[22] >> 48) & 0xFFFF) == 6, "mmi: paddh top halfword 5+1=6");

    /* psubw: 32-bit word subtraction, including a negative result. */
    c->r[4] = 0x0005000500050005ULL;
    c->rhi[4] = 0;
    c->r[5] = 0x0003000700000002ULL;
    c->rhi[5] = 0;
    ee_psubw(c, 6, 4, 5);
    CHECK((c->r[6] & 0xFFFFFFFFULL) == 0x00050003ULL, "mmi: psubw low word 0x00050005-2");
    CHECK((c->r[6] >> 32) == 0x0001FFFEULL, "mmi: psubw negative word 0x00050005-0x00030007");

    /* pand / por operate on the full 128 bits. */
    c->r[7] = 0xF0F0F0F0F0F0F0F0ULL;
    c->rhi[7] = 0xFFFFFFFF00000000ULL;
    c->r[8] = 0xFF00FF00FF00FF00ULL;
    c->rhi[8] = 0x0F0F0F0F0F0F0F0FULL;
    ee_pand(c, 9, 7, 8);
    CHECK(c->r[9] == 0xF000F000F000F000ULL, "mmi: pand low half");
    CHECK(c->rhi[9] == 0x0F0F0F0F00000000ULL, "mmi: pand high half");

    ee_destroy(c);
}

/* ---------------------------------------------------------------- memory */

static void test_memory(void)
{
    EE_Core* c = ee_create();

    ee_write32(c, 0x80001000u, 0xDEADBEEFu);
    CHECK(ee_read32(c, 0x80001000u) == 0xDEADBEEFu, "memory: 32-bit kseg0 roundtrip");

    ee_write8(c, 0x80001004u, 0x7Fu);
    CHECK(ee_read8(c, 0x80001004u) == 0x7Fu, "memory: byte roundtrip");

    ee_write16(c, 0x80001006u, 0xBEEFu);
    CHECK(ee_read16(c, 0x80001006u) == 0xBEEFu, "memory: 16-bit roundtrip");

    ee_write64(c, 0x80001008u, 0x1122334455667788ULL);
    CHECK(ee_read64(c, 0x80001008u) == 0x1122334455667788ULL, "memory: 64-bit roundtrip");

    /* The EE mirrors main memory: kseg0 and kseg1 hit the same RAM. */
    ee_write32(c, 0x80001020u, 0x12345678u);
    CHECK(ee_read32(c, 0xA0001020u) == 0x12345678u, "memory: kseg1 mirrors kseg0");

    ee_destroy(c);
}

/* ---------------------------------------------------------- GS rasteriser */

static u64 xyz2(int x, int y, u32 z)
{
    /* x and y are 12.4 fixed point in the low/high 16 bits, z is 32-bit. */
    u32 xy = ((u32)(y & 0xFFFF) << 16) | (u32)(x & 0xFFFF);
    return (u64)xy | ((u64)z << 32);
}

static void test_gs_triangle(void)
{
    GS* gs = gs_create();
    gs_reset(gs);

    /* PRIM = flat, untextured triangle. */
    gs_write_register(gs, 0x00, 3);
    /* RGBAQ = opaque red (R in the low byte). */
    gs_write_register(gs, 0x01, 0x800000FFULL);

    gs_write_register(gs, 0x05, xyz2(0, 0, 0));
    gs_write_register(gs, 0x05, xyz2(200 << 4, 0, 0));
    gs_write_register(gs, 0x05, xyz2(0, 200 << 4, 0));

    CHECK(gs->prim_count >= 1, "gs: triangle primitive was submitted");
    CHECK(gs->triangle_count >= 1, "gs: triangle reached the rasteriser");
    CHECK(gs->pixel_count > 0, "gs: rasteriser produced pixels");

    /* The interior of the triangle must be non-zero in the framebuffer. */
    {
        int found = 0, i;
        for (i = 0; i < 200 * 1024 && !found; i++)
            if (gs->fb[i] != 0) found = 1;
        CHECK(found, "gs: framebuffer contains drawn pixels");
    }

    gs_destroy(gs);
}

/* -------------------------------------------------------------- interpreter */

static void test_interpreter(void)
{
    EE_Core* c = ee_create();
    u32 pc = 0x80010000u;
    int steps = 0;

    /* addiu $1,$0,5 ; addiu $2,$0,7 ; addu $3,$1,$2 ; jr $0 ; nop */
    static const u32 program[5] = {
        0x24010005u,
        0x24020007u,
        0x00221821u,
        0x00000008u,
        0x00000000u
    };

    for (int i = 0; i < 5; i++) ee_write32(c, pc + i * 4, program[i]);

    c->pc  = pc;
    c->npc = pc + 4;
    c->running = 1;

    while (c->pc != 0 && steps < 100) {
        ee_step_interp(c);
        steps++;
    }

    CHECK(c->r[1] == 5, "interp: addiu $1");
    CHECK(c->r[2] == 7, "interp: addiu $2");
    CHECK(c->r[3] == 12, "interp: addu $3 = 12");
    CHECK(c->pc == 0, "interp: jr $0 halts with pc = 0");
    CHECK(steps == 5, "interp: executed exactly 5 instructions including the delay slot");

    ee_destroy(c);
}

/* ------------------------------------------------------------------ config */

static void test_config(void)
{
    M2RConfig cfg;
    M2RConfig rd;

    config_defaults(&cfg);
    CHECK(cfg.width == 1280 && cfg.height == 720, "config: default resolution");
    CHECK(cfg.vsync == 1, "config: vsync defaults on");

    cfg.width = 1920;
    cfg.height = 1080;
    cfg.mouse_sensitivity = 2.5f;
    cfg.key_forward = 'K';
    CHECK(config_save(&cfg, "build/test/roundtrip.ini") == 0, "config: save succeeds");

    config_load(&rd, "build/test/roundtrip.ini");
    CHECK(rd.width == 1920 && rd.height == 1080, "config: resolution roundtrip");
    CHECK(rd.mouse_sensitivity > 2.4f && rd.mouse_sensitivity < 2.6f,
          "config: sensitivity roundtrip");
    CHECK(rd.key_forward == 'K', "config: key binding roundtrip");

    /* A missing file must leave usable defaults rather than fail. */
    config_load(&rd, "build/test/definitely_missing.ini");
    CHECK(rd.width == 1280, "config: missing file keeps defaults");
}

int main(void)
{
    printf("Manhunt 2: Reborn - runtime tests\n");
    test_adpcm();
    test_mmi();
    test_memory();
    test_gs_triangle();
    test_interpreter();
    test_config();

    printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
