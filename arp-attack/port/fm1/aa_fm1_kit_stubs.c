/* SPDX-License-Identifier: GPL-3.0-only WITH GPL-3.0-linking-exception
 * Arp Attack - FM-1 port: hooks the engine library calls for kit features
 * Arp Attack does not use, so the kit's samples.c and transfer.c can stay out
 * of the image (program Flash is tight: Phase 3 log, "Flash budget").
 *
 *  - Sample bank (samples.c): Arp Attack gives up stock sample storage
 *    (Phase 2 section 8.2); its own records live in that region.
 *  - Project/sample transfer over SysEx (transfer.c): the stock Workbench's
 *    project and sample exchange. Firmware updates are handled by the SDK
 *    before any application SysEx hook, so updating is unaffected.
 */
#include "instrument.h"

void groove_samples_init(void) {}
void groove_samples_poll(void) {}
void groove_transfer_init(void) {}
void groove_transfer_poll(void) {}
