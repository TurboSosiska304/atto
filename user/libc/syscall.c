/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "atto.h"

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
  return syscall3(1, (long)fd, (long)buf, (long)count);
}

long read(int fd, void *buf, size_t count) {
  return syscall3(3, (long)fd, (long)buf, (long)count);
}

void exit(int status) {
  (void)syscall1(2, (long)status);
  __builtin_unreachable();
}

long execve(const char *path, char *const argv[], char *const envp[]) {
  return syscall4(4, (long)path, (long)argv, 0, (long)envp);
}

int open(const char *path, int flags) {
  return (int)syscall2(5, (long)path, (long)flags);
}

int close(int fd) {
  return (int)syscall1(6, (long)fd);
}

int fork(void) {
  return (int)syscall0(7);
}

int wait(int *status) {
  return (int)syscall1(8, (long)status);
}

int getpid(void) {
  return (int)syscall0(9);
}

int getuid(void) {
  return (int)syscall0(10);
}

int setuid(unsigned int uid) {
  return (int)syscall1(11, (long)uid);
}

int pipe(int fds[2]) {
  return (int)syscall1(12, (long)fds);
}

int dup(int oldfd) {
  return (int)syscall1(13, (long)oldfd);
}

int dup2(int oldfd, int newfd) {
  return (int)syscall2(14, (long)oldfd, (long)newfd);
}

int chdir(const char *path) {
  return (int)syscall1(15, (long)path);
}

long getcwd(char *buf, size_t size) {
  return syscall2(16, (long)buf, (long)size);
}

int mkdir(const char *path, unsigned int mode) {
  return (int)syscall2(17, (long)path, (long)mode);
}

int unlink(const char *path) {
  return (int)syscall1(18, (long)path);
}

int stat(const char *path, struct stat *buf) {
  return (int)syscall2(19, (long)path, (long)buf);
}

int kill(int pid, int sig) {
  return (int)syscall2(20, (long)pid, (long)sig);
}

unsigned long signal(int sig, unsigned long handler) {
  return (unsigned long)syscall2(21, (long)sig, (long)handler);
}

int sync(void) {
  return (int)syscall0(22);
}

int socket(int domain, int type, int protocol) {
  return (int)syscall3(23, (long)domain, (long)type, (long)protocol);
}

int bind(int fd, const void *address, unsigned int length) {
  return (int)syscall3(24, (long)fd, (long)address, (long)length);
}

int connect(int fd, const void *address, unsigned int length) {
  return (int)syscall3(25, (long)fd, (long)address, (long)length);
}

long sendto(int fd, const void *buffer, size_t length, int flags,
            const void *address, unsigned int address_length) {
  return syscall6(26, (long)fd, (long)buffer, (long)length, (long)flags,
                  (long)address, (long)address_length);
}

long recvfrom(int fd, void *buffer, size_t length, int flags, void *address,
              unsigned int *address_length) {
  return syscall6(27, (long)fd, (long)buffer, (long)length, (long)flags,
                  (long)address, (long)address_length);
}

long send(int fd, const void *buffer, size_t length, int flags) {
  return syscall4(28, (long)fd, (long)buffer, (long)length, (long)flags);
}

long recv(int fd, void *buffer, size_t length, int flags) {
  return syscall4(29, (long)fd, (long)buffer, (long)length, (long)flags);
}

int listen(int fd, int backlog) {
  return (int)syscall2(30, (long)fd, (long)backlog);
}

int accept(int fd, void *address, unsigned int *length) {
  return (int)syscall3(31, (long)fd, (long)address, (long)length);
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
  return (int)syscall4(32, (long)ip, (long)netmask, (long)gateway, (long)dns);
}

int dns_resolve(const char *name, uint32_t *address) {
  return (int)syscall2(33, (long)name, (long)address);
}

int dns_query(const char *name, uint32_t server, uint32_t *address) {
  return (int)syscall3(34, (long)name, (long)server, (long)address);
}

int fcntl(int fd, int cmd, long arg) {
  return (int)syscall3(37, (long)fd, (long)cmd, arg);
}

int select(int nfds, uint64_t *readfds, uint64_t *writefds, uint64_t *exceptfds,
           struct timeval *timeout) {
  return (int)syscall6(35, (long)nfds, (long)readfds, (long)writefds,
                       (long)exceptfds, (long)timeout, 0);
}

int poll(struct pollfd *fds, unsigned int nfds, int timeout) {
  return (int)syscall3(36, (long)fds, (long)nfds, (long)timeout);
}

int nanosleep(const struct timespec *req, struct timespec *rem) {
  return (int)syscall2(38, (long)req, (long)rem);
}

int clock_gettime(int clock_id, struct timespec *tp) {
  return (int)syscall2(39, (long)clock_id, (long)tp);
}

int setsockopt(int fd, int level, int option, const void *value,
               unsigned int length) {
  return (int)syscall6(40, (long)fd, (long)level, (long)option, (long)value,
                       (long)length, 0);
}

int getsockopt(int fd, int level, int option, void *value,
               unsigned int *length) {
  return (int)syscall6(41, (long)fd, (long)level, (long)option, (long)value,
                       (long)length, 0);
}

int getsockname(int fd, void *address, unsigned int *length) {
  return (int)syscall3(42, (long)fd, (long)address, (long)length);
}

int getpeername(int fd, void *address, unsigned int *length) {
  return (int)syscall3(43, (long)fd, (long)address, (long)length);
}

long clone_thread(void (*entry)(void *), void *stack_top, void *arg,
                  unsigned long tls_base, uint32_t *ctid) {
  register long r10 __asm__("r10") = (long)tls_base;
  register long r8 __asm__("r8") = (long)ctid;
  long ret;

  __asm__ volatile("syscall"
                   : "=a"(ret)
                   : "a"(44), "D"((long)entry), "S"((long)stack_top),
                     "d"((long)arg), "r"(r10), "r"(r8)
                   : "rcx", "r11", "memory");
  return ret;
}

int futex_wait(volatile uint32_t *uaddr, uint32_t expected) {
  return (int)syscall3(45, (long)uaddr, 0, (long)expected);
}

int futex_wake(volatile uint32_t *uaddr, uint32_t count) {
  return (int)syscall3(45, (long)uaddr, 1, (long)count);
}

void thread_exit(int status) {
  (void)syscall1(46, (long)status);
  __builtin_unreachable();
}

int set_fs_base(unsigned long base) {
  return (int)syscall1(47, (long)base);
}
