/* SPDX-License-Identifier: GPL-3.0-only
 * Host tests for the modulation matrix: sources, slots, destinations, live
 * macros/CC, and that heavy modulation never disturbs the clock. */
#include "aa_engine.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

static int failures, checks;
#define CHECK(cond, ...) do { ++checks; if (!(cond)) { ++failures; \
    printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define HZ AA_HW_HZ
#define STEP 3000000LL
#define BAR (4 * AA_PPQN)

static void test_sources(void)
{
    struct aa_lfo l = {AA_SHAPE_SINE, 0, BAR, 0};
    int32_t q[5];
    for (int i = 0; i <= 4; ++i) q[i] = aa_lfo_value(&l, i * BAR / 4);
    CHECK(abs(q[0]) < 200 && q[1] > 32500 && abs(q[2]) < 200 && q[3] < -32500 && abs(q[4]) < 200,
          "sine: 0, +1, 0, -1, 0 (%d %d %d %d)", q[0], q[1], q[2], q[3]);
    double worst = 0;
    for (int i = 0; i < 1000; ++i) {
        double x = i / 1000.0, ref = sin(2 * 3.14159265358979 * x) * 32767;
        double e = fabs(aa_lfo_value(&l, (int64_t)(x * BAR)) - ref);
        if (e > worst) worst = e;
    }
    CHECK(worst < 0.012 * 32767, "integer sine within 1.2%% of sin() (%.2f%%)", worst / 327.67);
    l.shape = AA_SHAPE_TRIANGLE;
    CHECK(aa_lfo_value(&l, 0) == 0 && aa_lfo_value(&l, BAR / 4) == 32767 && aa_lfo_value(&l, 3 * BAR / 4) == -32767, "triangle");
    l.shape = AA_SHAPE_SAW_UP;
    CHECK(aa_lfo_value(&l, 0) == -32767 && aa_lfo_value(&l, BAR / 2) == 0, "saw up");
    l.shape = AA_SHAPE_SQUARE; l.unipolar = 1;
    CHECK(aa_lfo_value(&l, 10) == 32767 && aa_lfo_value(&l, BAR / 2 + 10) == 0, "unipolar square");
    l.shape = AA_SHAPE_SINE; l.unipolar = 0; l.phase = BAR / 4;
    CHECK(aa_lfo_value(&l, 0) > 32500, "phase offset");
    CHECK(aa_lfo_value(&l, 5 * BAR + 77) == aa_lfo_value(&l, 77), "periodic: same value every period");

    struct aa_random r = {0, AA_PPQN, 99};
    int held = aa_random_value(&r, 10) == aa_random_value(&r, AA_PPQN - 1);
    int changes = 0;
    for (int k = 1; k < 50; ++k) changes += aa_random_value(&r, k * AA_PPQN) != aa_random_value(&r, (k - 1) * AA_PPQN);
    CHECK(held && changes > 45, "sample & hold holds within a beat, changes between beats");
    r.smooth = 1;
    int32_t maxjump = 0;
    for (int t = 1; t < 20 * AA_PPQN; ++t) {
        int32_t d = aa_random_value(&r, t) - aa_random_value(&r, t - 1);
        if (abs(d) > maxjump) maxjump = abs(d);
    }
    CHECK(maxjump <= 70000 / AA_PPQN + 2, "smooth random glides (max step %d per tick)", maxjump);

    struct aa_modmatrix m; aa_mod_init(&m);
    m.env.attack = AA_PPQN; m.env.decay = AA_PPQN; m.phrase = BAR;
    CHECK(aa_mod_source_value(&m, AA_MS_ENVELOPE, 0, -1) == 0 && aa_mod_source_value(&m, AA_MS_ENVELOPE, AA_PPQN, -1) == 32767 &&
          aa_mod_source_value(&m, AA_MS_ENVELOPE, 3 * AA_PPQN, -1) == 0 &&
          aa_mod_source_value(&m, AA_MS_ENVELOPE, BAR + AA_PPQN / 2, -1) == aa_mod_source_value(&m, AA_MS_ENVELOPE, AA_PPQN / 2, -1),
          "attack/decay envelope restarts every phrase");
    CHECK(aa_mod_source_value(&m, AA_MS_PHRASE, BAR / 2, -1) == 16383, "phrase position ramp");
    m.macro[2] = 127; aa_mod_cc_in(&m, 17, 0);
    CHECK(aa_mod_source_value(&m, AA_MS_MACRO3, 0, -1) == 32767 && aa_mod_source_value(&m, AA_MS_CC2, 0, -1) == 0 &&
          aa_mod_source_value(&m, AA_MS_LANE, 0, 127) == 32767, "macro, CC and lane sources");
}

static void test_slots(void)
{
    struct aa_modmatrix m; aa_mod_init(&m);
    struct aa_mod_out o;
    m.macro[0] = 127;
    m.slot[0] = (struct aa_mod_slot){AA_MS_MACRO1, AA_MD_VELOCITY, 1, 0, 50, 1};
    aa_mod_eval(&m, 1, 0, -1, &o);
    CHECK(o.velocity == 32, "macro at full, depth 50%% on velocity (+/-64) -> +32 (%d)", o.velocity);
    aa_mod_eval(&m, 0, 0, -1, &o);
    CHECK(o.velocity == 0, "slot for track 1 doesn't touch track 0");
    m.slot[0].track = AA_ALL_TRACKS; m.slot[0].depth = -100;
    aa_mod_eval(&m, 3, 0, -1, &o);
    CHECK(o.velocity == -64, "negative depth inverts");
    /* Slot depth modulation: macro 2 scales slot 0's depth from 0 to its full -100. */
    m.slot[0].depth = 0;
    m.slot[1] = (struct aa_mod_slot){AA_MS_MACRO2, AA_MD_SLOT_DEPTH, AA_ALL_TRACKS, 0, -100, 1};
    m.macro[1] = 64;
    aa_mod_eval(&m, 0, 0, -1, &o);
    CHECK(o.velocity <= -31 && o.velocity >= -33, "slot-depth modulation (%d)", o.velocity);
    /* Several slots on one destination add up; CC out reports number and value. */
    aa_mod_init(&m); m.macro[0] = 127;
    m.slot[0] = (struct aa_mod_slot){AA_MS_MACRO1, AA_MD_TRANSPOSE, AA_ALL_TRACKS, 0, 50, 1};
    m.slot[1] = (struct aa_mod_slot){AA_MS_MACRO1, AA_MD_TRANSPOSE, AA_ALL_TRACKS, 0, 50, 1};
    m.slot[2] = (struct aa_mod_slot){AA_MS_MACRO1, AA_MD_CC_OUT, AA_ALL_TRACKS, 74, 100, 1};
    aa_mod_eval(&m, 0, 0, -1, &o);
    CHECK(o.transpose == 12 && o.cc_num[0] == 74 && o.cc_val[0] == 127, "slots sum; CC out (%d, cc%d=%d)", o.transpose, o.cc_num[0], o.cc_val[0]);
}

/* Arp-level destinations. */
static struct aa_sched sched;
struct ev { int64_t t; uint8_t m[3]; };
static struct ev evs[8000]; static int nev;
static void run(struct aa_arp *a, int steps)
{
    struct aa_timebase tb; struct aa_event e;
    aa_timebase_init(&tb, HZ, 120000, 0, 0);
    aa_sched_init(&sched); nev = 0; aa_arp_reset(a, 0);
    for (int64_t h = HZ / 40; h < STEP * steps + HZ / 40; h += HZ / 40) {
        aa_arp_generate(a, &tb, h < STEP * steps ? h : STEP * steps, &sched);
        while (aa_sched_pop(&sched, &e) == 0) if (nev < 8000) { evs[nev].t = e.hw; memcpy(evs[nev].m, e.msg, 3); ++nev; }
    }
}
static int ons(uint8_t *n, uint8_t *v, int64_t *t)
{
    int k = 0;
    for (int i = 0; i < nev; ++i) if ((evs[i].m[0] & 0xf0) == 0x90 && evs[i].m[2]) {
        if (n) n[k] = evs[i].m[1];
        if (v) v[k] = evs[i].m[2];
        if (t) t[k] = evs[i].t;
        ++k;
    }
    return k;
}
static struct aa_modmatrix mm;
static void setup(struct aa_arp *a)
{
    struct aa_arp_params p; memset(&p, 0, sizeof p);
    p.algo = AA_ARP_UP; p.rate = AA_RATE_1_16; p.octaves = 1; p.gate_pct = 50; p.velocity = 64; p.ports = 1; p.seed = 7;
    aa_arp_init(a, &p);
    aa_arp_key(a, 60, 1);
    aa_mod_init(&mm);
    a->mods = &mm; a->track_index = 0;
}

static void test_destinations(void)
{
    struct aa_arp a;
    uint8_t n[600], v[600]; int64_t t[600];
    /* LFO (1 bar sine) -> velocity: velocities trace the sine over each bar. */
    setup(&a);
    mm.slot[0] = (struct aa_mod_slot){AA_MS_LFO1, AA_MD_VELOCITY, AA_ALL_TRACKS, 0, 100, 1};
    run(&a, 32);
    int k = ons(NULL, v, NULL);
    CHECK(k == 32 && v[0] == 64 && v[4] == 127 && v[8] == 64 && v[12] == 1 && v[20] == 127,
          "LFO -> velocity follows the sine (%d %d %d %d)", v[0], v[4], v[8], v[12]);
    /* Transpose and octave. */
    setup(&a); mm.macro[0] = 127;
    mm.slot[0] = (struct aa_mod_slot){AA_MS_MACRO1, AA_MD_TRANSPOSE, AA_ALL_TRACKS, 0, 50, 1};
    mm.slot[1] = (struct aa_mod_slot){AA_MS_MACRO1, AA_MD_OCTAVE, AA_ALL_TRACKS, 0, 50, 1};
    run(&a, 2);
    ons(n, NULL, NULL);
    CHECK(n[0] == 60 + 6 + 12, "transpose +6 and octave +1 (%d)", n[0]);
    /* Swing and timing. */
    setup(&a); mm.macro[0] = 127;
    mm.slot[0] = (struct aa_mod_slot){AA_MS_MACRO1, AA_MD_SWING, AA_ALL_TRACKS, 0, 50, 1};
    run(&a, 2);
    ons(NULL, NULL, t);
    CHECK(t[1] == STEP + STEP / 4, "swing +25%% on the odd step");
    /* Density down to 0 and probability up to 100 silence the track; ratchets add hits. */
    setup(&a); mm.macro[0] = 127;
    mm.slot[0] = (struct aa_mod_slot){AA_MS_MACRO1, AA_MD_DENSITY, AA_ALL_TRACKS, 0, -100, 1};
    run(&a, 16);
    CHECK(ons(NULL, NULL, NULL) == 0, "density -100%% -> nothing");
    setup(&a); mm.macro[0] = 127;
    mm.slot[0] = (struct aa_mod_slot){AA_MS_MACRO1, AA_MD_PROB, AA_ALL_TRACKS, 0, 50, 1};
    run(&a, 400);
    k = ons(NULL, NULL, NULL);
    CHECK(k > 160 && k < 240, "prob +50%% skips about half (%d/400)", k);
    setup(&a); mm.macro[0] = 127;
    mm.slot[0] = (struct aa_mod_slot){AA_MS_MACRO1, AA_MD_RATCHET, AA_ALL_TRACKS, 0, 50, 1};
    run(&a, 4);
    CHECK(ons(NULL, NULL, NULL) == 12, "ratchet +2 -> 3 hits per step");
    /* CC out follows the LFO, at each grid step. */
    setup(&a);
    mm.slot[0] = (struct aa_mod_slot){AA_MS_LFO1, AA_MD_CC_OUT, AA_ALL_TRACKS, 1, 100, 1};
    run(&a, 16);
    int ccs = 0, cc_ok = 1;
    for (int i = 0; i < nev; ++i) if ((evs[i].m[0] & 0xf0) == 0xb0) {
        int want = 64 + (int)lround(aa_lfo_value(&mm.lfo[0], ccs * 240) * 63.0 / 32767);
        if (want > 127) want = 127;
        cc_ok &= evs[i].m[1] == 1 && abs(evs[i].m[2] - want) <= 1 && evs[i].t == ccs * STEP;
        ++ccs;
    }
    CHECK(ccs == 16 && cc_ok, "CC1 out traces the LFO at each step (%d)", ccs);
    /* Position-addressed: a resume gives the same modulated notes. */
    setup(&a);
    mm.slot[0] = (struct aa_mod_slot){AA_MS_RANDOM1, AA_MD_VELOCITY, AA_ALL_TRACKS, 0, 100, 1};
    run(&a, 64);
    uint8_t v1[64]; ons(NULL, v1, NULL);
    struct aa_timebase tb; aa_timebase_init(&tb, HZ, 120000, 0, 0);
    aa_arp_reset(&a, 32 * 240); aa_sched_init(&sched);
    aa_arp_generate(&a, &tb, 40 * STEP, &sched);
    struct aa_event e; int idx = 32, same = 1;
    while (aa_sched_pop(&sched, &e) == 0) if ((e.msg[0] & 0xf0) == 0x90) same &= e.msg[2] == v1[idx++];
    CHECK(same && idx > 36, "random modulation repeats on resume");
}

static int clocks, bad, stray; static int64_t last = -1, now_;
static int sendf(void *c, unsigned p, const uint8_t *m, uint8_t l)
{
    (void)c; (void)p; (void)l;
    if (m[0] == 0xf8) { if (last >= 0 && llabs(now_ - last - HZ / 48) > HZ / 10000) ++bad; last = now_; ++clocks; }
    return 0;
}

static void test_engine_heavy(void)
{
    static struct aa_engine e;
    aa_engine_init(&e, HZ, 120000);
    last = -1; clocks = bad = 0;
    struct aa_modmatrix *m = &e.mods;
    m->lfo[0].period = AA_PPQN / 3;                 /* fast LFO */
    m->slot[0] = (struct aa_mod_slot){AA_MS_LFO1, AA_MD_TIMING, AA_ALL_TRACKS, 0, 100, 1};
    m->slot[1] = (struct aa_mod_slot){AA_MS_RANDOM1, AA_MD_GATE, AA_ALL_TRACKS, 0, 100, 1};
    m->slot[2] = (struct aa_mod_slot){AA_MS_LFO2, AA_MD_RATCHET, AA_ALL_TRACKS, 0, 100, 1};
    m->slot[3] = (struct aa_mod_slot){AA_MS_ENVELOPE, AA_MD_TRANSPOSE, AA_ALL_TRACKS, 0, 100, 1};
    m->slot[4] = (struct aa_mod_slot){AA_MS_MACRO1, AA_MD_SWING, AA_ALL_TRACKS, 0, 100, 1};
    m->slot[5] = (struct aa_mod_slot){AA_MS_CC1, AA_MD_MUTATION, AA_ALL_TRACKS, 0, 100, 1};
    m->slot[6] = (struct aa_mod_slot){AA_MS_LFO3, AA_MD_CC_OUT, AA_ALL_TRACKS, 74, 100, 1};
    m->slot[7] = (struct aa_mod_slot){AA_MS_MACRO2, AA_MD_SLOT_DEPTH, AA_ALL_TRACKS, 1, 100, 1};
    for (unsigned t = 0; t < AA_TRACKS; ++t) {
        struct aa_lanes *l = &e.track[t].lanes;
        aa_lane_generate(&l->lane[AA_LANE_PITCH], AA_LANE_PITCH, 8, t, 50);
        l->enabled = 1u << AA_LANE_PITCH; l->mut.mask = 1u << AA_LANE_PITCH; l->mut.seed = t;
    }
    aa_engine_start(&e, 0, HZ / 100);
    for (now_ = 0; now_ < 30LL * HZ; now_ += HZ / 10000) {
        if (now_ % HZ == 0) { aa_engine_macro(&e, 0, (uint8_t)((now_ / HZ * 9) % 128)); aa_engine_cc_in(&e, 16, (uint8_t)((now_ / HZ * 13) % 128)); }
        aa_engine_process(&e, now_, sendf, NULL);
    }
    stray = (int)e.ledger.stray_offs;
    CHECK(clocks >= 24 * 59 && bad == 0, "clock exact under 8 active slots (%d clocks, %d off)", clocks, bad);
    CHECK(stray == 0 && e.stats.max_late <= HZ / 10000 && e.sched.overflow == 0,
          "heavy modulation: on time, no stray offs, no overflow (stray %d, late %lld, overflow %u, high-water %u)",
          stray, (long long)e.stats.max_late, e.sched.overflow, e.sched.high_water);
    CHECK(e.track[0].lanes.mut.depth > 0, "CC -> mutation depth applied per block (%d)", e.track[0].lanes.mut.depth);
    aa_engine_stop(&e, sendf, NULL);
}

/* Regression: a step's CC goes at the grid time; a note shifted late by the
 * DELAY lane must not hold the CC back until it is already in the past. */
static void test_cc_with_late_note(void)
{
    static struct aa_engine e;
    aa_engine_init(&e, HZ, 120000);
    struct aa_lanes *l = &e.track[0].lanes;
    l->lane[AA_LANE_DELAY].value[0] = 48; l->lane[AA_LANE_DELAY].length = 1;
    l->lane[AA_LANE_MOD].value[0] = 100;  l->lane[AA_LANE_MOD].length = 1;
    l->mod_cc = 74;
    l->enabled = (1u << AA_LANE_DELAY) | (1u << AA_LANE_MOD);
    for (unsigned t = 1; t < AA_TRACKS; ++t) aa_engine_set_mute(&e, t, 1);
    last = -1; clocks = bad = 0;
    aa_engine_start(&e, 0, HZ / 100);
    for (now_ = 0; now_ < 5LL * HZ; now_ += HZ / 10000) aa_engine_process(&e, now_, sendf, NULL);
    CHECK(e.stats.max_late <= HZ / 10000, "MOD-lane CC with a +1/2-step DELAY is not late (%lld ticks)", (long long)e.stats.max_late);
    aa_engine_stop(&e, sendf, NULL);
}

int main(void)
{
    printf("Arp Attack modulation - host tests\n");
    test_cc_with_late_note();
    test_sources();
    test_slots();
    test_destinations();
    test_engine_heavy();
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
