/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>

/**
 * Probe and initialize an Intel 82540EM (e1000) NIC on the PCI bus.
 *
 * \returns true when an e1000 device was initialized and registered
 */
bool e1000_init(void);
