/* SPDX-License-Identifier: GPL-3.0-only
 * Arp Attack - external MIDI clock follower.
 * Incoming F8 pulses (24 PPQN) are timestamped in hardware ticks on arrival.
 * An alpha-beta (2nd-order PLL) filter estimates pulse phase and period so
 * the engine can run its 960 PPQN grid between pulses with low jitter.
 * Pure integer math; no allocation; one writer context.
 */
#ifndef AA_CLOCKIN_H
#define AA_CLOCKIN_H
#include <stdint.h>

enum aa_clockin_state { AA_CLK_WAIT, AA_CLK_ACQUIRE, AA_CLK_LOCKED, AA_CLK_LOST };

struct aa_clockin {
    int64_t  hw_hz;
    int64_t  period_q8;      /* estimated pulse period, hw ticks * 256 */
    int64_t  t_est_q8;       /* estimated time of the latest pulse, * 256 */
    int64_t  last_raw;       /* raw timestamp of the latest pulse */
    int64_t  pulses;         /* index of the latest pulse since Start/SPP */
    int64_t  min_period, max_period; /* plausible pulse periods (hw ticks) */
    int64_t  jitter_q8;      /* EWMA of |phase error|, hw ticks * 256 */
    uint32_t outliers_total, reacquires, losses;
    uint8_t  state, acquire_n, outliers, fast;
};

void    aa_clockin_init(struct aa_clockin *c, int64_t hw_hz);
/* MIDI Start: the next pulse is position 0. Keeps the tempo estimate. */
void    aa_clockin_start(struct aa_clockin *c);
/* Song Position Pointer (in 16th notes): the next pulse is spp*6. */
void    aa_clockin_spp(struct aa_clockin *c, uint32_t spp);
void    aa_clockin_pulse(struct aa_clockin *c, int64_t hw);
/* Loss detection; call regularly. Returns the current state. */
unsigned aa_clockin_poll(struct aa_clockin *c, int64_t hw_now);
/* Estimated musical position (960 PPQN) at hw_now, never past the next pulse. */
int64_t aa_clockin_mt(const struct aa_clockin *c, int64_t hw_now);
/* Estimated tempo in milli-BPM (0 when unknown). */
uint32_t aa_clockin_mbpm(const struct aa_clockin *c);
/* Loss timeout in hw ticks: max(3 periods, 150 ms). */
int64_t aa_clockin_timeout(const struct aa_clockin *c);

#endif
