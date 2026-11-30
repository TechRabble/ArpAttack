/* SPDX-License-Identifier: GPL-3.0-only
 * Host tests for humanization: fixed vs evolving, bounds, locks, accents,
 * profiles, and that the master clock is never affected. */
#include "aa_engine.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

static int failures, checks;
#define CHECK(cond, ...) do { ++checks; if (!(cond)) { ++failures; \
    printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define HZ AA_HW_HZ
#define STEP 3000000LL                 /* 1/16 at 120 BPM */
#define MS(x) ((int64_t)((x) * HZ / 1000))

static struct aa_sched sched;
static int64_t on_t[4096]; static uint8_t on_v[4096]; static int64_t off_t[4096]; static int non;

static void run(struct aa_arp *a, int steps, uint32_t mbpm)
{
    struct aa_timebase tb; struct aa_event e;
    aa_timebase_init(&tb, HZ, mbpm, 0, 0);
    aa_sched_init(&sched); non = 0;
    int64_t end = aa_timebase_hw(&tb, (int64_t)steps * a->step_len);
    int64_t open[128]; for (int i = 0; i < 128; ++i) open[i] = -1;
    for (int64_t now = 0; now < end + HZ; now += HZ / 40) {
        int64_t h = now + HZ / 40;
        if (a->next_mt < (int64_t)steps * a->step_len) aa_arp_generate(a, &tb, h, &sched);
        while (aa_sched_pop(&sched, &e) == 0) {
            if ((e.msg[0] & 0xf0) == 0x90 && e.msg[2] && non < 4096) { on_t[non] = e.hw; on_v[non] = e.msg[2]; open[e.msg[1]] = non; ++non; }
            else if ((e.msg[0] & 0xf0) == 0x80 && open[e.msg[1]] >= 0) { off_t[open[e.msg[1]]] = e.hw; open[e.msg[1]] = -1; }
        }
    }
}

static struct aa_humanize hz;
static void setup(struct aa_arp *a, unsigned rate)
{
    struct aa_arp_params p; memset(&p, 0, sizeof p);
    p.algo = AA_ARP_UP; p.rate = (uint8_t)rate; p.octaves = 1; p.gate_pct = 50; p.velocity = 90; p.ports = 1; p.seed = 3;
    aa_arp_init(a, &p);
    aa_arp_key(a, 60, 1);
    memset(&hz, 0, sizeof hz);
    hz.seed = 1234; hz.cycle = 16; hz.chance = 100;
    a->human = &hz;
}

static void test_straight_is_exact(void)
{
    struct aa_arp a;
    setup(&a, AA_RATE_1_16);
    aa_humanize_profile(&hz, AA_PROFILE_STRAIGHT, 1);
    run(&a, 64, 120000);
    int ok = non == 64;
    for (int i = 0; i < non; ++i) ok &= on_t[i] == i * STEP && on_v[i] == 90 && off_t[i] == i * STEP + STEP / 2;
    CHECK(ok, "STRAIGHT is bit-exact (%d notes)", non);
}

static void test_fixed_repeats_evolving_varies(void)
{
    struct aa_arp a;
    setup(&a, AA_RATE_1_16);
    hz.time_ms10 = 100; hz.velocity = 20; hz.gate_pct = 30; hz.mode = AA_HUMAN_FIXED;
    run(&a, 16 * 8, 120000);
    int repeat = 1, nonzero = 0;
    for (int i = 16; i < non; ++i) {
        repeat &= (on_t[i] - i * STEP) == (on_t[i - 16] - (i - 16) * STEP) && on_v[i] == on_v[i - 16] &&
                  (off_t[i] - on_t[i]) == (off_t[i - 16] - on_t[i - 16]);
        nonzero += on_t[i] != i * STEP;
    }
    CHECK(non == 128 && repeat && nonzero > 60, "FIXED: identical every 16-step cycle, and actually varied (%d moved)", nonzero);

    hz.mode = AA_HUMAN_EVOLVING;
    aa_arp_reset(&a, 0);
    run(&a, 16 * 8, 120000);
    int differ = 0;
    for (int i = 16; i < non; ++i) differ += (on_t[i] - i * STEP) != (on_t[i - 16] - (i - 16) * STEP);
    CHECK(differ > 80, "EVOLVING: successive cycles differ (%d of 112)", differ);
    /* Still position-addressed: resuming at step 64 reproduces the same notes. */
    int64_t saved[128]; uint8_t savedv[128];
    memcpy(saved, on_t, sizeof saved); memcpy(savedv, on_v, sizeof savedv);
    struct aa_timebase tb; aa_timebase_init(&tb, HZ, 120000, 0, 0);
    aa_arp_reset(&a, 64 * 240); aa_sched_init(&sched);
    aa_arp_generate(&a, &tb, 80 * STEP, &sched);
    struct aa_event e; int k = 64, same = 1;
    while (aa_sched_pop(&sched, &e) == 0)
        if ((e.msg[0] & 0xf0) == 0x90) { same &= e.hw == saved[k] && e.msg[2] == savedv[k]; ++k; }
    CHECK(same && k > 70, "EVOLVING resumes identically at step 64");
}

static void test_bounds_bias_and_order(void)
{
    struct aa_arp a;
    setup(&a, AA_RATE_1_16);
    hz.time_ms10 = 100; hz.bias_ms10 = 30; hz.velocity = 10; hz.mode = AA_HUMAN_EVOLVING;
    run(&a, 2000, 120000);
    double sum = 0; int64_t lo = 0, hi = 0; int vel_ok = 1;
    for (int i = 0; i < non; ++i) {
        int64_t d = on_t[i] - i * STEP; sum += (double)d;
        if (d < lo) lo = d;
        if (d > hi) hi = d;
        vel_ok &= on_v[i] >= 80 && on_v[i] <= 100;
    }
    double mean_ms = sum / non * 1000.0 / HZ;
    printf("  +/-10 ms, +3 ms late bias: mean %.2f ms, range %.2f..%.2f ms\n", mean_ms, lo * 1000.0 / HZ, hi * 1000.0 / HZ);
    CHECK(lo >= -MS(7.0) - 2 * HZ / 2000 && hi <= MS(13.0) + HZ / 1000, "timing inside bias +/- deviation");
    CHECK(fabs(mean_ms - 3.0) < 0.5, "mean displacement equals the late bias (%.2f ms)", mean_ms);
    CHECK(vel_ok, "velocity within +/-10");

    /* Extreme humanize at 1/64 and 300 BPM (12.5 ms steps): order never swaps,
     * early never exceeds 45% of a step. */
    setup(&a, AA_RATE_1_64);
    hz.time_ms10 = 500; hz.mode = AA_HUMAN_EVOLVING;
    run(&a, 2000, 300000);
    int64_t step = HZ * 60 / 300 / 16;
    int ordered = 1, early_ok = 1;
    for (int i = 0; i < non; ++i) {
        if (i && on_t[i] < on_t[i - 1]) ordered = 0;
        if (on_t[i] - i * step < -(step * 45 / 100) - 1) early_ok = 0;
    }
    /* The harness stops at a horizon, so an early-humanized step 2001 can slip in. */
    CHECK(non >= 2000 && ordered && early_ok, "no reordering or excess early displacement at 1/64, 300 BPM (n=%d ordered=%d early_ok=%d)",
          non, ordered, early_ok);

    /* At slow tempo the early limit is the 25 ms lookahead. */
    setup(&a, AA_RATE_1_4);
    hz.time_ms10 = 500; hz.bias_ms10 = -250; hz.mode = AA_HUMAN_EVOLVING;
    run(&a, 300, 40000);
    int64_t beat = HZ * 60 / 40, worst = 0;
    for (int i = 0; i < non; ++i) if (on_t[i] - i * beat < worst) worst = on_t[i] - i * beat;
    CHECK(worst >= -MS(25.0) - HZ / 1000, "early limited to 25 ms (%.2f ms)", worst * 1000.0 / HZ);
}

static void test_locks_chance_accents(void)
{
    struct aa_arp a;
    setup(&a, AA_RATE_1_16);
    hz.time_ms10 = 100; hz.velocity = 20; hz.mode = AA_HUMAN_EVOLVING;
    hz.lock_mask = (1u << 0) | (1u << 4) | (1u << 8) | (1u << 12);      /* every beat */
    run(&a, 256, 120000);
    int locked_exact = 1, others_moved = 0;
    for (int i = 0; i < non; ++i) {
        if (i % 4 == 0) locked_exact &= on_t[i] == i * STEP && on_v[i] == 90;
        else others_moved += on_t[i] != i * STEP;
    }
    CHECK(locked_exact && others_moved > 150, "locked steps stay exact, others vary (%d)", others_moved);

    setup(&a, AA_RATE_1_16);
    hz.time_ms10 = 100; hz.mode = AA_HUMAN_EVOLVING; hz.chance = 25;
    run(&a, 1000, 120000);
    int moved = 0;
    for (int i = 0; i < non; ++i) moved += on_t[i] != i * STEP;
    CHECK(moved > 180 && moved < 320, "25%% chance humanizes about a quarter (%d/1000)", moved);

    setup(&a, AA_RATE_1_16);
    hz.accent_downbeat = 20; hz.accent_beat = 10; hz.accent_offbeat = -10; hz.chance = 0;
    run(&a, 16, 120000);
    CHECK(on_v[0] == 110 && on_v[4] == 100 && on_v[1] == 80 && on_v[8] == 100 && on_t[1] == STEP,
          "bar-position accents: %d %d %d", on_v[0], on_v[4], on_v[1]);
}

static int clocks, bad_clock; static int64_t last_clock, now_;
static int send_clock(void *ctx, unsigned port, const uint8_t *m, uint8_t len)
{
    (void)ctx; (void)port; (void)len;
    if (m[0] == 0xf8) {
        if (last_clock >= 0) { int64_t d = now_ - last_clock - HZ / 48; if (d < 0) d = -d; if (d > HZ / 10000) ++bad_clock; }
        last_clock = now_; ++clocks;
    }
    return 0;
}

static void test_profiles_and_clock(void)
{
    struct aa_humanize h;
    CHECK(aa_humanize_profile(&h, AA_PROFILE_JAZZ, 1) == 25 && h.mode == AA_HUMAN_EVOLVING && h.bias_ms10 > 0, "JAZZ: swing, late, evolving");
    CHECK(aa_humanize_profile(&h, AA_PROFILE_MECHANICAL, 1) == 0 && h.mode == AA_HUMAN_FIXED && h.cycle == 4, "MECHANICAL: fixed 4-step");
    aa_humanize_profile(&h, AA_PROFILE_LOOSE, 1);
    h.velocity = 33;
    CHECK(aa_humanize_profile(&h, AA_PROFILE_CUSTOM, 1) == 0 && h.velocity == 33 && h.profile == AA_PROFILE_CUSTOM, "CUSTOM keeps edits");

    /* Engine with ORGANIC on all tracks: the MIDI clock is untouched. */
    static struct aa_engine e;
    aa_engine_init(&e, HZ, 120000);
    for (unsigned t = 0; t < AA_TRACKS; ++t) aa_engine_humanize_profile(&e, t, AA_PROFILE_ORGANIC);
    aa_engine_humanize_profile(&e, 0, AA_PROFILE_JAZZ);
    CHECK(e.track[0].arp.p.swing == 25, "profile applies its swing to the track");
    clocks = bad_clock = 0; last_clock = -1;
    aa_engine_start(&e, 0, HZ / 100);
    for (now_ = 0; now_ < 30LL * HZ; now_ += HZ / 10000) aa_engine_process(&e, now_, send_clock, NULL);
    CHECK(clocks >= 24 * 59 && bad_clock == 0, "clock exact with every track humanized (%d clocks, %d off)", clocks, bad_clock);
    CHECK(e.stats.max_late <= HZ / 10000 && e.ledger.stray_offs == 0, "humanized notes dispatched on time");
}

int main(void)
{
    printf("Arp Attack humanize - host tests\n");
    test_straight_is_exact();
    test_fixed_repeats_evolving_varies();
    test_bounds_bias_and_order();
    test_locks_chance_accents();
    test_profiles_and_clock();
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
