/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

/*
 * debugfs: read-only kernel state for inspection.
 *
 * The filesystem is generated like procfs: directories and files have no
 * backing storage and their content is rendered on read. It is mounted at
 * /sys/kernel/debug and only exposes information that exists in the kernel
 * today. Missing counters are not invented; they are left as TODOs.
 */

#include <atto/ao.h>
#include <atto/block.h>
#include <atto/debugfs.h>
#include <atto/errno.h>
#include <atto/fault_inject.h>
#include <atto/net.h>
#include <atto/page_cache.h>
#include <atto/phys.h>
#include <atto/printk.h>
#include <atto/sched.h>
#include <atto/slab.h>
#include <atto/smp.h>
#include <atto/string.h>
#include <atto/trace.h>
#include <atto/vfs.h>
#include <atto/workqueue.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DEBUG_TEXT_SIZE 8192
#define DEBUG_MAX_TASKS 256
#define DEBUG_MAX_MODULES 64

struct debug_node {
  enum debugfs_kind kind;
};

struct text {
  char *data;
  size_t length;
  size_t capacity;
  bool failed;
};

static struct vfs_node *debug_root;
static const struct vfs_ops debug_ops;

static void text_init(struct text *text, char *buffer, size_t capacity) {
  text->data = buffer;
  text->length = 0;
  text->capacity = capacity;
  text->failed = false;
  if (capacity > 0) {
    buffer[0] = '\0';
  }
}

static void text_put(struct text *text, const char *value) {
  size_t length = strlen(value);
  size_t room;

  if (text->failed) {
    return;
  }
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
  char digits[21] = {0};
  size_t index = sizeof(digits) - 1;

  digits[index] = '\0';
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

static void text_u32(struct text *text, uint32_t value) {
  text_u64(text, (uint64_t)value);
}

static void text_kv_u64(struct text *text, const char *key, uint64_t value) {
  text_put(text, key);
  text_put(text, ": ");
  text_u64(text, value);
  text_put(text, "\n");
}

static void text_format_ipv4(struct text *text, uint32_t address) {
  unsigned int parts[4];
  size_t index;

  parts[0] = (unsigned int)(address & 0xffU);
  parts[1] = (unsigned int)((address >> 8) & 0xffU);
  parts[2] = (unsigned int)((address >> 16) & 0xffU);
  parts[3] = (unsigned int)((address >> 24) & 0xffU);
  for (index = 0; index < 4; index++) {
    if (index > 0) {
      text_put(text, ".");
    }
    text_u32(text, (uint32_t)parts[index]);
  }
}

static void text_hex_byte(struct text *text, uint8_t value) {
  static const char hex[] = "0123456789abcdef";
  char out[3];

  out[0] = hex[(value >> 4) & 0x0fU];
  out[1] = hex[value & 0x0fU];
  out[2] = '\0';
  text_put(text, out);
}

static void text_format_mac(struct text *text,
                            const uint8_t mac[NET_MAC_SIZE]) {
  size_t index;

  for (index = 0; index < NET_MAC_SIZE; index++) {
    if (index > 0) {
      text_put(text, ":");
    }
    text_hex_byte(text, mac[index]);
  }
}

static void render_locks(struct text *text) {
  struct sched_lock_stat stats[32];
  size_t count;
  size_t index;

  count = sched_lock_stats(stats, 32);
  text_put(text, "name acquisitions contentions\n");
  for (index = 0; index < count; index++) {
    text_put(text, "name=");
    text_put(text, stats[index].name != NULL ? stats[index].name : "?");
    text_put(text, " acquisitions=");
    text_u64(text, stats[index].acquisitions);
    text_put(text, " contentions=");
    text_u64(text, stats[index].contentions);
    text_put(text, "\n");
  }
}

static void render_memory(struct text *text, bool free_only) {
  struct phys_stats stats;

  phys_stats_get(&stats);
  if (free_only) {
    text_kv_u64(text, "MemFree", stats.free_bytes);
  } else {
    text_kv_u64(text, "MemTotal", stats.total_bytes);
  }
}

static void render_scheduler(struct text *text) {
  struct task_info *tasks;
  struct sched_cpu_stats cpu_stats[MAX_CPUS];
  size_t cpu_count;
  size_t count;
  size_t index;

  cpu_count = sched_cpu_stats(cpu_stats, MAX_CPUS);
  text_put(text, "cpu depth switches wakeups migrations\n");
  for (index = 0; index < cpu_count; index++) {
    text_put(text, "cpu=");
    text_u32(text, cpu_stats[index].cpu);
    text_put(text, " depth=");
    text_u32(text, cpu_stats[index].depth);
    text_put(text, " switches=");
    text_u64(text, cpu_stats[index].switches);
    text_put(text, " wakeups=");
    text_u64(text, cpu_stats[index].wakeups);
    text_put(text, " migrations=");
    text_u64(text, cpu_stats[index].migrations);
    text_put(text, "\n");
  }

  tasks = kmalloc(sizeof(*tasks) * DEBUG_MAX_TASKS);
  if (tasks == NULL) {
    text_put(text, "error: out of memory\n");
    return;
  }
  count = task_collect_info(tasks, DEBUG_MAX_TASKS);
  text_put(text, "pid name state ticks\n");
  for (index = 0; index < count; index++) {
    text_put(text, "pid=");
    text_u32(text, tasks[index].pid);
    text_put(text, " name=");
    text_put(text, tasks[index].name[0] != '\0' ? tasks[index].name : "?");
    text_put(text, " state=");
    text_put(text, task_state_name(tasks[index].state));
    text_put(text, " ticks=");
    text_u64(text, tasks[index].ticks);
    text_put(text, "\n");
  }
  kfree(tasks);
}

static void render_block(struct text *text) {
  struct block_device *device;

  text_put(text, "name sectors sector_size bytes read_only partition\n");
  for (device = block_first(); device != NULL; device = block_next(device)) {
    uint64_t bytes = device->sectors * (uint64_t)device->sector_size;

    text_put(text, "name=");
    text_put(text, device->name);
    text_put(text, " sectors=");
    text_u64(text, device->sectors);
    text_put(text, " sector_size=");
    text_u32(text, device->sector_size);
    text_put(text, " bytes=");
    text_u64(text, bytes);
    text_put(text, " read_only=");
    text_put(text, device->read_only ? "yes" : "no");
    text_put(text, " partition=");
    text_put(text, device->is_partition ? "yes" : "no");
    text_put(text, "\n");
  }
}

static void render_network(struct text *text) {
  struct net_device *device;

  text_put(text, "name up mac ipv4 ipv6_link_local ipv6_global\n");
  for (device = net_first(); device != NULL; device = net_next(device)) {
    char ipv6_local[64];
    char ipv6_global[64];

    net_ipv6_format(&device->ipv6_link_local, ipv6_local, sizeof(ipv6_local));
    net_ipv6_format(&device->ipv6_global, ipv6_global, sizeof(ipv6_global));

    text_put(text, "name=");
    text_put(text, device->name);
    text_put(text, " up=");
    text_put(text, device->up ? "yes" : "no");
    text_put(text, " mac=");
    text_format_mac(text, device->mac);
    text_put(text, " ipv4=");
    text_format_ipv4(text, device->ipv4);
    text_put(text, " ipv6_link_local=");
    text_put(text, ipv6_local);
    text_put(text, " ipv6_global=");
    text_put(text, ipv6_global);
    text_put(text, "\n");
  }
}

static void render_modules(struct text *text) {
  struct ao_module_info *modules;
  size_t count;
  size_t index;

  modules = kmalloc(sizeof(*modules) * DEBUG_MAX_MODULES);
  if (modules == NULL) {
    text_put(text, "error: out of memory\n");
    return;
  }
  count = ao_collect_info(modules, DEBUG_MAX_MODULES);
  text_put(text, "name version refcount\n");
  for (index = 0; index < count; index++) {
    text_put(text, "name=");
    text_put(text, modules[index].name[0] != '\0' ? modules[index].name : "?");
    text_put(text, " version=");
    text_u32(text, modules[index].version_major);
    text_put(text, ".");
    text_u32(text, modules[index].version_minor);
    text_put(text, ".");
    text_u32(text, modules[index].version_patch);
    text_put(text, " refcount=");
    text_u32(text, modules[index].refcount);
    text_put(text, "\n");
  }
  kfree(modules);
}

static void render_page_cache(struct text *text) {
  struct page_cache *cache = page_cache_kernel();
  struct page_cache_stats stats;

  if (cache == NULL) {
    text_put(text, "status: disabled\n");
    return;
  }
  page_cache_get_stats(cache, &stats);
  text_put(text, "status: enabled\n");
  text_kv_u64(text, "pages", page_cache_count(cache));
  text_kv_u64(text, "hits", stats.hits);
  text_kv_u64(text, "misses", stats.misses);
  text_kv_u64(text, "insertions", stats.insertions);
  text_kv_u64(text, "evictions", stats.evictions);
  text_kv_u64(text, "flushes", stats.flushes);
  text_kv_u64(text, "readahead", stats.readahead);
  text_kv_u64(text, "dirty", stats.dirty);
  text_kv_u64(text, "writebacks", stats.writebacks);
  text_kv_u64(text, "writeback_errors", stats.writeback_errors);
  text_kv_u64(text, "work_pending", workqueue_pending());
  text_kv_u64(text, "work_processed", workqueue_processed());
}

static void render_trace(struct text *text) {
  char buf[2048];
  size_t n = trace_dump(buf, sizeof(buf));
  if (n == 0) {
    text_put(text, "trace: disabled\n");
    return;
  }
  if (n >= sizeof(buf)) {
    n = sizeof(buf) - 1;
  }
  buf[n] = '\0';
  text_put(text, buf);
}

static void render_fault(struct text *text) {
  char buf[1024];
  size_t n = fault_inject_dump(buf, sizeof(buf));
  if (n == 0) {
    text_put(text, "fault_inject: disabled\n");
    return;
  }
  if (n >= sizeof(buf)) {
    n = sizeof(buf) - 1;
  }
  buf[n] = '\0';
  text_put(text, buf);
}

static int debug_render(struct debug_node *info, char *buffer,
                        size_t capacity) {
  struct text text;

  text_init(&text, buffer, capacity);
  switch (info->kind) {
  case DEBUGFS_MEMORY_FREE:
    render_memory(&text, true);
    break;
  case DEBUGFS_MEMORY_TOTAL:
    render_memory(&text, false);
    break;
  case DEBUGFS_SCHED_TASKS:
    render_scheduler(&text);
    break;
  case DEBUGFS_BLOCK_DEVICES:
    render_block(&text);
    break;
  case DEBUGFS_NETWORK_DEVICES:
    render_network(&text);
    break;
  case DEBUGFS_MODULES_LIST:
    render_modules(&text);
    break;
  case DEBUGFS_PAGE_CACHE_STATS:
    render_page_cache(&text);
    break;
  case DEBUGFS_LOCKS_STATE:
    render_locks(&text);
    break;
  case DEBUGFS_TRACE_EVENTS:
    render_trace(&text);
    break;
  case DEBUGFS_FAULT_STATUS:
    render_fault(&text);
    break;
  default:
    return -EISDIR;
  }
  return (int)text.length;
}

static struct vfs_node *debug_node_create(enum debugfs_kind kind,
                                          const char *name, size_t length) {
  struct debug_node *info;
  enum vfs_type type;
  struct vfs_node *node;

  info = kmalloc(sizeof(*info));
  if (info == NULL) {
    return NULL;
  }
  info->kind = kind;

  type = (kind == DEBUGFS_ROOT || kind == DEBUGFS_MEMORY_DIR ||
          kind == DEBUGFS_SCHEDULER_DIR || kind == DEBUGFS_BLOCK_DIR ||
          kind == DEBUGFS_NETWORK_DIR || kind == DEBUGFS_MODULES_DIR ||
          kind == DEBUGFS_PAGE_CACHE_DIR || kind == DEBUGFS_LOCKS_DIR ||
          kind == DEBUGFS_TRACE_DIR || kind == DEBUGFS_FAULT_DIR)
             ? VFS_DIR
             : VFS_FILE;

  node = vfs_alloc_node(type, &debug_ops, info);
  if (node == NULL) {
    kfree(info);
    return NULL;
  }
  if (length >= sizeof(node->name)) {
    length = sizeof(node->name) - 1;
  }
  memcpy(node->name, name, length);
  node->name[length] = '\0';
  node->mode = type == VFS_DIR ? 0555 : 0444;
  node->uid = 0;
  node->gid = 0;
  node->read_only = true;
  return node;
}

static struct vfs_node *debug_cached(struct vfs_node *dir, const char *name,
                                     size_t length) {
  struct vfs_node *child;

  for (child = dir->children; child != NULL; child = child->next) {
    if (strlen(child->name) == length &&
        memcmp(child->name, name, length) == 0) {
      return child;
    }
  }
  return NULL;
}

static struct vfs_node *debug_lookup(struct vfs_node *dir, const char *name,
                                     size_t length) {
  struct debug_node *info = dir->private_data;
  struct vfs_node *cached;
  int kind;

  if (info == NULL) {
    return NULL;
  }
  cached = debug_cached(dir, name, length);
  if (cached != NULL) {
    return cached;
  }

  kind = debugfs_lookup_kind(info->kind, name, length);
  if (kind < 0) {
    return NULL;
  }

  {
    struct vfs_node *node =
        debug_node_create((enum debugfs_kind)kind, name, length);

    if (node == NULL) {
      return NULL;
    }
    node->parent = dir;
    node->next = dir->children;
    dir->children = node;
    return node;
  }
}

static int debug_read(struct vfs_node *node, void *buffer, size_t size,
                      size_t offset) {
  struct debug_node *info = node->private_data;
  char *text;
  int length;

  if (info == NULL || node->type != VFS_FILE) {
    return -EISDIR;
  }
  if (size == 0) {
    return 0;
  }

  text = kmalloc(DEBUG_TEXT_SIZE);
  if (text == NULL) {
    return -ENOMEM;
  }
  length = debug_render(info, text, DEBUG_TEXT_SIZE);
  if (length < 0) {
    kfree(text);
    return length;
  }
  if (offset >= (size_t)length) {
    kfree(text);
    return 0;
  }
  if (size > (size_t)length - offset) {
    size = (size_t)length - offset;
  }
  memcpy(buffer, text + offset, size);
  kfree(text);
  return (int)size;
}

static int debug_readdir(struct vfs_node *dir, size_t index, char *name,
                         size_t name_size, enum vfs_type *type) {
  struct debug_node *info = dir->private_data;
  const char *entry = NULL;
  enum vfs_type entry_type = VFS_DIR;

  if (info == NULL || name == NULL || type == NULL) {
    return -ENOENT;
  }

  switch (info->kind) {
  case DEBUGFS_ROOT:
    switch (index) {
    case 0:
      entry = "memory";
      break;
    case 1:
      entry = "scheduler";
      break;
    case 2:
      entry = "block";
      break;
    case 3:
      entry = "network";
      break;
    case 4:
      entry = "modules";
      break;
    case 5:
      entry = "page-cache";
      break;
    case 6:
      entry = "locks";
      break;
    case 7:
      entry = "trace";
      break;
    case 8:
      entry = "fault";
      break;
    default:
      return -ENOENT;
    }
    entry_type = VFS_DIR;
    break;
  case DEBUGFS_MEMORY_DIR:
    if (index == 0) {
      entry = "free";
      entry_type = VFS_FILE;
    } else if (index == 1) {
      entry = "total";
      entry_type = VFS_FILE;
    } else {
      return -ENOENT;
    }
    break;
  case DEBUGFS_SCHEDULER_DIR:
    if (index == 0) {
      entry = "tasks";
      entry_type = VFS_FILE;
    } else {
      return -ENOENT;
    }
    break;
  case DEBUGFS_BLOCK_DIR:
    if (index == 0) {
      entry = "devices";
      entry_type = VFS_FILE;
    } else {
      return -ENOENT;
    }
    break;
  case DEBUGFS_NETWORK_DIR:
    if (index == 0) {
      entry = "devices";
      entry_type = VFS_FILE;
    } else {
      return -ENOENT;
    }
    break;
  case DEBUGFS_MODULES_DIR:
    if (index == 0) {
      entry = "list";
      entry_type = VFS_FILE;
    } else {
      return -ENOENT;
    }
    break;
  case DEBUGFS_PAGE_CACHE_DIR:
    if (index == 0) {
      entry = "stats";
      entry_type = VFS_FILE;
    } else {
      return -ENOENT;
    }
    break;
  case DEBUGFS_LOCKS_DIR:
    if (index == 0) {
      entry = "state";
      entry_type = VFS_FILE;
    } else {
      return -ENOENT;
    }
    break;
  case DEBUGFS_TRACE_DIR:
    if (index == 0) {
      entry = "events";
      entry_type = VFS_FILE;
    } else {
      return -ENOENT;
    }
    break;
  case DEBUGFS_FAULT_DIR:
    if (index == 0) {
      entry = "inject";
      entry_type = VFS_FILE;
    } else {
      return -ENOENT;
    }
    break;
  default:
    return -ENOENT;
  }

  if (strlen(entry) + 1 > name_size) {
    return -ENAMETOOLONG;
  }
  memcpy(name, entry, strlen(entry) + 1);
  *type = entry_type;
  return 0;
}

static bool debug_stat(struct vfs_node *node, struct atto_stat *result) {
  result->size = 0;
  result->mode = node->mode;
  result->uid = node->uid;
  result->gid = node->gid;
  result->type = node->type == VFS_DIR ? ATTO_STAT_DIR : ATTO_STAT_FILE;
  result->pad = 0;
  return true;
}

static void debug_destroy(struct vfs_node *node) {
  if (node->private_data != NULL) {
    kfree(node->private_data);
    node->private_data = NULL;
  }
}

static const struct vfs_ops debug_ops = {
    .fs_type = "debugfs",
    .lookup = debug_lookup,
    .read = debug_read,
    .stat = debug_stat,
    .destroy = debug_destroy,
    .readdir = debug_readdir,
};

bool debugfs_mount(const char *path) {
  struct vfs_node *root;

  if (path == NULL) {
    return false;
  }
  if (debug_root != NULL) {
    return false;
  }

  root = debug_node_create(DEBUGFS_ROOT, "debug", 5);
  if (root == NULL) {
    return false;
  }
  root->parent = root;
  if (!vfs_mount(path, root)) {
    vfs_free_node(root);
    return false;
  }
  debug_root = root;
  printk("atto: debugfs mounted at %s\n", path);
  return true;
}
