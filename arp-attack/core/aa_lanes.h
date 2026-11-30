/* SPDX-License-Identifier: GPL-3.0-only
 * Arp Attack - sequencer lanes (Phase 2 section 5.5).
 *
 * Up to 8 lanes per track, each with its own length (1..32, or SYNC to the
 * track length), rotation, direction and step divisor, so lanes of different
 * lengths drift against each other (polymeter). Every value is a pure function
 * of (lanes, seed, track step n): position-addressed, like the arp itself.
 * Value 0 is neutral in every lane, so a cleared lane changes nothing.
 */
#ifndef AA_LANES_H
#define AA_LANES_H
#include <stdint.h>

#define AA_LANE_STEPS 32
enum aa_lane_type {
    AA_LANE_PITCH,      /* degree offset within the arp's note sequence, +/-32 */
    AA_LANE_VELOCITY,   /* velocity offset; AA_VEL_ACCENT = 127, AA_VEL_MUTE = -128 */
    AA_LANE_GATE,       /* gate offset in % of a step; AA_GATE_TIE, AA_GATE_SLIDE */
    AA_LANE_OCTAVE,     /* octave offset, +/-4 */
    AA_LANE_PROB,       /* chance reduction in %: 0 = always plays, 100 = never */
    AA_LANE_RATCHET,    /* extra repeats inside the step, 0..7 */
    AA_LANE_DELAY,      /* timing offset in 1/96 of a step, +/-48 */
    AA_LANE_MOD,        /* CC value 0..127 sent on the track's mod CC */
    AA_LANES
};
#define AA_VEL_ACCENT   127
#define AA_VEL_MUTE     (-128)
#define AA_GATE_TIE     127     /* this step continues the previous note */
#define AA_GATE_SLIDE   126     /* legato: overlap into the next step */
#define AA_CC_OFF       255

enum aa_lane_dir { AA_DIR_FWD, AA_DIR_REV, AA_DIR_PINGPONG, AA_DIR_RANDOM, AA_DIR_COUNT };

struct aa_lane {                 /* 40 bytes, as in the Phase 2 pattern format */
    int8_t  value[AA_LANE_STEPS];
    uint8_t length;              /* 0 = SYNC to track length, else 1..32 */
    uint8_t rotation;            /* 0..31 */
    uint8_t direction;           /* enum aa_lane_dir */
    uint8_t divisor;             /* lane advances every divisor track steps, 1..16 (0 = 1) */
    uint8_t lock_mask[4];        /* steps protected from mutation/humanize (later phases) */
};

/* Mutation (Phase 2 section 5.6): what may change (mask of lanes), how much
 * (depth = % of unlocked steps changed per generation), how often (a new
 * generation every `every` passes of the track length), what must stay
 * (each lane's lock_mask), and freeze. The stored values are the "ghost"
 * original and are never overwritten: generation g's value is computed from
 * the ghost, the seed and g, so generation 0 is always the original and any
 * position can be recomputed (resume, Continue, undo = depth 0). Each
 * generation is a variation of the original, not of the previous one, so the
 * pattern keeps its identity. */
struct aa_mutation {
    uint8_t  mask;               /* lanes that may mutate */
    uint8_t  depth;              /* 0..100 */
    uint8_t  every;              /* passes per generation (0 = 1) */
    uint8_t  frozen;             /* hold generation freeze_gen */
    uint16_t freeze_gen;
    uint32_t seed;
};

struct aa_lanes {
    struct aa_lane lane[AA_LANES];
    uint8_t track_length;        /* 1..32, used by SYNC lanes and mutation (0 = 16) */
    uint8_t mod_cc;              /* CC number for the MOD lane, AA_CC_OFF = disabled */
    uint8_t enabled;             /* bit mask of lanes in use (cleared lanes cost nothing) */
    struct aa_mutation mut;
};

/* Mutation generation in effect at track step n. */
uint32_t aa_lanes_generation(const struct aa_lanes *l, int64_t n);
/* Value of lane step idx in mutation generation g (the ghost value when not mutating). */
int8_t aa_lane_mutated(const struct aa_lanes *l, unsigned lane, unsigned idx, uint32_t g);
/* Fill a lane with a seeded pattern for its type (UNA-style GENERATE): stray
 * 0 gives the flat baseline, 100 the widest variation. Locked steps kept. */
void aa_lane_generate(struct aa_lane *lane, unsigned type, unsigned length, uint32_t seed, unsigned stray);
/* Morph between two lane sets: t = 0 is A, 255 is B. Numeric values are
 * interpolated; special values (tie, slide, accent, mute) and enables switch
 * per step at a seeded threshold, so as t rises steps change over one by one
 * in a stable order. */
void aa_lanes_morph(const struct aa_lanes *a, const struct aa_lanes *b, unsigned t, uint32_t seed,
                    struct aa_lanes *out);

/* What the lanes do to one track step. */
struct aa_step_mod {
    int8_t  pitch, octave, delay;
    int16_t velocity_delta, gate_delta;
    uint8_t accent, mute, tie, slide, skip, ratchets;
    int16_t cc;                  /* -1 = none */
    int16_t transpose, density_delta, swing_delta;   /* from the modulation matrix */
};

void   aa_lanes_init(struct aa_lanes *l);
void   aa_lane_clear(struct aa_lane *lane);
/* Index into the lane's values for track step n (n >= 0). */
unsigned aa_lane_index(const struct aa_lanes *l, unsigned lane, int64_t n, uint32_t seed);
int8_t aa_lane_value(const struct aa_lanes *l, unsigned lane, int64_t n, uint32_t seed);
/* Combine all enabled lanes for step n. l may be NULL (all neutral). */
void   aa_lanes_step(const struct aa_lanes *l, int64_t n, uint32_t seed, struct aa_step_mod *m);
/* Number of following steps tied onto step n (TIE values in the gate lane). */
unsigned aa_lanes_ties_after(const struct aa_lanes *l, int64_t n, uint32_t seed);

#endif
