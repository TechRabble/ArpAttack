/* SPDX-License-Identifier: GPL-3.0-only */
#include "aa_clockout.h"

void aa_clockout_reset(struct aa_clockout *o, int64_t mt)
{
    int64_t r = mt % AA_CLOCK_DIV;
    if (r < 0) r += AA_CLOCK_DIV;
    o->next_mt = r ? mt + (AA_CLOCK_DIV - r) : mt;
    o->generated = 0;
}

unsigned aa_clockout_generate(struct aa_clockout *o, const struct aa_timebase *tb,
                              int64_t hw_horizon, struct aa_sched *s, uint8_t ports)
{
    static const uint8_t f8 = 0xf8;
    unsigned n = 0;
    for (;;) {
        int64_t hw = aa_timebase_hw(tb, o->next_mt);
        if (hw >= hw_horizon) break;
        if (aa_sched_push(s, hw, ports, &f8, 1) < 0) break;   /* retry next call */
        o->next_mt += AA_CLOCK_DIV;
        ++o->generated; ++n;
    }
    return n;
}
