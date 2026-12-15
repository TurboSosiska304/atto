/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/atto.h"

struct linux_dirent64 {
  uint64_t d_ino;
  int64_t d_off;
  uint16_t d_reclen;
  uint8_t d_type;
  char d_name[];
};

struct linux_timezone {
  int tz_minuteswest;
  int tz_dsttime;
};

struct linux_utsname {
  char sysname[65];
  char nodename[65];
  char release[65];
  char version[65];
  char machine[65];
  char domainname[65];
};

struct linux_rusage {
  struct timeval ru_utime;
  struct timeval ru_stime;
  long ru_maxrss;
  long ru_ixrss;
  long ru_idrss;
  long ru_isrss;
  long ru_minflt;
  long ru_majflt;
  long ru_nswap;
  long ru_inblock;
  long ru_oublock;
  long ru_msgsnd;
  long ru_msgrcv;
  long ru_nsignals;
  long ru_nvcsw;
  long ru_nivcsw;
};

struct linux_winsize {
  uint16_t ws_row;
  uint16_t ws_col;
  uint16_t ws_xpixel;
  uint16_t ws_ypixel;
};

struct linux_termios {
  uint32_t c_iflag;
  uint32_t c_oflag;
  uint32_t c_cflag;
  uint32_t c_lflag;
  uint8_t c_line;
  uint8_t c_cc[19];
};

struct linux_sigaction {
  uint64_t sa_handler;
  uint64_t sa_flags;
  uint64_t sa_restorer;
  uint64_t sa_mask;
};

#define CHECK_SIZE(name, type, want)                                           \
  do {                                                                         \
    if (sizeof(type) != (size_t)(want)) {                                      \
      fail(name);                                                              \
    }                                                                          \
  } while (0)

#define CHECK_OFF(name, type, field, want)                                     \
  do {                                                                         \
    if (__builtin_offsetof(type, field) != (size_t)(want)) {                   \
      fail(name);                                                              \
    }                                                                          \
  } while (0)

static void fail(const char *msg) {
  puts(msg);
  exit(1);
}

static inline long raw_syscall0(long n) {
  long ret;

  __asm__ volatile("syscall" : "=a"(ret) : "a"(n) : "rcx", "r11", "memory");
  return ret;
}

static inline long raw_syscall1(long n, long a1) {
  long ret;

  __asm__ volatile("syscall"
                   : "=a"(ret)
                   : "a"(n), "D"(a1)
                   : "rcx", "r11", "memory");
  return ret;
}

static inline long raw_syscall2(long n, long a1, long a2) {
  long ret;

  __asm__ volatile("syscall"
                   : "=a"(ret)
                   : "a"(n), "D"(a1), "S"(a2)
                   : "rcx", "r11", "memory");
  return ret;
}

static inline long raw_syscall3(long n, long a1, long a2, long a3) {
  long ret;
  register long r10 __asm__("r10") = a3;

  __asm__ volatile("syscall"
                   : "=a"(ret)
                   : "a"(n), "D"(a1), "S"(a2), "d"(a3)
                   : "rcx", "r11", "memory");
  (void)r10;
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

static void check_layouts(void) {
  CHECK_SIZE("ABI: sizeof(stat)", struct stat, 144);
  CHECK_SIZE("ABI: sizeof(timespec)", struct timespec, 16);
  CHECK_SIZE("ABI: sizeof(timeval)", struct timeval, 16);
  CHECK_SIZE("ABI: sizeof(timezone)", struct linux_timezone, 8);
  /* dirent64 header is 19 bytes before d_name; C sizeof includes padding. */
  CHECK_OFF("ABI: dirent64.d_ino", struct linux_dirent64, d_ino, 0);
  CHECK_OFF("ABI: dirent64.d_off", struct linux_dirent64, d_off, 8);
  CHECK_OFF("ABI: dirent64.d_reclen", struct linux_dirent64, d_reclen, 16);
  CHECK_OFF("ABI: dirent64.d_name", struct linux_dirent64, d_name, 19);
  CHECK_SIZE("ABI: sizeof(sigaction)", struct linux_sigaction, 32);
  CHECK_SIZE("ABI: sizeof(utsname)", struct linux_utsname, 390);
  CHECK_SIZE("ABI: sizeof(rusage)", struct linux_rusage, 144);
  CHECK_SIZE("ABI: sizeof(winsize)", struct linux_winsize, 8);
  CHECK_SIZE("ABI: sizeof(termios)", struct linux_termios, 36);

  CHECK_OFF("ABI: stat.st_mode", struct stat, st_mode, 24);
  CHECK_OFF("ABI: stat.st_size", struct stat, st_size, 48);
  CHECK_OFF("ABI: stat.st_mtime", struct stat, st_mtime, 88);
  CHECK_OFF("ABI: sigaction.sa_flags", struct linux_sigaction, sa_flags, 8);
  CHECK_OFF("ABI: sigaction.sa_mask", struct linux_sigaction, sa_mask, 24);
}

static void check_errno_contract(void) {
  long r;
  char buf[8];

  /* bad fd -> -EBADF (9) */
  r = raw_syscall3(0, 999, (long)buf, 1); /* read */
  if (r != -9)
    fail("ABI: read badfd");

  /* missing path -> -ENOENT (2) */
  r = raw_syscall2(4, (long)"/no/such/atto-path", (long)buf);
  if (r != -2)
    fail("ABI: stat enoent");

  /* bad pointer -> -EFAULT (14): non-canonical/high address */
  r = raw_syscall2(79, (long)0xffff800000000000ULL, 64); /* getcwd */
  if (r != -14)
    fail("ABI: getcwd efault");

  /* bad open pointer must not exit/crash and must return -EFAULT */
  r = raw_syscall3(2, (long)0xffff800000000000ULL, 0, 0);
  if (r != -14)
    fail("ABI: open efault");

  /* lseek bad fd -> -EBADF */
  r = raw_syscall3(8, 999, 0, 0);
  if (r != -9)
    fail("ABI: lseek badfd");
}

static void check_enosys_contract(void) {
  long r;

  /* statx is explicitly unimplemented on this branch. */
  r = raw_syscall6(332, 0, 0, 0, 0, 0, 0);
  if (r != -38)
    fail("ABI: statx enosys");

  /* Unknown syscall numbers must return -ENOSYS, not crash. */
  r = raw_syscall0(999);
  if (r != -38)
    fail("ABI: unknown enosys");

  /*
   * The 0.6 multiplexing syscalls are merged into this integration branch;
   * they must no longer return ENOSYS. Invalid flags must still be rejected.
   */
  r = raw_syscall1(291, 0); /* epoll_create1 */
  if (r == -38)
    fail("ABI: epoll_create1 enosys");
  if (r >= 0)
    (void)close((int)r);
  r = raw_syscall1(291, 1); /* epoll_create1(EPOLL_CLOEXEC) */
  if (r == -38)
    fail("ABI: epoll_create1 enosys");
  if (r >= 0)
    (void)close((int)r);
  r = raw_syscall2(290, 0, 0); /* eventfd2 */
  if (r == -38)
    fail("ABI: eventfd2 enosys");
  if (r >= 0)
    (void)close((int)r);
  r = raw_syscall2(283, 0, 0); /* timerfd_create */
  if (r == -38)
    fail("ABI: timerfd_create enosys");
  if (r >= 0)
    (void)close((int)r);
}

static void check_basic_syscalls(void) {
  struct stat st = {0};
  struct timespec ts;
  struct linux_utsname uts;
  char cwd[64];
  long r;
  int p[2];
  char b;

  /* Linux getpid = 39 */
  r = raw_syscall0(39);
  if (r <= 0)
    fail("ABI: getpid");

  /* Linux getppid = 110 */
  r = raw_syscall0(110);
  if (r < 0)
    fail("ABI: getppid");

  /* Linux gettid = 186 */
  r = raw_syscall0(186);
  if (r <= 0)
    fail("ABI: gettid");

  /* Linux getcwd = 79 */
  r = raw_syscall2(79, (long)cwd, (long)sizeof(cwd));
  if (r < 0)
    fail("ABI: getcwd");

  /* Linux stat = 4 */
  if (raw_syscall2(4, (long)"/", (long)&st) < 0)
    fail("ABI: stat /");
  if ((st.st_mode & S_IFMT) != S_IFDIR)
    fail("ABI: stat mode");

  /* Linux access = 21 */
  if (raw_syscall2(21, (long)"/", 0) < 0)
    fail("ABI: access");

  /* Linux clock_gettime = 228 */
  if (raw_syscall2(228, CLOCK_MONOTONIC, (long)&ts) < 0)
    fail("ABI: clock_gettime");
  if (ts.tv_sec < 0 || ts.tv_nsec < 0)
    fail("ABI: clock_gettime value");

  /* Linux clock_getres = 229 */
  if (raw_syscall2(229, CLOCK_MONOTONIC, (long)&ts) < 0)
    fail("ABI: clock_getres");
  if (ts.tv_nsec <= 0)
    fail("ABI: clock_getres value");

  /* Linux uname = 63 */
  memset(&uts, 0, sizeof(uts));
  if (raw_syscall1(63, (long)&uts) < 0)
    fail("ABI: uname");
  if (uts.sysname[0] == '\0' || uts.machine[0] == '\0')
    fail("ABI: uname fields");

  /* Linux pipe/dup/close/write/read */
  if (pipe(p) < 0)
    fail("ABI: pipe");
  if (raw_syscall3(1, p[1], (long)"Z", 1) != 1)
    fail("ABI: write pipe");
  if (raw_syscall3(0, p[0], (long)&b, 1) != 1 || b != 'Z')
    fail("ABI: read pipe");
  if (raw_syscall1(3, p[0]) < 0 || raw_syscall1(3, p[1]) < 0)
    fail("ABI: close");

  /* Linux dup = 32 */
  p[0] = -1;
  p[1] = -1;
  if (pipe(p) < 0)
    fail("ABI: pipe2");
  r = raw_syscall1(32, p[0]);
  if (r < 0)
    fail("ABI: dup");
  if (raw_syscall1(3, (int)r) < 0)
    fail("ABI: close dup");
  (void)close(p[0]);
  (void)close(p[1]);
}

int main(int argc, char **argv) {
  long r;

  (void)argc;
  (void)argv;

  check_layouts();
  check_errno_contract();
  check_enosys_contract();
  check_basic_syscalls();

  /* Linux write = 1 */
  r = raw_syscall3(1, 1, (long)"ABI: OK\n", 8);
  if (r != 8)
    fail("ABI: write");

  /* old atto number 1 was write; old 2 was exit - make sure 2 is open not
   * exit. calling open with bad pointer should return -EFAULT, not exit */
  r = raw_syscall3(2, 0, 0, 0);
  if (r == 0)
    fail("ABI: open bad ptr returned 0");
  /* if we are still alive, syscall 2 was not exit - good */

  puts("ABI: OK");
  return 0;
}
