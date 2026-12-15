/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/block.h>
#include <atto/errno.h>
#include <atto/namespace.h>
#include <atto/slab.h>
#include <atto/string.h>
#include <atto/vfs.h>

#include <stddef.h>
#include <stdint.h>

static struct pid_ns root_pid_ns;
static struct uts_ns root_uts_ns;
static struct ipc_ns root_ipc_ns;
static struct mnt_ns root_mnt_ns;
static uint32_t next_ns_id = 1;
static bool namespaces_ready = false;

static uint32_t alloc_ns_id(void) {
  return __atomic_fetch_add(&next_ns_id, 1, __ATOMIC_ACQ_REL);
}

static void ns_copy_name(char *dest, const char *src, size_t size) {
  size_t i = 0;

  if (size == 0)
    return;
  if (src == NULL)
    src = "";
  while (i + 1 < size && src[i] != '\0') {
    dest[i] = src[i];
    i++;
  }
  dest[i] = '\0';
}

void namespaces_init(void) {
  if (namespaces_ready)
    return;
  namespaces_ready = true;
  memset(&root_pid_ns, 0, sizeof(root_pid_ns));
  memset(&root_uts_ns, 0, sizeof(root_uts_ns));
  memset(&root_ipc_ns, 0, sizeof(root_ipc_ns));
  memset(&root_mnt_ns, 0, sizeof(root_mnt_ns));

  root_pid_ns.id = alloc_ns_id();
  root_pid_ns.refs = 1;
  root_pid_ns.next_vpid = 1;
  root_pid_ns.level = 0;
  root_pid_ns.parent = NULL;
  spinlock_init(&root_pid_ns.lock, "pidns");

  root_uts_ns.id = alloc_ns_id();
  root_uts_ns.refs = 1;
  ns_copy_name(root_uts_ns.hostname, "atto", sizeof(root_uts_ns.hostname));
  ns_copy_name(root_uts_ns.domainname, "local", sizeof(root_uts_ns.domainname));
  spinlock_init(&root_uts_ns.lock, "utsns");

  root_ipc_ns.id = alloc_ns_id();
  root_ipc_ns.refs = 1;
  spinlock_init(&root_ipc_ns.lock, "ipcns");

  root_mnt_ns.id = alloc_ns_id();
  root_mnt_ns.refs = 1;
  root_mnt_ns.mounts = NULL;
  spinlock_init(&root_mnt_ns.lock, "mntns");
}

struct pid_ns *pid_ns_root(void) {
  return &root_pid_ns;
}
struct uts_ns *uts_ns_root(void) {
  return &root_uts_ns;
}
struct ipc_ns *ipc_ns_root(void) {
  return &root_ipc_ns;
}
struct mnt_ns *mnt_ns_root(void) {
  return &root_mnt_ns;
}

struct pid_ns *pid_ns_get(struct pid_ns *ns) {
  if (ns == NULL)
    return NULL;
  __atomic_fetch_add(&ns->refs, 1, __ATOMIC_ACQ_REL);
  return ns;
}

void pid_ns_put(struct pid_ns *ns) {
  uint32_t refs;

  if (ns == NULL || ns == &root_pid_ns)
    return;
  refs = __atomic_fetch_sub(&ns->refs, 1, __ATOMIC_ACQ_REL);
  if (refs == 1) {
    if (ns->parent != NULL)
      pid_ns_put(ns->parent);
    kfree(ns);
  }
}

struct pid_ns *pid_ns_new(struct pid_ns *parent) {
  struct pid_ns *ns = kmalloc(sizeof(*ns));

  if (ns == NULL)
    return NULL;
  memset(ns, 0, sizeof(*ns));
  ns->id = alloc_ns_id();
  ns->refs = 1;
  ns->next_vpid = 1;
  ns->level = parent != NULL ? parent->level + 1 : 0;
  ns->parent = parent != NULL ? pid_ns_get(parent) : NULL;
  spinlock_init(&ns->lock, "pidns");
  return ns;
}

uint32_t pid_ns_alloc_pid(struct pid_ns *ns) {
  uint64_t flags;
  uint32_t pid;

  if (ns == NULL)
    return 0;
  flags = spin_lock_irqsave(&ns->lock);
  pid = ns->next_vpid++;
  if (ns->next_vpid == 0)
    ns->next_vpid = 1;
  spin_unlock_irqrestore(&ns->lock, flags);
  return pid;
}

bool pid_ns_is_ancestor(const struct pid_ns *ancestor,
                        const struct pid_ns *ns) {
  const struct pid_ns *cur = ns;

  while (cur != NULL) {
    if (cur == ancestor)
      return true;
    cur = cur->parent;
  }
  return false;
}

struct uts_ns *uts_ns_get(struct uts_ns *ns) {
  if (ns == NULL)
    return NULL;
  __atomic_fetch_add(&ns->refs, 1, __ATOMIC_ACQ_REL);
  return ns;
}

void uts_ns_put(struct uts_ns *ns) {
  uint32_t refs;

  if (ns == NULL || ns == &root_uts_ns)
    return;
  refs = __atomic_fetch_sub(&ns->refs, 1, __ATOMIC_ACQ_REL);
  if (refs == 1)
    kfree(ns);
}

struct uts_ns *uts_ns_copy(struct uts_ns *ns) {
  struct uts_ns *copy;
  uint64_t flags;

  if (ns == NULL)
    ns = &root_uts_ns;
  copy = kmalloc(sizeof(*copy));
  if (copy == NULL)
    return NULL;
  memset(copy, 0, sizeof(*copy));
  copy->id = alloc_ns_id();
  copy->refs = 1;
  spinlock_init(&copy->lock, "utsns");
  flags = spin_lock_irqsave(&ns->lock);
  memcpy(copy->hostname, ns->hostname, sizeof(copy->hostname));
  memcpy(copy->domainname, ns->domainname, sizeof(copy->domainname));
  spin_unlock_irqrestore(&ns->lock, flags);
  return copy;
}

int uts_ns_get_hostname(struct uts_ns *ns, char *buf, size_t size) {
  uint64_t flags;
  size_t len;

  if (ns == NULL || buf == NULL || size == 0)
    return -EINVAL;
  flags = spin_lock_irqsave(&ns->lock);
  len = strlen(ns->hostname);
  if (len + 1 > size) {
    spin_unlock_irqrestore(&ns->lock, flags);
    return -ENAMETOOLONG;
  }
  memcpy(buf, ns->hostname, len + 1);
  spin_unlock_irqrestore(&ns->lock, flags);
  return 0;
}

int uts_ns_set_hostname(struct uts_ns *ns, const char *buf, size_t size) {
  uint64_t flags;

  if (ns == NULL || buf == NULL || size == 0 || size >= sizeof(ns->hostname))
    return -EINVAL;
  flags = spin_lock_irqsave(&ns->lock);
  memcpy(ns->hostname, buf, size);
  ns->hostname[size] = '\0';
  spin_unlock_irqrestore(&ns->lock, flags);
  return 0;
}

int uts_ns_get_domainname(struct uts_ns *ns, char *buf, size_t size) {
  uint64_t flags;
  size_t len;

  if (ns == NULL || buf == NULL || size == 0)
    return -EINVAL;
  flags = spin_lock_irqsave(&ns->lock);
  len = strlen(ns->domainname);
  if (len + 1 > size) {
    spin_unlock_irqrestore(&ns->lock, flags);
    return -ENAMETOOLONG;
  }
  memcpy(buf, ns->domainname, len + 1);
  spin_unlock_irqrestore(&ns->lock, flags);
  return 0;
}

int uts_ns_set_domainname(struct uts_ns *ns, const char *buf, size_t size) {
  uint64_t flags;

  if (ns == NULL || buf == NULL || size >= sizeof(ns->domainname))
    return -EINVAL;
  flags = spin_lock_irqsave(&ns->lock);
  memcpy(ns->domainname, buf, size);
  ns->domainname[size] = '\0';
  spin_unlock_irqrestore(&ns->lock, flags);
  return 0;
}

struct ipc_ns *ipc_ns_get(struct ipc_ns *ns) {
  if (ns == NULL)
    return NULL;
  __atomic_fetch_add(&ns->refs, 1, __ATOMIC_ACQ_REL);
  return ns;
}

void ipc_ns_put(struct ipc_ns *ns) {
  uint32_t refs;

  if (ns == NULL || ns == &root_ipc_ns)
    return;
  refs = __atomic_fetch_sub(&ns->refs, 1, __ATOMIC_ACQ_REL);
  if (refs == 1)
    kfree(ns);
}

struct ipc_ns *ipc_ns_new(void) {
  struct ipc_ns *ns = kmalloc(sizeof(*ns));

  if (ns == NULL)
    return NULL;
  memset(ns, 0, sizeof(*ns));
  ns->id = alloc_ns_id();
  ns->refs = 1;
  spinlock_init(&ns->lock, "ipcns");
  return ns;
}

struct mnt_ns *mnt_ns_get(struct mnt_ns *ns) {
  if (ns == NULL)
    return NULL;
  __atomic_fetch_add(&ns->refs, 1, __ATOMIC_ACQ_REL);
  return ns;
}

static void mnt_ns_free_mounts(struct vfs_mount_entry *entry) {
  while (entry != NULL) {
    struct vfs_mount_entry *next = entry->next;
    kfree(entry);
    entry = next;
  }
}

void mnt_ns_put(struct mnt_ns *ns) {
  uint32_t refs;

  if (ns == NULL || ns == &root_mnt_ns)
    return;
  refs = __atomic_fetch_sub(&ns->refs, 1, __ATOMIC_ACQ_REL);
  if (refs == 1) {
    mnt_ns_free_mounts(ns->mounts);
    kfree(ns);
  }
}

struct mnt_ns *mnt_ns_copy(struct mnt_ns *ns) {
  struct mnt_ns *copy;
  struct vfs_mount_entry *entry;
  struct vfs_mount_entry **tail;
  uint64_t flags;

  if (ns == NULL)
    ns = &root_mnt_ns;
  copy = kmalloc(sizeof(*copy));
  if (copy == NULL)
    return NULL;
  memset(copy, 0, sizeof(*copy));
  copy->id = alloc_ns_id();
  copy->refs = 1;
  spinlock_init(&copy->lock, "mntns");
  tail = &copy->mounts;

  flags = spin_lock_irqsave(&ns->lock);
  for (entry = ns->mounts; entry != NULL; entry = entry->next) {
    struct vfs_mount_entry *ne = kmalloc(sizeof(*ne));
    if (ne == NULL) {
      spin_unlock_irqrestore(&ns->lock, flags);
      mnt_ns_free_mounts(copy->mounts);
      kfree(copy);
      return NULL;
    }
    memset(ne, 0, sizeof(*ne));
    ne->mountpoint = entry->mountpoint;
    ne->root = entry->root;
    memcpy(ne->path, entry->path, sizeof(ne->path));
    ne->next = NULL;
    *tail = ne;
    tail = &ne->next;
  }
  spin_unlock_irqrestore(&ns->lock, flags);
  return copy;
}

struct vfs_node *mnt_ns_resolve(struct mnt_ns *ns, struct vfs_node *node) {
  struct vfs_mount_entry *entry;
  uint64_t flags;
  struct vfs_node *root = NULL;

  if (ns == NULL || node == NULL)
    return node;
  flags = spin_lock_irqsave(&ns->lock);
  for (entry = ns->mounts; entry != NULL; entry = entry->next) {
    if (entry->mountpoint == node) {
      root = entry->root;
      break;
    }
  }
  spin_unlock_irqrestore(&ns->lock, flags);
  return root != NULL ? root : node;
}

int mnt_ns_add_mount(struct mnt_ns *ns, struct vfs_node *mountpoint,
                     struct vfs_node *root, const char *path) {
  struct vfs_mount_entry *entry;
  struct vfs_mount_entry *cur;
  uint64_t flags;
  size_t path_length;

  if (ns == NULL || mountpoint == NULL || root == NULL || path == NULL)
    return -EINVAL;

  entry = kmalloc(sizeof(*entry));
  if (entry == NULL)
    return -ENOMEM;
  memset(entry, 0, sizeof(*entry));
  entry->mountpoint = mountpoint;
  entry->root = root;
  path_length = strlen(path);
  if (path_length >= sizeof(entry->path))
    path_length = sizeof(entry->path) - 1;
  memcpy(entry->path, path, path_length);
  entry->path[path_length] = '\0';

  flags = spin_lock_irqsave(&ns->lock);
  for (cur = ns->mounts; cur != NULL; cur = cur->next) {
    if (cur->mountpoint == mountpoint) {
      cur->root = root;
      memcpy(cur->path, entry->path, sizeof(cur->path));
      spin_unlock_irqrestore(&ns->lock, flags);
      kfree(entry);
      return 0;
    }
  }
  entry->next = ns->mounts;
  ns->mounts = entry;
  spin_unlock_irqrestore(&ns->lock, flags);
  return 0;
}

static size_t append_text_local(char *buffer, size_t size, size_t used,
                                const char *text) {
  size_t length = strlen(text);

  if (buffer != NULL && used < size) {
    size_t room = size - used - 1;

    if (length > room)
      length = room;
    memcpy(buffer + used, text, length);
  }
  return used + strlen(text);
}

size_t mnt_ns_mounts_text(struct mnt_ns *ns, char *buffer, size_t size) {
  struct vfs_mount_entry *entry;
  uint64_t flags;
  size_t used = 0;

  if (buffer != NULL && size > 0)
    buffer[0] = '\0';
  if (ns == NULL)
    return 0;

  flags = spin_lock_irqsave(&ns->lock);
  for (entry = ns->mounts; entry != NULL; entry = entry->next) {
    const char *type = "unknown";
    const char *source = "none";
    const char *options = "rw";

    if (entry->root != NULL && entry->root->ops != NULL &&
        entry->root->ops->fs_type != NULL)
      type = entry->root->ops->fs_type;
    if (entry->root != NULL && entry->root->block != NULL)
      source = entry->root->block->name;
    if (entry->root != NULL && entry->root->read_only)
      options = "ro";
    used = append_text_local(buffer, size, used, source);
    used = append_text_local(buffer, size, used, " ");
    used = append_text_local(buffer, size, used, entry->path);
    used = append_text_local(buffer, size, used, " ");
    used = append_text_local(buffer, size, used, type);
    used = append_text_local(buffer, size, used, " ");
    used = append_text_local(buffer, size, used, options);
    used = append_text_local(buffer, size, used, " 0 0\n");
  }
  spin_unlock_irqrestore(&ns->lock, flags);

  if (buffer != NULL && size > 0) {
    size_t end = used < size ? used : size - 1;
    buffer[end] = '\0';
  }
  return used;
}
