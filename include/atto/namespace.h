/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <atto/spinlock.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct vfs_node;

#define CLONE_NEWNS 0x00020000
#define CLONE_NEWUTS 0x04000000
#define CLONE_NEWIPC 0x08000000
#define CLONE_NEWPID 0x20000000

#define ATTO_NS_SUPPORTED                                                      \
  (CLONE_NEWNS | CLONE_NEWUTS | CLONE_NEWIPC | CLONE_NEWPID)

struct pid_ns {
  uint32_t id;
  uint32_t refs;
  uint32_t next_vpid;
  unsigned int level;
  struct pid_ns *parent;
  struct spinlock lock;
};

struct uts_ns {
  uint32_t id;
  uint32_t refs;
  char hostname[65];
  char domainname[65];
  struct spinlock lock;
};

struct ipc_ns {
  uint32_t id;
  uint32_t refs;
  struct spinlock lock;
};

struct vfs_mount_entry {
  struct vfs_node *mountpoint;
  struct vfs_node *root;
  char path[64];
  struct vfs_mount_entry *next;
};

struct mnt_ns {
  uint32_t id;
  uint32_t refs;
  struct spinlock lock;
  struct vfs_mount_entry *mounts;
};

void namespaces_init(void);

struct pid_ns *pid_ns_root(void);
struct uts_ns *uts_ns_root(void);
struct ipc_ns *ipc_ns_root(void);
struct mnt_ns *mnt_ns_root(void);

struct pid_ns *pid_ns_get(struct pid_ns *ns);
void pid_ns_put(struct pid_ns *ns);
struct pid_ns *pid_ns_new(struct pid_ns *parent);
uint32_t pid_ns_alloc_pid(struct pid_ns *ns);
bool pid_ns_is_ancestor(const struct pid_ns *ancestor, const struct pid_ns *ns);

struct uts_ns *uts_ns_get(struct uts_ns *ns);
void uts_ns_put(struct uts_ns *ns);
struct uts_ns *uts_ns_copy(struct uts_ns *ns);
int uts_ns_get_hostname(struct uts_ns *ns, char *buf, size_t size);
int uts_ns_set_hostname(struct uts_ns *ns, const char *buf, size_t size);
int uts_ns_get_domainname(struct uts_ns *ns, char *buf, size_t size);
int uts_ns_set_domainname(struct uts_ns *ns, const char *buf, size_t size);

struct ipc_ns *ipc_ns_get(struct ipc_ns *ns);
void ipc_ns_put(struct ipc_ns *ns);
struct ipc_ns *ipc_ns_new(void);

struct mnt_ns *mnt_ns_get(struct mnt_ns *ns);
void mnt_ns_put(struct mnt_ns *ns);
struct mnt_ns *mnt_ns_copy(struct mnt_ns *ns);
struct vfs_node *mnt_ns_resolve(struct mnt_ns *ns, struct vfs_node *node);
int mnt_ns_add_mount(struct mnt_ns *ns, struct vfs_node *mountpoint,
                     struct vfs_node *root, const char *path);
size_t mnt_ns_mounts_text(struct mnt_ns *ns, char *buffer, size_t size);

struct pid_ns *task_current_pid_ns(void);
struct mnt_ns *task_current_mnt_ns(void);
struct uts_ns *task_current_uts_ns(void);
struct ipc_ns *task_current_ipc_ns(void);
