/* SPDX-License-Identifier: GPL-3.0-only WITH GPL-3.0-linking-exception
 * Arp Attack - FM-1 port. TEST BUILD ONLY (AA_FM1_IRQ_WAKE).
 *
 * Builds the kit's app/board/panel.c unchanged (it replaces panel.c in the
 * build), with the 10 kHz scan interrupt routed through aa_scan_irq(): the
 * kit's own scan, then the dispatcher wake check (aa_fm1_ui.c).
 *
 * The wake calls fm1_control_request() from the interrupt. The SDK does not
 * document that call as interrupt-safe, and its implementation looks the task
 * up with xTaskGetHandle (scheduler suspend/resume). See the Phase 3 log,
 * "10 kHz dispatcher wake". Not for release until M-VAVE confirms it.
 */
#include "fm1.h"
#include "fm1_device.h"          /* before the macro below: keeps its prototype intact */

static FM1_AUDIO_CODE void aa_scan_irq(void);
void aa_wake_check(void);

#define fm1_device_start(scan) fm1_device_start(aa_scan_irq)
#include "panel.c"
#undef fm1_device_start

static FM1_AUDIO_CODE void aa_scan_irq(void)
{
    fm1_input_tick();
    aa_wake_check();
}
