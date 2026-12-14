/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

/* Check the generated procfs: text files, per-process entries, readdir. */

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
    print("proctest: open failed\n");
    return -1;
  }
  while (used + 1 < size) {
    count = read(fd, buffer + used, size - used - 1);
    if (count < 0) {
      print("proctest: read failed\n");
      close(fd);
      return -1;
    }
    if (count == 0)
      break;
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
    if (strncmp(haystack + index, needle, length) == 0)
      return 1;
  }
  return 0;
}

int main(int argc, char **argv, char **envp) {
  char buffer[2048];
  char names[2048];
  size_t names_length = 0;
  int fd;
  long count;
  int saw_self = 0;
  int saw_meminfo = 0;
  int saw_mounts = 0;
  int saw_pid = 0;

  (void)argc;
  (void)argv;
  (void)envp;

  if (read_file("/proc/meminfo", buffer, sizeof(buffer)) <= 0)
    fail("proctest: cannot read /proc/meminfo\n");
  if (!contains(buffer, "MemTotal:") || !contains(buffer, "MemFree:"))
    fail("proctest: /proc/meminfo content wrong\n");
  print("proc meminfo ok\n");

  if (read_file("/proc/mounts", buffer, sizeof(buffer)) <= 0)
    fail("proctest: cannot read /proc/mounts\n");
  if (!contains(buffer, "/proc proc") || !contains(buffer, "ro"))
    fail("proctest: /proc/mounts content wrong\n");
  print("proc mounts ok\n");

  if (read_file("/proc/pagecache", buffer, sizeof(buffer)) <= 0)
    fail("proctest: cannot read /proc/pagecache\n");
  if (!contains(buffer, "enabled:") || !contains(buffer, "Hits:"))
    fail("proctest: /proc/pagecache content wrong\n");
  print("proc pagecache ok\n");

  if (read_file("/proc/self/status", buffer, sizeof(buffer)) <= 0)
    fail("proctest: cannot read /proc/self/status\n");
  if (!contains(buffer, "Name:") || !contains(buffer, "Pid:") ||
      !contains(buffer, "State:"))
    fail("proctest: /proc/self/status content wrong\n");
  print("proc status ok\n");

  if (read_file("/proc/self/cmdline", buffer, sizeof(buffer)) <= 0)
    fail("proctest: /proc/self/cmdline is empty\n");
  print("proc cmdline ok\n");

  fd = open("/proc", O_RDONLY);
  if (fd < 0)
    fail("proctest: cannot open /proc\n");
  for (;;) {
    struct dirent64_small *entry;
    size_t offset = 0;

    count = getdents64(fd, buffer, sizeof(buffer));
    if (count < 0) {
      close(fd);
      fail("proctest: getdents64 failed\n");
    }
    if (count == 0)
      break;
    while (offset < (size_t)count) {
      entry = (struct dirent64_small *)(buffer + offset);
      if (entry->reclen == 0)
        break;
      if (strcmp(entry->name, "self") == 0)
        saw_self = 1;
      if (strcmp(entry->name, "meminfo") == 0)
        saw_meminfo = 1;
      if (strcmp(entry->name, "mounts") == 0)
        saw_mounts = 1;
      if (entry->name[0] >= '1' && entry->name[0] <= '9')
        saw_pid = 1;
      if (names_length + strlen(entry->name) + 1 < sizeof(names)) {
        memcpy(names + names_length, entry->name, strlen(entry->name) + 1);
        names_length += strlen(entry->name) + 1;
      }
      offset += entry->reclen;
    }
  }
  close(fd);
  if (!saw_self || !saw_meminfo || !saw_mounts || !saw_pid) {
    print("proctest: entries:");
    {
      size_t index = 0;

      while (index < names_length) {
        print(" ");
        print(names + index);
        index += strlen(names + index) + 1;
      }
    }
    print("\n");
    fail("proctest: /proc readdir is missing entries\n");
  }
  print("proc readdir ok\n");

  print("proctest: all ok\n");
  return 0;
}
