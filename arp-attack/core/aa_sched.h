/* SPDX-License-Identifier: GPL-3.0-only
 * Arp Attack - timestamp-ordered event queue, note ledger and dispatcher.
 * Generation (engine) pushes events stamped with their output hardware time;
 * the dispatcher pops due events and hands them to a platform send function.
 * No allocation; fixed capacity; single producer / single consumer context.
 */
#ifndef AA_SCHED_H
#define AA_SCHED_H
#include <stdint.h>
#include <stddef.h>

#define AA_SCHED_CAPACITY 512
#define AA_PORTS          3      /* FM-1: USB, BLE, INTERNAL (audition) */

enum aa_prio { AA_PRIO_REALTIME, AA_PRIO_NOTE_OFF, AA_PRIO_CONTROL, AA_PRIO_NOTE_ON };

struct aa_event {                /* 16 bytes */
    int64_t  hw;                 /* output time, hardware ticks */
    uint8_t  ports;              /* bit mask of destination ports */
    uint8_t  prio;               /* enum aa_prio, derived from msg on push */
    uint8_t  len;                /* 1..3 */
    uint8_t  msg[3];
    uint16_t seq;                /* FIFO tie-break, wraps */
};

struct aa_sched {
    struct aa_event heap[AA_SCHED_CAPACITY];
    uint16_t count, high_water, next_seq;
    uint32_t overflow;
    /* Overload policy (Phase 2 section 4.4): when a port is busy and an event
     * is already more than drop_late ticks late, it is dropped for that port
     * instead of holding the port's queue, unless it is a note-off (those are
     * kept so no note hangs). 0 = never drop. */
    int64_t  drop_late;
};

void aa_sched_init(struct aa_sched *s);
/* 0 queued, -1 full (counted in overflow) or invalid. prio derived from msg. */
int  aa_sched_push(struct aa_sched *s, int64_t hw, uint8_t ports, const uint8_t *msg, uint8_t len);
const struct aa_event *aa_sched_peek(const struct aa_sched *s);
int  aa_sched_pop(struct aa_sched *s, struct aa_event *out);
uint8_t aa_msg_prio(const uint8_t *msg);

/* Note ledger: what each port is actually sounding. Counts overlapping
 * note-ons of the same note/channel; note-off is only sent on the last
 * release, so overlapping gates never cut each other off. */
struct aa_ledger { uint8_t count[AA_PORTS][16][128]; uint32_t stray_offs; };
void aa_ledger_init(struct aa_ledger *l);
/* Returns 1 if msg must be transmitted on port, 0 if it must be suppressed. */
int  aa_ledger_filter(struct aa_ledger *l, unsigned port, const uint8_t *msg, uint8_t len);
typedef int (*aa_send_fn)(void *ctx, unsigned port, const uint8_t *msg, uint8_t len);
/* Emit note-off for every sounding note on the ports/channels selected. */
unsigned aa_ledger_release(struct aa_ledger *l, unsigned port_mask, uint16_t channel_mask,
                           aa_send_fn send, void *ctx);
unsigned aa_ledger_sounding(const struct aa_ledger *l, unsigned port);

/* Dispatch statistics: lateness = actual send time - scheduled time. */
#define AA_LATE_BUCKETS 8        /* <50us <100 <250 <500 <1ms <2ms <5ms >=5ms */
struct aa_dispatch_stats {
    uint32_t sent, busy_retries, late_buckets[AA_LATE_BUCKETS];
    int64_t  max_late, sum_late;
    int64_t  max_early;               /* largest early send (dispatch with early > 0) */
    uint32_t early_50us;              /* events sent 50 us or more early (counted in bucket 0 too) */
    uint32_t dropped[AA_PORTS];       /* stale events dropped per port (overload policy) */
};
/* Send every event with hw <= now + early. If a port reports busy (send < 0),
 * the event is re-queued for the unsent ports and dispatch stops so later
 * events can't overtake it. hw_per_us converts ticks for the histogram.
 * Returns the number of messages sent. */
unsigned aa_dispatch(struct aa_sched *s, struct aa_ledger *l, int64_t now, int64_t early,
                     int64_t hw_per_us, aa_send_fn send, void *ctx, struct aa_dispatch_stats *st);

#endif
