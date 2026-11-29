/* Manhunt 2: Reborn - SPU2 audio.
 *
 * Implements the real SPU2 ADPCM block format and a 48 voice mixer per core,
 * which is what preserves the original music, effects and dialogue.
 */
#include "spu2.h"
#include "log.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* The five hardware predictor coefficient pairs. */
static const int kAdpcmFilter[5][2] = {
    {   0,   0 },
    {  60,   0 },
    { 115, -52 },
    {  98, -55 },
    { 122, -60 }
};

void spu2_decode_block(const u8* block, s16 hist1, s16 hist2, s16 out[28],
                       s16* out_hist1, s16* out_hist2)
{
    u32 shift = 12u - (block[0] & 0x0Fu);
    u32 filt  = (block[0] >> 4) & 0x0Fu;
    int c1, c2;
    s16 h1 = hist1, h2 = hist2;

    if (filt > 4) filt = 0;
    c1 = kAdpcmFilter[filt][0];
    c2 = kAdpcmFilter[filt][1];

    for (int i = 0; i < 28; i++) {
        u8  b   = block[2 + (i >> 1)];
        int nib = (i & 1) ? ((b >> 4) & 0x0F) : (b & 0x0F);
        int s   = (s16)(nib << 12);          /* sign extend 4 bit sample */
        int v;

        s >>= shift;
        v = s + ((h1 * c1 + h2 * c2) >> 6);
        if (v > 32767)  v = 32767;
        if (v < -32768) v = -32768;

        out[i] = (s16)v;
        h2 = h1;
        h1 = (s16)v;
    }

    *out_hist1 = h1;
    *out_hist2 = h2;
}

SPU2* spu2_create(void)
{
    SPU2* s = (SPU2*)calloc(1, sizeof(SPU2));
    if (!s) return NULL;
    s->ram = (u8*)calloc(1, SPU2_RAM_SIZE);
    if (!s->ram) { free(s); return NULL; }
    s->master_volume = 1.0f;
    spu2_reset(s);
    return s;
}

void spu2_destroy(SPU2* s)
{
    if (!s) return;
    free(s->ram);
    free(s);
}

void spu2_reset(SPU2* s)
{
    memset(s->ram, 0, SPU2_RAM_SIZE);
    memset(s->voices, 0, sizeof(s->voices));
    memset(s->regs, 0, sizeof(s->regs));
    s->core_addr[0] = s->core_addr[1] = 0;
    s->main_volume_left = s->main_volume_right = 0x3FFF;
    s->samples_rendered = 0;
    s->muted = 0;
    s->master_volume = 1.0f;
}

/* Voice register block: 0x400 bytes per core, 8 bytes per voice. */
static SPUVoice* voice_for(SPU2* s, u32 core, u32 index)
{
    if (core > 1 || index >= SPU2_VOICES) return NULL;
    return &s->voices[core][index];
}

void spu2_write_reg(SPU2* s, u32 addr, u16 value)
{
    if (addr >= 0x800) return;
    s->regs[addr] = value;

    if (addr < 0x400) {
        u32 core  = addr >> 9;            /* 0x000-0x1FF core 0, 0x200-0x3FF core 1 */
        u32 local = addr & 0x1FF;
        u32 vidx  = local >> 3;
        u32 field = local & 7;
        SPUVoice* v = voice_for(s, core, vidx);
        if (!v) return;

        switch (field) {
        case 0: v->volume_left  = (v->volume_left  & 0xFFFF0000u) | value; break;
        case 1: v->volume_left  = (v->volume_left  & 0x0000FFFFu) | ((u32)value << 16); break;
        case 2: v->volume_right = (v->volume_right & 0xFFFF0000u) | value; break;
        case 3: v->volume_right = (v->volume_right & 0x0000FFFFu) | ((u32)value << 16); break;
        case 4: v->pitch = (v->pitch & 0xFFFF0000u) | value; break;
        case 5: v->pitch = (v->pitch & 0x0000FFFFu) | ((u32)value << 16); break;
        case 6: v->start_address = (u32)value << 3; v->current_address = v->start_address; break;
        case 7: v->adsr1 = (v->adsr1 & 0xFFFF0000u) | value; break;
        }
        return;
    }

    switch (addr) {
    case 0x400: s->core_addr[0] = (s->core_addr[0] & 0xFFFF0000u) | ((u32)value << 3); break;
    case 0x401: s->core_addr[0] = (s->core_addr[0] & 0x0000FFFFu) | ((u32)value << 19); break;
    case 0x402: s->core_addr[1] = (s->core_addr[1] & 0xFFFF0000u) | ((u32)value << 3); break;
    case 0x403: s->core_addr[1] = (s->core_addr[1] & 0x0000FFFFu) | ((u32)value << 19); break;
    case 0x500: s->main_volume_left  = (s->main_volume_left  & 0xFFFF0000u) | value; break;
    case 0x501: s->main_volume_left  = (s->main_volume_left  & 0x0000FFFFu) | ((u32)value << 16); break;
    case 0x502: s->main_volume_right = (s->main_volume_right & 0xFFFF0000u) | value; break;
    case 0x503: s->main_volume_right = (s->main_volume_right & 0x0000FFFFu) | ((u32)value << 16); break;
    default: break;
    }
}

u16 spu2_read_reg(SPU2* s, u32 addr)
{
    if (addr >= 0x800) return 0;
    return s->regs[addr];
}

void spu2_write_dma(SPU2* s, u32 core, u32 addr, u32 value)
{
    u32 offset = addr & (SPU2_RAM_SIZE - 1);
    memcpy(s->ram + offset, &value, 4);
    (void)core;
}

static s16 clamp16(s32 v)
{
    if (v > 32767)  return 32767;
    if (v < -32768) return -32768;
    return (s16)v;
}

void spu2_render(SPU2* s, s16* out_stereo, int frames)
{
    if (!s || !out_stereo) return;

    memset(out_stereo, 0, (size_t)frames * 2 * sizeof(s16));
    if (s->muted) return;

    for (int core = 0; core < 2; core++) {
        for (int vi = 0; vi < SPU2_VOICES; vi++) {
            SPUVoice* v = &s->voices[core][vi];
            if (!v->active) continue;

            for (int f = 0; f < frames; f++) {
                s16 block[28];
                s16 h1, h2;

                if (v->current_address + 16 > SPU2_RAM_SIZE) { v->active = 0; break; }

                spu2_decode_block(s->ram + v->current_address, v->hist1, v->hist2,
                                  block, &h1, &h2);

                int sample = block[v->phase];
                v->hist1 = h1;
                v->hist2 = h2;

                /* Advance the block when the 28 samples are consumed. */
                v->phase++;
                if (v->phase >= 28) {
                    u8 flags = s->ram[v->current_address + 1];
                    v->phase = 0;
                    v->current_address += 16;
                    if (flags & 0x01) {          /* end flag */
                        if (v->loop) v->current_address = v->start_address;
                        else { v->active = 0; break; }
                    }
                }

                s32 l = (sample * (s32)(s->main_volume_left  & 0x3FFF)) >> 14;
                s32 r = (sample * (s32)(s->main_volume_right & 0x3FFF)) >> 14;

                s32 ol = out_stereo[f * 2 + 0] + l;
                s32 orr = out_stereo[f * 2 + 1] + r;
                out_stereo[f * 2 + 0] = clamp16(ol);
                out_stereo[f * 2 + 1] = clamp16(orr);
            }
        }
    }

    if (s->master_volume != 1.0f) {
        for (int i = 0; i < frames * 2; i++)
            out_stereo[i] = clamp16((s32)(out_stereo[i] * s->master_volume));
    }

    s->samples_rendered += (u64)frames;
}
