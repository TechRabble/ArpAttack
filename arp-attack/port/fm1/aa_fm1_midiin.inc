/* SPDX-License-Identifier: GPL-3.0-only WITH GPL-3.0-linking-exception
 * Arp Attack - FM-1 port: MIDI in. Included by aa_fm1_ui.c after the pages.
 *
 * Play an external keyboard or controller into Arp Attack the way a hardware
 * MIDI arpeggiator works: the notes held on the input channel (GLO > MIDI IN)
 * are the chord every track follows, as if played on the FM-1's own keys.
 *  - KEYS PLAY: with the transport stopped, the first note starts it and
 *    releasing every note stops it (hold to play). LATCH: the first note
 *    starts it and the chord stays after release (PLAY stops).
 *  - Sustain (CC 64) holds released notes until the pedal comes up.
 *  - 1-KEY TRIAD / 7TH: one note plays the chord built on it from the key's
 *    scale (the newest note wins).
 *  - Other CCs on the input channel feed the modulation matrix's CC source.
 *  - GLO > CLOCK EXT follows incoming MIDI clock, Start, Continue, Stop and
 *    Song Position (aa_clockin), and sends no clock or transport itself.
 * Everything else (other channels, pitch bend, programs) goes to the kit's
 * router as before, so it still plays the FM-1's own sounds. Notes taken here
 * never reach the synth directly, so nothing sounds twice, and Arp Attack's
 * own output never comes back in (it does not pass through the router).
 *
 * The SDK calls fm1_app_midi_received on its MIDI routing task: it only
 * timestamps the message into a ring; the control pass (midi_in_pass) does
 * the work. The kit's handler is midi_router.c's, renamed at build time
 * (-Dfm1_app_midi_received=aa_kit_midi_received).
 */
#include "aa_clockin.h"

void aa_kit_midi_received(unsigned source, const uint8_t *m, size_t n);

#define MI_RING 64u
static uint32_t mi_t[MI_RING], mi_m[MI_RING];
static volatile unsigned mi_w, mi_r;
static uint8_t mi_ref[128];                  /* presses into the engine per note (one-finger chords share notes) */
static uint8_t mi_down[16], mi_sus[16];      /* held by the controller / released under the pedal */
static uint8_t mi_held, mi_pedal, mi_started;
static uint8_t of_root = 0xff, of_n, of_note[4];
static struct aa_clockin clk;
static uint8_t clk_wait, clk_cont;           /* Start/Continue seen: begin on the next pulse */
static int64_t clk_spp_mt;
static uint32_t clk_fix_ms;
static int64_t clk_err;                      /* last phase error seen (engine ticks) */

static int mi_ours(unsigned source, const uint8_t *m)
{
    static const uint8_t from[4] = {7u, 1u << FM1_MIDI_USB, 1u << FM1_MIDI_BLE, 1u << FM1_MIDI_DIN};
    if (!(from[settings.in_port & 3u] & (1u << source))) return 0;
    unsigned s = m[0];
    if (s >= 0xf0) return settings.clock_ext && (s == 0xf8 || s == 0xfa || s == 0xfb || s == 0xfc || s == 0xf2);
    if ((s & 0xe0) != 0x80 && (s & 0xf0) != 0xb0) return 0;     /* notes and CCs only */
    return settings.in_ch >= 16 || (s & 15u) == settings.in_ch;
}

void fm1_app_midi_received(unsigned source, const uint8_t *m, size_t n)
{
    if (calibrated && source < 3 && m && n && n <= 3 && mi_ours(source, m)) {
        unsigned w = mi_w;
        if (w - mi_r >= MI_RING) { ++mi_dropped; return; }
        mi_t[w % MI_RING] = fm1_device_ticks();
        mi_m[w % MI_RING] = (uint32_t)m[0] << 16 | (uint32_t)(n > 1 ? m[1] : 0) << 8 | (n > 2 ? m[2] : 0);
#ifndef FM1_HOST_TEST
        __asm__ volatile("csync" ::: "memory");
#endif
        mi_w = w + 1;
        return;
    }
    aa_kit_midi_received(source, m, n);
}

static void mi_key(int64_t t, unsigned note, unsigned on)
{
    if (on) { if (!mi_ref[note]++) aa_engine_key(&eng, t, (uint8_t)note, 1); }
    else if (mi_ref[note] && !--mi_ref[note]) aa_engine_key(&eng, t, (uint8_t)note, 0);
}

static void of_release(int64_t t)
{
    for (unsigned i = 0; i < of_n; ++i) mi_key(t, of_note[i], 0);
    of_n = 0; of_root = 0xff;
}

/* One finger: the triad or seventh chord on the note, from the key's scale. */
static void of_press(int64_t t, unsigned note)
{
    if (of_n) of_release(t);
    uint16_t sc = aa_rotate_mask(aa_scale_intervals(eng.harmony.scale_type), eng.harmony.key);
    int r = aa_snap_to_mask((int)note, sc);
    of_root = (uint8_t)note; of_n = settings.one_finger >= 2 ? 4 : 3;
    for (unsigned i = 0; i < of_n; ++i) {
        int x = aa_scale_step(r, 2 * (int)i, sc);
        of_note[i] = (uint8_t)clampv(x, 0, 127);
        mi_key(t, of_note[i], 1);
    }
}

static void mi_up(int64_t t, unsigned note)
{
    if (mi_held) --mi_held;
    if (settings.one_finger) { if (note == of_root) of_release(t); }
    else mi_key(t, note, 0);
    if (!mi_held && !settings.in_latch && mi_started && eng.running && !settings.clock_ext) {
        aa_engine_stop(&eng, send, 0);
        mi_started = 0;
    }
}

static void mi_note(int64_t t, unsigned note, unsigned on)
{
    uint8_t bit = (uint8_t)(1u << (note & 7u)), *d = &mi_down[note >> 3], *s = &mi_sus[note >> 3];
    if (on) {
        if (*s & bit) { *s &= (uint8_t)~bit; mi_up(t, note); }  /* played again under the pedal */
        if (*d & bit) return;
        *d |= bit; ++mi_held;
        if (!eng.running) aa_harmony_chain_stop(&eng.harmony);   /* the played chord replaces the progression */
        if (settings.one_finger) of_press(t, note); else mi_key(t, note, 1);
        if (!eng.running && !settings.clock_ext) {
            aa_engine_start(&eng, hw_now(), hw_hz_measured / 100);
            mi_started = 1;
        }
    } else {
        if (!(*d & bit)) return;
        *d &= (uint8_t)~bit;
        if (mi_pedal) *s |= bit; else mi_up(t, note);
    }
}

static void mi_all_up(int64_t t, int sustained_only)
{
    for (unsigned n = 0; n < 128; ++n) {
        uint8_t bit = (uint8_t)(1u << (n & 7u));
        if (mi_sus[n >> 3] & bit) { mi_sus[n >> 3] &= (uint8_t)~bit; mi_up(t, n); }
        if (!sustained_only && (mi_down[n >> 3] & bit)) { mi_down[n >> 3] &= (uint8_t)~bit; mi_up(t, n); }
    }
}

static void mi_clock(int64_t t, unsigned s, unsigned a, unsigned b)
{
    switch (s) {
    case 0xf8:
        aa_clockin_pulse(&clk, t);
        if (clk_wait) {
            clk_wait = 0;
            uint32_t mb = aa_clockin_mbpm(&clk);
            if (mb) aa_engine_set_tempo(&eng, aa_clamp_mbpm(mb));
            if (clk_cont) aa_engine_continue(&eng, t, clk_spp_mt, 0); else aa_engine_start(&eng, t, 0);
            clk_fix_ms = fm1_millis();
        }
        break;
    case 0xfa: if (eng.running) aa_engine_stop(&eng, send, 0);
        aa_clockin_start(&clk); clk_spp_mt = 0; clk_wait = 1; clk_cont = 0; break;
    case 0xfb: if (!eng.running) { clk_wait = 1; clk_cont = 1; } break;
    case 0xfc: clk_wait = 0; if (eng.running) aa_engine_stop(&eng, send, 0); break;
    default: {                                                   /* 0xf2 Song Position */
        uint32_t spp = a | b << 7;
        aa_clockin_spp(&clk, spp); clk_spp_mt = (int64_t)spp * 6 * AA_CLOCK_DIV; break; }
    }
}

/* Keep the engine on the incoming clock: tempo from the follower, plus a
 * small, bounded nudge that pulls the phase in over about a quarter second. */
static void clk_follow(int64_t now)
{
    if (aa_clockin_poll(&clk, now) == AA_CLK_LOST) {
        if (eng.running) { aa_engine_stop(&eng, send, 0); say("NO CLOCK"); }
        return;
    }
    uint32_t ms = fm1_millis(), mb = aa_clockin_mbpm(&clk);
    if (!eng.running || !mb || clk.state != AA_CLK_LOCKED || ms - clk_fix_ms < 20u) return;
    clk_fix_ms = ms;
    int64_t err = aa_clockin_mt(&clk, now) - aa_timebase_mt(&eng.tb, now);   /* + : the engine is behind */
    clk_err = err;
    if (err > AA_PPQN || err < -AA_PPQN) {                   /* more than a beat out: jump there */
        aa_engine_stop(&eng, send, 0);
        aa_engine_continue(&eng, now, aa_clockin_mt(&clk, now), 0);
        return;
    }
    int64_t adj = err * 250, lim = (int64_t)mb * 3 / 100;
    if (adj > lim) adj = lim;
    if (adj < -lim) adj = -lim;
    uint32_t want = aa_clamp_mbpm((uint32_t)((int64_t)mb + adj));
    if (want != eng.tb.mbpm) aa_engine_set_tempo(&eng, want);
}

static void midi_in_pass(void)
{
    unsigned r = mi_r, w = mi_w;
    int64_t now = hw_now();
    uint32_t now32 = fm1_device_ticks();
    for (; r != w; ++r) {
        uint32_t m = mi_m[r % MI_RING];
        int64_t t = now - (int64_t)(uint32_t)(now32 - mi_t[r % MI_RING]);   /* arrival time */
        unsigned s = m >> 16, a = (m >> 8) & 127u, b = m & 127u;
        ++mi_count;
        if (s >= 0xf0) mi_clock(t, s, a, b);
        else if ((s & 0xf0) == 0xb0) {
            if (a == 64) { mi_pedal = b >= 64; if (!mi_pedal) mi_all_up(t, 1); }
            else if (a == 120 || a == 123) mi_all_up(t, 0);
            else aa_engine_cc_in(&eng, (uint8_t)a, (uint8_t)b);
        } else mi_note(t, a, (s & 0xf0) == 0x90 && b);
    }
    mi_r = r;
    if (settings.clock_ext) clk_follow(now);
}
