/* SPDX-License-Identifier: GPL-3.0-only
 * Host tests for the basic arpeggiator on the timing core. */
#include "aa_arp.h"
#include "aa_clockout.h"
#include <stdio.h>
#include <string.h>

static int failures, checks;
#define CHECK(cond, ...) do { ++checks; if (!(cond)) { ++failures; \
    printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define HZ AA_HW_HZ
#define STEP16_120 3000000LL   /* a 1/16 note at 120 BPM in 24 MHz ticks */

struct ev { int64_t hw; uint8_t m[3]; };
static struct ev evs[20000];
static int nev;

static struct aa_sched sched;

static void drain(void)
{
    struct aa_event e;
    while (aa_sched_pop(&sched, &e) == 0)
        if (nev < 20000) { evs[nev].hw = e.hw; memcpy(evs[nev].m, e.msg, 3); ++nev; }
}

static struct aa_arp_params defaults(void)
{
    struct aa_arp_params p;
    memset(&p, 0, sizeof p);
    p.algo = AA_ARP_UP; p.rate = AA_RATE_1_16; p.octaves = 1; p.gate_pct = 50;
    p.velocity = 100; p.channel = 0; p.ports = 1; p.seed = 1234;
    return p;
}

/* Run the arp for `steps` steps in 25 ms windows; collect note-ons. */
static int run(struct aa_arp *a, struct aa_timebase *tb, int64_t until_hw)
{
    nev = 0;
    aa_sched_init(&sched);
    for (int64_t now = 0; now < until_hw; now += HZ / 40) {
        aa_arp_generate(a, tb, now + HZ / 40, &sched);
        drain();
    }
    return nev;
}

static int note_ons(uint8_t *out, int max, int64_t *times)
{
    int n = 0;
    for (int i = 0; i < nev && n < max; ++i)
        if ((evs[i].m[0] & 0xf0) == 0x90 && evs[i].m[2]) { out[n] = evs[i].m[1]; if (times) times[n] = evs[i].hw; ++n; }
    return n;
}

static void chord(struct aa_arp *a, const uint8_t *notes, int n)
{
    for (int i = 0; i < n; ++i) aa_arp_key(a, notes[i], 1);
}

static void expect_seq(const char *name, unsigned algo, unsigned octaves, const uint8_t *want, int nwant)
{
    struct aa_arp a; struct aa_timebase tb;
    struct aa_arp_params p = defaults(); p.algo = (uint8_t)algo; p.octaves = (uint8_t)octaves;
    aa_arp_init(&a, &p);
    static const uint8_t ceg[3] = {64, 60, 67};      /* played E, C, G */
    chord(&a, ceg, 3);
    aa_timebase_init(&tb, HZ, 120000, 0, 0);
    run(&a, &tb, STEP16_120 * nwant - 1);
    uint8_t got[64]; int n = note_ons(got, 64, NULL);
    int ok = n == nwant;
    for (int i = 0; ok && i < n; ++i) ok = got[i] == want[i];
    CHECK(ok, "%s: got %d notes [%d %d %d %d %d %d ...]", name, n, got[0], got[1], got[2], got[3], got[4], got[5]);
}

static void test_algorithms(void)
{
    const uint8_t up2[] = {60, 64, 67, 72, 76, 79, 60, 64};
    expect_seq("UP x2 oct", AA_ARP_UP, 2, up2, 8);
    const uint8_t down[] = {67, 64, 60, 67, 64, 60};
    expect_seq("DOWN", AA_ARP_DOWN, 1, down, 6);
    const uint8_t ude[] = {60, 64, 67, 64, 60, 64, 67, 64};
    expect_seq("UPDOWN excl", AA_ARP_UPDOWN_EXCL, 1, ude, 8);
    const uint8_t udi[] = {60, 64, 67, 67, 64, 60, 60, 64};
    expect_seq("UPDOWN incl", AA_ARP_UPDOWN_INCL, 1, udi, 8);
    const uint8_t due[] = {67, 64, 60, 64, 67, 64, 60, 64};
    expect_seq("DOWNUP excl", AA_ARP_DOWNUP_EXCL, 1, due, 8);
    const uint8_t dui[] = {67, 64, 60, 60, 64, 67, 67, 64};
    expect_seq("DOWNUP incl", AA_ARP_DOWNUP_INCL, 1, dui, 8);
    const uint8_t played[] = {64, 60, 67, 76, 72, 79, 64};
    expect_seq("AS PLAYED x2", AA_ARP_AS_PLAYED, 2, played, 7);
}

static void test_timing_and_gate(void)
{
    struct aa_arp a; struct aa_timebase tb;
    struct aa_arp_params p = defaults();
    aa_arp_init(&a, &p);
    const uint8_t c[] = {60, 64, 67}; chord(&a, c, 3);
    aa_timebase_init(&tb, HZ, 120000, 0, 0);
    run(&a, &tb, 60LL * HZ);                          /* one minute */
    int bad = 0, ons = 0;
    for (int i = 0; i < nev; ++i) {
        if ((evs[i].m[0] & 0xf0) != 0x90) continue;
        if (evs[i].hw != (int64_t)ons * STEP16_120) ++bad;
        /* its note-off is exactly half a step later */
        int found = 0;
        for (int j = i + 1; j < nev && j < i + 8; ++j)
            if ((evs[j].m[0] & 0xf0) == 0x80 && evs[j].m[1] == evs[i].m[1] &&
                evs[j].hw == evs[i].hw + STEP16_120 / 2) { found = 1; break; }
        if (!found) ++bad;
        ++ons;
    }
    CHECK(ons == 480 && bad == 0, "1/16 at 120 for 60 s: %d note-ons, %d timing/gate errors", ons, bad);
}

static void test_swing(void)
{
    struct aa_arp a; struct aa_timebase tb;
    struct aa_arp_params p = defaults(); p.swing = 50;
    aa_arp_init(&a, &p);
    const uint8_t c[] = {60}; chord(&a, c, 1);
    aa_timebase_init(&tb, HZ, 120000, 0, 0);
    run(&a, &tb, STEP16_120 * 4);
    uint8_t n[8]; int64_t t[8];
    int k = note_ons(n, 8, t);
    CHECK(k == 4 && t[0] == 0 && t[1] == STEP16_120 * 3 / 2 && t[2] == 2 * STEP16_120 &&
          t[3] == STEP16_120 * 7 / 2, "swing 50%%: %lld %lld %lld %lld",
          (long long)t[0], (long long)t[1], (long long)t[2], (long long)t[3]);
}

static void test_chord_mode(void)
{
    struct aa_arp a; struct aa_timebase tb;
    struct aa_arp_params p = defaults(); p.algo = AA_ARP_CHORD; p.rate = AA_RATE_1_4;
    aa_arp_init(&a, &p);
    const uint8_t c[] = {67, 60, 64}; chord(&a, c, 3);
    aa_timebase_init(&tb, HZ, 120000, 0, 0);
    run(&a, &tb, HZ / 2 - 1);                          /* one beat */
    uint8_t n[8]; int64_t t[8];
    int k = note_ons(n, 8, t);
    CHECK(k == 3 && t[0] == 0 && t[1] == 0 && t[2] == 0 && n[0] + n[1] + n[2] == 191, "chord step (%d notes)", k);
}

static void test_random_position_addressed(void)
{
    struct aa_arp a, b; struct aa_timebase tb;
    struct aa_arp_params p = defaults(); p.algo = AA_ARP_RANDOM; p.octaves = 2;
    const uint8_t c[] = {60, 63, 67, 70};
    aa_arp_init(&a, &p); chord(&a, c, 4);
    aa_timebase_init(&tb, HZ, 120000, 0, 0);
    run(&a, &tb, STEP16_120 * 64);
    uint8_t full[80]; int nf = note_ons(full, 80, NULL);
    /* Restart from step 32 (e.g. Continue/SPP): the same notes follow. */
    aa_arp_init(&b, &p); chord(&b, c, 4);
    aa_arp_reset(&b, 32 * 240);
    nev = 0; aa_sched_init(&sched);
    aa_arp_generate(&b, &tb, STEP16_120 * 64, &sched); drain();
    uint8_t tail[40]; int nt = note_ons(tail, 40, NULL);
    CHECK(nf == 64 && nt == 32 && memcmp(full + 32, tail, 32) == 0, "random resumes identically (%d/%d)", nf, nt);
    /* Different seed differs, every note stays inside the 2-octave set. */
    int inside = 1, distinct = 0;
    for (int i = 0; i < nf; ++i) {
        int pc_ok = 0;
        for (int j = 0; j < 4; ++j) if (full[i] == c[j] || full[i] == c[j] + 12) pc_ok = 1;
        inside &= pc_ok;
        if (i && full[i] != full[i - 1]) ++distinct;
    }
    CHECK(inside && distinct > 20, "random stays in set and varies (%d changes)", distinct);
}

static void test_rate_change_and_keys(void)
{
    struct aa_arp a; struct aa_timebase tb;
    struct aa_arp_params p = defaults();
    aa_arp_init(&a, &p);
    aa_timebase_init(&tb, HZ, 120000, 0, 0);
    /* No keys: no events. */
    run(&a, &tb, HZ);
    CHECK(nev == 0, "silent with no notes (%d)", nev);
    /* Rate change mid-play: next step lands on the new grid, nothing doubled. */
    aa_arp_init(&a, &p);
    const uint8_t c[] = {60}; chord(&a, c, 1);
    nev = 0; aa_sched_init(&sched);
    aa_arp_generate(&a, &tb, 3 * STEP16_120 - 1, &sched);   /* steps at 0, 240, 480 mt */
    p.rate = AA_RATE_1_8; aa_arp_set_params(&a, &p);
    aa_arp_generate(&a, &tb, 8 * STEP16_120, &sched); drain();
    uint8_t n[16]; int64_t t[16]; int k = note_ons(n, 16, t);
    CHECK(k == 5 && t[2] == 2 * STEP16_120 && t[3] == 4 * STEP16_120 && t[4] == 6 * STEP16_120,
          "rate change to 1/8 at next boundary (%d notes)", k);
    /* Latch: releasing keys keeps the set; a new press starts a new set. */
    p.rate = AA_RATE_1_16; p.latch = 1;
    aa_arp_init(&a, &p);
    aa_arp_key(&a, 60, 1); aa_arp_key(&a, 64, 1); aa_arp_key(&a, 60, 0); aa_arp_key(&a, 64, 0);
    CHECK(a.count == 2, "latched set kept (%u)", a.count);
    aa_arp_key(&a, 62, 1);
    CHECK(a.count == 1 && a.sorted[0] == 62, "new press replaces latched set");
    p.latch = 0; aa_arp_key(&a, 62, 0); aa_arp_set_params(&a, &p);
    CHECK(a.count == 0, "unlatch with no keys stops");
}

/* Full pipeline: arp + clock out + dispatcher + ledger, tempo changes, stop. */
struct port_log { int sent; int ons, offs; int64_t now, last_f8, min_f8; };
static int port_send(void *ctx, unsigned port, const uint8_t *m, uint8_t len)
{
    struct port_log *l = ctx; (void)port; (void)len;
    ++l->sent;
    if ((m[0] & 0xf0) == 0x90 && m[2]) ++l->ons;
    if ((m[0] & 0xf0) == 0x80) ++l->offs;
    if (m[0] == 0xf8) {
        if (l->last_f8 >= 0 && l->now - l->last_f8 < l->min_f8) l->min_f8 = l->now - l->last_f8;
        l->last_f8 = l->now;
    }
    return 0;
}

static void test_pipeline(void)
{
    static struct aa_ledger ledger;
    struct aa_arp a; struct aa_timebase tb; struct aa_clockout co;
    struct aa_dispatch_stats st; memset(&st, 0, sizeof st);
    struct port_log log = {0, 0, 0, 0, -1, INT64_MAX};
    struct aa_arp_params p = defaults();
    p.algo = AA_ARP_UPDOWN_INCL; p.octaves = 3; p.rate = AA_RATE_1_32; p.gate_pct = 180;  /* overlapping */
    aa_arp_init(&a, &p);
    const uint8_t c[] = {60, 64, 67, 71}; chord(&a, c, 4);
    aa_timebase_init(&tb, HZ, 120000, 0, 0);
    aa_sched_init(&sched); aa_ledger_init(&ledger); aa_clockout_reset(&co, 0);
    int64_t window = HZ / 40, tick = HZ / 10000;              /* 25 ms lookahead, 100 us dispatch */
    for (int64_t now = 0; now < 120LL * HZ; now += tick) {
        if (now % window == 0) {
            /* Previous generation pass reached `now` (= last horizon). */
            if (now == 30LL * HZ) aa_timebase_set_tempo_at_horizon(&tb, 174000, now);
            if (now == 60LL * HZ) aa_timebase_set_tempo_at_horizon(&tb, 61500, now);
            if (now == 90LL * HZ) { p.algo = AA_ARP_RANDOM; aa_arp_set_params(&a, &p); }
            aa_clockout_generate(&co, &tb, now + window, &sched, 1);
            aa_arp_generate(&a, &tb, now + window, &sched);
        }
        log.now = now;
        aa_dispatch(&sched, &ledger, now, 0, HZ / 1000000, port_send, &log, &st);
    }
    unsigned sounding = aa_ledger_sounding(&ledger, 0);
    unsigned released = aa_ledger_release(&ledger, 1, 0xffff, port_send, &log);
    CHECK(sounding == released && aa_ledger_sounding(&ledger, 0) == 0, "stop releases everything (%u)", released);
    CHECK(ledger.stray_offs == 0, "no stray note-offs (%u)", ledger.stray_offs);
    CHECK(sched.overflow == 0 && a.dropped == 0, "no queue overflow (hw %u)", sched.high_water);
    CHECK(st.max_late <= tick, "dispatch lateness within one 100 us tick (%lld)", (long long)st.max_late);
    /* Fastest tempo is 174 BPM: pulse 14.37 ms; allow one 100 us dispatch tick. */
    int64_t fastest = (int64_t)(60.0 * HZ / (24.0 * 174.0)) - tick;
    CHECK(log.min_f8 >= fastest, "no squeezed clock pulse across tempo changes (min %.3f ms)",
          log.min_f8 * 1000.0 / HZ);
    printf("  pipeline 120 s, 1/32 x 3 oct, gate 180%%, tempo 120->174->61.5: %u steps, %d on / %d off sent, heap high-water %u\n",
           a.steps_generated, log.ons, log.offs, sched.high_water);
}

int main(void)
{
    printf("Arp Attack basic arp - host tests\n");
    test_algorithms();
    test_timing_and_gate();
    test_swing();
    test_chord_mode();
    test_random_position_addressed();
    test_rate_change_and_keys();
    test_pipeline();
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
