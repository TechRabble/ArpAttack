/* SPDX-License-Identifier: GPL-3.0-only
 * Arp Attack - MIDI clock (F8) generation on the exact tempo map. */
#ifndef AA_CLOCKOUT_H
#define AA_CLOCKOUT_H
#include "aa_timebase.h"
#include "aa_sched.h"

struct aa_clockout { int64_t next_mt; uint32_t generated; };

/* Start at musical position mt (rounded up to the next clock boundary). */
void aa_clockout_reset(struct aa_clockout *o, int64_t mt);
/* Queue every F8 whose hardware time is before hw_horizon. Returns count. */
unsigned aa_clockout_generate(struct aa_clockout *o, const struct aa_timebase *tb,
                              int64_t hw_horizon, struct aa_sched *s, uint8_t ports);
#endif
