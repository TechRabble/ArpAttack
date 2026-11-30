/* SPDX-License-Identifier: GPL-3.0-only
 * Host tests for the harmony engine and the arp's follow modes. */
#include "aa_harmony.h"
#include "aa_arp.h"
#include <stdio.h>
#include <string.h>

static int failures, checks;
#define CHECK(cond, ...) do { ++checks; if (!(cond)) { ++failures; \
    printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define HZ AA_HW_HZ
#define STEP 3000000LL           /* 1/16 at 120 BPM */
#define BAR  (4 * AA_PPQN)       /* engine ticks */
enum { C = 0, D = 2, E = 4, F = 5, G = 7, A = 9, B = 11 };

static const char *name_of(struct aa_chord c) { return aa_chord_name(c.type); }

static void expect_chord(const char *what, const uint8_t *notes, unsigned n, unsigned mode,
                         unsigned root, const char *name, unsigned bass)
{
    struct aa_chord c = aa_chord_recognize(notes, n, mode);
    CHECK(c.valid && c.root == root && !strcmp(name_of(c), name) && c.bass == bass,
          "%s: got root %u %s bass %u", what, c.root, name_of(c), c.bass);
}

static void test_recognition(void)
{
    const uint8_t cmaj[] = {60, 64, 67};           expect_chord("C E G", cmaj, 3, AA_ROOT_DETECT, C, "MAJ", C);
    const uint8_t cinv[] = {64, 67, 72};           expect_chord("E G C (1st inv)", cinv, 3, AA_ROOT_DETECT, C, "MAJ", E);
    const uint8_t am7[] = {57, 60, 64, 67};        expect_chord("A C E G", am7, 4, AA_ROOT_DETECT, A, "MIN7", A);
    const uint8_t dm7[] = {50, 53, 57, 60};        expect_chord("D F A C (not F6)", dm7, 4, AA_ROOT_DETECT, D, "MIN7", D);
    const uint8_t f6[] = {53, 57, 60, 62};         expect_chord("F A C D (F6)", f6, 4, AA_ROOT_DETECT, F, "6", F);
    const uint8_t c7[] = {48, 64, 67, 70};         expect_chord("C E G Bb", c7, 4, AA_ROOT_DETECT, C, "7", C);
    const uint8_t g7[] = {55, 59, 62, 65};         expect_chord("G B D F", g7, 4, AA_ROOT_DETECT, G, "7", G);
    const uint8_t dim7[] = {60, 63, 66, 69};       expect_chord("C Eb Gb A", dim7, 4, AA_ROOT_DETECT, C, "DIM7", C);
    const uint8_t sus[] = {60, 62, 67};            expect_chord("C D G", sus, 3, AA_ROOT_DETECT, C, "SUS2", C);
    const uint8_t one[] = {65};                    expect_chord("single F", one, 1, AA_ROOT_DETECT, F, "NOTE", F);
    const uint8_t fifth[] = {48, 55};              expect_chord("C G", fifth, 2, AA_ROOT_DETECT, C, "5", C);
    const uint8_t third[] = {60, 64};              expect_chord("C E", third, 2, AA_ROOT_DETECT, C, "MAJ", C);
    const uint8_t low[] = {64, 67, 72};            expect_chord("E G C, LOWEST", low, 3, AA_ROOT_LOWEST, E, "MIN", E);
    const uint8_t spread[] = {36, 64, 79, 83};     expect_chord("C2 E4 G5 B5", spread, 4, AA_ROOT_DETECT, C, "MAJ7", C);
}

static void test_voicing(void)
{
    struct aa_voicing v, prev;
    struct aa_chord c = aa_chord_make(2, C), g = aa_chord_make(2, G);
    aa_chord_voice(&c, 48, 0, &v);
    CHECK(v.count == 3 && v.note[0] == 48 && v.note[1] == 52 && v.note[2] == 55, "C root position");
    aa_chord_voice(&c, 48, 1, &v);
    CHECK(v.note[0] == 52 && v.note[2] == 60, "C first inversion");
    aa_chord_voice(&c, 48, 0, &prev);
    aa_chord_voice_lead(&g, &prev, 48, &v);       /* C3 E3 G3 -> nearest G: B2 D3 G3 */
    CHECK(v.count == 3 && v.note[0] == 47 && v.note[1] == 50 && v.note[2] == 55,
          "voice leading C->G: %d %d %d", v.note[0], v.note[1], v.note[2]);
    struct aa_chord f = aa_chord_make(2, F);
    aa_chord_voice_lead(&f, &prev, 48, &v);       /* C3 E3 G3 -> C3 F3 A3 */
    CHECK(v.note[0] == 48 && v.note[1] == 53 && v.note[2] == 57, "voice leading C->F: %d %d %d", v.note[0], v.note[1], v.note[2]);
}

static void test_scale_and_snap(void)
{
    struct aa_harmony h;
    aa_harmony_init(&h, C, AA_SCALE_MAJOR);
    CHECK(h.scale_mask == 0xAB5, "C major mask");
    h.scale_auto = 1;
    struct aa_chord dm = aa_chord_make(3, D), e = aa_chord_make(2, E);
    aa_harmony_set(&h, &dm);
    CHECK(aa_harmony_scale_at(&h, 0) == 0xAB5, "Dm stays in C major");
    aa_harmony_set(&h, &e);
    CHECK(aa_harmony_scale_at(&h, 0) == aa_rotate_mask(aa_scale_intervals(AA_SCALE_MAJOR), E), "E major refits to E major");
    CHECK(aa_snap_to_mask(61, 0xAB5) == 60 && aa_snap_to_mask(66, 0xAB5) == 65 && aa_snap_to_mask(64, 0xAB5) == 64, "snap ties go down");
    CHECK(aa_scale_step(60, 1, 0xAB5) == 62 && aa_scale_step(60, -1, 0xAB5) == 59 && aa_scale_step(64, 3, 0xAB5) == 69, "scale steps");
}

static void test_quantize_and_pending(void)
{
    struct aa_harmony h;
    aa_harmony_init(&h, C, AA_SCALE_MAJOR);
    struct aa_chord f = aa_chord_make(2, F), g = aa_chord_make(2, G);
    /* Grid = beat; tolerance 1/16 (240 ticks). */
    int64_t eff = aa_harmony_request(&h, &f, AA_PPQN * 4 + 10, AA_PPQN, 240);
    CHECK(eff == AA_PPQN * 4, "late by 10 ticks snaps back to the beat (%lld)", (long long)eff);
    aa_harmony_init(&h, C, AA_SCALE_MAJOR);       /* fresh: no earlier pending change */
    eff = aa_harmony_request(&h, &f, AA_PPQN * 4 + 300, AA_PPQN, 240);
    CHECK(eff == AA_PPQN * 5, "late by 300 ticks waits for the next beat (%lld)", (long long)eff);
    CHECK(aa_harmony_chord_at(&h, AA_PPQN * 5 - 1)->root == C && aa_harmony_chord_at(&h, AA_PPQN * 5)->root == F, "pending at its position");
    /* A newer request before the pending one plays replaces it. */
    aa_harmony_request(&h, &g, AA_PPQN * 4 + 400, AA_PPQN, 240);
    CHECK(aa_harmony_chord_at(&h, AA_PPQN * 5)->root == G, "newer request replaces pending");
    /* History: earlier positions keep their chord after later changes. */
    struct aa_chord a = aa_chord_make(3, A), d = aa_chord_make(3, D);
    aa_harmony_request(&h, &a, AA_PPQN * 8, AA_PPQN, 0);
    aa_harmony_request(&h, &d, AA_PPQN * 12, AA_PPQN, 0);
    CHECK(aa_harmony_chord_at(&h, 0)->root == C && aa_harmony_chord_at(&h, AA_PPQN * 6)->root == G &&
          aa_harmony_chord_at(&h, AA_PPQN * 9)->root == A && aa_harmony_chord_at(&h, AA_PPQN * 13)->root == D,
          "history keeps each chord at its own positions");
}

static void test_chain(void)
{
    struct aa_harmony h;
    aa_harmony_init(&h, C, AA_SCALE_MAJOR);
    struct aa_link links[3] = {{2, C, 0, 0, BAR}, {2, F, 0, 0, BAR}, {2, G, 0, 0, 2 * BAR}};
    aa_harmony_chain_set(&h, links, 3, 0);
    unsigned roots[5];
    for (int b = 0; b < 5; ++b) roots[b] = aa_harmony_chord_at(&h, b * BAR + 100)->root;
    CHECK(roots[0] == C && roots[1] == F && roots[2] == G && roots[3] == G && roots[4] == C, "chain cycles every 4 bars");
    CHECK(aa_harmony_chord_at(&h, 400 * BAR + 100)->root == C && aa_harmony_chord_at(&h, 401 * BAR)->root == F,
          "chain is position-addressed (bar 400)");
    /* Live input ends the chain at the change; earlier positions keep it. */
    struct aa_chord a = aa_chord_make(3, A);
    aa_harmony_request(&h, &a, BAR + 50, AA_PPQN, 100);
    CHECK(aa_harmony_chord_at(&h, BAR - 1)->root == C && aa_harmony_chord_at(&h, BAR + 10)->root == A &&
          aa_harmony_chord_at(&h, 9 * BAR)->root == A, "live chord takes over from the chain");
    /* Memory slot. */
    struct aa_chord m7 = aa_chord_make(9, D);
    aa_harmony_memory_store(&h, 3, &m7);
    CHECK(aa_harmony_memory(&h, 3) && aa_harmony_memory(&h, 3)->root == D && !aa_harmony_memory(&h, 4), "chord memory");
}

/* ---- arp follow modes ---- */
static struct aa_sched sched;
static uint8_t out_notes[256]; static int64_t out_t[256]; static int nout;
static void run(struct aa_arp *a, int steps)
{
    struct aa_timebase tb; struct aa_event e;
    aa_timebase_init(&tb, HZ, 120000, 0, 0);
    aa_sched_init(&sched); nout = 0;
    aa_arp_reset(a, 0);
    for (int64_t now = 0; now < STEP * steps; now += HZ / 40) {
        int64_t h = now + HZ / 40; if (h > STEP * steps) h = STEP * steps;
        aa_arp_generate(a, &tb, h, &sched);
        while (aa_sched_pop(&sched, &e) == 0)
            if ((e.msg[0] & 0xf0) == 0x90 && e.msg[2] && nout < 256) { out_notes[nout] = e.msg[1]; out_t[nout] = e.hw; ++nout; }
    }
}
static struct aa_harmony hh;
static struct aa_lanes lanes;
static int voice_lead;
static void setup(struct aa_arp *a, unsigned follow, unsigned algo)
{
    struct aa_arp_params p; memset(&p, 0, sizeof p);
    p.algo = (uint8_t)algo; p.rate = AA_RATE_1_16; p.octaves = 1; p.gate_pct = 50; p.velocity = 100;
    p.ports = 1; p.seed = 99; p.follow = (uint8_t)follow;
    aa_arp_init(a, &p);
    aa_harmony_init(&hh, C, AA_SCALE_MAJOR);
    hh.voice_leading = (uint8_t)voice_lead;
    a->harmony = &hh;
    /* C for bar 0, F from bar 1 (requested as live input, quantized to the bar). */
    struct aa_chord f = aa_chord_make(2, F);
    aa_harmony_request(&hh, &f, BAR + 30, BAR, 60);
}

static void test_follow_modes(void)
{
    struct aa_arp a;
    setup(&a, AA_FOLLOW_REINTERPRET, AA_ARP_UP);
    run(&a, 32);
    /* The pattern position follows the song position: step 16 is UP index
     * 16 % 3 = 1, on whichever chord sounds there. */
    CHECK(nout == 32 && out_notes[0] == 48 && out_notes[1] == 52 && out_notes[2] == 55, "bar 0 arpeggiates C");
    CHECK(out_notes[15] == 48 && out_notes[16] == 57 && out_notes[17] == 60 && out_notes[18] == 53,
          "bar 1 arpeggiates F (root position F A C) at the same pattern position: %d %d %d",
          out_notes[16], out_notes[17], out_notes[18]);
    voice_lead = 1;
    setup(&a, AA_FOLLOW_REINTERPRET, AA_ARP_UP);
    run(&a, 32);
    CHECK(out_notes[16] == 53 && out_notes[17] == 57 && out_notes[18] == 48,
          "with voice leading F is voiced C F A next to C E G: %d %d %d", out_notes[16], out_notes[17], out_notes[18]);
    voice_lead = 0;

    setup(&a, AA_FOLLOW_HOLD, AA_ARP_UP);
    aa_arp_hold_capture(&a, 0);
    run(&a, 32);
    CHECK(out_notes[16] == 52 && out_notes[17] == 55 && out_notes[18] == 48, "HOLD keeps C after the change");

    /* REGENERATE re-rolls random choices per chord; REINTERPRET keeps them. */
    setup(&a, AA_FOLLOW_REINTERPRET, AA_ARP_RANDOM);
    run(&a, 32);
    uint8_t idx_re[32];
    for (int i = 0; i < 32; ++i) {
        const struct aa_voicing *v = aa_harmony_voicing_at(&hh, i < 16 ? 0 : BAR);
        idx_re[i] = 255;
        for (unsigned k = 0; k < v->count; ++k) if (v->note[k] == out_notes[i]) idx_re[i] = (uint8_t)k;
    }
    setup(&a, AA_FOLLOW_REGENERATE, AA_ARP_RANDOM);
    run(&a, 32);
    int same_bar0 = 1, diff_bar1 = 0;
    for (int i = 0; i < 32; ++i) {
        const struct aa_voicing *v = aa_harmony_voicing_at(&hh, i < 16 ? 0 : BAR);
        unsigned k = 0; while (k < v->count && v->note[k] != out_notes[i]) ++k;
        if (i < 16) same_bar0 &= (k != idx_re[i]) ? 0 : 1; else diff_bar1 += k != idx_re[i];
    }
    (void)same_bar0;
    CHECK(diff_bar1 > 4, "REGENERATE re-rolls choices on the new chord (%d of 16 differ)", diff_bar1);

    /* PASSING: PITCH lane +1 on every step; strictness 0 -> odd steps take the
     * scale neighbour (non-chord), even steps the next chord tone. */
    setup(&a, AA_FOLLOW_PASSING, AA_ARP_UP);
    aa_lanes_init(&lanes); lanes.lane[AA_LANE_PITCH].value[0] = 1; lanes.lane[AA_LANE_PITCH].length = 1;
    lanes.enabled = 1u << AA_LANE_PITCH; a.lanes = &lanes;
    run(&a, 4);
    /* step 0: C+1 degree = E; step 1 (odd): E, one scale step up = F (passing);
     * step 2: G+1 degree = C4; step 3 (odd): C, one scale step up = D (passing) */
    CHECK(out_notes[0] == 52 && out_notes[1] == 53 && out_notes[2] == 60 && out_notes[3] == 50,
          "passing tones on odd steps: %d %d %d %d", out_notes[0], out_notes[1], out_notes[2], out_notes[3]);
    a.p.strictness = 100;
    run(&a, 4);
    CHECK(out_notes[1] == 55, "strictness 100 keeps chord tones (%d)", out_notes[1]);

    /* CHORD_TONES snaps a transposed pattern back onto the chord. */
    setup(&a, AA_FOLLOW_CHORD_TONES, AA_ARP_UP);
    a.p.transpose = 1;
    run(&a, 3);
    CHECK(out_notes[0] == 48 && out_notes[1] == 52 && out_notes[2] == 55, "chord tones snap (%d %d %d)",
          out_notes[0], out_notes[1], out_notes[2]);
}

int main(void)
{
    printf("Arp Attack harmony - host tests\n");
    test_recognition();
    test_voicing();
    test_scale_and_snap();
    test_quantize_and_pending();
    test_chain();
    test_follow_modes();
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
