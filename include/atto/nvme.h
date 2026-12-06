/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>

/**
 * Probe and initialize NVMe controllers on the PCI bus.
 *
 * The driver registers one block device per usable namespace as "nvme0n1"
 * style names. It uses polling and supports a single I/O queue pair.
 *
 * \returns true when at least one NVMe namespace was registered
 */
bool nvme_init(void);
