/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>

/**
 * Mount a generated procfs at \p path.
 *
 * The mount exposes self, meminfo, mounts and one directory per live task
 * with status and cmdline. It is mounted once; a second call fails.
 */
bool procfs_mount(const char *path);
