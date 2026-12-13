/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <atto/block.h>

#include <stdbool.h>

/**
 * A filesystem driver that can be probed and mounted from a block device.
 *
 * Drivers are linked in, not loaded at runtime. \c probe inspects the device
 * without modifying it and returns true when the on-disk format looks like
 * this filesystem; \c mount then builds the VFS tree or returns false.
 */
struct fs_driver {
  const char *name;
  bool (*probe)(struct block_device *device);
  bool (*mount)(struct block_device *device, const char *mount_path);
};

/**
 * Mount the first filesystem on \p device that recognises it.
 *
 * Drivers are tried in registration order. The function never mounts more
 * than one filesystem on the same path.
 *
 * \param device block device to mount
 * \param mount_path existing directory that becomes the mount point
 * \returns true when a filesystem was mounted
 */
bool fs_mount_auto(struct block_device *device, const char *mount_path);
