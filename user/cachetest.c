/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

/* Exercise the page cache through reads, readahead, and buffered writes. */

#include "libc/atto.h"

#define CACHE_FILE_SIZE 16384
#define WRITE_SIZE 5000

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

static void fill_pattern(unsigned char *buffer, size_t size) {
  size_t i;

  for (i = 0; i < size; i++)
    buffer[i] = (unsigned char)((i * 7U + 13U) & 0xFFU);
}

static int check_pattern(const unsigned char *buffer, size_t size) {
  size_t i;

  for (i = 0; i < size; i++) {
    if (buffer[i] != (unsigned char)((i * 7U + 13U) & 0xFFU))
      return -1;
  }
  return 0;
}

static char buffer[17000];
static char stats[2048];
static unsigned char pattern[WRITE_SIZE];
static unsigned char got[WRITE_SIZE];

int main(int argc, char **argv, char **envp) {
  int first = 0;
  int second = 0;
  int fd;
  size_t off;
  unsigned int ra_before = 0;
  unsigned int ra_after = 0;
  unsigned int writebacks_after = 0;

  (void)argc;
  (void)argv;
  (void)envp;

  /* Sequential small reads should advance readahead. */
  if (read_file("/proc/pagecache", stats, sizeof(stats)) <= 0)
    fail("cachetest: cannot read /proc/pagecache\n");
  ra_before = parse_counter(stats, "Readahead:");
  fd = open("/mnt/cache.bin", O_RDONLY);
  if (fd < 0)
    fail("cachetest: open for readahead failed\n");
  for (off = 0; off < CACHE_FILE_SIZE; off += 512) {
    char chunk[512];
    long n = read(fd, chunk, sizeof(chunk));

    if (n <= 0)
      fail("cachetest: sequential read failed\n");
    if (off == 0 && strncmp(chunk, "atto page cache", 15) != 0)
      fail("cachetest: content mismatch\n");
  }
  close(fd);
  if (read_file("/proc/pagecache", stats, sizeof(stats)) <= 0)
    fail("cachetest: cannot read /proc/pagecache after readahead\n");
  ra_after = parse_counter(stats, "Readahead:");
  if (ra_after <= ra_before)
    fail("cachetest: readahead counter did not increase\n");
  print("cache readahead ok\n");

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
  if (parse_counter(stats, "Pages:") < 4)
    fail("cachetest: expected at least four cached pages\n");
  if (parse_counter(stats, "Hits:") < 2)
    fail("cachetest: expected page cache hits\n");
  print("cache stats ok\n");

  /* Buffered write through the page cache. */
  fill_pattern(pattern, sizeof(pattern));
  unlink("/mnt/wb.bin");
  fd = open("/mnt/wb.bin", O_WRONLY | O_CREAT);
  if (fd < 0)
    fail("cachetest: open write failed\n");
  {
    size_t written = 0;
    while (written < sizeof(pattern)) {
      long wr = write(fd, pattern + written, sizeof(pattern) - written);
      if (wr <= 0)
        fail("cachetest: write failed\n");
      written += (size_t)wr;
    }
  }
  close(fd);

  fd = open("/mnt/wb.bin", O_RDONLY);
  if (fd < 0)
    fail("cachetest: open reread failed\n");
  {
    size_t used = 0;
    while (used < sizeof(got)) {
      long n = read(fd, got + used, sizeof(got) - used);
      if (n <= 0)
        break;
      used += (size_t)n;
    }
    close(fd);
    if (used != sizeof(got))
      fail("cachetest: reread size mismatch\n");
    if (check_pattern(got, sizeof(got)) != 0)
      fail("cachetest: reread content mismatch\n");
  }
  print("cache write ok\n");

  /* Force writeback and confirm counters. */
  sync();
  if (read_file("/proc/pagecache", stats, sizeof(stats)) <= 0)
    fail("cachetest: cannot read /proc/pagecache after sync\n");
  writebacks_after = parse_counter(stats, "Writebacks:");
  if (writebacks_after == 0)
    fail("cachetest: expected writeback counter to increase\n");
  print("cache writeback ok\n");

  /* Partial overwrite and append on a second file. */
  {
    static unsigned char wb2[4608];
    static unsigned char got2[4608];
    int i;
    for (i = 0; i < 4096; i++)
      wb2[i] = (unsigned char)(i & 0xFF);
    unlink("/mnt/wb2.bin");
    fd = open("/mnt/wb2.bin", O_WRONLY | O_CREAT);
    if (fd < 0)
      fail("cachetest: wb2 create failed\n");
    {
      size_t written = 0;
      while (written < 4096) {
        long wr = write(fd, wb2 + written, 4096 - written);
        if (wr <= 0)
          fail("cachetest: wb2 write failed\n");
        written += (size_t)wr;
      }
    }
    close(fd);
    fd = open("/mnt/wb2.bin", O_RDWR);
    if (fd < 0)
      fail("cachetest: wb2 reopen failed\n");
    if (lseek(fd, 2048, 0) < 0)
      fail("cachetest: wb2 seek failed\n");
    for (i = 0; i < 128; i++)
      wb2[2048 + i] = (unsigned char)((0xAA ^ i) & 0xFF);
    {
      size_t written = 0;
      while (written < 128) {
        long wr = write(fd, wb2 + 2048 + written, 128 - written);
        if (wr <= 0)
          fail("cachetest: wb2 overwrite failed\n");
        written += (size_t)wr;
      }
    }
    if (lseek(fd, 0, 2) < 0)
      fail("cachetest: wb2 seek end failed\n");
    for (i = 0; i < 512; i++)
      wb2[4096 + i] = (unsigned char)((0x55 ^ i) & 0xFF);
    {
      size_t written = 0;
      while (written < 512) {
        long wr = write(fd, wb2 + 4096 + written, 512 - written);
        if (wr <= 0)
          fail("cachetest: wb2 append failed\n");
        written += (size_t)wr;
      }
    }
    close(fd);
    fd = open("/mnt/wb2.bin", O_RDONLY);
    if (fd < 0)
      fail("cachetest: wb2 reread open failed\n");
    {
      size_t used = 0;
      while (used < sizeof(got2)) {
        long n = read(fd, got2 + used, sizeof(got2) - used);
        if (n <= 0)
          break;
        used += (size_t)n;
      }
      close(fd);
      if (used != sizeof(got2))
        fail("cachetest: wb2 size mismatch\n");
      for (i = 0; i < (int)sizeof(got2); i++) {
        if (got2[i] != wb2[i])
          fail("cachetest: wb2 content mismatch\n");
      }
    }
    sync();
    print("cache overwrite ok\n");
  }

  print("cachetest: all ok\n");
  return 0;
}
