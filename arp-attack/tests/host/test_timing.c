/* SPDX-License-Identifier: GPL-3.0-only
 * Host tests for the Arp Attack timing core (simulated 24 MHz clock). */
#include "aa_timebase.h"
#include "aa_sched.h"
#include "aa_clockout.h"
#include "aa_clockin.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

static int failures, checks;
#define CHECK(cond, ...) do { ++checks; if (!(cond)) { ++failures; \
    printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define HZ AA_HW_HZ
static double ticks_to_ms(double t) { return t * 1000.0 / (double)HZ; }

/* Deterministic PRNG for tests. */
static uint32_t rng_state = 12345;
static uint32_t rng(void) { rng_state ^= rng_state << 13; rng_state ^= rng_state >> 17; rng_state ^= rng_state << 5; return rng_state; }
static double urand(void) { return (rng() & 0xffffff) / (double)0x1000000; }

/* ---------- timebase ---------- */
static void test_timebase_exact(void)
{
    struct aa_timebase tb;
    aa_timebase_init(&tb, HZ, 120000, 0, 0);
    /* 120 BPM: a quarter note is exactly 0.5 s = 12,000,000 ticks. */
    CHECK(aa_timebase_hw(&tb, AA_PPQN) == 12000000, "quarter at 120");
    /* One hour of quarters: zero drift. */
    int64_t q = 7200;
    CHECK(aa_timebase_hw(&tb, q * AA_PPQN) == q * 12000000LL, "1h drift at 120");

    /* Awkward tempo 133.333 BPM over one hour: every event within half a
     * tick of the exact rational time, i.e. no accumulation. */
    aa_timebase_init(&tb, HZ, 133333, 0, 0);
    double per_tick = 1.5e9 / 133333.0; /* hw ticks per engine tick */
    double worst = 0;
    int64_t last_mt = (int64_t)(3600.0 * 133.333 / 60.0 * AA_PPQN);
    for (int64_t mt = 0; mt <= last_mt; mt += 97) {
        double exact = mt * per_tick;
        double e = fabs((double)aa_timebase_hw(&tb, mt) - exact);
        if (e > worst) worst = e;
    }
    CHECK(worst <= 0.5 + 1e-3, "rounding error %.4f ticks", worst);

    /* Extreme tempos, 1 hour, no overflow / monotonic. */
    uint32_t tempos[] = {20000, 300000};
    for (int i = 0; i < 2; ++i) {
        aa_timebase_init(&tb, HZ, tempos[i], 0, 0);
        int64_t mt_hour = (int64_t)tempos[i] * AA_PPQN * 60 / 1000;  /* ticks/hour */
        int64_t hw = aa_timebase_hw(&tb, mt_hour);
        CHECK(llabs(hw - 3600LL * HZ) <= 1, "1h at %u mbpm -> %lld", tempos[i], (long long)hw);
        CHECK(aa_timebase_mt(&tb, hw) == mt_hour, "inverse at %u", tempos[i]);
    }
}

static void test_timebase_inverse(void)
{
    struct aa_timebase tb;
    aa_timebase_init(&tb, HZ, 97531, 1000, 5000000);
    /* Floor property against exact time: exact(back) <= hw < exact(back+1). */
    int bad = 0;
    double per_tick = 1.5e9 / 97531.0;
    for (int64_t hw = 5000000 - 3000000; hw < 5000000 + 50000000; hw += 7919) {
        int64_t back = aa_timebase_mt(&tb, hw);
        double lo = 5000000 + (back - 1000) * per_tick, hi = lo + per_tick;
        if (!(lo <= hw + 1e-6 && hw < hi + 1e-6)) ++bad;
    }
    CHECK(bad == 0, "inverse mismatches: %d", bad);
    /* Round trip: mt(hw(mt)) is mt or mt-1 (hw rounded down by < 0.5 tick). */
    for (int64_t mt = -5000; mt < 200000; mt += 13) {
        int64_t back = aa_timebase_mt(&tb, aa_timebase_hw(&tb, mt));
        if (back != mt && back != mt - 1) ++bad;
    }
    CHECK(bad == 0, "round-trip mismatches: %d", bad);
}

static void test_tempo_change_continuity(void)
{
    struct aa_timebase tb;
    aa_timebase_init(&tb, HZ, 120000, 0, 0);
    int64_t at = 4 * AA_PPQN * 3 + 123;                 /* mid-bar */
    int64_t before = aa_timebase_hw(&tb, at);
    aa_timebase_set_tempo(&tb, 87654, at);
    CHECK(aa_timebase_hw(&tb, at) == before, "continuity at change");
    /* Next quarter after the change uses the new tempo exactly. */
    int64_t d = aa_timebase_hw(&tb, at + AA_PPQN) - before;
    double expect = 60.0 / 87.654 * HZ;
    CHECK(fabs(d - expect) <= 0.5, "new tempo spacing %lld vs %.1f", (long long)d, expect);
    /* Many tempo changes: positions stay monotonic. */
    int mono = 1; int64_t prev = aa_timebase_hw(&tb, at);
    for (int i = 1; i < 2000; ++i) {
        int64_t mt = at + i * 37;
        if (i % 50 == 0) aa_timebase_set_tempo(&tb, 20000 + (rng() % 280000), mt);
        int64_t hw = aa_timebase_hw(&tb, mt);
        if (hw <= prev) mono = 0;
        prev = hw;
    }
    CHECK(mono, "monotonic through tempo changes");
}

static void test_hw_extend(void)
{
    struct aa_hw_extend x = {0, 0};
    int64_t t = aa_hw_extend(&x, 0xfffffff0u);
    int64_t u = aa_hw_extend(&x, 0x00000010u);
    CHECK(u - t == 0x20, "wrap extend %lld", (long long)(u - t));
}

/* ---------- scheduler ---------- */
static void test_heap_order(void)
{
    static struct aa_sched s;
    aa_sched_init(&s);
    for (int i = 0; i < AA_SCHED_CAPACITY; ++i) {
        uint8_t m[3] = {0x90, (uint8_t)(i & 127), 100};
        CHECK(aa_sched_push(&s, (int64_t)(rng() % 1000), 1, m, 3) == 0, "push %d", i);
    }
    uint8_t m[3] = {0x90, 1, 1};
    CHECK(aa_sched_push(&s, 0, 1, m, 3) == -1 && s.overflow == 1, "overflow reported");
    struct aa_event e, prev = {0};
    int ok = 1, n = 0;
    while (aa_sched_pop(&s, &e) == 0) {
        if (n && (e.hw < prev.hw || (e.hw == prev.hw && (int16_t)(e.seq - prev.seq) < 0))) ok = 0;
        prev = e; ++n;
    }
    CHECK(ok && n == AA_SCHED_CAPACITY, "heap order, n=%d", n);
}

static void test_priority_same_time(void)
{
    static struct aa_sched s;
    aa_sched_init(&s);
    uint8_t on[3] = {0x90, 60, 100}, off[3] = {0x80, 60, 0}, cc[3] = {0xb0, 1, 5}, clk = 0xf8;
    aa_sched_push(&s, 100, 1, on, 3);
    aa_sched_push(&s, 100, 1, cc, 3);
    aa_sched_push(&s, 100, 1, off, 3);
    aa_sched_push(&s, 100, 1, &clk, 1);
    struct aa_event e;
    uint8_t order[4];
    for (int i = 0; i < 4; ++i) { aa_sched_pop(&s, &e); order[i] = e.msg[0]; }
    CHECK(order[0] == 0xf8 && order[1] == 0x80 && order[2] == 0xb0 && order[3] == 0x90,
          "same-time order %02x %02x %02x %02x", order[0], order[1], order[2], order[3]);
}

/* Fake port: records sends, can be made busy. */
struct fake { int busy[AA_PORTS]; int sends; uint8_t log[64][4]; };
static int fake_send(void *ctx, unsigned port, const uint8_t *m, uint8_t len)
{
    struct fake *f = ctx;
    if (f->busy[port]) return -2;
    if (f->sends < 64) { f->log[f->sends][0] = (uint8_t)port; memcpy(&f->log[f->sends][1], m, len); }
    ++f->sends;
    return 0;
}

static void test_ledger_overlap(void)
{
    static struct aa_ledger l;
    aa_ledger_init(&l);
    uint8_t on[3] = {0x91, 64, 90}, off[3] = {0x81, 64, 0};
    /* Two overlapping gates of the same note: only the last release sounds. */
    CHECK(aa_ledger_filter(&l, 0, on, 3) == 1, "first on");
    CHECK(aa_ledger_filter(&l, 0, on, 3) == 1, "retrigger on");
    CHECK(aa_ledger_filter(&l, 0, off, 3) == 0, "first off suppressed");
    CHECK(aa_ledger_filter(&l, 0, off, 3) == 1, "last off sent");
    CHECK(aa_ledger_filter(&l, 0, off, 3) == 0 && l.stray_offs == 1, "stray off");
    /* Release all on stop. */
    struct fake f = {{0}};
    aa_ledger_filter(&l, 0, on, 3);
    uint8_t on2[3] = {0x95, 10, 1};
    aa_ledger_filter(&l, 2, on2, 3);
    unsigned n = aa_ledger_release(&l, 0x7, 0xffff, fake_send, &f);
    CHECK(n == 2 && aa_ledger_sounding(&l, 0) == 0 && aa_ledger_sounding(&l, 2) == 0, "release %u", n);
}

static void test_dispatch_busy_port(void)
{
    static struct aa_sched s; static struct aa_ledger l;
    struct aa_dispatch_stats st; memset(&st, 0, sizeof st);
    struct fake f; memset(&f, 0, sizeof f);
    aa_sched_init(&s); aa_ledger_init(&l);
    uint8_t a[3] = {0x90, 60, 100}, b[3] = {0x90, 62, 100};
    aa_sched_push(&s, 10, 0x3, a, 3);   /* ports 0 and 1 */
    aa_sched_push(&s, 20, 0x3, b, 3);
    f.busy[1] = 1;                      /* BLE full */
    unsigned sent = aa_dispatch(&s, &l, 100, 0, 24, fake_send, &f, &st);
    CHECK(sent == 2 && s.count == 2, "port 0 flows while port 1 busy (sent %u, left %u)", sent, s.count);
    CHECK(aa_ledger_sounding(&l, 1) == 0, "ledger untouched for busy port");
    f.busy[1] = 0;
    sent = aa_dispatch(&s, &l, 200, 0, 24, fake_send, &f, &st);
    CHECK(sent == 2 && f.log[2][2] == 60 && f.log[3][2] == 62, "port 1 keeps order after retry");
    CHECK(st.busy_retries >= 1, "busy counted");
}

/* Overload policy: a port that stays busy drops stale events (except
 * note-offs) instead of holding its queue forever. */
static void test_dispatch_drop_policy(void)
{
    static struct aa_sched s; static struct aa_ledger l;
    struct aa_dispatch_stats st; memset(&st, 0, sizeof st);
    struct fake f; memset(&f, 0, sizeof f);
    aa_sched_init(&s); aa_ledger_init(&l);
    s.drop_late = 1000;                       /* ticks */
    uint8_t on[3] = {0x90, 60, 100}, off[3] = {0x80, 60, 0}, clk = 0xf8;
    aa_sched_push(&s, 0, 0x1, &clk, 1);
    aa_sched_push(&s, 10, 0x1, on, 3);
    aa_sched_push(&s, 20, 0x1, off, 3);
    f.busy[0] = 1;                            /* e.g. USB with no host reading */
    aa_dispatch(&s, &l, 500, 0, 24, fake_send, &f, &st);
    CHECK(s.count == 3 && st.dropped[0] == 0, "not yet stale: kept (%u)", s.count);
    aa_dispatch(&s, &l, 5000, 0, 24, fake_send, &f, &st);
    /* The note-on was dropped, so its note-off has nothing to end: the ledger
     * discards it at once as a stray instead of queueing it. */
    CHECK(st.dropped[0] == 2 && s.count == 0 && l.stray_offs == 1 && f.sends == 0,
          "stale clock and note-on dropped; their orphan note-off discarded (dropped %u, left %u)", st.dropped[0], s.count);

    /* A note whose note-on did go out keeps its note-off through a long busy spell. */
    aa_sched_init(&s); aa_ledger_init(&l); memset(&st, 0, sizeof st); memset(&f, 0, sizeof f);
    s.drop_late = 1000;
    aa_sched_push(&s, 10, 0x1, on, 3);
    aa_dispatch(&s, &l, 10, 0, 24, fake_send, &f, &st);          /* note-on sent */
    aa_sched_push(&s, 20, 0x1, off, 3);
    f.busy[0] = 1;
    aa_dispatch(&s, &l, 100000, 0, 24, fake_send, &f, &st);      /* far past the drop limit */
    CHECK(s.count == 1 && s.heap[0].prio == AA_PRIO_NOTE_OFF && st.dropped[0] == 0, "a needed note-off is never dropped");
    f.busy[0] = 0;
    aa_dispatch(&s, &l, 100010, 0, 24, fake_send, &f, &st);
    CHECK(s.count == 0 && aa_ledger_sounding(&l, 0) == 0 && f.sends == 2, "it goes out when the port frees up: nothing hangs");
}

/* ---------- clock out ---------- */
static void test_clockout(void)
{
    static struct aa_sched s;
    aa_sched_init(&s);
    struct aa_timebase tb; aa_timebase_init(&tb, HZ, 120000, 0, 0);
    struct aa_clockout o; aa_clockout_reset(&o, 0);
    /* Run 10 minutes in 25 ms lookahead windows, draining as we go. */
    int64_t window = HZ / 40, now = 0, prev = -1, worst = 0;
    unsigned total = 0;
    struct aa_event e;
    for (; now < 600LL * HZ; now += window) {
        aa_clockout_generate(&o, &tb, now + window, &s, 1);
        while (aa_sched_pop(&s, &e) == 0) {
            /* 120 BPM: 0.5 s / 24 = 20.833 ms = 500,000 ticks per pulse */
            if (prev >= 0) { int64_t d = llabs((e.hw - prev) - 500000); if (d > worst) worst = d; }
            prev = e.hw; ++total;
        }
    }
    CHECK(total == 24 * 2 * 600, "clock count %u", total);
    CHECK(worst == 0, "interval error %lld ticks", (long long)worst);
}

/* ---------- clock in (PLL) ---------- */
struct pll_result { double tempo_err_bpm, phase_p99_ms, phase_max_ms; int lock_pulse, grid_misses; };

static int cmp_double(const void *a, const void *b)
{ double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }

static int jump_settle = 48;
static struct pll_result run_pll(double bpm, double jitter_ms, int pulses, int jump_at, double bpm2)
{
    struct aa_clockin c; aa_clockin_init(&c, HZ);
    aa_clockin_start(&c);
    static double errs[20000]; int ne = 0;
    struct pll_result r = {0, 0, 0, -1, 0};
    double t = 0.1 * HZ;
    for (int k = 0; k < pulses; ++k) {
        double cur = (jump_at >= 0 && k >= jump_at) ? bpm2 : bpm;
        double period = 60.0 * HZ / (24.0 * cur);
        double jit = (urand() * 2 - 1) * jitter_ms * HZ / 1000.0;
        aa_clockin_pulse(&c, (int64_t)(t + jit));
        if (c.state == AA_CLK_LOCKED && r.lock_pulse < 0) r.lock_pulse = k;
        /* Evaluate the engine's view half way to the next pulse: true musical
         * position vs estimated. Only after lock, and after the jump settles. */
        int settle = jump_at >= 0 ? jump_at + jump_settle : 48;
        if (c.state == AA_CLK_LOCKED && k > settle && ne < 20000) {
            /* Phase error: estimated pulse time vs the true (jitter-free) one. */
            errs[ne++] = fabs(c.t_est_q8 / 256.0 - t);
            /* Engine view half way to the next pulse is within one grid tick. */
            int64_t probe = (int64_t)(t + period / 2);
            double true_mt = k * (double)AA_CLOCK_DIV + AA_CLOCK_DIV / 2.0;
            if (fabs((double)aa_clockin_mt(&c, probe) - true_mt) > 1.0 + 40.0 * jitter_ms * HZ / 1000.0 / period) ++r.grid_misses;
        }
        t += period;
    }
    double final_bpm = aa_clockin_mbpm(&c) / 1000.0;
    r.tempo_err_bpm = fabs(final_bpm - (jump_at >= 0 ? bpm2 : bpm));
    if (ne) {
        qsort(errs, ne, sizeof errs[0], cmp_double);
        r.phase_p99_ms = ticks_to_ms(errs[(int)(ne * 0.99)]);
        r.phase_max_ms = ticks_to_ms(errs[ne - 1]);
    }
    return r;
}

static void test_clockin(void)
{
    double tempos[] = {20, 60, 120, 174, 300};
    for (int i = 0; i < 5; ++i) {
        struct pll_result r = run_pll(tempos[i], 2.0, 24 * 64, -1, 0);
        printf("  PLL %5.0f BPM, +/-2ms jitter: lock@pulse %d, tempo err %.3f BPM, phase p99 %.3f ms max %.3f ms\n",
               tempos[i], r.lock_pulse, r.tempo_err_bpm, r.phase_p99_ms, r.phase_max_ms);
        CHECK(r.lock_pulse >= 0 && r.lock_pulse < 24, "lock within one beat at %.0f", tempos[i]);
        CHECK(r.phase_p99_ms < 1.0, "phase p99 < 1 ms at %.0f (%.3f)", tempos[i], r.phase_p99_ms);
        /* Instantaneous estimate within 0.25% (at 300 BPM the +/-2 ms jitter
         * is +/-24% of a pulse; the UI shows a longer average). */
        CHECK(r.tempo_err_bpm < 0.0025 * tempos[i] || r.tempo_err_bpm < 0.1,
              "tempo estimate at %.0f (err %.3f)", tempos[i], r.tempo_err_bpm);
        CHECK(r.grid_misses == 0, "engine position within jitter bound at %.0f (%d misses)", tempos[i], r.grid_misses);
    }
    for (jump_settle = 24; jump_settle <= 96; jump_settle += 24) {
        struct pll_result j = run_pll(120, 1.0, 24 * 32, 24 * 8, 140);
        printf("  PLL jump 120->140 BPM, measured from %d beats after: tempo err %.3f BPM, phase p99 %.3f ms\n",
               jump_settle / 24, j.tempo_err_bpm, j.phase_p99_ms);
        if (jump_settle == 96)
            CHECK(j.tempo_err_bpm < 0.5 && j.phase_p99_ms < 1.0, "tempo jump relock within 4 beats");
    }

    /* Clean clock: near-perfect tracking. */
    struct pll_result clean = run_pll(120, 0.0, 24 * 16, -1, 0);
    CHECK(clean.phase_max_ms < 0.01 && clean.tempo_err_bpm < 0.01, "clean clock exact (%.4f ms)", clean.phase_max_ms);

    /* Loss detection: stop pulses, must be LOST within max(3 periods,150ms). */
    struct aa_clockin c; aa_clockin_init(&c, HZ); aa_clockin_start(&c);
    int64_t t = 0, period = HZ / 48;   /* 120 BPM */
    for (int k = 0; k < 48; ++k) { aa_clockin_pulse(&c, t); t += period; }
    int64_t last = t - period, lost_at = -1;
    for (int64_t now = last; now < last + HZ; now += HZ / 10000) {
        if (aa_clockin_poll(&c, now) == AA_CLK_LOST) { lost_at = now; break; }
    }
    double ms = ticks_to_ms((double)(lost_at - last));
    printf("  clock loss detected after %.1f ms (limit 150 ms)\n", ms);
    CHECK(lost_at > 0 && ms <= 150.2 && ms >= 62.4, "loss timing %.1f ms", ms);
    /* Engine view never runs past the next pulse while waiting. */
    aa_clockin_init(&c, HZ); aa_clockin_start(&c);
    for (int k = 0; k < 48; ++k) aa_clockin_pulse(&c, (int64_t)k * period);
    int64_t mt_late = aa_clockin_mt(&c, 47 * period + 5 * period);
    CHECK(mt_late == 47 * AA_CLOCK_DIV + AA_CLOCK_DIV - 1, "clamped at next pulse (%lld)", (long long)mt_late);
    /* SPP: next pulse lands on 16th-note position. */
    aa_clockin_spp(&c, 8);
    aa_clockin_pulse(&c, 48 * period);
    CHECK(aa_clockin_mt(&c, 48 * period) == 8 * 6 * AA_CLOCK_DIV, "SPP position");
}

int main(void)
{
    printf("Arp Attack timing core - host tests\n");
    test_timebase_exact();
    test_timebase_inverse();
    test_tempo_change_continuity();
    test_hw_extend();
    test_heap_order();
    test_priority_same_time();
    test_ledger_overlap();
    test_dispatch_busy_port();
    test_dispatch_drop_policy();
    test_clockout();
    test_clockin();
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
