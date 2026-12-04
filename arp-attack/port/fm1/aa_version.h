/* SPDX-License-Identifier: GPL-3.0-only WITH GPL-3.0-linking-exception
 * Arp Attack - the firmware's version: the one place to change it.
 * Shown on GLO SETUP and used for the firmware file name (emu-run.ps1 reads
 * this line), e.g. ARP_ATTACK_1.1.0.fwsc. Tag the release v<version> in git.
 * Major: incompatible change (saved settings, controls moved);
 * minor: new features; patch: fixes only. */
#ifndef AA_VERSION_H
#define AA_VERSION_H
#define AA_VERSION "1.1.0"
#endif
