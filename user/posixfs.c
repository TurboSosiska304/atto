/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/atto.h"

static void print(const char *text) {
  write(1, text, strlen(text));
}

static void fail(const char *text) {
  print(text);
  exit(1);
}

static int eq(const char *a, const char *b, size_t n) {
  return memcmp(a, b, n) == 0;
}

static void write_all(const char *path, const char *text) {
  int fd = open(path, O_CREAT | O_RDWR);

  if (fd < 0)
    fail("posixfs: open for write failed\n");
  if (ftruncate(fd, 0) < 0)
    fail("posixfs: ftruncate0 failed\n");
  if (write(fd, text, strlen(text)) != (long)strlen(text))
    fail("posixfs: write failed\n");
  if (close(fd) < 0)
    fail("posixfs: close failed\n");
}

static void read_expect(const char *path, const char *text) {
  char buf[128];
  int fd;
  long n;
  size_t len = strlen(text);

  for (n = 0; n < (long)sizeof(buf); n++)
    buf[n] = 0;

  fd = open(path, O_RDONLY);
  if (fd < 0)
    fail("posixfs: open for read failed\n");
  n = read(fd, buf, sizeof(buf));
  if (n != (long)len)
    fail("posixfs: read length mismatch\n");
  if (!eq(buf, text, len))
    fail("posixfs: read content mismatch\n");
  if (close(fd) < 0)
    fail("posixfs: close read failed\n");
}

static void expect_size(const char *path, size_t want) {
  struct stat st;

  if (stat(path, &st) < 0)
    fail("posixfs: stat failed\n");
  if (st.st_size != (long)want)
    fail("posixfs: size mismatch\n");
}

int main(int argc, char **argv, char **envp) {
  struct stat st;
  int fd;
  int rc;
  char buf[32];

  (void)argc;
  (void)argv;
  (void)envp;

  if (mkdir("/mnt/pfs", 0755) < 0)
    fail("posixfs: mkdir /mnt/pfs failed\n");
  if (mkdir("/mnt/pfs/a", 0755) < 0)
    fail("posixfs: mkdir a failed\n");
  if (mkdir("/mnt/pfs/b", 0755) < 0)
    fail("posixfs: mkdir b failed\n");

  write_all("/mnt/pfs/a/old.txt", "hello-posix\n");
  if (rename("/mnt/pfs/a/old.txt", "/mnt/pfs/a/new.txt") < 0)
    fail("posixfs: rename within dir failed\n");
  read_expect("/mnt/pfs/a/new.txt", "hello-posix\n");
  if (stat("/mnt/pfs/a/old.txt", &st) == 0)
    fail("posixfs: old name still exists\n");
  print("posixfs rename same-dir ok\n");

  if (rename("/mnt/pfs/a/new.txt", "/mnt/pfs/b/moved.txt") < 0)
    fail("posixfs: rename across dirs failed\n");
  read_expect("/mnt/pfs/b/moved.txt", "hello-posix\n");
  if (stat("/mnt/pfs/a/new.txt", &st) == 0)
    fail("posixfs: moved source still exists\n");
  print("posixfs rename cross-dir ok\n");

  write_all("/mnt/pfs/src.txt", "new");
  write_all("/mnt/pfs/b/tgt.txt", "old");
  if (rename("/mnt/pfs/src.txt", "/mnt/pfs/b/tgt.txt") < 0)
    fail("posixfs: rename replace failed\n");
  read_expect("/mnt/pfs/b/tgt.txt", "new");
  if (stat("/mnt/pfs/src.txt", &st) == 0)
    fail("posixfs: replaced source still exists\n");
  print("posixfs rename replace ok\n");

  write_all("/mnt/pfs/trunc.txt", "0123456789");
  if (truncate("/mnt/pfs/trunc.txt", 4) < 0)
    fail("posixfs: truncate shrink failed\n");
  expect_size("/mnt/pfs/trunc.txt", 4);
  read_expect("/mnt/pfs/trunc.txt", "0123");
  print("posixfs truncate shrink ok\n");

  if (truncate("/mnt/pfs/trunc.txt", 12) < 0)
    fail("posixfs: truncate grow failed\n");
  expect_size("/mnt/pfs/trunc.txt", 12);
  fd = open("/mnt/pfs/trunc.txt", O_RDONLY);
  if (fd < 0)
    fail("posixfs: open trunc grow failed\n");
  rc = (int)read(fd, buf, sizeof(buf));
  if (rc != 12)
    fail("posixfs: grow read size failed\n");
  if (!eq(buf, "0123", 4))
    fail("posixfs: grow kept prefix failed\n");
  if (buf[4] != '\0' || buf[11] != '\0')
    fail("posixfs: grow not zeroed\n");
  close(fd);
  print("posixfs truncate grow ok\n");

  fd = open("/mnt/pfs/ftrunc.txt", O_CREAT | O_RDWR);
  if (fd >= 0) {
    close(fd);
    if (truncate("/mnt/pfs/ftrunc.txt", 0) < 0)
      fail("posixfs: pre-truncate ftrunc failed\n");
  }
  fd = open("/mnt/pfs/ftrunc.txt", O_RDWR);
  if (fd < 0)
    fail("posixfs: open ftrunc failed\n");
  if (write(fd, "abcdef", 6) != 6)
    fail("posixfs: ftrunc write failed\n");
  if (ftruncate(fd, 3) < 0)
    fail("posixfs: ftruncate shrink failed\n");
  if (close(fd) < 0)
    fail("posixfs: close ftrunc failed\n");
  expect_size("/mnt/pfs/ftrunc.txt", 3);
  read_expect("/mnt/pfs/ftrunc.txt", "abc");
  print("posixfs ftruncate ok\n");

  /* Negative cases */
  rc = rename("/mnt/pfs/b/moved.txt", "/moved.txt");
  if (rc != -18)
    fail("posixfs: cross-device rename wrong error\n");
  print("posixfs cross-device exdev ok\n");

  if (mkdir("/mnt/pfs/edir", 0755) < 0)
    fail("posixfs: mkdir edir failed\n");
  write_all("/mnt/pfs/edir/file.txt", "x");
  rc = rename("/mnt/pfs/b/tgt.txt", "/mnt/pfs/edir");
  if (rc != -21 && rc != -39 && rc != -17)
    fail("posixfs: rename over non-empty dir wrong error\n");

  if (mkdir("/mnt/pfs/srcdir", 0755) < 0)
    fail("posixfs: mkdir srcdir failed\n");
  rc = rename("/mnt/pfs/srcdir", "/mnt/pfs/edir");
  if (rc != -39 && rc != -17)
    fail("posixfs: rename dir over non-empty dir wrong error\n");
  print("posixfs non-empty dir ok\n");

  rc = truncate("/mnt/pfs/edir", 0);
  if (rc != -21)
    fail("posixfs: truncate dir wrong error\n");
  print("posixfs truncate dir eisdir ok\n");

  /* rename dir over file should fail */
  if (mkdir("/mnt/pfs/edir2", 0755) < 0)
    fail("posixfs: mkdir edir2 failed\n");
  write_all("/mnt/pfs/plain.txt", "p");
  rc = rename("/mnt/pfs/edir2", "/mnt/pfs/plain.txt");
  if (rc != -20 && rc != -39)
    fail("posixfs: rename dir over file wrong error\n");
  print("posixfs dir-over-file ok\n");

  if (sync() < 0)
    fail("posixfs: sync failed\n");

  print("posixfs: all ok\n");
  return 0;
}
