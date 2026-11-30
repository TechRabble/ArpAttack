/* SPDX-License-Identifier: GPL-3.0-only */
#include "aa_harmony.h"
#include "aa_arp.h"     /* aa_hash32 */
#include <string.h>

/* Chord table, simplest first: order breaks recognition ties. */
static const struct { const char *name; uint16_t rel; } chords[] = {
    {"NOTE", 0x001}, {"5", 0x081}, {"MAJ", 0x091}, {"MIN", 0x089}, {"SUS4", 0x0A1}, {"SUS2", 0x085},
    {"DIM", 0x049}, {"AUG", 0x111}, {"7", 0x491}, {"MIN7", 0x489}, {"MAJ7", 0x891}, {"6", 0x291},
    {"MIN6", 0x289}, {"M7B5", 0x449}, {"DIM7", 0x249}, {"MMAJ7", 0x889}, {"7SUS4", 0x4A1},
    {"ADD9", 0x095}, {"MADD9", 0x08D}, {"9", 0x495}, {"MAJ9", 0x895}, {"MIN9", 0x48D},
    {"AUG7", 0x511}, {"7B9", 0x493}, {"11", 0x4B5}, {"MIN11", 0x4AD}, {"13", 0x695},
    {"6/9", 0x295}, {"7NO5", 0x411}, {"M7NO5", 0x409}
};
#define CHORD_TYPES (sizeof chords / sizeof chords[0])

static const uint16_t scales[AA_SCALE_COUNT] = {
    0xAB5, /* major           0 2 4 5 7 9 11 */
    0x5AD, /* natural minor   0 2 3 5 7 8 10 */
    0x6AD, /* dorian          0 2 3 5 7 9 10 */
    0x5AB, /* phrygian        0 1 3 5 7 8 10 */
    0xAD5, /* lydian          0 2 4 6 7 9 11 */
    0x6B5, /* mixolydian      0 2 4 5 7 9 10 */
    0x56B, /* locrian         0 1 3 5 6 8 10 */
    0x9AD, /* harmonic minor  0 2 3 5 7 8 11 */
    0xAAD, /* melodic minor   0 2 3 5 7 9 11 */
    0x295, /* major penta     0 2 4 7 9 */
    0x4A9, /* minor penta     0 3 5 7 10 */
    0x4E9, /* blues           0 3 5 6 7 10 */
    0x555, /* whole tone      0 2 4 6 8 10 */
    0xFFF  /* chromatic */
};

unsigned aa_chord_types(void) { return (unsigned)CHORD_TYPES; }
const char *aa_chord_name(unsigned t) { return t < CHORD_TYPES ? chords[t].name : "?"; }
uint16_t aa_chord_intervals(unsigned t) { return t < CHORD_TYPES ? chords[t].rel : 0x001; }
uint16_t aa_scale_intervals(unsigned s) { return s < AA_SCALE_COUNT ? scales[s] : scales[0]; }

uint16_t aa_rotate_mask(uint16_t rel, unsigned root)
{
    root %= 12;
    return (uint16_t)(((rel << root) | (rel >> (12 - root))) & 0xFFF);
}

static unsigned popcount12(unsigned v)
{
    unsigned n = 0;
    for (v &= 0xFFF; v; v &= v - 1) ++n;
    return n;
}

struct aa_chord aa_chord_make(unsigned type, unsigned root)
{
    struct aa_chord c;
    if (type >= CHORD_TYPES) type = 0;
    c.type = (uint8_t)type; c.root = (uint8_t)(root % 12); c.bass = c.root; c.valid = 1;
    c.mask = aa_rotate_mask(chords[type].rel, c.root);
    return c;
}

struct aa_chord aa_chord_recognize(const uint8_t *notes, unsigned count, unsigned root_mode)
{
    struct aa_chord best;
    unsigned in = 0, low = 128;
    long best_score = -100000;
    memset(&best, 0, sizeof best);
    for (unsigned i = 0; i < count; ++i) { in |= 1u << (notes[i] % 12); if (notes[i] < low) low = notes[i]; }
    if (!in) return best;
    unsigned bass = low % 12;
    for (unsigned r = 0; r < 12; ++r) {
        if (!(in & (1u << r))) continue;                         /* root must be played */
        if (root_mode == AA_ROOT_LOWEST && r != bass) continue;
        for (unsigned t = 0; t < CHORD_TYPES; ++t) {
            unsigned tm = aa_rotate_mask(chords[t].rel, r);
            long match = (long)popcount12(tm & in), missing = (long)popcount12(tm & ~in), extra = (long)popcount12(in & ~tm);
            long score = (4 * match - 5 * missing - 3 * extra + (r == bass ? 3 : 0)) * 64 - (long)t;
            if (score > best_score) {
                best_score = score;
                best = aa_chord_make(t, r);
            }
        }
    }
    best.bass = (uint8_t)bass;
    /* Keep the tones actually played (recognition names them; the arp uses them). */
    best.mask = (uint16_t)in;
    return best;
}

static void chord_rel_list(const struct aa_chord *c, int *rel, unsigned *n)
{
    *n = 0;
    for (unsigned d = 0; d < 12 && *n < AA_VOICE_MAX; ++d)
        if (c->mask & (1u << ((c->root + d) % 12))) rel[(*n)++] = (int)d;
}

void aa_chord_voice(const struct aa_chord *c, unsigned base_note, int inversion, struct aa_voicing *v)
{
    int rel[AA_VOICE_MAX], tmp[AA_VOICE_MAX];
    unsigned n;
    v->count = 0;
    if (!c || !c->valid || !c->mask) return;
    chord_rel_list(c, rel, &n);
    for (unsigned i = 0; i < n; ++i) tmp[i] = (int)base_note + c->root + rel[i];
    /* Positive inversions lift the lowest notes an octave; negative drop the top ones. */
    while (inversion > 0) { int lo = tmp[0]; memmove(tmp, tmp + 1, (n - 1) * sizeof tmp[0]); tmp[n - 1] = lo + 12; --inversion; }
    while (inversion < 0) { int hi = tmp[n - 1]; memmove(tmp + 1, tmp, (n - 1) * sizeof tmp[0]); tmp[0] = hi - 12; ++inversion; }
    for (unsigned i = 0; i < n; ++i) if (tmp[i] >= 0 && tmp[i] <= 127) v->note[v->count++] = (uint8_t)tmp[i];
}

static long movement(const struct aa_voicing *a, const struct aa_voicing *prev)
{
    long cost = 0;
    if (!prev->count) return 0;
    for (unsigned i = 0; i < a->count; ++i) {
        long d;
        if (a->count == prev->count) d = (long)a->note[i] - prev->note[i];
        else {                                   /* different sizes: nearest previous note */
            d = 1000;
            for (unsigned j = 0; j < prev->count; ++j) {
                long e = (long)a->note[i] - prev->note[j];
                if ((e < 0 ? -e : e) < (d < 0 ? -d : d)) d = e;
            }
        }
        cost += d < 0 ? -d : d;
    }
    return cost;
}

void aa_chord_voice_lead(const struct aa_chord *c, const struct aa_voicing *prev, unsigned base_note,
                         struct aa_voicing *v)
{
    struct aa_voicing cand;
    long best = -1;
    aa_chord_voice(c, base_note, 0, v);
    if (!prev || !prev->count || !v->count) return;
    unsigned n = v->count;
    static const int shifts[3] = {0, -12, 12};
    for (unsigned s = 0; s < 3; ++s)
        for (unsigned inv = 0; inv < n; ++inv) {
            aa_chord_voice(c, (unsigned)((int)base_note + shifts[s]), (int)inv, &cand);
            if (cand.count != n || cand.note[0] < 24 || cand.note[n - 1] > 108) continue;
            long cost = movement(&cand, prev);
            if (best < 0 || cost < best) { best = cost; *v = cand; }   /* ties keep the earlier, simpler one */
        }
}

static void voice_for(const struct aa_harmony *h, const struct aa_chord *c, const struct aa_voicing *prev,
                      struct aa_voicing *v)
{
    if (h->voice_leading) aa_chord_voice_lead(c, prev, h->base_note, v);
    else aa_chord_voice(c, h->base_note, 0, v);
}

void aa_harmony_init(struct aa_harmony *h, unsigned key, unsigned scale_type)
{
    memset(h, 0, sizeof *h);
    h->key = (uint8_t)(key % 12);
    h->scale_type = (uint8_t)(scale_type < AA_SCALE_COUNT ? scale_type : 0);
    h->scale_mask = aa_rotate_mask(aa_scale_intervals(h->scale_type), h->key);
    h->base_note = 48;
    h->root_mode = AA_ROOT_DETECT;
    h->chain_origin = INT64_MAX;
    h->hist_count = 1;
    h->hist[0].mt = INT64_MIN;
    h->hist[0].chord = aa_chord_make(2, h->key);  /* start on the key's major triad */
    aa_chord_voice(&h->hist[0].chord, h->base_note, 0, &h->hist[0].v);
}

void aa_harmony_set(struct aa_harmony *h, const struct aa_chord *c)
{
    struct aa_voicing v;
    voice_for(h, c, &h->hist[h->hist_count - 1].v, &v);
    h->hist_count = 1;
    h->hist[0].mt = INT64_MIN; h->hist[0].chord = *c; h->hist[0].v = v;
}

static const struct aa_harmony_entry *entry_at(const struct aa_harmony *h, int64_t mt)
{
    unsigned i = h->hist_count;
    while (i > 1 && h->hist[i - 1].mt > mt) --i;
    return &h->hist[i - 1];
}

int64_t aa_harmony_request(struct aa_harmony *h, const struct aa_chord *c, int64_t arrival_mt,
                           int64_t grid, int64_t tolerance)
{
    int64_t eff = arrival_mt;
    if (grid > 0) {
        int64_t b = arrival_mt - ((arrival_mt % grid) + grid) % grid;
        eff = (arrival_mt - b <= tolerance) ? b : b + grid;
    }
    /* Voice-lead from whatever sounds just before the change (chain or live). */
    struct aa_harmony_entry e;
    e.mt = eff; e.chord = *c;
    struct aa_voicing prev = *aa_harmony_voicing_at(h, eff - 1);
    voice_for(h, c, &prev, &e.v);
    /* A change replaces any not-yet-started change at or after it. */
    while (h->hist_count > 1 && h->hist[h->hist_count - 1].mt >= eff) --h->hist_count;
    if (h->hist_count == 1 && h->hist[0].mt >= eff) h->hist[0] = e;        /* replaces the only one */
    else {
        if (h->hist_count == AA_HARMONY_HISTORY) {                          /* forget the oldest */
            memmove(&h->hist[0], &h->hist[1], (AA_HARMONY_HISTORY - 1) * sizeof h->hist[0]);
            --h->hist_count;
        }
        h->hist[h->hist_count++] = e;
    }
    /* Live input ends a running chain at the change (ARP behaviour); positions
     * before it still read the chain. */
    if (h->chain_active && eff < h->chain_end) h->chain_end = eff;
    return eff;
}

static int chain_index(const struct aa_harmony *h, int64_t mt)
{
    if (!h->chain_active || !h->chain_len || mt < h->chain_origin || mt >= h->chain_end) return -1;
    int64_t pos = (mt - h->chain_origin) % h->chain_total;
    for (unsigned i = 0; i < h->chain_len; ++i) {
        if (pos < (int64_t)h->chain[i].length) return (int)i;
        pos -= h->chain[i].length;
    }
    return (int)h->chain_len - 1;
}

const struct aa_chord *aa_harmony_chord_at(const struct aa_harmony *h, int64_t mt)
{
    static struct aa_chord link_chord;      /* scratch for chain links (single-threaded engine) */
    int i = chain_index(h, mt);
    if (i >= 0) {
        link_chord = aa_chord_make(h->chain[i].type, h->chain[i].root);
        return &link_chord;
    }
    return &entry_at(h, mt)->chord;
}

const struct aa_voicing *aa_harmony_voicing_at(const struct aa_harmony *h, int64_t mt)
{
    int i = chain_index(h, mt);
    if (i >= 0) return &h->chain_v[i];
    return &entry_at(h, mt)->v;
}

uint16_t aa_harmony_scale_at(const struct aa_harmony *h, int64_t mt)
{
    static const uint8_t fit_order[] = {AA_SCALE_MAJOR, AA_SCALE_MINOR, AA_SCALE_HARM_MINOR, AA_SCALE_MEL_MINOR,
        AA_SCALE_MIXOLYDIAN, AA_SCALE_DORIAN, AA_SCALE_LYDIAN, AA_SCALE_PHRYGIAN, AA_SCALE_LOCRIAN,
        AA_SCALE_WHOLE_TONE, AA_SCALE_CHROMATIC};
    if (!h->scale_auto) return h->scale_mask;
    const struct aa_chord *c = aa_harmony_chord_at(h, mt);
    if (!(c->mask & ~h->scale_mask)) return h->scale_mask;           /* chord is in the key */
    for (unsigned i = 0; i < sizeof fit_order; ++i) {
        uint16_t m = aa_rotate_mask(scales[fit_order[i]], c->root);
        if (!(c->mask & ~m)) return m;
    }
    return 0xFFF;
}

void aa_harmony_chain_set(struct aa_harmony *h, const struct aa_link *links, unsigned count, int64_t origin)
{
    struct aa_voicing prev = h->hist[h->hist_count - 1].v;
    if (count > AA_CHAIN_LINKS) count = AA_CHAIN_LINKS;
    h->chain_len = (uint8_t)count; h->chain_total = 0;
    for (unsigned i = 0; i < count; ++i) {
        h->chain[i] = links[i];
        if (!h->chain[i].length) h->chain[i].length = 1;
        h->chain_total += h->chain[i].length;
        struct aa_chord c = aa_chord_make(links[i].type, links[i].root);
        if (h->voice_leading) aa_chord_voice_lead(&c, &prev, h->base_note, &h->chain_v[i]);
        else aa_chord_voice(&c, h->base_note, links[i].position, &h->chain_v[i]);
        prev = h->chain_v[i];
    }
    h->chain_origin = origin;
    h->chain_end = INT64_MAX;
    h->chain_active = count ? 1 : 0;
}

void aa_harmony_chain_stop(struct aa_harmony *h) { h->chain_active = 0; }

void aa_harmony_memory_store(struct aa_harmony *h, unsigned slot, const struct aa_chord *c)
{
    if (slot < AA_MEMORY_SLOTS) h->memory[slot] = *c;
}
const struct aa_chord *aa_harmony_memory(const struct aa_harmony *h, unsigned slot)
{
    return slot < AA_MEMORY_SLOTS && h->memory[slot].valid ? &h->memory[slot] : 0;
}

int aa_snap_to_mask(int note, uint16_t mask)
{
    if (!(mask & 0xFFF)) return note;
    for (int d = 0; d <= 6; ++d) {
        if (note - d >= 0 && (mask & (1u << ((note - d) % 12)))) return note - d;
        if (note + d <= 127 && (mask & (1u << ((note + d) % 12)))) return note + d;
    }
    return note;
}

int aa_scale_step(int note, int steps, uint16_t mask)
{
    if (!(mask & 0xFFF)) return note + steps;
    note = aa_snap_to_mask(note, mask);
    while (steps > 0 && note < 127) { ++note; if (mask & (1u << (note % 12))) --steps; }
    while (steps < 0 && note > 0)   { --note; if (mask & (1u << (note % 12))) ++steps; }
    return note;
}

uint32_t aa_chord_hash(const struct aa_chord *c)
{
    return aa_hash32((uint32_t)c->mask | ((uint32_t)c->root << 12) | ((uint32_t)c->type << 16));
}
