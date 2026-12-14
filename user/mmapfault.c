/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/atto.h"

static void print_long(long value) {
  char digits[32];
  size_t index = sizeof(digits);
  unsigned long v;

  if (value < 0) {
    putchar('-');
    v = (unsigned long)(-value);
  } else {
    v = (unsigned long)value;
  }
  if (v == 0) {
    putchar('0');
    return;
  }
  while (v > 0 && index > 0) {
    digits[--index] = (char)('0' + (v % 10));
    v /= 10;
  }
  write(1, digits + index, sizeof(digits) - index);
}

static void fail(const char *msg) {
  puts(msg);
  exit(1);
}

static int streq(const char *a, const char *b) {
  while (*a != '\0' && *b != '\0') {
    if (*a != *b)
      return 0;
    a++;
    b++;
  }
  return *a == *b;
}

static int check_pattern(const char *buf, size_t size, char base) {
  size_t i;

  for (i = 0; i < size; i++) {
    if (buf[i] != (char)(base + (char)(i % 23)))
      return 0;
  }
  return 1;
}

int main(int argc, char **argv, char **envp) {
  const char *path = "/mnt/mmapfault.txt";
  static char buf[8192];
  static char readback[8192];
  int fd;
  long n;
  char *p;
  char *q;

  (void)envp;
  if (argc > 1 && argv[1] != NULL && argv[1][0] != '\0')
    path = argv[1];

  fd = open(path, O_RDONLY, 0);
  if (fd < 0)
    fail("mmapfault: open seed");
  {
    size_t got = 0;

    while (got < sizeof(buf)) {
      n = (long)read(fd, buf + got, sizeof(buf) - got);
      if (n <= 0)
        fail("mmapfault: read seed");
      got += (size_t)n;
    }
  }
  if (close(fd) < 0)
    fail("mmapfault: close seed");

  fd = open(path, O_RDONLY, 0);
  if (fd < 0)
    fail("mmapfault: open ro");

  p = (char *)mmap(0, sizeof(buf), PROT_READ, MAP_PRIVATE, fd, 0);
  if ((long)p < 0) {
    print_long((long)p);
    fail(" mmapfault: mmap ro");
  }
  if (p[0] != 'A')
    fail("mmapfault: page0");
  if (p[4096] != (char)('A' + (char)(4096 % 23)))
    fail("mmapfault: page1");
  if (p[8191] != (char)('A' + (char)(8191 % 23)))
    fail("mmapfault: last");
  puts("mmap fault ok");

  if (munmap(p, sizeof(buf)) < 0)
    fail("mmapfault: munmap ro");
  if (close(fd) < 0)
    fail("mmapfault: close ro");

  fd = open(path, O_RDWR, 0);
  if (fd < 0)
    fail("mmapfault: open rw");
  q = (char *)mmap(0, sizeof(buf), PROT_READ | PROT_WRITE, MAP_PRIVATE, fd, 0);
  if ((long)q < 0)
    fail("mmapfault: mmap rw");
  if (q[100] != buf[100])
    fail("mmapfault: rw read");
  q[100] = 'Z';
  q[5000] = 'Y';
  if (q[100] != 'Z' || q[5000] != 'Y')
    fail("mmapfault: private write");
  if (msync(q, sizeof(buf), 0) < 0)
    fail("mmapfault: msync");
  puts("mmap private ok");

  if (munmap(q, sizeof(buf)) < 0)
    fail("mmapfault: munmap rw");
  if (close(fd) < 0)
    fail("mmapfault: close rw");

  fd = open(path, O_RDONLY, 0);
  if (fd < 0)
    fail("mmapfault: reopen");
  {
    size_t got = 0;

    while (got < sizeof(readback)) {
      n = (long)read(fd, readback + got, sizeof(readback) - got);
      if (n <= 0)
        fail("mmapfault: readback len");
      got += (size_t)n;
    }
  }
  if (!check_pattern(readback, sizeof(readback), 'A'))
    fail("mmapfault: file changed");
  if (close(fd) < 0)
    fail("mmapfault: close readback");

  puts("mmap file unchanged ok");
  puts("mmapfault: all ok");
  (void)streq;
  return 0;
}
