/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <atto/block.h>

#include <stdbool.h>

bool ext2_mount(struct block_device *device, const char *mount_path);
