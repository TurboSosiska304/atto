/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>

/**
 * Probe and initialize a virtio-net PCI device.
 *
 * Registers the first supported device as "eth0". Polling is used for RX and
 * TX completion. The function is safe to call when no device is present.
 *
 * \returns true when a device was initialized
 */
bool virtio_net_init(void);
