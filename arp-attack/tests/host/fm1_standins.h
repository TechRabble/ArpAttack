/* SPDX-License-Identifier: GPL-3.0-only
 * Stand-ins for the FM-1 SDK and synth calls the port makes, shared by the
 * host tests that run the real port (test_port_host.c, test_walkthrough.c).
 * pass() is one control pass: the SDK calls groove_screen_control every 10 ms. */
#ifndef FM1_STANDINS_H
#define FM1_STANDINS_H
#include "instrument.h"
#include <string.h>
/* ---- SDK stand-ins ---- */
static uint64_t sim_ticks;                    /* 24 MHz */
static uint32_t keys_now, buttons_now;
static int16_t enc_now[7];
static unsigned synth_queue, synth_cap = 63,   /* the V14 library: 64-entry ring */ posts, post_fail, usb_sends;
static unsigned posts_on;
/* Per synth track (by MIDI channel): note-ons, and the distinct note lengths seen. */
static unsigned ch_on[16], ch_lens[16][24], ch_nlens[16];
static unsigned ch_lo[16] = {128,128,128,128,128,128,128,128,128,128,128,128,128,128,128,128}, ch_hi[16], ch_pcs[16];
static uint64_t ch_start[16][128];
static unsigned track_of_channel(unsigned ch) { return ch == 9 ? 7u : ch; }

uint32_t fm1_device_ticks(void) { return (uint32_t)sim_ticks; }
uint32_t fm1_millis(void) { return (uint32_t)(sim_ticks / 24000); }
void fm1_controls_init(void) {}
void fm1_controls_read(struct fm1_controls *s)
{ memset(s, 0, sizeof *s); s->keys = keys_now; s->buttons = buttons_now; memcpy(s->encoders, enc_now, sizeof enc_now); memset(enc_now, 0, sizeof enc_now); }
void fm1_led_set(unsigned key, int on) { (void)key; (void)on; }
void fm1_screen_init(void) {}
void fm1_screen_fill(unsigned x, unsigned y, unsigned w, unsigned h, uint16_t c) { (void)x; (void)y; (void)w; (void)h; (void)c; }
int fm1_screen_blit(unsigned x, unsigned y, unsigned w, unsigned h, const uint16_t *p, size_t n)
{ (void)x; (void)y; (void)w; (void)h; (void)p; (void)n; return 0; }
int groove_master_update(unsigned adc) { (void)adc; return 0; }
int fm1_midi_post(const uint8_t *m, size_t n)
{
    (void)n;
    if (synth_queue >= synth_cap) { ++post_fail; return -1; }
    ++synth_queue; ++posts;
    unsigned ch = m[0] & 15u, t = track_of_channel(ch);
    if ((m[0] & 0xf0) == 0x90 && m[2]) {
        ++posts_on; ++ch_on[t]; ch_start[t][m[1] & 127] = sim_ticks;
        if (m[1] < ch_lo[t]) ch_lo[t] = m[1];
        if (m[1] > ch_hi[t]) ch_hi[t] = m[1];
        ch_pcs[t] |= 1u << (m[1] % 12);
    }
    else if ((m[0] & 0xf0) == 0x80 || ((m[0] & 0xf0) == 0x90 && !m[2])) {
        if (ch_start[t][m[1] & 127]) {
            unsigned len10 = (unsigned)((sim_ticks - ch_start[t][m[1] & 127]) / 240000u);   /* 10 ms units */
            int seen = 0;
            for (unsigned i = 0; i < ch_nlens[t]; ++i) seen |= ch_lens[t][i] == len10;
            if (!seen && ch_nlens[t] < 24) ch_lens[t][ch_nlens[t]++] = len10;
            ch_start[t][m[1] & 127] = 0;
        }
    }
    return 0;
}
uint32_t fm1_flash_size(void) { return 0; }             /* no user Flash: settings use defaults */
int fm1_flash_read(uint32_t o, void *d, size_t n) { (void)o; (void)d; (void)n; return -6; }
int fm1_flash_write(uint32_t o, const void *d, size_t n) { (void)o; (void)d; (void)n; return -6; }
int fm1_flash_erase(uint32_t o) { (void)o; return -6; }
/* Synth stand-ins: eight tracks with a type, program, volume and sends. */
static struct groove_view synth[8]; static uint8_t sends[8][2]; static unsigned factory_loaded = 99;
void groove_get_view(unsigned t, unsigned step, struct groove_view *v) { (void)step; *v = synth[t & 7]; }
int groove_source_set(unsigned t, unsigned type) { synth[t & 7].type = (uint8_t)type; return 0; }
void groove_control_edit(unsigned t, int prog, int vol, int cut)
{ (void)cut; synth[t & 7].program = (uint8_t)(synth[t & 7].program + prog); synth[t & 7].volume = (uint8_t)(synth[t & 7].volume + vol); }
void groove_sends_get(unsigned t, uint8_t v[2]) { v[0] = sends[t & 7][0]; v[1] = sends[t & 7][1]; }
void groove_sends_edit(unsigned t, unsigned p, int d) { sends[t & 7][p & 1] = (uint8_t)(sends[t & 7][p & 1] + d); }
/* The Exploring sound set (aa_fm1_sounds.c) and the DX7 names of its voices;
 * other programs read as SYN PAD 3. */
static const uint8_t set_type[8] = {GROOVE_DX7, GROOVE_DX7, GROOVE_DX7, GROOVE_PLUCK, GROOVE_DX7, GROOVE_DX7, GROOVE_DX7, GROOVE_808};
static const uint8_t set_prog[8] = {11, 38, 4, 0, 117, 65, 67, 0};
int groove_fm_copy(unsigned t, uint8_t patch[156], struct groove_fm_controls *c)
{
    static const struct { uint8_t prog; char name[11]; } bank[] = {
        {11, "SYN PAD 3 "}, {38, "BASS 2    "}, {4, "PIANO 2   "}, {117, "KALIMBA   "}, {65, "WOODWIND 1"}, {67, "VOICE 1   "}};
    const char *n = "SYN PAD 3 ";
    for (unsigned i = 0; i < sizeof bank / sizeof bank[0]; ++i) if (bank[i].prog == synth[t & 7].program) n = bank[i].name;
    (void)c; memset(patch, ' ', 156); memcpy(patch + 145, n, 10); return 0;
}
int groove_factory_load(unsigned index)
{
    factory_loaded = index;
    for (unsigned t = 0; t < 8; ++t) { synth[t].type = set_type[t]; synth[t].program = set_prog[t]; }
    return 0;
}
static unsigned usb_ready, usb_ch_on[16];                /* a test can connect USB and count note-ons per channel */
unsigned fm1_midi_ready_ports(void) { return usb_ready ? 1u << FM1_MIDI_USB : 0; }   /* default: not ready, as in the emulator */
int fm1_midi_send_port(unsigned port, const uint8_t *m, size_t n)
{
    (void)port; ++usb_sends;
    if (!usb_ready) return -1;
    if (n == 3 && (m[0] & 0xf0) == 0x90 && m[2]) ++usb_ch_on[m[0] & 15];
    return 0;
}

/* The kit's MIDI router (midi_router.c's fm1_app_midi_received, renamed in the
 * firmware build): counts what the port passes on to the FM-1's own synth. */
static unsigned kit_in;
void aa_kit_midi_received(unsigned source, const uint8_t *m, size_t n) { (void)source; (void)m; (void)n; ++kit_in; }

static void pass(void)
{
    groove_screen_control();
    sim_ticks += 240000;                                  /* 10 ms between passes */
    synth_queue = 0;                                      /* drained by ~3 audio blocks */
}
#endif
