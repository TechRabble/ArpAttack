/* SPDX-License-Identifier: GPL-3.0-only
 * Arp Attack - shared harmony engine (Phase 2 section 5.3).
 *
 * Pitch-class sets are 12-bit masks (bit 0 = C). The harmony holds the
 * current chord, an optional pending chord that takes effect at a musical
 * position (quantized live input), a scale, chord memory slots and a
 * tick-addressed chord chain. chord_at(mt) / voicing_at(mt) are pure
 * functions of the state and the position, so tracks reading the harmony
 * at their own step positions all agree.
 */
#ifndef AA_HARMONY_H
#define AA_HARMONY_H
#include <stdint.h>

#define AA_VOICE_MAX   8
#define AA_CHAIN_LINKS 32
#define AA_MEMORY_SLOTS 16

enum aa_root_mode { AA_ROOT_LOWEST, AA_ROOT_DETECT };

struct aa_chord {
    uint16_t mask;        /* absolute pitch classes */
    uint8_t  root;        /* pitch class 0..11 */
    uint8_t  bass;        /* pitch class of the lowest played note */
    uint8_t  type;        /* index into the chord table (aa_chord_name) */
    uint8_t  valid;
};
struct aa_voicing { uint8_t note[AA_VOICE_MAX]; uint8_t count; };   /* ascending MIDI notes */

struct aa_link { uint8_t type, root; int8_t position; uint8_t pad; uint32_t length; };  /* length in engine ticks */

/* Chord changes are kept with the position they start at, so a read of an
 * earlier position (a delayed/mirrored track, a late generator) still gets
 * the chord that was sounding there. The newest AA_HARMONY_HISTORY are kept. */
#define AA_HARMONY_HISTORY 4
struct aa_harmony_entry { int64_t mt; struct aa_chord chord; struct aa_voicing v; };

struct aa_harmony {
    struct aa_harmony_entry hist[AA_HARMONY_HISTORY];   /* ascending mt; hist[0] covers all earlier */
    uint8_t  hist_count;
    /* Scale: absolute mask; AUTO refits it to each new chord within the key. */
    uint16_t scale_mask;
    uint8_t  key, scale_type, scale_auto;
    uint8_t  base_note;         /* octave anchor, always a C (36, 48, 60...): chords are voiced
                                   from their root above it, e.g. 48 puts Dm9 at D3 F3 A3 C4 E4 */
    uint8_t  voice_leading;     /* choose the inversion nearest the previous voicing */
    uint8_t  root_mode;         /* enum aa_root_mode for recognition */
    /* Chord chain (ARP-style, tick-addressed): plays while active. */
    struct aa_link    chain[AA_CHAIN_LINKS];
    struct aa_voicing chain_v[AA_CHAIN_LINKS];
    uint8_t  chain_len, chain_active;
    int64_t  chain_origin, chain_total, chain_end;   /* chain plays for origin <= mt < end */
    /* Chord memory (Cthulhu-style): one key plays a stored chord. */
    struct aa_chord memory[AA_MEMORY_SLOTS];
};

/* Chord table and scales. */
unsigned    aa_chord_types(void);
const char *aa_chord_name(unsigned type);
uint16_t    aa_chord_intervals(unsigned type);          /* mask relative to root */
enum { AA_SCALE_MAJOR, AA_SCALE_MINOR, AA_SCALE_DORIAN, AA_SCALE_PHRYGIAN, AA_SCALE_LYDIAN,
       AA_SCALE_MIXOLYDIAN, AA_SCALE_LOCRIAN, AA_SCALE_HARM_MINOR, AA_SCALE_MEL_MINOR,
       AA_SCALE_PENTA_MAJOR, AA_SCALE_PENTA_MINOR, AA_SCALE_BLUES, AA_SCALE_WHOLE_TONE,
       AA_SCALE_CHROMATIC, AA_SCALE_COUNT };
uint16_t    aa_scale_intervals(unsigned scale);
uint16_t    aa_rotate_mask(uint16_t rel, unsigned root);  /* relative -> absolute */

/* Recognition from played notes (any octave, any order). */
struct aa_chord aa_chord_recognize(const uint8_t *notes, unsigned count, unsigned root_mode);
struct aa_chord aa_chord_make(unsigned type, unsigned root);
/* Root-position voicing at base_note, then `inversion` notes moved up an octave. */
void aa_chord_voice(const struct aa_chord *c, unsigned base_note, int inversion, struct aa_voicing *v);
/* The inversion/octave of c nearest to prev (total semitone movement). */
void aa_chord_voice_lead(const struct aa_chord *c, const struct aa_voicing *prev, unsigned base_note,
                         struct aa_voicing *v);

void aa_harmony_init(struct aa_harmony *h, unsigned key, unsigned scale_type);
/* Set the chord for all positions (history cleared), e.g. while stopped. */
void aa_harmony_set(struct aa_harmony *h, const struct aa_chord *c);
/* Request a chord change from live input arriving at arrival_mt. With a grid
 * (engine ticks, 0 = none) the change is quantized: a change arriving within
 * `tolerance` ticks after a grid line takes that grid line, otherwise the next
 * one. A change replaces any not-yet-started change at or after it. Steps
 * already generated keep their chord. Returns the effective mt. */
int64_t aa_harmony_request(struct aa_harmony *h, const struct aa_chord *c, int64_t arrival_mt,
                           int64_t grid, int64_t tolerance);
const struct aa_chord   *aa_harmony_chord_at(const struct aa_harmony *h, int64_t mt);
const struct aa_voicing *aa_harmony_voicing_at(const struct aa_harmony *h, int64_t mt);
/* Scale in effect at mt (AUTO refits per chord; otherwise the fixed scale). */
uint16_t aa_harmony_scale_at(const struct aa_harmony *h, int64_t mt);

/* Chain: links played in order from origin, repeating. Voicings are computed
 * once (voice-led around the cycle) so chord_at(mt) stays a pure lookup. */
void aa_harmony_chain_set(struct aa_harmony *h, const struct aa_link *links, unsigned count, int64_t origin);
void aa_harmony_chain_stop(struct aa_harmony *h);

void aa_harmony_memory_store(struct aa_harmony *h, unsigned slot, const struct aa_chord *c);
const struct aa_chord *aa_harmony_memory(const struct aa_harmony *h, unsigned slot);

/* Pitch helpers. */
int  aa_snap_to_mask(int note, uint16_t mask);            /* nearest member, ties go down */
int  aa_scale_step(int note, int steps, uint16_t mask);   /* move by scale degrees */
uint32_t aa_chord_hash(const struct aa_chord *c);

#endif
