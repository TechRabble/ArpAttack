/* SPDX-License-Identifier: GPL-3.0-only WITH GPL-3.0-linking-exception
 * Arp Attack - FM-1 port: the power-on presets. Included by aa_fm1_ui.c.
 *
 * "Exploring Arp Attack" (default) - eight tracks over a looping progression
 * in D dorian at 96 BPM: Dm9, Bbmaj7, Fmaj9, Cadd9, two bars each. Hold a
 * chord on the keys to take over; SCL > CHAIN brings the progression back.
 * Note lengths vary on every track: gate lanes against velocity lanes of
 * other lengths, probability, density, long ringing bells, a legato pad.
 * The synth sounds come from aa_fm1_sounds.c (set 0); the user guide's
 * "Exploring Arp Attack" walkthrough builds this preset step by step.
 *
 * "Blank" - eight tracks at their defaults (track 8 a drum track), only
 * track 1 playing, C major, no progression; the same synth sounds.
 * Every Exploring setting can be made from the panel; the guide's walkthrough
 * (docs/guide/walkthrough.txt) rebuilds it, checked by tests/host/test_walkthrough.c.
 */

/* Chord types as in aa_harmony.c's table. */
enum { CH_MAJ7 = 10, CH_ADD9 = 17, CH_MAJ9 = 20, CH_MIN9 = 21 };
static const struct aa_link exploring_chain[4] = {
    {CH_MIN9, 2, 0, 0, 8 * AA_PPQN},       /* Dm9    */
    {CH_MAJ7, 10, 0, 0, 8 * AA_PPQN},      /* Bbmaj7 */
    {CH_MAJ9, 5, 0, 0, 8 * AA_PPQN},       /* Fmaj9  */
    {CH_ADD9, 0, 0, 0, 8 * AA_PPQN},       /* Cadd9  */
};
enum { chain_len = 4 };                    /* the built-in progression: SCL > CHAIN in any project */

static void lane_set(unsigned t, unsigned type, unsigned len, const int8_t *v)
{
    struct aa_lane *ln = &eng.track[t].lanes.lane[type];
    for (unsigned i = 0; i < len; ++i) ln->value[i] = v[i];
    ln->length = (uint8_t)len;
    eng.track[t].lanes.enabled |= (uint8_t)(1u << type);
}

static void track_base(unsigned t)
{
    struct aa_arp_params p = eng.track[t].arp.p;
    p.channel = (uint8_t)(t == 7 ? 9 : t);                  /* synth track t (8: MIDI channel 10) */
    p.ports = (1u << PORT_USB) | (1u << PORT_INTERNAL);
    aa_arp_set_params(&eng.track[t].arp, &p);
}

static void macro_target(unsigned m, unsigned i, unsigned param, unsigned track, int lo, int hi)
{
    struct aa_macro_target t = {1, (uint8_t)param, (uint8_t)track, AA_CURVE_LINEAR, 0, (int16_t)lo, (int16_t)hi};
    aa_engine_macro_map(&eng, m, i, &t);
}

static void chain_start(int64_t origin)
{
    aa_harmony_chain_set(&eng.harmony, exploring_chain, chain_len, origin);
}

static void preset_exploring(void)
{
    struct aa_arp_params p;
    for (unsigned t = 0; t < AA_TRACKS; ++t) track_base(t);
    aa_engine_set_tempo(&eng, 96000);
    aa_harmony_init(&eng.harmony, 2, AA_SCALE_DORIAN);       /* D dorian */
    eng.harmony.base_note = 48;                              /* octave anchor C3: Dm9 from D3 */
    eng.harmony.voice_leading = 1;
    chain_start(0);

    /* 1 PAD: the whole chord each bar, almost legato, quiet. */
    p = eng.track[0].arp.p; p.algo = AA_ARP_CHORD; p.rate = AA_RATE_1_1; p.gate_pct = 95; p.velocity = 58;
    aa_arp_set_params(&eng.track[0].arp, &p);

    /* 2 BASS: root-based line on eighths; long and short notes, a few rests. */
    p = eng.track[1].arp.p; p.source = AA_SRC_BASS; p.algo = AA_ARP_LANE; p.rate = AA_RATE_1_8;
    p.gate_pct = 60; p.velocity = 92;
    aa_arp_set_params(&eng.track[1].arp, &p);
    static const int8_t bass_pitch[8] = {0, 0, 2, 0, 1, 0, 2, 3};
    static const int8_t bass_gate[8]  = {50, -30, 0, -35, 80, -30, 10, -20};
    static const int8_t bass_prob[8]  = {0, 45, 0, 10, 0, 60, 0, 25};
    static const int8_t bass_vel[8]   = {20, -20, 0, -15, 12, -25, 0, -10};
    lane_set(1, AA_LANE_PITCH, 8, bass_pitch); lane_set(1, AA_LANE_GATE, 8, bass_gate);
    lane_set(1, AA_LANE_PROB, 8, bass_prob);   lane_set(1, AA_LANE_VELOCITY, 8, bass_vel);

    /* 3 PIANO: up-down sixteenths over two octaves; a 5-step gate lane
     * against a 3-step accent lane keeps the phrase turning over. */
    p = eng.track[2].arp.p; p.algo = AA_ARP_UPDOWN_INCL; p.rate = AA_RATE_1_16; p.octaves = 2;
    p.gate_pct = 45; p.velocity = 80;
    aa_arp_set_params(&eng.track[2].arp, &p);
    aa_engine_humanize_profile(&eng, 2, AA_PROFILE_LOOSE);
    p = eng.track[2].arp.p; p.swing = 8; aa_arp_set_params(&eng.track[2].arp, &p);
    static const int8_t arp_gate[5] = {0, -15, 25, -10, 45};
    static const int8_t arp_vel[3]  = {14, -10, -4};
    lane_set(2, AA_LANE_GATE, 5, arp_gate); lane_set(2, AA_LANE_VELOCITY, 3, arp_vel);

    /* 4 PLUCK: triplet counterline an octave up; density decides each note. */
    p = eng.track[3].arp.p; p.algo = AA_ARP_UP; p.rate = AA_RATE_1_8T; p.transpose = 12;
    p.gate_pct = 35; p.velocity = 70; p.density = 65; p.follow = AA_FOLLOW_CHORD_TONES;
    aa_arp_set_params(&eng.track[3].arp, &p);

    /* 5 KALIMBA: five hits in sixteen, two octaves up, long ringing notes. */
    p = eng.track[4].arp.p; p.algo = AA_ARP_RANDOM; p.rate = AA_RATE_1_16; p.octaves = 2; p.transpose = 24;
    p.euclid_k = 5; p.euclid_n = 16; p.euclid_rot = 2; p.gate_pct = 160; p.velocity = 66;
    p.follow = AA_FOLLOW_REGENERATE;
    aa_arp_set_params(&eng.track[4].arp, &p);

    /* 6 WOODWIND: a canon of the piano, three steps behind, an octave up.
     * Muted at the start: unmute it on FX (key 6) to hear the echo. */
    p = eng.track[5].arp.p; p.source = AA_SRC_MIRROR; p.mirror_delay = 3; p.transpose = 12;
    p.rate = AA_RATE_1_16; p.gate_pct = 70; p.velocity = 60;
    aa_arp_set_params(&eng.track[5].arp, &p);
    eng.track[5].arp.mirror = &eng.track[2].arp;
    eng.track[5].arp.mute = 1;

    /* 7 CHOIR: a slow melody in dotted quarters, passing through the scale. */
    p = eng.track[6].arp.p; p.algo = AA_ARP_LANE; p.rate = AA_RATE_1_4D; p.transpose = 12;
    p.gate_pct = 90; p.velocity = 72; p.follow = AA_FOLLOW_PASSING; p.strictness = 60;
    aa_arp_set_params(&eng.track[6].arp, &p);
    aa_engine_humanize_profile(&eng, 6, AA_PROFILE_ORGANIC);
    static const int8_t mel_pitch[7] = {0, 2, 1, 4, 3, 1, 2};
    static const int8_t mel_gate[7]  = {40, 0, -30, 80, 0, -25, 15};
    static const int8_t mel_prob[7]  = {0, 0, 30, 0, 45, 0, 20};
    lane_set(6, AA_LANE_PITCH, 7, mel_pitch); lane_set(6, AA_LANE_GATE, 7, mel_gate);
    lane_set(6, AA_LANE_PROB, 7, mel_prob);

    /* 8 DRUMS: kick, snare and hats from the DRUM kit (PITCH lane picks the
     * drum), softer hats, some left to chance, a hat roll at the bar's end. */
    p = eng.track[7].arp.p; p.source = AA_SRC_DRUM; p.algo = AA_ARP_LANE; p.rate = AA_RATE_1_16;
    p.gate_pct = 40; p.velocity = 92; p.swing = 8;
    aa_arp_set_params(&eng.track[7].arp, &p);
    static const int8_t drum_pitch[16] = {0, 2, 2, 2, 1, 2, 2, 0, 2, 0, 2, 2, 1, 2, 2, 3};
    static const int8_t drum_vel[16]   = {10, -40, -25, -40, 6, -40, -25, -6, -40, -8, -25, -40, 6, -40, -25, -18};
    static const int8_t drum_prob[16]  = {0, 35, 0, 35, 0, 35, 0, 0, 35, 0, 0, 35, 0, 35, 0, 0};
    static const int8_t drum_ratch[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0};
    lane_set(7, AA_LANE_PITCH, 16, drum_pitch); lane_set(7, AA_LANE_VELOCITY, 16, drum_vel);
    lane_set(7, AA_LANE_PROB, 16, drum_prob);   lane_set(7, AA_LANE_RATCHET, 16, drum_ratch);

    /* Modulation: the piano's gate breathes over four bars; the pluck's
     * velocity swells over two. */
    eng.mods.lfo[0].shape = AA_SHAPE_SINE; eng.mods.lfo[0].period = 16 * AA_PPQN;
    eng.mods.lfo[1].shape = AA_SHAPE_TRIANGLE; eng.mods.lfo[1].period = 8 * AA_PPQN;
    eng.mods.slot[0] = (struct aa_mod_slot){AA_MS_LFO1, AA_MD_GATE, 2, 0, 30, 1};
    eng.mods.slot[1] = (struct aa_mod_slot){AA_MS_LFO2, AA_MD_VELOCITY, 3, 0, 28, 1};

    /* Macros: 1 density, 2 gate (piano, pluck, bells), 3 mutation, 4 human feel. */
    macro_target(0, 0, AA_MP_DENSITY, AA_ALL_TRACKS, 35, 100);
    macro_target(1, 0, AA_MP_GATE, 2, 20, 150); macro_target(1, 1, AA_MP_GATE, 3, 15, 120);
    macro_target(1, 2, AA_MP_GATE, 4, 40, 200);
    macro_target(2, 0, AA_MP_MUTATION, AA_ALL_TRACKS, 0, 80);
    macro_target(3, 0, AA_MP_HUMAN_TIME, AA_ALL_TRACKS, 0, 200);
    for (unsigned m = 0; m < AA_MACROS; ++m) eng.mods.macro[m] = 0;   /* shown at 0; untouched until turned */

    /* Scenes: 1 full band; 2 breakdown (pad, bells, choir); 3 with the canon. */
    aa_engine_scene_store(&eng, 0);
    for (unsigned t = 0; t < AA_TRACKS; ++t) eng.track[t].arp.mute = !(t == 0 || t == 4 || t == 6);
    aa_engine_scene_store(&eng, 1);
    for (unsigned t = 0; t < AA_TRACKS; ++t) eng.track[t].arp.mute = 0;
    aa_engine_scene_store(&eng, 2);
    aa_engine_scene_recall(&eng, 0, AA_WHEN_NOW);
}

static void preset_blank(void)
{
    for (unsigned t = 0; t < AA_TRACKS; ++t) { track_base(t); eng.track[t].arp.mute = t != 0; }
    struct aa_arp_params p = eng.track[7].arp.p;
    p.source = AA_SRC_DRUM; p.algo = AA_ARP_LANE;          /* track 8 stays a drum track */
    aa_arp_set_params(&eng.track[7].arp, &p);
    eng.harmony.voice_leading = 1;
}

static void preset_load(void)
{
    if (settings.start_blank) preset_blank(); else preset_exploring();
}

/* GLO > LOAD: replace the current project now (stops the transport). */
static void preset_load_now(unsigned blank)
{
    if (eng.running) aa_engine_stop(&eng, send, 0);
    aa_engine_init(&eng, hw_hz_measured, 120000);
    if (blank) preset_blank(); else preset_exploring();
    (void)factory_load(blank ? 1u : 0u);
}
