/* SPDX-License-Identifier: GPL-3.0-only
 * Runs the real FM-1 port (port/fm1/aa_fm1_ui.c) on the PC with stand-ins for
 * the SDK calls it makes: a 24 MHz tick counter, the millisecond clock, the
 * panel, the screen, the synth's input queue and USB (not ready, as in the
 * emulator). The SDK calls groove_screen_control every 10 ms, as measured in
 * the emulator (P100). */
#include "instrument.h"
#include "aa_engine.h"
#include <stdio.h>
#include <string.h>

static int failures, checks;
#define CHECK(cond, ...) do { ++checks; if (!(cond)) { ++failures; \
    printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

const struct aa_engine *aa_fm1_engine(void);
const char *aa_fm1_sim_text(void);
const char *aa_fm1_check_text(void);
const char *aa_fm1_row(unsigned r);
unsigned aa_fm1_row_bg(unsigned r, unsigned bg);
const char *aa_fm1_tile_name(unsigned k);
const char *aa_fm1_tile_val(unsigned k);
unsigned aa_fm1_tile_icon(unsigned k);
unsigned aa_fm1_tile_hot(unsigned k);
enum { ROW_INFO = 6, ROW_BODY = 7, C_HOT = 3, C_BLUE = 5, C_MUTBG = 9 };
extern unsigned aa_fm1_truncated;
unsigned aa_fm1_row_hl(unsigned r);
void aa_fm1_compose(void);
unsigned aa_fm1_page(void);
unsigned aa_fm1_track(void);
#include "aa_version.h"
#include "aa_fm1_store.h"
const struct aa_settings *aa_fm1_settings(void);
struct aa_settings *aa_fm1_settings_rw(void);
uint32_t aa_fm1_midi_lost(void);
long long aa_fm1_clock_err(void);
long long aa_fm1_mt_now(void);
unsigned aa_fm1_clock_state(void);
const char *aa_fm1_notice(void);

#include "fm1_standins.h"
static void midi(unsigned src, uint8_t a, uint8_t b, uint8_t c, size_t n)
{ uint8_t m[3] = {a, b, c}; fm1_app_midi_received(src, m, n); }
static void passes(int n) { for (int i = 0; i < n; ++i) pass(); }
/* Run n passes while MIDI clock arrives every `period` ticks (each pulse
 * timestamped at its own time, as the SDK's routing task would). */
static uint64_t clk_next;
static void clocked(int n, uint64_t period)
{
    for (int i = 0; i < n; ++i) {
        while (clk_next <= sim_ticks) {
            uint64_t now = sim_ticks; sim_ticks = clk_next; midi(FM1_MIDI_USB, 0xf8, 0, 0, 1); sim_ticks = now;
            clk_next += period;
        }
        pass();
    }
}
#define LATEST ((int64_t)1 << 40)

int main(void)
{
    printf("Arp Attack FM-1 port on the host\n");
    sim_ticks = 211000000;
    groove_screen_init();
    for (int i = 0; i < 60; ++i) pass();                  /* 600 ms: calibration */
    keys_now = (1u << 0) | (1u << 4) | (1u << 7);         /* F3 A3 C4 */
    pass(); pass();
    keys_now = 0; pass();
    buttons_now = 1u << 12; pass(); buttons_now = 0;      /* PLAY */
    unsigned max_q = 0;
    posts = posts_on = post_fail = 0;
    memset(ch_on, 0, sizeof ch_on); memset(ch_nlens, 0, sizeof ch_nlens); memset(ch_start, 0, sizeof ch_start);
    for (int i = 0; i < 1000; ++i) {                      /* 10 s */
        pass();
        if (aa_fm1_engine()->sched.count > max_q) max_q = aa_fm1_engine()->sched.count;
    }
    const struct aa_engine *e = aa_fm1_engine();
    printf("  10 s: posts %u (note-ons %u), refused %u, queue max %u, late %.1f ms, dropped synth %u usb %u\n",
           posts, posts_on, post_fail, max_q, e->stats.max_late * 1000.0 / e->hw_hz, e->stats.dropped[2], e->stats.dropped[0]);
    printf("  running %u, hw_hz %lld, chord root %u, steps t0 %u t1 %u t2 %u\n", e->running, (long long)e->hw_hz,
           aa_harmony_chord_at(&e->harmony, 0)->root, e->track[0].arp.steps_generated, e->track[1].arp.steps_generated,
           e->track[2].arp.steps_generated);
    printf("  boot simulation: %s\n", aa_fm1_sim_text());
    CHECK(!strcmp(aa_fm1_sim_text(), "SIM 180 Q12 D0"), "boot simulation result on the host");
    CHECK(!strcmp(aa_fm1_check_text(), "BOOT CHECK PASS"), "boot check line (%s)", aa_fm1_check_text());
    CHECK(e->running, "PLAY started the engine");
    /* "Exploring Arp Attack": seven tracks play, the canon (6) waits muted,
     * nothing is refused or dropped, and note lengths vary. */
    printf("  Exploring, 10 s: note-ons per track");
    for (unsigned t = 0; t < 8; ++t) printf(" %u:%u", t + 1, ch_on[t]);
    printf(" | distinct lengths");
    for (unsigned t = 0; t < 8; ++t) printf(" %u:%u", t + 1, ch_nlens[t]);
    printf("\n");
    int all_play = 1;
    for (unsigned t = 0; t < 8; ++t) if (t != 5 && !ch_on[t]) all_play = 0;
    CHECK(all_play && ch_on[5] == 0, "Exploring: tracks 1-5, 7, 8 play; track 6 (canon) starts muted");
    CHECK(post_fail == 0 && e->stats.dropped[2] == 0, "Exploring: nothing refused or dropped (refused %u)", post_fail);
    unsigned varied = 0;
    for (unsigned t = 0; t < 8; ++t) varied += ch_nlens[t] >= 3;
    CHECK(varied >= 4 && ch_nlens[1] >= 3 && ch_nlens[6] >= 3, "Exploring: note lengths vary (%u tracks with 3+ lengths)", varied);
    CHECK(e->harmony.chain_active && e->tb.mbpm == 96000, "Exploring: progression running at 96 BPM");
    /* Every chord of the progression is voiced with its own notes (a wrong
     * octave anchor once transposed the whole band up a tone). */
    int voiced_ok = 1;
    for (int bar = 0; bar < 8; bar += 2) {
        const struct aa_chord *c = aa_harmony_chord_at(&e->harmony, (int64_t)bar * 4 * AA_PPQN + 10);
        const struct aa_voicing *v = aa_harmony_voicing_at(&e->harmony, (int64_t)bar * 4 * AA_PPQN + 10);
        for (unsigned i = 0; i < v->count; ++i) if (!(c->mask & (1u << (v->note[i] % 12)))) voiced_ok = 0;
        if (!v->count) voiced_ok = 0;
    }
    CHECK(voiced_ok, "Exploring: every voiced note belongs to its chord (Dm9, Bbmaj7, Fmaj9, Cadd9)");
    CHECK(max_q < 100, "queue stays small (%u)", max_q);
    CHECK(factory_loaded == 0, "boot loads the EXPLORING sound set (%u)", factory_loaded);
    aa_fm1_compose();
    CHECK(!strncmp(aa_fm1_row(ROW_BODY + 0) + 2, "CHORD 1/1   PAD", 15) && !strncmp(aa_fm1_row(ROW_BODY + 6) + 2, "LANE  1/4.  VOICE", 17) &&
          !strncmp(aa_fm1_row(ROW_BODY + 7) + 14, "808", 3) && !strncmp(aa_fm1_row(ROW_BODY + 3) + 14, "PLUCK", 5),
          "Exploring track lines name the sounds (%s / %s)", aa_fm1_row(ROW_BODY + 0), aa_fm1_row(ROW_BODY + 6));
    /* ---- page tour: every page and subpage, every knob both ways ---- */
    enum { B_OCTD, B_OCTU, B_FX, B_SCL, B_ENV, B_LFO, B_EDIT, B_GLO, B_HOME, B_SAVE, B_ARP, B_SEQ, B_PLAY, B_REC };
    static const unsigned page_button[] = {B_HOME, B_ARP, B_SCL, B_SEQ, B_EDIT, B_ENV, B_LFO, B_FX, B_GLO};
    static const unsigned subs[] = {2, 4, 2, 2, 1, 2, 3, 5, 4};
    int too_long = 0, empty_title = 0, pages_seen = 0;
    for (unsigned pg = 0; pg < 9; ++pg) {
        for (unsigned sp = 0; sp < subs[pg]; ++sp) {
            buttons_now = 1u << page_button[pg]; pass(); buttons_now = 0; pass();
            if (sp == 0 && aa_fm1_page() != pg) { buttons_now = 1u << page_button[pg]; pass(); buttons_now = 0; pass(); }
            for (unsigned k = 0; k < 4; ++k) { enc_now[2 + k] = 3; pass(); enc_now[2 + k] = -2; pass(); }
            aa_fm1_compose();
            for (unsigned r = 0; r < 15; ++r)
                if (strlen(aa_fm1_row(r)) > 20) { ++too_long; printf("  long row %u: %s\n", r, aa_fm1_row(r)); }
            if (!aa_fm1_row(0)[0]) ++empty_title;
            ++pages_seen;
        }
    }
    CHECK(aa_fm1_truncated == 0, "no screen text was cut off (%u rows)", aa_fm1_truncated);
    CHECK(pages_seen == 25 && !too_long && !empty_title, "page tour: 25 subpages, every row fits 20 columns (%d long)", too_long);
    buttons_now = 1u << B_ARP; pass(); buttons_now = 0; pass(); aa_fm1_compose();
    for (int i = 0; i < 4 && strncmp(aa_fm1_row(0), "ARP PATTERN", 11); ++i) {
        buttons_now = 1u << B_ARP; pass(); buttons_now = 0; pass(); aa_fm1_compose();
    }
    enc_now[0] = -7; pass(); enc_now[0] = 2; pass();
    CHECK(aa_fm1_track() == 2, "SELECT chooses track 3 (%u)", aa_fm1_track() + 1);
    unsigned r0 = e->track[2].arp.p.rate, r1 = e->track[0].arp.p.rate;
    enc_now[3] = -1; pass();
    CHECK(e->track[2].arp.p.rate == r0 - 1 && e->track[0].arp.p.rate == r1, "ARP K2 changes the selected track's rate");
    aa_fm1_compose();
    CHECK(!strncmp(aa_fm1_row(0), "ARP PATTERN 1/4", 15), "title shows page, subpage and count (%s)", aa_fm1_row(0));
    CHECK(!strcmp(aa_fm1_tile_name(0), "ALGO") && !strcmp(aa_fm1_tile_name(1), "RATE") && !strcmp(aa_fm1_tile_name(3), "GATE"),
          "ARP tiles: ALGO RATE OCT GATE (%s %s %s %s)", aa_fm1_tile_name(0), aa_fm1_tile_name(1), aa_fm1_tile_name(2), aa_fm1_tile_name(3));
    CHECK(aa_fm1_tile_hot(1) && !aa_fm1_tile_hot(0), "the turned knob's tile (K2) is lit");
    CHECK(aa_fm1_tile_icon(0) && aa_fm1_tile_icon(1) && aa_fm1_tile_icon(2) && aa_fm1_tile_icon(3), "every ARP tile has an icon");
    CHECK(aa_fm1_row_bg(ROW_BODY + 0, C_BLUE) == 0xffffcu && aa_fm1_row_bg(ROW_BODY + 5, C_MUTBG) == 0xffffcu,
          "track field: playing track on pale blue, muted track 6 on grey-blue, numbers on black (%05x %05x)",
          aa_fm1_row_bg(ROW_BODY + 0, C_BLUE), aa_fm1_row_bg(ROW_BODY + 5, C_MUTBG));
    CHECK(aa_fm1_row_hl(ROW_BODY + 2) == 0x3u, "selected track 3: its number reversed in amber (%05x)", aa_fm1_row_hl(ROW_BODY + 2));
    CHECK(aa_fm1_row(ROW_BODY + 0)[2] > ' ' && aa_fm1_row(ROW_BODY + 0)[8] == '1' && aa_fm1_row(ROW_BODY + 0)[14] > ' ',
          "track 1 line shows pattern, rate and sound (%s)", aa_fm1_row(ROW_BODY + 0));
    buttons_now = 1u << B_EDIT; pass(); buttons_now = 0; pass();
    enc_now[2] = -10; pass();                              /* K1: lane back to PITCH */
    keys_now = 1u << 5; pass(); keys_now = 0; pass();
    enc_now[4] = 3; pass();
    aa_fm1_compose();
    CHECK(e->track[2].lanes.lane[0].value[5] == 3 && (e->track[2].lanes.enabled & 1), "EDIT: key 6 + K3 sets PITCH step 6 to +3");
    CHECK(aa_fm1_row_hl(ROW_BODY + 2) == 0x3e0u, "EDIT: step 6 (columns 5-9) highlighted in the strip (%05x)", aa_fm1_row_hl(ROW_BODY + 2));
    CHECK(!strcmp(aa_fm1_tile_name(1), "STEP") && !strcmp(aa_fm1_tile_val(1), "6") && aa_fm1_tile_hot(2),
          "EDIT tiles: K2 STEP 6, K3 lit after turning (%s %s)", aa_fm1_tile_name(1), aa_fm1_tile_val(1));
    buttons_now = 1u << B_GLO; pass(); buttons_now = 0; pass(); aa_fm1_compose();
    for (int i = 0; i < 3 && strncmp(aa_fm1_row(0), "GLO SETUP", 9); ++i) {
        buttons_now = 1u << B_GLO; pass(); buttons_now = 0; pass(); aa_fm1_compose();
    }
    enc_now[2] = 1; pass();
    CHECK(aa_fm1_settings()->start_blank == 1, "GLO K1 sets START to BLANK");
    buttons_now = 1u << B_SAVE; pass(); buttons_now = 0; pass();
    aa_fm1_compose();
    CHECK(!strcmp(aa_fm1_row(ROW_INFO), "SAVE FAILED"), "no Flash on the host: SAVE reports failure (%s)", aa_fm1_row(ROW_INFO));
    buttons_now = 1u << B_HOME; pass(); buttons_now = 0; pass(); aa_fm1_compose();
    for (int i = 0; i < 3 && strncmp(aa_fm1_row(0), "HOME SOUND", 10); ++i) {
        buttons_now = 1u << B_HOME; pass(); buttons_now = 0; pass(); aa_fm1_compose();
    }
    unsigned v0 = synth[2].program;
    enc_now[3] = 2; pass(); enc_now[4] = -3; pass();
    aa_fm1_compose();
    CHECK(synth[2].program == (uint8_t)(v0 + 2) && synth[2].volume == (uint8_t)-3, "HOME SOUND: K2 voice +2, K3 level -3 on track 3");
    CHECK(strstr(aa_fm1_row(ROW_BODY + 0), "SYN PAD 3") != NULL, "sound list shows the DX7 voice name (%s)", aa_fm1_row(ROW_BODY + 0));
    printf("  pages: %s / %s / %s\n", aa_fm1_row(0), aa_fm1_tile_name(1), aa_fm1_row(ROW_INFO));

    /* ---- MIDI in: an external keyboard plays the arps (GLO > MIDI IN) ---- */
    {
        struct aa_settings *st = aa_fm1_settings_rw();
        st->in_port = 0; st->in_ch = 0; st->clock_ext = 0; st->in_latch = 0; st->one_finger = 0;
        if (e->running) { buttons_now = 1u << B_PLAY; pass(); buttons_now = 0; pass(); }
        CHECK(!e->running, "MIDI in: transport stopped before the test");
        unsigned k0 = kit_in;
        midi(FM1_MIDI_USB, 0x90, 60, 100, 3); midi(FM1_MIDI_USB, 0x90, 64, 100, 3); midi(FM1_MIDI_USB, 0x90, 67, 100, 3);
        posts_on = 0; passes(100);
        const struct aa_chord *c = aa_harmony_chord_at(&e->harmony, LATEST);
        CHECK(e->running && c->root == 0 && c->mask == 0x091u, "MIDI in: C E G on channel 1 starts the arps on C major (root %u mask %03x)", c->root, c->mask);
        CHECK(!e->harmony.chain_active, "MIDI in: the played chord replaces the progression");
        CHECK(posts_on >= 4, "MIDI in: the tracks play the chord (%u note-ons in 1 s)", posts_on);
        CHECK(kit_in == k0, "MIDI in: notes on the input channel do not also play the synth directly");
        midi(FM1_MIDI_USB, 0x91, 50, 90, 3); midi(FM1_MIDI_USB, 0xe0, 0, 80, 3); pass();
        CHECK(kit_in == k0 + 2 && aa_harmony_chord_at(&e->harmony, LATEST)->root == 0,
              "MIDI in: other channels and pitch bend go to the synth as before (%u)", kit_in - k0);
        midi(FM1_MIDI_USB, 0xb0, 16, 99, 3); pass();
        CHECK(e->mods.cc_value[0] == 99, "MIDI in: CC 16 reaches the modulation matrix (%u)", e->mods.cc_value[0]);
        midi(FM1_MIDI_USB, 0x80, 60, 0, 3); midi(FM1_MIDI_USB, 0x90, 64, 0, 3); pass();
        CHECK(e->running, "MIDI in: still playing while one note is held");
        midi(FM1_MIDI_USB, 0x80, 67, 0, 3); pass();
        CHECK(!e->running, "MIDI in KEYS PLAY: releasing every note stops the arps");
        /* A new chord; the sustain pedal holds it after release. */
        midi(FM1_MIDI_USB, 0x90, 57, 90, 3); midi(FM1_MIDI_USB, 0x90, 60, 90, 3); midi(FM1_MIDI_USB, 0x90, 64, 90, 3); passes(20);
        c = aa_harmony_chord_at(&e->harmony, LATEST);
        CHECK(e->running && c->root == 9, "MIDI in: A C E plays A minor (root %u)", c->root);
        midi(FM1_MIDI_USB, 0xb0, 64, 127, 3);
        midi(FM1_MIDI_USB, 0x80, 57, 0, 3); midi(FM1_MIDI_USB, 0x80, 60, 0, 3); midi(FM1_MIDI_USB, 0x80, 64, 0, 3); passes(20);
        CHECK(e->running, "MIDI in: the sustain pedal keeps the arps going after release");
        midi(FM1_MIDI_USB, 0xb0, 64, 0, 3); pass();
        CHECK(!e->running, "MIDI in: lifting the pedal releases the held notes and stops");
        /* LATCH: the first note starts; the chord stays after release. */
        st->in_latch = 1;
        midi(FM1_MIDI_USB, 0x90, 62, 90, 3); midi(FM1_MIDI_USB, 0x90, 65, 90, 3); midi(FM1_MIDI_USB, 0x90, 69, 90, 3); pass();
        midi(FM1_MIDI_USB, 0x80, 62, 0, 3); midi(FM1_MIDI_USB, 0x80, 65, 0, 3); midi(FM1_MIDI_USB, 0x80, 69, 0, 3); passes(20);
        CHECK(e->running && aa_harmony_chord_at(&e->harmony, LATEST)->root == 2, "MIDI in KEYS LATCH: D F A keeps playing after release");
        buttons_now = 1u << B_PLAY; pass(); buttons_now = 0; pass();
        CHECK(!e->running, "MIDI in KEYS LATCH: PLAY stops");
        /* One finger: one note plays its triad from the key's scale. */
        st->in_latch = 0; st->one_finger = 1;
        unsigned key = e->harmony.key, scale = e->harmony.scale_type;
        uint16_t sc = aa_rotate_mask(aa_scale_intervals(scale), key), want = 0;
        int deg2 = aa_scale_step(60 + (int)key, 1, sc);
        for (int i = 0; i < 3; ++i) want |= (uint16_t)(1u << (aa_scale_step(deg2, 2 * i, sc) % 12));
        midi(FM1_MIDI_USB, 0x90, (uint8_t)deg2, 90, 3); pass();
        c = aa_harmony_chord_at(&e->harmony, LATEST);
        CHECK(e->running && c->mask == want && c->root == (unsigned)deg2 % 12,
              "MIDI in 1-KEY TRIAD: one note plays the triad on the second degree (root %u mask %03x, want %03x)", c->root, c->mask, want);
        midi(FM1_MIDI_USB, 0x80, (uint8_t)deg2, 0, 3); pass();
        CHECK(!e->running, "MIDI in 1-KEY: releasing the note stops");
        st->one_finger = 2;
        midi(FM1_MIDI_USB, 0x90, (uint8_t)(48 + key), 90, 3); pass();
        CHECK(e->key_count == 4, "MIDI in 1-KEY 7TH: one note holds a four-note chord (%u)", e->key_count);
        midi(FM1_MIDI_USB, 0x80, (uint8_t)(48 + key), 0, 3); pass();
        st->one_finger = 0;
        /* Inputs and channels. */
        st->in_port = 1; k0 = kit_in;
        midi(FM1_MIDI_BLE, 0x90, 60, 90, 3); pass();
        CHECK(!e->running && kit_in == k0 + 1, "MIDI in INPUT USB: Bluetooth notes are left to the synth");
        midi(FM1_MIDI_BLE, 0x80, 60, 0, 3);
        st->in_port = 0; st->in_ch = 16;
        midi(FM1_MIDI_DIN, 0x9a, 60, 90, 3); pass();
        CHECK(e->running, "MIDI in CHAN OMNI: any channel and any input plays");
        midi(FM1_MIDI_DIN, 0x8a, 60, 0, 3); pass();
        st->in_ch = 0;
        for (int i = 0; i < 70; ++i) midi(FM1_MIDI_USB, 0xb0, 1, (uint8_t)i, 3);
        pass();
        CHECK(aa_fm1_midi_lost() == 6, "MIDI in: a burst beyond the 64-message queue is counted (%u lost)", aa_fm1_midi_lost());

        /* ---- external MIDI clock (GLO > CLOCK EXT) ---- */
        st->clock_ext = 1;
        const uint64_t p120 = 24000000ull * 60 / (24 * 120), p140 = 24000000ull * 60 / (24 * 140);
        clk_next = sim_ticks;
        clocked(50, p120);                                     /* the host's clock runs; transport stopped */
        midi(FM1_MIDI_USB, 0x90, 60, 90, 3); midi(FM1_MIDI_USB, 0x90, 63, 90, 3); midi(FM1_MIDI_USB, 0x90, 67, 90, 3); clocked(1, p120);
        CHECK(!e->running && aa_harmony_chord_at(&e->harmony, LATEST)->root == 0, "CLOCK EXT: notes set the chord but do not start the transport");
        buttons_now = 1u << B_PLAY; clocked(1, p120); buttons_now = 0; clocked(1, p120);
        CHECK(!e->running && !strcmp(aa_fm1_notice(), "EXT CLOCK: USE HOST"), "CLOCK EXT: PLAY leaves the transport to the host (%s)", aa_fm1_notice());
        midi(FM1_MIDI_USB, 0xfa, 0, 0, 1);
        clocked(400, p120);
        long long err = aa_fm1_clock_err();
        CHECK(e->running && e->tb.mbpm > 119400 && e->tb.mbpm < 120600, "CLOCK EXT: Start, then follows 120 BPM (%.2f)", e->tb.mbpm / 1000.0);
        CHECK(err >= -20 && err <= 20, "CLOCK EXT: in phase with the host clock (%lld ticks)", err);
        clocked(400, p140);
        err = aa_fm1_clock_err();
        CHECK(e->running && e->tb.mbpm > 139300 && e->tb.mbpm < 140700, "CLOCK EXT: follows a change to 140 BPM (%.2f)", e->tb.mbpm / 1000.0);
        CHECK(err >= -20 && err <= 20, "CLOCK EXT: in phase after the change (%lld ticks)", err);
        midi(FM1_MIDI_USB, 0xfc, 0, 0, 1); clocked(2, p140);
        CHECK(!e->running, "CLOCK EXT: Stop stops");
        midi(FM1_MIDI_USB, 0xf2, 16, 0, 3); midi(FM1_MIDI_USB, 0xfb, 0, 0, 1); clocked(3, p140);
        long long at = aa_fm1_mt_now();
        CHECK(e->running && at >= 16 * 6 * AA_CLOCK_DIV && at < 16 * 6 * AA_CLOCK_DIV + AA_PPQN / 2,
              "CLOCK EXT: Song Position + Continue resumes at bar 2 (mt %lld)", at);
        passes(30);                                            /* the clock stops arriving */
        CHECK(!e->running && !strcmp(aa_fm1_notice(), "NO CLOCK"), "CLOCK EXT: a lost clock stops the transport (%s)", aa_fm1_notice());
        st->clock_ext = 0;
        midi(FM1_MIDI_USB, 0x80, 60, 0, 3); midi(FM1_MIDI_USB, 0x80, 63, 0, 3); midi(FM1_MIDI_USB, 0x80, 67, 0, 3); pass();
    }

    /* ---- SAVE + REC: the FM-1's own synth on/off from any page ---- */
    {
        buttons_now = 1u << B_ARP; pass(); buttons_now = 0; pass();
        if (!e->running) { buttons_now = 1u << B_PLAY; pass(); buttons_now = 0; pass(); }
        passes(100);
        usb_ready = 1;
        buttons_now = 1u << B_SAVE; pass(); buttons_now |= 1u << B_REC; pass(); buttons_now = 0; pass();
        aa_fm1_compose();
        unsigned off_all = 1;
        for (unsigned t = 0; t < 8; ++t) if (e->track[t].arp.p.ports & (1u << 2)) off_all = 0;
        CHECK(off_all && !strcmp(aa_fm1_notice(), "FM-1 SYNTH OFF") && !strcmp(aa_fm1_row(ROW_INFO), "FM-1 SYNTH OFF"),
              "SAVE + REC on ARP: FM-1 synth off, with a notice (%s)", aa_fm1_row(ROW_INFO));
        passes(100);                                        /* notes already queued finish */
        unsigned p0 = posts_on, u0 = 0, u1 = 0;
        for (unsigned c = 0; c < 16; ++c) u0 += usb_ch_on[c];
        passes(300);
        for (unsigned c = 0; c < 16; ++c) u1 += usb_ch_on[c];
        aa_fm1_compose();
        CHECK(aa_fm1_row(ROW_INFO)[17] == 'X', "synth off: an X before the scene number once the notice is gone (%s)", aa_fm1_row(ROW_INFO));
        CHECK(posts_on == p0 && u1 > u0 && aa_ledger_sounding(&e->ledger, 2) == 0,
              "synth off: no new synth notes, none left sounding, USB keeps playing (synth %u, USB %u)", posts_on - p0, u1 - u0);
        CHECK(e->running, "SAVE + REC does not stop the band");
        buttons_now = 1u << B_SAVE; pass(); buttons_now |= 1u << B_REC; pass(); buttons_now = 0; pass();
        p0 = posts_on; passes(300); aa_fm1_compose();
        CHECK(posts_on > p0 && !strcmp(aa_fm1_notice(), "FM-1 SYNTH ON") && aa_fm1_row(ROW_INFO)[17] == ' ',
              "SAVE + REC again: synth back on, X gone (%u notes)", posts_on - p0);
        usb_ready = 0;
    }

    /* ---- version: GLO > SETUP names the firmware version (aa_version.h) ---- */
    aa_fm1_compose();
    for (int i = 0; i < 6 && strncmp(aa_fm1_row(0), "GLO SETUP", 9); ++i) {
        buttons_now = 1u << B_GLO; pass(); buttons_now = 0; pass(); aa_fm1_compose();
    }
    CHECK(!strcmp(aa_fm1_row(ROW_BODY + 0), "ARP ATTACK " AA_VERSION), "GLO SETUP shows the version (%s)", aa_fm1_row(ROW_BODY + 0));

    /* ---- MIDI out: GLO > MIDI OUT sets a track's USB channel; the FM-1 synth keeps its own ---- */
    {
        struct aa_settings *st = aa_fm1_settings_rw();
        st->clock_ext = 0; memset(st->out_ch, 0, sizeof st->out_ch);     /* the page tour turned K1 */
        aa_fm1_compose();
        for (int i = 0; i < 6 && strncmp(aa_fm1_row(0), "GLO MIDI OUT", 12); ++i) {
            buttons_now = 1u << B_GLO; pass(); buttons_now = 0; pass(); aa_fm1_compose();
        }
        CHECK(!strncmp(aa_fm1_row(0), "GLO MIDI OUT 3/4", 16), "MIDI out: GLO's third page is MIDI OUT (%s)", aa_fm1_row(0));
        enc_now[0] = -7; pass(); enc_now[0] = 0;
        aa_fm1_compose();
        CHECK(!strcmp(aa_fm1_tile_name(0), "CHAN") && strstr(aa_fm1_row(ROW_BODY + 0), "CH 1") && strstr(aa_fm1_row(ROW_BODY + 7), "CH 10"),
              "MIDI out: K1 CHAN; tracks listed with their channels (%s / %s)", aa_fm1_row(ROW_BODY + 0), aa_fm1_row(ROW_BODY + 7));
        enc_now[2] = 11; pass(); enc_now[2] = 0; pass(); aa_fm1_compose();
        CHECK(st->out_ch[0] == 12 && strstr(aa_fm1_row(ROW_BODY + 0), "CH 12") && e->track[0].arp.p.channel == 0,
              "MIDI out: K1 sets track 1 to channel 12, its synth channel stays 1 (%u, %s)", st->out_ch[0], aa_fm1_row(ROW_BODY + 0));
        enc_now[0] = 1; pass(); enc_now[0] = 0; aa_fm1_compose();
        CHECK(aa_fm1_track() == 1 && aa_fm1_row(ROW_BODY + 1)[1] == '>', "MIDI out: SELECT moves down the track list");
        if (!e->running) { buttons_now = 1u << B_PLAY; pass(); buttons_now = 0; pass(); }
        usb_ready = 1; memset(usb_ch_on, 0, sizeof usb_ch_on);
        unsigned syn0 = ch_on[0];
        passes(300);
        CHECK(usb_ch_on[11] > 0 && usb_ch_on[0] == 0 && ch_on[0] > syn0,
              "MIDI out: track 1 plays on USB channel 12 and the FM-1 synth's track 1 (USB ch12 %u, ch1 %u, synth %u)",
              usb_ch_on[11], usb_ch_on[0], ch_on[0] - syn0);
        usb_ready = 0; st->out_ch[0] = 0;
    }

    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
