/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/capability.h>
#include <atto/errno.h>
#include <atto/spinlock.h>
#include <atto/string.h>

#define FILE_CAP_MAX 16
#define FILE_CAP_PATH_MAX 128

struct file_cap_entry {
  bool used;
  char path[FILE_CAP_PATH_MAX];
  struct atto_file_cap cap;
};

static struct file_cap_entry file_caps[FILE_CAP_MAX];
static struct spinlock file_caps_lock = SPINLOCK_INIT("fcaps");

int cap_file_set(const char *path, const struct atto_file_cap *cap) {
  uint64_t flags;
  size_t index;
  size_t free_slot = FILE_CAP_MAX;

  if (path == NULL || cap == NULL)
    return -EINVAL;
  if (strlen(path) >= FILE_CAP_PATH_MAX)
    return -ENAMETOOLONG;

  flags = spin_lock_irqsave(&file_caps_lock);
  for (index = 0; index < FILE_CAP_MAX; index++) {
    if (file_caps[index].used && strcmp(file_caps[index].path, path) == 0) {
      file_caps[index].cap = *cap;
      spin_unlock_irqrestore(&file_caps_lock, flags);
      return 0;
    }
    if (!file_caps[index].used && free_slot == FILE_CAP_MAX)
      free_slot = index;
  }

  if (free_slot == FILE_CAP_MAX) {
    spin_unlock_irqrestore(&file_caps_lock, flags);
    return -ENOSPC;
  }

  file_caps[free_slot].used = true;
  {
    size_t i = 0;
    while (path[i] != '\0' && i + 1 < FILE_CAP_PATH_MAX) {
      file_caps[free_slot].path[i] = path[i];
      i++;
    }
    file_caps[free_slot].path[i] = '\0';
  }
  file_caps[free_slot].cap = *cap;
  spin_unlock_irqrestore(&file_caps_lock, flags);
  return 0;
}

bool cap_file_get(const char *path, struct atto_file_cap *cap) {
  uint64_t flags;
  size_t index;

  if (path == NULL || cap == NULL)
    return false;

  flags = spin_lock_irqsave(&file_caps_lock);
  for (index = 0; index < FILE_CAP_MAX; index++) {
    if (file_caps[index].used && strcmp(file_caps[index].path, path) == 0) {
      *cap = file_caps[index].cap;
      spin_unlock_irqrestore(&file_caps_lock, flags);
      return true;
    }
  }
  spin_unlock_irqrestore(&file_caps_lock, flags);
  return false;
}

int cap_file_clear(const char *path) {
  uint64_t flags;
  size_t index;

  if (path == NULL)
    return -EINVAL;

  flags = spin_lock_irqsave(&file_caps_lock);
  for (index = 0; index < FILE_CAP_MAX; index++) {
    if (file_caps[index].used && strcmp(file_caps[index].path, path) == 0) {
      file_caps[index].used = false;
      file_caps[index].path[0] = '\0';
      memset(&file_caps[index].cap, 0, sizeof(file_caps[index].cap));
      spin_unlock_irqrestore(&file_caps_lock, flags);
      return 0;
    }
  }
  spin_unlock_irqrestore(&file_caps_lock, flags);
  return -ENOENT;
}

void cap_apply_exec(const struct atto_file_cap *file_cap,
                    uint64_t old_permitted, uint64_t old_inheritable,
                    uint64_t *new_effective, uint64_t *new_permitted,
                    uint64_t *new_inheritable) {
  uint64_t bounding = atto_cap_bounding_set();

  if (new_effective == NULL || new_permitted == NULL || new_inheritable == NULL)
    return;

  /*
   * No file capability metadata: preserve the process sets. This keeps the
   * existing root behavior (full caps) and leaves non-root processes unchanged
   * until a file capability side-table entry is installed.
   */
  if (file_cap == NULL) {
    *new_permitted = old_permitted & bounding;
    *new_inheritable = old_inheritable & bounding;
    *new_effective = *new_permitted;
    return;
  }

  *new_permitted = (file_cap->permitted & bounding) |
                   (old_inheritable & file_cap->inheritable);
  *new_permitted &= bounding;
  *new_inheritable = old_inheritable & bounding;
  if (file_cap->effective)
    *new_effective = *new_permitted;
  else
    *new_effective = 0;
}
