/* SPDX-License-Identifier: GPL-3.0-only
 * Host tests for the generative layer: Euclidean rhythms, density, lane
 * mutation (ghost original, locks, generations, freeze), lane GENERATE, and
 * A/B morph (including a live morph sweep through the engine). */
#include "aa_engine.h"
#include <stdio.h>
#include <string.h>

static int failures, checks;
#define CHECK(cond, ...) do { ++checks; if (!(cond)) { ++failures; \
    printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define HZ AA_HW_HZ
#define STEP 3000000LL

static struct aa_sched sched;
static int64_t on_t[4096]; static uint8_t on_n[4096]; static int non;
static void run(struct aa_arp *a, int steps)
{
    struct aa_timebase tb; struct aa_event e;
    aa_timebase_init(&tb, HZ, 120000, 0, 0);
    aa_sched_init(&sched); non = 0; aa_arp_reset(a, 0);
    /* Generate in 25 ms windows and drain, as the engine does (the queue holds 512). */
    for (int64_t h = HZ / 40; h < STEP * steps + HZ / 40; h += HZ / 40) {
        aa_arp_generate(a, &tb, h < STEP * steps ? h : STEP * steps, &sched);
        while (aa_sched_pop(&sched, &e) == 0)
            if ((e.msg[0] & 0xf0) == 0x90 && e.msg[2] && non < 4096) { on_t[non] = e.hw; on_n[non] = e.msg[1]; ++non; }
    }
}
static void setup(struct aa_arp *a)
{
    struct aa_arp_params p; memset(&p, 0, sizeof p);
    p.algo = AA_ARP_UP; p.rate = AA_RATE_1_16; p.octaves = 1; p.gate_pct = 50; p.velocity = 90; p.ports = 1; p.seed = 11;
    aa_arp_init(a, &p);
    aa_arp_key(a, 60, 1); aa_arp_key(a, 64, 1); aa_arp_key(a, 67, 1);
}

static void test_euclid_density(void)
{
    int hits[8], n = 0;
    for (int i = 0; i < 8; ++i) if (aa_euclid(3, 8, 0, i)) hits[n++] = i;
    CHECK(n == 3 && hits[0] == 0 && hits[1] == 3 && hits[2] == 6, "E(3,8) = x..x..x.");
    int c5 = 0; for (int i = 0; i < 8; ++i) c5 += aa_euclid(5, 8, 0, i);
    CHECK(c5 == 5 && aa_euclid(5, 8, 0, 0), "E(5,8) has 5 hits starting on 1");
    CHECK(aa_euclid(3, 8, 1, 1) && !aa_euclid(3, 8, 1, 0) && aa_euclid(3, 8, 1, 4), "rotation shifts the pattern");
    CHECK(aa_euclid(0, 0, 0, 5) && !aa_euclid(0, 8, 0, 0) && aa_euclid(8, 8, 0, 3), "edge cases");

    struct aa_arp a;
    setup(&a);
    a.p.euclid_k = 3; a.p.euclid_n = 8;
    run(&a, 64);
    int ok = non == 24;
    for (int i = 0; i < non; ++i) { int64_t s = on_t[i] / STEP; ok &= (s % 8 == 0 || s % 8 == 3 || s % 8 == 6); }
    CHECK(ok, "arp with E(3,8): 24 notes on steps 0,3,6 of each 8 (%d)", non);
    /* Pitch follows the step position, not the hit count (position-addressed). */
    /* Hits fall on steps 0,3,6,8,11,...: UP over 3 notes gives step%3 -> C C C G G */
    CHECK(on_n[1] == 60 && on_n[2] == 60 && on_n[3] == 67 && on_n[4] == 67,
          "pitch from step index, not hit count (%d %d %d %d)", on_n[1], on_n[2], on_n[3], on_n[4]);

    setup(&a); a.p.density = 50;
    run(&a, 1000);
    int half = non;
    CHECK(half > 430 && half < 570, "density 50%% keeps about half (%d/1000)", half);
    run(&a, 1000);
    CHECK(non == half, "density decisions are deterministic");
    a.p.density = 100; run(&a, 100);
    CHECK(non == 100, "density 100%% keeps all");
}

static void test_mutation(void)
{
    static struct aa_lanes l;
    aa_lanes_init(&l);
    for (int i = 0; i < 16; ++i) { l.lane[AA_LANE_PITCH].value[i] = (int8_t)(i % 4); l.lane[AA_LANE_VELOCITY].value[i] = 10; }
    l.lane[AA_LANE_VELOCITY].value[0] = AA_VEL_ACCENT;
    l.lane[AA_LANE_PITCH].length = 16; l.lane[AA_LANE_VELOCITY].length = 16;
    l.enabled = (1u << AA_LANE_PITCH) | (1u << AA_LANE_VELOCITY);
    l.mut.mask = (1u << AA_LANE_PITCH) | (1u << AA_LANE_VELOCITY);
    l.mut.depth = 25; l.mut.seed = 42;
    l.lane[AA_LANE_PITCH].lock_mask[0] = 0x11;          /* steps 0 and 4 protected */

    int gen0_same = 1;
    for (int n = 0; n < 16; ++n) gen0_same &= aa_lane_value(&l, AA_LANE_PITCH, n, 0) == l.lane[AA_LANE_PITCH].value[n];
    CHECK(gen0_same, "generation 0 plays the original");

    int changed = 0, locked_ok = 1, in_range = 1, accent_kept = 1;
    for (int g = 1; g <= 40; ++g)
        for (int i = 0; i < 16; ++i) {
            int n = g * 16 + i;
            int v = aa_lane_value(&l, AA_LANE_PITCH, n, 0);
            if (v != l.lane[AA_LANE_PITCH].value[i]) ++changed;
            if ((i == 0 || i == 4) && v != l.lane[AA_LANE_PITCH].value[i]) locked_ok = 0;
            if (v < -32 || v > 32 || v - l.lane[AA_LANE_PITCH].value[i] > 2 || v - l.lane[AA_LANE_PITCH].value[i] < -2) in_range = 0;
            if (aa_lane_value(&l, AA_LANE_VELOCITY, n, 0) == AA_VEL_ACCENT) { if (i) in_range = 0; }
            else if (i == 0) accent_kept = 0;
        }
    /* 14 unlocked steps x 40 generations x 25% = 140 expected. */
    CHECK(changed > 100 && changed < 180, "depth 25%% changes about a quarter of unlocked steps (%d/560)", changed);
    CHECK(locked_ok, "locked steps never mutate");
    CHECK(in_range, "changes are small (+/-2 degrees) and in range");
    CHECK(accent_kept, "special values (accent) are structural and never mutated");

    /* Same generation, same values; different generations differ. */
    int same = 1, diff = 0;
    for (int i = 0; i < 16; ++i) {
        same &= aa_lane_value(&l, AA_LANE_PITCH, 5 * 16 + i, 0) == aa_lane_value(&l, AA_LANE_PITCH, 5 * 16 + i, 0);
        diff += aa_lane_value(&l, AA_LANE_PITCH, 5 * 16 + i, 0) != aa_lane_value(&l, AA_LANE_PITCH, 6 * 16 + i, 0);
    }
    CHECK(same && diff > 0, "deterministic per generation, varies between generations");

    l.mut.every = 2;
    int pair_same = 1;
    for (int i = 0; i < 16; ++i) pair_same &= aa_lane_value(&l, AA_LANE_PITCH, 2 * 16 + i, 0) == aa_lane_value(&l, AA_LANE_PITCH, 3 * 16 + i, 0);
    CHECK(pair_same && aa_lanes_generation(&l, 3 * 16) == 1, "every = 2: one generation lasts two passes");

    l.mut.frozen = 1; l.mut.freeze_gen = 7;
    int frozen = 1;
    for (int i = 0; i < 16; ++i) frozen &= aa_lane_value(&l, AA_LANE_PITCH, 100 * 16 + i, 0) == aa_lane_value(&l, AA_LANE_PITCH, 3 * 16 + i, 0);
    CHECK(frozen, "freeze holds one generation everywhere");
    l.mut.frozen = 0; l.mut.depth = 0;
    int undo = 1;
    for (int i = 0; i < 16; ++i) undo &= aa_lane_value(&l, AA_LANE_PITCH, 50 * 16 + i, 0) == l.lane[AA_LANE_PITCH].value[i];
    CHECK(undo, "depth 0 returns to the ghost original");
    int vel_untouched = 1;
    l.mut.depth = 100; l.mut.mask = 1u << AA_LANE_PITCH;
    for (int i = 1; i < 16; ++i) vel_untouched &= aa_lane_value(&l, AA_LANE_VELOCITY, 9 * 16 + i, 0) == 10;
    CHECK(vel_untouched, "lanes outside the mask never change");
}

static void test_generate(void)
{
    struct aa_lane a, b, flat;
    aa_lane_clear(&a); aa_lane_clear(&b); aa_lane_clear(&flat);
    aa_lane_generate(&flat, AA_LANE_PITCH, 16, 5, 0);
    int is_flat = 1; for (int i = 0; i < 16; ++i) is_flat &= flat.value[i] == 0;
    CHECK(is_flat && flat.length == 16, "stray 0 gives the flat baseline");
    aa_lane_generate(&a, AA_LANE_PITCH, 16, 5, 60);
    aa_lane_generate(&b, AA_LANE_PITCH, 16, 5, 60);
    CHECK(!memcmp(a.value, b.value, 16), "same seed, same pattern");
    aa_lane_generate(&b, AA_LANE_PITCH, 16, 6, 60);
    CHECK(memcmp(a.value, b.value, 16) != 0, "different seed, different pattern");
    int small = 1, moved = 0;
    for (int i = 0; i < 16; ++i) { small &= a.value[i] >= -6 && a.value[i] <= 6; moved += a.value[i] != 0; }
    CHECK(small && moved >= 4, "pitch walk stays near the root (%d steps moved)", moved);
    int ok = 1;
    for (unsigned t = 0; t < AA_LANES; ++t) for (uint32_t s = 0; s < 50; ++s) {
        struct aa_lane x; aa_lane_clear(&x);
        aa_lane_generate(&x, t, 32, s, 100);
        for (int i = 0; i < 32; ++i) {
            int v = x.value[i];
            int special = (t == AA_LANE_VELOCITY && v == AA_VEL_ACCENT) || (t == AA_LANE_GATE && v == AA_GATE_TIE);
            if (special) continue;
            if ((t == AA_LANE_OCTAVE && (v < -4 || v > 4)) || (t == AA_LANE_PROB && (v < 0 || v > 100)) ||
                (t == AA_LANE_RATCHET && (v < 0 || v > 7)) || (t == AA_LANE_DELAY && (v < -48 || v > 48))) ok = 0;
        }
    }
    CHECK(ok, "generated values stay inside every lane type's range");
    struct aa_lane lk; aa_lane_clear(&lk);
    lk.value[3] = 9; lk.lock_mask[0] = 1u << 3;
    aa_lane_generate(&lk, AA_LANE_PITCH, 16, 77, 100);
    CHECK(lk.value[3] == 9, "generate keeps locked steps");
}

static void test_morph(void)
{
    static struct aa_lanes A, B, M;
    aa_lanes_init(&A); aa_lanes_init(&B);
    for (int i = 0; i < 16; ++i) { A.lane[AA_LANE_VELOCITY].value[i] = -40; B.lane[AA_LANE_VELOCITY].value[i] = 40; }
    for (int i = 0; i < 16; ++i) B.lane[AA_LANE_GATE].value[i] = (i % 2) ? AA_GATE_TIE : 0;
    A.enabled = 1u << AA_LANE_VELOCITY; B.enabled = (1u << AA_LANE_VELOCITY) | (1u << AA_LANE_GATE);
    aa_lanes_morph(&A, &B, 0, 9, &M);
    CHECK(M.lane[AA_LANE_VELOCITY].value[5] == -40 && M.lane[AA_LANE_GATE].value[1] == 0, "t=0 is A");
    aa_lanes_morph(&A, &B, 255, 9, &M);
    CHECK(M.lane[AA_LANE_VELOCITY].value[5] == 40 && M.lane[AA_LANE_GATE].value[1] == AA_GATE_TIE, "t=255 is B");
    aa_lanes_morph(&A, &B, 128, 9, &M);
    CHECK(M.lane[AA_LANE_VELOCITY].value[5] >= -1 && M.lane[AA_LANE_VELOCITY].value[5] <= 1, "t=128 interpolates numbers (%d)", M.lane[AA_LANE_VELOCITY].value[5]);
    int prev = 0, monotonic = 1;
    for (unsigned t = 0; t <= 255; t += 5) {
        aa_lanes_morph(&A, &B, t, 9, &M);
        int ties = 0; for (int i = 0; i < 16; ++i) ties += M.lane[AA_LANE_GATE].value[i] == AA_GATE_TIE;
        if (ties < prev) monotonic = 0;
        prev = ties;
    }
    CHECK(monotonic && prev == 8, "ties appear one by one in a stable order as t rises");
}

static int stray_count, sent_total;
static int send_cnt(void *ctx, unsigned port, const uint8_t *m, uint8_t len) { (void)ctx; (void)port; (void)m; (void)len; ++sent_total; return 0; }

static void test_live_morph_engine(void)
{
    static struct aa_engine e;
    aa_engine_init(&e, HZ, 120000);
    struct aa_track *t = &e.track[0];
    aa_lane_generate(&t->lanes.lane[AA_LANE_PITCH], AA_LANE_PITCH, 8, 1, 30);
    aa_lane_generate(&t->lanes_b.lane[AA_LANE_PITCH], AA_LANE_PITCH, 12, 2, 90);
    aa_lane_generate(&t->lanes_b.lane[AA_LANE_GATE], AA_LANE_GATE, 16, 3, 90);
    aa_lane_generate(&t->lanes_b.lane[AA_LANE_RATCHET], AA_LANE_RATCHET, 5, 4, 100);
    t->lanes.enabled = 1u << AA_LANE_PITCH;
    t->lanes_b.enabled = (1u << AA_LANE_PITCH) | (1u << AA_LANE_GATE) | (1u << AA_LANE_RATCHET);
    t->lanes.mut.mask = 1u << AA_LANE_PITCH; t->lanes.mut.depth = 30; t->lanes.mut.seed = 5;
    aa_engine_morph_begin(&e, 0);
    t->p_b = t->p_a; t->p_b.density = 60; t->p_b.swing = 30;
    aa_engine_start(&e, 0, HZ / 100);
    int64_t now;
    for (now = 0; now < 40LL * HZ; now += HZ / 10000) {
        if (now % (HZ / 10) == 0) aa_engine_morph(&e, 0, (unsigned)((now / (HZ / 10)) % 512 < 256 ? (now / (HZ / 10)) % 256 : 255 - (now / (HZ / 10)) % 256));
        aa_engine_process(&e, now, send_cnt, NULL);
    }
    stray_count = (int)e.ledger.stray_offs;
    unsigned sounding = aa_ledger_sounding(&e.ledger, 0);
    aa_engine_stop(&e, send_cnt, NULL);
    CHECK(stray_count == 0 && e.stats.max_late <= HZ / 10000 && sounding < 16 && aa_ledger_sounding(&e.ledger, 0) == 0,
          "40 s live morph sweep with mutation: no stray offs, on time, all released (%d sent)", sent_total);
}

int main(void)
{
    printf("Arp Attack generative - host tests\n");
    test_euclid_density();
    test_mutation();
    test_generate();
    test_morph();
    test_live_morph_engine();
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
