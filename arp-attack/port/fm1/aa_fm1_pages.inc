/* SPDX-License-Identifier: GPL-3.0-only WITH GPL-3.0-linking-exception
 * Arp Attack - FM-1 port: control pages (Phase 2 section 7).
 * Included by aa_fm1_ui.c (one translation unit: it shares the engine, the
 * screen helpers and the selected track without exporting them).
 *
 * Controls:
 *   page buttons  HOME ARP SCL SEQ EDIT ENV LFO FX GLO open a page; pressing
 *                 the same button again shows its next subpage
 *   K1-K4         the four parameters in the tiles at the top of the screen
 *   SELECT        track 1-8          ALGORITHM  the selected track's pattern
 *   PRESETS       scene 1-8          PLAY       start / stop
 *   OCT- / OCT+   chord octave (EDIT: step bank 1-16 / 17-32)
 *   REC           undo the last performance change
 *   SAVE + REC    the FM-1's own synth on/off (an orange X on the info line when off)
 *   keys          chords (shared harmony). EDIT: steps of the bank.
 *                 FX: lower 8 = mute tracks 1-8 at the next bar, next 5 =
 *                 fills while held; upper 8 = scene 1-8 at the next bar
 *                 (hold SAVE to store).
 *   SAVE          GLO: save settings. FX: with an upper key, store a scene.
 */

enum page_id { PG_HOME, PG_ARP, PG_SCL, PG_SEQ, PG_EDIT, PG_ENV, PG_LFO, PG_FX, PG_GLO, PG_COUNT };

/* ---------------- parameters ---------------- */
enum param_id {
    P_NONE,
    /* global */
    P_BPM, P_MUTE, P_SOLO, P_LEVEL_VEL,
    /* synth sound of the selected track (FM-1 engine) */
    P_ENGINE, P_VOICE, P_LEVEL, P_VERB, P_ECHO,
    /* arp */
    P_ALGO, P_RATE, P_OCT, P_GATE, P_SWING, P_VEL, P_TRANS, P_LATCH,
    P_SRC, P_FOLLOW, P_MDELAY, P_STRICT, P_MIRROF, P_LO, P_HI, P_TURN_N, P_TURN_I,
    /* harmony */
    P_KEY, P_SCALE, P_SAUTO, P_VLEAD, P_BASE, P_RMODE, P_KGRID, P_CHAIN,
    /* lanes */
    P_LANE, P_LLEN, P_LDIR, P_LDIV, P_LROT, P_TLEN, P_MODCC, P_LGEN, P_LCLR,
    P_STEP, P_SVAL, P_SBANK,
    /* articulation and humanize */
    P_HPROF, P_HTIME, P_HBIAS, P_HVEL, P_HGATE, P_HCHNC, P_HMODE, P_HPHR,
    /* modulation */
    P_SLOT, P_MSRC, P_MDST, P_MDEP, P_MTRK, P_MPAR, P_MON,
    P_LFO, P_LSHP, P_LPER, P_LUNI,
    /* generative and performance */
    P_EK, P_EN, P_ER, P_DENS, P_RATCH, P_MUTD, P_MUTEV, P_FREEZE, P_BAKE,
    P_M1, P_M2, P_M3, P_M4,
    P_MAPM, P_MAPS, P_MAPP, P_MAPT, P_MAPLO, P_MAPHI, P_MAPC, P_MAPON,
    /* global settings */
    P_START, P_CLOCK, P_SYNTH, P_USB, P_LOADX, P_LOADB,
    P_INPORT, P_INCH, P_INHOLD, P_ONEF, P_OUTCH,
    P_COUNT
};

enum fmt { F_NUM, F_SIGNED, F_PCT, F_NAMES, F_ONOFF, F_NOTE, F_MS10, F_TRACK, F_ACTION, F_CC, F_STEPVAL, F_LEN, F_CHAN };

struct param_meta { char name[6]; int16_t lo, hi; uint8_t step, fmt; const char *const *names; };

static const char *const n_algo[] = {"UP", "DOWN", "UPDN-", "UPDN+", "DNUP-", "DNUP+", "RAND", "PLAYD", "CHORD", "LANE"};
static const char *const n_rate[] = {"1/1", "1/2", "1/4", "1/8", "1/16", "1/32", "1/64",
                                     "1/4T", "1/8T", "1/16T", "1/32T", "1/4.", "1/8.", "1/16."};
static const char *const n_src[] = {"SET", "BASS", "MIRR", "DRUM"};
static const char *const n_engine[] = {"DX7", "303", "808", "PSG", "PLUCK", "SAMPL"};
static const char *const n_drum[AA_DRUM_KIT] = {"KCK", "SNR", "HAT", "OPN", "CLP", "RIM", "TOM", "CYM"};
static const char *const n_follow[] = {"KEYS", "HOLD", "REINT", "REGEN", "CHORD", "PASS"};
static const char *const n_scale[] = {"MAJ", "MIN", "DOR", "PHRYG", "LYD", "MIXO", "LOCR", "HMIN", "MMIN",
                                      "PMAJ", "PMIN", "BLUES", "WHOLE", "CHROM"};
static const char *const n_scale_long[] = {"MAJOR", "MINOR", "DORIAN", "PHRYGIAN", "LYDIAN", "MIXOLYDIAN",
                                           "LOCRIAN", "HARM MINOR", "MEL MINOR", "PENTA MAJOR", "PENTA MINOR",
                                           "BLUES", "WHOLE TONE", "CHROMATIC"};
static const char *const n_rmode[] = {"LOW", "DETCT"};
static const char *const n_kgrid[] = {"OFF", "1/16", "1/8", "1/4", "BAR"};
static const int32_t kgrid_ticks[] = {1, AA_PPQN / 4, AA_PPQN / 2, AA_PPQN, 4 * AA_PPQN};
static const char *const n_lane[] = {"PITCH", "VELO", "GATE", "OCTAV", "PROB", "RATCH", "DELAY", "MOD"};
static const char *const n_lane3[] = {"PIT", "VEL", "GAT", "OCT", "PRB", "RAT", "DLY", "MOD"};
static const char *const n_dir[] = {"FWD", "REV", "PING", "RAND"};
static const char *const n_prof[] = {"STRT", "LOOSE", "JAZZ", "ORGNC", "MECH", "CUSTM"};
static const char *const n_hmode[] = {"FIXED", "EVOLV"};
static const char *const n_msrc[] = {"NONE", "LFO1", "LFO2", "LFO3", "LFO4", "RND1", "RND2", "ENV", "PHRAS",
                                     "MAC1", "MAC2", "MAC3", "MAC4", "CC1", "CC2", "CC3", "CC4", "LANE"};
static const char *const n_mdst[] = {"NONE", "VELO", "GATE", "TRANS", "OCTAV", "SWING", "TIME", "DENS",
                                     "PROB", "RATCH", "MUTN", "CCOUT", "SLOT"};
static const char *const n_shape[] = {"SINE", "TRI", "SAW+", "SAW-", "SQUAR"};
static const char *const n_lper[] = {"1/16", "1/8", "1/4", "1/2", "1BAR", "2BAR", "4BAR", "8BAR"};
static const uint32_t lper_ticks[] = {AA_PPQN / 4, AA_PPQN / 2, AA_PPQN, 2 * AA_PPQN, 4 * AA_PPQN,
                                      8 * AA_PPQN, 16 * AA_PPQN, 32 * AA_PPQN};
static const char *const n_mp[] = {"RATE", "OCT", "GATE", "VELO", "SWING", "DENS", "TRANS", "RATCH",
                                   "EUCLK", "MUTN", "MORPH", "HTIME", "SLOT"};
static const char *const n_curve[] = {"LIN", "EXP", "LOG"};
static const char *const n_start[] = {"EXPLR", "BLANK"};
static const char *const n_clock[] = {"INT", "SEND", "EXT"};
static const char *const n_inport[] = {"ALL", "USB", "BT", "TRS"};
static const char *const n_inhold[] = {"PLAY", "LATCH"};
static const char *const n_onef[] = {"OFF", "TRIAD", "7TH"};

static const struct param_meta pm[P_COUNT] = {
    [P_BPM]    = {"TEMPO", 20, 300, 1, F_NUM, 0},
    [P_MUTE]   = {"MUTE", 0, 1, 1, F_ONOFF, 0},
    [P_SOLO]   = {"SOLO", 0, 1, 1, F_ONOFF, 0},
    [P_LEVEL_VEL] = {"VELO", 1, 127, 1, F_NUM, 0},
    [P_ENGINE] = {"ENGIN", 0, GROOVE_PLUCK, 1, F_NAMES, n_engine},   /* no SAMPLE: no sample bank */
    [P_VOICE]  = {"VOICE", 0, 127, 1, F_NUM, 0},
    [P_LEVEL]  = {"LEVEL", 0, 127, 1, F_NUM, 0},
    [P_VERB]   = {"VERB", 0, 15, 1, F_NUM, 0},
    [P_ECHO]   = {"ECHO", 0, 15, 1, F_NUM, 0},
    [P_ALGO]   = {"ALGO", 0, AA_ARP_ALGO_COUNT - 1, 1, F_NAMES, n_algo},
    [P_RATE]   = {"RATE", 0, AA_RATE_COUNT - 1, 1, F_NAMES, n_rate},
    [P_OCT]    = {"OCT", 1, 4, 1, F_NUM, 0},
    [P_GATE]   = {"GATE", 5, 200, 5, F_PCT, 0},
    [P_SWING]  = {"SWING", -50, 50, 2, F_SIGNED, 0},
    [P_VEL]    = {"VELO", 1, 127, 1, F_NUM, 0},
    [P_TRANS]  = {"TRANS", -24, 24, 1, F_SIGNED, 0},
    [P_LATCH]  = {"LATCH", 0, 1, 1, F_ONOFF, 0},
    [P_SRC]    = {"SRC", 0, AA_SRC_COUNT - 1, 1, F_NAMES, n_src},
    [P_FOLLOW] = {"FOLLW", 0, AA_FOLLOW_COUNT - 1, 1, F_NAMES, n_follow},
    [P_MDELAY] = {"DELAY", 0, 16, 1, F_NUM, 0},
    [P_STRICT] = {"STRCT", 0, 100, 5, F_PCT, 0},
    [P_MIRROF] = {"OF", 0, AA_TRACKS - 1, 1, F_TRACK, 0},   /* replaces STRCT when the source is MIRR */
    [P_LO]     = {"LOW", 0, 127, 1, F_NOTE, 0},
    [P_HI]     = {"HIGH", 0, 127, 1, F_NOTE, 0},
    [P_TURN_N] = {"TURNS", 1, 8, 1, F_NUM, 0},
    [P_TURN_I] = {"MYBAR", 1, 8, 1, F_NUM, 0},
    [P_KEY]    = {"KEY", 0, 11, 1, F_NAMES, note_name},
    [P_SCALE]  = {"SCALE", 0, AA_SCALE_COUNT - 1, 1, F_NAMES, n_scale},
    [P_SAUTO]  = {"AUTO", 0, 1, 1, F_ONOFF, 0},
    [P_VLEAD]  = {"VLEAD", 0, 1, 1, F_ONOFF, 0},
    [P_BASE]   = {"OCTAV", 24, 72, 12, F_NOTE, 0},   /* octave anchor: always a C */
    [P_RMODE]  = {"ROOT", 0, 1, 1, F_NAMES, n_rmode},
    [P_KGRID]  = {"QUANT", 0, 4, 1, F_NAMES, n_kgrid},
    [P_CHAIN]  = {"CHAIN", 0, 1, 1, F_ONOFF, 0},
    [P_LANE]   = {"LANE", 0, AA_LANES - 1, 1, F_NAMES, n_lane},
    [P_LLEN]   = {"LEN", 0, 32, 1, F_LEN, 0},
    [P_LDIR]   = {"DIR", 0, AA_DIR_COUNT - 1, 1, F_NAMES, n_dir},
    [P_LDIV]   = {"DIV", 1, 16, 1, F_NUM, 0},
    [P_LROT]   = {"ROT", 0, 31, 1, F_NUM, 0},
    [P_TLEN]   = {"STEPS", 1, 32, 1, F_NUM, 0},
    [P_MODCC]  = {"MODCC", -1, 127, 1, F_CC, 0},
    [P_LGEN]   = {"GEN", 0, 0, 1, F_ACTION, 0},
    [P_LCLR]   = {"CLEAR", 0, 0, 1, F_ACTION, 0},
    [P_STEP]   = {"STEP", 1, 32, 1, F_NUM, 0},
    [P_SVAL]   = {"VALUE", -128, 127, 1, F_STEPVAL, 0},
    [P_SBANK]  = {"BANK", 0, 1, 1, F_NUM, 0},
    [P_HPROF]  = {"FEEL", 0, AA_PROFILE_COUNT - 1, 1, F_NAMES, n_prof},
    [P_HTIME]  = {"TIME", 0, 500, 5, F_MS10, 0},
    [P_HBIAS]  = {"PUSH", -250, 250, 5, F_MS10, 0},
    [P_HVEL]   = {"VELO", 0, 64, 1, F_NUM, 0},
    [P_HGATE]  = {"GATE", 0, 50, 1, F_PCT, 0},
    [P_HCHNC]  = {"CHNCE", 0, 100, 5, F_PCT, 0},
    [P_HMODE]  = {"MODE", 0, 1, 1, F_NAMES, n_hmode},
    [P_HPHR]   = {"ACCNT", 0, 64, 1, F_NUM, 0},
    [P_SLOT]   = {"SLOT", 1, AA_MOD_SLOTS, 1, F_NUM, 0},
    [P_MSRC]   = {"FROM", 0, AA_MS_COUNT - 1, 1, F_NAMES, n_msrc},
    [P_MDST]   = {"TO", 0, AA_MD_COUNT - 1, 1, F_NAMES, n_mdst},
    [P_MDEP]   = {"DEPTH", -100, 100, 2, F_SIGNED, 0},
    [P_MTRK]   = {"TRACK", -1, AA_TRACKS - 1, 1, F_TRACK, 0},
    [P_MPAR]   = {"PARAM", 0, 127, 1, F_NUM, 0},
    [P_MON]    = {"ON", 0, 1, 1, F_ONOFF, 0},
    [P_LFO]    = {"LFO", 1, AA_LFOS, 1, F_NUM, 0},
    [P_LSHP]   = {"SHAPE", 0, AA_SHAPE_COUNT - 1, 1, F_NAMES, n_shape},
    [P_LPER]   = {"CYCLE", 0, 7, 1, F_NAMES, n_lper},
    [P_LUNI]   = {"UNIPL", 0, 1, 1, F_ONOFF, 0},
    [P_EK]     = {"HITS", 0, 32, 1, F_NUM, 0},
    [P_EN]     = {"OF", 0, 32, 1, F_NUM, 0},
    [P_ER]     = {"ROT", 0, 31, 1, F_NUM, 0},
    [P_DENS]   = {"DENS", 0, 100, 5, F_PCT, 0},
    [P_RATCH]  = {"RATCH", 0, 7, 1, F_NUM, 0},
    [P_MUTD]   = {"MUTAT", 0, 100, 5, F_PCT, 0},
    [P_MUTEV]  = {"EVERY", 1, 16, 1, F_NUM, 0},
    [P_FREEZE] = {"FREEZ", 0, 1, 1, F_ONOFF, 0},
    [P_BAKE]   = {"KEEP", 0, 0, 1, F_ACTION, 0},
    [P_M1]     = {"MAC1", 0, 127, 2, F_NUM, 0},
    [P_M2]     = {"MAC2", 0, 127, 2, F_NUM, 0},
    [P_M3]     = {"MAC3", 0, 127, 2, F_NUM, 0},
    [P_M4]     = {"MAC4", 0, 127, 2, F_NUM, 0},
    [P_MAPM]   = {"MACRO", 1, AA_MACROS, 1, F_NUM, 0},
    [P_MAPS]   = {"SLOT", 1, AA_MACRO_TARGETS, 1, F_NUM, 0},
    [P_MAPP]   = {"PARAM", 0, AA_MP_COUNT - 1, 1, F_NAMES, n_mp},
    [P_MAPT]   = {"TRACK", -1, AA_TRACKS - 1, 1, F_TRACK, 0},
    [P_MAPLO]  = {"MIN", -100, 200, 1, F_SIGNED, 0},
    [P_MAPHI]  = {"MAX", -100, 200, 1, F_SIGNED, 0},
    [P_MAPC]   = {"CURVE", 0, 2, 1, F_NAMES, n_curve},
    [P_MAPON]  = {"ON", 0, 1, 1, F_ONOFF, 0},
    [P_START]  = {"START", 0, 1, 1, F_NAMES, n_start},
    [P_CLOCK]  = {"CLOCK", 0, 2, 1, F_NAMES, n_clock},
    [P_SYNTH]  = {"SYNTH", 0, 1, 1, F_ONOFF, 0},
    [P_USB]    = {"USB", 0, 1, 1, F_ONOFF, 0},
    [P_LOADX]  = {"EXPLR", 0, 0, 1, F_ACTION, 0},
    [P_LOADB]  = {"BLANK", 0, 0, 1, F_ACTION, 0},
    [P_INPORT] = {"INPUT", 0, 3, 1, F_NAMES, n_inport},
    [P_INCH]   = {"CHAN", 1, 17, 1, F_CHAN, 0},
    [P_INHOLD] = {"KEYS", 0, 1, 1, F_NAMES, n_inhold},
    [P_ONEF]   = {"1-KEY", 0, 2, 1, F_NAMES, n_onef},
    [P_OUTCH]  = {"CHAN", 1, 16, 1, F_NUM, 0},
};

/* ---------------- pages ---------------- */
struct subpage { char name[9]; uint8_t k[4]; };
struct page { char name[5]; uint8_t subs; struct subpage sub[5]; };

static const struct page pages[PG_COUNT] = {
    [PG_HOME] = {"HOME", 2, {{"MIX", {P_BPM, P_ECHO, P_MUTE, P_SOLO}},
                             {"SOUND", {P_ENGINE, P_VOICE, P_LEVEL, P_VERB}}}},
    [PG_ARP]  = {"ARP", 4, {{"PATTERN", {P_ALGO, P_RATE, P_OCT, P_GATE}},
                            {"FEEL", {P_SWING, P_VEL, P_TRANS, P_LATCH}},
                            {"SOURCE", {P_SRC, P_FOLLOW, P_MDELAY, P_STRICT}},
                            {"RANGE", {P_LO, P_HI, P_TURN_N, P_TURN_I}}}},
    [PG_SCL]  = {"SCL", 2, {{"KEY", {P_KEY, P_SCALE, P_SAUTO, P_VLEAD}},
                            {"CHORDS", {P_BASE, P_RMODE, P_KGRID, P_CHAIN}}}},
    [PG_SEQ]  = {"SEQ", 2, {{"LANE", {P_LANE, P_LLEN, P_LDIR, P_LDIV}},
                            {"TOOLS", {P_TLEN, P_LROT, P_LGEN, P_LCLR}}}},
    [PG_EDIT] = {"EDIT", 1, {{"STEPS", {P_LANE, P_STEP, P_SVAL, P_MODCC}}}},
    [PG_ENV]  = {"ENV", 2, {{"FEEL", {P_HPROF, P_HTIME, P_HVEL, P_HGATE}},
                            {"DETAIL", {P_HBIAS, P_HCHNC, P_HMODE, P_HPHR}}}},
    [PG_LFO]  = {"LFO", 3, {{"ROUTE", {P_SLOT, P_MSRC, P_MDST, P_MDEP}},
                            {"TARGET", {P_SLOT, P_MTRK, P_MPAR, P_MON}},
                            {"LFOS", {P_LFO, P_LSHP, P_LPER, P_LUNI}}}},
    [PG_FX]   = {"FX", 5, {{"RHYTHM", {P_EK, P_EN, P_ER, P_DENS}},
                           {"EVOLVE", {P_MUTD, P_MUTEV, P_FREEZE, P_BAKE}},
                           {"MACROS", {P_M1, P_M2, P_M3, P_M4}},
                           {"MAP", {P_MAPM, P_MAPS, P_MAPP, P_MAPT}},
                           {"MAP RNG", {P_MAPM, P_MAPLO, P_MAPHI, P_MAPC}}}},
    [PG_GLO]  = {"GLO", 4, {{"SETUP", {P_START, P_CLOCK, P_SYNTH, P_USB}},
                            {"MIDI IN", {P_INPORT, P_INCH, P_INHOLD, P_ONEF}},
                            {"MIDI OUT", {P_OUTCH, P_NONE, P_NONE, P_NONE}},
                            {"LOAD", {P_LOADX, P_LOADB, P_NONE, P_NONE}}}},
};

static uint8_t page = PG_HOME, sub_idx[PG_COUNT];
static uint8_t ui_lane, ui_step, ui_bank, ui_slot, ui_lfo, ui_mapm, ui_maps, ui_scene;
static uint8_t settings_dirty, ui_dirty;          /* ui_dirty: compose at once */
static uint32_t last_checkpoint_ms;
static uint32_t act_notes[AA_TRACKS], act_ms[AA_TRACKS];   /* activity dots */

static struct aa_arp *sel_arp(void) { return &eng.track[track_sel].arp; }
static struct aa_lanes *sel_lanes(void) { return &eng.track[track_sel].lanes; }
static struct aa_humanize *sel_human(void) { return &eng.track[track_sel].human; }
static struct aa_mod_slot *sel_slot(void) { return &eng.mods.slot[ui_slot]; }
static struct aa_macro_target *sel_map(void) { return &eng.macro_map[ui_mapm][ui_maps]; }

static int clampv(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static int lane_lo(unsigned lane)
{
    static const int8_t lo[AA_LANES] = {-24, -128, -100, -4, 0, 0, -48, 0};
    return lo[lane];
}
static int lane_hi(unsigned lane)
{
    static const int8_t hi[AA_LANES] = {24, 127, 127, 4, 100, 7, 48, 127};
    return hi[lane];
}
/* GLO MIDI OUT: the channel track t sends on over USB, 1..16. */
static unsigned out_chan(unsigned t)
{
    return settings.out_ch[t] ? settings.out_ch[t] : eng.track[t].arp.p.channel + 1u;
}
static unsigned port_all_have(unsigned bit)
{
    for (unsigned t = 0; t < AA_TRACKS; ++t) if (!(eng.track[t].arp.p.ports & bit)) return 0;
    return 1;
}
static void port_all_set(unsigned bit, int on)
{
    for (unsigned t = 0; t < AA_TRACKS; ++t) {
        struct aa_arp_params p = eng.track[t].arp.p;
        p.ports = (uint8_t)(on ? (p.ports | bit) : (p.ports & ~bit));
        aa_arp_set_params(&eng.track[t].arp, &p);
    }
}

static int pv_get(unsigned id)
{
    const struct aa_arp_params *a = &sel_arp()->p;
    const struct aa_lanes *l = sel_lanes();
    const struct aa_humanize *h = sel_human();
    switch (id) {
    case P_BPM: return (int)(eng.tb.mbpm / 1000);
    case P_MUTE: return sel_arp()->mute;
    case P_SOLO: return eng.track[track_sel].solo;
    case P_ENGINE: case P_VOICE: case P_LEVEL: {
        struct groove_view v; groove_get_view(track_sel, 0, &v);
        return id == P_ENGINE ? v.type : id == P_VOICE ? v.program : v.volume;
    }
    case P_VERB: case P_ECHO: { uint8_t s[2]; groove_sends_get(track_sel, s); return s[id == P_ECHO]; }
    case P_ALGO: return a->algo;        case P_RATE: return a->rate;       case P_OCT: return a->octaves;
    case P_GATE: return a->gate_pct;    case P_SWING: return a->swing;     case P_VEL: return a->velocity;
    case P_TRANS: return a->transpose;  case P_LATCH: return a->latch;     case P_SRC: return a->source;
    case P_FOLLOW: return a->follow;    case P_MDELAY: return a->mirror_delay;
    case P_STRICT: return a->strictness;
    case P_MIRROF: { for (unsigned t = 0; t < AA_TRACKS; ++t) if (sel_arp()->mirror == &eng.track[t].arp) return (int)t; return 0; }
    case P_LO: return a->note_lo;       case P_HI: return a->note_hi;
    case P_TURN_N: return a->turn_size ? a->turn_size : 1;
    case P_TURN_I: return a->turn_index + 1;
    case P_KEY: return eng.harmony.key; case P_SCALE: return eng.harmony.scale_type;
    case P_SAUTO: return eng.harmony.scale_auto; case P_VLEAD: return eng.harmony.voice_leading;
    case P_BASE: return eng.harmony.base_note;   case P_RMODE: return eng.harmony.root_mode;
    case P_KGRID: { for (int i = 4; i >= 0; --i) if (eng.key_grid >= kgrid_ticks[i]) return i; return 0; }
    case P_CHAIN: return eng.harmony.chain_active &&
                         eng.harmony.chain_end > (eng.running ? aa_timebase_mt(&eng.tb, eng.horizon) : 0);
    case P_LANE: return ui_lane;
    case P_LLEN: return l->lane[ui_lane].length;
    case P_LDIR: return l->lane[ui_lane].direction;
    case P_LDIV: return l->lane[ui_lane].divisor ? l->lane[ui_lane].divisor : 1;
    case P_LROT: return l->lane[ui_lane].rotation;
    case P_TLEN: return l->track_length ? l->track_length : 16;
    case P_MODCC: return l->mod_cc == AA_CC_OFF ? -1 : l->mod_cc;
    case P_STEP: return ui_step + 1;
    case P_SVAL: return l->lane[ui_lane].value[ui_step];
    case P_HPROF: return h->profile;    case P_HTIME: return h->time_ms10; case P_HBIAS: return h->bias_ms10;
    case P_HVEL: return h->velocity;    case P_HGATE: return h->gate_pct;  case P_HCHNC: return h->chance;
    case P_HMODE: return h->mode;       case P_HPHR: return h->phrase_steps;
    case P_SLOT: return ui_slot + 1;
    case P_MSRC: return sel_slot()->source; case P_MDST: return sel_slot()->dest;
    case P_MDEP: return sel_slot()->depth;
    case P_MTRK: return sel_slot()->track == AA_ALL_TRACKS ? -1 : sel_slot()->track;
    case P_MPAR: return sel_slot()->param; case P_MON: return sel_slot()->enabled;
    case P_LFO: return ui_lfo + 1;
    case P_LSHP: return eng.mods.lfo[ui_lfo].shape;
    case P_LPER: { for (int i = 7; i >= 0; --i) if (eng.mods.lfo[ui_lfo].period >= lper_ticks[i]) return i; return 0; }
    case P_LUNI: return eng.mods.lfo[ui_lfo].unipolar;
    case P_EK: return a->euclid_k;      case P_EN: return a->euclid_n;     case P_ER: return a->euclid_rot;
    case P_DENS: return a->density ? a->density : 100;
    case P_RATCH: return a->ratchet;
    case P_MUTD: return l->mut.depth;   case P_MUTEV: return l->mut.every ? l->mut.every : 1;
    case P_FREEZE: return eng.frozen;
    case P_M1: case P_M2: case P_M3: case P_M4: return eng.mods.macro[id - P_M1];
    case P_MAPM: return ui_mapm + 1;    case P_MAPS: return ui_maps + 1;
    case P_MAPP: return sel_map()->param;
    case P_MAPT: return sel_map()->track == AA_ALL_TRACKS ? -1 : sel_map()->track;
    case P_MAPLO: return sel_map()->min; case P_MAPHI: return sel_map()->max;
    case P_MAPC: return sel_map()->curve; case P_MAPON: return sel_map()->enabled;
    case P_START: return settings.start_blank;
    case P_CLOCK: return settings.clock_ext ? 2 : (eng.clock_ports & (1u << PORT_USB)) ? 1 : 0;
    case P_INPORT: return settings.in_port;
    case P_INCH: return settings.in_ch + 1;
    case P_INHOLD: return settings.in_latch;
    case P_ONEF: return settings.one_finger;
    case P_OUTCH: return (int)out_chan(track_sel);
    case P_SYNTH: return (int)port_all_have(1u << PORT_INTERNAL);
    case P_USB: return (int)port_all_have(1u << PORT_USB);
    default: return 0;
    }
}

static void pv_set(unsigned id, int v)
{
    struct aa_arp *arp = sel_arp();
    struct aa_arp_params p = arp->p;
    struct aa_lanes *l = sel_lanes();
    struct aa_humanize *h = sel_human();
    int arp_changed = 1;
    switch (id) {
    case P_ALGO: p.algo = (uint8_t)v; break;          case P_RATE: p.rate = (uint8_t)v; break;
    case P_OCT: p.octaves = (uint8_t)v; break;        case P_GATE: p.gate_pct = (uint8_t)v; break;
    case P_SWING: p.swing = (int8_t)v; break;         case P_VEL: p.velocity = (uint8_t)v; break;
    case P_TRANS: p.transpose = (int8_t)v; break;     case P_LATCH: p.latch = (uint8_t)v; break;
    case P_SRC:
        p.source = (uint8_t)v;
        if (v == AA_SRC_MIRROR && !arp->mirror) arp->mirror = &eng.track[track_sel ? track_sel - 1 : 1].arp;
        break;
    case P_FOLLOW: p.follow = (uint8_t)v; break;      case P_MDELAY: p.mirror_delay = (int8_t)v; break;
    case P_STRICT: p.strictness = (uint8_t)v; break;
    case P_MIRROF: arp_changed = 0; if ((unsigned)v != track_sel) arp->mirror = &eng.track[v].arp; break;
    case P_LO: p.note_lo = (uint8_t)v; break;         case P_HI: p.note_hi = (uint8_t)v; break;
    case P_TURN_N: p.turn_size = (uint8_t)(v <= 1 ? 0 : v); if (p.turn_index >= v) p.turn_index = 0; break;
    case P_TURN_I: { int n = p.turn_size ? p.turn_size : 1; p.turn_index = (uint8_t)clampv(v - 1, 0, n - 1); break; }
    case P_EK: p.euclid_k = (uint8_t)v; if (v && !p.euclid_n) p.euclid_n = 16; break;   /* hits need steps: 16 */        case P_EN: p.euclid_n = (uint8_t)v; break;
    case P_ER: p.euclid_rot = (uint8_t)v; break;      case P_DENS: p.density = (uint8_t)(v >= 100 ? 0 : v); break;
    case P_RATCH: p.ratchet = (uint8_t)v; break;
    default: arp_changed = 0; break;
    }
    if (arp_changed) { aa_arp_set_params(arp, &p); return; }
    switch (id) {
    case P_BPM: aa_engine_set_tempo(&eng, (uint32_t)v * 1000u); break;
    case P_ENGINE: if (groove_source_set(track_sel, (unsigned)v)) say("ENGINE BUSY"); break;
    case P_MUTE: aa_engine_set_mute(&eng, track_sel, (uint8_t)v); break;
    case P_SOLO: aa_engine_set_solo(&eng, track_sel, (uint8_t)v); break;
    case P_KEY: eng.harmony.key = (uint8_t)v;
        eng.harmony.scale_mask = aa_rotate_mask(aa_scale_intervals(eng.harmony.scale_type), eng.harmony.key); break;
    case P_SCALE: eng.harmony.scale_type = (uint8_t)v;
        eng.harmony.scale_mask = aa_rotate_mask(aa_scale_intervals(eng.harmony.scale_type), eng.harmony.key); break;
    case P_SAUTO: eng.harmony.scale_auto = (uint8_t)v; break;
    case P_VLEAD: eng.harmony.voice_leading = (uint8_t)v; break;
    case P_BASE: eng.harmony.base_note = (uint8_t)v; break;
    case P_RMODE: eng.harmony.root_mode = (uint8_t)v; break;
    case P_KGRID: eng.key_grid = kgrid_ticks[v]; break;
    case P_CHAIN:
        if (!v) { aa_harmony_chain_stop(&eng.harmony); say("PROGRESSION OFF"); }
        else {                                          /* restart it at the next bar */
            int64_t mt = eng.running ? aa_timebase_mt(&eng.tb, eng.horizon) : 0;
            chain_start((mt + 4 * AA_PPQN - 1) / (4 * AA_PPQN) * (4 * AA_PPQN));
            say(eng.running ? "CHAIN AT NEXT BAR" : "PROGRESSION ON");
        }
        break;
    case P_LANE: ui_lane = (uint8_t)v; break;
    case P_LLEN: l->lane[ui_lane].length = (uint8_t)v; break;
    case P_LDIR: l->lane[ui_lane].direction = (uint8_t)v; break;
    case P_LDIV: l->lane[ui_lane].divisor = (uint8_t)v; break;
    case P_LROT: l->lane[ui_lane].rotation = (uint8_t)v; break;
    case P_TLEN: l->track_length = (uint8_t)v; break;
    case P_MODCC: l->mod_cc = (uint8_t)(v < 0 ? AA_CC_OFF : v); break;
    case P_LGEN: {
        unsigned len = l->lane[ui_lane].length ? l->lane[ui_lane].length : (l->track_length ? l->track_length : 16);
        aa_lane_generate(&l->lane[ui_lane], ui_lane, len, aa_hash32(fm1_device_ticks()) ^ (uint32_t)ui_lane, 1);
        l->enabled |= (uint8_t)(1u << ui_lane);
        say("NEW LANE PATTERN");
        break;
    }
    case P_LCLR: aa_lane_clear(&l->lane[ui_lane]); l->enabled &= (uint8_t)~(1u << ui_lane); say("LANE CLEARED"); break;
    case P_STEP: ui_step = (uint8_t)(v - 1); ui_bank = (uint8_t)(ui_step / 16); break;
    case P_SVAL:
        l->lane[ui_lane].value[ui_step] = (int8_t)clampv(v, lane_lo(ui_lane), lane_hi(ui_lane));
        l->enabled |= (uint8_t)(1u << ui_lane);
        if (l->lane[ui_lane].length && ui_step >= l->lane[ui_lane].length) l->lane[ui_lane].length = (uint8_t)(ui_step + 1);
        break;
    case P_HPROF: aa_engine_humanize_profile(&eng, track_sel, (unsigned)v); break;
    case P_HTIME: h->time_ms10 = (uint16_t)v; h->profile = AA_PROFILE_CUSTOM; break;
    case P_HBIAS: h->bias_ms10 = (int16_t)v; h->profile = AA_PROFILE_CUSTOM; break;
    case P_HVEL: h->velocity = (uint8_t)v; h->profile = AA_PROFILE_CUSTOM; break;
    case P_HGATE: h->gate_pct = (uint8_t)v; h->profile = AA_PROFILE_CUSTOM; break;
    case P_HCHNC: h->chance = (uint8_t)v; h->profile = AA_PROFILE_CUSTOM; break;
    case P_HMODE: h->mode = (uint8_t)v; h->profile = AA_PROFILE_CUSTOM; break;
    case P_HPHR: h->phrase_steps = (uint8_t)v; h->profile = AA_PROFILE_CUSTOM; break;
    case P_SLOT: ui_slot = (uint8_t)(v - 1); break;
    case P_MSRC: sel_slot()->source = (uint8_t)v; if (v) sel_slot()->enabled = 1; break;
    case P_MDST: sel_slot()->dest = (uint8_t)v; if (v) sel_slot()->enabled = 1; break;
    case P_MDEP: sel_slot()->depth = (int8_t)v; break;
    case P_MTRK: sel_slot()->track = (uint8_t)(v < 0 ? AA_ALL_TRACKS : v); break;
    case P_MPAR: sel_slot()->param = (uint8_t)v; break;
    case P_MON: sel_slot()->enabled = (uint8_t)v; break;
    case P_LFO: ui_lfo = (uint8_t)(v - 1); break;
    case P_LSHP: eng.mods.lfo[ui_lfo].shape = (uint8_t)v; break;
    case P_LPER: eng.mods.lfo[ui_lfo].period = lper_ticks[v]; break;
    case P_LUNI: eng.mods.lfo[ui_lfo].unipolar = (uint8_t)v; break;
    case P_MUTD: l->mut.depth = (uint8_t)v; if (!l->mut.mask) l->mut.mask = l->enabled ? l->enabled : 0xff;
        eng.track[track_sel].mutation_depth = (uint8_t)v; break;
    case P_MUTEV: l->mut.every = (uint8_t)v; break;
    case P_FREEZE: aa_engine_freeze(&eng, (uint8_t)v); break;
    case P_BAKE: aa_engine_bake(&eng, track_sel); say("KEPT THIS VARIATION"); break;
    case P_M1: case P_M2: case P_M3: case P_M4: aa_engine_macro(&eng, id - P_M1, (uint8_t)v); break;
    case P_MAPM: ui_mapm = (uint8_t)(v - 1); break;
    case P_MAPS: ui_maps = (uint8_t)(v - 1); break;
    case P_MAPP: sel_map()->param = (uint8_t)v; sel_map()->enabled = 1; break;
    case P_MAPT: sel_map()->track = (uint8_t)(v < 0 ? AA_ALL_TRACKS : v); break;
    case P_MAPLO: sel_map()->min = (int16_t)v; break;
    case P_MAPHI: sel_map()->max = (int16_t)v; break;
    case P_MAPC: sel_map()->curve = (uint8_t)v; break;
    case P_MAPON: sel_map()->enabled = (uint8_t)v; break;
    case P_START: settings.start_blank = (uint8_t)v; settings_dirty = 1; break;
    case P_LOADX: case P_LOADB:
        preset_load_now(id == P_LOADB); ui_scene = 0;
        say(id == P_LOADB ? "BLANK PROJECT" : "EXPLORING LOADED"); break;
    case P_CLOCK:
        if (v == 2 && settings.clock_ext) break;
        if (v == 2 || settings.clock_ext) {                   /* to or from EXT: a device setting */
            if (eng.running) aa_engine_stop(&eng, send, 0);
            settings.clock_ext = v == 2; settings_dirty = 1;
            if (v == 2) { say("FOLLOWING MIDI CLOCK"); break; }
        }
        eng.clock_ports = (uint8_t)(v ? (eng.clock_ports | (1u << PORT_USB)) : (eng.clock_ports & ~(1u << PORT_USB)));
        eng.transport_ports = eng.clock_ports; break;
    case P_INPORT: settings.in_port = (uint8_t)v; settings_dirty = 1; break;
    case P_INCH: settings.in_ch = (uint8_t)(v - 1); settings_dirty = 1; break;
    case P_INHOLD: settings.in_latch = (uint8_t)v; settings_dirty = 1; break;
    case P_ONEF: settings.one_finger = (uint8_t)v; settings_dirty = 1; break;
    case P_OUTCH:                         /* end the track's USB notes on the old channel first */
        aa_ledger_release(&eng.ledger, 1u << PORT_USB, (uint16_t)(1u << sel_arp()->p.channel), send, 0);
        settings.out_ch[track_sel] = (uint8_t)v; settings_dirty = 1; break;
    case P_SYNTH: port_all_set(1u << PORT_INTERNAL, v); break;
    case P_USB: port_all_set(1u << PORT_USB, v); break;
    default: break;
    }
}

/* The parameter a knob edits: some knobs depend on the track's settings. */
static unsigned knob_param(unsigned id)
{
    if (id == P_STRICT && sel_arp()->p.source == AA_SRC_MIRROR) return P_MIRROF;
    return id;
}

static void param_turn(unsigned id, int detents)
{
    id = knob_param(id);
    if (id == P_NONE || !detents) return;
    const struct param_meta *m = &pm[id];
    if (m->fmt == F_ACTION) { if (detents > 0) pv_set(id, 0); return; }
    int lo = m->lo, hi = m->hi;
    switch (id) {                                          /* the synth's own relative controls */
    case P_VOICE: groove_control_edit(track_sel, detents, 0, 0); return;
    case P_LEVEL: groove_control_edit(track_sel, 0, detents, 0); return;
    case P_VERB: groove_sends_edit(track_sel, 0, detents); return;
    case P_ECHO: groove_sends_edit(track_sel, 1, detents); return;
    default: break;
    }
    if (id == P_SVAL) { lo = lane_lo(ui_lane); hi = lane_hi(ui_lane); }
    if (id == P_MDELAY && sel_arp()->p.source != AA_SRC_MIRROR) return;
    uint32_t now = fm1_millis();
    if (page == PG_FX || page == PG_ARP) {                   /* one undo entry per gesture */
        if (now - last_checkpoint_ms > 2000u) aa_engine_checkpoint(&eng);
        last_checkpoint_ms = now;
    }
    int v = clampv(pv_get(id) + detents * (int)m->step, lo, hi);
    if (m->step > 1 && v != lo && v != hi) v = v / (int)m->step * (int)m->step;
    pv_set(id, v);
}

/* Value text, at most 5 characters. */
UI_FN static void fmt_value(unsigned id, char out[8])
{
    const struct param_meta *m = &pm[id];
    int v = pv_get(id);
    char *p = out;
    out[0] = 0;
    switch (m->fmt) {
    case F_NAMES: put_s(out, m->names[clampv(v, m->lo, m->hi) - m->lo]); break;
    case F_ONOFF: put_s(out, v ? "ON" : "OFF"); break;
    case F_PCT: p = put_u(out, (unsigned)v, 1); put_s(p, "%"); break;
    case F_SIGNED: if (v > 0) *p++ = '+'; else if (v < 0) { *p++ = '-'; v = -v; } put_u(p, (unsigned)v, 1); break;
    case F_NOTE:
        if ((id == P_LO || id == P_HI) && sel_arp()->p.note_hi <= sel_arp()->p.note_lo) { put_s(out, "OFF"); break; }
        p = put_s(out, note_name[v % 12]);
        if (v < 12) put_s(p, "-1"); else put_u(p, (unsigned)(v / 12 - 1), 1);
        break;
    case F_MS10: if (v < 0) { *p++ = '-'; v = -v; } p = put_u(p, (unsigned)v / 10, 1); p = put_s(p, ".");
                 put_u(p, (unsigned)v % 10, 1); break;
    case F_TRACK: if (v < 0) put_s(out, "ALL"); else { p = put_s(out, "T"); put_u(p, (unsigned)v + 1, 1); } break;
    case F_ACTION: put_s(out, "TURN"); break;
    case F_CC: if (v < 0) put_s(out, "OFF"); else put_u(out, (unsigned)v, 1); break;
    case F_LEN: if (!v) put_s(out, "SYNC"); else put_u(out, (unsigned)v, 1); break;
    case F_CHAN: if (v > 16) put_s(out, "OMNI"); else put_u(out, (unsigned)v, 1); break;
    case F_STEPVAL: {
        if (ui_lane == AA_LANE_VELOCITY && v == AA_VEL_ACCENT) { put_s(out, "ACC"); break; }
        if (ui_lane == AA_LANE_VELOCITY && v == AA_VEL_MUTE) { put_s(out, "MUTE"); break; }
        if (ui_lane == AA_LANE_GATE && v == AA_GATE_TIE) { put_s(out, "TIE"); break; }
        if (ui_lane == AA_LANE_GATE && v == AA_GATE_SLIDE) { put_s(out, "SLIDE"); break; }
        if (v > 0 && lane_lo(ui_lane) < 0) *p++ = '+'; else if (v < 0) { *p++ = '-'; v = -v; }
        put_u(p, (unsigned)v, 1); break;
    }
    default: put_u(out, (unsigned)(v < 0 ? 0 : v), 1); break;
    }
    out[5] = 0;
}

/* Short text of one lane step for the step strip (at most 3 characters). */
static void fmt_step(unsigned lane, int v, char out[4])
{
    char *p = out;
    if (lane == AA_LANE_PITCH && sel_arp()->p.source == AA_SRC_DRUM && v >= 0 && v < AA_DRUM_KIT) {
        put_s(out, n_drum[v]); return;
    }
    if (lane == AA_LANE_VELOCITY && v == AA_VEL_ACCENT) { put_s(out, "ACC"); return; }
    if (lane == AA_LANE_VELOCITY && v == AA_VEL_MUTE) { put_s(out, "---"); return; }
    if (lane == AA_LANE_GATE && v == AA_GATE_TIE) { put_s(out, "TIE"); return; }
    if (lane == AA_LANE_GATE && v == AA_GATE_SLIDE) { put_s(out, "SLD"); return; }
    if (!v) { put_s(out, "."); return; }
    if (v > 0 && lane_lo(lane) < 0) *p++ = '+'; else if (v < 0) { *p++ = '-'; v = -v; }
    put_u(p, (unsigned)(v > 99 ? 99 : v), 1);
}

/* ---------------- page bodies (rows BR(3)-BR(10)) ---------------- */
/* A track line: the number in the track's colour on black, the rest on the
 * pale blue track field (dark grey-blue when muted); the selected track's
 * number is reversed in amber. */
UI_FN static void track_colours(unsigned row, unsigned t)
{
    const unsigned muted = eng.track[t].arp.mute;
    set_cols(row, 0, 2, muted ? C_DIM : (uint8_t)(C_TRK + t), C_BACK);
    set_cols(row, 2, COLS, muted ? C_MUTINK : C_INK, muted ? C_MUTBG : C_BLUE);
    if (t == track_sel) set_hl(row, 0, 2);
}
static void voice_name(unsigned t, char out[12]);
static uint8_t voice_next;
/* The sound's name in 5 letters: "SYN PAD 3" -> PAD, "WOODWIND 1" -> WOODW, "808 KIT" -> 808. */
UI_FN static void voice_short(unsigned t, char out[6])
{
    char name[12]; voice_name(t, name);
    const char *s = name, *sp = strchr(name, ' ');
    if (sp && sp - name <= 3 && name[0] >= 'A' && name[0] <= 'Z' && sp[1] >= 'A' && sp[1] <= 'Z') s = sp + 1;
    unsigned n = 0;
    while (n < 5 && s[n] && s[n] != ' ') { out[n] = s[n]; ++n; }
    out[n] = 0;
}
UI_FN static void body_tracks(void)
{
    char b[24], *p, vs[6];
    uint32_t ms = fm1_millis();
    voice_next = (uint8_t)((voice_next + 1u) % AA_TRACKS);
    for (unsigned t = 0; t < AA_TRACKS; ++t) {
        const struct aa_arp *a = &eng.track[t].arp;
        if (a->notes_generated != act_notes[t]) { act_notes[t] = a->notes_generated; act_ms[t] = ms; }
        p = put_u(b, t + 1, 1);
        *p++ = (char)(t == track_sel ? '>' : ' ');
        p = put_s(p, a->p.source == AA_SRC_BASS ? "BASS" : a->p.source == AA_SRC_MIRROR ? "MIRR" : n_algo[a->p.algo]);
        while (p < b + 8) *p++ = ' ';
        p = put_s(p, n_rate[a->p.rate]);
        while (p < b + 14) *p++ = ' ';
        voice_short(t, vs);
        p = put_s(p, eng.track[t].solo ? "SOLO" : a->mute ? "MUTE" : vs);
        while (p < b + 19) *p++ = ' ';
        const unsigned act = eng.running && !a->mute && ms - act_ms[t] < 150u;
        *p++ = (char)(act ? '*' : ' ');
        *p = 0;
        set_line(BR(3) + t, C_INK, b);
        track_colours(BR(3) + t, t);
        if (act) set_cols(BR(3) + t, 19, 20, C_DKGRN, C_BLUE);
    }
}

/* Track list with each track's synth sound (HOME SOUND). */
/* Voice names are cached: reading a DX7 patch holds the synth's audio gate,
 * so only one track is refreshed per screen update (the list catches up in
 * eight updates, 0.4 s) instead of eight patch copies every 50 ms. */
static char voice_cache[AA_TRACKS][12];
static void voice_name_read(unsigned t, char out[12])
{
    struct groove_view v; groove_get_view(t, 0, &v);
    if (v.type == GROOVE_DX7) {
        static uint8_t patch[156]; struct groove_fm_controls c;
        if (!groove_fm_copy(t, patch, &c)) {
            for (unsigned i = 0; i < 10; ++i) {
                char ch = (char)patch[145 + i];
                out[i] = (ch >= 'a' && ch <= 'z') ? (char)(ch - 32) : (ch >= 32 && ch < 127) ? ch : ' ';
            }
            out[10] = 0;
            return;
        }
    }
    char *p = put_s(out, v.type == GROOVE_808 ? "808 KIT" : n_engine[v.type < GROOVE_SOURCES ? v.type : 0]);
    if (v.type != GROOVE_808) { *p++ = ' '; put_u(p, v.program, 1); }
}
static void voice_name(unsigned t, char out[12])
{
    if (t == voice_next || !voice_cache[t][0]) voice_name_read(t, voice_cache[t]);
    memcpy(out, voice_cache[t], 12);
}
UI_FN static void body_sounds(void)
{
    char b[24], *p, name[12];
    voice_next = (uint8_t)((voice_next + 1u) % AA_TRACKS);
    for (unsigned t = 0; t < AA_TRACKS; ++t) {
        struct groove_view v; groove_get_view(t, 0, &v);
        p = put_u(b, t + 1, 1);
        *p++ = (char)(t == track_sel ? '>' : ' ');
        voice_name(t, name);
        p = put_s(p, name);
        while (p < b + 13) *p++ = ' ';
        *p = 0;
        if (p > b + 13) p = b + 13;
        p = put_s(p, " L"); put_u(p, v.volume, 3);
        b[20] = 0;
        set_line(BR(3) + t, C_INK, b);
        track_colours(BR(3) + t, t);
    }
}

UI_FN static void body_lane(int edit)
{
    char b[24], *p, v[4];
    const struct aa_lanes *l = sel_lanes();
    const struct aa_lane *ln = &l->lane[ui_lane];
    unsigned len = ln->length ? ln->length : (l->track_length ? l->track_length : 16);
    p = put_s(b, "T"); p = put_u(p, track_sel + 1, 1); p = put_s(p, " ");
    p = put_s(p, n_lane[ui_lane]); p = put_s(p, (l->enabled >> ui_lane) & 1 ? " ON " : " OFF ");
    p = put_s(p, "LEN "); put_u(p, len, 1);
    set_line(BR(3), C_TEXT, b);
    for (unsigned r = 0; r < 4; ++r) {                        /* 4 rows of 4 steps: "NN:VVV" cells */
        p = b;
        for (unsigned c = 0; c < 4; ++c) {
            unsigned s = ui_bank * 16u + r * 4u + c;
            fmt_step(ui_lane, ln->value[s], v);
            char cell[6] = "     ";
            unsigned n = s + 1;
            cell[0] = (char)(n >= 10 ? '0' + n / 10 : ' '); cell[1] = (char)('0' + n % 10);
            for (unsigned i = 0; i < 3 && v[i]; ++i) cell[2 + i] = v[i];
            memcpy(p, cell, 5); p += 5;
        }
        *p = 0;
        set_line(BR(4) + r, C_TEXT, b);
        for (unsigned c = 0; c < 4; ++c)
            if (edit && ui_bank * 16u + r * 4u + c == ui_step) set_hl(BR(4) + r, c * 5, c * 5 + 5);
    }
    p = put_s(b, "BANK "); p = put_u(p, ui_bank * 16u + 1, 1); p = put_s(p, "-"); put_u(p, ui_bank * 16u + 16, 1);
    set_line(BR(8), C_DIM, b);
    p = b;
    for (unsigned i = 0; i < 4; ++i) { p = put_s(p, n_lane3[i]); *p++ = (char)((l->enabled >> i) & 1 ? '*' : ' '); *p++ = ' '; }
    *p = 0; set_line(BR(9), C_DIM, b);
    p = b;
    for (unsigned i = 4; i < 8; ++i) { p = put_s(p, n_lane3[i]); *p++ = (char)((l->enabled >> i) & 1 ? '*' : ' '); *p++ = ' '; }
    *p = 0; set_line(BR(10), C_DIM, b);
}

UI_FN static void body_harmony(void)
{
    char b[24], *p;
    const struct aa_harmony *h = &eng.harmony;
    int64_t at = eng.running ? aa_timebase_mt(&eng.tb, eng.horizon) : 0;
    const struct aa_chord *c = aa_harmony_chord_at(h, at);
    const struct aa_voicing *vo = aa_harmony_voicing_at(h, at);
    p = put_s(b, "KEY "); p = put_s(p, note_name[h->key]); p = put_s(p, " "); put_s(p, n_scale_long[h->scale_type]);
    set_line(BR(3), C_TEXT, b);
    uint16_t mask = aa_harmony_scale_at(h, at);           /* the scale's notes (row 3 names it) */
    p = b; *p = 0;
    unsigned count = 0;
    for (unsigned i = 0; i < 12; ++i) count += (mask >> i) & 1u;
    if (count > 7) put_s(b, count == 12 ? "ALL 12 NOTES" : "MANY NOTES");
    else for (unsigned i = 0; i < 12; ++i) {                /* at most 7 x "C# " = 20 columns */
        unsigned pc = (h->key + i) % 12;
        if (!(mask & (1u << pc))) continue;
        if (p > b) *p++ = ' ';
        p = put_s(p, note_name[pc]);
    }
    set_line(BR(4), C_DIM, b);
    set_line(BR(5), C_TEXT, "");
    p = put_s(b, "CHORD ");
    if (c && c->valid) { p = put_s(p, note_name[c->root % 12]); p = put_s(p, " "); put_s(p, aa_chord_name(c->type)); }
    else put_s(p, "PLAY KEYS");
    set_line(BR(6), C_OK, b);
    p = b; *p = 0;                                         /* the voiced notes, as many as fit */
    if (vo) for (unsigned i = 0; i < vo->count; ++i) {
        char nb[6], *q = put_s(nb, note_name[vo->note[i] % 12]);
        put_u(q, (unsigned)(vo->note[i] / 12 - 1), 1);
        size_t need = strlen(nb) + (p > b ? 1u : 0u);
        if ((size_t)(p - b) + need > 20) break;
        if (p > b) *p++ = ' ';
        p = put_s(p, nb);
    }
    set_line(BR(7), C_TEXT, b);
    set_line(BR(8), C_TEXT, "");
    set_line(BR(9), C_DIM, "HOLD A CHORD ON THE");
    set_line(BR(10), C_DIM, "KEYS: TRACKS FOLLOW");
}

UI_FN static void body_mod(void)
{
    char b[24], *p, v[8];
    if (sub_idx[PG_LFO] == 2) {                               /* LFO list */
        for (unsigned i = 0; i < AA_LFOS; ++i) {
            const struct aa_lfo *f = &eng.mods.lfo[i];
            p = put_s(b, "LFO"); p = put_u(p, i + 1, 1); p = put_s(p, " "); p = put_s(p, n_shape[f->shape]);
            while (p < b + 11) *p++ = ' ';
            unsigned li = 0; for (int k = 7; k >= 0; --k) if (f->period >= lper_ticks[k]) { li = (unsigned)k; break; }
            p = put_s(p, n_lper[li]); put_s(p, f->unipolar ? " +" : " +-");
            set_line(BR(3) + i, i == ui_lfo ? C_OK : C_TEXT, b);
            if (i == ui_lfo) set_hl(BR(3) + i, 0, 4);
        }
        for (unsigned r = BR(7); r < BR(11); ++r) set_line(r, C_TEXT, "");
        set_line(BR(8), C_DIM, "LFOS MOVE SLOWLY;");
        set_line(BR(9), C_DIM, "ROUTE THEM ON PAGE 1");
        return;
    }
    for (unsigned i = 0; i < AA_MOD_SLOTS; ++i) {             /* routing table */
        const struct aa_mod_slot *s = &eng.mods.slot[i];
        p = put_u(b, i + 1, 1); *p++ = ' ';
        if (!s->source || !s->dest) { put_s(p, "-"); }
        else {
            p = put_s(p, n_msrc[s->source]); *p++ = '>'; p = put_s(p, n_mdst[s->dest]);
            while (p < b + 13) *p++ = ' ';                   /* "5 CC2>OCTAV  T4 +100" fits 20 */
            if (s->track == AA_ALL_TRACKS) p = put_s(p, "A"); else { p = put_s(p, "T"); p = put_u(p, s->track + 1u, 1); }
            *p++ = ' ';
            int d = s->depth; if (d > 0) *p++ = '+'; else if (d < 0) { *p++ = '-'; d = -d; }
            put_u(p, (unsigned)d, 1);
        }
        (void)v;
        set_line(BR(3) + i, !s->enabled ? C_DIM : (i == ui_slot ? C_OK : C_TEXT), b);
        if (i == ui_slot) set_hl(BR(3) + i, 0, 1);
    }
}

UI_FN static void body_macros(void)
{
    char b[24], *p;
    for (unsigned m = 0; m < AA_MACROS; ++m) {
        p = put_s(b, "MAC"); p = put_u(p, m + 1, 1); *p++ = ' '; p = put_u(p, eng.mods.macro[m], 3); *p++ = ' ';
        unsigned n = 0;
        for (unsigned i = 0; i < AA_MACRO_TARGETS; ++i) {
            const struct aa_macro_target *t = &eng.macro_map[m][i];
            if (!t->enabled) continue;
            size_t room = (size_t)(b + 20 - p), need = strlen(n_mp[t->param]) + (n ? 1u : 0u);
            if (need > room) { if (room >= 1) *p++ = '+'; break; }   /* "+": more targets than fit */
            if (n++) *p++ = ',';
            p = put_s(p, n_mp[t->param]);
        }
        if (!n) put_s(p, "(NONE)"); else *p = 0;
        set_line(BR(3) + 2 * m, (sub_idx[PG_FX] >= 3 && m == ui_mapm) ? C_OK : C_TEXT, b);
        unsigned bar = eng.mods.macro[m] * 18u / 127u;
        for (unsigned i = 0; i < 18; ++i) b[i] = (char)(i < bar ? '=' : '.');
        b[18] = 0;
        set_line(BR(4) + 2 * m, C_DIM, b);
    }
}

UI_FN static void body_glo(void)
{
    char b[24], *p;
    set_line(BR(3), C_TEXT, "ARP ATTACK " AA_VERSION);   /* START itself shows on K1 */
    set_line(BR(4), settings_dirty ? C_HOT : C_DIM, settings_dirty ? "SAVE TO KEEP IT" : "SAVED");
    p = put_s(b, "MIDI IN "); p = put_u(p, mi_count, 1);
    p = put_s(p, " LOST "); put_u(p, mi_dropped, 1);
    set_line(BR(5), C_TEXT, b);
    p = put_s(b, "LATE "); p = put_u(p, calibrated ? (unsigned)(eng.stats.max_late * 1000 / hw_hz_measured) : 0, 1);
    p = put_s(p, "MS LOOP "); p = put_u(p, loop_max_ms, 1); put_s(p, "MS");
    set_line(BR(6), C_DIM, b);
    p = put_s(b, "PASS "); p = put_u(p, rate_passes, 1); p = put_s(p, " SENT "); put_u(p, rate_sent, 1);
    set_line(BR(7), C_DIM, b);
    p = put_s(b, "QUEUE "); p = put_u(p, eng.sched.count, 1); p = put_s(p, "/"); put_u(p, eng.sched.high_water, 1);
    set_line(BR(8), C_DIM, b);
    p = put_s(b, "USB "); p = put_s(p, (fm1_midi_ready_ports() & (1u << FM1_MIDI_USB)) ? "READY" : "OFF");
    p = put_s(p, " DROP "); put_u(p, eng.stats.dropped[PORT_USB] + eng.stats.dropped[PORT_INTERNAL], 1);
    set_line(BR(9), C_DIM, b);
    set_line(BR(10), check_ok ? C_OK : C_HOT, check_text);
}

/* GLO MIDI OUT: each track's USB channel, and whether it sends to USB at all. */
UI_FN static void body_midiout(void)
{
    char b[24], *p;
    for (unsigned t = 0; t < AA_TRACKS; ++t) {
        const struct aa_arp *a = &eng.track[t].arp;
        p = put_u(b, t + 1, 1);
        *p++ = (char)(t == track_sel ? '>' : ' ');
        p = put_s(p, a->p.source == AA_SRC_BASS ? "BASS" : a->p.source == AA_SRC_MIRROR ? "MIRR" : n_algo[a->p.algo]);
        while (p < b + 8) *p++ = ' ';
        p = put_s(p, "CH "); p = put_u(p, out_chan(t), 1);
        while (p < b + 15) *p++ = ' ';
        put_s(p, (a->p.ports & (1u << PORT_USB)) ? "USB" : "OFF");
        set_line(BR(3) + t, C_INK, b);
        track_colours(BR(3) + t, t);
    }
}

/* ---------------- screen ---------------- */
/* Knob icons: these parameters have their own; the rest get one by format. */
static const uint8_t p_icon[P_COUNT] = {
    [P_BPM] = IC_METRO, [P_ECHO] = IC_ECHO, [P_MUTE] = IC_SPEAKER, [P_SOLO] = IC_PHONES,
    [P_LEVEL] = IC_FADER, [P_VEL] = IC_FADER, [P_DENS] = IC_FADER, [P_LEVEL_VEL] = IC_FADER,
    [P_VOICE] = IC_LIST, [P_ENGINE] = IC_LIST,
    [P_ALGO] = IC_STAIRS, [P_RATE] = IC_NOTE, [P_KEY] = IC_NOTE, [P_BASE] = IC_NOTE, [P_LO] = IC_NOTE, [P_HI] = IC_NOTE,
    [P_GATE] = IC_GATE, [P_HGATE] = IC_GATE, [P_SWING] = IC_WOBBLE, [P_HPROF] = IC_WOBBLE, [P_HVEL] = IC_HUMVEL,
    [P_MSRC] = IC_SINE, [P_LSHP] = IC_SINE, [P_MDST] = IC_TARGET, [P_MPAR] = IC_TARGET, [P_MAPP] = IC_TARGET,
    [P_SLOT] = IC_BOX, [P_LFO] = IC_BOX, [P_MAPM] = IC_BOX, [P_MAPS] = IC_BOX, [P_STEP] = IC_BOX, [P_OCT] = IC_BOX,
    [P_SRC] = IC_LIST, [P_LANE] = IC_LIST,
};
static uint8_t hot_knob = 0xff;                   /* the knob turned last, lit for 1.5 s */
static uint32_t hot_ms;

UI_FN static void tile_set(unsigned k, unsigned id, unsigned hot)
{
    struct tile t;
    memset(&t, 0, sizeof t);
    if (id != P_NONE) {
        const struct param_meta *m = &pm[id];
        memcpy(t.name, m->name, 5);
        fmt_value(id, t.val);
        int lo = m->lo, hi = m->hi, v = pv_get(id);
        if (id == P_SVAL) { lo = lane_lo(ui_lane); hi = lane_hi(ui_lane); }
        t.frac = (uint8_t)(hi > lo ? clampv((v - lo) * 255 / (hi - lo), 0, 255) : 0);
        t.on = (uint8_t)(m->fmt == F_ONOFF ? v != 0 : 1);
        t.icon = p_icon[id];
        if (!t.icon) t.icon = m->fmt == F_ONOFF ? IC_TOGGLE : m->fmt == F_SIGNED ? IC_BIDIAL : m->fmt == F_NAMES ? IC_LIST
                            : m->fmt == F_ACTION ? IC_ACTION : m->fmt == F_TRACK ? IC_BOX : IC_DIAL;
        t.hot = (uint8_t)hot;
    }
    tiles[k] = t;
}

UI_FN static void pages_compose(void)
{
    char b[32], *p;
    const struct page *pg = &pages[page];
    const struct subpage *sp = &pg->sub[sub_idx[page]];
    uint32_t ms = fm1_millis();
    /* band 0: page tag (pale blue), subpage, count; track badge in the track's colour */
    p = put_s(b, pg->name); *p++ = ' '; p = put_s(p, sp->name);
    unsigned count_at = 0;
    if (pg->subs > 1) { *p++ = ' '; count_at = (unsigned)(p - b); p = put_u(p, sub_idx[page] + 1u, 1); *p++ = '/'; p = put_u(p, pg->subs, 1); }
    while (p < b + 17) *p++ = ' ';
    p = put_s(p, " T"); put_u(p, track_sel + 1u, 1);
    set_line(0, C_TEXT, b);
    set_cols(0, 0, (unsigned)strlen(pg->name), C_INK, C_BLUE);
    if (count_at) set_cols(0, count_at, count_at + 3, C_DIM, C_BACK);
    set_cols(0, 17, 20, C_INK, (uint8_t)(C_TRK + track_sel));
    /* bands 1-5: knob tiles and the beat strip */
    if (hot_knob < 4 && ms - hot_ms > 1500u) hot_knob = 0xff;
    for (unsigned k = 0; k < 4; ++k) tile_set(k, knob_param(sp->k[k]), k == hot_knob);
    int64_t mt = eng.running ? aa_timebase_mt(&eng.tb, eng.horizon - eng.lookahead) : 0;
    if (mt < 0) mt = 0;
    beat_step = (int8_t)(eng.running ? (int)(mt / (AA_PPQN / 4) % 16) : -1);
    /* band 6: play state, tempo, chord, bar, scene - or a message */
    if (notice && (int32_t)(ms - notice_until) < 0) set_line(ROW_INFO, C_HOT, notice);
    else {
        const struct aa_chord *c = aa_harmony_chord_at(&eng.harmony, eng.running ? aa_timebase_mt(&eng.tb, eng.horizon) : 0);
        memset(b, ' ', 20); b[20] = 0;
        b[0] = eng.running ? '>' : '|';
        put_u(b + 1, eng.tb.mbpm / 1000, 3); b[4] = ' ';
        p = b + 5;
        if (!calibrated) p = put_s(p, "WAIT");
        else if (c && c->valid) { p = put_s(p, note_name[c->root % 12]); *p++ = ' '; p = put_s(p, aa_chord_name(c->type)); }
        else p = put_s(p, "-");
        while (p < b + 13) *p++ = ' ';
        if (eng.running) {                                     /* bar.beat, right-aligned in columns 13-16 */
            p = put_u(b + 13, (unsigned)(mt / (4 * AA_PPQN)) % 100u + 1u, 2); *p++ = '.';
            put_u(p, (unsigned)(mt / AA_PPQN % 4) + 1, 1);
        }
        const int synth_off = !port_all_have(1u << PORT_INTERNAL);
        b[17] = synth_off ? 'X' : ' '; b[18] = 'S'; put_u(b + 19, ui_scene + 1u, 1);   /* X: FM-1 synth off */
        set_line(ROW_INFO, C_TEXT, b);
        set_cols(ROW_INFO, 0, 1, eng.running ? C_OK : C_DIM, C_BACK);
        set_cols(ROW_INFO, 5, 13, C_OK, C_BACK);
        set_cols(ROW_INFO, 13, 20, C_DIM, C_BACK);
        if (synth_off) set_cols(ROW_INFO, 17, 18, C_HOT, C_BACK);
    }
    /* bands 7-14: body */
    switch (page) {
    case PG_SCL: body_harmony(); break;
    case PG_SEQ: body_lane(0); break;
    case PG_EDIT: body_lane(1); break;
    case PG_LFO: body_mod(); break;
    case PG_FX: if (sub_idx[PG_FX] >= 2) body_macros(); else body_tracks(); break;
    case PG_GLO: if (sub_idx[PG_GLO] == 2) body_midiout(); else body_glo(); break;
    case PG_HOME: if (sub_idx[PG_HOME] == 1) body_sounds(); else body_tracks(); break;
    default: body_tracks(); break;
    }
}

/* ---------------- input ---------------- */
static const uint8_t button_page[14] = {
    [B_FX] = PG_FX + 1, [B_SCL] = PG_SCL + 1, [B_ENV] = PG_ENV + 1, [B_LFO] = PG_LFO + 1, [B_EDIT] = PG_EDIT + 1,
    [B_GLO] = PG_GLO + 1, [B_HOME] = PG_HOME + 1, [B_ARP] = PG_ARP + 1, [B_SEQ] = PG_SEQ + 1};

static void pages_open(unsigned pg)
{
    /* The page's hint shows on the info line when it opens. */
    static const char *const hint[PG_COUNT] = {
        "HOME AGAIN: SOUNDS", "ARP AGAIN: MORE", "SCL AGAIN: MORE", "SEQ AGAIN: TOOLS",
        "KEYS PICK STEPS", "ENV AGAIN: DETAIL", "LFO AGAIN: MORE", "FX AGAIN: MORE", "SAVE: KEEP SETTING"};
    if (pg == page) sub_idx[pg] = (uint8_t)((sub_idx[pg] + 1u) % pages[pg].subs);
    else { page = (uint8_t)pg; say(hint[pg]); }
    hot_knob = 0xff;
    for (unsigned b = 0; b < 14; ++b) if (button_page[b]) fm1_led_set(b, button_page[b] - 1u == page);
}

UI_FN static void pages_keys(uint32_t keys, uint32_t prev, uint32_t buttons, int64_t now)
{
    uint32_t changed = keys ^ prev, down = keys & ~prev;
    if (page == PG_EDIT) {                                    /* lower 16 keys: steps of the bank */
        for (unsigned k = 0; k < 16; ++k) if (down & (1u << k)) ui_step = (uint8_t)(ui_bank * 16u + k);
        for (unsigned k = 0; k < 16; ++k)
            fm1_led_set(14 + k, sel_lanes()->lane[ui_lane].value[ui_bank * 16u + k] != 0 || ui_bank * 16u + k == ui_step);
        return;
    }
    if (page == PG_FX) {
        for (unsigned k = 0; k < 8; ++k) if (down & (1u << k)) {      /* mutes at the next bar */
            aa_engine_queue(&eng, AA_ACT_MUTE, (uint8_t)k, (uint8_t)!eng.track[k].arp.mute, 0, AA_WHEN_BAR);
            say(eng.running ? "MUTE AT NEXT BAR" : "MUTE");
        }
        for (unsigned k = 8; k < 13; ++k) if (changed & (1u << k))    /* fills while held */
            aa_engine_fill(&eng, track_sel, k - 8u, (keys >> k) & 1u, AA_WHEN_STEP);
        for (unsigned k = 16; k < 24; ++k) if (down & (1u << k)) {   /* scenes */
            ui_scene = (uint8_t)(k - 16u);
            if (buttons & (1u << B_SAVE)) { aa_engine_scene_store(&eng, ui_scene); say("SCENE STORED"); }
            else { aa_engine_scene_recall(&eng, ui_scene, eng.running ? AA_WHEN_BAR : AA_WHEN_NOW);
                   say(eng.running ? "SCENE AT NEXT BAR" : "SCENE"); }
        }
        return;
    }
    for (unsigned k = 0; k < 27; ++k) if (changed & (1u << k))      /* chords */
        aa_engine_key(&eng, now, (uint8_t)(KEY_BASE + k), (keys >> k) & 1u);
    for (unsigned k = 0; k < 27; ++k) if (changed & (1u << k)) fm1_led_set(14 + k, (keys >> k) & 1u);
}

UI_FN static void pages_input(const struct fm1_controls *in, uint32_t pressed, int64_t now)
{
    for (unsigned b = 0; b < 14; ++b) if ((pressed & (1u << b)) && button_page[b]) pages_open(button_page[b] - 1u);
    if (pressed || in->encoders[0] || in->encoders[1] || in->encoders[2] || in->encoders[3] || in->encoders[4] ||
        in->encoders[5] || in->encoders[6]) ui_dirty = 1;
    if (pressed & (1u << B_PLAY)) {
        if (settings.clock_ext) say("EXT CLOCK: USE HOST");
        else if (eng.running) aa_engine_stop(&eng, send, 0);
        else aa_engine_start(&eng, now, hw_hz_measured / 100);
    }
    if (pressed & (1u << B_REC)) {
        if (in->buttons & (1u << B_SAVE)) {              /* SAVE + REC: the FM-1's own synth on/off (GLO SETUP SYNTH) */
            const int on = !port_all_have(1u << PORT_INTERNAL);   /* sounding notes keep their queued note-offs */
            port_all_set(1u << PORT_INTERNAL, on);
            say(on ? "FM-1 SYNTH ON" : "FM-1 SYNTH OFF");
        } else say(aa_engine_undo(&eng) ? "UNDO" : "NOTHING TO UNDO");
    }
    if (pressed & (1u << B_SAVE) && page == PG_GLO) {
        int r = aa_settings_save(&settings);
        if (!r) settings_dirty = 0;
        say(r ? "SAVE FAILED" : "SETTINGS SAVED");
    }
    if (pressed & (1u << B_OCT_DOWN)) {
        if (page == PG_EDIT) { ui_bank = 0; ui_step = (uint8_t)(ui_step % 16u); }
        else if (eng.harmony.base_note >= 36) { eng.harmony.base_note = (uint8_t)(eng.harmony.base_note - 12); say("CHORDS OCTAVE DOWN"); }
    }
    if (pressed & (1u << B_OCT_UP)) {
        if (page == PG_EDIT) { ui_bank = 1; ui_step = (uint8_t)(16u + ui_step % 16u); }
        else if (eng.harmony.base_note <= 60) { eng.harmony.base_note = (uint8_t)(eng.harmony.base_note + 12); say("CHORDS OCTAVE UP"); }
    }
    if (in->encoders[E_SELECT]) track_sel = (uint8_t)clampv(track_sel + in->encoders[E_SELECT], 0, AA_TRACKS - 1);
    if (in->encoders[E_ALGORITHM] && sel_arp()->p.source == AA_SRC_SET) param_turn(P_ALGO, in->encoders[E_ALGORITHM]);
    if (in->encoders[E_PRESETS]) {                         /* scene 1-8: recalled at the next bar */
        ui_scene = (uint8_t)clampv(ui_scene + in->encoders[E_PRESETS], 0, AA_SCENES - 1);
        if (eng.scene[ui_scene].valid) {
            aa_engine_scene_recall(&eng, ui_scene, eng.running ? AA_WHEN_BAR : AA_WHEN_NOW);
            say(eng.running ? "SCENE AT NEXT BAR" : "SCENE");
        } else say("EMPTY SCENE");
    }
    const struct subpage *sp = &pages[page].sub[sub_idx[page]];
    for (unsigned k = 0; k < 4; ++k) if (in->encoders[E_K1 + k]) {
        param_turn(sp->k[k], in->encoders[E_K1 + k]);
        hot_knob = (uint8_t)k; hot_ms = fm1_millis();
    }
    pages_keys(in->keys, prev_keys, in->buttons, now);
    fm1_led_set(B_PLAY, eng.running);
}
