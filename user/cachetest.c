/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

/* Exercise the page cache through a file read twice. */

#include "libc/atto.h"

#define CACHE_FILE_SIZE 8192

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

  if (fd < 0)
    return -1;
  while (used + 1 < size) {
    count = read(fd, buffer + used, size - used - 1);
    if (count <= 0)
      break;
    used += (size_t)count;
  }
  close(fd);
  buffer[used] = '\0';
  return (int)used;
}

static unsigned int parse_counter(const char *text, const char *key) {
  const char *p = text;
  size_t key_len = strlen(key);

  while (*p != '\0') {
    if (strncmp(p, key, key_len) == 0) {
      unsigned int value = 0;

      p += key_len;
      while (*p == ' ' || *p == '\t')
        p++;
      while (*p >= '0' && *p <= '9') {
        value = value * 10 + (unsigned int)(*p - '0');
        p++;
      }
      return value;
    }
    p++;
  }
  return 0;
}

int main(int argc, char **argv, char **envp) {
  char buffer[9000];
  char stats[2048];
  int first = 0;
  int second = 0;

  (void)argc;
  (void)argv;
  (void)envp;

  first = read_file("/mnt/cache.bin", buffer, sizeof(buffer));
  if (first != CACHE_FILE_SIZE)
    fail("cachetest: first read failed\n");
  if (strncmp(buffer, "atto page cache", 15) != 0)
    fail("cachetest: content mismatch\n");
  print("cache read ok\n");

  second = read_file("/mnt/cache.bin", buffer, sizeof(buffer));
  if (second != CACHE_FILE_SIZE)
    fail("cachetest: second read failed\n");
  if (strncmp(buffer, "atto page cache", 15) != 0)
    fail("cachetest: second content mismatch\n");
  print("cache reread ok\n");

  if (read_file("/proc/pagecache", stats, sizeof(stats)) <= 0)
    fail("cachetest: cannot read /proc/pagecache\n");
  if (parse_counter(stats, "Pages:") < 2)
    fail("cachetest: expected at least two cached pages\n");
  if (parse_counter(stats, "Hits:") < 2)
    fail("cachetest: expected page cache hits\n");
  print("cache stats ok\n");
  print("cachetest: all ok\n");
  return 0;
}
