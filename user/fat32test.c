/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/atto.h"

struct linux_dirent64 {
  unsigned long long d_ino;
  long long d_off;
  unsigned short d_reclen;
  unsigned char d_type;
  char d_name[];
};

static long syscall3(long n, long a1, long a2, long a3) {
  long ret;

  __asm__ volatile("syscall"
                   : "=a"(ret)
                   : "a"(n), "D"(a1), "S"(a2), "d"(a3)
                   : "rcx", "r11", "memory");
  return ret;
}

static void print(const char *text) {
  write(1, text, strlen(text));
}

static void fail(const char *text) {
  print(text);
  exit(1);
}

static int eq(const char *a, const char *b) {
  size_t i = 0;

  while (a[i] != '\0' && b[i] != '\0') {
    if (a[i] != b[i])
      return 0;
    i++;
  }
  return a[i] == b[i];
}

static int has_name(const char *buf, long n, const char *name) {
  long pos = 0;

  while (pos < n) {
    struct linux_dirent64 *de = (struct linux_dirent64 *)(buf + pos);

    if (de->d_reclen == 0)
      break;
    if (eq(de->d_name, name))
      return 1;
    pos += de->d_reclen;
  }
  return 0;
}

int main(int argc, char **argv, char **envp) {
  char buffer[128];
  char dents[512];
  const char *seed = "seed from host\n";
  const char *message = "hello from fat32\n";
  int fd;
  long count;

  (void)argc;
  (void)argv;
  (void)envp;

  for (count = 0; count < (long)sizeof(buffer); count++)
    buffer[count] = 0;

  fd = open("/mnt/seed.txt", O_RDONLY);
  if (fd < 0)
    fail("fat32test: open seed failed\n");
  count = read(fd, buffer, sizeof(buffer) - 1);
  if (count < 0)
    fail("fat32test: read seed failed\n");
  buffer[count] = '\0';
  if (!eq(buffer, seed))
    fail("fat32test: seed mismatch\n");
  if (close(fd) < 0)
    fail("fat32test: close seed failed\n");
  print("fat32 seed ok\n");

  fd = open("/mnt/hello.txt", O_CREAT | O_RDWR, 0644);
  if (fd < 0)
    fail("fat32test: create failed\n");
  count = write(fd, message, strlen(message));
  if (count != (long)strlen(message))
    fail("fat32test: write failed\n");
  if (close(fd) < 0)
    fail("fat32test: close failed\n");

  for (count = 0; count < (long)sizeof(buffer); count++)
    buffer[count] = 0;
  fd = open("/mnt/hello.txt", O_RDONLY);
  if (fd < 0)
    fail("fat32test: reopen failed\n");
  count = read(fd, buffer, sizeof(buffer) - 1);
  if (count != (long)strlen(message))
    fail("fat32test: readback failed\n");
  buffer[count] = '\0';
  if (!eq(buffer, message))
    fail("fat32test: verify failed\n");
  if (close(fd) < 0)
    fail("fat32test: close2 failed\n");
  print("fat32 write ok\n");

  if (mkdir("/mnt/subdir", 0755) < 0)
    fail("fat32test: mkdir failed\n");
  fd = open("/mnt/subdir/tmp.txt", O_CREAT | O_RDWR);
  if (fd < 0)
    fail("fat32test: create in dir failed\n");
  if (write(fd, "x", 1) != 1)
    fail("fat32test: write in dir failed\n");
  close(fd);

  fd = open("/mnt/subdir", O_RDONLY);
  if (fd < 0)
    fail("fat32test: opendir failed\n");
  count = syscall3(217, fd, (long)dents, (long)sizeof(dents));
  if (count <= 0)
    fail("fat32test: getdents failed\n");
  if (!has_name(dents, count, "tmp.txt"))
    fail("fat32test: tmp.txt missing in listing\n");
  close(fd);
  print("fat32 dir ok\n");

  if (unlink("/mnt/subdir/tmp.txt") < 0)
    fail("fat32test: unlink failed\n");
  print("fat32 unlink ok\n");

  if (sync() < 0)
    fail("fat32test: sync failed\n");

  print("fat32test: all ok\n");
  return 0;
}
