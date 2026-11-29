/* Manhunt 2: Reborn - EE memory subsystem.
 *
 * Implements the Emotion Engine physical map, the 48 entry TLB used for the
 * kuseg window, and routing to the on-chip devices (timers, DMAC, INTC, SIF,
 * GIF, GS, VU memories).
 */
#include "ee_core.h"
#include "ee_ops.h"
#include "gs.h"
#include "spu2.h"
#include "vu.h"
#include "log.h"

#include <stdio.h>

/* ------------------------------------------------------------------ setup */

EE_Core* ee_create(void)
{
    EE_Core* c = (EE_Core*)calloc(1, sizeof(EE_Core));
    if (!c) return NULL;

    c->ram       = (u8*)calloc(1, EE_RAM_SIZE);
    c->scratch   = (u8*)calloc(1, EE_SCRATCH_SIZE);
    c->iop_ram   = (u8*)calloc(1, EE_IOP_RAM_SIZE);
    c->bios      = (u8*)calloc(1, EE_BIOS_SIZE);
    c->vu0_code  = (u8*)calloc(1, EE_VU0_CODE_SIZE);
    c->vu0_data  = (u8*)calloc(1, EE_VU0_DATA_SIZE);
    c->vu1_code  = (u8*)calloc(1, EE_VU1_CODE_SIZE);
    c->vu1_data  = (u8*)calloc(1, EE_VU1_DATA_SIZE);
    c->block_pages = (EE_BlockFn**)calloc(1u << 20, sizeof(EE_BlockFn*));

    if (!c->ram || !c->scratch || !c->iop_ram || !c->bios || !c->vu0_code ||
        !c->vu0_data || !c->vu1_code || !c->vu1_data || !c->block_pages) {
        ee_destroy(c);
        return NULL;
    }

    c->vu0  = vu_create(0, c->vu0_code, c->vu0_data, EE_VU0_CODE_SIZE, EE_VU0_DATA_SIZE);
    c->vu1  = vu_create(1, c->vu1_code, c->vu1_data, EE_VU1_CODE_SIZE, EE_VU1_DATA_SIZE);
    c->gs   = gs_create();
    c->spu2 = spu2_create();

    ee_reset(c);
    return c;
}

void ee_destroy(EE_Core* c)
{
    if (!c) return;
    if (c->vu0)  vu_destroy(c->vu0);
    if (c->vu1)  vu_destroy(c->vu1);
    if (c->gs)   gs_destroy(c->gs);
    if (c->spu2) spu2_destroy(c->spu2);
    if (c->block_pages) {
        for (u32 i = 0; i < (1u << 20); i++) free(c->block_pages[i]);
        free(c->block_pages);
    }
    free(c->ram);
    free(c->scratch);
    free(c->iop_ram);
    free(c->bios);
    free(c->vu0_code);
    free(c->vu0_data);
    free(c->vu1_code);
    free(c->vu1_data);
    free(c);
}

void ee_reset(EE_Core* c)
{
    memset(c->r, 0, sizeof(c->r));
    memset(c->rhi, 0, sizeof(c->rhi));
    memset(c->f, 0, sizeof(c->f));
    memset(c->fcr, 0, sizeof(c->fcr));
    c->lo = c->hi = c->lo1 = c->hi1 = 0;
    c->sa = 0;
    c->pc = 0x00100000u;
    c->npc = c->pc + 4;
    c->cp0_prid   = 0x00000059u;   /* EE core id 0x59 */
    c->cp0_config = 0x00000000u;
    c->cp0_status = 0x40000000u;   /* BEV */
    c->cp0_random = 47;
    memset(c->tlb, 0, sizeof(c->tlb));
    memset(c->timers, 0, sizeof(c->timers));
    memset(c->dmac, 0, sizeof(c->dmac));
    c->running = 1;
    c->exit_code = 0;
    c->insn_count = 0;
    c->unsupported_insn_count = 0;
    if (c->vu0)  vu_reset(c->vu0);
    if (c->vu1)  vu_reset(c->vu1);
    if (c->gs)   gs_reset(c->gs);
    if (c->spu2) spu2_reset(c->spu2);
}

/* -------------------------------------------------------- block registry */

void ee_map_block(EE_Core* c, u32 pc, EE_BlockFn fn)
{
    u32 page = pc >> 12;
    if (page >= (1u << 20)) return;
    if (!c->block_pages[page]) {
        c->block_pages[page] = (EE_BlockFn*)calloc(1024, sizeof(EE_BlockFn));
        if (!c->block_pages[page]) return;
    }
    c->block_pages[page][(pc >> 2) & 0x3FF] = fn;
}

EE_BlockFn ee_lookup_block(EE_Core* c, u32 pc)
{
    u32 page = pc >> 12;
    if (page >= (1u << 20)) return NULL;
    EE_BlockFn* p = c->block_pages[page];
    if (!p) return NULL;
    return p[(pc >> 2) & 0x3FF];
}

int ee_block_count(EE_Core* c)
{
    int n = 0;
    for (u32 i = 0; i < (1u << 20); i++) {
        if (!c->block_pages[i]) continue;
        for (u32 j = 0; j < 1024; j++) if (c->block_pages[i][j]) n++;
    }
    return n;
}

/* ------------------------------------------------------- address translate */

static u32 tlb_page_size(u32 pagemask)
{
    switch (pagemask & 0x01FFE000u) {
    case 0x00000000u: return 0x1000u;
    case 0x00006000u: return 0x4000u;
    case 0x0001E000u: return 0x10000u;
    case 0x0007E000u: return 0x40000u;
    case 0x001FE000u: return 0x100000u;
    case 0x007FE000u: return 0x400000u;
    case 0x01FFE000u: return 0x1000000u;
    default:          return 0x1000u;
    }
}

u32 ee_translate(EE_Core* c, u32 vaddr, int write)
{
    /* kseg0/kseg1 (0x80000000-0xBFFFFFFF) and kseg2/3 map straight through. */
    if (vaddr >= 0x80000000u) return vaddr & 0x1FFFFFFFu;
    if (vaddr >= 0x40000000u) return vaddr & 0x1FFFFFFFu;

    /* kuseg: walk the TLB. */
    u32 vpn = vaddr >> 13;
    for (int i = 0; i < EE_TLB_ENTRIES; i++) {
        EETlbEntry* e = &c->tlb[i];
        if (!e->ps) continue;
        u32 maskbits = (e->ps >> 13) - 1u;
        if (((vpn ^ e->vpn2) & ~maskbits) != 0) continue;
        int odd = (vaddr & (e->ps >> 1)) ? 1 : 0;
        if (odd) {
            if (!e->valid1 || (write && !e->dirty1)) continue;
        } else {
            if (!e->valid0 || (write && !e->dirty0)) continue;
        }
        u32 pfn = odd ? e->pfn1 : e->pfn0;
        return (pfn << 12) | (vaddr & (e->ps - 1u));
    }

    /* No matching entry: identity map the low 32 MB, which is what unmapped
     * kuseg code uses on this platform. Anything else is a genuine TLB miss
     * that the retail game never performs on the paths we execute. */
    if (vaddr < EE_RAM_SIZE) return vaddr;

    if (log_ratelimit("ee_unmapped", 8)) {
        LOGW("unmapped kuseg access at %08X (no TLB entry); treating as identity", vaddr);
    }
    return vaddr & 0x1FFFFFFFu;
}

/* ------------------------------------------------------------- RAM access */

static u8* region_ptr(EE_Core* c, u32 paddr, u32 len, u32* out_off)
{
    if (paddr < EE_RAM_SIZE) {
        if (paddr + len <= EE_RAM_SIZE) { *out_off = paddr; return c->ram; }
        return NULL;
    }
    if (paddr >= 0x70000000u && paddr < 0x70000000u + EE_SCRATCH_SIZE) {
        if (paddr + len <= 0x70000000u + EE_SCRATCH_SIZE) {
            *out_off = paddr - 0x70000000u;
            return c->scratch;
        }
        return NULL;
    }
    if (paddr >= 0x1C000000u && paddr < 0x1C000000u + EE_IOP_RAM_SIZE) {
        if (paddr + len <= 0x1C000000u + EE_IOP_RAM_SIZE) {
            *out_off = paddr - 0x1C000000u;
            return c->iop_ram;
        }
        return NULL;
    }
    if (paddr >= 0x1FC00000u && paddr < 0x20000000u) {
        if (paddr + len <= 0x1FC00000u + EE_BIOS_SIZE) {
            *out_off = paddr - 0x1FC00000u;
            return c->bios;
        }
        return NULL;
    }
    if (paddr >= 0x10004000u && paddr < 0x10004000u + EE_VU0_CODE_SIZE) {
        *out_off = paddr - 0x10004000u;
        return c->vu0_code;
    }
    if (paddr >= 0x10005000u && paddr < 0x10005000u + EE_VU0_DATA_SIZE) {
        *out_off = paddr - 0x10005000u;
        return c->vu0_data;
    }
    if (paddr >= 0x11000000u && paddr < 0x11000000u + EE_VU1_CODE_SIZE) {
        *out_off = paddr - 0x11000000u;
        return c->vu1_code;
    }
    if (paddr >= 0x11004000u && paddr < 0x11004000u + EE_VU1_DATA_SIZE) {
        *out_off = paddr - 0x11004000u;
        return c->vu1_data;
    }
    return NULL;
}

/* --------------------------------------------------------------- devices */

static void gif_fifo_write(EE_Core* c, u32 value);
static void sif_fifo_write(EE_Core* c, u32 value);

static u32 device_read32(EE_Core* c, u32 paddr)
{
    /* Timers. */
    if (paddr >= 0x10000000u && paddr < 0x10002000u) {
        u32 idx = (paddr >> 11) & 3;
        u32 reg = paddr & 0x7FF;
        EETimer* t = &c->timers[idx];
        switch (reg) {
        case 0x000: return t->count;
        case 0x010: return t->mode;
        case 0x020: return t->target;
        default:    return 0;
        }
    }
    /* INTC. */
    if (paddr >= 0x1000F000u && paddr < 0x1000F100u) {
        u32 off = paddr - 0x1000F000u;
        switch (off) {
        case 0x00: return c->cp0_status & 0xFFFF;  /* ISTAT */
        case 0x10: return 0;                        /* I_MASK */
        default:   return 0;
        }
    }
    /* DMAC. */
    if (paddr >= 0x10008000u && paddr < 0x1000E000u) {
        u32 off = paddr - 0x10008000u;
        u32 ch = off >> 8;
        u32 reg = off & 0xFF;
        if (ch < 10) {
            EEDmacChannel* d = &c->dmac[ch];
            switch (reg) {
            case 0x00: return d->chcr;
            case 0x10: return d->madr;
            case 0x20: return d->qwc;
            case 0x30: return d->tadr;
            case 0x40: return d->asr0;
            case 0x50: return d->asr1;
            case 0x80: return d->sadr;
            default:   return 0;
            }
        }
        if (off == 0x0000) return 0; /* D_CTRL */
        return 0;
    }
    /* SIF. */
    if (paddr >= 0x1000F200u && paddr < 0x1000F300u) return 0;
    /* GS privileged registers. */
    if (paddr >= 0x12000000u && paddr < 0x12001000u) {
        return ee_gs_read_reg(c, paddr - 0x12000000u);
    }
    /* IPU - not implemented, reads as zero. */
    if (paddr >= 0x10002000u && paddr < 0x10003000u) return 0;

    return 0;
}

static void device_write32(EE_Core* c, u32 paddr, u32 value)
{
    /* Timers. */
    if (paddr >= 0x10000000u && paddr < 0x10002000u) {
        u32 idx = (paddr >> 11) & 3;
        u32 reg = paddr & 0x7FF;
        EETimer* t = &c->timers[idx];
        switch (reg) {
        case 0x000: t->count = value; break;
        case 0x010: t->mode = value; break;
        case 0x020:
            t->compare = value;
            t->overflow = 0;
            break;
        default: break;
        }
        return;
    }
    /* INTC. */
    if (paddr >= 0x1000F000u && paddr < 0x1000F100u) {
        u32 off = paddr - 0x1000F000u;
        if (off == 0x00) {
            /* I_STAT: writing 1 clears the bit. */
            u32 istat = c->cp0_status & 0xFFFF;
            istat &= ~value;
            c->cp0_status = (c->cp0_status & 0xFFFF0000u) | istat;
        }
        return;
    }
    /* GIF FIFO. */
    if (paddr >= 0x10003000u && paddr < 0x10003010u) {
        gif_fifo_write(c, value);
        return;
    }
    /* SIF FIFO. */
    if (paddr >= 0x1000F200u && paddr < 0x1000F300u) {
        sif_fifo_write(c, value);
        return;
    }
    /* DMAC. */
    if (paddr >= 0x10008000u && paddr < 0x1000E000u) {
        u32 off = paddr - 0x10008000u;
        u32 ch = off >> 8;
        u32 reg = off & 0xFF;
        if (ch < 10) {
            EEDmacChannel* d = &c->dmac[ch];
            switch (reg) {
            case 0x00: d->chcr = value; break;
            case 0x10: d->madr = value; break;
            case 0x20: d->qwc  = value; break;
            case 0x30: d->tadr = value; break;
            case 0x40: d->asr0 = value; break;
            case 0x50: d->asr1 = value; break;
            case 0x80: d->sadr = value; break;
            default: break;
            }
            /* Bit 0 of CHCR starts the channel; bit 8 = direction (1 = from memory). */
            if (reg == 0x00 && (value & 1u)) {
                d->active = 1;
                ee_dmac_step(c);
            }
        }
        return;
    }
    /* GS privileged registers. */
    if (paddr >= 0x12000000u && paddr < 0x12001000u) {
        ee_gs_write_reg(c, paddr - 0x12000000u, value);
        return;
    }
    /* GS general registers are write-only through the GIF, but a CPU write to
     * 0x12001000+ is legal; forward it. */
    if (paddr >= 0x12001000u && paddr < 0x12002000u) {
        gs_write_register_direct(c->gs, paddr - 0x12001000u, value);
        return;
    }
    if (paddr >= 0x10002000u && paddr < 0x10003000u) return; /* IPU stub */
}

/* ----------------------------------------------------------- 8/16/32/64 */

u32 ee_phys_read32(EE_Core* c, u32 paddr)
{
    u32 off;
    u8* p = region_ptr(c, paddr, 4, &off);
    if (p) {
        u32 v;
        memcpy(&v, p + off, 4);
        return v;
    }
    return device_read32(c, paddr);
}

void ee_phys_write32(EE_Core* c, u32 paddr, u32 v)
{
    u32 off;
    u8* p = region_ptr(c, paddr, 4, &off);
    if (p) {
        memcpy(p + off, &v, 4);
        return;
    }
    device_write32(c, paddr, v);
}

u8 ee_read8(EE_Core* c, u32 vaddr)
{
    u32 pa = ee_translate(c, vaddr, 0);
    u32 off;
    u8* p = region_ptr(c, pa, 1, &off);
    if (p) return p[off];
    return (u8)(ee_phys_read32(c, pa & ~3u) >> (8 * (pa & 3)));
}

u16 ee_read16(EE_Core* c, u32 vaddr)
{
    u32 pa = ee_translate(c, vaddr, 0);
    u32 off;
    u8* p = region_ptr(c, pa, 2, &off);
    if (p) {
        u16 v;
        memcpy(&v, p + off, 2);
        return v;
    }
    return (u16)(ee_phys_read32(c, pa & ~3u) >> (8 * (pa & 3)));
}

u32 ee_read32(EE_Core* c, u32 vaddr)
{
    return ee_phys_read32(c, ee_translate(c, vaddr, 0));
}

u64 ee_read64(EE_Core* c, u32 vaddr)
{
    u32 pa = ee_translate(c, vaddr, 0);
    u32 off;
    u8* p = region_ptr(c, pa, 8, &off);
    if (p) {
        u64 v;
        memcpy(&v, p + off, 8);
        return v;
    }
    u64 lo = ee_phys_read32(c, pa);
    u64 hi = ee_phys_read32(c, pa + 4);
    return lo | (hi << 32);
}

void ee_write8(EE_Core* c, u32 vaddr, u8 v)
{
    u32 pa = ee_translate(c, vaddr, 1);
    u32 off;
    u8* p = region_ptr(c, pa, 1, &off);
    if (p) { p[off] = v; return; }
    u32 word = ee_phys_read32(c, pa & ~3u);
    u32 shift = 8 * (pa & 3);
    word = (word & ~(0xFFu << shift)) | ((u32)v << shift);
    ee_phys_write32(c, pa & ~3u, word);
}

void ee_write16(EE_Core* c, u32 vaddr, u16 v)
{
    u32 pa = ee_translate(c, vaddr, 1);
    u32 off;
    u8* p = region_ptr(c, pa, 2, &off);
    if (p) {
        memcpy(p + off, &v, 2);
        return;
    }
    u32 word = ee_phys_read32(c, pa & ~3u);
    u32 shift = 8 * (pa & 3);
    word = (word & ~(0xFFFFu << shift)) | ((u32)v << shift);
    ee_phys_write32(c, pa & ~3u, word);
}

void ee_write32(EE_Core* c, u32 vaddr, u32 v)
{
    ee_phys_write32(c, ee_translate(c, vaddr, 1), v);
}

void ee_write64(EE_Core* c, u32 vaddr, u64 v)
{
    u32 pa = ee_translate(c, vaddr, 1);
    u32 off;
    u8* p = region_ptr(c, pa, 8, &off);
    if (p) {
        memcpy(p + off, &v, 8);
        return;
    }
    ee_phys_write32(c, pa, (u32)(v & 0xFFFFFFFFu));
    ee_phys_write32(c, pa + 4, (u32)(v >> 32));
}

/* ------------------------------------------------------------------- GIF */

#define GIF_FIFO_SIZE 64
static struct {
    u32 fifo[GIF_FIFO_SIZE];
    int count;
    u32 nloop;
    int mode;         /* 0 = tag, 1 = data */
    int nreg;
    int regs[16];
    int preg_index;
    u32 reg_data[16][2];
    int words_per_reg[16];
    int words_collected;
} g_gif;

static void gif_reset_state(void)
{
    memset(&g_gif, 0, sizeof(g_gif));
}

static void gif_deliver(void)
{
    /* Hand the assembled registers to the GS. */
    EE_Core* c = NULL;
    (void)c;
}

static void gif_process(EE_Core* c);

static void gif_fifo_write(EE_Core* c, u32 value)
{
    if (g_gif.count >= GIF_FIFO_SIZE) {
        g_gif.count = 0;
    }
    g_gif.fifo[g_gif.count++] = value;
    gif_process(c);
}

/* Number of 64-bit words a GS register transfer consumes. */
static int gs_reg_words(int reg)
{
    switch (reg) {
    case 0x00: return 1; /* PRIM      */
    case 0x01: return 1; /* RGBAQ     */
    case 0x02: return 1; /* ST        */
    case 0x03: return 1; /* UV        */
    case 0x04: return 1; /* XYZF2     */
    case 0x05: return 1; /* XYZ2      */
    case 0x06: return 1; /* TEX0_1    */
    case 0x07: return 1; /* TEX0_2    */
    case 0x08: return 1; /* CLAMP_1   */
    case 0x09: return 1; /* CLAMP_2   */
    case 0x0A: return 1; /* FOG       */
    case 0x0C: return 1; /* XYZF3     */
    case 0x0D: return 1; /* XYZ3      */
    case 0x0E: return 1; /* A+D       */
    case 0x0F: return 1; /* NOP       */
    case 0x10: return 1; /* TEX1_1    */
    case 0x11: return 1; /* TEX1_2    */
    case 0x12: return 1; /* TEX2_1    */
    case 0x13: return 1; /* TEX2_2    */
    case 0x14: return 1; /* XYOFFSET_1*/
    case 0x15: return 1; /* XYOFFSET_2*/
    case 0x16: return 1; /* PRMODECONT*/
    case 0x17: return 1; /* PRMODE    */
    case 0x18: return 1; /* TEXCLUT   */
    case 0x19: return 2; /* SCANMSK   */
    case 0x1A: return 1; /* MIPTBP1_1 */
    case 0x1B: return 1; /* MIPTBP1_2 */
    case 0x1C: return 1; /* MIPTBP2_1 */
    case 0x1D: return 1; /* MIPTBP2_2 */
    case 0x1E: return 1; /* TEXA      */
    case 0x1F: return 1; /* FOGCOL    */
    case 0x20: return 1; /* TEXFLUSH  */
    case 0x21: return 1; /* SCISSOR_1 */
    case 0x22: return 1; /* SCISSOR_2 */
    case 0x23: return 1; /* ALPHA_1   */
    case 0x24: return 1; /* ALPHA_2   */
    case 0x25: return 1; /* DIMX      */
    case 0x26: return 1; /* DTHE      */
    case 0x27: return 1; /* COLCLAMP  */
    case 0x28: return 1; /* TEST_1    */
    case 0x29: return 1; /* TEST_2    */
    case 0x2A: return 1; /* PABE      */
    case 0x2B: return 1; /* FBA_1     */
    case 0x2C: return 1; /* FBA_2     */
    case 0x2D: return 1; /* FRAME_1   */
    case 0x2E: return 1; /* FRAME_2   */
    case 0x2F: return 1; /* ZBUF_1    */
    case 0x30: return 1; /* ZBUF_2    */
    case 0x31: return 1; /* BITBLTBUF */
    case 0x32: return 1; /* TRXPOS    */
    case 0x33: return 1; /* TRXREG    */
    case 0x34: return 1; /* TRXDIR    */
    case 0x35: return 1; /* HWREG     */
    case 0x36: return 1; /* SIGNAL    */
    case 0x37: return 1; /* FINISH    */
    case 0x38: return 1; /* LABEL     */
    default:   return 1;
    }
}

static void gif_process(EE_Core* c)
{
    while (g_gif.count > 0) {
        if (g_gif.mode == 0) {
            /* Reading a GIFtag. */
            if (g_gif.count < 2) return;
            u32 lo = g_gif.fifo[0];
            u32 hi = g_gif.fifo[1];
            memmove(g_gif.fifo, g_gif.fifo + 2, (g_gif.count - 2) * sizeof(u32));
            g_gif.count -= 2;

            u32 nloop = lo & 0x7FFF;
            u32 eop   = (lo >> 15) & 1;
            u32 pre   = (lo >> 46) & 1;
            (void)eop; (void)pre;
            u32 nreg  = (lo >> 28) & 0xF;
            if (nreg == 0) nreg = 16;
            g_gif.nloop = nloop;
            g_gif.nreg = (int)nreg;
            g_gif.preg_index = 0;
            g_gif.words_collected = 0;
            g_gif.mode = 1;
            if (nloop == 0) { g_gif.mode = 0; continue; }
            for (u32 i = 0; i < nreg; i++) {
                g_gif.regs[i] = (int)((hi >> (i * 4)) & 0xF);
            }
            /* FLG (bit 58/59) selects packed vs reglist; both are handled by
             * consuming one 64-bit word per register in the list. */
        } else {
            /* Data phase. */
            int reg = g_gif.regs[g_gif.preg_index];
            int need = gs_reg_words(reg);
            if (g_gif.words_collected == 0 && g_gif.count < 2) return;
            /* Each register transfer is one 64-bit word (two FIFO words). */
            if (g_gif.count < 2) return;
            u64 value = (u64)g_gif.fifo[0] | ((u64)g_gif.fifo[1] << 32);
            memmove(g_gif.fifo, g_gif.fifo + 2, (g_gif.count - 2) * sizeof(u32));
            g_gif.count -= 2;
            (void)need;
            gs_write_gif_register(c->gs, reg, value);

            g_gif.preg_index++;
            if (g_gif.preg_index >= g_gif.nreg) {
                g_gif.preg_index = 0;
                if (g_gif.nloop > 0) g_gif.nloop--;
                if (g_gif.nloop == 0) g_gif.mode = 0;
            }
        }
    }
}

/* ------------------------------------------------------------------- SIF */

static struct {
    u32 out_fifo[64];
    int out_count;
} g_sif;

static void sif_fifo_write(EE_Core* c, u32 value)
{
    (void)c;
    if (g_sif.out_count < 64) g_sif.out_fifo[g_sif.out_count++] = value;
    else g_sif.out_count = 0;
}

/* ------------------------------------------------------------------ DMAC */

static void dma_gif(EE_Core* c, EEDmacChannel* d)
{
    u32 addr = d->madr & 0x1FFFFFFFu;
    u32 words = d->qwc;
    for (u32 i = 0; i < words * 4; i += 4) {
        u32 v = ee_phys_read32(c, addr + i);
        gif_fifo_write(c, v);
    }
    d->madr = addr + words * 16;
    d->chcr &= ~1u;
    d->active = 0;
}

static void dma_vif1(EE_Core* c, EEDmacChannel* d)
{
    u32 addr = d->madr & 0x1FFFFFFFu;
    u32 words = d->qwc;
    /* VIF unpack: walk the tag chain, copying data into VU1 memory.
     * The full VIF unpacker (with V4-32, V4-16, S-32 masking) lives in vu.c. */
    vif1_dma_transfer(c, addr, words);
    d->madr = addr + words * 16;
    d->chcr &= ~1u;
    d->active = 0;
}

void ee_dmac_step(EE_Core* c)
{
    for (int i = 0; i < 10; i++) {
        EEDmacChannel* d = &c->dmac[i];
        if (!d->active) continue;
        switch (i) {
        case 1: dma_vif1(c, d); break;
        case 2: dma_gif(c, d); break;
        case 5: {
            /* SIF0: IOP -> EE. Copy the IOP RAM window into EE RAM. */
            u32 src = d->madr & 0x1FFFFFFFu;
            u32 dst = d->sadr & 0x1FFFFFFFu;
            for (u32 k = 0; k < d->qwc * 16; k++) {
                u8 v = ee_read8(c, 0x1C000000u + ((src + k) & (EE_IOP_RAM_SIZE - 1)));
                c->ram[(dst + k) & (EE_RAM_SIZE - 1)] = v;
            }
            d->chcr &= ~1u;
            d->active = 0;
            break;
        }
        case 6: {
            u32 src = d->madr & 0x1FFFFFFFu;
            u32 dst = d->sadr & 0x1FFFFFFFu;
            for (u32 k = 0; k < d->qwc * 16; k++) {
                u8 v = c->ram[(src + k) & (EE_RAM_SIZE - 1)];
                c->iop_ram[(dst + k) & (EE_IOP_RAM_SIZE - 1)] = v;
            }
            d->chcr &= ~1u;
            d->active = 0;
            break;
        }
        case 8: {
            /* SPR0: main RAM <-> scratchpad. */
            u32 src = d->madr & 0x1FFFFFFFu;
            u32 dst = d->sadr & (EE_SCRATCH_SIZE - 1);
            for (u32 k = 0; k < d->qwc * 16 && dst + k < EE_SCRATCH_SIZE; k++) {
                c->scratch[dst + k] = c->ram[(src + k) & (EE_RAM_SIZE - 1)];
            }
            d->chcr &= ~1u;
            d->active = 0;
            break;
        }
        default:
            d->chcr &= ~1u;
            d->active = 0;
            break;
        }
    }
}

/* ---------------------------------------------------------------- timers */

void ee_timer_tick(EE_Core* c, u32 cycles)
{
    for (int i = 0; i < 4; i++) {
        EETimer* t = &c->timers[i];
        if (!(t->mode & 0x80)) continue;   /* bit 7 = running */
        t->count += cycles;
        if (t->count >= t->compare) {
            t->count = 0;
            t->overflow = 1;
            c->cp0_status |= (1u << (9 + i));  /* timer interrupt */
        }
    }
    c->cycles += cycles;
}

/* ------------------------------------------------------------ exceptions */

void ee_raise_exception(EE_Core* c, u32 cause_code, u32 epc)
{
    c->cp0_cause = (c->cp0_cause & ~0x7Cu) | ((cause_code & 0x1F) << 2);
    c->cp0_epc = epc;
    c->cp0_status |= 0x2u;   /* ERL */
    c->pc = 0x80000180u;
    c->npc = c->pc + 4;
    LOGW("EE exception %u at %08X", cause_code, epc);
}

void ee_check_interrupts(EE_Core* c)
{
    u32 istat = c->cp0_status & 0xFFFFu;
    u32 imask = (c->cp0_status >> 16) & 0xFFFFu;
    if (istat & imask & 0x400u) {
        if (c->cp0_status & 1u) { /* IE */
            ee_raise_exception(c, 0, c->pc);
        }
    }
}
