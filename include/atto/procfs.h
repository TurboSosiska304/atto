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

/*
 * Return namespace kind for a procfs ns node: 0=pid,1=mnt,2=uts,3=ipc, -1 if
 * not.
 */
struct vfs_node;
int procfs_ns_kind(struct vfs_node *node, uint32_t *pid_out);
