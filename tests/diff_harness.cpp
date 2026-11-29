/* Manhunt 2: Reborn - differential recompilation test.
 *
 * Runs the same PS2 program twice: once through the reference interpreter and
 * once through statically recompiled native code, then compares every
 * architectural register and the program's result words. This is the check
 * that proves the recompiler is faithful rather than merely "it compiles".
 */
#include "ee_core.h"
#include "ee_ops.h"
#include "elf_loader.h"

#include <stdio.h>
#include <string.h>

extern void ee_register_generated_blocks(EE_Core* c);

#define RESULT_BASE 0x80020000u
#define RESULT_WORDS 7

static int load_into(EE_Core* c, const char* path, u32* entry_out)
{
    ElfImage img;
    memset(&img, 0, sizeof(img));

    if (elf_load_file(&img, path) != 0) {
        printf("FAIL: cannot load %s: %s\n", path, img.error);
        return -1;
    }

    for (int s = 0; s < img.segments_count; s++) {
        const ElfSegment* seg = &img.segments[s];
        u32 off;
        for (off = 0; off + 4 <= seg->filesz; off += 4) {
            u32 word = (u32)img.data[seg->offset + off]
                     | ((u32)img.data[seg->offset + off + 1] << 8)
                     | ((u32)img.data[seg->offset + off + 2] << 16)
                     | ((u32)img.data[seg->offset + off + 3] << 24);
            ee_write32(c, seg->vaddr + off, word);
        }
        for (; off < seg->memsz; off++) ee_write8(c, seg->vaddr + off, 0);
    }

    *entry_out = img.entry;
    return 0;
}

int main(int argc, char** argv)
{
    const char* elf_path = (argc > 1) ? argv[1] : "build/test/synth.elf";
    EE_Core* interp = NULL;
    EE_Core* native = NULL;
    u32 entry_i = 0, entry_n = 0;
    u32 ri[RESULT_WORDS], rn[RESULT_WORDS];
    int i, mismatches = 0;
    long steps = 0;

    printf("Manhunt 2: Reborn - differential recompilation test\n");

    interp = ee_create();
    native = ee_create();
    if (!interp || !native) { printf("FAIL: cannot create cores\n"); return 1; }

    if (load_into(interp, elf_path, &entry_i) != 0) return 1;
    if (load_into(native, elf_path, &entry_n) != 0) return 1;

    /* Path 1: reference interpreter, one instruction at a time. */
    interp->pc = entry_i;
    interp->npc = entry_i + 4;
    interp->running = 1;
    while (interp->pc != 0 && steps < 1000000) {
        ee_step_interp(interp);
        steps++;
    }
    printf("  interpreter: %ld steps, final pc 0x%08X\n", steps, interp->pc);

    /* Path 2: statically recompiled native blocks. */
    ee_register_generated_blocks(native);
    native->pc = entry_n;
    native->npc = entry_n + 4;
    native->running = 1;
    ee_run(native, 1000000);
    printf("  recompiled : pc 0x%08X, unsupported insns %d\n",
           native->pc, native->unsupported_insn_count);

    if (native->unsupported_insn_count != 0) {
        printf("  FAIL: recompiled path hit %d unsupported instructions "
               "(last %08X at %08X)\n",
               native->unsupported_insn_count,
               native->last_unsupported_insn, native->last_unsupported_pc);
        mismatches++;
    }

    /* Compare the result words the program wrote. */
    for (i = 0; i < RESULT_WORDS; i++) {
        ri[i] = ee_read32(interp, RESULT_BASE + i * 4);
        rn[i] = ee_read32(native, RESULT_BASE + i * 4);
        printf("  result[%d]: interpreter %d, recompiled %d%s\n",
               i, (int)ri[i], (int)rn[i], (ri[i] == rn[i]) ? "" : "   <-- MISMATCH");
        if (ri[i] != rn[i]) mismatches++;
    }

    /* Compare the full architectural register file. */
    for (i = 0; i < 32; i++) {
        if (interp->r[i] != native->r[i]) {
            printf("  MISMATCH $%d: interpreter %016llX, recompiled %016llX\n",
                   i, (unsigned long long)interp->r[i],
                   (unsigned long long)native->r[i]);
            mismatches++;
        }
        if (interp->rhi[i] != native->rhi[i]) {
            printf("  MISMATCH $%d (high): interpreter %016llX, recompiled %016llX\n",
                   i, (unsigned long long)interp->rhi[i],
                   (unsigned long long)native->rhi[i]);
            mismatches++;
        }
    }

    /* The program's own expected values, so a shared bug cannot hide. */
    {
        static const u32 expected[RESULT_WORDS] = { 12, 2, 112, 1, 35, 45, 99 };
        for (i = 0; i < RESULT_WORDS; i++) {
            if (rn[i] != expected[i]) {
                printf("  FAIL: result[%d] is %d, expected %d\n",
                       i, (int)rn[i], (int)expected[i]);
                mismatches++;
            }
        }
    }

    ee_destroy(interp);
    ee_destroy(native);

    if (mismatches == 0) {
        printf("PASS: recompiled native code matches the interpreter exactly\n");
        return 0;
    }
    printf("FAIL: %d mismatches\n", mismatches);
    return 1;
}
