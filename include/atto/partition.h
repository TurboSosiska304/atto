/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <atto/block.h>

/**
 * Scan whole block devices for MBR or GPT partition tables and register
 * discovered partitions as block devices.
 */
void partition_scan_all(void);
