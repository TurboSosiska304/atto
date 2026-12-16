/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

/*
 * Filesystem probing and mounting.
 *
 * Every filesystem in the tree exposes a struct fs_driver. The table below is
 * the single place that knows which formats exist, so init can mount whatever
 * is on a disk without a per-filesystem #ifdef in the boot path. Adding a
 * filesystem means adding its object to the build, exposing its driver and
 * appending one entry here; the order matters because the first successful
 * probe wins.
 */

#include <atto/fs.h>
#include <atto/vfs.h>

#include <stddef.h>

extern const struct fs_driver ext2_fs_driver;
extern const struct fs_driver ext3_fs_driver;
extern const struct fs_driver ext4_fs_driver;
#ifdef CONFIG_ATTO_FAT32
extern const struct fs_driver fat32_fs_driver;
#endif
#ifdef CONFIG_ATTO_ISO9660
extern const struct fs_driver iso9660_fs_driver;
#endif

static const struct fs_driver *const fs_drivers[] = {
    &ext4_fs_driver,
    &ext3_fs_driver,
    &ext2_fs_driver,
#ifdef CONFIG_ATTO_FAT32
    &fat32_fs_driver,
#endif
#ifdef CONFIG_ATTO_ISO9660
    &iso9660_fs_driver,
#endif
};

bool fs_mount_auto(struct block_device *device, const char *mount_path) {
  size_t index;

  if (device == NULL || mount_path == NULL)
    return false;

  for (index = 0; index < sizeof(fs_drivers) / sizeof(fs_drivers[0]); index++) {
    const struct fs_driver *driver = fs_drivers[index];

    if (driver == NULL || driver->mount == NULL)
      continue;
    if (driver->probe != NULL && !driver->probe(device))
      continue;
    if (driver->mount(device, mount_path))
      return true;
  }

  return false;
}
