/* Manhunt 2: Reborn - execution driver.
 *
 * Owns the main loop that alternates between statically recompiled native
 * blocks and the interpreter fallback.
 */
#include "ee_core.h"
#include "ee_ops.h"
#include "gs.h"
#include "spu2.h"
#include "vu.h"
#include "log.h"

#include <stdio.h>

/* Provided by the recompiler's generated translation unit. A build without
 * generated code (the unit tests) supplies the empty default below. */
#if defined(__GNUC__)
__attribute__((weak))
#endif
void ee_register_generated_blocks(EE_Core* c)
{
    (void)c;
    LOG_WARN("no generated blocks linked: running fully interpreted");
}

void ee_trap_unsupported(EE_Core* c, u32 pc, u32 insn)
{
    c->unsupported_insn_count++;
    c->last_unsupported_pc   = pc;
    c->last_unsupported_insn = insn;
    LOG_ERROR("unsupported instruction %08X at %08X", insn, pc);
    /* Continuing would silently corrupt state, so stop and report instead. */
    c->running   = 0;
    c->exit_code = 2;
}

void ee_run(EE_Core* c, u64 max_instructions)
{
    u64 deadline = c->insn_count + max_instructions;

    while (c->running && c->insn_count < deadline) {
        EE_BlockFn fn = ee_lookup_block(c, c->pc);
        if (fn) {
            fn(c);
        } else {
            ee_step_interp(c);
        }

        c->cycles++;
        ee_timer_tick(c, 1);
        ee_check_interrupts(c);

        /* A jump into unmapped space with pc == 0 is how PS2 programs
         * signal that they are done. */
        if (c->pc == 0 && !ee_lookup_block(c, 0)) {
            c->running = 0;
        }
    }
}
