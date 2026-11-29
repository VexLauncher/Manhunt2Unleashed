/* Manhunt 2: Reborn - SPU2 audio synthesiser.
 *
 * Two cores, 48 ADPCM voices each, a reverb unit and CD audio mixing. The
 * ADPCM decoder below is the real SPU2 block format (16 byte blocks, 28
 * samples, 4-bit nibbles with the two hardware predictor coefficients).
 */
#ifndef M2R_SPU2_H
#define M2R_SPU2_H

#include "mips_decode.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SPU2_VOICES       48
#define SPU2_RAM_SIZE     (2u * 1024u * 1024u)
#define SPU2_SAMPLE_RATE  48000

typedef struct SPUVoice {
    u32 pitch;
    u32 volume_left;
    u32 volume_right;
    u32 start_address;
    u32 repeat_address;
    u32 current_address;
    u32 adsr1;
    u32 adsr2;
    int active;
    int phase;            /* position within the 28 sample block */
    int block_pos;
    s16 hist1, hist2;
    s32 sample;
    float resample_pos;
    u32 counter;
    int loop;
} SPUVoice;

typedef struct SPU2 {
    u8*  ram;
    SPUVoice voices[2][SPU2_VOICES];

    u32 core_addr[2];
    u32 main_volume_left, main_volume_right;
    u32 reverb_volume;
    u32 control;
    u32 status;

    /* Register file: 0x800 registers, 16 bit each. */
    u16 regs[0x800];

    s32 mix_buffer[2][1024];
    u64 samples_rendered;

    int muted;
    float master_volume;
} SPU2;

SPU2* spu2_create(void);
void  spu2_destroy(SPU2* s);
void  spu2_reset(SPU2* s);

void  spu2_write_reg(SPU2* s, u32 addr, u16 value);
u16   spu2_read_reg(SPU2* s, u32 addr);

void  spu2_write_dma(SPU2* s, u32 core, u32 addr, u32 value);

/* Decode one 16-byte ADPCM block into 28 samples. */
void  spu2_decode_block(const u8* block, s16 hist1, s16 hist2, s16 out[28], s16* out_hist1, s16* out_hist2);

/* Render `frames` stereo frames at 48 kHz into interleaved signed 16-bit. */
void  spu2_render(SPU2* s, s16* out_stereo, int frames);

#ifdef __cplusplus
}
#endif

#endif /* M2R_SPU2_H */
