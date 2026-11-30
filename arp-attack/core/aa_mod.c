/* SPDX-License-Identifier: GPL-3.0-only */
#include "aa_mod.h"
#include "aa_arp.h"      /* aa_hash32 */
#include "aa_timebase.h" /* AA_PPQN */
#include <string.h>

void aa_mod_init(struct aa_modmatrix *m)
{
    memset(m, 0, sizeof *m);
    for (unsigned i = 0; i < AA_LFOS; ++i) m->lfo[i].period = (uint32_t)(4 * AA_PPQN) << i;    /* 1, 2, 4, 8 bars */
    for (unsigned i = 0; i < AA_RANDOMS; ++i) { m->rnd[i].period = AA_PPQN; m->rnd[i].seed = 0xabcd0000u + i; }
    m->env.attack = AA_PPQN; m->env.decay = 3 * AA_PPQN;
    m->phrase = 16 * AA_PPQN;
    for (unsigned i = 0; i < AA_CC_SOURCES; ++i) { m->cc_number[i] = (uint8_t)(16 + i); m->cc_value[i] = 64; }
    for (unsigned i = 0; i < AA_MOD_SLOTS; ++i) m->slot[i].track = AA_ALL_TRACKS;
}

/* Phase 0..65535 within the period. */
static uint32_t phase16(int64_t mt, uint32_t period, uint32_t offset)
{
    if (!period) period = 4 * AA_PPQN;
    int64_t p = (mt + offset) % period;
    if (p < 0) p += period;
    return (uint32_t)((p << 16) / period);
}

/* sin(2*pi*x/65536) in Q15 by the Bhaskara-style parabola with a correction
 * term (error < 0.1 %); integer only. */
static int32_t sine_q15(uint32_t x)
{
    int32_t t = (int32_t)(x & 0xffff);                       /* 0..65535 */
    int32_t half = t < 32768 ? t : t - 32768;                /* 0..32767 */
    /* y = 4 h (1 - h), h in [0,1) -> Q15 */
    int64_t h = half;                                         /* Q15 of [0,1) */
    int64_t y = (4 * h * (32768 - h)) >> 15;                  /* 0..32768 */
    y = (y * (775 * 32768 / 1000) >> 15) + ((y * y >> 15) * (225 * 32768 / 1000) >> 15);   /* 0.775 y + 0.225 y^2 */
    if (y > AA_Q15) y = AA_Q15;
    return t < 32768 ? (int32_t)y : -(int32_t)y;
}

int32_t aa_lfo_value(const struct aa_lfo *l, int64_t mt)
{
    uint32_t x = phase16(mt, l->period, l->phase);
    int32_t v;
    switch (l->shape) {
    case AA_SHAPE_TRIANGLE:     /* 0 -> 0, 1/4 -> +1, 3/4 -> -1, 1 -> 0 */
        if (x < 16384) v = (int32_t)(x * 2);
        else if (x < 49152) v = 32768 - (int32_t)((x - 16384) * 2);
        else v = (int32_t)((x - 49152) * 2) - 32768;
        break;
    case AA_SHAPE_SAW_UP:   v = (int32_t)x - 32768; break;
    case AA_SHAPE_SAW_DOWN: v = 32767 - (int32_t)x; break;
    case AA_SHAPE_SQUARE:   v = x < 32768 ? AA_Q15 : -AA_Q15; break;
    default:                v = sine_q15(x); break;
    }
    if (v > AA_Q15) v = AA_Q15;
    if (v < -AA_Q15) v = -AA_Q15;
    return l->unipolar ? (v + AA_Q15) / 2 : v;
}

static int32_t random_at(const struct aa_random *r, int64_t k)
{
    return (int32_t)(aa_hash32(r->seed ^ aa_hash32((uint32_t)k ^ (uint32_t)((uint64_t)k >> 32))) % 65535u) - AA_Q15;
}

int32_t aa_random_value(const struct aa_random *r, int64_t mt)
{
    int64_t period = r->period ? r->period : AA_PPQN;
    int64_t k = mt >= 0 ? mt / period : -((period - 1 - mt) / period);
    int32_t a = random_at(r, k);
    if (!r->smooth) return a;                                    /* sample & hold */
    int32_t b = random_at(r, k + 1);
    int64_t frac = mt - k * period;                              /* glide to the next value */
    return a + (int32_t)((int64_t)(b - a) * frac / period);
}

int32_t aa_mod_source_value(const struct aa_modmatrix *m, unsigned s, int64_t mt, int lane_value)
{
    int64_t phrase = m->phrase ? m->phrase : 16 * AA_PPQN;
    int64_t in_phrase = mt % phrase;
    if (in_phrase < 0) in_phrase += phrase;
    if (s >= AA_MS_LFO1 && s <= AA_MS_LFO4) return aa_lfo_value(&m->lfo[s - AA_MS_LFO1], mt);
    if (s >= AA_MS_RANDOM1 && s <= AA_MS_RANDOM2) return aa_random_value(&m->rnd[s - AA_MS_RANDOM1], mt);
    if (s >= AA_MS_MACRO1 && s <= AA_MS_MACRO4) return m->macro[s - AA_MS_MACRO1] * AA_Q15 / 127;
    if (s >= AA_MS_CC1 && s <= AA_MS_CC4) return m->cc_value[s - AA_MS_CC1] * AA_Q15 / 127;
    switch (s) {
    case AA_MS_PHRASE: return (int32_t)(in_phrase * AA_Q15 / phrase);
    case AA_MS_ENVELOPE: {
        int64_t a = m->env.attack, d = m->env.decay;
        if (in_phrase < a) return (int32_t)(in_phrase * AA_Q15 / (a ? a : 1));
        if (in_phrase < a + d) return (int32_t)(AA_Q15 - (in_phrase - a) * AA_Q15 / (d ? d : 1));
        return 0;
    }
    case AA_MS_LANE: return lane_value < 0 ? 0 : (lane_value > 127 ? 127 : lane_value) * AA_Q15 / 127;
    default: return 0;
    }
}

void aa_mod_cc_in(struct aa_modmatrix *m, uint8_t cc, uint8_t value)
{
    for (unsigned i = 0; i < AA_CC_SOURCES; ++i) if (m->cc_number[i] == cc) m->cc_value[i] = value & 127;
}

void aa_mod_eval(const struct aa_modmatrix *m, unsigned track, int64_t mt, int lane_value, struct aa_mod_out *o)
{
    static const int16_t range[AA_MD_COUNT] = {0, 64, 100, 12, 2, 50, 48, 100, 100, 4, 100, 63, 100};
    int32_t depth[AA_MOD_SLOTS];
    memset(o, 0, sizeof *o);
    o->cc_num[0] = o->cc_num[1] = -1;
    if (!m) return;
    for (unsigned i = 0; i < AA_MOD_SLOTS; ++i) depth[i] = m->slot[i].depth;
    /* Pass 1: slot-depth modulation (one level: these slots don't modulate each other). */
    for (unsigned i = 0; i < AA_MOD_SLOTS; ++i) {
        const struct aa_mod_slot *s = &m->slot[i];
        if (!s->enabled || s->dest != AA_MD_SLOT_DEPTH || s->param >= AA_MOD_SLOTS) continue;
        if (s->track != AA_ALL_TRACKS && s->track != track) continue;
        int32_t v = aa_mod_source_value(m, s->source, mt, lane_value);
        depth[s->param] += (int32_t)((int64_t)v * s->depth * 100 / ((int64_t)AA_Q15 * 100));
        if (depth[s->param] > 100) depth[s->param] = 100;
        if (depth[s->param] < -100) depth[s->param] = -100;
    }
    unsigned ccs = 0;
    for (unsigned i = 0; i < AA_MOD_SLOTS; ++i) {
        const struct aa_mod_slot *s = &m->slot[i];
        if (!s->enabled || !s->source || !s->dest || s->dest >= AA_MD_COUNT || s->dest == AA_MD_SLOT_DEPTH) continue;
        if (s->track != AA_ALL_TRACKS && s->track != track) continue;
        int32_t v = aa_mod_source_value(m, s->source, mt, lane_value);
        /* amount = value * depth% * range, rounded to nearest */
        int64_t num = (int64_t)v * depth[i] * range[s->dest];
        int64_t den = (int64_t)AA_Q15 * 100;
        int32_t amt = (int32_t)((num >= 0 ? num + den / 2 : num - den / 2) / den);
        switch (s->dest) {
        case AA_MD_VELOCITY:  o->velocity += (int16_t)amt; break;
        case AA_MD_GATE:      o->gate += (int16_t)amt; break;
        case AA_MD_TRANSPOSE: o->transpose += (int16_t)amt; break;
        case AA_MD_OCTAVE:    o->octave += (int16_t)amt; break;
        case AA_MD_SWING:     o->swing += (int16_t)amt; break;
        case AA_MD_TIMING:    o->timing += (int16_t)amt; break;
        case AA_MD_DENSITY:   o->density += (int16_t)amt; break;
        case AA_MD_PROB:      if (amt > 0) o->prob += (int16_t)amt; break;
        case AA_MD_RATCHET:   o->ratchet += (int16_t)amt; break;
        case AA_MD_MUTATION:  o->mutation += (int16_t)amt; break;
        case AA_MD_CC_OUT:
            if (ccs < 2) {
                int cv = 64 + amt;
                o->cc_num[ccs] = s->param & 127;
                o->cc_val[ccs] = (int16_t)(cv < 0 ? 0 : cv > 127 ? 127 : cv);
                ++ccs;
            }
            break;
        default: break;
        }
    }
}
