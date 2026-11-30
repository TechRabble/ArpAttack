/* SPDX-License-Identifier: GPL-3.0-only
 * Arp Attack - timebase: exact musical-time <-> hardware-time mapping.
 *
 * Musical time (mt) is in engine ticks, 960 per quarter note.
 * Hardware time (hw) is in ticks of a fixed-rate counter (24 MHz on FM-1).
 * Tempo is in milli-BPM. A tempo change starts a new segment at the current
 * musical position, so no error accumulates: every event time is computed
 * directly from the segment origin with one rounding.
 */
#ifndef AA_TIMEBASE_H
#define AA_TIMEBASE_H
#include <stdint.h>

#define AA_PPQN          960
#define AA_CLOCK_DIV     (AA_PPQN / 24)        /* engine ticks per MIDI clock */
#define AA_HW_HZ         24000000LL            /* FM-1 TIMER4 rate */
#define AA_MBPM_MIN      20000u                /* 20 BPM  */
#define AA_MBPM_MAX      300000u               /* 300 BPM */

struct aa_timebase {
    int64_t  mt0;   /* segment origin, musical ticks  */
    int64_t  hw0;   /* segment origin, hardware ticks */
    uint32_t mbpm;  /* tempo of this segment          */
    int64_t  num;   /* hw ticks per engine tick, times mbpm = hz*60000/PPQN */
};

/* hw_hz must make hw_hz*60000 divisible by AA_PPQN (true for 24 MHz). */
void    aa_timebase_init(struct aa_timebase *tb, int64_t hw_hz, uint32_t mbpm,
                         int64_t mt0, int64_t hw0);
/* Exact (one rounding) hardware time of a musical position. */
int64_t aa_timebase_hw(const struct aa_timebase *tb, int64_t mt);
/* Musical position at a hardware time (floor). */
int64_t aa_timebase_mt(const struct aa_timebase *tb, int64_t hw);
/* Change tempo at musical position mt_at; continuity is exact at mt_at.
 * With lookahead scheduling, pass the generation frontier (the musical
 * position of the current hw horizon) so events already queued keep valid
 * times: see aa_timebase_set_tempo_at_horizon. */
void    aa_timebase_set_tempo(struct aa_timebase *tb, uint32_t mbpm, int64_t mt_at);
/* Tempo change that respects already-generated events: takes effect at the
 * first engine tick at or after hw_horizon. Returns that musical position. */
int64_t aa_timebase_set_tempo_at_horizon(struct aa_timebase *tb, uint32_t mbpm, int64_t hw_horizon);
uint32_t aa_clamp_mbpm(uint32_t mbpm);

/* Extend a wrapping 32-bit hardware counter to 64 bits. Call at least once
 * per wrap period (179 s at 24 MHz); single writer. */
struct aa_hw_extend { uint32_t last; int64_t high; };
int64_t aa_hw_extend(struct aa_hw_extend *x, uint32_t now32);

#endif
