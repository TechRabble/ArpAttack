/* SPDX-License-Identifier: GPL-3.0-only WITH GPL-3.0-linking-exception
 * Arp Attack - FM-1 port, first build (P1): replaces the stock app/screen.c.
 *
 * The SDK's control task calls groove_screen_init() once and
 * groove_screen_control() continuously. Each pass:
 *   1. reads the panel and turns gestures into engine calls;
 *   2. runs aa_engine_process() with the hardware tick time, sending
 *      USB MIDI out (fm1_midi_send_port) and auditioning on the FM-1's own
 *      synth (fm1_midi_post: our tracks 1-4 play its tracks 1-4);
 *   3. redraws at most one changed text line of the status screen.
 * The hardware tick rate is measured against fm1_millis() at boot (and shown),
 * so timing does not assume a clock the hardware has not confirmed.
 */
#include "instrument.h"
#include "fm1_engine_control.h"
#include "fm1_device.h"
#include "aa_engine.h"
#include "aa_fm1_store.h"
#include "aa_version.h"
#include <string.h>
#ifdef FM1_HOST_TEST
#include <stdio.h>
#endif

/* Panel, as in the kit (screen.c / Simulator.js). */
enum { B_OCT_DOWN, B_OCT_UP, B_FX, B_SCL, B_ENV, B_LFO, B_EDIT, B_GLO, B_HOME, B_SAVE, B_ARP, B_SEQ, B_PLAY, B_REC };
enum { E_SELECT, E_ALGORITHM, E_K1, E_K2, E_K3, E_K4, E_PRESETS };
#define KEY_BASE 53                       /* key bit 0 = F3 */
#define PORT_USB 0
#define PORT_INTERNAL 2

static struct aa_engine eng;
static struct aa_hw_extend hwx;
static int64_t hw_hz_measured;
static uint32_t cal_ticks0, cal_ms0;
static uint8_t calibrated, track_sel;
static uint32_t prev_keys, prev_buttons, last_ms, loop_max_ms;
static const char *notice;
static uint32_t notice_until;
static unsigned selftest(void);
static void boot_sim(void);
static char check_text[24], sim_text[24];
static uint8_t check_ok;
extern int32_t aa_boot_check[4];
static void band_defaults(void);
static struct aa_settings settings;                 /* persistent device settings */
static uint32_t mi_count, mi_dropped;               /* MIDI in: messages taken, lost (aa_fm1_midiin.inc) */

/* ---------------- output ---------------- */
/* Per-port diagnostics shown on screen: busy (queue full), skipped (port not
 * ready / offline: dropped at once, never blocks). */
static uint32_t usb_busy, usb_skip, int_busy, int_defer;
/* Throughput diagnostics, per second. */
static uint32_t rate_passes, rate_sent, count_passes, count_sent, rate_ms;
static uint32_t paint_ms;
/* The FM-1 synth's input queue is a 64-entry ring (63 messages; V14 library,
 * fm1_midi_post), drained every audio block (about three per control pass).
 * Overflow clears the queue and resets the synth, so post at most INT_BUDGET
 * messages per pass (two passes' worth still fit if one went undrained), and
 * after a refusal stop until the next pass; the dispatcher keeps the rest in
 * order. Was 6, which delayed 8-track downbeats by a whole pass. */
#define INT_BUDGET 24
static unsigned int_budget;

static int send(void *ctx, unsigned port, const uint8_t *m, uint8_t len)
{
    (void)ctx;
    if (port == PORT_INTERNAL) {
        if (m[0] >= 0xf0) return 0;                   /* the synth gets no clock/transport */
        if (!int_budget) { ++int_defer; return -2; }
        if (fm1_midi_post(m, len)) { ++int_busy; int_budget = 0; return -2; }
        --int_budget;
        return 0;
    }
    if (port == PORT_USB) {
        if (m[0] >= 0xf0 && settings.clock_ext) return 0;    /* following an external clock: send none */
        uint8_t re[3];                                        /* GLO MIDI OUT: the track's USB channel */
        if (m[0] < 0xf0 && len <= 3) {
            for (unsigned t = 0; t < AA_TRACKS; ++t)
                if (eng.track[t].arp.p.channel == (m[0] & 15u) && settings.out_ch[t]) {
                    memcpy(re, m, len); re[0] = (uint8_t)((m[0] & 0xf0) | (settings.out_ch[t] - 1u)); m = re; break;
                }
        }
        if (!(fm1_midi_ready_ports() & (1u << FM1_MIDI_USB))) { ++usb_skip; return 0; }
        int r = fm1_midi_send_port(FM1_MIDI_USB, m, len);
        if (r == -2) { ++usb_busy; return -2; }
        if (r) ++usb_skip;                            /* invalid/offline: drop, never block */
        return 0;
    }
    return 0;
}

static int64_t hw_now(void) { return aa_hw_extend(&hwx, fm1_device_ticks()); }

/* ---------------- screen: 15 bands of 16 px ----------------
 *   band 0       title: page tag (pale blue), subpage, count, track badge
 *   bands 1-5    knob tiles K1 K2 / K3 K4 (icon, name, value), then the beat strip
 *   band 6       info line: play state, tempo, chord, bar, scene (messages replace it)
 *   bands 7-14   page body (track lines sit on a pale blue field)
 * Text bands are 20 cells of 12 x 16 px, each cell with its own colours. */
#define COLS 20
#define ROWS 15
#define ROW_INFO 6
#define ROW_BODY 7
#define BR(r) ((r) + ROW_BODY - 3)                       /* body rows were numbered 3-10 */
static uint16_t line_px[FM1_SCREEN_WIDTH * 16];
static char want[ROWS][COLS + 1];
static uint8_t want_fg[ROWS][COLS], want_bg[ROWS][COLS];
static uint32_t want_sum[ROWS], shown_sum[ROWS];        /* hash of what each band should show / shows */
static uint8_t paint_row;

#define RGB(r, g, b) (uint16_t)((((r) & 0xf8) << 8) | (((g) & 0xfc) << 3) | ((b) >> 3))
enum { C_BACK, C_TEXT, C_DIM, C_HOT, C_OK, C_BLUE, C_INK, C_BAND, C_WHITE, C_MUTBG, C_MUTINK, C_DKGRN,
       C_TILE, C_TILEHOT, C_RULE, C_BEAT, C_TRK };      /* C_TRK + t: track t's colour */
static const uint16_t pal[C_TRK + AA_TRACKS] = {
    RGB(8, 10, 12), RGB(220, 228, 220), RGB(118, 130, 126), RGB(255, 170, 40), RGB(120, 230, 140),
    RGB(160, 206, 240), RGB(14, 18, 22), RGB(36, 46, 52), RGB(250, 250, 250), RGB(44, 56, 66),
    RGB(150, 168, 180), RGB(0, 110, 40), RGB(26, 33, 38), RGB(52, 40, 18), RGB(60, 72, 78), RGB(64, 78, 86),
    RGB(255, 170, 40), RGB(110, 180, 255), RGB(120, 230, 140), RGB(240, 120, 200),
    RGB(250, 212, 64), RGB(150, 140, 255), RGB(90, 220, 220), RGB(255, 120, 96)};

/* 5x7 font, column bytes, bit 0 at the top: ' ' # + - . / 0-9 : > A-Z % * < = | _ ! ? , ( ) ' [ ] ^ */
static const char glyph_chars[] = " #+-./0123456789:>ABCDEFGHIJKLMNOPQRSTUVWXYZ%*<=|_!?,()'[]^";
static const uint8_t glyph[][5] = {
    {0x00,0x00,0x00,0x00,0x00},{0x14,0x7F,0x14,0x7F,0x14},{0x08,0x08,0x3E,0x08,0x08},{0x08,0x08,0x08,0x08,0x08},
    {0x00,0x60,0x60,0x00,0x00},{0x20,0x10,0x08,0x04,0x02},
    {0x3E,0x51,0x49,0x45,0x3E},{0x00,0x42,0x7F,0x40,0x00},{0x42,0x61,0x51,0x49,0x46},{0x21,0x41,0x45,0x4B,0x31},
    {0x18,0x14,0x12,0x7F,0x10},{0x27,0x45,0x45,0x45,0x39},{0x3C,0x4A,0x49,0x49,0x30},{0x01,0x71,0x09,0x05,0x03},
    {0x36,0x49,0x49,0x49,0x36},{0x06,0x49,0x49,0x29,0x1E},{0x00,0x36,0x36,0x00,0x00},{0x41,0x22,0x14,0x08,0x00},
    {0x7E,0x11,0x11,0x11,0x7E},{0x7F,0x49,0x49,0x49,0x36},{0x3E,0x41,0x41,0x41,0x22},{0x7F,0x41,0x41,0x22,0x1C},
    {0x7F,0x49,0x49,0x49,0x41},{0x7F,0x09,0x09,0x09,0x01},{0x3E,0x41,0x49,0x49,0x7A},{0x7F,0x08,0x08,0x08,0x7F},
    {0x00,0x41,0x7F,0x41,0x00},{0x20,0x40,0x41,0x3F,0x01},{0x7F,0x08,0x14,0x22,0x41},{0x7F,0x40,0x40,0x40,0x40},
    {0x7F,0x02,0x0C,0x02,0x7F},{0x7F,0x04,0x08,0x10,0x7F},{0x3E,0x41,0x41,0x41,0x3E},{0x7F,0x09,0x09,0x09,0x06},
    {0x3E,0x41,0x51,0x21,0x5E},{0x7F,0x09,0x19,0x29,0x46},{0x46,0x49,0x49,0x49,0x31},{0x01,0x01,0x7F,0x01,0x01},
    {0x3F,0x40,0x40,0x40,0x3F},{0x1F,0x20,0x40,0x20,0x1F},{0x3F,0x40,0x38,0x40,0x3F},{0x63,0x14,0x08,0x14,0x63},
    {0x07,0x08,0x70,0x08,0x07},{0x61,0x51,0x49,0x45,0x43},{0x23,0x13,0x08,0x64,0x62},{0x14,0x08,0x3E,0x08,0x14},
    {0x08,0x14,0x22,0x41,0x00},{0x14,0x14,0x14,0x14,0x14},{0x00,0x00,0x7F,0x00,0x00},{0x40,0x40,0x40,0x40,0x40},
    {0x00,0x00,0x5F,0x00,0x00},{0x02,0x01,0x51,0x09,0x06},{0x00,0x50,0x30,0x00,0x00},{0x00,0x1C,0x22,0x41,0x00},
    {0x00,0x41,0x22,0x1C,0x00},{0x00,0x05,0x03,0x00,0x00},{0x00,0x7F,0x41,0x41,0x00},{0x00,0x41,0x41,0x7F,0x00},
    {0x04,0x02,0x01,0x02,0x04}
};

static const uint8_t *glyph_for(char c)
{
    if (c >= 'a' && c <= 'z') c = (char)(c - 32);
    for (unsigned i = 0; glyph_chars[i]; ++i) if (glyph_chars[i] == c) return glyph[i];
    return glyph[0];
}

/* Screen code is kept out of line: inlined into control_pass it multiplied
 * (the app image has only a few KB of room). */
#if defined(__GNUC__) || defined(__clang__)
#define UI_FN __attribute__((noinline, minsize))
#else
#define UI_FN
#endif
/* Drawing into the band buffer: y is a screen coordinate, clipped to the band. */
static unsigned band_y;
UI_FN static void pset(int x, int y, uint16_t c)
{
    if ((unsigned)x < FM1_SCREEN_WIDTH && (unsigned)(y - (int)band_y) < 16u)
        line_px[(unsigned)(y - (int)band_y) * FM1_SCREEN_WIDTH + (unsigned)x] = c;
}
UI_FN static void fill(int x0, int y0, int x1, int y1, uint16_t c)  /* rows written directly */
{
    if (y0 < (int)band_y) y0 = (int)band_y;
    if (y1 > (int)band_y + 15) y1 = (int)band_y + 15;
    if (x0 < 0) x0 = 0;
    if (x1 > FM1_SCREEN_WIDTH - 1) x1 = FM1_SCREEN_WIDTH - 1;
    for (int y = y0; y <= y1; ++y) {
        uint16_t *p = &line_px[(unsigned)(y - (int)band_y) * FM1_SCREEN_WIDTH];
        for (int x = x0; x <= x1; ++x) p[x] = c;
    }
}
UI_FN static void glyph_at(int x, int y, char ch, uint16_t c)       /* 5x7 at 2x, 12 x 16 cell */
{
    const uint8_t *g = glyph_for(ch);
    if (x < 0 || x > FM1_SCREEN_WIDTH - 12) return;
    for (int gy = 0; gy < 7; ++gy)
        for (int dy = 1; dy <= 2; ++dy) {
            const int r = y + gy * 2 + dy - (int)band_y;
            if ((unsigned)r >= 16u) continue;
            uint16_t *p = &line_px[(unsigned)r * FM1_SCREEN_WIDTH + (unsigned)x + 1u];
            for (int gx = 0; gx < 5; ++gx)
                if (g[gx] & (1u << gy)) { p[gx * 2] = c; p[gx * 2 + 1] = c; }
        }
}
UI_FN static void text_at(int x, int y, const char *s, uint16_t c) { for (; *s; ++s, x += 12) glyph_at(x, y, *s, c); }
UI_FN static void line2(int x0, int y0, int x1, int y1, uint16_t c)  /* 2 px wide */
{
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, dy = y1 > y0 ? y0 - y1 : y1 - y0;
    int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, e = dx + dy;
    for (;;) {
        fill(x0, y0, x0 + 1, y0 + 1, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * e;
        if (e2 >= dy) { e += dy; x0 += sx; }
        if (e2 <= dx) { e += dx; y0 += sy; }
    }
}
UI_FN static void ring(int cx, int cy, int r, int inner, int top_only, uint16_t c)   /* inner < 0: disc */
{
    for (int y = -r; y <= (top_only ? 0 : r); ++y)
        for (int x = -r; x <= r; ++x) {
            int d = x * x + y * y;
            if (d <= r * r + r && (inner < 0 || d > inner * inner + inner)) pset(cx + x, cy + y, c);
        }
}

/* Text band: cell backgrounds, then glyphs; the info line gets a rule below. */
UI_FN static void paint_text(unsigned row)
{
    for (unsigned col = 0; col < COLS; ++col) {
        fill((int)col * 12, (int)band_y, (int)col * 12 + 11, (int)band_y + 15, pal[want_bg[row][col]]);
        if (want[row][col]) glyph_at((int)col * 12, (int)band_y, want[row][col], pal[want_fg[row][col]]);
        else break;
    }
    for (unsigned col = (unsigned)strlen(want[row]); col < COLS; ++col)
        fill((int)col * 12, (int)band_y, (int)col * 12 + 11, (int)band_y + 15, pal[want_bg[row][col]]);
    if (row == ROW_INFO) fill(0, (int)band_y + 15, FM1_SCREEN_WIDTH - 1, (int)band_y + 15, pal[C_RULE]);
}

/* ---- knob tiles: 2 x 2, 120 x 38 px, at y 16-91; beat strip at y 92-95 ---- */
enum { IC_NONE, IC_DIAL, IC_BIDIAL, IC_METRO, IC_ECHO, IC_SPEAKER, IC_PHONES, IC_WOBBLE, IC_SINE, IC_HUMVEL,
       IC_GATE, IC_BOX, IC_TARGET, IC_TOGGLE, IC_LIST, IC_STAIRS, IC_NOTE, IC_ACTION, IC_FADER, IC_COUNT };
struct tile { char name[6], val[6]; uint8_t icon, frac, on, hot; };   /* frac: value 0-255 of its range */
static struct tile tiles[4];
static int8_t beat_step = -1;                           /* playhead, 16th of the bar; -1 = stopped */

/* Icons are op lists in a 30 x 30 box: op, then up to 4 coordinates.
 * Ops with IF_ON / IF_OFF draw only when the parameter is on / off. */
enum { O_END, O_LINE, O_RECT, O_FRAME, O_RING, O_DISC, O_ARC, O_POINT, O_BARS, O_PULSE, O_NUM, O_FADER };
#define IF_ON 0x80
#define IF_OFF 0x40
static const uint8_t icon_ops[] = {
    /* IC_DIAL */    O_RING, 15, 15, 12, 0, O_POINT, 15, 15, 10, 0, O_END,
    /* IC_BIDIAL */  O_RING, 15, 15, 12, 0, O_LINE, 15, 0, 15, 3, O_POINT, 15, 15, 10, 0, O_END,
    /* IC_METRO */   O_LINE, 7, 28, 22, 28, O_LINE, 7, 28, 11, 3, O_LINE, 22, 28, 18, 3, O_LINE, 11, 3, 18, 3,
                     O_LINE, 10, 22, 20, 22, O_LINE, 14, 22, 22, 6, O_END,
    /* IC_ECHO */    O_BARS, 0, 0, 0, 0, O_END,
    /* IC_SPEAKER */ O_RECT, 3, 11, 8, 19, O_RECT, 9, 8, 12, 22, O_RECT, 13, 5, 16, 25,
                     O_LINE | IF_ON, 20, 10, 28, 20, O_LINE | IF_ON, 20, 20, 28, 10,
                     O_LINE | IF_OFF, 20, 10, 22, 15, O_LINE | IF_OFF, 22, 15, 20, 20,
                     O_LINE | IF_OFF, 24, 6, 27, 15, O_LINE | IF_OFF, 27, 15, 24, 24, O_END,
    /* IC_PHONES */  O_ARC, 15, 16, 12, 0, O_FRAME, 3, 15, 8, 26, O_FRAME, 22, 15, 27, 26,
                     O_RECT | IF_ON, 3, 15, 8, 26, O_RECT | IF_ON, 22, 15, 27, 26, O_END,
    /* IC_WOBBLE */  O_LINE, 1, 15, 5, 9, O_LINE, 5, 9, 10, 18, O_LINE, 10, 18, 14, 10, O_LINE, 14, 10, 19, 21,
                     O_LINE, 19, 21, 23, 12, O_LINE, 23, 12, 28, 16, O_END,
    /* IC_SINE */    O_LINE, 1, 15, 4, 8, O_LINE, 4, 8, 8, 5, O_LINE, 8, 5, 12, 8, O_LINE, 12, 8, 15, 15,
                     O_LINE, 15, 15, 18, 22, O_LINE, 18, 22, 22, 25, O_LINE, 22, 25, 26, 22, O_LINE, 26, 22, 28, 16, O_END,
    /* IC_HUMVEL */  O_RECT, 2, 13, 5, 27, O_RECT, 8, 5, 11, 27, O_RECT, 14, 17, 17, 27, O_RECT, 20, 9, 23, 27,
                     O_RECT, 26, 3, 29, 27, O_END,
    /* IC_GATE */    O_PULSE, 0, 0, 0, 0, O_END,
    /* IC_BOX */     O_FRAME, 2, 2, 28, 28, O_NUM, 0, 0, 0, 0, O_END,
    /* IC_TARGET */  O_RING, 19, 15, 10, 0, O_DISC, 19, 15, 3, 0, O_LINE, 1, 15, 11, 15,
                     O_LINE, 11, 11, 15, 15, O_LINE, 15, 15, 11, 19, O_END,
    /* IC_TOGGLE */  O_FRAME, 1, 8, 28, 22, O_RECT | IF_ON, 16, 11, 25, 19, O_RECT | IF_OFF, 4, 11, 13, 19, O_END,
    /* IC_LIST */    O_RECT, 2, 5, 6, 9, O_LINE, 10, 6, 27, 6, O_RECT, 2, 13, 6, 17, O_LINE, 10, 14, 27, 14,
                     O_RECT, 2, 21, 6, 25, O_LINE, 10, 22, 27, 22, O_END,
    /* IC_STAIRS */  O_LINE, 1, 26, 8, 26, O_LINE, 8, 26, 8, 19, O_LINE, 8, 19, 15, 19, O_LINE, 15, 19, 15, 12,
                     O_LINE, 15, 12, 22, 12, O_LINE, 22, 12, 22, 5, O_LINE, 22, 5, 28, 5, O_END,
    /* IC_NOTE */    O_DISC, 10, 22, 5, 0, O_LINE, 14, 22, 14, 3, O_LINE, 14, 3, 23, 9, O_END,
    /* IC_ACTION */  O_LINE, 7, 4, 7, 26, O_LINE, 7, 4, 25, 15, O_LINE, 25, 15, 7, 26, O_END,
    /* IC_FADER */   O_LINE, 14, 2, 14, 28, O_FADER, 0, 0, 0, 0, O_END,
};
static const int8_t dial_dir[17][2] = {      /* 270 degree sweep, 7:30 to 4:30, x64 */
    {-45,45}, {-56,30}, {-63,12}, {-64,-6}, {-59,-24}, {-49,-41}, {-36,-53}, {-19,-61}, {0,-64},
    {19,-61}, {36,-53}, {49,-41}, {59,-24}, {64,-6}, {63,12}, {56,30}, {45,45}};

UI_FN static void draw_icon(int ox, int oy, const struct tile *t, uint16_t c)
{
    const uint8_t *op = icon_ops;
    for (unsigned n = 1; n < t->icon; ++n) { while (*op != O_END) op += 5; ++op; }   /* find it */
    for (; *op != O_END; op += 5) {
        const unsigned o = op[0] & 0x3f;
        if ((op[0] & IF_ON) && !t->on) continue;
        if ((op[0] & IF_OFF) && t->on) continue;
        const int a = ox + op[1], b = oy + op[2], x1 = ox + op[3], y1 = oy + op[4];
        switch (o) {
        case O_LINE: line2(a, b, x1, y1, c); break;
        case O_RECT: fill(a, b, x1, y1, c); break;
        case O_FRAME: fill(a, b, x1, b + 1, c); fill(a, y1 - 1, x1, y1, c); fill(a, b, a + 1, y1, c); fill(x1 - 1, b, x1, y1, c); break;
        case O_RING: ring(a, b, op[3], op[3] - 2, 0, c); break;
        case O_DISC: ring(a, b, op[3], -1, 0, c); break;
        case O_ARC: ring(a, b, op[3], op[3] - 2, 1, c); break;
        case O_POINT: {
            const int8_t *d = dial_dir[(t->frac * 16u + 127u) / 255u];
            line2(a, b, a + d[0] * op[3] / 64, b + d[1] * op[3] / 64, c);
            break;
        }
        case O_BARS: {                                   /* repeats fading out, lit up to the value */
            static const uint8_t h[5] = {24, 18, 13, 9, 6};
            const unsigned lit = 1u + (t->frac * 4u + 254u) / 255u;     /* the sound itself, then repeats */
            for (unsigned i = 0; i < 5; ++i)
                fill(ox + 2 + (int)i * 6, oy + 27 - h[i], ox + 5 + (int)i * 6, oy + 27, i < lit ? c : pal[C_BAND]);
            break;
        }
        case O_PULSE: {                                  /* note length: pulse width */
            const int w = 4 + t->frac * 22 / 255;
            line2(ox + 1, oy + 24, ox + 3, oy + 24, c); line2(ox + 3, oy + 24, ox + 3, oy + 7, c);
            line2(ox + 3, oy + 7, ox + 3 + w, oy + 7, c); line2(ox + 3 + w, oy + 7, ox + 3 + w, oy + 24, c);
            line2(ox + 3 + w, oy + 24, ox + 28, oy + 24, c);
            break;
        }
        case O_NUM: {                                    /* the value's digits, centred */
            char s[3] = {0, 0, 0}; const char *v = t->val;
            while (*v && !(*v >= '0' && *v <= '9')) ++v;
            s[0] = v[0]; s[1] = v[0] ? v[1] : 0;
            text_at(ox + 15 - 6 * (int)strlen(s), oy + 7, s, c);
            break;
        }
        case O_FADER: {
            const int y = oy + 24 - t->frac * 20 / 255;
            fill(ox + 7, y, ox + 21, y + 4, c);
            break;
        }
        default: break;
        }
    }
}

UI_FN static void paint_tiles(void)
{
    for (unsigned i = 0; i < 4; ++i) {
        const int x = (int)(i % 2) * 120, y = 16 + (int)(i / 2) * 38;
        if (y + 37 < (int)band_y || y > (int)band_y + 15) continue;
        const struct tile *t = &tiles[i];
        const uint16_t edge = pal[t->hot ? C_HOT : C_TILE], face = pal[t->hot ? C_TILEHOT : C_TILE];
        for (int r = 0; r < 34; ++r) {                   /* rounded box: corners cut */
            const int in = r == 0 || r == 33 ? 3 : r == 1 || r == 32 ? 1 : 0;
            fill(x + 2 + in, y + 2 + r, x + 117 - in, y + 2 + r, (r == 0 || r == 33) ? edge : face);
            pset(x + 2 + in, y + 2 + r, edge); pset(x + 117 - in, y + 2 + r, edge);
        }
        if (!t->icon) continue;
        const uint16_t ink = pal[t->hot ? C_HOT : C_TEXT];
        draw_icon(x + 5, y + 4, t, ink);
        text_at(x + 38, y + 3, t->name, pal[t->hot ? C_HOT : C_DIM]);
        text_at(x + 38, y + 19, t->val, pal[C_WHITE]);
    }
    for (int s = 0; s < 16; ++s)                         /* beat strip */
        fill(s * 15 + 1, 92, s * 15 + 13, 95, pal[s == beat_step ? C_HOT : (s % 4 == 0 ? C_BEAT : C_BAND)]);
}

UI_FN static void paint_band(unsigned row)
{
    band_y = row * 16u;
    if (row >= 1 && row <= 5) {                        /* text bands cover every pixel themselves */
        for (unsigned i = 0; i < sizeof line_px / sizeof line_px[0]; ++i) line_px[i] = pal[C_BACK];
        paint_tiles();
    } else paint_text(row);
    fm1_screen_blit(0, row * 16, FM1_SCREEN_WIDTH, 16, line_px, sizeof line_px / sizeof line_px[0]);
}

/* What a band should show, as a hash (FNV-1a): a band is repainted when it changes. */
UI_FN static uint32_t fnv(uint32_t h, const void *p, unsigned n)
{
    const uint8_t *b = p;
    while (n--) { h ^= *b++; h *= 16777619u; }
    return h;
}
UI_FN static uint32_t band_sum(unsigned row)
{
    uint32_t h = 2166136261u;
    if (row >= 1 && row <= 5) {                          /* tiles overlapping this band */
        const unsigned top = row <= 3, bottom = row >= 3;
        if (top) h = fnv(h, &tiles[0], 2 * sizeof tiles[0]);
        if (bottom) h = fnv(h, &tiles[2], 2 * sizeof tiles[0]);
        if (row == 5) h = fnv(h, &beat_step, 1);
        return h;
    }
    h = fnv(h, want[row], COLS); h = fnv(h, want_fg[row], COLS);
    return fnv(h, want_bg[row], COLS);
}

/* Small formatter: no printf on the control path. */
static char *put_s(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char *put_u(char *p, unsigned v, unsigned width)
{
    char tmp[10]; unsigned n = 0;
    do { tmp[n++] = (char)('0' + v % 10); v /= 10; } while (v && n < 10);
    while (n < width) tmp[n++] = ' ';
    while (n) *p++ = tmp[--n];
    *p = 0; return p;
}
#ifdef FM1_HOST_TEST
unsigned aa_fm1_truncated;                          /* host tests: text that did not fit a row */
#endif
UI_FN static void set_line(unsigned row, uint8_t fg, const char *text)
{
#ifdef FM1_HOST_TEST
    if (strlen(text) > COLS) { ++aa_fm1_truncated; printf("  row %u too long: %s\n", row, text); }
#endif
    memset(want[row], 0, sizeof want[row]);
    strncpy(want[row], text, COLS);
    memset(want_fg[row], fg, COLS); memset(want_bg[row], C_BACK, COLS);
}
/* Colours of columns lo..hi-1. */
UI_FN static void set_cols(unsigned row, unsigned lo, unsigned hi, uint8_t fg, uint8_t bg)
{
    for (unsigned c = lo; c < hi && c < COLS; ++c) { want_fg[row][c] = fg; want_bg[row][c] = bg; }
}
static void set_hl(unsigned row, unsigned lo, unsigned hi) { set_cols(row, lo, hi, C_INK, C_HOT); }

static const char *const note_name[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};

/* ---------------- setup ---------------- */
static void band_defaults(void)
{
    struct aa_arp_params p;
    /* 1: arpeggio, sixteenths over the chord, 2 octaves (FM-1 track 1, DX7 piano) */
    p = eng.track[0].arp.p; p.rate = AA_RATE_1_16; p.octaves = 2; p.gate_pct = 60; p.velocity = 96;
    p.ports = (1u << PORT_USB) | (1u << PORT_INTERNAL); aa_arp_set_params(&eng.track[0].arp, &p);
    /* 2: bass from the chord root, root-root-fifth-third on eighths (303 SAW) */
    p = eng.track[1].arp.p; p.algo = AA_ARP_LANE; p.source = AA_SRC_BASS; p.rate = AA_RATE_1_8; p.gate_pct = 70;
    p.ports = (1u << PORT_USB) | (1u << PORT_INTERNAL); aa_arp_set_params(&eng.track[1].arp, &p);
    struct aa_lanes *l = &eng.track[1].lanes;
    l->lane[AA_LANE_PITCH].value[2] = 2; l->lane[AA_LANE_PITCH].value[3] = 1; l->lane[AA_LANE_PITCH].length = 4;
    l->enabled = 1u << AA_LANE_PITCH;
    /* 3: chord stabs on quarters (PSG), quieter */
    p = eng.track[2].arp.p; p.algo = AA_ARP_CHORD; p.rate = AA_RATE_1_4; p.gate_pct = 40; p.velocity = 70;
    p.ports = (1u << PORT_USB) | (1u << PORT_INTERNAL); aa_arp_set_params(&eng.track[2].arp, &p);
    /* 4: canon of track 1 an octave up, muted to start (PLUCK) */
    p = eng.track[3].arp.p; p.source = AA_SRC_MIRROR; p.mirror_delay = 3; p.transpose = 12; p.rate = AA_RATE_1_16;
    p.ports = (1u << PORT_USB) | (1u << PORT_INTERNAL); aa_arp_set_params(&eng.track[3].arp, &p);
    eng.track[3].arp.mirror = &eng.track[0].arp;
    eng.track[3].arp.mute = 1;
    /* 5-8: present but muted (track 8 is the FM-1's drum track, MIDI channel 10). */
    for (unsigned t = 4; t < AA_TRACKS; ++t) {
        p = eng.track[t].arp.p; p.channel = (uint8_t)(t == 7 ? 9 : t);
        p.ports = (1u << PORT_USB) | (1u << PORT_INTERNAL); aa_arp_set_params(&eng.track[t].arp, &p);
        eng.track[t].arp.mute = 1;
    }
    eng.clock_ports = eng.transport_ports = 1u << PORT_USB;     /* clock to USB only */
    eng.harmony.voice_leading = 1;
}

void groove_screen_init(void)
{
    memset(want, 0, sizeof want); memset(want_fg, C_TEXT, sizeof want_fg); memset(want_bg, C_BACK, sizeof want_bg);
    for (unsigned r = 0; r < ROWS; ++r) shown_sum[r] = 0;       /* force the first paint */
    fm1_controls_init();
    for (unsigned key = 0; key < 41; ++key) fm1_led_set(key, 0);
    fm1_screen_init();
    fm1_screen_fill(0, 0, FM1_SCREEN_WIDTH, FM1_SCREEN_HEIGHT, pal[C_BACK]);
    hwx.last = fm1_device_ticks(); hwx.high = 0;
    cal_ticks0 = fm1_device_ticks(); cal_ms0 = fm1_millis();
    calibrated = 0; track_sel = 0; prev_keys = prev_buttons = 0;
    last_ms = fm1_millis(); loop_max_ms = 0;
    notice = 0;
    aa_settings_load(&settings);               /* defaults if nothing is stored */
    aa_engine_init(&eng, 24000000, 120000);    /* re-initialised with the measured rate below */
    band_defaults();
    /* Boot checks (they guard against compiler faults like the P1 one). */
    unsigned st = selftest();
    boot_sim();
    aa_boot_check[0] = (int32_t)st;
    check_ok = !st && aa_boot_check[1] >= 170 && aa_boot_check[1] <= 190 && aa_boot_check[2] < 64 && !aa_boot_check[3];
    char *p = put_s(check_text, "BOOT CHECK ");
    if (check_ok) put_s(p, "PASS");
    else if (st) { p = put_s(p, "MATH "); put_u(p, st, 1); }
    else put_s(p, "SIM FAIL");
    aa_engine_init(&eng, 24000000, 120000);
    band_defaults();
}

void groove_screen_tap(uint32_t now) { (void)now; }

#ifdef FM1_HOST_TEST
/* Host harness access (tests/host/test_port_host.c). */
const struct aa_engine *aa_fm1_engine(void) { return &eng; }
const char *aa_fm1_sim_text(void) { return sim_text; }
const char *aa_fm1_check_text(void) { return check_text; }
#endif

void groove_screen_mmc(unsigned command)
{
    if (!calibrated) return;
    if (command == 1 || command == 9) { if (eng.running) aa_engine_stop(&eng, send, 0); }
    else if (command == 2 || command == 3) { if (!eng.running) aa_engine_start(&eng, hw_now(), hw_hz_measured / 100); }
}

static void say(const char *text) { notice = text; notice_until = fm1_millis() + 1500u; }

/* groove_factory_load with the stack aligned for the V14 library.
 * groove_sequence_restore (closed library, reached through
 * groove_project_apply_edit) keeps a 192-byte table in a 192-byte frame at
 * (sp + 31) & ~31: unless its sp is a multiple of 32 the table runs past the
 * frame and overwrites the saved r4-r10, and the caller then crashes
 * (fm1-emu, 2026-11-24: a project pointer of -1 at boot). The calls from
 * groove_factory_load down to it always take 560 bytes, so enter it with
 * sp % 32 == 16 (factory_sp keeps the value used, for emulator checks). */
#define FACTORY_SP_MOD 16u
uint32_t aa_factory_sp;
#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
static int factory_load(unsigned index)
{
#if defined(__clang__) && !defined(FM1_HOST_TEST)
    uint32_t sp;
    __asm__ volatile("%0 = sp" : "=r"(sp));
    volatile uint8_t *pad = __builtin_alloca(((sp - FACTORY_SP_MOD) & 31u) + 32u);
    pad[0] = 0;
    for (unsigned i = 0; i < 8; ++i) {                 /* alloca may round: step until aligned */
        __asm__ volatile("%0 = sp" : "=r"(sp));
        if ((sp & 31u) == FACTORY_SP_MOD) break;
        volatile uint8_t *more = __builtin_alloca(4); more[0] = 0;
    }
    __asm__ volatile("%0 = sp" : "=r"(sp));
    aa_factory_sp = sp;
#endif
    return groove_factory_load(index);
}

#include "aa_fm1_preset.inc"
#include "aa_fm1_pages.inc"
#include "aa_fm1_midiin.inc"

/* Boot simulation: the same band for 10 simulated seconds at 100 passes/s,
 * a fake synth port taking 6 messages per pass, USB "not ready" - no SDK
 * calls. On the PC this gives 180 note-ons, queue max 12, 0 dropped; the
 * P1 compiler fault gave 2997 / 503 / 88. */
static unsigned sim_budget, sim_ons;
static int sim_send(void *ctx, unsigned port, const uint8_t *m, uint8_t len)
{
    (void)ctx; (void)len;
    if (port == PORT_INTERNAL) {
        if (m[0] >= 0xf0) return 0;
        if (!sim_budget) return -2;
        --sim_budget;
        if ((m[0] & 0xf0) == 0x90 && m[2]) ++sim_ons;
    }
    return 0;
}
/* Boot check record, read by headless emulator runs (port/fm1/emu-run.ps1):
 * math self-test result (0 = pass), boot simulation note-ons, queue maximum,
 * synth messages dropped. */
int32_t aa_boot_check[4];

static void boot_sim(void)
{
    const int64_t hz = 24000000, t0 = 211000000;
    unsigned max_q = 0;
    aa_engine_init(&eng, hz, 120000);
    band_defaults();
    aa_engine_key(&eng, t0, 53, 1); aa_engine_key(&eng, t0, 57, 1); aa_engine_key(&eng, t0, 60, 1);
    aa_engine_start(&eng, t0, hz / 100);
    sim_ons = 0;
    for (int64_t now = t0; now < t0 + 10 * hz; now += hz / 100) {
        sim_budget = 6;
        aa_engine_process(&eng, now, sim_send, 0);
        if (eng.sched.count > max_q) max_q = eng.sched.count;
    }
    char *p = put_s(sim_text, "SIM "); p = put_u(p, sim_ons, 1);
    p = put_s(p, " Q"); p = put_u(p, max_q, 1);
    p = put_s(p, " D"); put_u(p, eng.stats.dropped[PORT_INTERNAL], 1);
    aa_boot_check[1] = (int32_t)sim_ons;
    aa_boot_check[2] = (int32_t)max_q;
    aa_boot_check[3] = (int32_t)eng.stats.dropped[PORT_INTERNAL];
}

/* Boot self-test of the arithmetic the timing core relies on (64-bit multiply,
 * divide, modulo, comparisons and the tempo map), with inputs the compiler
 * cannot fold. Results are compared with values computed on the PC. 0 = pass,
 * else the number of the first failing check. */

static volatile int64_t st_a = 1500000000LL, st_b = 120000, st_c = -7, st_d = 3840;
static volatile uint64_t st_u = 0x123456789abcdefULL;
static volatile uint32_t st_mbpm = 133333;
static volatile int64_t st_big = 211000000, st_big2 = 211240000, st_max = INT64_MAX, st_neg = -5;
static volatile int64_t st_hi_lo = 0x100000000LL, st_lo_hi = 0xffffffffLL;   /* 2^32 vs 2^32-1 */
static volatile uint64_t st_ulo = 0x00000001ffffffffULL, st_uhi = 0x0000000200000000ULL;
static volatile int64_t st_mt = 19440;
static volatile int32_t st_len32 = 240;
static unsigned selftest(void)
{
    if (st_a * 7 != 10500000000LL) return 1;
    if (st_a * 7 / 3 != 3500000000LL) return 2;
    if (st_a / st_b != 12500) return 3;
    if (st_a % st_b != 0) return 4;
    if (st_c / 2 != -3 || st_c % 2 != -1) return 5;
    if (st_u / 1000 != 81985529216486ULL) return 6;
    if (st_u % 1000 != 895ULL) return 7;
    if ((st_a << 3) != 12000000000LL || (st_u >> 40) != 74565ULL) return 8;
    struct aa_timebase tb;
    aa_timebase_init(&tb, 24000000, 120000, 0, 0);
    if (aa_timebase_hw(&tb, 960) != 12000000) return 9;
    if (aa_timebase_hw(&tb, 7200LL * 960) != 86400000000LL) return 10;
    if (aa_timebase_mt(&tb, 12000000) != 960) return 11;
    aa_timebase_init(&tb, 24000000, st_mbpm, 0, 0);
    if (aa_timebase_hw(&tb, st_d * 1000) != 43200108000LL) return 12;   /* computed on the PC */
    if (aa_timebase_mt(&tb, 43200108000LL) != 3839999) return 13;
    /* 64-bit comparisons: large positives, INT64_MAX, negatives, mixed signs. */
    if (st_big >= st_max) return 14;
    if (!(st_max > st_big)) return 15;
    if (!(st_neg < st_big) || st_neg >= 0) return 16;
    if (!(st_big2 > st_big) || st_big2 <= st_big) return 17;
    if ((st_big < st_big2 ? st_big : st_big2) != st_big) return 18;
    if (!(st_hi_lo > st_lo_hi)) return 19;          /* high word decides */
    if (st_lo_hi >= st_hi_lo) return 20;
    if (!(st_ulo < st_uhi)) return 21;
    /* 64-bit divided by a 32-bit value (the engine's next_mt / step_len
     * pattern: lets the compiler pick a native 64/32 divide). */
    {
        int64_t x = st_mt; int32_t l = st_len32;
        if (x / l != 81) return 22;
        if (x % l != 0) return 23;
        int64_t y = st_big; int32_t d = st_len32;
        if (y / d != 879166) return 24;              /* 211000000 / 240 = 879166.67 */
        if (y % d != 160) return 25;
        int64_t z = st_neg; if (z / l != 0 || z % l != -5) return 26;
        int64_t w = (int64_t)st_mt * 1000; if (w / l != 81000) return 27;
    }
    return 0;
}


/* Live timing record, read by headless emulator runs (emu-run.ps1 -Live):
 * [0] max lateness us, [1..8] lateness histogram (<50us <100 <250 <500 <1ms
 * <2ms <5ms >=5ms), [9] interrupt wakes, [10] messages sent, [11] passes.
 * Wake build only: [12] max and [13] mean delay (us) from the interrupt's
 * request to the start of the woken pass, [14] wakes pushed later by the
 * minimum gap, [15] arms for an event already due (blocked port), [16] max
 * wait before a due event (us). Both builds: [17] max early send (us),
 * [18] events sent 50 us or more early. Wake build: [19] repeated requests. */
int32_t aa_live[20];
static uint32_t total_passes, total_sent;

/* ---------------- dispatcher wake (TEST BUILD: AA_FM1_IRQ_WAKE) ----------------
 * The control task arms a wake time (TIMER4 ticks) just before the next queued
 * event; the 10 kHz scan interrupt (aa_fm1_panel.c) checks it and requests a
 * control pass. Interrupt side: RAM code, reads only these words and the
 * TIMER4 counter, then calls fm1_control_request() at most once per arming. */
#ifdef AA_FM1_IRQ_WAKE
/* The wake is requested AA_WAKE_LEAD_US before the next event; the woken pass
 * then waits (at most AA_WAKE_SPIN_US) until the event is due and sends it on
 * time, so nothing goes out early. Wakes are at least AA_WAKE_GAP_US after a
 * pass; for an event that is already due (its port refused it) the gap is
 * 1 ms, so a blocked port cannot cause a storm of passes. */
#ifndef AA_WAKE_LEAD_US
#define AA_WAKE_LEAD_US 600
#endif
#ifndef AA_WAKE_SPIN_US
#define AA_WAKE_SPIN_US 800
#endif
#ifndef AA_WAKE_GAP_US
#define AA_WAKE_GAP_US 100
#endif
#define AA_WAKE_RETRY_US 500
static volatile uint32_t wake_at, wake_count, wake_fired_at, wake_retry_at, wake_retries;
static volatile uint8_t wake_armed, wake_requested;
static uint32_t wake_seen, wake_lat_max, wake_lat_n, wake_gap_pushed, wake_blocked, wake_spin_max;
static uint64_t wake_lat_sum;
FM1_AUDIO_CODE void aa_wake_check(void)
{
    if (aa_flash_busy) return;             /* the request path runs from Flash: never during a write */
    uint32_t t = *(volatile uint32_t *)0x10804u;                        /* TIMER4 count */
    if (wake_armed) {
        if ((int32_t)(t - wake_at) < 0) return;
        wake_armed = 0;
        wake_requested = 1;
        wake_fired_at = wake_retry_at = t;
        ++wake_count;
        fm1_control_request();
    } else if (wake_requested && (int32_t)(t - wake_retry_at) >= (int32_t)(24 * AA_WAKE_RETRY_US)) {
        /* No pass has started: the request may have landed while a pass was
         * finishing (the SDK ignores it then). Ask again. */
        wake_retry_at = t;
        ++wake_retries;
        fm1_control_request();
    }
}
static void wake_pass_start(void)                          /* first thing in a control pass */
{
    wake_requested = 0;                                    /* any pass serves the request */
    uint32_t n = wake_count;
    if (n != wake_seen) {
        wake_seen = n;
        uint32_t lat = (fm1_device_ticks() - wake_fired_at) / (uint32_t)(hw_hz_measured / 1000000);
        if (lat > wake_lat_max) wake_lat_max = lat;
        wake_lat_sum += lat; ++wake_lat_n;
    }
    /* Wait out the last moments before an event that is about to fall due. */
    if (!calibrated || !eng.running) return;
    const struct aa_event *h = aa_sched_peek(&eng.sched);
    if (!h) return;
    int64_t now = hw_now(), wait = h->hw - now;
    if (wait <= 0 || wait > hw_hz_measured / 1000000 * AA_WAKE_SPIN_US) return;
    while (hw_now() < h->hw) {}
    uint32_t us = (uint32_t)(wait / (hw_hz_measured / 1000000));
    if (us > wake_spin_max) wake_spin_max = us;
}
static void wake_arm(void)
{
    wake_armed = 0;
    wake_requested = 0;
    if (!calibrated || !eng.running) return;
    const struct aa_event *h = aa_sched_peek(&eng.sched);
    if (!h) return;
    int64_t now = hw_now(), at = h->hw - hw_hz_measured / 1000000 * AA_WAKE_LEAD_US;
    int64_t gap = hw_hz_measured / 1000000 * AA_WAKE_GAP_US;
    if (h->hw <= now) { gap = hw_hz_measured / 1000; ++wake_blocked; }
    if (at < now + gap) { at = now + gap; ++wake_gap_pushed; }
    wake_at = (uint32_t)at;
    __asm__ volatile("" ::: "memory");
    wake_armed = 1;
}
#endif

static void control_pass(void)
{
    struct fm1_controls in;
#ifdef AA_FM1_IRQ_WAKE
    wake_pass_start();
#endif
    /* Send what is due before any panel or UI work (one synth budget per pass). */
    int_budget = INT_BUDGET;
    unsigned sent_now = calibrated ? aa_engine_process(&eng, hw_now(), send, 0) : 0;
    fm1_controls_read(&in);
    (void)groove_master_update(in.knob);              /* MASTER = audition volume */
    uint32_t ms = fm1_millis();
    if (ms - last_ms > loop_max_ms && calibrated) loop_max_ms = ms - last_ms;
    last_ms = ms;
    int64_t now = hw_now();

    /* Measure the tick rate against the millisecond clock over 500 ms. */
    if (!calibrated && ms - cal_ms0 >= 500u) {
        uint32_t dt = fm1_device_ticks() - cal_ticks0, dms = ms - cal_ms0;
        int64_t hz = (int64_t)dt * 1000 / dms;
        hz = (hz + 500) / 1000 * 1000;                /* whole kHz keeps the tempo map exact */
        if (hz < 1000000) hz = 1000000;
        hw_hz_measured = hz;
        aa_engine_init(&eng, hz, 120000);
        preset_load();                       /* "Exploring Arp Attack", or blank (GLO > START) */
        /* The synth's sounds: Arp Attack's set replaces whatever project the
         * kit restored at boot (in memory only; nothing is written). */
        (void)factory_load(settings.start_blank ? 1u : 0u);
        aa_clockin_init(&clk, hz);
        calibrated = 1;
        say("READY - PLAY KEYS");
    }

    uint32_t pressed = in.buttons & ~prev_buttons;
    if (calibrated) pages_input(&in, pressed, now);
    prev_buttons = in.buttons; prev_keys = in.keys;
    if (calibrated) midi_in_pass();

    if (calibrated) sent_now += aa_engine_process(&eng, hw_now(), send, 0);   /* after key changes */
#ifdef AA_FM1_IRQ_WAKE
    aa_live[9] = (int32_t)wake_count;
    aa_live[12] = (int32_t)wake_lat_max;
    aa_live[13] = wake_lat_n ? (int32_t)(wake_lat_sum / wake_lat_n) : 0;
    aa_live[14] = (int32_t)wake_gap_pushed; aa_live[15] = (int32_t)wake_blocked;
    aa_live[16] = (int32_t)wake_spin_max;
    aa_live[19] = (int32_t)wake_retries;
#endif
    count_sent += sent_now; total_sent += sent_now;
    ++count_passes; ++total_passes;
    if (calibrated) {
        aa_live[0] = (int32_t)(eng.stats.max_late * 1000000 / hw_hz_measured);
        for (unsigned i = 0; i < AA_LATE_BUCKETS; ++i) aa_live[1 + i] = (int32_t)eng.stats.late_buckets[i];
        aa_live[10] = (int32_t)total_sent; aa_live[11] = (int32_t)total_passes;
        aa_live[17] = (int32_t)(eng.stats.max_early * 1000000 / hw_hz_measured);
        aa_live[18] = (int32_t)eng.stats.early_50us;
    }
    if (ms - rate_ms >= 1000u) {
        rate_passes = count_passes; rate_sent = count_sent;
        count_passes = count_sent = 0; rate_ms = ms;
    }

    /* Screen: compose every 50 ms (at once after a page change), then paint at
     * most one changed line per pass (a line costs bus time; the engine runs
     * every pass, before the screen). A full page appears in about 150 ms. */
    if (ms - paint_ms >= 50u || ui_dirty) {          /* bands are hashed once per update, not per pass */
        paint_ms = ms; ui_dirty = 0; pages_compose();
        for (unsigned r = 0; r < ROWS; ++r) want_sum[r] = band_sum(r);
    }
    for (unsigned tries = 0; tries < ROWS; ++tries) {
        unsigned r = paint_row; paint_row = (uint8_t)((paint_row + 1) % ROWS);
        if (want_sum[r] != shown_sum[r]) { paint_band(r); shown_sum[r] = want_sum[r]; break; }
    }
}

void groove_screen_control(void)
{
    control_pass();
#ifdef AA_FM1_IRQ_WAKE
    wake_arm();                 /* last: a request made while the pass runs would be ignored */
#endif
}

#ifdef FM1_HOST_TEST
/* Host harness access to the pages (tests/host/test_port_host.c). */
const char *aa_fm1_row(unsigned r) { return r < ROWS ? want[r] : ""; }
static unsigned row_mask(unsigned r, uint8_t bg)
{
    unsigned m = 0;
    for (unsigned c = 0; r < ROWS && c < COLS; ++c) if (want_bg[r][c] == bg) m |= 1u << c;
    return m;
}
unsigned aa_fm1_row_hl(unsigned r) { return row_mask(r, C_HOT); }
unsigned aa_fm1_row_bg(unsigned r, unsigned bg) { return row_mask(r, (uint8_t)bg); }
const char *aa_fm1_tile_name(unsigned k) { return k < 4 ? tiles[k].name : ""; }
const char *aa_fm1_tile_val(unsigned k) { return k < 4 ? tiles[k].val : ""; }
unsigned aa_fm1_tile_icon(unsigned k) { return k < 4 ? tiles[k].icon : 0; }
unsigned aa_fm1_tile_hot(unsigned k) { return k < 4 ? tiles[k].hot : 0; }
/* Render the whole screen into a 240 x 240 RGB565 frame (host previews). */
void aa_fm1_render(uint16_t *frame)
{
    for (unsigned r = 0; r < ROWS; ++r) {
        band_y = r * 16u;
        for (unsigned i = 0; i < sizeof line_px / sizeof line_px[0]; ++i) line_px[i] = pal[C_BACK];
        if (r >= 1 && r <= 5) paint_tiles(); else paint_text(r);
        memcpy(frame + r * 16u * FM1_SCREEN_WIDTH, line_px, sizeof line_px);
    }
}
void aa_fm1_compose(void) { pages_compose(); }
unsigned aa_fm1_page(void) { return page; }
unsigned aa_fm1_track(void) { return track_sel; }
const struct aa_settings *aa_fm1_settings(void) { return &settings; }
struct aa_settings *aa_fm1_settings_rw(void) { return &settings; }
uint32_t aa_fm1_midi_lost(void) { return mi_dropped; }
long long aa_fm1_clock_err(void) { return (long long)clk_err; }
const char *aa_fm1_notice(void) { return notice ? notice : ""; }
long long aa_fm1_mt_now(void) { return (long long)aa_timebase_mt(&eng.tb, hw_now()); }
unsigned aa_fm1_clock_state(void) { return clk.state; }
unsigned aa_fm1_sub(void) { return sub_idx[page]; }
const char *aa_fm1_page_name(unsigned pg) { return pg < PG_COUNT ? pages[pg].name : ""; }
const char *aa_fm1_sub_name(unsigned pg, unsigned s) { return pg < PG_COUNT && s < pages[pg].subs ? pages[pg].sub[s].name : ""; }
unsigned aa_fm1_subs(unsigned pg) { return pg < PG_COUNT ? pages[pg].subs : 0; }
static unsigned host_knob(unsigned k) { return k < 4 ? knob_param(pages[page].sub[sub_idx[page]].k[k]) : P_NONE; }
int aa_fm1_knob_get(unsigned k) { return pv_get(host_knob(k)); }
unsigned aa_fm1_knob_step(unsigned k) { return pm[host_knob(k)].step; }
int aa_fm1_knob_lo(unsigned k) { return pm[host_knob(k)].lo; }
int aa_fm1_knob_hi(unsigned k) { return pm[host_knob(k)].hi; }
const char *aa_fm1_knob_name(unsigned k) { return pm[host_knob(k)].name; }
void aa_fm1_knob_text(unsigned k, char out[8]) { fmt_value(host_knob(k), out); }
void aa_fm1_load(unsigned blank) { preset_load_now(blank); }
#endif
