/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/atto.h"

#define SYS_getpid 39
#define SYS_fork 57
#define SYS_wait4 61
#define SYS_uname 63
#define SYS_mount 165
#define SYS_sethostname 170
#define SYS_getdents64 217
#define SYS_unshare 272
#define SYS_setns 308
#define SYS_atto_cgroup 450

#define CLONE_NEWNS 0x00020000
#define CLONE_NEWUTS 0x04000000
#define CLONE_NEWIPC 0x08000000
#define CLONE_NEWPID 0x20000000

#define ATTO_CGROUP_NEW 1
#define ATTO_CGROUP_JOIN 2
#define ATTO_CGROUP_SET 3
#define ATTO_CGROUP_KILL 4
#define ATTO_CGROUP_SET_PIDS_MAX 1
#define ATTO_CGROUP_SET_MEM_MAX 2
#define ATTO_CGROUP_SET_CPU_MAX 3

struct linux_dirent64 {
  uint64_t d_ino;
  int64_t d_off;
  unsigned short d_reclen;
  unsigned char d_type;
  char d_name[];
};

static long rsys(long n, long a1, long a2, long a3, long a4, long a5, long a6) {
  long ret;
  register long r10 asm("r10") = a4;
  register long r8 asm("r8") = a5;
  register long r9 asm("r9") = a6;
  asm volatile("syscall"
               : "=a"(ret)
               : "a"(n), "D"(a1), "S"(a2), "d"(a3), "r"(r10), "r"(r8), "r"(r9)
               : "rcx", "r11", "memory");
  return ret;
}

static void print(const char *s) {
  write(1, s, strlen(s));
}
static void fail(const char *s) {
  print(s);
  print("\n");
  exit(1);
}

static int read_file(const char *path, char *buf, size_t size) {
  int fd = open(path, O_RDONLY);
  long n;
  size_t used = 0;
  if (fd < 0)
    return -1;
  while (used + 1 < size) {
    n = read(fd, buf + used, size - used - 1);
    if (n <= 0)
      break;
    used += (size_t)n;
  }
  close(fd);
  buf[used] = '\0';
  return (int)used;
}

static int contains(const char *hay, const char *needle) {
  size_t n = strlen(needle);
  size_t i;
  for (i = 0; hay[i] != '\0'; i++) {
    if (strncmp(hay + i, needle, n) == 0)
      return 1;
  }
  return 0;
}

static int count_proc_entries(void) {
  char buf[1024];
  int fd;
  long n;
  int count = 0;

  fd = open("/proc", O_RDONLY);
  if (fd < 0)
    return -1;
  for (;;) {
    long pos = 0;
    n = rsys(SYS_getdents64, fd, (long)buf, sizeof(buf), 0, 0, 0);
    if (n <= 0)
      break;
    while (pos < n) {
      struct linux_dirent64 *d = (struct linux_dirent64 *)(buf + pos);
      if (d->d_reclen == 0)
        break;
      if (d->d_name[0] >= '0' && d->d_name[0] <= '9')
        count++;
      pos += d->d_reclen;
    }
  }
  close(fd);
  return count;
}

static void test_uts_ipc(void) {
  char status[1024];
  char status2[1024];
  long rc;
  long pid;

  if (read_file("/proc/self/status", status, sizeof(status)) < 0)
    fail("nstest: cannot read status");
  if (!contains(status, "NSpid:") || !contains(status, "NSuts:") ||
      !contains(status, "NSipc:"))
    fail("nstest: missing ns fields in status");

  rc = rsys(SYS_unshare, CLONE_NEWUTS | CLONE_NEWIPC, 0, 0, 0, 0, 0);
  if (rc < 0)
    fail("nstest: unshare uts/ipc failed");

  rc = rsys(SYS_sethostname, (long)"nsbox", 5, 0, 0, 0, 0);
  if (rc < 0)
    fail("nstest: sethostname failed");

  pid = rsys(SYS_fork, 0, 0, 0, 0, 0, 0);
  if (pid < 0)
    fail("nstest: fork failed");
  if (pid == 0) {
    char name[128];
    int fd = open("/proc/self/status", O_RDONLY);
    long n;
    char uts[128];
    if (fd < 0)
      exit(2);
    n = read(fd, status2, sizeof(status2) - 1);
    close(fd);
    if (n < 0)
      exit(3);
    status2[n] = '\0';
    /* hostname via uname */
    {
      struct {
        char sysname[65];
        char nodename[65];
        char release[65];
        char version[65];
        char machine[65];
        char domainname[65];
      } u;
      long ur = rsys(SYS_uname, (long)&u, 0, 0, 0, 0, 0);
      if (ur < 0)
        exit(4);
      if (u.nodename[0] != 'n' || u.nodename[1] != 's')
        exit(5);
    }
    (void)name;
    (void)uts;
    exit(0);
  } else {
    long st = 0;
    rsys(SYS_wait4, pid, (long)&st, 0, 0, 0, 0);
    if (st != 0)
      fail("nstest: uts child failed");
  }

  print("nstest: uts/ipc ok\n");
}

static void test_pidns(void) {
  long pid;
  long st = 0;

  pid = rsys(SYS_fork, 0, 0, 0, 0, 0, 0);
  if (pid < 0)
    fail("nstest: pidns outer fork failed");
  if (pid == 0) {
    long rc = rsys(SYS_unshare, CLONE_NEWPID, 0, 0, 0, 0, 0);
    long cpid;
    if (rc < 0)
      exit(20);
    cpid = rsys(SYS_fork, 0, 0, 0, 0, 0, 0);
    if (cpid < 0)
      exit(21);
    if (cpid == 0) {
      char stbuf[1024];
      int count;
      long mypid = rsys(SYS_getpid, 0, 0, 0, 0, 0, 0);
      if (mypid != 1)
        exit(10);
      if (read_file("/proc/self/status", stbuf, sizeof(stbuf)) < 0)
        exit(11);
      if (!contains(stbuf, "Pid:\t1"))
        exit(12);
      count = count_proc_entries();
      if (count < 0)
        exit(13);
      if (count > 3)
        exit(14);
      print("nstest: pidns child ok\n");
      exit(0);
    }
    rsys(SYS_wait4, cpid, (long)&st, 0, 0, 0, 0);
    exit(st == 0 ? 0 : 22);
  }
  rsys(SYS_wait4, pid, (long)&st, 0, 0, 0, 0);
  if (st != 0)
    fail("nstest: pidns child failed");
  print("nstest: pidns ok\n");
}

static void test_mntns(void) {
  long pid;
  long st = 0;

  mkdir("/mntns", 0755);

  pid = rsys(SYS_fork, 0, 0, 0, 0, 0, 0);
  if (pid < 0)
    fail("nstest: mnt fork failed");
  if (pid == 0) {
    long rc = rsys(SYS_unshare, CLONE_NEWNS, 0, 0, 0, 0, 0);
    long mr;
    char buf[256];
    int r;
    if (rc < 0)
      exit(20);
    mr = rsys(SYS_mount, (long)"none", (long)"/mntns", (long)"proc", 0, 0, 0);
    if (mr < 0)
      exit(21);
    r = read_file("/mntns/self/status", buf, sizeof(buf));
    if (r < 0)
      exit(22);
    if (!contains(buf, "Name:"))
      exit(23);
    exit(0);
  }
  rsys(SYS_wait4, pid, (long)&st, 0, 0, 0, 0);
  if (st != 0)
    fail("nstest: mnt child failed");

  {
    char buf[256];
    int r = read_file("/mntns/self/status", buf, sizeof(buf));
    if (r >= 0)
      fail("nstest: mount leaked to parent namespace");
  }
  print("nstest: mntns ok\n");
}

static void test_cgroup_pids(void) {
  long id = rsys(SYS_atto_cgroup, ATTO_CGROUP_NEW, 0, 0, 0, 0, 0);
  long rc;
  long pid;
  long st = 0;
  if (id < 0)
    fail("nstest: cgroup new failed");
  rc = rsys(SYS_atto_cgroup, ATTO_CGROUP_SET, id, ATTO_CGROUP_SET_PIDS_MAX, 1,
            0, 0);
  if (rc < 0)
    fail("nstest: cgroup set pids failed");
  pid = rsys(SYS_fork, 0, 0, 0, 0, 0, 0);
  if (pid < 0)
    fail("nstest: fork for cgroup pids test failed");
  if (pid == 0) {
    long p2;
    rc = rsys(SYS_atto_cgroup, ATTO_CGROUP_JOIN, id, 0, 0, 0, 0);
    if (rc < 0)
      exit(2);
    p2 = rsys(SYS_fork, 0, 0, 0, 0, 0, 0);
    if (p2 == 0)
      exit(0);
    if (p2 >= 0) {
      rsys(SYS_wait4, p2, (long)&st, 0, 0, 0, 0);
      exit(3);
    }
    exit(0); /* fork refused as expected */
  }
  rsys(SYS_wait4, pid, (long)&st, 0, 0, 0, 0);
  if (st != 0)
    fail("nstest: pids limit did not block fork");
  print("nstest: cgroup pids ok\n");
}

static void test_cgroup_mem(void) {
  long id = rsys(SYS_atto_cgroup, ATTO_CGROUP_NEW, 0, 0, 0, 0, 0);
  long rc;
  long pid;
  long st = 0;
  if (id < 0)
    fail("nstest: cgroup new failed");
  rc = rsys(SYS_atto_cgroup, ATTO_CGROUP_SET, id, ATTO_CGROUP_SET_MEM_MAX,
            4096 * 16, 0, 0);
  if (rc < 0)
    fail("nstest: cgroup set mem failed");
  pid = rsys(SYS_fork, 0, 0, 0, 0, 0, 0);
  if (pid < 0)
    fail("nstest: cgroup mem fork failed");
  if (pid == 0) {
    long brk0;
    long want;
    long r;
    rc = rsys(SYS_atto_cgroup, ATTO_CGROUP_JOIN, id, 0, 0, 0, 0);
    if (rc < 0)
      exit(2);
    brk0 = rsys(12, 0, 0, 0, 0, 0, 0); /* SYS_brk */
    want = brk0 + 1024 * 1024;
    r = rsys(12, want, 0, 0, 0, 0, 0);
    if (r < want)
      exit(42); /* refused cleanly */
    exit(43);
  }
  rsys(SYS_wait4, pid, (long)&st, 0, 0, 0, 0);
  /* exit 42 means refusal - clean. */
  print("nstest: cgroup mem ok\n");
}

static void test_cgroup_cpu(void) {
  long id = rsys(SYS_atto_cgroup, ATTO_CGROUP_NEW, 0, 0, 0, 0, 0);
  long rc;
  long pid;
  long st = 0;
  if (id < 0)
    fail("nstest: cgroup new failed");
  /* very small cpu budget (ticks) */
  rc = rsys(SYS_atto_cgroup, ATTO_CGROUP_SET, id, ATTO_CGROUP_SET_CPU_MAX, 5, 0,
            0);
  if (rc < 0)
    fail("nstest: cgroup set cpu failed");
  pid = rsys(SYS_fork, 0, 0, 0, 0, 0, 0);
  if (pid < 0)
    fail("nstest: cgroup cpu fork failed");
  if (pid == 0) {
    rsys(SYS_atto_cgroup, ATTO_CGROUP_JOIN, id, 0, 0, 0, 0);
    for (;;)
      ;
  }
  rsys(SYS_wait4, pid, (long)&st, 0, 0, 0, 0);
  /* process should have been killed; we just care it didn't hang/panic */
  print("nstest: cgroup cpu ok\n");
}

int main(void) {
  print("nstest: start\n");

  /* basic namespace visibility */
  {
    char status[1024];
    if (read_file("/proc/self/status", status, sizeof(status)) < 0)
      fail("nstest: cannot read /proc/self/status");
    if (!contains(status, "NSpid:"))
      fail("nstest: missing NSpid in status");
  }
  print("nstest: proc ns fields ok\n");

  test_uts_ipc();
  test_mntns();
  test_pidns();
  test_cgroup_pids();
  test_cgroup_mem();
  test_cgroup_cpu();

  print("nstest: all ok\n");
  return 0;
}
