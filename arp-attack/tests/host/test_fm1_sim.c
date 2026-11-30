/* SPDX-License-Identifier: GPL-3.0-only
 * Host reproduction of the FM-1 P1 port: the same band, 100 control passes
 * per second, the synth port accepting 6 messages per pass, USB not ready.
 * Counts what the engine generates and sends, per message type. */
#include "aa_engine.h"
#include <stdio.h>
#include <string.h>

static int failures, checks;
#define CHECK(cond, ...) do { ++checks; if (!(cond)) { ++failures; \
    printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define HZ 24000000LL
static unsigned budget, sent_on[3], sent_off[3], sent_clock, sent_other, deferred;
static int send(void *ctx, unsigned port, const uint8_t *m, uint8_t len)
{
    (void)ctx; (void)len;
    if (port == 2) {
        if (m[0] >= 0xf0) return 0;
        if (!budget) { ++deferred; return -2; }
        --budget;
    }
    if (m[0] == 0xf8) ++sent_clock;
    else if ((m[0] & 0xf0) == 0x90 && m[2]) ++sent_on[port];
    else if ((m[0] & 0xf0) == 0x80 || (m[0] & 0xf0) == 0x90) ++sent_off[port];
    else ++sent_other;
    return 0;                                   /* USB: "not ready" -> skipped, reported as done */
}

static struct aa_engine eng;
static void band_defaults(void)   /* copy of aa_fm1_ui.c */
{
    struct aa_arp_params p;
    p = eng.track[0].arp.p; p.rate = AA_RATE_1_16; p.octaves = 2; p.gate_pct = 60; p.velocity = 96;
    p.ports = 5; aa_arp_set_params(&eng.track[0].arp, &p);
    p = eng.track[1].arp.p; p.algo = AA_ARP_LANE; p.source = AA_SRC_BASS; p.rate = AA_RATE_1_8; p.gate_pct = 70;
    p.ports = 5; aa_arp_set_params(&eng.track[1].arp, &p);
    struct aa_lanes *l = &eng.track[1].lanes;
    l->lane[AA_LANE_PITCH].value[2] = 2; l->lane[AA_LANE_PITCH].value[3] = 1; l->lane[AA_LANE_PITCH].length = 4;
    l->enabled = 1u << AA_LANE_PITCH;
    p = eng.track[2].arp.p; p.algo = AA_ARP_CHORD; p.rate = AA_RATE_1_4; p.gate_pct = 40; p.velocity = 70;
    p.ports = 5; aa_arp_set_params(&eng.track[2].arp, &p);
    p = eng.track[3].arp.p; p.source = AA_SRC_MIRROR; p.mirror_delay = 3; p.transpose = 12; p.rate = AA_RATE_1_16;
    p.ports = 5; aa_arp_set_params(&eng.track[3].arp, &p);
    eng.track[3].arp.mirror = &eng.track[0].arp;
    eng.track[3].arp.mute = 1;
    eng.clock_ports = eng.transport_ports = 1;
    eng.harmony.voice_leading = 1;
}

static unsigned run_case(int64_t hz, int64_t t0, const char *label)
{
    memset(sent_on, 0, sizeof sent_on); memset(sent_off, 0, sizeof sent_off);
    sent_clock = sent_other = deferred = 0;
    aa_engine_init(&eng, hz, 120000);
    band_defaults();
    aa_engine_key(&eng, t0, 53, 1); aa_engine_key(&eng, t0, 57, 1); aa_engine_key(&eng, t0, 60, 1);
    aa_engine_start(&eng, t0, hz / 100);
    unsigned max_q = 0;
    for (int64_t now = t0; now < t0 + 10 * hz; now += hz / 100) {   /* 100 passes per second, 10 s */
        budget = 6;
        aa_engine_process(&eng, now, send, NULL);
        if (eng.sched.count > max_q) max_q = eng.sched.count;
    }
    printf("  %-28s on %u, queue max %u, late %.1f ms, dropped %u\n", label, sent_on[2], max_q,
           eng.stats.max_late * 1000.0 / hz, eng.stats.dropped[2]);
    return max_q;
}

int main(void)
{
    printf("Arp Attack FM-1 port simulation\n");
    /* As in the firmware: start at a large tick count, with a measured rate. */
    CHECK(run_case(24000000, 211000000, "24.000 MHz, t0=211M") < 200, "large start time");
    CHECK(run_case(24001000, 211000000, "24.001 MHz, t0=211M") < 200, "rate a little high");
    CHECK(run_case(23999000, 211000000, "23.999 MHz, t0=211M") < 200, "rate a little low");
    CHECK(run_case(24000000, 4000000000LL, "24.000 MHz, t0=4.0G") < 200, "start near the 32-bit wrap");
    aa_engine_init(&eng, HZ, 120000);
    band_defaults();
    aa_engine_key(&eng, 0, 53, 1); aa_engine_key(&eng, 0, 57, 1); aa_engine_key(&eng, 0, 60, 1);
    aa_engine_start(&eng, 0, HZ / 100);
    memset(sent_on, 0, sizeof sent_on); memset(sent_off, 0, sizeof sent_off); sent_clock = sent_other = deferred = 0;
    unsigned max_q = 0;
    for (int64_t now = 0; now < 10 * HZ; now += HZ / 100) {     /* 100 passes per second, 10 s */
        budget = 6;
        aa_engine_process(&eng, now, send, NULL);
        if (eng.sched.count > max_q) max_q = eng.sched.count;
    }
    printf("  10 s: note-ons synth %u / usb %u, note-offs synth %u / usb %u, clocks %u, other %u, deferred %u\n",
           sent_on[2], sent_on[0], sent_off[2], sent_off[0], sent_clock, sent_other, deferred);
    printf("  queue max %u, dropped usb %u synth %u, max late %.1f ms, stray offs %u\n", max_q,
           eng.stats.dropped[0], eng.stats.dropped[2], eng.stats.max_late * 1000.0 / HZ, eng.ledger.stray_offs);
    /* Expected per 10 s at 120 BPM: arp 1/16 = 8/s -> 80, bass 1/8 -> 40, chord 1/4 x 3 notes -> 60 = 180. */
    CHECK(sent_on[2] >= 175 && sent_on[2] <= 185, "synth note-ons as designed (%u)", sent_on[2]);
    CHECK(max_q < 200, "queue stays small (%u)", max_q);
    CHECK(eng.stats.max_late * 1000 / HZ <= 20, "nothing much later than one pass + pacing");
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
