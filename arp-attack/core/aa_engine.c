/* SPDX-License-Identifier: GPL-3.0-only */
#include "aa_engine.h"
#include <string.h>

void aa_engine_init(struct aa_engine *e, int64_t hw_hz, uint32_t mbpm)
{
    memset(e, 0, sizeof *e);
    e->hw_hz = hw_hz;
    e->lookahead = hw_hz / 40;                         /* 25 ms (Phase 2 section 3.3) */
    aa_timebase_init(&e->tb, hw_hz, mbpm, 0, 0);
    aa_sched_init(&e->sched); e->sched.drop_late = e->hw_hz / 20;   /* overload policy: 50 ms */
    aa_ledger_init(&e->ledger);
    aa_harmony_init(&e->harmony, 0, AA_SCALE_MAJOR);
    aa_mod_init(&e->mods);
    e->key_grid = AA_PPQN;                             /* chord changes on the beat */
    e->key_tolerance = AA_PPQN / 4;                    /* up to a 1/16 late still counts */
    e->clock_ports = e->transport_ports = 1;
    for (unsigned t = 0; t < AA_TRACKS; ++t) {
        struct aa_arp_params p;
        memset(&p, 0, sizeof p);
        p.algo = AA_ARP_UP; p.rate = AA_RATE_1_16; p.octaves = 1; p.gate_pct = 50;
        p.velocity = 100; p.channel = (uint8_t)t; p.ports = 1; p.seed = 0x1000u + t;
        p.follow = AA_FOLLOW_REINTERPRET;
        aa_arp_init(&e->track[t].arp, &p);
        aa_lanes_init(&e->track[t].lanes);
        aa_lanes_init(&e->track[t].lanes_b);
        e->track[t].p_a = e->track[t].p_b = e->track[t].arp.p;
        e->track[t].arp.lanes = &e->track[t].lanes;
        e->track[t].arp.harmony = &e->harmony;
        e->track[t].arp.mods = &e->mods;
        e->track[t].arp.track_index = (uint8_t)t;
        aa_humanize_profile(&e->track[t].human, AA_PROFILE_STRAIGHT, 0x5eed0000u + t);
        e->track[t].arp.human = &e->track[t].human;
    }
}

void aa_engine_morph_begin(struct aa_engine *e, unsigned track)
{
    if (track >= AA_TRACKS) return;
    struct aa_track *t = &e->track[track];
    t->p_a = t->arp.p;
    t->morph = 0;
    t->lanes_play = t->lanes;
    t->arp.lanes = &t->lanes_play;
}

void aa_engine_morph(struct aa_engine *e, unsigned track, unsigned amount)
{
    if (track >= AA_TRACKS) return;
    struct aa_track *t = &e->track[track];
    if (amount > 255) amount = 255;
    t->morph = (uint8_t)amount;
    aa_lanes_morph(&t->lanes, &t->lanes_b, amount, t->arp.p.seed, &t->lanes_play);
    t->arp.lanes = &t->lanes_play;
    struct aa_arp_params p = t->arp.p;
    int da = t->p_a.density ? t->p_a.density : 100, db = t->p_b.density ? t->p_b.density : 100;
    p.density = (uint8_t)(da + (db - da) * (int)amount / 255);
    p.swing = (int8_t)(t->p_a.swing + (t->p_b.swing - t->p_a.swing) * (int)amount / 255);
    p.gate_pct = (uint8_t)(t->p_a.gate_pct + (t->p_b.gate_pct - t->p_a.gate_pct) * (int)amount / 255);
    p.velocity = (uint8_t)(t->p_a.velocity + (t->p_b.velocity - t->p_a.velocity) * (int)amount / 255);
    aa_arp_set_params(&t->arp, &p);
}

void aa_engine_humanize_profile(struct aa_engine *e, unsigned track, unsigned profile)
{
    if (track >= AA_TRACKS) return;
    struct aa_track *t = &e->track[track];
    int swing = aa_humanize_profile(&t->human, profile, t->human.seed);
    if (profile < AA_PROFILE_CUSTOM) {
        struct aa_arp_params p = t->arp.p;
        p.swing = (int8_t)swing;
        aa_arp_set_params(&t->arp, &p);
    }
}

static void restart(struct aa_engine *e, int64_t hw_at, int64_t mt, uint8_t status)
{
    /* Musical position mt sounds at hw_at: rebase the tempo map there. */
    e->tb.mt0 = mt; e->tb.hw0 = hw_at;
    aa_sched_init(&e->sched); e->sched.drop_late = e->hw_hz / 20;   /* overload policy: 50 ms */
    aa_clockout_reset(&e->clock, mt);
    for (unsigned t = 0; t < AA_TRACKS; ++t) aa_arp_reset(&e->track[t].arp, mt);
    if (e->transport_ports) aa_sched_push(&e->sched, hw_at, e->transport_ports, &status, 1);
    e->horizon = hw_at;
    e->action_count = 0;
    e->running = 1;
}

void aa_engine_start(struct aa_engine *e, int64_t hw_now, int64_t preroll)
{
    restart(e, hw_now + preroll, 0, 0xfa);
}

void aa_engine_continue(struct aa_engine *e, int64_t hw_now, int64_t mt, int64_t preroll)
{
    restart(e, hw_now + preroll, mt < 0 ? 0 : mt, 0xfb);
}

void aa_engine_stop(struct aa_engine *e, aa_send_fn send, void *ctx)
{
    static const uint8_t stop = 0xfc;
    e->running = 0;
    e->action_count = 0;                               /* pending performance actions are dropped */
    aa_sched_init(&e->sched); e->sched.drop_late = e->hw_hz / 20;   /* overload policy: 50 ms */                          /* queued notes never start */
    for (unsigned p = 0; p < AA_PORTS; ++p)
        if (e->transport_ports & (1u << p)) send(ctx, p, &stop, 1);
    aa_ledger_release(&e->ledger, (1u << AA_PORTS) - 1, 0xffff, send, ctx);
}

void aa_engine_set_tempo(struct aa_engine *e, uint32_t mbpm)
{
    if (e->running) aa_timebase_set_tempo_at_horizon(&e->tb, mbpm, e->horizon);
    else aa_timebase_set_tempo(&e->tb, mbpm, e->tb.mt0);
}

void aa_engine_key(struct aa_engine *e, int64_t hw_now, uint8_t note, uint8_t on)
{
    unsigned i;
    note &= 127;
    for (i = 0; i < e->key_count && e->keys[i] != note; ++i) {}
    if (on && i == e->key_count && e->key_count < AA_ARP_MAX_NOTES) e->keys[e->key_count++] = note;
    if (!on && i < e->key_count) { memmove(&e->keys[i], &e->keys[i + 1], e->key_count - i - 1u); --e->key_count; }
    for (unsigned t = 0; t < AA_TRACKS; ++t)
        if (e->track[t].arp.p.follow == AA_FOLLOW_KEYS) aa_arp_key(&e->track[t].arp, note, on);
    /* Chords change on key presses only: lifting fingers one by one must not
     * walk the harmony down through partial chords (F A C -> A C -> C). */
    if (!on || !e->key_count) return;
    struct aa_chord c = aa_chord_recognize(e->keys, e->key_count, e->harmony.root_mode);
    int64_t mt = e->running ? aa_timebase_mt(&e->tb, hw_now) : e->tb.mt0;
    if (e->running) aa_harmony_request(&e->harmony, &c, mt, e->key_grid, e->key_tolerance);
    else aa_harmony_set(&e->harmony, &c);
}

static void apply_mutes(struct aa_engine *e)
{
    uint8_t any_solo = 0;
    for (unsigned t = 0; t < AA_TRACKS; ++t) any_solo |= e->track[t].solo;
    for (unsigned t = 0; t < AA_TRACKS; ++t)
        if (any_solo) e->track[t].arp.mute = !e->track[t].solo;
}

void aa_engine_set_mute(struct aa_engine *e, unsigned track, uint8_t mute)
{
    if (track < AA_TRACKS) e->track[track].arp.mute = mute ? 1 : 0;
}

void aa_engine_set_solo(struct aa_engine *e, unsigned track, uint8_t solo)
{
    if (track >= AA_TRACKS) return;
    e->track[track].solo = solo ? 1 : 0;
    apply_mutes(e);
    uint8_t any = 0;
    for (unsigned t = 0; t < AA_TRACKS; ++t) any |= e->track[t].solo;
    if (!any) for (unsigned t = 0; t < AA_TRACKS; ++t) e->track[t].arp.mute = 0;
}

/* ---------------- performance ---------------- */

static void set_params(struct aa_engine *e, unsigned t, const struct aa_arp_params *p)
{
    aa_arp_set_params(&e->track[t].arp, p);
}

static void apply_macro_target(struct aa_engine *e, const struct aa_macro_target *m, unsigned value)
{
    /* x in 0..1024 after the curve */
    int32_t x = (int32_t)value * 1024 / 127;
    if (m->curve == AA_CURVE_EXP) x = x * x / 1024;
    else if (m->curve == AA_CURVE_LOG) x = 1024 - (1024 - x) * (1024 - x) / 1024;
    int32_t span = m->max - m->min;
    int32_t v = m->min + (span * x + (span >= 0 ? 512 : -512)) / 1024;
    for (unsigned t = 0; t < AA_TRACKS; ++t) {
        if (m->track != AA_ALL_TRACKS && m->track != t) continue;
        struct aa_track *tr = &e->track[t];
        struct aa_arp_params p = tr->arp.p;
        switch (m->param) {
        case AA_MP_RATE:       p.rate = (uint8_t)(v < 0 ? 0 : v > AA_RATE_1_64 ? AA_RATE_1_64 : v); break;
        case AA_MP_OCTAVES:    p.octaves = (uint8_t)v; break;
        case AA_MP_GATE:       p.gate_pct = (uint8_t)v; break;
        case AA_MP_VELOCITY:   p.velocity = (uint8_t)v; break;
        case AA_MP_SWING:      p.swing = (int8_t)v; break;
        case AA_MP_DENSITY:    p.density = (uint8_t)(v < 1 ? 1 : v); break;
        case AA_MP_TRANSPOSE:  p.transpose = (int8_t)v; break;
        case AA_MP_RATCHET:    p.ratchet = (uint8_t)(v < 0 ? 0 : v); break;
        case AA_MP_EUCLID_K:   p.euclid_k = (uint8_t)(v < 0 ? 0 : v); break;
        case AA_MP_MUTATION:
            tr->mutation_depth = (uint8_t)(v < 0 ? 0 : v > 100 ? 100 : v);
            tr->lanes.mut.depth = tr->lanes_play.mut.depth = tr->mutation_depth;
            continue;
        case AA_MP_MORPH:      if (tr->arp.lanes == &tr->lanes_play) aa_engine_morph(e, t, (unsigned)(v < 0 ? 0 : v)); continue;
        case AA_MP_HUMAN_TIME: tr->human.time_ms10 = (uint16_t)(v < 0 ? 0 : v); continue;
        case AA_MP_SLOT_DEPTH: if (m->slot < AA_MOD_SLOTS) e->mods.slot[m->slot].depth = (int8_t)v; continue;
        default: continue;
        }
        set_params(e, t, &p);
    }
}

void aa_engine_macro_map(struct aa_engine *e, unsigned macro, unsigned i, const struct aa_macro_target *t)
{
    if (macro < AA_MACROS && i < AA_MACRO_TARGETS) e->macro_map[macro][i] = *t;
}

void aa_engine_macro(struct aa_engine *e, unsigned macro, uint8_t value)
{
    if (macro >= AA_MACROS) return;
    e->mods.macro[macro] = value & 127;               /* also a modulation source */
    for (unsigned i = 0; i < AA_MACRO_TARGETS; ++i)
        if (e->macro_map[macro][i].enabled) apply_macro_target(e, &e->macro_map[macro][i], value & 127);
}

static void capture(const struct aa_engine *e, struct aa_scene *s)
{
    for (unsigned t = 0; t < AA_TRACKS; ++t) {
        const struct aa_track *tr = &e->track[t];
        s->p[t] = tr->fill_active ? tr->fill_saved : tr->arp.p;   /* never store a fill */
        s->mute[t] = tr->fill_active ? tr->fill_saved_mute : tr->arp.mute;
        s->morph[t] = tr->morph;
        s->mutation[t] = tr->lanes.mut.depth;
    }
    for (unsigned m = 0; m < AA_MACROS; ++m) s->macro[m] = e->mods.macro[m];
    s->valid = 1;
}

static void restore(struct aa_engine *e, const struct aa_scene *s)
{
    for (unsigned t = 0; t < AA_TRACKS; ++t) {
        struct aa_track *tr = &e->track[t];
        tr->fill_active = 0;
        set_params(e, t, &s->p[t]);
        tr->arp.mute = s->mute[t];
        tr->lanes.mut.depth = tr->lanes_play.mut.depth = tr->mutation_depth = s->mutation[t];
        if (tr->arp.lanes == &tr->lanes_play) aa_engine_morph(e, t, s->morph[t]);
        set_params(e, t, &s->p[t]);                     /* morph blends params: the scene's win */
    }
    for (unsigned m = 0; m < AA_MACROS; ++m) e->mods.macro[m] = s->macro[m];
}

void aa_engine_checkpoint(struct aa_engine *e)
{
    if (e->undo_count == AA_UNDO) {
        memmove(&e->undo[0], &e->undo[1], (AA_UNDO - 1) * sizeof e->undo[0]);
        --e->undo_count;
    }
    capture(e, &e->undo[e->undo_count++]);
}

int aa_engine_undo(struct aa_engine *e)
{
    if (!e->undo_count) return 0;
    restore(e, &e->undo[--e->undo_count]);
    return 1;
}

void aa_engine_scene_store(struct aa_engine *e, unsigned scene)
{
    if (scene < AA_SCENES) capture(e, &e->scene[scene]);
}

static void fill(struct aa_engine *e, unsigned t, unsigned type, uint8_t on)
{
    struct aa_track *tr = &e->track[t];
    if (on) {
        if (tr->fill_active) return;
        tr->fill_saved = tr->arp.p;
        tr->fill_saved_mute = tr->arp.mute;
        struct aa_arp_params p = tr->arp.p;
        switch (type) {
        case AA_FILL_DOUBLE:  if (p.rate < AA_RATE_1_64) p.rate = (uint8_t)(p.rate + 1); else if (p.rate >= AA_RATE_1_4T && p.rate < AA_RATE_1_32T) p.rate = (uint8_t)(p.rate + 1); break;
        case AA_FILL_RATCHET: p.ratchet = 3; break;
        case AA_FILL_OCTAVE:  p.transpose = (int8_t)(p.transpose + 12); break;
        case AA_FILL_FULL:    p.density = 100; p.euclid_n = 0; p.turn_size = 0; tr->arp.mute = 0; break;
        case AA_FILL_RANDOM:  p.algo = AA_ARP_RANDOM; if (p.octaves < 4) ++p.octaves; break;
        default: break;
        }
        set_params(e, t, &p);
        tr->fill_active = 1;
    } else if (tr->fill_active) {
        set_params(e, t, &tr->fill_saved);
        tr->arp.mute = tr->fill_saved_mute;
        tr->fill_active = 0;
    }
}

static void apply_action(struct aa_engine *e, const struct aa_action *a)
{
    for (unsigned t = 0; t < AA_TRACKS; ++t) {
        if (a->track != AA_ALL_TRACKS && a->track != t && a->type != AA_ACT_SCENE) continue;
        struct aa_arp_params p = e->track[t].arp.p;
        switch (a->type) {
        case AA_ACT_MUTE:      e->track[t].arp.mute = a->arg ? 1 : 0; break;
        case AA_ACT_TRANSPOSE: p.transpose = a->sarg; set_params(e, t, &p); break;
        case AA_ACT_RATE:      p.rate = a->arg; set_params(e, t, &p); break;
        case AA_ACT_FILL_ON:   fill(e, t, a->arg, 1); break;
        case AA_ACT_FILL_OFF:  fill(e, t, a->arg, 0); break;
        default: break;
        }
    }
    if (a->type == AA_ACT_SCENE && a->arg < AA_SCENES && e->scene[a->arg].valid) {
        aa_engine_checkpoint(e);
        restore(e, &e->scene[a->arg]);
    }
}

int64_t aa_engine_queue(struct aa_engine *e, uint8_t type, uint8_t track, uint8_t arg, int8_t sarg, unsigned when)
{
    struct aa_action a = {0, type, track, arg, sarg};
    if (!e->running) { apply_action(e, &a); return e->tb.mt0; }
    if (e->action_count >= AA_ACTIONS) return -1;
    /* Everything before the generation frontier is already queued for output. */
    int64_t frontier = aa_timebase_mt(&e->tb, e->horizon) + 1;
    static const int32_t grid[4] = {1, AA_PPQN / 4, AA_PPQN, 4 * AA_PPQN};
    int64_t g = grid[when < 4 ? when : 0];
    a.mt = (frontier + g - 1) / g * g;
    /* Keep the queue ordered by position (stable for equal positions). */
    unsigned i = e->action_count;
    while (i && e->action[i - 1].mt > a.mt) { e->action[i] = e->action[i - 1]; --i; }
    e->action[i] = a;
    ++e->action_count;
    return a.mt;
}

int64_t aa_engine_scene_recall(struct aa_engine *e, unsigned scene, unsigned when)
{
    return aa_engine_queue(e, AA_ACT_SCENE, AA_ALL_TRACKS, (uint8_t)scene, 0, when);
}

int64_t aa_engine_fill(struct aa_engine *e, uint8_t track, unsigned type, uint8_t on, unsigned when)
{
    return aa_engine_queue(e, on ? AA_ACT_FILL_ON : AA_ACT_FILL_OFF, track, (uint8_t)type, 0, when);
}

void aa_engine_freeze(struct aa_engine *e, uint8_t on)
{
    e->frozen = on ? 1 : 0;
    int64_t mt = aa_timebase_mt(&e->tb, e->horizon);
    for (unsigned t = 0; t < AA_TRACKS; ++t) {
        struct aa_track *tr = &e->track[t];
        int64_t n = mt / tr->arp.step_len;
        uint32_t g = aa_lanes_generation(&tr->lanes, n);
        tr->lanes.mut.frozen = tr->lanes_play.mut.frozen = e->frozen;
        tr->lanes.mut.freeze_gen = tr->lanes_play.mut.freeze_gen = (uint16_t)(g > 0xffff ? 0xffff : g);
    }
}

void aa_engine_bake(struct aa_engine *e, unsigned track)
{
    if (track >= AA_TRACKS) return;
    struct aa_track *tr = &e->track[track];
    int64_t n = aa_timebase_mt(&e->tb, e->horizon) / tr->arp.step_len;
    uint32_t g = aa_lanes_generation(&tr->lanes, n);
    for (unsigned l = 0; l < AA_LANES; ++l) {
        if (!(tr->lanes.mut.mask & (1u << l))) continue;
        int8_t v[AA_LANE_STEPS];
        for (unsigned i = 0; i < AA_LANE_STEPS; ++i) v[i] = aa_lane_mutated(&tr->lanes, l, i, g);
        memcpy(tr->lanes.lane[l].value, v, sizeof v);
    }
    /* The captured variation is now the original: stop mutating it. */
    tr->lanes.mut.depth = 0; tr->lanes.mut.frozen = 0; tr->mutation_depth = 0;
    if (tr->arp.lanes == &tr->lanes_play) aa_engine_morph(e, track, tr->morph);
}

void aa_engine_cc_in(struct aa_engine *e, uint8_t cc, uint8_t value)
{
    aa_mod_cc_in(&e->mods, cc, value);
}

unsigned aa_engine_process(struct aa_engine *e, int64_t hw_now, aa_send_fn send, void *ctx)
{
    if (e->running) {
        int64_t horizon = hw_now + e->lookahead;
        if (horizon > e->horizon) {
            /* Mutation depth is modulated per generation block, not per step. */
            int mut_slot = 0;
            for (unsigned i = 0; i < AA_MOD_SLOTS; ++i)
                mut_slot |= e->mods.slot[i].enabled && e->mods.slot[i].dest == AA_MD_MUTATION;
            if (mut_slot) {
                int64_t mt = aa_timebase_mt(&e->tb, horizon);
                for (unsigned t = 0; t < AA_TRACKS; ++t) {
                    struct aa_mod_out mo;
                    aa_mod_eval(&e->mods, t, mt, -1, &mo);
                    int d = e->track[t].mutation_depth + mo.mutation;
                    uint8_t depth = (uint8_t)(d < 0 ? 0 : d > 100 ? 100 : d);
                    e->track[t].lanes.mut.depth = depth;
                    e->track[t].lanes_play.mut.depth = depth;
                }
            }
            aa_clockout_generate(&e->clock, &e->tb, horizon, &e->sched, e->clock_ports);
            /* Quantized actions: every track generates the steps before the
             * action's position with the old settings, then the action applies,
             * then generation continues. */
            while (e->action_count && aa_timebase_hw(&e->tb, e->action[0].mt) < horizon) {
                struct aa_action a = e->action[0];
                for (unsigned t = 0; t < AA_TRACKS; ++t) {
                    e->track[t].arp.grid_limit = a.mt;
                    aa_arp_generate(&e->track[t].arp, &e->tb, horizon, &e->sched);
                    e->track[t].arp.grid_limit = INT64_MAX;
                }
                memmove(&e->action[0], &e->action[1], (size_t)(e->action_count - 1) * sizeof e->action[0]);
                --e->action_count;
                apply_action(e, &a);
            }
            for (unsigned t = 0; t < AA_TRACKS; ++t)
                aa_arp_generate(&e->track[t].arp, &e->tb, horizon, &e->sched);
            e->horizon = horizon;
        }
    }
    return aa_dispatch(&e->sched, &e->ledger, hw_now, e->dispatch_early, e->hw_hz / 1000000, send, ctx, &e->stats);
}
