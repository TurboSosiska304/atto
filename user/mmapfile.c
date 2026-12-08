/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/atto.h"

static void fail(const char *msg) {
  puts(msg);
  exit(1);
}

static void fail_errno(const char *msg, long err) {
  char buf[32];
  long n = -err;
  int i = 0;

  puts(msg);
  if (err >= 0) {
    puts("MMAPFILE: not neg");
    exit(1);
  }
  buf[i++] = '-';
  if (n == 0)
    buf[i++] = '0';
  else {
    char tmp[16];
    int j = 0;

    while (n > 0 && j < 16) {
      tmp[j++] = (char)('0' + (n % 10));
      n /= 10;
    }
    while (j > 0)
      buf[i++] = tmp[--j];
  }
  buf[i] = '\0';
  puts(buf);
  exit(1);
}

static inline long raw_syscall3(long n, long a1, long a2, long a3) {
  long ret;

  __asm__ volatile("syscall"
                   : "=a"(ret)
                   : "a"(n), "D"(a1), "S"(a2), "d"(a3)
                   : "rcx", "r11", "memory");
  return ret;
}

static inline long raw_syscall6(long n, long a1, long a2, long a3, long a4,
                                long a5, long a6) {
  long ret;
  register long r10 __asm__("r10") = a4;
  register long r8 __asm__("r8") = a5;
  register long r9 __asm__("r9") = a6;

  __asm__ volatile("syscall"
                   : "=a"(ret)
                   : "a"(n), "D"(a1), "S"(a2), "d"(a3), "r"(r10), "r"(r8),
                     "r"(r9)
                   : "rcx", "r11", "memory");
  return ret;
}

static size_t cstrlen(const char *s) {
  size_t n = 0;

  while (s[n] != '\0')
    n++;
  return n;
}

static int same_bytes(const char *a, const char *b, size_t n) {
  size_t i;

  for (i = 0; i < n; i++) {
    if (a[i] != b[i])
      return 0;
  }
  return 1;
}

int main(void) {
  static const char path[] = "/hello.txt";
  static const char msg[] = "hello from initramfs\n";
  char buf[64];
  int fd;
  long r;
  char *p;
  char *q;

  fd = open(path, O_RDONLY, 0);
  if (fd < 0)
    fail("MMAPFILE: open");

  r = (long)read(fd, buf, sizeof(buf));
  if (r != (long)cstrlen(msg))
    fail("MMAPFILE: read len");
  if (!same_bytes(buf, msg, (size_t)r))
    fail("MMAPFILE: read content");

  p = (char *)mmap(0, 4096, PROT_READ, MAP_PRIVATE, fd, 0);
  if ((long)p < 0)
    fail_errno("MMAPFILE: mmap err", (long)p);
  if (!same_bytes(p, msg, cstrlen(msg)))
    fail("MMAPFILE: content");
  if (p[21] != '\0')
    fail("MMAPFILE: eof zero");

  /* MAP_PRIVATE write must not change the underlying file. */
  q = (char *)mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE, fd, 0);
  if ((long)q < 0)
    fail("MMAPFILE: mmap rw");
  q[0] = 'X';
  if (q[0] != 'X')
    fail("MMAPFILE: write");
  if (p[0] != 'h')
    fail("MMAPFILE: private");

  if (close(fd) < 0)
    fail("MMAPFILE: close");

  fd = open(path, O_RDONLY, 0);
  if (fd < 0)
    fail("MMAPFILE: reopen");
  r = (long)read(fd, buf, 5);
  if (r != 5 || !same_bytes(buf, "hello", 5))
    fail("MMAPFILE: file unchanged");
  if (close(fd) < 0)
    fail("MMAPFILE: close2");

  /* Non-page-aligned offset must fail. */
  fd = open(path, O_RDONLY, 0);
  if (fd < 0)
    fail("MMAPFILE: reopen2");
  r = raw_syscall6(9, 0, 4096, PROT_READ, MAP_PRIVATE, (long)fd, 1);
  if (r != -22)
    fail("MMAPFILE: offset align");
  if (close(fd) < 0)
    fail("MMAPFILE: close3");

  /* mprotect then munmap. */
  r = raw_syscall3(10, (long)p, 4096, PROT_READ | PROT_WRITE);
  if (r < 0)
    fail("MMAPFILE: mprotect");
  p[0] = 'Z';
  if (p[0] != 'Z')
    fail("MMAPFILE: mprotect write");
  if (munmap(p, 4096) < 0)
    fail("MMAPFILE: munmap");
  if (munmap(q, 4096) < 0)
    fail("MMAPFILE: munmap2");

  puts("MMAPFILE: OK");
  return 0;
}
