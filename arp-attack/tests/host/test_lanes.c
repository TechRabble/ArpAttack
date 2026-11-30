/* SPDX-License-Identifier: GPL-3.0-only
 * Host tests for sequencer lanes and their effect on the arpeggiator. */
#include "aa_lanes.h"
#include "aa_arp.h"
#include <stdio.h>
#include <string.h>

static int failures, checks;
#define CHECK(cond, ...) do { ++checks; if (!(cond)) { ++failures; \
    printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define HZ AA_HW_HZ
#define STEP 3000000LL              /* 1/16 at 120 BPM, hw ticks */

static struct aa_sched sched;
struct ev { int64_t hw; uint8_t m[3]; };
static struct ev evs[8000];
static int nev;

static void run(struct aa_arp *a, int steps)
{
    struct aa_timebase tb; struct aa_event e;
    aa_timebase_init(&tb, HZ, 120000, 0, 0);
    aa_sched_init(&sched); nev = 0;
    for (int64_t now = 0; now < STEP * steps; now += HZ / 40) {
        aa_arp_generate(a, &tb, now + HZ / 40 > STEP * steps ? STEP * steps : now + HZ / 40, &sched);
        while (aa_sched_pop(&sched, &e) == 0)
            if (nev < 8000) { evs[nev].hw = e.hw; memcpy(evs[nev].m, e.msg, 3); ++nev; }
    }
}
static int is_on(int i) { return (evs[i].m[0] & 0xf0) == 0x90 && evs[i].m[2]; }
static int ons(uint8_t *notes, int64_t *t, uint8_t *vel, int max)
{
    int n = 0;
    for (int i = 0; i < nev && n < max; ++i) if (is_on(i)) {
        if (notes) notes[n] = evs[i].m[1];
        if (t) t[n] = evs[i].hw;
        if (vel) vel[n] = evs[i].m[2];
        ++n;
    }
    return n;
}
static int64_t off_time(int on_index)   /* note-off matching the on at evs[on_index] */
{
    for (int j = on_index + 1; j < nev; ++j)
        if ((evs[j].m[0] & 0xf0) == 0x80 && evs[j].m[1] == evs[on_index].m[1]) return evs[j].hw;
    return -1;
}

static struct aa_lanes lanes;
static void setup(struct aa_arp *a, const uint8_t *chord, int n)
{
    struct aa_arp_params p;
    memset(&p, 0, sizeof p);
    p.algo = AA_ARP_UP; p.rate = AA_RATE_1_16; p.octaves = 1; p.gate_pct = 50;
    p.velocity = 100; p.ports = 1; p.seed = 77;
    aa_arp_init(a, &p);
    for (int i = 0; i < n; ++i) aa_arp_key(a, chord[i], 1);
    aa_lanes_init(&lanes);
    a->lanes = &lanes;
}
static void set_lane(unsigned type, unsigned length, const int8_t *v)
{
    for (unsigned i = 0; i < length; ++i) lanes.lane[type].value[i] = v[i];
    lanes.lane[type].length = (uint8_t)length;
    lanes.enabled |= (uint8_t)(1u << type);
}

static void test_index_math(void)
{
    aa_lanes_init(&lanes);
    lanes.lane[0].length = 5;
    int ok = 1;
    for (int n = 0; n < 40; ++n) ok &= aa_lane_index(&lanes, 0, n, 1) == (unsigned)(n % 5);
    CHECK(ok, "forward length 5");
    lanes.lane[0].direction = AA_DIR_REV;
    CHECK(aa_lane_index(&lanes, 0, 0, 1) == 4 && aa_lane_index(&lanes, 0, 4, 1) == 0, "reverse");
    lanes.lane[0].direction = AA_DIR_PINGPONG;
    unsigned want[] = {0, 1, 2, 3, 4, 3, 2, 1, 0, 1};
    ok = 1;
    for (int n = 0; n < 10; ++n) ok &= aa_lane_index(&lanes, 0, n, 1) == want[n];
    CHECK(ok, "ping-pong");
    lanes.lane[0].direction = AA_DIR_FWD; lanes.lane[0].rotation = 2;
    CHECK(aa_lane_index(&lanes, 0, 0, 1) == 2 && aa_lane_index(&lanes, 0, 3, 1) == 0, "rotation");
    lanes.lane[0].rotation = 0; lanes.lane[0].divisor = 3;
    CHECK(aa_lane_index(&lanes, 0, 2, 1) == 0 && aa_lane_index(&lanes, 0, 3, 1) == 1 && aa_lane_index(&lanes, 0, 15, 1) == 0,
          "divisor 3");
    lanes.lane[0].divisor = 1; lanes.lane[0].length = 0; lanes.track_length = 12;
    CHECK(aa_lane_index(&lanes, 0, 12, 1) == 0 && aa_lane_index(&lanes, 0, 11, 1) == 11, "SYNC follows track length");
    lanes.lane[0].direction = AA_DIR_RANDOM; lanes.lane[0].length = 8;
    unsigned first[16]; int varied = 0;
    for (int n = 0; n < 16; ++n) { first[n] = aa_lane_index(&lanes, 0, n, 5); if (n && first[n] != first[n - 1]) ++varied; }
    ok = 1;
    for (int n = 0; n < 16; ++n) ok &= aa_lane_index(&lanes, 0, n, 5) == first[n] && first[n] < 8;
    CHECK(ok && varied > 6, "random lane deterministic and varied");
}

static void test_polymeter(void)
{
    /* Lanes of 3 and 4 steps: the combination repeats every 12 steps. */
    aa_lanes_init(&lanes);
    lanes.lane[AA_LANE_PITCH].length = 3; lanes.lane[AA_LANE_VELOCITY].length = 4;
    int first_repeat = -1;
    for (int n = 1; n < 100 && first_repeat < 0; ++n)
        if (aa_lane_index(&lanes, AA_LANE_PITCH, n, 0) == 0 && aa_lane_index(&lanes, AA_LANE_VELOCITY, n, 0) == 0) first_repeat = n;
    CHECK(first_repeat == 12, "3 against 4 realigns at 12 (got %d)", first_repeat);
}

static void test_pitch_octave(void)
{
    struct aa_arp a;
    const uint8_t ceg[] = {60, 64, 67};
    setup(&a, ceg, 3);
    /* Single-note arp (octaves 1, UP over 3 notes) + pitch lane [0, 1, -1, 3]:
     * base sequence C E G C, shifted by degrees -> C G E C(+1 oct) */
    const int8_t pitch[] = {0, 1, -1, 3};
    set_lane(AA_LANE_PITCH, 4, pitch);
    run(&a, 4);
    uint8_t n[8]; int k = ons(n, NULL, NULL, 8);
    CHECK(k == 4 && n[0] == 60 && n[1] == 67 && n[2] == 64 && n[3] == 72, "pitch degrees: %d %d %d %d", n[0], n[1], n[2], n[3]);
    /* Negative wrap below the root carries down an octave. */
    const int8_t down[] = {-1};
    set_lane(AA_LANE_PITCH, 1, down);
    const int8_t oct[] = {0, 1};
    set_lane(AA_LANE_OCTAVE, 2, oct);
    aa_arp_reset(&a, 0);
    run(&a, 2);
    k = ons(n, NULL, NULL, 8);
    CHECK(k == 2 && n[0] == 55 && n[1] == 72, "pitch -1 from C -> G below; octave lane (%d %d)", n[0], n[1]);
}

static void test_velocity_prob(void)
{
    struct aa_arp a;
    const uint8_t c[] = {60};
    setup(&a, c, 1);
    const int8_t vel[] = {0, AA_VEL_ACCENT, -40, AA_VEL_MUTE};
    set_lane(AA_LANE_VELOCITY, 4, vel);
    run(&a, 4);
    uint8_t v[8]; int64_t t[8]; int k = ons(NULL, t, v, 8);
    CHECK(k == 3 && v[0] == 100 && v[1] == 127 && v[2] == 60 && t[2] == 2 * STEP, "accent/offset/mute (%d notes)", k);

    setup(&a, c, 1);
    const int8_t prob[] = {50};
    set_lane(AA_LANE_PROB, 1, prob);
    run(&a, 400);
    int played = ons(NULL, NULL, NULL, 8000);
    CHECK(played > 160 && played < 240, "50%% probability plays about half (%d/400)", played);
    int64_t times[400]; ons(NULL, times, NULL, 400);
    /* Resume at step 200: the same steps play (seeded per step). */
    aa_arp_reset(&a, 200 * 240);
    struct aa_timebase tb; aa_timebase_init(&tb, HZ, 120000, 0, 0);
    struct aa_event e; aa_sched_init(&sched);
    int64_t first_after = -1;
    for (int i = 0; i < played; ++i) if (times[i] >= 200 * STEP) { first_after = times[i]; break; }
    aa_arp_generate(&a, &tb, 210 * STEP, &sched);
    int64_t got = -1;
    while (aa_sched_pop(&sched, &e) == 0) if ((e.msg[0] & 0xf0) == 0x90 && got < 0) got = e.hw;
    CHECK(got == first_after, "probability decisions repeat on resume");
}

static void test_gate_tie_slide_ratchet_delay(void)
{
    struct aa_arp a;
    const uint8_t c[] = {60};
    setup(&a, c, 1);
    /* step0 normal 50%, step1 +30% -> 80%, step2 SLIDE, step3 normal */
    const int8_t gate[] = {0, 30, AA_GATE_SLIDE, 0};
    set_lane(AA_LANE_GATE, 4, gate);
    run(&a, 4);
    int idx[8], k = 0;
    for (int i = 0; i < nev; ++i) if (is_on(i)) idx[k++] = i;
    CHECK(off_time(idx[0]) == STEP / 2 && off_time(idx[1]) == STEP + STEP * 8 / 10, "gate offsets");
    CHECK(off_time(idx[2]) > 3 * STEP, "slide overlaps into the next step");

    /* TIE: steps 1 and 2 tied to step 0 -> one note lasting 2 steps + 50%. */
    setup(&a, c, 1);
    const int8_t tie[] = {0, AA_GATE_TIE, AA_GATE_TIE, 0};
    set_lane(AA_LANE_GATE, 4, tie);
    run(&a, 4);
    k = 0;
    for (int i = 0; i < nev; ++i) if (is_on(i)) idx[k++] = i;
    CHECK(k == 2 && evs[idx[1]].hw == 3 * STEP && off_time(idx[0]) == 2 * STEP + STEP / 2, "tie: %d notes, off at %lld",
          k, (long long)off_time(idx[0]));

    /* RATCHET 3 -> 4 evenly spaced hits inside the step, gates never overlap. */
    setup(&a, c, 1);
    const int8_t r[] = {3};
    set_lane(AA_LANE_RATCHET, 1, r);
    run(&a, 1);
    int64_t t[8]; k = ons(NULL, t, NULL, 8);
    int overlap = 0;
    for (int i = 0; i < nev; ++i) if (is_on(i) && off_time(i) > evs[i].hw + STEP / 4) overlap = 1;
    CHECK(k == 4 && t[1] == STEP / 4 && t[3] == 3 * STEP / 4 && !overlap, "ratchet x4 (%d hits)", k);

    /* DELAY lane: +24/96 of a step on step 1; combined with swing it is
     * limited to half a step. */
    setup(&a, c, 1);
    const int8_t d[] = {0, 24};
    set_lane(AA_LANE_DELAY, 2, d);
    run(&a, 2);
    k = ons(NULL, t, NULL, 8);
    CHECK(k == 2 && t[1] == STEP + STEP / 4, "delay lane");
    a.p.swing = 50; aa_arp_reset(&a, 0);
    run(&a, 2);
    ons(NULL, t, NULL, 8);
    CHECK(t[1] == STEP + STEP / 2, "swing + delay clamped to half a step");
}

static void test_mod_cc(void)
{
    struct aa_arp a;
    const uint8_t c[] = {60};
    setup(&a, c, 1);
    lanes.mod_cc = 74;
    const int8_t mod[] = {10, 64, 127};
    set_lane(AA_LANE_MOD, 3, mod);
    run(&a, 3);
    int seen = 0, order_ok = 1;
    for (int i = 0; i < nev; ++i) if ((evs[i].m[0] & 0xf0) == 0xb0) {
        if (evs[i].m[1] != 74 || evs[i].m[2] != (uint8_t)mod[seen] || evs[i].hw != seen * STEP) order_ok = 0;
        ++seen;
    }
    CHECK(seen == 3 && order_ok, "mod lane sends CC74 per step (%d)", seen);
}

static void test_neutral(void)
{
    /* Enabled but cleared lanes change nothing; no lanes at all is identical. */
    struct aa_arp a;
    const uint8_t ceg[] = {60, 64, 67};
    setup(&a, ceg, 3);
    lanes.enabled = 0xff & ~(1u << AA_LANE_MOD);
    run(&a, 16);
    uint8_t n1[32]; int64_t t1[32]; int k1 = ons(n1, t1, NULL, 32);
    a.lanes = NULL; aa_arp_reset(&a, 0);
    run(&a, 16);
    uint8_t n2[32]; int64_t t2[32]; int k2 = ons(n2, t2, NULL, 32);
    CHECK(k1 == 16 && k1 == k2 && !memcmp(n1, n2, 16) && !memcmp(t1, t2, sizeof t1[0] * 16), "neutral lanes are transparent");
}

static void test_drum_source(void)
{
    struct aa_arp a;
    const uint8_t ceg[] = {60, 64, 67};
    setup(&a, ceg, 3);                                    /* keys held: a drum track ignores them */
    struct aa_arp_params p = a.p;
    p.source = AA_SRC_DRUM; p.algo = AA_ARP_LANE;
    aa_arp_set_params(&a, &p);
    const int8_t beat[] = {0, 2, 1, 2, 4, 2, 1, 3};     /* kick hat snare hat clap hat snare open-hat */
    set_lane(AA_LANE_PITCH, 8, beat);
    run(&a, 8);
    uint8_t n[16]; int k = ons(n, NULL, NULL, 16);
    static const uint8_t want[] = {36, 42, 38, 42, 39, 42, 38, 46};
    int ok = k == 8;
    for (int i = 0; ok && i < 8; ++i) ok = n[i] == want[i];
    CHECK(ok, "DRUM source: PITCH lane picks kick/snare/hats/clap (%d notes: %d %d %d %d)", k, n[0], n[1], n[2], n[3]);
}

int main(void)
{
    printf("Arp Attack lanes - host tests\n");
    test_index_math();
    test_polymeter();
    test_pitch_octave();
    test_velocity_prob();
    test_gate_tie_slide_ratchet_delay();
    test_mod_cc();
    test_neutral();
    test_drum_source();
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
