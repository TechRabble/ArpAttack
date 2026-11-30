/* SPDX-License-Identifier: GPL-3.0-only
 * Arp Attack - the engine: up to 4 tracks on one master clock and one shared
 * harmony, with transport, MIDI clock out and the dispatcher (Phase 2 build
 * order step 9). Platform code calls aa_engine_process() often (FM-1: on every
 * dispatcher wake) with the current hardware time and a send function.
 */
#ifndef AA_ENGINE_H
#define AA_ENGINE_H
#include "aa_arp.h"
#include "aa_clockout.h"

#define AA_TRACKS 8
#define AA_SCENES 8
#define AA_UNDO 8
#define AA_ACTIONS 32
#define AA_MACRO_TARGETS 8

/* When a performance change takes effect (Phase 2 section 5.8). */
enum aa_when { AA_WHEN_NOW, AA_WHEN_STEP, AA_WHEN_BEAT, AA_WHEN_BAR };
enum aa_action_type { AA_ACT_SCENE, AA_ACT_MUTE, AA_ACT_TRANSPOSE, AA_ACT_RATE, AA_ACT_FILL_ON, AA_ACT_FILL_OFF };
struct aa_action { int64_t mt; uint8_t type, track, arg; int8_t sarg; };

/* Momentary fills: applied while held, the exact previous state on release. */
enum aa_fill { AA_FILL_DOUBLE, AA_FILL_RATCHET, AA_FILL_OCTAVE, AA_FILL_FULL, AA_FILL_RANDOM, AA_FILL_COUNT };

/* Macro targets: one knob moves several parameters, each with its own range and curve. */
enum aa_macro_param { AA_MP_RATE, AA_MP_OCTAVES, AA_MP_GATE, AA_MP_VELOCITY, AA_MP_SWING, AA_MP_DENSITY,
                      AA_MP_TRANSPOSE, AA_MP_RATCHET, AA_MP_EUCLID_K, AA_MP_MUTATION, AA_MP_MORPH,
                      AA_MP_HUMAN_TIME, AA_MP_SLOT_DEPTH, AA_MP_COUNT };
enum aa_curve { AA_CURVE_LINEAR, AA_CURVE_EXP, AA_CURVE_LOG };
struct aa_macro_target { uint8_t enabled, param, track, curve, slot; int16_t min, max; };   /* track 0xFF = all */

/* A scene: every track's settings plus the macro positions (one undo entry too). */
struct aa_scene {
    struct aa_arp_params p[AA_TRACKS];
    uint8_t mute[AA_TRACKS], morph[AA_TRACKS], mutation[AA_TRACKS], macro[AA_MACROS];
    uint8_t valid;
};

struct aa_track {
    struct aa_arp      arp;
    struct aa_lanes    lanes;        /* pattern A (and the only one when not morphing) */
    struct aa_lanes    lanes_b;      /* pattern B for morphing */
    struct aa_lanes    lanes_play;   /* what plays while morphing */
    struct aa_arp_params p_a, p_b;   /* density/swing/gate/velocity morph endpoints */
    struct aa_humanize human;
    uint8_t solo, morph;
    uint8_t mutation_depth;          /* base depth when a matrix slot modulates mutation */
    struct aa_arp_params fill_saved; /* state to return to when the fill is released */
    uint8_t fill_active, fill_saved_mute;
};
struct aa_engine;
/* Morph track between pattern A (t = 0) and B (t = 255): lanes, density,
 * swing, gate and velocity. aa_engine_morph_begin snapshots A's parameters;
 * set lanes_b / p_b first. Changes apply to steps not yet generated. */
void aa_engine_morph_begin(struct aa_engine *e, unsigned track);
void aa_engine_morph(struct aa_engine *e, unsigned track, unsigned t);
/* Apply a humanize profile to a track, including the swing it suggests. */
void aa_engine_humanize_profile(struct aa_engine *e, unsigned track, unsigned profile);

struct aa_engine {
    struct aa_track    track[AA_TRACKS];
    struct aa_harmony  harmony;
    struct aa_modmatrix mods;
    struct aa_timebase tb;
    struct aa_clockout clock;
    struct aa_sched    sched;
    struct aa_ledger   ledger;
    struct aa_dispatch_stats stats;
    int64_t  hw_hz, lookahead;       /* hardware ticks */
    /* Events due up to this many ticks after hw_now go out now (0 = only due
     * events). The FM-1 interrupt wake arrives slightly early on purpose. */
    int64_t  dispatch_early;
    int64_t  horizon;                /* everything before this hw time is generated */
    uint8_t  running, clock_ports, transport_ports;
    /* Live keys: recognised into the shared harmony on each press, quantized to
     * grid/tolerance. Releasing keys keeps the chord (it changes on presses only). */
    uint8_t  keys[AA_ARP_MAX_NOTES], key_count;
    int32_t  key_grid, key_tolerance; /* engine ticks */
    /* Performance (Phase 2 section 5.7). */
    struct aa_action action[AA_ACTIONS];
    uint8_t  action_count;
    struct aa_macro_target macro_map[AA_MACROS][AA_MACRO_TARGETS];
    struct aa_scene scene[AA_SCENES];
    struct aa_scene undo[AA_UNDO];
    uint8_t  undo_count, frozen;
};

/* Queue a performance action to take effect at the next step/beat/bar of the
 * generation frontier (immediately when stopped). Returns its musical position,
 * or -1 if the queue is full. */
int64_t aa_engine_queue(struct aa_engine *e, uint8_t type, uint8_t track, uint8_t arg, int8_t sarg, unsigned when);
void aa_engine_scene_store(struct aa_engine *e, unsigned scene);
int64_t aa_engine_scene_recall(struct aa_engine *e, unsigned scene, unsigned when);
/* Fill on/off for a track (0xFF = all), quantized to `when` (usually STEP). */
int64_t aa_engine_fill(struct aa_engine *e, uint8_t track, unsigned type, uint8_t on, unsigned when);
/* Map macro m's target slot i; aa_engine_macro then moves every mapped parameter. */
void aa_engine_macro_map(struct aa_engine *e, unsigned macro, unsigned i, const struct aa_macro_target *t);
/* Snapshot the performance state for undo (the UI calls this when a gesture starts). */
void aa_engine_checkpoint(struct aa_engine *e);
int  aa_engine_undo(struct aa_engine *e);
/* Freeze: hold every track's current mutation generation (on), or let it evolve again. */
void aa_engine_freeze(struct aa_engine *e, uint8_t on);
/* Capture: make the mutation generation playing now the track's new original. */
void aa_engine_bake(struct aa_engine *e, unsigned track);

void aa_engine_init(struct aa_engine *e, int64_t hw_hz, uint32_t mbpm);
/* Start at musical position 0, `preroll` hw ticks from now (Start + first clock there). */
void aa_engine_start(struct aa_engine *e, int64_t hw_now, int64_t preroll);
/* Continue from musical position mt (e.g. after Song Position Pointer). */
void aa_engine_continue(struct aa_engine *e, int64_t hw_now, int64_t mt, int64_t preroll);
/* Stop now: drop queued events, send Stop, then note-off for everything sounding. */
void aa_engine_stop(struct aa_engine *e, aa_send_fn send, void *ctx);
void aa_engine_set_tempo(struct aa_engine *e, uint32_t mbpm);
/* Live key into the shared harmony (and into KEYS-mode tracks), at hw time. */
void aa_engine_key(struct aa_engine *e, int64_t hw_now, uint8_t note, uint8_t on);
void aa_engine_set_mute(struct aa_engine *e, unsigned track, uint8_t mute);
void aa_engine_set_solo(struct aa_engine *e, unsigned track, uint8_t solo);
/* Performance macros (0..127) and incoming CC for the modulation matrix. */
void aa_engine_macro(struct aa_engine *e, unsigned macro, uint8_t value);
void aa_engine_cc_in(struct aa_engine *e, uint8_t cc, uint8_t value);
/* Generate up to now + lookahead and send everything due. Returns messages sent. */
unsigned aa_engine_process(struct aa_engine *e, int64_t hw_now, aa_send_fn send, void *ctx);

#endif
