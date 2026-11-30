/* SPDX-License-Identifier: GPL-3.0-only */
#include "aa_sched.h"
#include <string.h>

uint8_t aa_msg_prio(const uint8_t *m)
{
    unsigned type = m[0] & 0xf0u;
    if (m[0] >= 0xf8u) return AA_PRIO_REALTIME;
    if (type == 0x80u || (type == 0x90u && m[2] == 0)) return AA_PRIO_NOTE_OFF;
    if (type == 0x90u) return AA_PRIO_NOTE_ON;
    return AA_PRIO_CONTROL;
}

/* a precedes b? time, then priority class, then FIFO (wrap-safe seq). */
static int before(const struct aa_event *a, const struct aa_event *b)
{
    if (a->hw != b->hw) return a->hw < b->hw;
    if (a->prio != b->prio) return a->prio < b->prio;
    return (int16_t)(uint16_t)(a->seq - b->seq) < 0;
}

void aa_sched_init(struct aa_sched *s) { memset(s, 0, sizeof *s); }

static int insert(struct aa_sched *s, const struct aa_event *e)
{
    if (s->count >= AA_SCHED_CAPACITY) { ++s->overflow; return -1; }
    unsigned i = s->count++;
    while (i) {
        unsigned parent = (i - 1) / 2;
        if (!before(e, &s->heap[parent])) break;
        s->heap[i] = s->heap[parent];
        i = parent;
    }
    s->heap[i] = *e;
    if (s->count > s->high_water) s->high_water = s->count;
    return 0;
}

int aa_sched_push(struct aa_sched *s, int64_t hw, uint8_t ports, const uint8_t *msg, uint8_t len)
{
    struct aa_event e;
    if (!msg || len < 1 || len > 3 || !ports) return -1;
    memset(&e, 0, sizeof e);
    e.hw = hw; e.ports = ports; e.len = len;
    memcpy(e.msg, msg, len);
    e.prio = aa_msg_prio(e.msg);
    e.seq = s->next_seq++;
    return insert(s, &e);
}

const struct aa_event *aa_sched_peek(const struct aa_sched *s)
{
    return s->count ? &s->heap[0] : NULL;
}

int aa_sched_pop(struct aa_sched *s, struct aa_event *out)
{
    if (!s->count) return -1;
    *out = s->heap[0];
    struct aa_event last = s->heap[--s->count];
    unsigned i = 0, n = s->count;
    for (;;) {
        unsigned child = 2 * i + 1;
        if (child >= n) break;
        if (child + 1 < n && before(&s->heap[child + 1], &s->heap[child])) ++child;
        if (!before(&s->heap[child], &last)) break;
        s->heap[i] = s->heap[child];
        i = child;
    }
    if (n) s->heap[i] = last;
    return 0;
}

void aa_ledger_init(struct aa_ledger *l) { memset(l, 0, sizeof *l); }

int aa_ledger_filter(struct aa_ledger *l, unsigned port, const uint8_t *m, uint8_t len)
{
    unsigned type = m[0] & 0xf0u, ch = m[0] & 15u;
    if (port >= AA_PORTS) return 0;
    if (m[0] >= 0xf0u || len < 2) return 1;
    if (type == 0x90u && len == 3 && m[2]) {
        uint8_t *c = &l->count[port][ch][m[1] & 127u];
        if (*c < 255) ++*c;
        return 1;                              /* retrigger allowed */
    }
    if (type == 0x80u || (type == 0x90u && len == 3 && !m[2])) {
        uint8_t *c = &l->count[port][ch][m[1] & 127u];
        if (!*c) { ++l->stray_offs; return 0; }
        return --*c == 0;                      /* only the last release sounds */
    }
    if (type == 0xb0u && len == 3 && (m[1] == 120 || m[1] == 123))
        memset(l->count[port][ch], 0, 128);
    return 1;
}

unsigned aa_ledger_release(struct aa_ledger *l, unsigned port_mask, uint16_t channel_mask,
                           aa_send_fn send, void *ctx)
{
    unsigned sent = 0;
    for (unsigned p = 0; p < AA_PORTS; ++p) {
        if (!(port_mask & (1u << p))) continue;
        for (unsigned ch = 0; ch < 16; ++ch) {
            if (!(channel_mask & (1u << ch))) continue;
            for (unsigned n = 0; n < 128; ++n) {
                if (!l->count[p][ch][n]) continue;
                uint8_t off[3] = {(uint8_t)(0x80u | ch), (uint8_t)n, 0};
                l->count[p][ch][n] = 0;
                if (send) { send(ctx, p, off, 3); ++sent; }
            }
        }
    }
    return sent;
}

unsigned aa_ledger_sounding(const struct aa_ledger *l, unsigned port)
{
    unsigned total = 0;
    if (port >= AA_PORTS) return 0;
    for (unsigned ch = 0; ch < 16; ++ch)
        for (unsigned n = 0; n < 128; ++n) total += l->count[port][ch][n] != 0;
    return total;
}

static void record_late(struct aa_dispatch_stats *st, int64_t late, int64_t hw_per_us)
{
    static const int64_t limit_us[AA_LATE_BUCKETS - 1] = {50, 100, 250, 500, 1000, 2000, 5000};
    int64_t us = late > 0 ? late / hw_per_us : 0;
    unsigned b = 0;
    while (b < AA_LATE_BUCKETS - 1 && us >= limit_us[b]) ++b;
    ++st->late_buckets[b];
    if (late > st->max_late) st->max_late = late;
    st->sum_late += late > 0 ? late : 0;
    if (-late > st->max_early) st->max_early = -late;
    if (-late >= 50 * hw_per_us) ++st->early_50us;
}

unsigned aa_dispatch(struct aa_sched *s, struct aa_ledger *l, int64_t now, int64_t early,
                     int64_t hw_per_us, aa_send_fn send, void *ctx, struct aa_dispatch_stats *st)
{
    /* A busy port is blocked for the rest of this call: its later events are
     * parked (same time and seq) so they can't overtake, while other ports
     * keep flowing. Parked events go back into the heap afterwards. */
    enum { PARK = 32 };
    struct aa_event parked[PARK];
    unsigned sent = 0, nparked = 0;
    uint8_t blocked = 0;
    const struct aa_event *head;
    while ((head = aa_sched_peek(s)) && head->hw <= now + early && nparked < PARK) {
        struct aa_event e;
        uint8_t keep = 0;
        aa_sched_pop(s, &e);
        for (unsigned p = 0; p < AA_PORTS; ++p) {
            uint8_t bit = (uint8_t)(1u << p);
            if (!(e.ports & bit)) continue;
            if (blocked & bit) { keep |= bit; continue; }
            /* The ledger only changes when the message really goes out. */
            unsigned type = e.msg[0] & 0xf0u, ch = e.msg[0] & 15u;
            int is_note = e.msg[0] < 0xf0u && (type == 0x80u || type == 0x90u) && e.len == 3;
            uint8_t saved = is_note ? l->count[p][ch][e.msg[1] & 127u] : 0;
            if (!aa_ledger_filter(l, p, e.msg, e.len)) continue;
            if (send(ctx, p, e.msg, e.len) < 0) {
                if (is_note) l->count[p][ch][e.msg[1] & 127u] = saved;  /* roll back */
                if (s->drop_late > 0 && now - e.hw > s->drop_late && e.prio != AA_PRIO_NOTE_OFF) {
                    if (st) ++st->dropped[p];                          /* stale: drop, don't block */
                    continue;
                }
                blocked |= bit; keep |= bit;
                if (st) ++st->busy_retries;
                continue;
            }
            ++sent;
            if (st) { ++st->sent; record_late(st, now - e.hw, hw_per_us); }
        }
        if (keep) { e.ports = keep; parked[nparked++] = e; }
    }
    for (unsigned i = 0; i < nparked; ++i) insert(s, &parked[i]);
    return sent;
}
