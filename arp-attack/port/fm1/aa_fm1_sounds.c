/* SPDX-License-Identifier: GPL-3.0-only WITH GPL-3.0-linking-exception
 * Arp Attack - FM-1 port: the synth's sound sets (replaces the kit's
 * app/presets.c in the build).
 *
 * Arp Attack plays the FM-1's eight synth tracks over its internal MIDI input:
 * Arp Attack track n -> synth track n (track 8 on MIDI channel 10). Each
 * track's sound (engine, voice, level, reverb/delay sends) and the shared
 * effects come from a synth project. This file builds Arp Attack's two sets
 * in that format; the kit's project.c applies them (groove_factory_load),
 * in memory only, without writing Flash.
 *
 *   0 "EXPLORING"  the default preset's sounds
 *   1 "BLANK"      the same sounds (a blank project has no patterns, not plain sounds)
 *
 * The stock sequencer's steps stay empty: Arp Attack generates every note.
 * The 808 kit setup follows the kit's presets.c (Copyright (c) 2026
 * M-VAVE, same licence). DX7 voices come from the FM-1's factory bank.
 */
#include "instrument.h"
#include "fm_patch.h"
#include "drum808.h"
#include "sampledrum.h"
#include <string.h>

struct sound { uint8_t source, program, level, reverb, delay; };   /* sends 0..15 */

/* DX7 factory programs used below (names as stored in the bank). */
enum { PIANO_1 = 0, SYN_LEAD_1 = 2, SYN_PAD_1 = 3, PIANO_2 = 4, SYN_PAD_3 = 11,
       GUITAR_1 = 32, BASS_1 = 34, BASS_2 = 38, STRING_1 = 66, WOODWIND_1 = 65, VOICE_1 = 67,
       KALIMBA = 117 };

static const struct sound sets[1][GROOVE_TRACKS] = {
    { /* EXPLORING: pad, bass, piano arp, pluck counterline, kalimba sparkle,
         woodwind canon, choir melody, drums */
        {GROOVE_DX7, SYN_PAD_3, 70, 10, 2},
        {GROOVE_DX7, BASS_2, 96, 1, 0},
        {GROOVE_DX7, PIANO_2, 84, 5, 4},
        {GROOVE_PLUCK, 0, 74, 6, 5},
        {GROOVE_DX7, KALIMBA, 72, 9, 7},
        {GROOVE_DX7, WOODWIND_1, 70, 8, 5},
        {GROOVE_DX7, VOICE_1, 74, 10, 3},
        {GROOVE_808, 0, 82, 2, 0},
    },
};
static const char *const set_names[2] = {"EXPLORING", "BLANK"};
/* Shared reverb decay, delay (sixteenths at 96 BPM), feedback, effects level. */
static const uint8_t set_fx[4] = {84, 3, 40, 84};

static void sound_preset(struct groove_preset *p, const struct sound *s)
{
    p->type = s->source; p->volume = s->level; p->modified = 1;
    p->controls.envelope[2] = 100;
    if (s->source == GROOVE_DX7) {
        groove_fm_factory(p->data, s->program);
        p->program = s->program; p->modified = 0;
    } else if (s->source == GROOVE_808) {
        /* Public D8_PRESET_BYTES format: selectors, then two parameter sets. */
        unsigned at = D8_NUM;
        for (unsigned variant = 0; variant < 2; ++variant)
            for (unsigned part = 0; part <= D8_NUM; ++part)
                for (int i = 0; i < drum808_nparams((int)part); ++i) {
                    const fm1_param_t *d = drum808_param((int)part, i);
                    static const uint8_t levels[D8_NUM] = {72, 54, 44, 42, 38, 40, 46, 28, 22, 26, 24};
                    static const uint8_t pans[D8_NUM] = {64, 64, 49, 64, 79, 54, 72, 80, 47, 77, 72};
                    unsigned value = d->def;
                    if (!strcmp(d->name, "Sound")) value = variant;
                    if (part < D8_NUM) {
                        if (!strcmp(d->name, "Level")) value = levels[part];
                        else if (!strcmp(d->name, "Pan")) value = pans[part];
                        else if (!strcmp(d->name, "Rev")) value = part == D8_SD || part == D8_CP ? 26 : 8;
                        else if (!strcmp(d->name, "Dly")) value = part == D8_RS ? 14 : 0;
                        else if (!strcmp(d->name, "Decay") && part == D8_SD) value = 84;
                    }
                    p->data[at++] = (uint8_t)value;
                }
    } else if (s->source == GROOVE_PLUCK) {
        static const uint8_t pluck[4] = {96, 58, 24, 56};      /* bright, medium decay */
        memcpy(p->data, pluck, sizeof pluck);
    }
    p->data[209] = (uint8_t)(s->reverb + 16u * s->delay);
}

const char *groove_factory_name(unsigned index) { return index < 2 ? set_names[index] : NULL; }

int groove_factory_build(unsigned index, struct groove_project *p)
{
    if (!p || index >= 2) return GROOVE_PROJECT_INVALID;
    memset(p, 0, sizeof *p);
    memset(p->name, ' ', sizeof p->name);
    memcpy(p->name, set_names[index], strlen(set_names[index]));
    p->tempo = 96; p->mute = 0;
    const uint8_t *fx = set_fx;
    unsigned delay = FM1_SAMPLE_RATE * 60U * fx[1] / (96U * 32U);
    p->effects[0] = fx[0];
    p->effects[1] = (uint8_t)((delay - 166U + 7U) / 14U);
    p->effects[2] = fx[2]; p->effects[3] = fx[3];
    groove_sequence_defaults(&p->sequence);
    groove_project_arp_defaults(p);
    for (unsigned t = 0; t < GROOVE_TRACKS; ++t) sound_preset(&p->preset[t], &sets[0][t]);
    return groove_project_valid(p) ? 0 : GROOVE_PROJECT_INVALID;
}
