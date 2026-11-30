/* SPDX-License-Identifier: GPL-3.0-only */
#include "aa_arp.h"
#include <string.h>

static const int32_t rate_ticks[AA_RATE_COUNT] = {
    3840, 1920, 960, 480, 240, 120, 60,      /* straight */
    640, 320, 160, 80,                        /* triplets */
    1440, 720, 360                            /* dotted   */
};

int32_t aa_rate_ticks(unsigned rate)
{
    return rate < AA_RATE_COUNT ? rate_ticks[rate] : rate_ticks[AA_RATE_1_16];
}

int aa_euclid(unsigned k, unsigned n, unsigned rot, int64_t step)
{
    if (!n) return 1;
    if (k >= n) return 1;
    if (!k) return 0;
    /* Bresenham form of Bjorklund: hit where floor((i*k)/n) steps up; i = 0 is a hit. */
    uint64_t i = ((uint64_t)(step < 0 ? 0 : step) + n - (rot % n)) % n;
    return (i * k) % n < k;
}

uint32_t aa_hash32(uint32_t x)   /* lowbias32 */
{
    x ^= x >> 16; x *= 0x7feb352dU;
    x ^= x >> 15; x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
}

static void sanitize(struct aa_arp_params *p)
{
    if (p->algo >= AA_ARP_ALGO_COUNT) p->algo = AA_ARP_UP;
    if (p->rate >= AA_RATE_COUNT) p->rate = AA_RATE_1_16;
    if (p->octaves < 1) p->octaves = 1;
    if (p->octaves > 4) p->octaves = 4;
    if (p->gate_pct < 1) p->gate_pct = 1;
    if (p->gate_pct > 200) p->gate_pct = 200;
    if (p->swing > 50) p->swing = 50;
    if (p->swing < -50) p->swing = -50;
    if (p->velocity < 1) p->velocity = 1;
    if (p->velocity > 127) p->velocity = 127;
    if (p->follow >= AA_FOLLOW_COUNT) p->follow = AA_FOLLOW_KEYS;
    if (p->strictness > 100) p->strictness = 100;
    if (p->source >= AA_SRC_COUNT) p->source = AA_SRC_SET;
    if (p->turn_size > 8) p->turn_size = 8;
    if (p->turn_size > 1 && p->turn_index >= p->turn_size) p->turn_index = 0;
    if (p->euclid_n > 64) p->euclid_n = 64;
    if (p->euclid_k > p->euclid_n) p->euclid_k = p->euclid_n;
    if (p->density > 100) p->density = 100;
    if (p->ratchet > 7) p->ratchet = 7;
    p->channel &= 15;
}

static void rebuild_sorted(struct aa_arp *a)
{
    memcpy(a->sorted, a->played, a->count);
    for (unsigned i = 1; i < a->count; ++i) {          /* insertion sort, n <= 16 */
        uint8_t v = a->sorted[i]; unsigned j = i;
        while (j && a->sorted[j - 1] > v) { a->sorted[j] = a->sorted[j - 1]; --j; }
        a->sorted[j] = v;
    }
}

void aa_arp_init(struct aa_arp *a, const struct aa_arp_params *p)
{
    memset(a, 0, sizeof *a);
    a->grid_limit = INT64_MAX;
    aa_arp_set_params(a, p);
    aa_arp_reset(a, 0);
}

void aa_arp_set_params(struct aa_arp *a, const struct aa_arp_params *p)
{
    int32_t old_len = a->step_len;
    uint8_t was_latched = a->p.latch, old_follow = a->p.follow;
    a->p = *p;
    sanitize(&a->p);
    if (a->p.follow == AA_FOLLOW_HOLD && old_follow != AA_FOLLOW_HOLD)
        aa_arp_hold_capture(a, a->next_mt > 0 ? a->next_mt - 1 : 0);   /* freeze the chord sounding now */
    if (was_latched && !a->p.latch && !a->held_count) {   /* unlatch with no keys: stop */
        a->count = 0; a->latched_waiting = 0;
    }
    a->step_len = aa_rate_ticks(a->p.rate);
    if (old_len && old_len != a->step_len) {
        /* Rate change: continue from the first boundary of the new rate at or
         * after the next ungenerated position. */
        int64_t r = a->next_mt % a->step_len;
        if (r < 0) r += a->step_len;
        if (r) a->next_mt += a->step_len - r;
    }
}

void aa_arp_hold_capture(struct aa_arp *a, int64_t mt)
{
    if (!a->harmony) return;
    a->hold_v = *aa_harmony_voicing_at(a->harmony, mt);
    a->hold_chord = *aa_harmony_chord_at(a->harmony, mt);
}

void aa_arp_reset(struct aa_arp *a, int64_t mt)
{
    if (!a->step_len) a->step_len = aa_rate_ticks(a->p.rate);
    int64_t r = mt % a->step_len;
    if (r < 0) r += a->step_len;
    a->next_mt = r ? mt + (a->step_len - r) : mt;
}

static int find(const uint8_t *list, unsigned n, uint8_t note)
{
    for (unsigned i = 0; i < n; ++i) if (list[i] == note) return (int)i;
    return -1;
}
static void remove_at(uint8_t *list, uint8_t *n, unsigned i)
{
    memmove(&list[i], &list[i + 1], (size_t)(*n - i - 1));
    --*n;
}

void aa_arp_key(struct aa_arp *a, uint8_t note, uint8_t on)
{
    note &= 127;
    if (on) {
        if (find(a->held, a->held_count, note) < 0 && a->held_count < AA_ARP_MAX_NOTES)
            a->held[a->held_count++] = note;
        if (a->p.latch && a->latched_waiting) { a->count = 0; a->latched_waiting = 0; }
        if (find(a->played, a->count, note) < 0 && a->count < AA_ARP_MAX_NOTES)
            a->played[a->count++] = note;
    } else {
        int i = find(a->held, a->held_count, note);
        if (i >= 0) remove_at(a->held, &a->held_count, (unsigned)i);
        if (a->p.latch) {
            if (!a->held_count) a->latched_waiting = 1;   /* keep playing the set */
        } else {
            i = find(a->played, a->count, note);
            if (i >= 0) remove_at(a->played, &a->count, (unsigned)i);
        }
    }
    rebuild_sorted(a);
}

void aa_arp_clear(struct aa_arp *a)
{
    a->held_count = a->count = 0;
    a->latched_waiting = 0;
}

/* Index into the expanded (notes x octaves) sequence for step n. */
static unsigned sequence_index(const struct aa_arp *a, int64_t n, unsigned m, uint32_t seed)
{
    uint64_t k;
    if (m == 1) return 0;
    switch (a->p.algo) {
    case AA_ARP_DOWN: return m - 1 - (unsigned)((uint64_t)n % m);
    case AA_ARP_UPDOWN_EXCL: k = (uint64_t)n % (2 * m - 2); return (unsigned)(k < m ? k : 2 * m - 2 - k);
    case AA_ARP_UPDOWN_INCL: k = (uint64_t)n % (2 * m);     return (unsigned)(k < m ? k : 2 * m - 1 - k);
    case AA_ARP_DOWNUP_EXCL: k = (uint64_t)n % (2 * m - 2); return m - 1 - (unsigned)(k < m ? k : 2 * m - 2 - k);
    case AA_ARP_DOWNUP_INCL: k = (uint64_t)n % (2 * m);     return m - 1 - (unsigned)(k < m ? k : 2 * m - 1 - k);
    case AA_ARP_RANDOM:
        return aa_hash32(seed ^ aa_hash32((uint32_t)n ^ (uint32_t)((uint64_t)n >> 32))) % m;
    case AA_ARP_LANE: return 0;                         /* pitch comes from the PITCH lane only */
    default: return (unsigned)((uint64_t)n % m);       /* UP, AS_PLAYED */
    }
}

static int floor_div(int j, int d) { return j >= 0 ? j / d : -((d - 1 - j) / d); }

/* Notes of step n from a note set (ascending `sorted`, `played` order). */
static unsigned notes_from(const struct aa_arp *a, const uint8_t *sorted, const uint8_t *played, unsigned count,
                           uint32_t seed, int64_t n, int pitch, int octave, uint8_t *out)
{
    unsigned octaves = a->p.octaves, produced = 0;
    int shift = a->p.transpose + 12 * octave;
    if (!count || n < 0) return 0;
    if (a->p.algo == AA_ARP_CHORD) {
        /* Whole chord each step; octave range climbs by step. A pitch offset
         * moves the chord by chord degrees (inversion-wise). */
        unsigned oct = (unsigned)((uint64_t)n % octaves);
        for (unsigned i = 0; i < count; ++i) {
            int j = (int)i + pitch, wrap = floor_div(j, (int)count);
            int note = sorted[j - wrap * (int)count] + 12 * ((int)oct + wrap) + shift;
            if (note >= 0 && note <= 127) out[produced++] = (uint8_t)note;
        }
        return produced;
    }
    int j = (int)sequence_index(a, n, count * octaves, seed) + pitch;
    int wrap = floor_div(j, (int)count);
    const uint8_t *base = a->p.algo == AA_ARP_AS_PLAYED ? played : sorted;
    int note = base[j - wrap * (int)count] + 12 * wrap + shift;
    if (note < 0 || note > 127) return 0;
    out[0] = (uint8_t)note;
    return 1;
}

unsigned aa_arp_step_notes_mod(const struct aa_arp *a, int64_t n, int pitch, int octave,
                               uint8_t out[AA_ARP_MAX_NOTES * 4])
{
    return notes_from(a, a->sorted, a->played, a->count, a->p.seed, n, pitch, octave, out);
}

unsigned aa_arp_step_notes(const struct aa_arp *a, int64_t n, uint8_t out[AA_ARP_MAX_NOTES * 4])
{
    return aa_arp_step_notes_mod(a, n, 0, 0, out);
}

/* The note set, seed and harmony data a step uses under the follow mode. */
struct step_source {
    const uint8_t *sorted, *played;
    unsigned count;
    uint32_t seed;
    const struct aa_chord *chord;   /* NULL in KEYS mode */
    int64_t mt;                     /* harmony position read */
    struct aa_voicing bass;         /* AA_SRC_BASS: the chord voiced from its root in octave 2 */
};
const uint8_t aa_drum_kit[AA_DRUM_KIT] = {36, 38, 42, 46, 39, 37, 45, 49};

static void step_source(const struct aa_arp *a, int64_t grid_mt, struct step_source *src)
{
    src->sorted = a->sorted; src->played = a->played; src->count = a->count;
    src->seed = a->p.seed; src->chord = 0; src->mt = grid_mt;
    if (a->p.source == AA_SRC_DRUM) {                  /* fixed kit: chords never move drums */
        src->sorted = src->played = aa_drum_kit;
        src->count = AA_DRUM_KIT;
        return;
    }
    if (!a->harmony || (a->p.follow == AA_FOLLOW_KEYS && a->p.source != AA_SRC_BASS)) return;
    if (a->p.follow == AA_FOLLOW_HOLD) {
        src->sorted = src->played = a->hold_v.note;
        src->count = a->hold_v.count;
        src->chord = &a->hold_chord;
    } else {
        const struct aa_voicing *v = aa_harmony_voicing_at(a->harmony, src->mt);
        src->sorted = src->played = v->note;
        src->count = v->count;
        src->chord = aa_harmony_chord_at(a->harmony, src->mt);
    }
    if (a->p.follow == AA_FOLLOW_REGENERATE) src->seed ^= aa_chord_hash(src->chord);
    if (a->p.source == AA_SRC_BASS) {
        /* Bass role: chord tones from the root upward, starting in octave 2
         * (C2 = 36), so degree 0 is always the root. */
        aa_chord_voice(src->chord, 36, 0, &src->bass);
        src->sorted = src->played = src->bass.note;
        src->count = src->bass.count;
    }
}

static int64_t floor_div64(int64_t a, int64_t b) { return a >= 0 ? a / b : -((b - 1 - a) / b); }

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

/* Lanes plus the modulation matrix for step n, evaluated at its grid position. */
static void step_mods(const struct aa_arp *a, int64_t n, int64_t grid_mt, uint32_t seed,
                      struct aa_step_mod *m, struct aa_mod_out *mo)
{
    aa_lanes_step(a->lanes, n, seed, m);
    m->ratchets = (uint8_t)clampi(m->ratchets + a->p.ratchet, 0, 7);   /* track ratchet (fills) */
    if (!a->mods) { memset(mo, 0, sizeof *mo); mo->cc_num[0] = mo->cc_num[1] = -1; return; }
    int lane_val = (a->lanes && (a->lanes->enabled & (1u << AA_LANE_MOD))) ? aa_lane_value(a->lanes, AA_LANE_MOD, n, seed) : -1;
    aa_mod_eval(a->mods, a->track_index, grid_mt, lane_val, mo);
    m->velocity_delta = (int16_t)(m->velocity_delta + mo->velocity);
    m->gate_delta = (int16_t)(m->gate_delta + mo->gate);
    m->octave = (int8_t)clampi(m->octave + mo->octave, -4, 4);
    m->delay = (int8_t)clampi(m->delay + mo->timing, -48, 48);
    m->ratchets = (uint8_t)clampi(m->ratchets + mo->ratchet, 0, 7);
    m->transpose = mo->transpose;
    m->density_delta = mo->density;
    m->swing_delta = mo->swing;
    if (!m->skip && mo->prob > 0 &&
        (int)(aa_hash32(seed ^ 0x4cf5ad43u ^ aa_hash32((uint32_t)n ^ (uint32_t)((uint64_t)n >> 32))) % 100) < mo->prob)
        m->skip = 1;
}

/* The pitches of step n (grid position grid_mt) after the note source, follow
 * mode, lanes, turn-taking and note range. Pure: no state changes. */
static unsigned eval_notes(const struct aa_arp *a, int64_t n, int64_t grid_mt, const struct step_source *src,
                           const struct aa_step_mod *m, uint8_t *notes)
{
    unsigned k = 0;
    if (m->tie || m->mute || m->skip) return 0;
    /* Rhythm generators on top of any pitch algorithm (Phase 2 section 5.4). */
    if (a->p.euclid_n && !aa_euclid(a->p.euclid_k, a->p.euclid_n, a->p.euclid_rot, n)) return 0;
    int density = clampi((a->p.density ? a->p.density : 100) + m->density_delta, 0, 100);
    if (density < 100 &&
        (int)(aa_hash32(src->seed ^ 0x3c6ef372u ^ aa_hash32((uint32_t)n ^ (uint32_t)((uint64_t)n >> 32))) % 100) >= density)
        return 0;
    if (a->p.turn_size > 1 &&
        (unsigned)(floor_div64(grid_mt, 4 * AA_PPQN) % a->p.turn_size) != a->p.turn_index) return 0;
    if (a->p.source == AA_SRC_MIRROR) {
        /* Canon: the source track's pitches from mirror_delay of our steps ago. */
        const struct aa_arp *s = a->mirror;
        if (!s || s == a || s->p.source == AA_SRC_MIRROR) return 0;   /* no chains, no loops */
        int64_t src_mt = grid_mt - (int64_t)a->p.mirror_delay * a->step_len;
        if (src_mt < 0) return 0;
        k = aa_arp_notes_at(s, src_mt / s->step_len, notes);
        for (unsigned i = 0; i < k; ++i) {
            int note = notes[i] + a->p.transpose + m->transpose + 12 * m->octave;
            notes[i] = (uint8_t)(note < 0 ? 0 : note > 127 ? 127 : note);
        }
    } else {
        int passing = a->p.follow == AA_FOLLOW_PASSING && src->chord && (n & 1) && m->pitch &&
            (aa_hash32(src->seed ^ 0x7a5c1d3bu ^ aa_hash32((uint32_t)n)) % 100) >= a->p.strictness;
        if (passing) {
            /* Weak step: walk the PITCH-lane distance along the scale from the
             * chord tone, giving a passing note. */
            k = notes_from(a, src->sorted, src->played, src->count, src->seed, n, 0, m->octave, notes);
            uint16_t scale = aa_harmony_scale_at(a->harmony, src->mt);
            for (unsigned i = 0; i < k; ++i) {
                int note = aa_scale_step(notes[i], m->pitch, scale);
                notes[i] = (uint8_t)(note < 0 ? 0 : note > 127 ? 127 : note);
            }
        } else {
            k = notes_from(a, src->sorted, src->played, src->count, src->seed, n, m->pitch, m->octave, notes);
        }
        if (m->transpose)                               /* modulated transpose, in semitones */
            for (unsigned i = 0; i < k; ++i) notes[i] = (uint8_t)clampi(notes[i] + m->transpose, 0, 127);
        if (a->p.follow == AA_FOLLOW_CHORD_TONES && src->chord)
            for (unsigned i = 0; i < k; ++i) notes[i] = (uint8_t)aa_snap_to_mask(notes[i], src->chord->mask);
    }
    /* Note range: fold by octaves into [note_lo, note_hi]. */
    if (a->p.note_hi > a->p.note_lo) {
        for (unsigned i = 0; i < k; ++i) {
            int note = notes[i];
            while (note > a->p.note_hi && note - 12 >= a->p.note_lo) note -= 12;
            while (note < a->p.note_lo && note + 12 <= a->p.note_hi) note += 12;
            notes[i] = (uint8_t)note;
        }
    }
    return k;
}

unsigned aa_arp_notes_at(const struct aa_arp *a, int64_t n, uint8_t out[AA_ARP_MAX_NOTES * 4])
{
    struct step_source src;
    struct aa_step_mod m;
    struct aa_mod_out mo;
    if (n < 0 || a->mute) return 0;
    int64_t grid_mt = n * a->step_len;
    step_source(a, grid_mt, &src);
    step_mods(a, n, grid_mt, src.seed, &m, &mo);
    return eval_notes(a, n, grid_mt, &src, &m, out);
}

unsigned aa_arp_generate(struct aa_arp *a, const struct aa_timebase *tb, int64_t hw_horizon,
                         struct aa_sched *s)
{
    unsigned steps = 0;
    const int64_t len = a->step_len, half = len / 2;
    for (;;) {
        if (a->next_mt >= a->grid_limit) break;         /* a quantized change applies from here */
        int64_t n = a->next_mt / len;
        struct step_source src;
        struct aa_step_mod m;
        struct aa_mod_out mo;
        step_source(a, a->next_mt, &src);
        step_mods(a, n, a->next_mt, src.seed, &m, &mo);
        /* Timing: swing (odd steps) + DELAY lane + humanize, together limited
         * to half a step either way so steps never swap order. Humanize moves
         * only this step's notes; the clock and tempo map are untouched. */
        struct aa_human_step hs;
        aa_humanize_step(a->human, n, a->next_mt, len, tb->mbpm, &hs);
        int64_t offset = (n & 1) ? len * clampi(a->p.swing + m.swing_delta, -50, 50) / 100 : 0;
        offset += len * m.delay / 96 + hs.dt;
        if (offset > half) offset = half;
        if (offset < -half) offset = -half;
        int64_t on_mt = a->next_mt + offset;
        int64_t on_hw = aa_timebase_hw(tb, on_mt);
        int64_t grid_hw = aa_timebase_hw(tb, a->next_mt);
        /* Generate a step when its earliest event enters the window: CCs go at
         * the grid time, which is before a late-shifted note. */
        if ((on_hw < grid_hw ? on_hw : grid_hw) >= hw_horizon) break;

        uint8_t notes[AA_ARP_MAX_NOTES * 4];
        unsigned k = a->mute ? 0 : eval_notes(a, n, a->next_mt, &src, &m, notes), hits = 1u + m.ratchets;
        /* Room for every note-on, its note-off and the CCs, or wait. */
        if ((unsigned)(AA_SCHED_CAPACITY - s->count) < 2u * k * hits + 3u) break;

        if (m.cc >= 0) {
            uint8_t cc[3] = {(uint8_t)(0xb0 | a->p.channel), a->lanes->mod_cc & 127u, (uint8_t)(m.cc & 127)};
            aa_sched_push(s, grid_hw, a->p.ports, cc, 3);
        }
        for (unsigned c = 0; c < 2; ++c) if (mo.cc_num[c] >= 0) {     /* matrix CC outputs */
            uint8_t cc[3] = {(uint8_t)(0xb0 | a->p.channel), (uint8_t)mo.cc_num[c], (uint8_t)mo.cc_val[c]};
            aa_sched_push(s, grid_hw, a->p.ports, cc, 3);
        }
        if (k) {
            int vel = (m.accent ? 127 : a->p.velocity + m.velocity_delta) + hs.dvel;
            int gate_pct = (a->p.gate_pct + m.gate_delta) * (100 + hs.dgate_pct) / 100;
            if (vel < 1) vel = 1;
            if (vel > 127) vel = 127;
            if (gate_pct < 1) gate_pct = 1;
            if (gate_pct > 200) gate_pct = 200;
            /* Ratchets split the step. Worked out in 32 bits (a step is at
             * most a few thousand ticks): pi32v2-llvm 23.1.6-2 at -O2 spills
             * `len` and a 64-bit `hits > 1 ? len / hits : len` into one stack
             * slot and stores a stale register on one path, so next_mt then
             * advances by 1 instead of len (Phase 3 log, P1 miscompile). */
            const int32_t len32 = a->step_len;
            int64_t sub = (int64_t)(hits > 1 ? len32 / (int32_t)hits : len32);
            int64_t gate_mt = sub * gate_pct / 100;
            if (hits > 1 && gate_mt > sub) gate_mt = sub;         /* ratchet hits never overlap */
            if (m.slide && gate_mt < len + len / 16) gate_mt = len + len / 16;   /* legato */
            /* Following TIE steps extend the last hit through them. */
            int64_t extend = (int64_t)aa_lanes_ties_after(a->lanes, n, src.seed) * len;
            if (gate_mt < 1) gate_mt = 1;
            for (unsigned h = 0; h < hits; ++h) {
                int64_t hit_mt = on_mt + (int64_t)h * sub;
                int64_t hit_hw = h ? aa_timebase_hw(tb, hit_mt) : on_hw;
                int64_t off_hw = aa_timebase_hw(tb, hit_mt + gate_mt + (h == hits - 1 ? extend : 0));
                for (unsigned i = 0; i < k; ++i) {
                    uint8_t on[3] = {(uint8_t)(0x90 | a->p.channel), notes[i], (uint8_t)vel};
                    uint8_t off[3] = {(uint8_t)(0x80 | a->p.channel), notes[i], 0};
                    /* Capacity was checked above; never queue a note-on without its off. */
                    if (aa_sched_push(s, hit_hw, a->p.ports, on, 3)) { ++a->dropped; continue; }
                    aa_sched_push(s, off_hw, a->p.ports, off, 3);
                    ++a->notes_generated;
                }
            }
        }
        a->next_mt += len;
        ++a->steps_generated; ++steps;
    }
    return steps;
}
