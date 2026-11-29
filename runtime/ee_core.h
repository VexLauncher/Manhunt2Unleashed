/* Manhunt 2: Reborn - Emotion Engine core state.
 *
 * Memory map (physical, as seen after translation):
 *   0x00000000  32 MB main RAM
 *   0x70000000  16 KB scratchpad
 *   0x10000000  VU0 code (4 KB) / data (4 KB) at +0x4000
 *   0x11000000  VU1 code (16 KB) / data (16 KB) at +0x4000
 *   0x12000000  GS privileged registers
 *   0x10000000  timers (0x10000000-0x10001FFF)
 *   0x10008000  DMAC
 *   0x1000F000  INTC / SIF / CDVD
 *   0x1C000000  IOP RAM (2 MB)
 *   0x1FC00000  BIOS ROM
 */
#ifndef M2R_EE_CORE_H
#define M2R_EE_CORE_H

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "mips_decode.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct GS    GS;
typedef struct SPU2  SPU2;
typedef struct VU    VU;
typedef struct EE_Core EE_Core;

#define EE_RAM_SIZE       (32u * 1024u * 1024u)
#define EE_SCRATCH_SIZE   0x4000u
#define EE_IOP_RAM_SIZE   (2u * 1024u * 1024u)
#define EE_VU0_CODE_SIZE  0x1000u
#define EE_VU0_DATA_SIZE  0x1000u
#define EE_VU1_CODE_SIZE  0x4000u
#define EE_VU1_DATA_SIZE  0x4000u
#define EE_BIOS_SIZE      0x400000u

#define EE_TLB_ENTRIES 48

typedef struct EETlbEntry {
    u32 vpn2;      /* vaddr >> 13 */
    u32 pfn0, pfn1;/* phys >> 12, even and odd page halves */
    u32 asid;
    u32 mask;      /* page mask register value */
    u32 ps;        /* page size in bytes */
    int valid0, valid1;
    int dirty0, dirty1;
} EETlbEntry;

/* Timers: four EE timers with count/compare/mode. */
typedef struct EETimer {
    u32 count;
    u32 compare;
    u32 mode;
    u32 target;
    u32 hold;
    int overflow;
} EETimer;

typedef struct EEDmacChannel {
    u32 chcr;
    u32 madr;
    u32 qwc;
    u32 tadr;
    u32 asr0, asr1;
    u32 sadr;
    int active;
} EEDmacChannel;

typedef void (*EE_BlockFn)(EE_Core*);

typedef struct EE_Core {
    /* General purpose registers. The R5900 has 128-bit GPRs; r[] holds the
     * low 64 bits, rhi[] the high 64 bits, which is what MMI code touches. */
    u64 r[32];
    u64 rhi[32];
    u32 pc, npc;

    u64 lo, hi;       /* low 64 bits of the 128-bit HI/LO pair */
    u64 lo1, hi1;     /* the pipeline-1 halves */
    u32 sa;           /* shift amount register */

    float    f[32];
    u32      fcr[32];
    u32      fpu_acc; /* sticky exception flags */

    /* COP0 */
    u32 cp0_index, cp0_random, cp0_entrylo0, cp0_entrylo1, cp0_context;
    u32 cp0_pagemask, cp0_wired, cp0_badvaddr, cp0_count, cp0_entryhi;
    u32 cp0_compare, cp0_status, cp0_cause, cp0_epc, cp0_prid, cp0_config;
    u32 cp0_taglo, cp0_taghi, cp0_errorepc;
    u32 cp0_perf, cp0_pccr;

    EETlbEntry tlb[EE_TLB_ENTRIES];

    /* Memory. */
    u8* ram;
    u8* scratch;
    u8* iop_ram;
    u8* bios;
    u32 bios_size;

    /* VU memories are separate so the VU interpreter can access them directly. */
    u8* vu0_code;
    u8* vu0_data;
    u8* vu1_code;
    u8* vu1_data;

    EETimer     timers[4];
    EEDmacChannel dmac[10];

    VU*  vu0;
    VU*  vu1;
    GS*  gs;
    SPU2* spu2;

    /* Block dispatch table: 2-level, lazily allocated. 1M pages x 1024 slots. */
    EE_BlockFn** block_pages;

    int      running;
    int      exit_code;
    u64      insn_count;
    u32      exception_pc;
    u32      cycles;

    /* Diagnostics. */
    u32      unsupported_insn_count;
    u32      last_unsupported_pc;
    u32      last_unsupported_insn;

    void*    userdata;
} EE_Core;

/* --- lifecycle ---------------------------------------------------------- */
EE_Core* ee_create(void);
void     ee_destroy(EE_Core* c);
void     ee_reset(EE_Core* c);

/* --- memory ------------------------------------------------------------- */
u32  ee_translate(EE_Core* c, u32 vaddr, int write);
u8   ee_read8 (EE_Core* c, u32 vaddr);
u16  ee_read16(EE_Core* c, u32 vaddr);
u32  ee_read32(EE_Core* c, u32 vaddr);
u64  ee_read64(EE_Core* c, u32 vaddr);
void ee_write8 (EE_Core* c, u32 vaddr, u8  v);
void ee_write16(EE_Core* c, u32 vaddr, u16 v);
void ee_write32(EE_Core* c, u32 vaddr, u32 v);
void ee_write64(EE_Core* c, u32 vaddr, u64 v);

/* Raw physical access (used by DMA and the GS). */
u32  ee_phys_read32(EE_Core* c, u32 paddr);
void ee_phys_write32(EE_Core* c, u32 paddr, u32 v);

/* --- block registry ----------------------------------------------------- */
void       ee_map_block(EE_Core* c, u32 pc, EE_BlockFn fn);
EE_BlockFn ee_lookup_block(EE_Core* c, u32 pc);
int        ee_block_count(EE_Core* c);

/* --- execution ---------------------------------------------------------- */
/* Generated entry point (produced by the recompiler, linked in). */
void ee_register_generated_blocks(EE_Core* c);

/* Execute until the program halts or the instruction budget is spent. */
void ee_run(EE_Core* c, u64 max_instructions);

/* Execute exactly one instruction (interpreter path). Returns 0 when the
 * instruction could not be executed. */
int  ee_step_interp(EE_Core* c);

/* --- interrupts / exceptions -------------------------------------------- */
void ee_raise_exception(EE_Core* c, u32 cause_code, u32 epc);
void ee_check_interrupts(EE_Core* c);

/* --- devices ------------------------------------------------------------ */
void ee_gs_write_reg(EE_Core* c, u32 reg, u64 value);
u64  ee_gs_read_reg(EE_Core* c, u32 reg);
void ee_timer_tick(EE_Core* c, u32 cycles);
void ee_dmac_step(EE_Core* c);

#ifdef __cplusplus
}
#endif

#endif /* M2R_EE_CORE_H */
