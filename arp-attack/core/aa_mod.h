/* SPDX-License-Identifier: GPL-3.0-only
 * Arp Attack - modulation matrix (Phase 2 section 5.6).
 *
 * Sources produce values in Q15 (-32767..32767 bipolar, 0..32767 unipolar).
 * LFOs, random generators, the phrase envelope and phrase position are pure
 * functions of the musical position, so modulation repeats exactly after
 * Continue/SPP and is evaluated when an event is generated, at the event's
 * own position: modulation can never move the clock. Macros and incoming CC
 * are live values. 8 slots map a source to a destination on one track or all
 * tracks, with a depth of -100..100 %.
 */
#ifndef AA_MOD_H
#define AA_MOD_H
#include <stdint.h>

#define AA_LFOS 4
#define AA_RANDOMS 2
#define AA_MACROS 4
#define AA_CC_SOURCES 4
#define AA_MOD_SLOTS 8
#define AA_Q15 32767

enum aa_lfo_shape { AA_SHAPE_SINE, AA_SHAPE_TRIANGLE, AA_SHAPE_SAW_UP, AA_SHAPE_SAW_DOWN, AA_SHAPE_SQUARE,
                    AA_SHAPE_COUNT };
struct aa_lfo { uint8_t shape, unipolar; uint32_t period; uint32_t phase; };     /* engine ticks */
struct aa_random { uint8_t smooth; uint32_t period; uint32_t seed; };             /* S&H or smoothed */
struct aa_env { uint32_t attack, decay; };                                          /* per phrase, engine ticks */

enum aa_mod_source {
    AA_MS_NONE,
    AA_MS_LFO1, AA_MS_LFO2, AA_MS_LFO3, AA_MS_LFO4,
    AA_MS_RANDOM1, AA_MS_RANDOM2,
    AA_MS_ENVELOPE,          /* attack/decay restarted at every phrase start (unipolar) */
    AA_MS_PHRASE,            /* ramp 0..1 across the phrase (unipolar) */
    AA_MS_MACRO1, AA_MS_MACRO2, AA_MS_MACRO3, AA_MS_MACRO4,   /* 0..127 performance controls */
    AA_MS_CC1, AA_MS_CC2, AA_MS_CC3, AA_MS_CC4,               /* incoming MIDI CC */
    AA_MS_LANE,              /* the track's own MOD lane value (0..127) at the step */
    AA_MS_COUNT
};
enum aa_mod_dest {
    AA_MD_NONE,
    AA_MD_VELOCITY,          /* +/-64 */
    AA_MD_GATE,              /* +/-100 % of the step */
    AA_MD_TRANSPOSE,         /* +/-12 semitones */
    AA_MD_OCTAVE,            /* +/-2 */
    AA_MD_SWING,             /* +/-50 % */
    AA_MD_TIMING,            /* +/-48/96 of a step (like the DELAY lane) */
    AA_MD_DENSITY,           /* +/-100 % of steps kept */
    AA_MD_PROB,              /* extra skip chance, up to 100 % (positive side only) */
    AA_MD_RATCHET,           /* +/-4 hits */
    AA_MD_MUTATION,          /* +/-100 mutation depth (applied per generation block) */
    AA_MD_CC_OUT,            /* sends CC `param` = 64 + value, at each step */
    AA_MD_SLOT_DEPTH,        /* +/-100 added to the depth of slot `param` (one level) */
    AA_MD_COUNT
};

struct aa_mod_slot { uint8_t source, dest, track, param; int8_t depth; uint8_t enabled; };  /* track 0xFF = all */
#define AA_ALL_TRACKS 0xFF

struct aa_modmatrix {
    struct aa_lfo    lfo[AA_LFOS];
    struct aa_random rnd[AA_RANDOMS];
    struct aa_env    env;
    uint32_t phrase;                         /* phrase length, engine ticks (0 = 4 bars) */
    uint8_t  macro[AA_MACROS];               /* 0..127 */
    uint8_t  cc_number[AA_CC_SOURCES], cc_value[AA_CC_SOURCES];
    struct aa_mod_slot slot[AA_MOD_SLOTS];
};

/* Summed effect on one track at one step. */
struct aa_mod_out {
    int16_t velocity, gate, transpose, octave, swing, timing, density, prob, ratchet, mutation;
    int16_t cc_num[2], cc_val[2];            /* up to two CC_OUT messages per step; num -1 = none */
};

void    aa_mod_init(struct aa_modmatrix *m);
int32_t aa_lfo_value(const struct aa_lfo *l, int64_t mt);
int32_t aa_random_value(const struct aa_random *r, int64_t mt);
int32_t aa_mod_source_value(const struct aa_modmatrix *m, unsigned source, int64_t mt, int lane_value);
/* lane_value: the track's MOD lane value at this step (or -1 when unused). */
void    aa_mod_eval(const struct aa_modmatrix *m, unsigned track, int64_t mt, int lane_value, struct aa_mod_out *out);
/* Feed an incoming CC: updates every CC source listening to that number. */
void    aa_mod_cc_in(struct aa_modmatrix *m, uint8_t cc, uint8_t value);

#endif
