/* SPDX-License-Identifier: GPL-3.0-only */
#include "aa_humanize.h"
#include "aa_arp.h"      /* aa_hash32 */
#include "aa_timebase.h" /* AA_PPQN */
#include <string.h>

int aa_humanize_profile(struct aa_humanize *h, unsigned profile, uint32_t seed)
{
    /* Starting points, not rigid presets: every field stays editable. */
    struct p { uint16_t t; int16_t bias; uint8_t vel, gate, chance, mode, cycle; int8_t ad, ab, ao; int swing; };
    static const struct p table[AA_PROFILE_COUNT - 1] = {
        /* STRAIGHT   */ {  0,   0,  0,  0,   0, AA_HUMAN_FIXED,    16,  0, 0,  0,  0},
        /* LOOSE      */ { 60,   0,  8,  6, 100, AA_HUMAN_EVOLVING, 16,  4, 2,  0,  0},
        /* JAZZ       */ { 80,  20, 14, 10, 100, AA_HUMAN_EVOLVING, 16, 10, 6, -6, 25},
        /* ORGANIC    */ {100,   0, 12, 15, 100, AA_HUMAN_EVOLVING, 16,  6, 3, -2,  0},
        /* MECHANICAL */ { 60,   0, 10,  0, 100, AA_HUMAN_FIXED,     4, 12, 0, -8,  0},
    };
    if (profile >= AA_PROFILE_CUSTOM) { h->profile = AA_PROFILE_CUSTOM; return 0; }
    const struct p *s = &table[profile];
    memset(h, 0, sizeof *h);
    h->time_ms10 = s->t; h->bias_ms10 = s->bias; h->velocity = s->vel; h->gate_pct = s->gate;
    h->chance = s->chance; h->mode = s->mode; h->cycle = s->cycle;
    h->accent_downbeat = s->ad; h->accent_beat = s->ab; h->accent_offbeat = s->ao;
    h->profile = (uint8_t)profile; h->seed = seed;
    return s->swing;
}

/* Triangular in [-1, 1] * scale (sum of two uniforms): small deviations are
 * the most likely, as in played timing. */
static int32_t triangular(uint32_t key, uint32_t salt, int32_t scale)
{
    uint32_t a = aa_hash32(key ^ salt), b = aa_hash32(a ^ 0x632be5abu);
    int32_t u = (int32_t)(a & 0xffff) + (int32_t)(b & 0xffff) - 65535;      /* -65535..65535 */
    return (int32_t)(((int64_t)u * scale) / 65535);
}

void aa_humanize_step(const struct aa_humanize *h, int64_t n, int64_t grid_mt, int64_t step_len,
                      uint32_t mbpm, struct aa_human_step *out)
{
    memset(out, 0, sizeof *out);
    if (!h || n < 0) return;
    unsigned cycle = h->cycle ? h->cycle : 16;
    unsigned pos = (unsigned)((uint64_t)n % cycle);

    /* Accents by bar position (4/4) and phrase start: deterministic, part of
     * "phrase-sensitive" dynamics, applied even to locked steps. */
    int64_t in_bar = grid_mt % (4 * AA_PPQN);
    if (in_bar < 0) in_bar += 4 * AA_PPQN;
    if (in_bar == 0) out->dvel = h->accent_downbeat;
    else if (in_bar % AA_PPQN == 0) out->dvel = h->accent_beat;
    else out->dvel = h->accent_offbeat;
    if (h->phrase_steps && (uint64_t)n % h->phrase_steps == 0 && in_bar != 0) out->dvel += h->accent_downbeat;

    if (pos < 32 && (h->lock_mask & (1u << pos))) return;               /* locked: exact */
    uint32_t key = h->mode == AA_HUMAN_FIXED
        ? aa_hash32(h->seed ^ 0x9e3779b9u * (pos + 1))
        : aa_hash32(h->seed ^ aa_hash32((uint32_t)n ^ (uint32_t)((uint64_t)n >> 32)));
    if (h->chance < 100 && aa_hash32(key ^ 0x2545f491u) % 100 >= h->chance) return;

    /* Timing: bias + triangular deviation, in 0.1 ms, converted at the tempo.
     * engine ticks per 0.1 ms = mbpm * PPQN / (60000 * 1000 * 10). */
    int32_t ms10 = h->bias_ms10 + triangular(key, 0x68e31da4u, h->time_ms10);
    int64_t dt = (int64_t)ms10 * mbpm * AA_PPQN / 600000000LL;
    int64_t max_early = (int64_t)AA_HUMAN_MAX_EARLY_MS10 * mbpm * AA_PPQN / 600000000LL;
    if (max_early > step_len * 45 / 100) max_early = step_len * 45 / 100;
    int64_t max_late = step_len * 45 / 100;
    if (dt < -max_early) dt = -max_early;
    if (dt > max_late) dt = max_late;
    out->dt = dt;
    out->dvel = (int16_t)(out->dvel + triangular(key, 0xb5297a4du, h->velocity));
    out->dgate_pct = (int16_t)triangular(key, 0x1b873593u, h->gate_pct);
}
