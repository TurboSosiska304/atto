/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <atto/block.h>
#include <atto/vfs.h>

#include <stdbool.h>

bool fat32_probe(struct block_device *device);
bool fat32_mount(struct block_device *device, const char *mount_path);

extern const struct fs_driver fat32_fs_driver;
