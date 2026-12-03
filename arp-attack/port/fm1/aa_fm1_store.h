/* SPDX-License-Identifier: GPL-3.0-only WITH GPL-3.0-linking-exception
 * Arp Attack - FM-1 port: persistent device settings (aa_fm1_store.c). */
#ifndef AA_FM1_STORE_H
#define AA_FM1_STORE_H
#include <stddef.h>
#include <stdint.h>

struct aa_settings {
    uint8_t start_blank;          /* 0: power on with "Exploring Arp Attack"; 1: blank project */
    /* MIDI in (zero is the default for each, so older saved records read as defaults). */
    uint8_t in_port;              /* 0 all inputs, 1 USB, 2 Bluetooth, 3 TRS */
    uint8_t in_ch;                /* 0..15 = channel 1..16, 16 = omni */
    uint8_t clock_ext;            /* 1: follow incoming MIDI clock */
    uint8_t in_latch;             /* 0 PLAY: hold notes to play; 1 LATCH: the chord stays after release */
    uint8_t one_finger;           /* 0 off, 1 one note plays its scale triad, 2 its seventh chord */
    uint8_t out_ch[8];            /* USB MIDI out channel per track: 0 the track's own, else 1..16 */
    uint8_t reserved[18];         /* room for later settings without a format change */
};
enum { AA_STORE_OK = 0, AA_STORE_EMPTY = 1, AA_STORE_UNAVAILABLE = -1, AA_STORE_IO = -2 };

void aa_settings_defaults(struct aa_settings *s);
int  aa_settings_load(struct aa_settings *out);       /* defaults on EMPTY/UNAVAILABLE */
int  aa_settings_save(const struct aa_settings *in);  /* control task only */
uint32_t aa_crc32(const void *data, size_t n);
extern volatile uint8_t aa_flash_busy;                /* set while erasing/writing */
#endif
