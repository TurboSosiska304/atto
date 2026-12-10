/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>

/**
 * Probe and initialize Intel 8265 (8086:24fd) Wi-Fi (stage A).
 *
 * Safe when no device is present. Firmware-to-device loading is deferred
 * until validated on real hardware.
 *
 * \returns true when a device was found and stage-A init completed
 */
bool iwl8265_init(void);

/** Print driver diagnostics to the kernel log. */
void iwl8265_diag(void);

/** Return configured firmware path (for diagnostics). */
const char *iwl8265_firmware_path_name(void);
