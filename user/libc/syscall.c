/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "atto.h"

#define SYS_read 0
#define SYS_write 1
#define SYS_open 2
#define SYS_close 3
#define SYS_lseek 8
#define SYS_stat 4
#define SYS_fstat 5
#define SYS_lstat 6
#define SYS_poll 7
#define SYS_mmap 9
#define SYS_munmap 11
#define SYS_msync 26
#define SYS_brk 12
#define SYS_rt_sigaction 13
#define SYS_rt_sigprocmask 14
#define SYS_rt_sigreturn 15
#define SYS_ioctl 16
#define SYS_access 21
#define SYS_pipe 22
#define SYS_select 23
#define SYS_sched_yield 24
#define SYS_dup 32
#define SYS_dup2 33
#define SYS_nanosleep 35
#define SYS_getpid 39
#define SYS_socket 41
#define SYS_connect 42
#define SYS_accept 43
#define SYS_sendto 44
#define SYS_recvfrom 45
#define SYS_shutdown 48
#define SYS_bind 49
#define SYS_listen 50
#define SYS_getsockname 51
#define SYS_getpeername 52
#define SYS_setsockopt 54
#define SYS_getsockopt 55
#define SYS_clone 56
#define SYS_fork 57
#define SYS_execve 59
#define SYS_exit 60
#define SYS_wait4 61
#define SYS_kill 62
#define SYS_uname 63
#define SYS_fcntl 72
#define SYS_fsync 74
#define SYS_getcwd 79
#define SYS_chdir 80
#define SYS_truncate 76
#define SYS_ftruncate 77
#define SYS_rename 82
#define SYS_mkdir 83
#define SYS_rmdir 84
#define SYS_symlink 88
#define SYS_readlink 89
#define SYS_unlink 87
#define SYS_getdents64 217
#define SYS_getrlimit 97
#define SYS_getuid 102
#define SYS_getgid 104
#define SYS_setuid 105
#define SYS_setgid 106
#define SYS_geteuid 107
#define SYS_getegid 108
#define SYS_getppid 110
#define SYS_setpgid 109
#define SYS_getpgid 121
#define SYS_getpgrp 111
#define SYS_setsid 112
#define SYS_getsid 124
#define SYS_setrlimit 160
#define SYS_arch_prctl 158
#define SYS_gettid 186
#define SYS_futex 202
#define SYS_set_tid_address 218
#define SYS_clock_gettime 228
#define SYS_exit_group 231
#define SYS_prlimit64 302
#define SYS_getrandom 318

#define SYS_atto_dns_resolve 500
#define SYS_atto_dns_query 501
#define SYS_atto_dns_resolve6 504
#define SYS_atto_dns_query6 505
#define SYS_atto_net_inject_ra 506
#define SYS_atto_dhcp 502
#define SYS_atto_wifi 503
#define SYS_atto_capget 507
#define SYS_atto_capset 508
#define SYS_atto_setfcap 509

static inline long syscall0(long n) {
  long ret;

  __asm__ volatile("syscall" : "=a"(ret) : "a"(n) : "rcx", "r11", "memory");
  return ret;
}

static inline long syscall1(long n, long a1) {
  long ret;

  __asm__ volatile("syscall"
                   : "=a"(ret)
                   : "a"(n), "D"(a1)
                   : "rcx", "r11", "memory");
  return ret;
}

static inline long syscall2(long n, long a1, long a2) {
  long ret;

  __asm__ volatile("syscall"
                   : "=a"(ret)
                   : "a"(n), "D"(a1), "S"(a2)
                   : "rcx", "r11", "memory");
  return ret;
}

static inline long syscall3(long n, long a1, long a2, long a3) {
  long ret;
  register long r10 __asm__("r10") = 0;

  __asm__ volatile("syscall"
                   : "=a"(ret)
                   : "a"(n), "D"(a1), "S"(a2), "d"(a3), "r"(r10)
                   : "rcx", "r11", "memory");
  return ret;
}

static inline long syscall4(long n, long a1, long a2, long a3, long a4) {
  long ret;
  register long r10 __asm__("r10") = a4;

  __asm__ volatile("syscall"
                   : "=a"(ret)
                   : "a"(n), "D"(a1), "S"(a2), "d"(a3), "r"(r10)
                   : "rcx", "r11", "memory");
  return ret;
}

static inline long syscall6(long n, long a1, long a2, long a3, long a4, long a5,
                            long a6) {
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

long write(int fd, const void *buf, size_t count) {
  return syscall3(SYS_write, (long)fd, (long)buf, (long)count);
}

long read(int fd, void *buf, size_t count) {
  return syscall3(SYS_read, (long)fd, (long)buf, (long)count);
}

long lseek(int fd, long offset, int whence) {
  return syscall3(SYS_lseek, (long)fd, offset, (long)whence);
}

void exit(int status) {
  (void)syscall1(SYS_exit, (long)status);
  __builtin_unreachable();
}

void exit_group(int status) {
  (void)syscall1(SYS_exit_group, (long)status);
  __builtin_unreachable();
}

long execve(const char *path, char *const argv[], char *const envp[]) {
  return syscall3(SYS_execve, (long)path, (long)argv, (long)envp);
}

int open(const char *path, int flags, ...) {
  return (int)syscall3(SYS_open, (long)path, (long)flags, 0);
}

long getdents64(int fd, void *dirp, size_t count) {
  return syscall3(SYS_getdents64, (long)fd, (long)dirp, (long)count);
}

int close(int fd) {
  return (int)syscall1(SYS_close, (long)fd);
}

int fork(void) {
  return (int)syscall0(SYS_fork);
}

int wait4(int pid, int *status, int options, void *rusage) {
  return (int)syscall4(SYS_wait4, (long)pid, (long)status, (long)options,
                       (long)rusage);
}

int wait(int *status) {
  return wait4(-1, status, 0, 0);
}

int waitpid(int pid, int *status, int options) {
  return wait4(pid, status, options, 0);
}

int setpgid(int pid, int pgid) {
  return (int)syscall2(SYS_setpgid, (long)pid, (long)pgid);
}

int getpgid(int pid) {
  return (int)syscall1(SYS_getpgid, (long)pid);
}

int getpgrp(void) {
  return (int)syscall0(SYS_getpgrp);
}

int setsid(void) {
  return (int)syscall0(SYS_setsid);
}

int getsid(int pid) {
  return (int)syscall1(SYS_getsid, (long)pid);
}

int tcgetpgrp(int fd) {
  int pgrp = -1;
  long r = syscall3(SYS_ioctl, (long)fd, 0x540fL, (long)&pgrp);

  if (r < 0)
    return (int)r;
  return pgrp;
}

int tcsetpgrp(int fd, int pgrp) {
  return (int)syscall3(SYS_ioctl, (long)fd, 0x5410L, (long)&pgrp);
}

int ioctl(int fd, unsigned long req, void *arg) {
  return (int)syscall3(SYS_ioctl, (long)fd, (long)req, (long)arg);
}

int getpid(void) {
  return (int)syscall0(SYS_getpid);
}

int getppid(void) {
  return (int)syscall0(SYS_getppid);
}

int gettid(void) {
  return (int)syscall0(SYS_gettid);
}

int getuid(void) {
  return (int)syscall0(SYS_getuid);
}

int geteuid(void) {
  return (int)syscall0(SYS_geteuid);
}

int getgid(void) {
  return (int)syscall0(SYS_getgid);
}

int getegid(void) {
  return (int)syscall0(SYS_getegid);
}

int setuid(unsigned int uid) {
  return (int)syscall1(SYS_setuid, (long)uid);
}

int setgid(unsigned int gid) {
  return (int)syscall1(SYS_setgid, (long)gid);
}

int atto_capget(struct atto_cap_set *caps) {
  return (int)syscall1(SYS_atto_capget, (long)caps);
}

int atto_capset(const struct atto_cap_set *caps) {
  return (int)syscall1(SYS_atto_capset, (long)caps);
}

int atto_setfcap(const char *path, const struct atto_cap_set *caps) {
  return (int)syscall2(SYS_atto_setfcap, (long)path, (long)caps);
}

int getrlimit(int resource, struct rlimit *rlim) {
  return (int)syscall2(SYS_getrlimit, (long)resource, (long)rlim);
}

int setrlimit(int resource, const struct rlimit *rlim) {
  return (int)syscall2(SYS_setrlimit, (long)resource, (long)rlim);
}

int prlimit64(int pid, int resource, const struct rlimit *new_limit,
              struct rlimit *old_limit) {
  return (int)syscall4(SYS_prlimit64, (long)pid, (long)resource,
                       (long)new_limit, (long)old_limit);
}

int pipe(int fds[2]) {
  return (int)syscall1(SYS_pipe, (long)fds);
}

int dup(int oldfd) {
  return (int)syscall1(SYS_dup, (long)oldfd);
}

int dup2(int oldfd, int newfd) {
  return (int)syscall2(SYS_dup2, (long)oldfd, (long)newfd);
}

int chdir(const char *path) {
  return (int)syscall1(SYS_chdir, (long)path);
}

long getcwd(char *buf, size_t size) {
  return syscall2(SYS_getcwd, (long)buf, (long)size);
}

int mkdir(const char *path, unsigned int mode) {
  return (int)syscall2(SYS_mkdir, (long)path, (long)mode);
}

int rmdir(const char *path) {
  return (int)syscall1(SYS_rmdir, (long)path);
}

int unlink(const char *path) {
  return (int)syscall1(SYS_unlink, (long)path);
}

int rename(const char *old_path, const char *new_path) {
  return (int)syscall2(SYS_rename, (long)old_path, (long)new_path);
}

int truncate(const char *path, long length) {
  return (int)syscall2(SYS_truncate, (long)path, length);
}

int ftruncate(int fd, long length) {
  return (int)syscall2(SYS_ftruncate, (long)fd, length);
}

int symlink(const char *target, const char *linkpath) {
  return (int)syscall2(SYS_symlink, (long)target, (long)linkpath);
}

long readlink(const char *path, char *buf, size_t bufsiz) {
  return syscall3(SYS_readlink, (long)path, (long)buf, (long)bufsiz);
}

int lstat(const char *path, struct stat *buf) {
  return (int)syscall2(SYS_lstat, (long)path, (long)buf);
}

int stat(const char *path, struct stat *buf) {
  return (int)syscall2(SYS_stat, (long)path, (long)buf);
}

int fstat(int fd, struct stat *buf) {
  return (int)syscall2(SYS_fstat, (long)fd, (long)buf);
}

int access(const char *path, int mode) {
  return (int)syscall2(SYS_access, (long)path, (long)mode);
}

int kill(int pid, int sig) {
  return (int)syscall2(SYS_kill, (long)pid, (long)sig);
}

struct linux_sigaction {
  unsigned long sa_handler;
  unsigned long sa_flags;
  unsigned long sa_restorer;
  unsigned long sa_mask;
};

unsigned long signal(int sig, unsigned long handler) {
  struct linux_sigaction act;
  struct linux_sigaction old;
  long r;

  memset(&act, 0, sizeof(act));
  act.sa_handler = handler;
  memset(&old, 0, sizeof(old));
  r = syscall4(SYS_rt_sigaction, (long)sig, (long)&act, (long)&old, 8);
  if (r < 0)
    return (unsigned long)-1;
  return old.sa_handler;
}

int sigaction(int sig, const struct atto_sigaction *act,
              struct atto_sigaction *oldact) {
  long r = syscall4(SYS_rt_sigaction, (long)sig, (long)act, (long)oldact, 8);
  if (r < 0)
    return -1;
  return 0;
}

int sigprocmask(int how, const atto_sigset_t *set, atto_sigset_t *oldset) {
  long r = syscall4(SYS_rt_sigprocmask, (long)how, (long)set, (long)oldset, 8);
  if (r < 0)
    return -1;
  return 0;
}

int sigemptyset(atto_sigset_t *set) {
  if (set == NULL)
    return -1;
  set->bits[0] = 0;
  return 0;
}

int sigfillset(atto_sigset_t *set) {
  if (set == NULL)
    return -1;
  set->bits[0] = ~0UL;
  return 0;
}

int sigaddset(atto_sigset_t *set, int sig) {
  if (set == NULL || sig <= 0 || sig >= 64)
    return -1;
  set->bits[0] |= 1UL << (sig - 1);
  return 0;
}

int raise(int sig) {
  return kill(getpid(), sig);
}

int sync(void) {
  return (int)syscall1(SYS_fsync, -1);
}

int socket(int domain, int type, int protocol) {
  return (int)syscall3(SYS_socket, (long)domain, (long)type, (long)protocol);
}

int bind(int fd, const void *address, unsigned int length) {
  return (int)syscall3(SYS_bind, (long)fd, (long)address, (long)length);
}

int connect(int fd, const void *address, unsigned int length) {
  return (int)syscall3(SYS_connect, (long)fd, (long)address, (long)length);
}

long sendto(int fd, const void *buffer, size_t length, int flags,
            const void *address, unsigned int address_length) {
  return syscall6(SYS_sendto, (long)fd, (long)buffer, (long)length, (long)flags,
                  (long)address, (long)address_length);
}

long recvfrom(int fd, void *buffer, size_t length, int flags, void *address,
              unsigned int *address_length) {
  return syscall6(SYS_recvfrom, (long)fd, (long)buffer, (long)length,
                  (long)flags, (long)address, (long)address_length);
}

long send(int fd, const void *buffer, size_t length, int flags) {
  return sendto(fd, buffer, length, flags, 0, 0);
}

long recv(int fd, void *buffer, size_t length, int flags) {
  return recvfrom(fd, buffer, length, flags, 0, 0);
}

int listen(int fd, int backlog) {
  return (int)syscall2(SYS_listen, (long)fd, (long)backlog);
}

int accept(int fd, void *address, unsigned int *length) {
  return (int)syscall3(SYS_accept, (long)fd, (long)address, (long)length);
}

unsigned short htons(unsigned short value) {
  return __builtin_bswap16(value);
}

unsigned short ntohs(unsigned short value) {
  return __builtin_bswap16(value);
}

unsigned int htonl(unsigned int value) {
  return __builtin_bswap32(value);
}

unsigned int ntohl(unsigned int value) {
  return __builtin_bswap32(value);
}

int dhcp(uint32_t *ip, uint32_t *netmask, uint32_t *gateway, uint32_t *dns) {
  return (int)syscall6(SYS_atto_dhcp, (long)ip, (long)netmask, (long)gateway,
                       (long)dns, 0, 0);
}

int dhcp_on(const char *device, uint32_t *ip, uint32_t *netmask,
            uint32_t *gateway, uint32_t *dns) {
  return (int)syscall6(SYS_atto_dhcp, (long)ip, (long)netmask, (long)gateway,
                       (long)dns, (long)device, 0);
}

int dns_resolve(const char *name, uint32_t *address) {
  return (int)syscall2(SYS_atto_dns_resolve, (long)name, (long)address);
}

int dns_query(const char *name, uint32_t server, uint32_t *address) {
  return (int)syscall3(SYS_atto_dns_query, (long)name, (long)server,
                       (long)address);
}

int dns_resolve6(const char *name, uint8_t address[16]) {
  return (int)syscall2(SYS_atto_dns_resolve6, (long)name, (long)address);
}

int dns_query6(const char *name, uint32_t server, uint8_t address[16]) {
  return (int)syscall3(SYS_atto_dns_query6, (long)name, (long)server,
                       (long)address);
}

int net_inject_ra(const void *packet, unsigned int length) {
  return (int)syscall2(SYS_atto_net_inject_ra, (long)packet, (long)length);
}

int atto_wifi(int cmd) {
  return (int)syscall1(SYS_atto_wifi, (long)cmd);
}

int fcntl(int fd, int cmd, long arg) {
  return (int)syscall3(SYS_fcntl, (long)fd, (long)cmd, arg);
}

int select(int nfds, uint64_t *readfds, uint64_t *writefds, uint64_t *exceptfds,
           struct timeval *timeout) {
  return (int)syscall6(SYS_select, (long)nfds, (long)readfds, (long)writefds,
                       (long)exceptfds, (long)timeout, 0);
}

int poll(struct pollfd *fds, unsigned int nfds, int timeout) {
  return (int)syscall3(SYS_poll, (long)fds, (long)nfds, (long)timeout);
}

int nanosleep(const struct timespec *req, struct timespec *rem) {
  return (int)syscall2(SYS_nanosleep, (long)req, (long)rem);
}

int clock_gettime(int clock_id, struct timespec *tp) {
  return (int)syscall2(SYS_clock_gettime, (long)clock_id, (long)tp);
}

int setsockopt(int fd, int level, int option, const void *value,
               unsigned int length) {
  return (int)syscall6(SYS_setsockopt, (long)fd, (long)level, (long)option,
                       (long)value, (long)length, 0);
}

int getsockopt(int fd, int level, int option, void *value,
               unsigned int *length) {
  return (int)syscall6(SYS_getsockopt, (long)fd, (long)level, (long)option,
                       (long)value, (long)length, 0);
}

int getsockname(int fd, void *address, unsigned int *length) {
  return (int)syscall3(SYS_getsockname, (long)fd, (long)address, (long)length);
}

int getpeername(int fd, void *address, unsigned int *length) {
  return (int)syscall3(SYS_getpeername, (long)fd, (long)address, (long)length);
}

void *mmap(void *addr, size_t length, int prot, int flags, int fd,
           long offset) {
  long r = syscall6(SYS_mmap, (long)addr, (long)length, (long)prot, (long)flags,
                    (long)fd, offset);
  if (r < 0)
    return (void *)-1;
  return (void *)r;
}

int munmap(void *addr, size_t length) {
  return (int)syscall2(SYS_munmap, (long)addr, (long)length);
}

int msync(void *addr, size_t length, int flags) {
  return (int)syscall3(SYS_msync, (long)addr, (long)length, (long)flags);
}

int brk(void *addr) {
  long r = syscall1(SYS_brk, (long)addr);
  if (addr == 0)
    return (int)r;
  return r == (long)addr ? 0 : -1;
}

int arch_prctl(int code, unsigned long addr) {
  return (int)syscall2(SYS_arch_prctl, (long)code, (long)addr);
}

long clone_thread(void (*entry)(void *), void *stack_top, void *arg,
                  unsigned long tls_base, uint32_t *ctid) {
  unsigned long *sp = (unsigned long *)stack_top;
  long ret;
  const unsigned long flags = 0x00000100UL | /* CLONE_VM */
                              0x00000200UL | /* CLONE_FS */
                              0x00000400UL | /* CLONE_FILES */
                              0x00000800UL | /* CLONE_SIGHAND */
                              0x00010000UL | /* CLONE_THREAD */
                              0x00080000UL | /* CLONE_SETTLS */
                              0x00200000UL | /* CLONE_CHILD_CLEARTID */
                              0x01000000UL;  /* CLONE_CHILD_SETTID */
  register long r10 __asm__("r10") = (long)ctid;
  register long r8 __asm__("r8") = (long)tls_base;

  if (sp == 0)
    return -1;

  /* Push arg and entry for the child. */
  sp -= 1;
  *sp = (unsigned long)arg;
  sp -= 1;
  *sp = (unsigned long)entry;

  __asm__ volatile("syscall\n\t"
                   "testq %%rax, %%rax\n\t"
                   "jnz 1f\n\t"
                   "xorl %%ebp, %%ebp\n\t"
                   "popq %%rax\n\t"
                   "popq %%rdi\n\t"
                   "andq $-16, %%rsp\n\t"
                   "callq *%%rax\n\t"
                   "movl %%eax, %%edi\n\t"
                   "movl $60, %%eax\n\t"
                   "syscall\n\t"
                   "hlt\n"
                   "1:\n"
                   : "=a"(ret)
                   : "a"(SYS_clone), "D"((long)flags), "S"((long)sp),
                     "d"((long)ctid), "r"(r10), "r"(r8)
                   : "rcx", "r11", "memory");
  return ret;
}

int futex_wait(volatile uint32_t *uaddr, uint32_t expected) {
  return (int)syscall6(SYS_futex, (long)uaddr, 0, (long)expected, 0, 0, 0);
}

int futex_wake(volatile uint32_t *uaddr, uint32_t count) {
  return (int)syscall6(SYS_futex, (long)uaddr, 1, (long)count, 0, 0, 0);
}

void thread_exit(int status) {
  (void)syscall1(SYS_exit, (long)status);
  __builtin_unreachable();
}

int set_fs_base(unsigned long base) {
  return arch_prctl(ARCH_SET_FS, base);
}
