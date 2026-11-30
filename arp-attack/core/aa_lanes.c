/* SPDX-License-Identifier: GPL-3.0-only */
#include "aa_lanes.h"
#include "aa_arp.h"     /* aa_hash32 */
#include <string.h>

void aa_lane_clear(struct aa_lane *lane)
{
    memset(lane, 0, sizeof *lane);
    lane->divisor = 1;
}

void aa_lanes_init(struct aa_lanes *l)
{
    for (unsigned i = 0; i < AA_LANES; ++i) aa_lane_clear(&l->lane[i]);
    l->track_length = 16;
    l->mod_cc = AA_CC_OFF;
    l->enabled = 0;
    memset(&l->mut, 0, sizeof l->mut);
}

unsigned aa_lane_index(const struct aa_lanes *l, unsigned lane, int64_t n, uint32_t seed)
{
    const struct aa_lane *ln = &l->lane[lane];
    unsigned len = ln->length ? ln->length : (l->track_length ? l->track_length : 16);
    unsigned div = ln->divisor ? ln->divisor : 1;
    uint64_t c, k;
    if (len > AA_LANE_STEPS) len = AA_LANE_STEPS;
    if (n < 0) n = 0;
    c = (uint64_t)n / div;
    switch (ln->direction) {
    case AA_DIR_REV:
        k = len - 1 - c % len;
        break;
    case AA_DIR_PINGPONG:
        if (len == 1) { k = 0; break; }
        k = c % (2 * len - 2);
        if (k >= len) k = 2 * len - 2 - k;
        break;
    case AA_DIR_RANDOM:
        k = aa_hash32(seed ^ 0x9e3779b9u * (lane + 1) ^ aa_hash32((uint32_t)c ^ (uint32_t)(c >> 32))) % len;
        break;
    default:
        k = c % len;
    }
    return (unsigned)((k + ln->rotation) % len);
}

static int is_special(unsigned lane, int v)
{
    return (lane == AA_LANE_VELOCITY && (v == AA_VEL_ACCENT || v == AA_VEL_MUTE)) ||
           (lane == AA_LANE_GATE && (v == AA_GATE_TIE || v == AA_GATE_SLIDE));
}

static int clamp_lane(unsigned lane, int v)
{
    static const int8_t lo[AA_LANES] = {-32, -100, -90, -4, 0, 0, -48, 0};
    static const int8_t hi[AA_LANES] = { 32,  100, 100,  4, 100, 7, 48, 127};
    return v < lo[lane] ? lo[lane] : v > hi[lane] ? hi[lane] : v;
}

uint32_t aa_lanes_generation(const struct aa_lanes *l, int64_t n)
{
    if (l->mut.frozen) return l->mut.freeze_gen;
    unsigned len = l->track_length ? l->track_length : 16, every = l->mut.every ? l->mut.every : 1;
    return n < 0 ? 0 : (uint32_t)((uint64_t)n / ((uint64_t)len * every));
}

int8_t aa_lane_value(const struct aa_lanes *l, unsigned lane, int64_t n, uint32_t seed)
{
    if (!l || !(l->enabled & (1u << lane))) return 0;
    return aa_lane_mutated(l, lane, aa_lane_index(l, lane, n, seed), aa_lanes_generation(l, n));
}

int8_t aa_lane_mutated(const struct aa_lanes *l, unsigned lane, unsigned idx, uint32_t g)
{
    int v = l->lane[lane].value[idx];
    if (!(l->mut.mask & (1u << lane)) || !l->mut.depth || is_special(lane, v) ||
        (l->lane[lane].lock_mask[idx >> 3] & (1u << (idx & 7)))) return (int8_t)v;
    if (!g) return (int8_t)v;                                   /* generation 0: the original */
    uint32_t h = aa_hash32(l->mut.seed ^ aa_hash32(g * 0x9e3779b9u ^ (lane << 8) ^ idx));
    if (h % 100 >= l->mut.depth) return (int8_t)v;
    /* Type-appropriate change: small steps keep the motif recognisable. */
    static const uint8_t step_lo[AA_LANES] = {1, 10, 10, 1, 10, 1, 4, 8};
    static const uint8_t step_hi[AA_LANES] = {2, 30, 40, 1, 40, 2, 16, 32};
    uint32_t r = aa_hash32(h);
    int mag = step_lo[lane] + (int)(r % (unsigned)(step_hi[lane] - step_lo[lane] + 1));
    v += (r & 0x10000u) ? mag : -mag;
    return (int8_t)clamp_lane(lane, v);
}

void aa_lane_generate(struct aa_lane *ln, unsigned type, unsigned length, uint32_t seed, unsigned stray)
{
    if (length < 1) length = 1;
    if (length > AA_LANE_STEPS) length = AA_LANE_STEPS;
    if (stray > 100) stray = 100;
    ln->length = (uint8_t)length;
    int walk = 0;
    for (unsigned i = 0; i < length; ++i) {
        if (ln->lock_mask[i >> 3] & (1u << (i & 7))) continue;
        uint32_t h = aa_hash32(seed ^ aa_hash32(i * 0x85ebca6bu ^ type));
        int v = 0;
        if (stray && h % 100 < 20 + stray * 6 / 10) {          /* how many steps differ from flat */
            int sign = (h & 0x100) ? 1 : -1, r = (int)((h >> 9) % 1000);
            switch (type) {
            case AA_LANE_PITCH:                                 /* random walk in degrees */
                walk += sign * (1 + r % 2);
                if (walk > (int)(1 + stray / 12)) walk -= 2;
                if (walk < -(int)(1 + stray / 12)) walk += 2;
                v = walk; break;
            case AA_LANE_VELOCITY: v = (i % 4 == 0 && r % 3 == 0) ? AA_VEL_ACCENT : sign * (int)(5 + r % (1 + stray / 3)); break;
            case AA_LANE_GATE:     v = (r % 9 == 0 && i) ? AA_GATE_TIE : sign * (int)(5 + r % (1 + stray / 2)); break;
            case AA_LANE_OCTAVE:   v = (r % 4 == 0) ? sign : 0; break;
            case AA_LANE_PROB:     v = (int)(r % (1 + stray * 6 / 10)); break;
            case AA_LANE_RATCHET:  v = (r % 6 == 0) ? 1 + (int)(r % (1 + stray / 50)) : 0; break;
            case AA_LANE_DELAY:    v = sign * (int)(r % (1 + stray / 5)); break;
            default:               v = (int)(64 + sign * (int)(r % (1 + stray * 6 / 10))); break;   /* MOD */
            }
        } else if (type == AA_LANE_MOD) v = 64;
        if (!is_special(type, v)) v = clamp_lane(type, v);
        ln->value[i] = (int8_t)v;
    }
}

void aa_lanes_morph(const struct aa_lanes *a, const struct aa_lanes *b, unsigned t, uint32_t seed,
                    struct aa_lanes *out)
{
    if (t > 255) t = 255;
    *out = t < 128 ? *a : *b;                                   /* structure from the nearer side */
    out->enabled = a->enabled | b->enabled;
    for (unsigned l = 0; l < AA_LANES; ++l) {
        const struct aa_lane *la = &a->lane[l], *lb = &b->lane[l];
        struct aa_lane *lo = &out->lane[l];
        int ea = (a->enabled >> l) & 1, eb = (b->enabled >> l) & 1;
        for (unsigned i = 0; i < AA_LANE_STEPS; ++i) {
            int va = ea ? la->value[i] : 0, vb = eb ? lb->value[i] : 0, v;
            /* A per-step threshold fixes the order in which steps switch over. */
            unsigned threshold = 1 + aa_hash32(seed ^ aa_hash32((l << 8) ^ i)) % 254;
            if (is_special(l, va) || is_special(l, vb)) v = t >= threshold ? vb : va;
            else v = va + (vb - va) * (int)t / 255;
            lo->value[i] = (int8_t)v;
        }
    }
}

unsigned aa_lanes_ties_after(const struct aa_lanes *l, int64_t n, uint32_t seed)
{
    unsigned ties = 0;
    while (ties < AA_LANE_STEPS && aa_lane_value(l, AA_LANE_GATE, n + 1 + ties, seed) == AA_GATE_TIE) ++ties;
    return ties;
}

void aa_lanes_step(const struct aa_lanes *l, int64_t n, uint32_t seed, struct aa_step_mod *m)
{
    int v;
    memset(m, 0, sizeof *m);
    m->cc = -1;
    if (!l || !l->enabled) return;
    m->pitch = aa_lane_value(l, AA_LANE_PITCH, n, seed);
    v = aa_lane_value(l, AA_LANE_OCTAVE, n, seed);
    m->octave = (int8_t)(v > 4 ? 4 : v < -4 ? -4 : v);
    v = aa_lane_value(l, AA_LANE_VELOCITY, n, seed);
    if (v == AA_VEL_ACCENT) m->accent = 1; else if (v == AA_VEL_MUTE) m->mute = 1; else m->velocity_delta = (int16_t)v;
    v = aa_lane_value(l, AA_LANE_GATE, n, seed);
    if (v == AA_GATE_TIE) m->tie = 1; else if (v == AA_GATE_SLIDE) m->slide = 1; else m->gate_delta = (int16_t)v;
    v = aa_lane_value(l, AA_LANE_PROB, n, seed);
    if (v > 0) {
        /* Seeded per step: same step, same seed -> same decision. */
        unsigned roll = aa_hash32(seed ^ 0x51ed270bu ^ aa_hash32((uint32_t)n ^ (uint32_t)((uint64_t)n >> 32))) % 100;
        m->skip = roll < (unsigned)(v > 100 ? 100 : v);
    }
    v = aa_lane_value(l, AA_LANE_RATCHET, n, seed);
    m->ratchets = (uint8_t)(v < 0 ? 0 : v > 7 ? 7 : v);
    v = aa_lane_value(l, AA_LANE_DELAY, n, seed);
    m->delay = (int8_t)(v > 48 ? 48 : v < -48 ? -48 : v);
    if (l->mod_cc != AA_CC_OFF && (l->enabled & (1u << AA_LANE_MOD))) {
        v = aa_lane_value(l, AA_LANE_MOD, n, seed);
        m->cc = (int16_t)(v < 0 ? 0 : v);
    }
}
