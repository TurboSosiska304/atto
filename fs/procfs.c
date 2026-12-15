/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

/*
 * procfs: generated process and memory information.
 *
 * The filesystem has no storage. Directories generate entries in readdir and
 * files generate their text in read, so the content always reflects the
 * current kernel state. Entries are cached as VFS nodes, and a cached pid
 * directory is dropped when its process disappears.
 *
 * The task structure does not keep argv, so /proc/<pid>/cmdline reports the
 * exec name rather than the original command line. This is a documented
 * limitation, not an accident.
 */

#include <atto/errno.h>
#include <atto/page_cache.h>
#include <atto/phys.h>
#include <atto/printk.h>
#include <atto/procfs.h>
#include <atto/sched.h>
#include <atto/slab.h>
#include <atto/string.h>
#include <atto/vfs.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PROC_TEXT_SIZE 2048
#define PROC_MAX_TASKS 256

enum proc_kind {
  PROC_ROOT,
  PROC_PID_DIR,
  PROC_NS_DIR,
  PROC_STATUS,
  PROC_CMDLINE,
  PROC_MEMINFO,
  PROC_MOUNTS,
  PROC_PAGECACHE,
  PROC_NS_PID,
  PROC_NS_MNT,
  PROC_NS_UTS,
  PROC_NS_IPC,
};

struct proc_node {
  enum proc_kind kind;
  uint32_t pid;
};

struct text {
  char *data;
  size_t length;
  size_t capacity;
  bool failed;
};

static const struct vfs_ops proc_ops;

static void text_init(struct text *text, char *buffer, size_t capacity) {
  text->data = buffer;
  text->length = 0;
  text->capacity = capacity;
  text->failed = false;
  if (capacity > 0)
    buffer[0] = '\0';
}

static void text_put(struct text *text, const char *value) {
  size_t length = strlen(value);
  size_t room;

  if (text->failed)
    return;
  if (text->length >= text->capacity) {
    text->failed = true;
    return;
  }
  room = text->capacity - text->length - 1;
  if (length > room) {
    length = room;
    text->failed = true;
  }
  memcpy(text->data + text->length, value, length);
  text->length += length;
  text->data[text->length] = '\0';
}

static void text_u64(struct text *text, uint64_t value) {
  char digits[21];
  size_t index = sizeof(digits) - 1;

  memset(digits, 0, sizeof(digits));
  if (value == 0) {
    text_put(text, "0");
    return;
  }
  while (value > 0 && index > 0) {
    digits[--index] = (char)('0' + (value % 10));
    value /= 10;
  }
  text_put(text, digits + index);
}

static void text_kv(struct text *text, const char *key, uint64_t value) {
  text_put(text, key);
  text_put(text, ":\t");
  text_u64(text, value);
  text_put(text, "\n");
}

static int proc_render(struct proc_node *info, char *buffer, size_t capacity) {
  struct text text;

  text_init(&text, buffer, capacity);
  switch (info->kind) {
  case PROC_STATUS: {
    struct task_info task;

    if (!task_info_by_pid(info->pid, &task))
      return -ENOENT;
    text_put(&text, "Name:\t");
    text_put(&text, task.name[0] != '\0' ? task.name : "?");
    text_put(&text, "\nState:\t");
    text_put(&text, task_state_name(task.state));
    text_put(&text, "\n");
    text_kv(&text, "Tgid", task.pid);
    text_kv(&text, "Pid", task.pid);
    text_kv(&text, "PPid", task.ppid);
    text_kv(&text, "Uid", task.uid);
    text_kv(&text, "Gid", task.gid);
    text_kv(&text, "Threads", 1);
    text_kv(&text, "KernelThread", task.is_user ? 0 : 1);
    text_kv(&text, "NSpid", task.ns_pid);
    text_kv(&text, "NSmnt", task.ns_mnt);
    text_kv(&text, "NSuts", task.ns_uts);
    text_kv(&text, "NSipc", task.ns_ipc);
    break;
  }
  case PROC_CMDLINE: {
    struct task_info task;

    if (!task_info_by_pid(info->pid, &task))
      return -ENOENT;
    text_put(&text, task.name[0] != '\0' ? task.name : "?");
    text_put(&text, "\n");
    break;
  }
  case PROC_MEMINFO: {
    struct phys_stats stats;

    phys_stats_get(&stats);
    text_kv(&text, "MemTotal", stats.total_bytes / 1024);
    text_kv(&text, "MemFree", stats.free_bytes / 1024);
    text_kv(&text, "MemAvailable", stats.free_bytes / 1024);
    break;
  }
  case PROC_MOUNTS:
    (void)vfs_mounts_text(buffer, capacity);
    text.length = strlen(buffer);
    text.capacity = capacity;
    break;
  case PROC_PAGECACHE: {
    struct page_cache *cache = page_cache_kernel();
    struct page_cache_stats stats;

    if (cache == NULL) {
      text_put(&text, "enabled: 0\n");
      break;
    }
    page_cache_get_stats(cache, &stats);
    text_put(&text, "enabled: 1\n");
    text_kv(&text, "Pages", page_cache_count(cache));
    text_kv(&text, "Hits", stats.hits);
    text_kv(&text, "Misses", stats.misses);
    text_kv(&text, "Insertions", stats.insertions);
    text_kv(&text, "Evictions", stats.evictions);
    text_kv(&text, "Flushes", stats.flushes);
    text_kv(&text, "Readahead", stats.readahead);
    text_kv(&text, "Dirty", stats.dirty);
    text_kv(&text, "Writebacks", stats.writebacks);
    text_kv(&text, "WritebackErrors", stats.writeback_errors);
    break;
  }
  case PROC_NS_PID:
  case PROC_NS_MNT:
  case PROC_NS_UTS:
  case PROC_NS_IPC: {
    struct task_info task;
    uint32_t id = 0;
    const char *label = "ns";

    if (!task_info_by_pid(info->pid, &task))
      return -ENOENT;
    if (info->kind == PROC_NS_PID) {
      label = "pid";
      id = task.ns_pid;
    }
    if (info->kind == PROC_NS_MNT) {
      label = "mnt";
      id = task.ns_mnt;
    }
    if (info->kind == PROC_NS_UTS) {
      label = "uts";
      id = task.ns_uts;
    }
    if (info->kind == PROC_NS_IPC) {
      label = "ipc";
      id = task.ns_ipc;
    }
    text_put(&text, label);
    text_put(&text, ":[");
    text_u64(&text, id);
    text_put(&text, "]\n");
    break;
  }
  default:
    return -EISDIR;
  }
  return (int)text.length;
}

static const char *pid_name(uint32_t pid, char *buffer, size_t size) {
  char digits[11];
  size_t index = sizeof(digits) - 1;

  digits[index] = '\0';
  if (pid == 0) {
    if (size > 1) {
      buffer[0] = '0';
      buffer[1] = '\0';
    }
    return buffer;
  }
  while (pid > 0 && index > 0) {
    digits[--index] = (char)('0' + (pid % 10));
    pid /= 10;
  }
  if (strlen(digits + index) + 1 > size)
    return NULL;
  memcpy(buffer, digits + index, strlen(digits + index) + 1);
  return buffer;
}

static bool parse_pid(const char *name, size_t length, uint32_t *pid) {
  uint64_t value = 0;
  size_t index;

  if (length == 0 || length > 10)
    return false;
  for (index = 0; index < length; index++) {
    if (name[index] < '0' || name[index] > '9')
      return false;
    value = value * 10 + (uint64_t)(name[index] - '0');
    if (value > UINT32_MAX)
      return false;
  }
  *pid = (uint32_t)value;
  return true;
}

static struct vfs_node *proc_node_create(enum proc_kind kind, uint32_t pid,
                                         const char *name, size_t length) {
  struct proc_node *info;
  enum vfs_type type =
      kind == PROC_ROOT || kind == PROC_PID_DIR ? VFS_DIR : VFS_FILE;
  struct vfs_node *node;

  info = kmalloc(sizeof(*info));
  if (info == NULL)
    return NULL;
  info->kind = kind;
  info->pid = pid;

  node = vfs_alloc_node(type, &proc_ops, info);
  if (node == NULL) {
    kfree(info);
    return NULL;
  }
  if (length >= sizeof(node->name))
    length = sizeof(node->name) - 1;
  memcpy(node->name, name, length);
  node->name[length] = '\0';
  node->mode = type == VFS_DIR ? 0555 : 0444;
  node->uid = 0;
  node->gid = 0;
  node->read_only = true;
  return node;
}

static struct vfs_node *proc_cached(struct vfs_node *dir, const char *name,
                                    size_t length) {
  struct vfs_node *child;

  for (child = dir->children; child != NULL; child = child->next) {
    if (strlen(child->name) == length && memcmp(child->name, name, length) == 0)
      return child;
  }
  return NULL;
}

static void proc_unlink_cached(struct vfs_node *dir, struct vfs_node *node) {
  struct vfs_node **link = &dir->children;

  while (*link != NULL) {
    if (*link == node) {
      *link = node->next;
      vfs_free_node(node);
      return;
    }
    link = &(*link)->next;
  }
}

static bool proc_task_exists(uint32_t pid) {
  struct task_info task;

  return task_info_by_pid(pid, &task);
}

static struct vfs_node *proc_lookup(struct vfs_node *dir, const char *name,
                                    size_t length) {
  struct proc_node *info = dir->private_data;
  struct vfs_node *cached;
  struct vfs_node *node;
  char buffer[16];
  uint32_t pid;

  if (info == NULL)
    return NULL;
  cached = proc_cached(dir, name, length);
  if (cached != NULL) {
    struct proc_node *child_info = cached->private_data;

    if (child_info != NULL && child_info->kind == PROC_PID_DIR &&
        !proc_task_exists(child_info->pid)) {
      proc_unlink_cached(dir, cached);
    } else {
      return cached;
    }
  }

  switch (info->kind) {
  case PROC_ROOT:
    if (length == 4 && memcmp(name, "self", 4) == 0) {
      pid = task_current_pid();
      if (!proc_task_exists(pid))
        return NULL;
      if (pid_name(pid, buffer, sizeof(buffer)) == NULL)
        return NULL;
      node = proc_node_create(PROC_PID_DIR, pid, buffer, strlen(buffer));
    } else if (length == 7 && memcmp(name, "meminfo", 7) == 0) {
      node = proc_node_create(PROC_MEMINFO, 0, name, length);
    } else if (length == 6 && memcmp(name, "mounts", 6) == 0) {
      node = proc_node_create(PROC_MOUNTS, 0, name, length);
    } else if (length == 9 && memcmp(name, "pagecache", 9) == 0) {
      node = proc_node_create(PROC_PAGECACHE, 0, name, length);
    } else if (parse_pid(name, length, &pid) && proc_task_exists(pid)) {
      if (pid_name(pid, buffer, sizeof(buffer)) == NULL)
        return NULL;
      node = proc_node_create(PROC_PID_DIR, pid, buffer, strlen(buffer));
    } else {
      return NULL;
    }
    break;
  case PROC_PID_DIR:
    if (length == 6 && memcmp(name, "status", 6) == 0)
      node = proc_node_create(PROC_STATUS, info->pid, name, length);
    else if (length == 7 && memcmp(name, "cmdline", 7) == 0)
      node = proc_node_create(PROC_CMDLINE, info->pid, name, length);
    else if (length == 2 && memcmp(name, "ns", 2) == 0)
      node = proc_node_create(PROC_NS_DIR, info->pid, name, length);
    else
      return NULL;
    break;
  case PROC_NS_DIR:
    if (length == 3 && memcmp(name, "pid", 3) == 0)
      node = proc_node_create(PROC_NS_PID, info->pid, name, length);
    else if (length == 3 && memcmp(name, "mnt", 3) == 0)
      node = proc_node_create(PROC_NS_MNT, info->pid, name, length);
    else if (length == 3 && memcmp(name, "uts", 3) == 0)
      node = proc_node_create(PROC_NS_UTS, info->pid, name, length);
    else if (length == 3 && memcmp(name, "ipc", 3) == 0)
      node = proc_node_create(PROC_NS_IPC, info->pid, name, length);
    else
      return NULL;
    break;
  default:
    return NULL;
  }

  if (node == NULL)
    return NULL;
  node->parent = dir;
  node->next = dir->children;
  dir->children = node;
  return node;
}

static int proc_read(struct vfs_node *node, void *buffer, size_t size,
                     size_t offset) {
  struct proc_node *info = node->private_data;
  char *text;
  int length;

  if (info == NULL || node->type != VFS_FILE)
    return -EISDIR;
  if (size == 0)
    return 0;

  text = kmalloc(PROC_TEXT_SIZE);
  if (text == NULL)
    return -ENOMEM;
  length = proc_render(info, text, PROC_TEXT_SIZE);
  if (length < 0) {
    kfree(text);
    return length;
  }
  if (offset >= (size_t)length) {
    kfree(text);
    return 0;
  }
  if (size > (size_t)length - offset)
    size = (size_t)length - offset;
  memcpy(buffer, text + offset, size);
  kfree(text);
  return (int)size;
}

static int proc_readdir(struct vfs_node *dir, size_t index, char *name,
                        size_t name_size, enum vfs_type *type) {
  struct proc_node *info = dir->private_data;
  struct task_info tasks[PROC_MAX_TASKS];
  size_t count;

  if (info == NULL || name == NULL || type == NULL)
    return -ENOENT;

  switch (info->kind) {
  case PROC_ROOT:
    if (index == 0) {
      memcpy(name, "self", 5);
      *type = VFS_DIR;
      return 0;
    }
    if (index == 1) {
      memcpy(name, "meminfo", 8);
      *type = VFS_FILE;
      return 0;
    }
    if (index == 2) {
      memcpy(name, "mounts", 7);
      *type = VFS_FILE;
      return 0;
    }
    if (index == 3) {
      memcpy(name, "pagecache", 10);
      *type = VFS_FILE;
      return 0;
    }
    count = task_collect_info(tasks, PROC_MAX_TASKS);
    if (index - 4 >= count)
      return -ENOENT;
    if (pid_name(tasks[index - 4].pid, name, name_size) == NULL)
      return -ENOENT;
    *type = VFS_DIR;
    return 0;
  case PROC_PID_DIR:
    if (index == 0) {
      memcpy(name, "status", 7);
      *type = VFS_FILE;
      return 0;
    }
    if (index == 1) {
      memcpy(name, "cmdline", 8);
      *type = VFS_FILE;
      return 0;
    }
    if (index == 2) {
      memcpy(name, "ns", 3);
      *type = VFS_DIR;
      return 0;
    }
    return -ENOENT;
  case PROC_NS_DIR:
    if (index == 0) {
      memcpy(name, "pid", 4);
      *type = VFS_FILE;
      return 0;
    }
    if (index == 1) {
      memcpy(name, "mnt", 4);
      *type = VFS_FILE;
      return 0;
    }
    if (index == 2) {
      memcpy(name, "uts", 4);
      *type = VFS_FILE;
      return 0;
    }
    if (index == 3) {
      memcpy(name, "ipc", 4);
      *type = VFS_FILE;
      return 0;
    }
    return -ENOENT;
  default:
    return -ENOENT;
  }
}

static bool proc_stat(struct vfs_node *node, struct atto_stat *result) {
  result->size = 0;
  result->mode = node->mode;
  result->uid = node->uid;
  result->gid = node->gid;
  result->type = node->type == VFS_DIR ? ATTO_STAT_DIR : ATTO_STAT_FILE;
  result->pad = 0;
  return true;
}

static void proc_destroy(struct vfs_node *node) {
  if (node->private_data != NULL) {
    kfree(node->private_data);
    node->private_data = NULL;
  }
}

static const struct vfs_ops proc_ops = {
    .fs_type = "proc",
    .lookup = proc_lookup,
    .read = proc_read,
    .stat = proc_stat,
    .destroy = proc_destroy,
    .readdir = proc_readdir,
};

int procfs_ns_kind(struct vfs_node *node, uint32_t *pid_out) {
  struct proc_node *info;

  if (node == NULL || node->ops != &proc_ops)
    return -1;
  info = node->private_data;
  if (info == NULL)
    return -1;
  if (pid_out != NULL)
    *pid_out = info->pid;
  switch (info->kind) {
  case PROC_NS_PID:
    return 0;
  case PROC_NS_MNT:
    return 1;
  case PROC_NS_UTS:
    return 2;
  case PROC_NS_IPC:
    return 3;
  default:
    return -1;
  }
}

bool procfs_mount(const char *path) {
  struct vfs_node *root;

  if (path == NULL)
    return false;

  root = proc_node_create(PROC_ROOT, 0, "/", 1);
  if (root == NULL)
    return false;
  root->parent = root;
  if (!vfs_mount(path, root)) {
    vfs_free_node(root);
    return false;
  }
  printk("atto: procfs mounted at %s\n", path);
  return true;
}
