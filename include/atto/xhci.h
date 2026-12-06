/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** Probe and initialize xHCI controllers and USB devices. */
bool xhci_init(void);

/** Poll xHCI for completed transfers (used by USB HID keyboard). */
void xhci_poll(void);

#ifdef CONFIG_ATTO_TEST_USB_HID
/** Parse a boot-keyboard report and return the number of injected chars. */
size_t xhci_hid_report_to_ascii(const uint8_t *report, char *out,
                                size_t out_size);
#endif
