/* SPDX-License-Identifier: GPL-3.0-only
 * Host tests for the 4-track engine: shared clock and harmony, track
 * interactions, transport, and the full dispatch path in simulated time. */
#include "aa_engine.h"
#include <stdio.h>
#include <string.h>

static int failures, checks;
#define CHECK(cond, ...) do { ++checks; if (!(cond)) { ++failures; \
    printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define HZ AA_HW_HZ
#define TICK (HZ / 10000)                /* 100 us dispatcher wake */
#define BEAT (HZ / 2)                    /* 120 BPM */
#define BAR  (4 * BEAT)

struct msg { int64_t t; uint8_t port, len, m[3]; };
static struct msg log_[40000];
static int nlog;
static int64_t now_;
static int sendfn(void *ctx, unsigned port, const uint8_t *m, uint8_t len)
{
    (void)ctx;
    if (nlog < 40000) { log_[nlog].t = now_; log_[nlog].port = (uint8_t)port; log_[nlog].len = len; memcpy(log_[nlog].m, m, len); ++nlog; }
    return 0;
}
static struct aa_engine eng;
static void run_until(int64_t until) { for (; now_ < until; now_ += TICK) aa_engine_process(&eng, now_, sendfn, NULL); }
static int is_on(const struct msg *x) { return (x->m[0] & 0xf0) == 0x90 && x->m[2]; }
static int count_on(unsigned ch, int64_t from, int64_t to)
{
    int n = 0;
    for (int i = 0; i < nlog; ++i) if (is_on(&log_[i]) && (unsigned)(log_[i].m[0] & 15) == ch && log_[i].t >= from && log_[i].t < to) ++n;
    return n;
}
static int64_t preroll = HZ / 100;    /* 10 ms */

static void band_setup(void)
{
    aa_engine_init(&eng, HZ, 120000);
    nlog = 0; now_ = 0;
    struct aa_arp_params p;
    /* Track 0: UP eighths over the harmony. */
    p = eng.track[0].arp.p; p.rate = AA_RATE_1_8; aa_arp_set_params(&eng.track[0].arp, &p);
    /* Track 1: chord stabs on quarters. */
    p = eng.track[1].arp.p; p.algo = AA_ARP_CHORD; p.rate = AA_RATE_1_4; aa_arp_set_params(&eng.track[1].arp, &p);
    /* Track 2: bass line from the chord root, PITCH lane root-root-fifth-third. */
    p = eng.track[2].arp.p; p.algo = AA_ARP_LANE; p.rate = AA_RATE_1_4; p.source = AA_SRC_BASS;
    aa_arp_set_params(&eng.track[2].arp, &p);
    struct aa_lanes *l = &eng.track[2].lanes;
    l->lane[AA_LANE_PITCH].value[2] = 2; l->lane[AA_LANE_PITCH].value[3] = 1; l->lane[AA_LANE_PITCH].length = 4;
    l->enabled = 1u << AA_LANE_PITCH;
    /* Track 3: canon of track 0, two eighths later, an octave up. */
    p = eng.track[3].arp.p; p.rate = AA_RATE_1_8; p.source = AA_SRC_MIRROR; p.mirror_delay = 2; p.transpose = 12;
    aa_arp_set_params(&eng.track[3].arp, &p);
    eng.track[3].arp.mirror = &eng.track[0].arp;
}

static void test_band(void)
{
    band_setup();
    aa_engine_start(&eng, 0, preroll);
    /* Change to F major via keys 50 ms before bar 2: quantized onto bar 2. */
    run_until(preroll + 2 * BAR - HZ / 20);
    aa_engine_key(&eng, now_, 53, 1); aa_engine_key(&eng, now_, 57, 1); aa_engine_key(&eng, now_, 60, 1);
    aa_engine_key(&eng, now_ + 1, 53, 0); aa_engine_key(&eng, now_ + 1, 57, 0); aa_engine_key(&eng, now_ + 1, 60, 0);
    aa_engine_set_tempo(&eng, 120000);
    run_until(preroll + 60LL * HZ);

    /* Transport first: Start at the preroll, before any clock or note. */
    CHECK(nlog > 0 && log_[0].m[0] == 0xfa && log_[0].t == preroll, "Start first, at preroll (%02x @%lld)", log_[0].m[0], (long long)log_[0].t);
    int clocks = 0; int64_t worst = 0, prev = -1;
    for (int i = 0; i < nlog; ++i) if (log_[i].m[0] == 0xf8) {
        if (prev >= 0) { int64_t d = log_[i].t - prev - BEAT / 24; if (d < 0) d = -d; if (d > worst) worst = d; }
        prev = log_[i].t; ++clocks;
    }
    CHECK(clocks == 24 * 120, "2880 clocks in 60 s (%d)", clocks);
    CHECK(worst <= TICK, "clock interval within one 100 us wake (%lld ticks)", (long long)worst);
    int64_t end = preroll + 60LL * HZ;
    int c0 = count_on(0, 0, end), c1 = count_on(1, 0, end), c2 = count_on(2, 0, end), c3 = count_on(3, 0, end);
    CHECK(c0 == 240 && c1 == 360 && c2 == 120 && c3 == 238, "per-track note counts %d %d %d %d", c0, c1, c2, c3);

    /* Shared harmony: before bar 2 everything is C major, from bar 2 F major. */
    int wrong = 0, bass_bad = 0;
    for (int i = 0; i < nlog; ++i) {
        if (!is_on(&log_[i])) continue;
        unsigned ch = log_[i].m[0] & 15, pc = log_[i].m[1] % 12;
        int after = log_[i].t >= preroll + 2 * BAR;
        unsigned mask = after ? (1u << 5 | 1u << 9 | 1u << 0) : (1u << 0 | 1u << 4 | 1u << 7);
        if (ch == 3) {   /* canon lags two eighths: judge by the source's time */
            after = log_[i].t - BEAT >= preroll + 2 * BAR;
            mask = after ? (1u << 5 | 1u << 9 | 1u << 0) : (1u << 0 | 1u << 4 | 1u << 7);
        }
        if (!(mask & (1u << pc))) ++wrong;
        if (ch == 2 && (log_[i].m[1] < 36 || log_[i].m[1] > 48)) ++bass_bad;
    }
    CHECK(wrong == 0, "every track follows the same chord change at bar 2 (%d wrong notes)", wrong);
    /* Bass pattern on F: F F C A (root, root, fifth, third) in octave 2. */
    uint8_t bass[8]; int nb = 0;
    for (int i = 0; i < nlog && nb < 4; ++i) if (is_on(&log_[i]) && (log_[i].m[0] & 15) == 2 && log_[i].t >= preroll + 2 * BAR) bass[nb++] = log_[i].m[1];
    CHECK(nb == 4 && bass[0] == 41 && bass[1] == 41 && bass[2] == 48 && bass[3] == 45 && !bass_bad,
          "bass line from the root: %d %d %d %d", bass[0], bass[1], bass[2], bass[3]);
    /* Canon: track 3 note k == track 0 note k-2 + 12, two eighths later. */
    uint8_t n0[300], n3[300]; int64_t t0[300], t3[300]; int k0 = 0, k3 = 0;
    for (int i = 0; i < nlog; ++i) if (is_on(&log_[i])) {
        unsigned ch = log_[i].m[0] & 15;
        if (ch == 0 && k0 < 300) { n0[k0] = log_[i].m[1]; t0[k0++] = log_[i].t; }
        if (ch == 3 && k3 < 300) { n3[k3] = log_[i].m[1]; t3[k3++] = log_[i].t; }
    }
    int canon_bad = 0;
    for (int k = 0; k < k3 && k < k0; ++k) if (n3[k] != n0[k] + 12 || t3[k] != t0[k] + BEAT) ++canon_bad;
    CHECK(k3 > 200 && canon_bad == 0, "canon follows track 0 exactly (%d mismatches)", canon_bad);
    CHECK(eng.stats.max_late <= TICK && eng.sched.overflow == 0 && eng.ledger.stray_offs == 0,
          "dispatch within a wake, no overflow, no stray offs (late %lld, hw %u)", (long long)eng.stats.max_late, eng.sched.high_water);

    /* Stop: Stop message, everything released, nothing afterwards. */
    int before = nlog;
    unsigned high_water = eng.sched.high_water;
    aa_engine_stop(&eng, sendfn, NULL);
    CHECK(log_[before].m[0] == 0xfc, "Stop sent first on stop");
    for (unsigned p = 0; p < AA_PORTS; ++p) CHECK(aa_ledger_sounding(&eng.ledger, p) == 0, "port %u silent after stop", p);
    int after_stop = nlog;
    run_until(now_ + HZ);
    CHECK(nlog == after_stop, "no events after stop (%d)", nlog - after_stop);
    printf("  band 60 s: %d messages, heap high-water %u of %d, max lateness %lld ticks (simulated wake = %d)\n",
           before, high_water, AA_SCHED_CAPACITY, (long long)eng.stats.max_late, (int)TICK);
}

static void test_turns_and_solo(void)
{
    aa_engine_init(&eng, HZ, 120000);
    nlog = 0; now_ = 0;
    for (unsigned t = 0; t < 2; ++t) {
        struct aa_arp_params p = eng.track[t].arp.p;
        p.turn_size = 2; p.turn_index = (uint8_t)t;
        aa_arp_set_params(&eng.track[t].arp, &p);
    }
    aa_engine_set_mute(&eng, 2, 1); aa_engine_set_mute(&eng, 3, 1);
    aa_engine_start(&eng, 0, preroll);
    run_until(preroll + 4 * BAR);
    CHECK(count_on(0, preroll, preroll + BAR) == 16 && count_on(1, preroll, preroll + BAR) == 0 &&
          count_on(0, preroll + BAR, preroll + 2 * BAR) == 0 && count_on(1, preroll + BAR, preroll + 2 * BAR) == 16 &&
          count_on(0, preroll + 2 * BAR, preroll + 3 * BAR) == 16, "tracks 1 and 2 take turns by bar");
    CHECK(count_on(2, 0, now_) == 0 && count_on(3, 0, now_) == 0, "muted tracks are silent");
    aa_engine_set_mute(&eng, 2, 0);
    aa_engine_set_solo(&eng, 2, 1);
    int64_t from = now_ + HZ / 10;
    run_until(preroll + 6 * BAR);
    CHECK(count_on(2, from, now_) > 20 && count_on(0, from, now_) == 0 && count_on(1, from, now_) == 0, "solo plays only track 3");
    aa_engine_set_solo(&eng, 2, 0);
    from = now_ + HZ / 10;
    run_until(preroll + 8 * BAR);
    CHECK(count_on(0, from, now_) + count_on(1, from, now_) > 10, "unsolo restores the others");
    aa_engine_stop(&eng, sendfn, NULL);
}

static void test_continue_and_tempo(void)
{
    aa_engine_init(&eng, HZ, 120000);
    nlog = 0; now_ = 0;
    for (unsigned t = 1; t < AA_TRACKS; ++t) aa_engine_set_mute(&eng, t, 1);
    /* Continue from bar 1 (SPP 16): Continue message, notes on the grid from there. */
    aa_engine_continue(&eng, 0, 4 * AA_PPQN, preroll);
    run_until(preroll + BAR);
    int first = -1;
    for (int i = 0; i < nlog; ++i) if (is_on(&log_[i])) { first = i; break; }
    CHECK(log_[0].m[0] == 0xfb && first > 0 && log_[first].t == preroll && log_[first].m[1] == 48 + 4,
          "Continue from bar 1: step 16 of UP (E) at the preroll (%d)", first > 0 ? log_[first].m[1] : -1);
    /* Tempo change while running: next notes follow the new tempo, nothing is late. */
    aa_engine_set_tempo(&eng, 150000);
    run_until(preroll + 3 * BAR);
    int64_t t[400]; int k = 0;
    for (int i = 0; i < nlog && k < 400; ++i) if (is_on(&log_[i]) && log_[i].t > preroll + 2 * BAR) t[k++] = log_[i].t;
    int64_t step150 = HZ * 60 / 150 / 4;
    int ok = k > 10;
    for (int i = 1; i < k; ++i) if (t[i] - t[i - 1] < step150 - TICK || t[i] - t[i - 1] > step150 + TICK) ok = 0;
    CHECK(ok && eng.stats.max_late <= TICK, "tempo change to 150 BPM applies cleanly (%d notes)", k);
    aa_engine_stop(&eng, sendfn, NULL);
}

int main(void)
{
    printf("Arp Attack 4-track engine - host tests\n");
    test_band();
    test_turns_and_solo();
    test_continue_and_tempo();
    printf("%d checks, %d failures\n", checks, failures);
    printf("  sizeof(struct aa_engine) = %u bytes\n", (unsigned)sizeof(struct aa_engine));
    return failures ? 1 : 0;
}
