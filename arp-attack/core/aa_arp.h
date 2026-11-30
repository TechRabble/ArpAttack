/* SPDX-License-Identifier: GPL-3.0-only
 * Arp Attack - basic arpeggiator, one track (Phase 2 build order step 6).
 *
 * Position-addressed: the note played at step n is a pure function of
 * (note set, algorithm, octave range, seed, n). Steps are generated ahead of
 * time into the scheduler up to a hardware-time horizon. Changes to the note
 * set or parameters affect steps not yet generated (<= one lookahead window);
 * rate changes take effect at the next step boundary of the new rate.
 */
#ifndef AA_ARP_H
#define AA_ARP_H
#include <stdint.h>
#include "aa_timebase.h"
#include "aa_sched.h"
#include "aa_lanes.h"
#include "aa_harmony.h"
#include "aa_humanize.h"
#include "aa_mod.h"

#define AA_ARP_MAX_NOTES 16
/* AA_SRC_DRUM kit, in PITCH-lane order: kick, snare, closed hat, open hat,
 * clap, rim, tom, cymbal (General MIDI drum notes, as the FM-1 808 maps them). */
#define AA_DRUM_KIT 8
extern const uint8_t aa_drum_kit[AA_DRUM_KIT];

/* How a track follows the shared harmony (Phase 2 section 5.3). */
enum aa_follow {
    AA_FOLLOW_KEYS,         /* no harmony: arpeggiate the keys held on this track */
    AA_FOLLOW_HOLD,         /* keep the chord that was current when HOLD was chosen */
    AA_FOLLOW_REINTERPRET,  /* same pattern degrees on each new chord (default with harmony) */
    AA_FOLLOW_REGENERATE,   /* re-roll seeded choices for each new chord */
    AA_FOLLOW_CHORD_TONES,  /* like REINTERPRET, and every output note snapped to the chord */
    AA_FOLLOW_PASSING,      /* chord tones on even steps; PITCH-lane moves on odd steps walk the
                               scale instead, kept with probability (100 - strictness)% */
    AA_FOLLOW_COUNT
};

/* Where a track's pitches come from (multi-track interaction, Phase 2 section 7). */
enum aa_source {
    AA_SRC_SET,         /* its keys or the shared harmony, per the follow mode */
    AA_SRC_BASS,        /* the harmony's chord from its root in octave 2 (needs harmony) */
    AA_SRC_MIRROR,      /* another track's pitches, mirror_delay of this track's steps later */
    AA_SRC_DRUM,        /* a fixed drum kit, no harmony: with LANE, PITCH-lane value 0..7 picks the drum */
    AA_SRC_COUNT
};

enum aa_arp_algo {
    AA_ARP_UP, AA_ARP_DOWN,
    AA_ARP_UPDOWN_EXCL, AA_ARP_UPDOWN_INCL,
    AA_ARP_DOWNUP_EXCL, AA_ARP_DOWNUP_INCL,
    AA_ARP_RANDOM, AA_ARP_AS_PLAYED, AA_ARP_CHORD,
    AA_ARP_LANE,        /* step-sequencer line: degree 0 plus the PITCH lane (bass/melody lines) */
    AA_ARP_ALGO_COUNT
};

enum aa_rate {          /* index into the step-length table (engine ticks) */
    AA_RATE_1_1, AA_RATE_1_2, AA_RATE_1_4, AA_RATE_1_8, AA_RATE_1_16, AA_RATE_1_32, AA_RATE_1_64,
    AA_RATE_1_4T, AA_RATE_1_8T, AA_RATE_1_16T, AA_RATE_1_32T,
    AA_RATE_1_4D, AA_RATE_1_8D, AA_RATE_1_16D,
    AA_RATE_COUNT
};
int32_t aa_rate_ticks(unsigned rate);

struct aa_arp_params {
    uint8_t  algo, rate, octaves;   /* octaves 1..4 */
    uint8_t  gate_pct;              /* 1..200 % of step length */
    int8_t   swing;                 /* -50..50 % of a step, applied to odd steps */
    int8_t   transpose;             /* semitones */
    uint8_t  velocity;              /* 1..127 */
    uint8_t  channel;               /* 0..15 */
    uint8_t  ports;                 /* scheduler port mask */
    uint8_t  latch;                 /* keep the last chord after release */
    uint8_t  follow;                /* enum aa_follow; needs aa_arp.harmony unless KEYS */
    uint8_t  strictness;            /* 0..100, used by AA_FOLLOW_PASSING */
    uint8_t  source;                /* enum aa_source */
    uint8_t  note_lo, note_hi;      /* fold output into this range by octaves (hi <= lo: off) */
    uint8_t  turn_size, turn_index; /* take turns by bar: play bars where bar % size == index */
    int8_t   mirror_delay;          /* AA_SRC_MIRROR: delay in this track's steps */
    uint8_t  euclid_k, euclid_n, euclid_rot;   /* Euclidean gate: k hits over n steps (n = 0: off) */
    uint8_t  density;               /* % of steps kept, seeded per step (0 is read as 100) */
    uint8_t  ratchet;               /* extra hits on every step, added to the RATCHET lane (0..7) */
    uint32_t seed;
};

/* Euclidean rhythm: is step `step` a hit of k hits spread over n (rotated)? */
int aa_euclid(unsigned k, unsigned n, unsigned rot, int64_t step);

struct aa_arp {
    struct aa_arp_params p;
    uint8_t  held[AA_ARP_MAX_NOTES], held_count;        /* keys physically down, played order */
    uint8_t  played[AA_ARP_MAX_NOTES], count;           /* active set, played order */
    uint8_t  sorted[AA_ARP_MAX_NOTES];                  /* active set, ascending */
    uint8_t  latched_waiting;                           /* latch: next press starts a new set */
    int64_t  next_mt;                                   /* grid position of the next step to generate */
    int32_t  step_len;                                  /* engine ticks of the current rate */
    const struct aa_lanes *lanes;                       /* optional sequencer lanes (NULL = none) */
    const struct aa_harmony *harmony;                   /* shared harmony (NULL = keys only) */
    const struct aa_arp *mirror;                        /* AA_SRC_MIRROR source track */
    const struct aa_humanize *human;                    /* optional humanization (NULL = exact) */
    const struct aa_modmatrix *mods;                    /* optional modulation matrix */
    uint8_t  track_index;                               /* which matrix slots apply */
    int64_t  grid_limit;                                /* never generate steps at or after this grid position */
    uint8_t  mute;                                      /* keeps its position, plays nothing */
    struct aa_voicing hold_v;                           /* AA_FOLLOW_HOLD: chord captured when engaged */
    struct aa_chord   hold_chord;
    uint32_t steps_generated, notes_generated, dropped;
};

void aa_arp_init(struct aa_arp *a, const struct aa_arp_params *p);
void aa_arp_set_params(struct aa_arp *a, const struct aa_arp_params *p);
/* Restart at musical position mt (e.g. transport start = 0, or SPP/Continue).
 * The first generated step is the first step boundary at or after mt. */
void aa_arp_reset(struct aa_arp *a, int64_t mt);
void aa_arp_key(struct aa_arp *a, uint8_t note, uint8_t on);
void aa_arp_clear(struct aa_arp *a);
/* Pure function: the MIDI notes of step n (returns count, 0 = rest), before
 * lanes. aa_arp_step_notes_mod adds a lane degree offset (moves along the
 * arp's note sequence, carrying octaves) and an octave offset. */
unsigned aa_arp_step_notes(const struct aa_arp *a, int64_t n, uint8_t out[AA_ARP_MAX_NOTES * 4]);
unsigned aa_arp_step_notes_mod(const struct aa_arp *a, int64_t n, int pitch, int octave,
                               uint8_t out[AA_ARP_MAX_NOTES * 4]);
/* Capture the harmony's chord at mt for AA_FOLLOW_HOLD (done automatically when
 * follow switches to HOLD, at the current generation position). */
void aa_arp_hold_capture(struct aa_arp *a, int64_t mt);
/* Full pure evaluation of step n's pitches (source, follow mode, lanes, turns,
 * range) without rhythm: used for mirroring and by the UI. */
unsigned aa_arp_notes_at(const struct aa_arp *a, int64_t n, uint8_t out[AA_ARP_MAX_NOTES * 4]);
/* Queue all steps whose output time is before hw_horizon. Returns steps generated. */
unsigned aa_arp_generate(struct aa_arp *a, const struct aa_timebase *tb, int64_t hw_horizon,
                         struct aa_sched *s);

/* Counter-based hash used for position-addressed randomness. */
uint32_t aa_hash32(uint32_t x);

#endif
