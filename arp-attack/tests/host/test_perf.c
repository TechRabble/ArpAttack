/* SPDX-License-Identifier: GPL-3.0-only
 * Host tests for performance controls: macros with targets and curves, the
 * brief's "simple to complex and back" progression, quantized scene recall,
 * momentary fills, undo, freeze and bake. */
#include "aa_engine.h"
#include <stdio.h>
#include <string.h>

static int failures, checks;
#define CHECK(cond, ...) do { ++checks; if (!(cond)) { ++failures; \
    printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define HZ AA_HW_HZ
#define TICK (HZ / 10000)
#define PRE (HZ / 100)
#define BEAT (HZ / 2)
#define BAR (4 * BEAT)

struct note { int64_t t; uint8_t ch, n, v; };
static struct note log_[20000]; static int nlog;
static int64_t now_, last_clock; static int bad_clock;
static int sendfn(void *c, unsigned p, const uint8_t *m, uint8_t l)
{
    (void)c; (void)p; (void)l;
    if (m[0] == 0xf8) { if (last_clock >= 0 && llabs(now_ - last_clock - HZ / 48) > TICK) ++bad_clock; last_clock = now_; }
    if ((m[0] & 0xf0) == 0x90 && m[2] && nlog < 20000) { log_[nlog].t = now_; log_[nlog].ch = m[0] & 15; log_[nlog].n = m[1]; log_[nlog].v = m[2]; ++nlog; }
    return 0;
}
static struct aa_engine eng;
static void begin(void)
{
    aa_engine_init(&eng, HZ, 120000);
    for (unsigned t = 1; t < AA_TRACKS; ++t) aa_engine_set_mute(&eng, t, 1);
    struct aa_arp_params p = eng.track[0].arp.p; p.rate = AA_RATE_1_8; aa_arp_set_params(&eng.track[0].arp, &p);
    nlog = 0; now_ = 0; last_clock = -1; bad_clock = 0;
}
static void run_to(int64_t t) { for (; now_ < t; now_ += TICK) aa_engine_process(&eng, now_, sendfn, NULL); }
static int notes_in(unsigned ch, int64_t from, int64_t to, struct note *out, int max)
{
    int k = 0;
    for (int i = 0; i < nlog; ++i) if (log_[i].ch == ch && log_[i].t >= from && log_[i].t < to) { if (k < max) out[k] = log_[i]; ++k; }
    return k;
}
static int same_notes(const struct note *a, int na, const struct note *b, int nb)
{
    if (na != nb) return 0;
    for (int i = 0; i < na; ++i) if (a[i].t != b[i].t || a[i].n != b[i].n || a[i].v != b[i].v) return 0;
    return 1;
}

static struct note base[4000]; static int nbase;
static void baseline(void)
{
    begin();
    aa_engine_start(&eng, 0, PRE);
    run_to(PRE + 8 * BAR);
    nbase = nlog; memcpy(base, log_, sizeof base[0] * (size_t)nlog);
    aa_engine_stop(&eng, sendfn, NULL);
}

static void test_macro_progression(void)
{
    baseline();
    /* "Complexity" macro: rate 1/8 -> 1/32, octaves 1 -> 3, density 100 -> 70,
     * and the depth of an LFO -> velocity slot 0 -> 60 %. */
    begin();
    struct aa_macro_target t;
    t = (struct aa_macro_target){1, AA_MP_RATE, 0, AA_CURVE_LINEAR, 0, AA_RATE_1_8, AA_RATE_1_32};  aa_engine_macro_map(&eng, 0, 0, &t);
    t = (struct aa_macro_target){1, AA_MP_OCTAVES, 0, AA_CURVE_LINEAR, 0, 1, 3};                    aa_engine_macro_map(&eng, 0, 1, &t);
    t = (struct aa_macro_target){1, AA_MP_DENSITY, 0, AA_CURVE_EXP, 0, 100, 70};                    aa_engine_macro_map(&eng, 0, 2, &t);
    t = (struct aa_macro_target){1, AA_MP_SLOT_DEPTH, 0, AA_CURVE_LINEAR, 0, 0, 60};                aa_engine_macro_map(&eng, 0, 3, &t);
    eng.mods.slot[0] = (struct aa_mod_slot){AA_MS_LFO1, AA_MD_VELOCITY, AA_ALL_TRACKS, 0, 0, 1};
    aa_engine_start(&eng, 0, PRE);
    run_to(PRE + 2 * BAR - BEAT);
    aa_engine_macro(&eng, 0, 127);                    /* complex from bar 2 */
    run_to(PRE + 4 * BAR - BEAT);
    aa_engine_macro(&eng, 0, 0);                      /* back to simple from bar 4 */
    run_to(PRE + 8 * BAR);
    static struct note a[4000], b[4000];
    int na = notes_in(0, 0, PRE + 2 * BAR - BEAT, a, 4000), nb = notes_in(0, 0, PRE + 2 * BAR - BEAT, b, 0);
    (void)nb;
    struct note *bb = base; int nbb = 0;
    for (int i = 0; i < nbase; ++i) if (base[i].t < PRE + 2 * BAR - BEAT) ++nbb;
    CHECK(same_notes(a, na, bb, nbb), "before the macro: identical to the plain pattern (%d notes)", na);
    int busy = notes_in(0, PRE + 2 * BAR, PRE + 4 * BAR - BEAT, b, 4000);
    int vel_varies = 0, wide = 0;
    for (int i = 1; i < busy && i < 4000; ++i) { vel_varies |= b[i].v != b[0].v; wide |= b[i].n >= 72; }
    /* 1.75 bars of 1/32 = 56 steps, thinned to ~70 % -> ~39 (eighths would give 14). */
    CHECK(busy >= 30 && busy <= 48 && vel_varies && wide, "macro at full: 1/32s, 3 octaves, thinned, velocity moving (%d notes)", busy);
    /* Back at 0: from the next bar on it is the original again, note for note. */
    int na2 = notes_in(0, PRE + 5 * BAR, PRE + 8 * BAR, a, 4000);
    int nb2 = 0; static struct note c[4000];
    for (int i = 0; i < nbase; ++i) if (base[i].t >= PRE + 5 * BAR && base[i].t < PRE + 8 * BAR) c[nb2++] = base[i];
    CHECK(same_notes(a, na2, c, nb2), "macro back to 0: identical to the original again (%d vs %d)", na2, nb2);
    CHECK(bad_clock == 0 && eng.ledger.stray_offs == 0, "clock exact, no stray offs through the progression");
    aa_engine_stop(&eng, sendfn, NULL);
}

static void test_curves(void)
{
    begin();
    struct aa_macro_target t = {1, AA_MP_VELOCITY, 0, AA_CURVE_EXP, 0, 0, 100};
    aa_engine_macro_map(&eng, 1, 0, &t);
    aa_engine_macro(&eng, 1, 64);
    int exp_v = eng.track[0].arp.p.velocity;
    t.curve = AA_CURVE_LOG; aa_engine_macro_map(&eng, 1, 0, &t);
    aa_engine_macro(&eng, 1, 64);
    int log_v = eng.track[0].arp.p.velocity;
    t.curve = AA_CURVE_LINEAR; aa_engine_macro_map(&eng, 1, 0, &t);
    aa_engine_macro(&eng, 1, 64);
    int lin_v = eng.track[0].arp.p.velocity;
    CHECK(exp_v >= 24 && exp_v <= 27 && lin_v == 50 && log_v >= 74 && log_v <= 76, "curves at half: exp %d, linear %d, log %d", exp_v, lin_v, log_v);
    CHECK(eng.track[1].arp.p.velocity == 100, "a track-0 target leaves track 1 alone");
}

static void test_scene_quantized(void)
{
    begin();
    aa_engine_scene_store(&eng, 0);                   /* A: as is */
    struct aa_arp_params p = eng.track[0].arp.p;
    p.transpose = 7; p.rate = AA_RATE_1_16;
    aa_arp_set_params(&eng.track[0].arp, &p);
    aa_engine_scene_store(&eng, 1);                   /* B: +7, sixteenths */
    aa_engine_scene_recall(&eng, 0, AA_WHEN_NOW);     /* stopped: applies at once */
    CHECK(eng.track[0].arp.p.transpose == 0 && eng.track[0].arp.p.rate == AA_RATE_1_8, "recall while stopped is immediate");
    aa_engine_start(&eng, 0, PRE);
    run_to(PRE + BAR + BEAT);                          /* mid bar 1 */
    int64_t at = aa_engine_scene_recall(&eng, 1, AA_WHEN_BAR);
    CHECK(at == 2 * 4 * AA_PPQN, "recall requested mid-bar lands on bar 2 (%lld)", (long long)at);
    run_to(PRE + 3 * BAR);
    static struct note a[400];
    int before = notes_in(0, PRE + BAR, PRE + 2 * BAR, a, 400);
    int old_ok = before == 8;
    for (int i = 0; i < before; ++i) old_ok &= a[i].n % 12 == 0 || a[i].n % 12 == 4 || a[i].n % 12 == 7;
    int after = notes_in(0, PRE + 2 * BAR, PRE + 3 * BAR, a, 400);
    /* Bar 2 at 1/16 is step 32: UP index 32 % 3 = 2 -> G3 (55), +7 -> 62. */
    CHECK(old_ok && after == 16 && a[0].t == PRE + 2 * BAR && a[0].n == 55 + 7,
          "old scene up to the bar line, new scene exactly from it (%d then %d, first %d)", before, after, a[0].n);
    /* Undo goes back to the state before the recall. */
    CHECK(aa_engine_undo(&eng) && eng.track[0].arp.p.transpose == 0 && eng.track[0].arp.p.rate == AA_RATE_1_8, "undo restores the previous state");
    aa_engine_stop(&eng, sendfn, NULL);
}

static void test_fills(void)
{
    baseline();
    begin();
    aa_engine_set_mute(&eng, 1, 1);
    aa_engine_start(&eng, 0, PRE);
    run_to(PRE + 2 * BAR - BEAT);
    aa_engine_fill(&eng, 0, AA_FILL_RATCHET, 1, AA_WHEN_BAR);
    aa_engine_fill(&eng, 1, AA_FILL_FULL, 1, AA_WHEN_BAR);
    run_to(PRE + 3 * BAR - BEAT);
    aa_engine_fill(&eng, 0, AA_FILL_RATCHET, 0, AA_WHEN_BAR);
    aa_engine_fill(&eng, 1, AA_FILL_FULL, 0, AA_WHEN_BAR);
    run_to(PRE + 6 * BAR);
    static struct note a[2000];
    int during = notes_in(0, PRE + 2 * BAR, PRE + 3 * BAR, a, 2000);
    int t1 = notes_in(1, PRE + 2 * BAR, PRE + 3 * BAR, a, 0), t1_after = notes_in(1, PRE + 3 * BAR + BEAT, PRE + 6 * BAR, a, 0);
    CHECK(during == 32, "ratchet fill: 4 hits on each of 8 eighths (%d)", during);
    CHECK(t1 == 16 && t1_after == 0, "FULL fill unmutes a muted track only while held (%d, %d after)", t1, t1_after);
    int na = notes_in(0, PRE + 3 * BAR, PRE + 6 * BAR, a, 2000), nb = 0;
    static struct note c[2000];
    for (int i = 0; i < nbase; ++i) if (base[i].t >= PRE + 3 * BAR && base[i].t < PRE + 6 * BAR) c[nb++] = base[i];
    CHECK(same_notes(a, na, c, nb), "after release: exactly the pattern that would have played (%d)", na);
    CHECK(bad_clock == 0 && eng.ledger.stray_offs == 0, "fills: clock exact, no stray offs");
    aa_engine_stop(&eng, sendfn, NULL);
}

static void test_freeze_bake(void)
{
    begin();
    struct aa_track *t = &eng.track[0];
    for (int i = 0; i < 8; ++i) t->lanes.lane[AA_LANE_PITCH].value[i] = (int8_t)(i % 3);
    t->lanes.lane[AA_LANE_PITCH].length = 8; t->lanes.track_length = 8;
    t->lanes.enabled = 1u << AA_LANE_PITCH; t->lanes.mut.mask = 1u << AA_LANE_PITCH;
    t->lanes.mut.depth = 60; t->lanes.mut.seed = 3;
    aa_engine_start(&eng, 0, PRE);
    run_to(PRE + 3 * BAR);
    aa_engine_freeze(&eng, 1);
    int64_t n_now = aa_timebase_mt(&eng.tb, eng.horizon) / t->arp.step_len;
    uint32_t g = aa_lanes_generation(&t->lanes, n_now);
    int same = 1;
    for (int k = 0; k < 8; ++k)
        same &= aa_lane_value(&t->lanes, AA_LANE_PITCH, n_now + 8 * 5 + k, 0) == aa_lane_mutated(&t->lanes, AA_LANE_PITCH, (unsigned)k, g);
    CHECK(g > 0 && same, "freeze holds the generation playing now (g=%u)", g);
    int8_t want[8];
    for (int k = 0; k < 8; ++k) want[k] = aa_lane_mutated(&t->lanes, AA_LANE_PITCH, (unsigned)k, g);
    aa_engine_freeze(&eng, 0);
    aa_engine_bake(&eng, 0);
    CHECK(!memcmp(t->lanes.lane[AA_LANE_PITCH].value, want, 8) && t->lanes.mut.depth == 0,
          "bake makes that variation the new original and stops mutating");
    aa_engine_stop(&eng, sendfn, NULL);
}

int main(void)
{
    printf("Arp Attack performance - host tests\n");
    test_macro_progression();
    test_curves();
    test_scene_quantized();
    test_fills();
    test_freeze_bake();
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
