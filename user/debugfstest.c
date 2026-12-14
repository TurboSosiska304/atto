/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

/* Check the generated debugfs: mount, readable files, expected keys. */

#include "libc/atto.h"

struct dirent64_small {
  uint64_t ino;
  int64_t off;
  uint16_t reclen;
  uint8_t type;
  char name[];
};

static void print(const char *text) {
  write(1, text, strlen(text));
}

static void fail(const char *text) {
  print(text);
  exit(1);
}

static int read_file(const char *path, char *buffer, size_t size) {
  int fd = open(path, O_RDONLY);
  long count;
  size_t used = 0;

  if (fd < 0) {
    print("debugfstest: open failed: ");
    print(path);
    print("\n");
    return -1;
  }
  while (used + 1 < size) {
    count = read(fd, buffer + used, size - used - 1);
    if (count < 0) {
      print("debugfstest: read failed: ");
      print(path);
      print("\n");
      close(fd);
      return -1;
    }
    if (count == 0) {
      break;
    }
    used += (size_t)count;
  }
  close(fd);
  buffer[used] = '\0';
  return (int)used;
}

static int contains(const char *haystack, const char *needle) {
  size_t length = strlen(needle);
  size_t index;

  for (index = 0; haystack[index] != '\0'; index++) {
    if (strncmp(haystack + index, needle, length) == 0) {
      return 1;
    }
  }
  return 0;
}

static void check_file(const char *path, const char *key0, const char *key1) {
  char buffer[4096];

  if (read_file(path, buffer, sizeof(buffer)) <= 0) {
    print("debugfstest: cannot read ");
    print(path);
    print("\n");
    exit(1);
  }
  if (key0 != NULL && !contains(buffer, key0)) {
    print("debugfstest: missing key in ");
    print(path);
    print("\n");
    exit(1);
  }
  if (key1 != NULL && !contains(buffer, key1)) {
    print("debugfstest: missing key in ");
    print(path);
    print("\n");
    exit(1);
  }
}

static void check_dir_has(const char *path, const char *name) {
  char buffer[512];
  int fd;
  long count;
  int found = 0;

  fd = open(path, O_RDONLY);
  if (fd < 0) {
    print("debugfstest: cannot open dir ");
    print(path);
    print("\n");
    exit(1);
  }
  for (;;) {
    struct dirent64_small *entry;
    size_t offset = 0;

    count = getdents64(fd, buffer, sizeof(buffer));
    if (count < 0) {
      close(fd);
      fail("debugfstest: getdents64 failed\n");
    }
    if (count == 0) {
      break;
    }
    while (offset < (size_t)count) {
      entry = (struct dirent64_small *)(buffer + offset);
      if (entry->reclen == 0) {
        break;
      }
      if (strcmp(entry->name, name) == 0) {
        found = 1;
      }
      offset += entry->reclen;
    }
  }
  close(fd);
  if (!found) {
    print("debugfstest: missing entry ");
    print(name);
    print(" in ");
    print(path);
    print("\n");
    exit(1);
  }
}

int main(int argc, char **argv, char **envp) {
  (void)argc;
  (void)argv;
  (void)envp;

  check_dir_has("/sys/kernel/debug", "memory");
  check_dir_has("/sys/kernel/debug", "scheduler");
  check_dir_has("/sys/kernel/debug", "block");
  check_dir_has("/sys/kernel/debug", "network");
  check_dir_has("/sys/kernel/debug", "modules");
  check_dir_has("/sys/kernel/debug", "page-cache");
  check_dir_has("/sys/kernel/debug", "trace");
  check_dir_has("/sys/kernel/debug", "fault");

  check_file("/sys/kernel/debug/memory/free", "MemFree:", NULL);
  print("debugfs memory free ok\n");
  check_file("/sys/kernel/debug/memory/total", "MemTotal:", NULL);
  print("debugfs memory total ok\n");

  check_file("/sys/kernel/debug/scheduler/tasks", "pid=", "state=");
  print("debugfs scheduler tasks ok\n");

  check_file("/sys/kernel/debug/block/devices", "name", "read_only");
  print("debugfs block devices ok\n");

  check_file("/sys/kernel/debug/network/devices", "name", "mac");
  print("debugfs network devices ok\n");

  check_file("/sys/kernel/debug/modules/list", "name", "refcount");
  print("debugfs modules list ok\n");

  check_file("/sys/kernel/debug/page-cache/stats", "status:", "hits");
  print("debugfs page-cache stats ok\n");

  check_file("/sys/kernel/debug/trace/events", "trace", NULL);
  print("debugfs trace events ok\n");
  check_file("/sys/kernel/debug/fault/inject", "point", "kmalloc");
  print("debugfs fault inject ok\n");

  print("debugfstest: all ok\n");
  return 0;
}
