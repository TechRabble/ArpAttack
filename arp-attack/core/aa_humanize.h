/* SPDX-License-Identifier: GPL-3.0-only
 * Arp Attack - humanization: controlled musical imperfection (brief section 4,
 * Phase 2 section 5.6).
 *
 * A separate layer above the master clock: it only moves note events, never
 * the clock or the tempo map. It is independent of swing (predictable
 * displacement), probability (whether a step plays) and mutation (whether
 * content changes). Every value is a pure function of (settings, seed, step):
 *   FIXED    - keyed by the step's position in a cycle of `cycle` steps, so the
 *              same variation repeats identically every cycle;
 *   EVOLVING - keyed by the absolute step, so each pass is slightly different
 *              but still identical after Continue/SPP to the same position.
 * Locked steps (lock_mask over the cycle position) are never humanized.
 */
#ifndef AA_HUMANIZE_H
#define AA_HUMANIZE_H
#include <stdint.h>

enum aa_human_mode { AA_HUMAN_FIXED, AA_HUMAN_EVOLVING };
enum aa_human_profile { AA_PROFILE_STRAIGHT, AA_PROFILE_LOOSE, AA_PROFILE_JAZZ, AA_PROFILE_ORGANIC,
                        AA_PROFILE_MECHANICAL, AA_PROFILE_CUSTOM, AA_PROFILE_COUNT };

#define AA_HUMAN_MAX_EARLY_MS10 250   /* 25 ms: the lookahead (Phase 2 section 3.3) */

struct aa_humanize {
    uint16_t time_ms10;      /* timing deviation, +/- in 0.1 ms (0..500) */
    int16_t  bias_ms10;      /* early (<0) / late (>0) placement, 0.1 ms (+/-250) */
    uint8_t  velocity;       /* velocity deviation, +/- (0..64) */
    uint8_t  gate_pct;       /* gate deviation, +/- % of the gate (0..50) */
    uint8_t  chance;         /* % of steps humanized (0..100) */
    uint8_t  mode;           /* enum aa_human_mode */
    uint8_t  cycle;          /* FIXED cycle length in steps (1..64; 0 = 16) */
    int8_t   accent_downbeat, accent_beat, accent_offbeat;   /* velocity by bar position */
    uint8_t  phrase_steps;   /* extra downbeat accent on every phrase start (0 = off) */
    uint8_t  profile;        /* last profile applied (CUSTOM once edited) */
    uint32_t lock_mask;      /* cycle positions 0..31 never humanized */
    uint32_t seed;
};

struct aa_human_step { int64_t dt; int16_t dvel, dgate_pct; };   /* dt in engine ticks */

/* Set a starting profile; returns the swing (%) the profile suggests. */
int  aa_humanize_profile(struct aa_humanize *h, unsigned profile, uint32_t seed);
/* Deviation for track step n at grid position grid_mt, step length step_len
 * (engine ticks), tempo mbpm. Early displacement is limited to
 * min(25 ms, 45% of a step); late to 45% of a step. h may be NULL. */
void aa_humanize_step(const struct aa_humanize *h, int64_t n, int64_t grid_mt, int64_t step_len,
                      uint32_t mbpm, struct aa_human_step *out);

#endif
