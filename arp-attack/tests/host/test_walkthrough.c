/* SPDX-License-Identifier: GPL-3.0-only
 * The user guide's walkthrough (docs/guide/walkthrough.txt), run against the
 * real FM-1 port with SDK stand-ins:
 *   1. every command is performed with panel input only (page buttons,
 *      SELECT, K1-K4, keys, SAVE) - knob turns are worked out from the value
 *      each knob shows, exactly as a player would turn it;
 *   2. the resulting project must match the built-in "Exploring Arp Attack"
 *      preset (every setting the walkthrough builds);
 *   3. the same input, with timings, is written for the emulator
 *      (walkthrough.keys, walkthrough.snaps) and a step log for the guide
 *      (walkthrough.json).
 * The performance recipes (recipes.txt) use the same runner, with MIDI in
 * from an imagined keyboard (hold, release, pedal, cc) and listen, which
 * records what every track played so the guide's claims can be checked.
 * Usage: test_walkthrough <walkthrough.txt> <output dir>
 */
#include "fm1_standins.h"
#include "aa_engine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static void save_frame(const char *snap);

static int failures, checks;
#define CHECK(cond, ...) do { ++checks; if (!(cond)) { ++failures; \
    printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

const struct aa_engine *aa_fm1_engine(void);
const char *aa_fm1_row(unsigned r);
void aa_fm1_compose(void);
unsigned aa_fm1_page(void);
unsigned aa_fm1_sub(void);
unsigned aa_fm1_track(void);
const char *aa_fm1_page_name(unsigned pg);
const char *aa_fm1_sub_name(unsigned pg, unsigned s);
unsigned aa_fm1_subs(unsigned pg);
int aa_fm1_knob_get(unsigned k);
unsigned aa_fm1_knob_step(unsigned k);
int aa_fm1_knob_lo(unsigned k);
int aa_fm1_knob_hi(unsigned k);
const char *aa_fm1_knob_name(unsigned k);
void aa_fm1_knob_text(unsigned k, char out[8]);
void aa_fm1_load(unsigned blank);

/* Panel: button numbers as in the SDK (fm1_controls.buttons bits). */
static const char *const button_name[14] = {"OCT-", "OCT+", "FX", "SCL", "ENV", "LFO", "EDIT", "GLO",
                                            "HOME", "SAVE", "ARP", "SEQ", "PLAY", "REC"};
static const char *const page_button[9] = {"HOME", "ARP", "SCL", "SEQ", "EDIT", "ENV", "LFO", "FX", "GLO"};
static const char *const lane_names[8] = {"PITCH", "VELO", "GATE", "OCTAV", "PROB", "RATCH", "DELAY", "MOD"};

static uint64_t t0_ticks;
static unsigned now_ms(void) { return (unsigned)((sim_ticks - t0_ticks) / 24000u); }
static FILE *keys_out, *snaps_out, *json_out;
static int first_key = 1, first_json = 1;

static void emit_key(const char *item)
{
    fprintf(keys_out, "%s%s", first_key ? "" : ",", item);
    first_key = 0;
}
static void passes(unsigned n) { while (n--) pass(); }
/* MIDI in from a keyboard on channel 1 over USB, as the SDK delivers it. */
static void midi_in(uint8_t a, uint8_t b, uint8_t c)
{
    char item[48]; uint8_t m[3] = {a, b, c};
    sprintf(item, "%u:midi:%02x%02x%02x", now_ms(), a, b, c); emit_key(item);
    fm1_app_midi_received(FM1_MIDI_USB, m, 3);
}
static int note_number(const char *s)                  /* C4 = 60, D3 = 50, F#3, Bb2 */
{
    static const int base[7] = {9, 11, 0, 2, 4, 5, 7};    /* A..G */
    if (*s < 'A' || *s > 'G') return -1;
    int n = base[*s++ - 'A'];
    if (*s == '#') { ++n; ++s; } else if (*s == 'b') { --n; ++s; }
    return n + 12 * (atoi(s) + 1);
}
static uint8_t held_notes[16], held_count;

static int button_index(const char *name)
{
    for (int b = 0; b < 14; ++b) if (!strcmp(button_name[b], name)) return b;
    return -1;
}
static void tap_button(int b)                       /* held 60 ms, then 60 ms released */
{
    char item[48];
    sprintf(item, "%u-%u:%s", now_ms(), now_ms() + 60, button_name[b]);
    emit_key(item);
    buttons_now = 1u << b; passes(6); buttons_now = 0; passes(6);
}
static void tap_key(unsigned k, int with_save)      /* k: 0-based key */
{
    char item[64];
    unsigned t = now_ms();
    if (with_save) {
        sprintf(item, "%u-%u:SAVE", t, t + 120); emit_key(item);
        buttons_now = 1u << 9; passes(3);
    }
    sprintf(item, "%u-%u:n%u", now_ms(), now_ms() + 60, k); emit_key(item);
    keys_now = 1u << k; passes(6); keys_now = 0; passes(3);
    if (with_save) { buttons_now = 0; }
    passes(6);
}
/* One encoder event. The emulator (like a real encoder) delivers a turn at
 * about one click per 8 ms (measured: 24 clicks in ~190 ms), so wait 40 ms
 * plus 9 ms per click before the next input, or the rest of a long turn lands
 * on whatever page the next button opens. */
static void turn_enc(unsigned sdk_index, int detents)
{
    char item[48];
    if (!detents) return;
    sprintf(item, "%u:enc%u:%+d", now_ms(), sdk_index, detents);
    emit_key(item);
    enc_now[sdk_index] = (int16_t)detents;
    unsigned clicks = (unsigned)(detents < 0 ? -detents : detents);
    passes(4 + (9 * clicks + 9) / 10);
}

static void json_str(const char *s)
{
    fputc('"', json_out);
    for (; *s; ++s) { if (*s == '"' || *s == '\\') fputc('\\', json_out); fputc(*s, json_out); }
    fputc('"', json_out);
}
static void json_begin(const char *kind)
{
    fprintf(json_out, "%s\n  {\"kind\": ", first_json ? "" : ",");
    json_str(kind);
    fprintf(json_out, ", \"ms\": %u, \"page\": ", now_ms());
    json_str(aa_fm1_page_name(aa_fm1_page()));
    fprintf(json_out, ", \"sub\": ");
    json_str(aa_fm1_sub_name(aa_fm1_page(), aa_fm1_sub()));
    fprintf(json_out, ", \"track\": %u", aa_fm1_track() + 1);
    first_json = 0;
}
static void json_end(void) { fprintf(json_out, "}"); }

static int goto_page(const char *name, unsigned sub)
{
    int pg = -1;
    for (int i = 0; i < 9; ++i) if (!strcmp(page_button[i], name)) pg = i;
    if (pg < 0 || sub >= aa_fm1_subs((unsigned)pg)) return 0;
    int b = button_index(name);
    if (aa_fm1_page() != (unsigned)pg) tap_button(b);
    for (int i = 0; i < 6 && aa_fm1_sub() != sub; ++i) tap_button(b);
    return aa_fm1_page() == (unsigned)pg && aa_fm1_sub() == sub;
}

/* Turn knob k (0-based) until it shows `value`. Returns 0 if it cannot. */
static int set_knob(unsigned k, int value)
{
    int cur = aa_fm1_knob_get(k), step = (int)aa_fm1_knob_step(k);
    int lo = aa_fm1_knob_lo(k), hi = aa_fm1_knob_hi(k);
    if (value < lo || value > hi) return 0;
    if (cur == value) return 1;
    int d = (value - cur) / step;
    if ((value - cur) % step) d += value > cur ? 1 : -1;     /* the knob rounds to its step */
    turn_enc(2 + k, d);
    if (aa_fm1_knob_get(k) != value) {                       /* e.g. a value off the step grid */
        int fix = value > aa_fm1_knob_get(k) ? 1 : -1;
        for (int i = 0; i < 4 && aa_fm1_knob_get(k) != value; ++i) turn_enc(2 + k, fix);
    }
    return aa_fm1_knob_get(k) == value;
}

static int run(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) { printf("cannot open %s\n", path); return 0; }
    char line[512];
    int lineno = 0, ok = 1;
    while (fgets(line, sizeof line, f)) {
        ++lineno;
        line[strcspn(line, "\r\n")] = 0;
        if (!line[0] || line[0] == '#') continue;
        char cmd[16] = {0}, *arg = line;
        sscanf(line, "%15s", cmd);
        arg = line + strlen(cmd); while (*arg == ' ') ++arg;
        if (!strcmp(cmd, "section") || !strcmp(cmd, "say") || !strcmp(cmd, "recipe") || !strcmp(cmd, "step") ||
            !strcmp(cmd, "hear") || !strcmp(cmd, "tip")) {
            json_begin(cmd); fprintf(json_out, ", \"text\": "); json_str(arg); json_end();
        } else if (!strcmp(cmd, "page")) {
            char name[16]; unsigned sub;
            if (sscanf(arg, "%15s %u", name, &sub) != 2 || !goto_page(name, sub)) { printf("line %d: page %s failed\n", lineno, arg); ok = 0; }
        } else if (!strcmp(cmd, "track")) {
            int t = atoi(arg) - 1;
            turn_enc(0, t - (int)aa_fm1_track());
            json_begin("track"); json_end();
            if ((int)aa_fm1_track() != t) { printf("line %d: track %d failed\n", lineno, t + 1); ok = 0; }
        } else if (!strcmp(cmd, "set") || !strcmp(cmd, "turn")) {
            int k, v; char before[8], after[8];
            if (sscanf(arg, "%d %d", &k, &v) != 2 || k < 1 || k > 4) { printf("line %d: bad %s\n", lineno, line); ok = 0; continue; }
            aa_fm1_knob_text((unsigned)k - 1, before);
            const char *kname = aa_fm1_knob_name((unsigned)k - 1);
            int done = !strcmp(cmd, "set") ? set_knob((unsigned)k - 1, v) : (turn_enc((unsigned)(2 + k - 1), v), 1);
            aa_fm1_knob_text((unsigned)k - 1, after);
            if (!done) { printf("line %d: %s K%d to %d failed (shows %s)\n", lineno, kname, k, v, after); ok = 0; }
            json_begin("knob");
            fprintf(json_out, ", \"knob\": %d, \"name\": ", k); json_str(kname);
            fprintf(json_out, ", \"from\": "); json_str(before);
            fprintf(json_out, ", \"to\": "); json_str(after); json_end();
        } else if (!strcmp(cmd, "press")) {
            int b = button_index(arg);
            if (b < 0) { printf("line %d: no button %s\n", lineno, arg); ok = 0; continue; }
            tap_button(b);
            json_begin("press"); fprintf(json_out, ", \"button\": "); json_str(arg); json_end();
        } else if (!strcmp(cmd, "key") || !strcmp(cmd, "savekey")) {
            int k = atoi(arg);
            tap_key((unsigned)(k - 1), cmd[0] == 's');
            json_begin(cmd); fprintf(json_out, ", \"key\": %d", k); json_end();
        } else if (!strcmp(cmd, "lane")) {
            char name[16]; int len, n = 0, pos = 0, v[32];
            if (sscanf(arg, "%15s %d%n", name, &len, &pos) != 2) { printf("line %d: bad lane\n", lineno); ok = 0; continue; }
            const char *q = arg + pos; int used;
            while (n < 32 && sscanf(q, "%d%n", &v[n], &used) == 1) { q += used; ++n; }
            int lane = -1;
            for (int i = 0; i < 8; ++i) if (!strcmp(lane_names[i], name)) lane = i;
            if (lane < 0 || n != len) { printf("line %d: lane %s: %d values for length %d\n", lineno, name, n, len); ok = 0; continue; }
            ok &= goto_page("SEQ", 0) && set_knob(0, lane) && set_knob(1, len);
            ok &= goto_page("EDIT", 0);
            for (int i = 0; i < n; ++i) if (v[i]) { tap_key((unsigned)i, 0); ok &= set_knob(2, v[i]); }
            const struct aa_lane *ln = &aa_fm1_engine()->track[aa_fm1_track()].lanes.lane[lane];
            for (int i = 0; i < n; ++i) if (ln->value[i] != v[i]) { printf("line %d: lane %s step %d is %d, want %d\n", lineno, name, i + 1, ln->value[i], v[i]); ok = 0; }
            json_begin("lane"); fprintf(json_out, ", \"lane\": "); json_str(name);
            fprintf(json_out, ", \"length\": %d, \"values\": [", len);
            for (int i = 0; i < n; ++i) fprintf(json_out, "%s%d", i ? ", " : "", v[i]);
            fprintf(json_out, "]"); json_end();
        } else if (!strcmp(cmd, "snap")) {
            passes(40);                                    /* let the screen settle */
            fprintf(snaps_out, "%u %s\n", now_ms(), arg);
            json_begin("snap"); fprintf(json_out, ", \"name\": "); json_str(arg);
            aa_fm1_compose();
            fprintf(json_out, ", \"screen\": [");
            for (unsigned r = 0; r < 15; ++r) { if (r) fprintf(json_out, ", "); json_str(aa_fm1_row(r)); }
            fprintf(json_out, "]"); json_end();
            save_frame(arg);
            passes(10);
        } else if (!strcmp(cmd, "hold")) {                 /* hold notes on the MIDI keyboard */
            char tmp[256]; strncpy(tmp, arg, sizeof tmp - 1); tmp[sizeof tmp - 1] = 0;
            json_begin("hold"); fprintf(json_out, ", \"notes\": "); json_str(arg); json_end();
            for (char *tok = strtok(tmp, " "); tok; tok = strtok(0, " ")) {
                int n = note_number(tok);
                if (n < 0 || n > 127) { printf("line %d: bad note %s\n", lineno, tok); ok = 0; continue; }
                midi_in(0x90, (uint8_t)n, 100);
                if (held_count < 16) held_notes[held_count++] = (uint8_t)n;
                passes(1);
            }
            passes(5);
        } else if (!strcmp(cmd, "release")) {              /* let go of every held note */
            for (unsigned i = 0; i < held_count; ++i) midi_in(0x80, held_notes[i], 0);
            held_count = 0;
            json_begin("release"); json_end();
            passes(5);
        } else if (!strcmp(cmd, "pedal")) {
            int on = !strcmp(arg, "on");
            midi_in(0xb0, 64, on ? 127 : 0);
            json_begin("pedal"); fprintf(json_out, ", \"on\": %d", on); json_end();
            passes(2);
        } else if (!strcmp(cmd, "cc")) {
            int n, v;
            if (sscanf(arg, "%d %d", &n, &v) != 2) { printf("line %d: bad cc\n", lineno); ok = 0; continue; }
            midi_in(0xb0, (uint8_t)n, (uint8_t)v);
            json_begin("cc"); fprintf(json_out, ", \"cc\": %d, \"value\": %d", n, v); json_end();
            passes(2);
        } else if (!strcmp(cmd, "listen")) {               /* play on; record what each track plays */
            unsigned secs = (unsigned)atoi(arg);
            memset(ch_on, 0, sizeof ch_on); memset(ch_hi, 0, sizeof ch_hi); memset(ch_pcs, 0, sizeof ch_pcs);
            memset(ch_nlens, 0, sizeof ch_nlens); memset(ch_start, 0, sizeof ch_start);
            for (unsigned t = 0; t < 16; ++t) ch_lo[t] = 128;
            passes(secs * 100);
            json_begin("listen"); fprintf(json_out, ", \"seconds\": %u, \"tracks\": [", secs);
            printf("    listen %us:", secs);
            for (unsigned t = 0; t < 8; ++t) {
                fprintf(json_out, "%s{\"notes\": %u, \"low\": %u, \"high\": %u, \"pcs\": %u, \"lengths\": %u}",
                        t ? ", " : "", ch_on[t], ch_on[t] ? ch_lo[t] : 0, ch_hi[t], ch_pcs[t], ch_nlens[t]);
                printf(" %u:%u[%u-%u %03x L%u]", t + 1, ch_on[t], ch_on[t] ? ch_lo[t] : 0, ch_hi[t], ch_pcs[t], ch_nlens[t]);
            }
            fprintf(json_out, "]"); json_end();
            const struct aa_chord *c = aa_harmony_chord_at(&aa_fm1_engine()->harmony, (int64_t)1 << 40);
            printf("  chord %s root %u mask %03x run %u\n", aa_chord_name(c->type), c->root, c->mask, aa_fm1_engine()->running);
        } else { printf("line %d: unknown command %s\n", lineno, cmd); ok = 0; }
    }
    fclose(f);
    return ok;
}

/* ---- compare the walkthrough's project with the built-in preset ---- */
static int diffs;
#define SAME(what, a, b) do { if ((a) != (b)) { ++diffs; printf("  differs: %s (walkthrough %d, preset %d)\n", what, (int)(a), (int)(b)); } } while (0)
static void compare_params(const char *where, unsigned t, const struct aa_arp_params *a, const struct aa_arp_params *b)
{
    char w[64];
#define P(field) do { sprintf(w, "%s track %u " #field, where, t + 1); SAME(w, a->field, b->field); } while (0)
    P(algo); P(rate); P(octaves); P(gate_pct); P(swing); P(transpose); P(velocity); P(channel); P(ports);
    P(source); P(follow); P(mirror_delay); P(euclid_k); P(euclid_n); P(euclid_rot); P(density); P(ratchet);
    if (b->follow == AA_FOLLOW_PASSING) P(strictness);
#undef P
}
static void compare(const struct aa_engine *w, const struct aa_engine *p)
{
    char s[64];
    SAME("tempo", w->tb.mbpm, p->tb.mbpm);
    SAME("key", w->harmony.key, p->harmony.key);
    SAME("scale", w->harmony.scale_type, p->harmony.scale_type);
    SAME("octave anchor", w->harmony.base_note, p->harmony.base_note);
    SAME("progression on", w->harmony.chain_active, p->harmony.chain_active);
    for (unsigned t = 0; t < AA_TRACKS; ++t) {
        const struct aa_track *a = &w->track[t], *b = &p->track[t];
        compare_params("", t, &a->arp.p, &b->arp.p);
        sprintf(s, "track %u mute", t + 1); SAME(s, a->arp.mute, b->arp.mute);
        int ma = -1, mb = -1;
        /* both copies point into the live engine (the copy was taken from it) */
        for (unsigned i = 0; i < AA_TRACKS; ++i) { if (a->arp.mirror == &p->track[i].arp) ma = (int)i; if (b->arp.mirror == &p->track[i].arp) mb = (int)i; }
        if (b->arp.p.source == AA_SRC_MIRROR) { sprintf(s, "track %u mirrors", t + 1); SAME(s, ma, mb); }
        sprintf(s, "track %u lanes in use", t + 1); SAME(s, a->lanes.enabled, b->lanes.enabled);
        for (unsigned l = 0; l < AA_LANES; ++l) if ((b->lanes.enabled >> l) & 1u) {
            sprintf(s, "track %u lane %s length", t + 1, lane_names[l]); SAME(s, a->lanes.lane[l].length, b->lanes.lane[l].length);
            for (unsigned i = 0; i < b->lanes.lane[l].length; ++i) {
                sprintf(s, "track %u lane %s step %u", t + 1, lane_names[l], i + 1);
                SAME(s, a->lanes.lane[l].value[i], b->lanes.lane[l].value[i]);
            }
        }
        sprintf(s, "track %u feel", t + 1); SAME(s, a->human.profile, b->human.profile);
    }
    for (unsigned i = 0; i < 2; ++i) {
        sprintf(s, "LFO %u shape", i + 1); SAME(s, w->mods.lfo[i].shape, p->mods.lfo[i].shape);
        sprintf(s, "LFO %u cycle", i + 1); SAME(s, w->mods.lfo[i].period, p->mods.lfo[i].period);
    }
    for (unsigned i = 0; i < AA_MOD_SLOTS; ++i) {
        const struct aa_mod_slot *a = &w->mods.slot[i], *b = &p->mods.slot[i];
        if (!b->enabled && !a->enabled) continue;
        sprintf(s, "slot %u from", i + 1); SAME(s, a->source, b->source);
        sprintf(s, "slot %u to", i + 1); SAME(s, a->dest, b->dest);
        sprintf(s, "slot %u track", i + 1); SAME(s, a->track, b->track);
        sprintf(s, "slot %u depth", i + 1); SAME(s, a->depth, b->depth);
        sprintf(s, "slot %u on", i + 1); SAME(s, a->enabled, b->enabled);
    }
    for (unsigned m = 0; m < AA_MACROS; ++m) for (unsigned i = 0; i < AA_MACRO_TARGETS; ++i) {
        const struct aa_macro_target *a = &w->macro_map[m][i], *b = &p->macro_map[m][i];
        if (!a->enabled && !b->enabled) continue;
        sprintf(s, "macro %u slot %u on", m + 1, i + 1); SAME(s, a->enabled, b->enabled);
        sprintf(s, "macro %u slot %u param", m + 1, i + 1); SAME(s, a->param, b->param);
        sprintf(s, "macro %u slot %u track", m + 1, i + 1); SAME(s, a->track, b->track);
        sprintf(s, "macro %u slot %u min", m + 1, i + 1); SAME(s, a->min, b->min);
        sprintf(s, "macro %u slot %u max", m + 1, i + 1); SAME(s, a->max, b->max);
        sprintf(s, "macro %u slot %u curve", m + 1, i + 1); SAME(s, a->curve, b->curve);
    }
    for (unsigned sc = 0; sc < 3; ++sc) {
        sprintf(s, "scene %u stored", sc + 1); SAME(s, w->scene[sc].valid, p->scene[sc].valid);
        for (unsigned t = 0; t < AA_TRACKS; ++t) {
            sprintf(s, "scene %u", sc + 1);
            compare_params(s, t, &w->scene[sc].p[t], &p->scene[sc].p[t]);
            sprintf(s, "scene %u track %u mute", sc + 1, t + 1); SAME(s, w->scene[sc].mute[t], p->scene[sc].mute[t]);
        }
    }
}

/* With AA_FRAMES set to a folder, each snap is also rendered on the PC
 * (the firmware's own drawing code) and saved there as <name>.ppm. */
void aa_fm1_render(uint16_t *frame);
static void save_frame(const char *snap)
{
    const char *dir = getenv("AA_FRAMES");
    if (!dir || !*dir) return;
    static uint16_t frame[240 * 240];
    char path[600];
    aa_fm1_render(frame);
    sprintf(path, "%s/%s.ppm", dir, snap);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fputs("P6 240 240 255 ", f);
    for (unsigned i = 0; i < 240 * 240; ++i) {
        const unsigned c = frame[i];
        fputc((int)((c >> 11) << 3 | (c >> 13)), f); fputc((int)(((c >> 5) & 63) << 2 | ((c >> 9) & 3)), f);
        fputc((int)((c & 31) << 3 | ((c >> 2) & 7)), f);
    }
    fclose(f);
}

int main(int argc, char **argv)
{
    if (argc < 3) { printf("usage: test_walkthrough script.txt outdir [--no-compare]\n"); return 2; }
    char path[600], name[128];
    const char *base = strrchr(argv[1], '/'), *b2 = strrchr(argv[1], '\\');
    if (!base || (b2 && b2 > base)) base = b2;
    base = base ? base + 1 : argv[1];
    strncpy(name, base, sizeof name - 1); name[sizeof name - 1] = 0;
    if (strrchr(name, '.')) *strrchr(name, '.') = 0;
    int do_compare = !(argc > 3 && !strcmp(argv[3], "--no-compare"));
    printf("Arp Attack guide walkthrough on the real port\n");
    sprintf(path, "%s/%s.keys", argv[2], name); keys_out = fopen(path, "w");
    sprintf(path, "%s/%s.snaps", argv[2], name); snaps_out = fopen(path, "w");
    sprintf(path, "%s/%s.json", argv[2], name); json_out = fopen(path, "w");
    if (!keys_out || !snaps_out || !json_out) { printf("cannot write to %s\n", argv[2]); return 2; }
    fprintf(json_out, "[");
    sim_ticks = 211000000; t0_ticks = sim_ticks;
    groove_screen_init();
    passes(150);                                           /* 1.5 s: boot and calibration */
    int ok = run(argv[1]);
    CHECK(ok, "every walkthrough step is possible on the panel");
    passes(100);
    if (do_compare) {
        static struct aa_engine built;
        built = *aa_fm1_engine();
        aa_fm1_load(0);                                     /* the built-in preset */
        diffs = 0;
        compare(&built, aa_fm1_engine());
        CHECK(diffs == 0, "the walkthrough builds exactly the built-in Exploring preset (%d differences)", diffs);
    }
    fprintf(json_out, "\n]\n");
    fprintf(keys_out, "\n");
    printf("  %s: %u ms of panel input\n", name, now_ms());
    fclose(keys_out); fclose(snaps_out); fclose(json_out);
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
