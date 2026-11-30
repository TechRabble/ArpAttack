/* SPDX-License-Identifier: GPL-3.0-only */
#include "aa_timebase.h"

uint32_t aa_clamp_mbpm(uint32_t mbpm)
{
    return mbpm < AA_MBPM_MIN ? AA_MBPM_MIN : mbpm > AA_MBPM_MAX ? AA_MBPM_MAX : mbpm;
}

void aa_timebase_init(struct aa_timebase *tb, int64_t hw_hz, uint32_t mbpm,
                      int64_t mt0, int64_t hw0)
{
    tb->num = hw_hz * 60000 / AA_PPQN;   /* 1.5e9 at 24 MHz */
    tb->mbpm = aa_clamp_mbpm(mbpm);
    tb->mt0 = mt0;
    tb->hw0 = hw0;
}

/* floor(a*n/d) and round(a*n/d) for a >= 0 without 64-bit overflow, given
 * n < 2^34 and d <= 300000: split a = q*d + r. */
static int64_t muldiv_round(int64_t a, int64_t n, int64_t d)
{
    int64_t q = a / d, r = a % d;
    return q * n + (r * n + d / 2) / d;
}
static int64_t muldiv_floor(int64_t a, int64_t n, int64_t d)
{
    int64_t q = a / d, r = a % d;
    return q * n + (r * n) / d;
}

static int64_t muldiv_ceil(int64_t a, int64_t n, int64_t d)
{
    int64_t q = a / d, r = a % d;
    return q * n + (r * n + d - 1) / d;
}

int64_t aa_timebase_hw(const struct aa_timebase *tb, int64_t mt)
{
    int64_t d = mt - tb->mt0;
    if (d >= 0) return tb->hw0 + muldiv_round(d, tb->num, (int64_t)tb->mbpm);
    return tb->hw0 - muldiv_round(-d, tb->num, (int64_t)tb->mbpm);
}

int64_t aa_timebase_mt(const struct aa_timebase *tb, int64_t hw)
{
    /* mt = mt0 + floor((hw-hw0) * mbpm / num); num ~1.5e9 so split on num. */
    int64_t d = hw - tb->hw0;
    if (d >= 0) return tb->mt0 + muldiv_floor(d, (int64_t)tb->mbpm, tb->num);
    return tb->mt0 - muldiv_ceil(-d, (int64_t)tb->mbpm, tb->num); /* floor */
}

void aa_timebase_set_tempo(struct aa_timebase *tb, uint32_t mbpm, int64_t mt_at)
{
    int64_t hw_at = aa_timebase_hw(tb, mt_at);
    tb->mt0 = mt_at;
    tb->hw0 = hw_at;
    tb->mbpm = aa_clamp_mbpm(mbpm);
}

int64_t aa_timebase_set_tempo_at_horizon(struct aa_timebase *tb, uint32_t mbpm, int64_t hw_horizon)
{
    /* Everything before hw_horizon may already be queued; generators only
     * queue events whose time is < horizon, i.e. musical positions up to
     * mt(horizon). Change from the next tick so none of those move. */
    int64_t mt_at = aa_timebase_mt(tb, hw_horizon) + 1;
    aa_timebase_set_tempo(tb, mbpm, mt_at);
    return mt_at;
}

int64_t aa_hw_extend(struct aa_hw_extend *x, uint32_t now32)
{
    if (now32 < x->last) x->high += (int64_t)1 << 32;
    x->last = now32;
    return x->high + now32;
}
