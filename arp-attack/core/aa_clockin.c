/* SPDX-License-Identifier: GPL-3.0-only */
#include "aa_clockin.h"
#include "aa_timebase.h"
#include <string.h>

/* Acquire over 12 intervals (half a beat) so jitter averages out before lock;
 * an error beyond half a period is an outlier, 3 in a row force reacquire. */
/* Adaptive alpha-beta gains: fast (1/8, 1/64) for FAST_PULSES after lock or
 * after an error well above the measured jitter (tempo change), then slow
 * (1/16, 1/256) for low phase noise once settled. */
enum { ACQUIRE_INTERVALS = 12, OUTLIER_LIMIT = 3, FAST_PULSES = 48,
       ALPHA_FAST = 3, BETA_FAST = 6, ALPHA_SLOW = 4, BETA_SLOW = 8 };

static int64_t abs64(int64_t v) { return v < 0 ? -v : v; }

void aa_clockin_init(struct aa_clockin *c, int64_t hw_hz)
{
    memset(c, 0, sizeof *c);
    c->hw_hz = hw_hz;
    /* Pulse period at 300 BPM and 20 BPM, with 50% margin for jitter. */
    c->min_period = hw_hz * 60 / (24 * 300) / 2;
    c->max_period = hw_hz * 60 / (24 * 20) * 3 / 2;
    c->pulses = -1;
    c->state = AA_CLK_WAIT;
}

void aa_clockin_start(struct aa_clockin *c) { c->pulses = -1; }
void aa_clockin_spp(struct aa_clockin *c, uint32_t spp) { c->pulses = (int64_t)spp * 6 - 1; }

static void acquire_restart(struct aa_clockin *c, int64_t hw)
{
    c->state = AA_CLK_ACQUIRE;
    c->acquire_n = 0;
    c->outliers = 0;
    c->last_raw = hw;
    c->t_est_q8 = hw * 256;
}

void aa_clockin_pulse(struct aa_clockin *c, int64_t hw)
{
    ++c->pulses;
    if (c->state == AA_CLK_WAIT || c->state == AA_CLK_LOST) {
        acquire_restart(c, hw);
        return;
    }
    int64_t interval = hw - c->last_raw;
    c->last_raw = hw;
    if (c->state == AA_CLK_ACQUIRE) {
        if (interval < c->min_period || interval > c->max_period) { acquire_restart(c, hw); return; }
        /* Average of the acquired intervals = span / count: unbiased. */
        if (c->acquire_n == 0) c->period_q8 = interval * 256;
        else c->period_q8 += (interval * 256 - c->period_q8) / (c->acquire_n + 1);
        c->t_est_q8 = hw * 256;
        if (++c->acquire_n >= ACQUIRE_INTERVALS) {
            c->state = AA_CLK_LOCKED;
            c->outliers = 0;
            c->fast = FAST_PULSES;
            c->jitter_q8 = 0;
        }
        return;
    }
    /* LOCKED: alpha-beta update. */
    int64_t predicted = c->t_est_q8 + c->period_q8;
    int64_t err = hw * 256 - predicted;
    if (abs64(err) > c->period_q8 / 2) {
        ++c->outliers_total;
        if (++c->outliers >= OUTLIER_LIMIT) {        /* tempo jump or dropout */
            ++c->reacquires;
            acquire_restart(c, hw);
            return;
        }
        c->t_est_q8 = predicted + err / 2;            /* follow cautiously */
        return;
    }
    c->outliers = 0;
    /* A settled loop seeing an error > 3x its mean jitter (and > 1/16 period)
     * is tracking a real tempo change: switch back to fast gains. */
    if (!c->fast && c->jitter_q8 && abs64(err) > 3 * c->jitter_q8 && abs64(err) > c->period_q8 / 16)
        c->fast = FAST_PULSES;
    unsigned a = c->fast ? ALPHA_FAST : ALPHA_SLOW, b = c->fast ? BETA_FAST : BETA_SLOW;
    if (c->fast) --c->fast;
    c->t_est_q8 = predicted + err / ((int64_t)1 << a);
    c->period_q8 += err / ((int64_t)1 << b);
    if (c->period_q8 < c->min_period * 256) c->period_q8 = c->min_period * 256;
    if (c->period_q8 > c->max_period * 256) c->period_q8 = c->max_period * 256;
    c->jitter_q8 += (abs64(err) - c->jitter_q8) / 16;
}

int64_t aa_clockin_timeout(const struct aa_clockin *c)
{
    int64_t floor_ticks = c->hw_hz * 150 / 1000;
    int64_t three = c->period_q8 ? 3 * c->period_q8 / 256 : 0;
    return three > floor_ticks ? three : floor_ticks;
}

unsigned aa_clockin_poll(struct aa_clockin *c, int64_t hw_now)
{
    if ((c->state == AA_CLK_LOCKED || c->state == AA_CLK_ACQUIRE) &&
        hw_now - c->last_raw > aa_clockin_timeout(c)) {
        c->state = AA_CLK_LOST;
        ++c->losses;
    }
    return c->state;
}

int64_t aa_clockin_mt(const struct aa_clockin *c, int64_t hw_now)
{
    if (c->pulses < 0) return 0;
    int64_t base = c->pulses * AA_CLOCK_DIV;
    if (c->state != AA_CLK_LOCKED || c->period_q8 <= 0) return base;
    int64_t since_q8 = hw_now * 256 - c->t_est_q8;
    if (since_q8 <= 0) return base;
    int64_t frac = since_q8 * AA_CLOCK_DIV / c->period_q8;
    if (frac > AA_CLOCK_DIV - 1) frac = AA_CLOCK_DIV - 1;  /* wait for the next pulse */
    return base + frac;
}

uint32_t aa_clockin_mbpm(const struct aa_clockin *c)
{
    if (c->state != AA_CLK_LOCKED && c->state != AA_CLK_LOST) return 0;
    if (c->period_q8 <= 0) return 0;
    /* bpm = 60*hz/(24*period) -> mbpm = 2500*hz*256/period_q8, rounded */
    return (uint32_t)((2500 * c->hw_hz * 256 + c->period_q8 / 2) / c->period_q8);
}
