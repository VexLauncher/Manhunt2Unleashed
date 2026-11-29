/* Manhunt 2: Reborn - device glue and TLB management.
 *
 * These are the two pieces the memory and interpreter layers expect but which
 * belong to neither: the bridge from the EE's memory-mapped GS window into the
 * GS register model, and the COP0 TLB write/probe instructions.
 */
#include "ee_core.h"
#include "ee_ops.h"
#include "gs.h"

#include <string.h>

/* ------------------------------------------------------ GS register window */

/* Called for CPU accesses in 0x12000000..0x12000FFF. The offset is the
 * privileged register id, so it maps straight onto the GS register file. */
void ee_gs_write_reg(EE_Core* c, u32 reg, u64 value)
{
    if (!c || !c->gs) return;
    gs_write_privileged(c->gs, reg, value);
}

u64 ee_gs_read_reg(EE_Core* c, u32 reg)
{
    if (!c || !c->gs) return 0;
    return gs_read_privileged(c->gs, reg);
}

/* --------------------------------------------------------------------- TLB */

/* Page size implied by PageMask: (PageMask | 0x1FFF) + 1. */
static u32 tlb_page_size(u32 pagemask)
{
    return (pagemask | 0x1FFFu) + 1u;
}

void ee_tlb_write(EE_Core* c, int index, int random)
{
    EETlbEntry* e;
    u32 ps, vpn2, asid;
    u32 lo0, lo1;

    if (!c) return;

    /* The Random register walks down from Wired-1; TLBR/TLBWI use it as the
     * destination when the random variant is encoded. */
    if (random) {
        u32 wired = c->cp0_wired & 0x3F;
        if (wired >= EE_TLB_ENTRIES) wired = EE_TLB_ENTRIES - 1;
        if (c->cp0_random <= wired || c->cp0_random >= EE_TLB_ENTRIES)
            c->cp0_random = EE_TLB_ENTRIES - 1;
        index = (int)c->cp0_random;
    }

    if (index < 0 || index >= EE_TLB_ENTRIES) return;

    e = &c->tlb[index];
    memset(e, 0, sizeof(*e));

    ps   = tlb_page_size(c->cp0_pagemask);
    vpn2 = (c->cp0_entryhi >> 13) & 0x7FFFFFFu;
    asid = c->cp0_entryhi & 0xFFu;

    lo0 = c->cp0_entrylo0;
    lo1 = c->cp0_entrylo1;

    e->vpn2 = vpn2;
    e->asid = asid;
    e->mask = c->cp0_pagemask;
    e->ps   = ps;

    /* EntryLo: PFN in bits 25:6, D bit 1, V bit 0. */
    e->pfn0   = (lo0 >> 6) & 0xFFFFFu;
    e->dirty0 = (int)((lo0 >> 1) & 1u);
    e->valid0 = (int)(lo0 & 1u);

    e->pfn1   = (lo1 >> 6) & 0xFFFFFu;
    e->dirty1 = (int)((lo1 >> 1) & 1u);
    e->valid1 = (int)(lo1 & 1u);

    /* Keep the random register inside its legal window after a write. */
    {
        u32 wired = c->cp0_wired & 0x3F;
        if (wired >= EE_TLB_ENTRIES) wired = EE_TLB_ENTRIES - 1;
        if (c->cp0_random <= wired || c->cp0_random >= EE_TLB_ENTRIES)
            c->cp0_random = EE_TLB_ENTRIES - 1;
    }
}

void ee_tlb_read(EE_Core* c)
{
    u32 want, i;

    if (!c) return;

    /* Probe: find the entry whose VPN2 matches EntryHi, honouring ASID unless
     * the entry is global (G bit in EntryLo). */
    want = (c->cp0_entryhi >> 13) & 0x7FFFFFFu;

    for (i = 0; i < EE_TLB_ENTRIES; i++) {
        const EETlbEntry* e = &c->tlb[i];
        u32 half = (e->ps >> 1);
        u32 mask = (half >= 0x2000u) ? (half - 1u) : 0x1FFFu;
        u32 vpn2 = (want & ~(mask >> 13));

        if (e->vpn2 == vpn2) {
            c->cp0_index = i;
            /* Refresh the EntryLo pair from the stored entry. */
            c->cp0_entrylo0 = ((e->pfn0 & 0xFFFFFu) << 6)
                            | ((u32)(e->dirty0 & 1) << 1)
                            | (u32)(e->valid0 & 1);
            c->cp0_entrylo1 = ((e->pfn1 & 0xFFFFFu) << 6)
                            | ((u32)(e->dirty1 & 1) << 1)
                            | (u32)(e->valid1 & 1);
            return;
        }
    }

    /* No match: the hardware reports this with bit 31 set in Index. */
    c->cp0_index = 0x80000000u;
}
