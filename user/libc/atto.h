/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stddef.h>
#include <stdint.h>

#define O_RDONLY 0
#define O_WRONLY 1
#define O_RDWR 2
#define O_CREAT 0100
#define O_NONBLOCK 00004000
#define O_NOFOLLOW 00400000

#define F_GETFL 3
#define F_SETFL 4

#define SOL_SOCKET 1
#define SO_REUSEADDR 2
#define SO_ERROR 4
#define SO_RCVTIMEO 20
#define SO_SNDTIMEO 21

#define CLOCK_REALTIME 0
#define CLOCK_MONOTONIC 1

#define POLLIN 0x001
#define POLLOUT 0x004
#define POLLERR 0x008
#define POLLHUP 0x010
#define POLLNVAL 0x020

#define AF_INET 2
#define AF_INET6 10
#define SOCK_STREAM 1
#define SOCK_DGRAM 2
#define IPPROTO_ICMP 1
#define IPPROTO_UDP 17
#define IPPROTO_ICMPV6 58
#define MSG_DONTWAIT 0x40

#define AT_FDCWD -100
#define AT_SYMLINK_NOFOLLOW 0x100

#define PROT_READ 0x1
#define PROT_WRITE 0x2
#define PROT_EXEC 0x4
#define MAP_PRIVATE 0x02
#define MAP_ANONYMOUS 0x20

#define ARCH_SET_FS 0x1002
#define ARCH_GET_FS 0x1003

struct sockaddr_in {
  uint16_t sin_family;
  uint16_t sin_port;
  uint32_t sin_addr;
  uint8_t sin_zero[8];
};

struct sockaddr_in6 {
  uint16_t sin6_family;
  uint16_t sin6_port;
  uint32_t sin6_flowinfo;
  uint8_t sin6_addr[16];
  uint32_t sin6_scope_id;
};

#define IPV4(a, b, c, d)                                                       \
  ((uint32_t)(a) | ((uint32_t)(b) << 8) | ((uint32_t)(c) << 16) |              \
   ((uint32_t)(d) << 24))

#define S_IFMT 0170000
#define S_IFDIR 0040000
#define S_IFREG 0100000
#define S_IFBLK 0060000
#define S_IFLNK 0120000

#define STAT_TYPE_DIR 1
#define STAT_TYPE_FILE 2
#define STAT_TYPE_BLOCK 3
#define STAT_TYPE_SYMLINK 4

#define SIGINT 2
#define SIGKILL 9
#define SIGSEGV 11
#define SIGTERM 15
#define SIGCHLD 17
#define SIGCONT 18
#define SIGSTOP 19
#define SIGTSTP 20
#define SIGTTIN 21
#define SIGTTOU 22
#define SIGUSR1 10
#define SIGUSR2 12

#define WNOHANG 1
#define WUNTRACED 2
#define WCONTINUED 8

#define WIFEXITED(status) (((status) & 0x7f) == 0)
#define WEXITSTATUS(status) (((status) >> 8) & 0xff)
#define WIFSIGNALED(status)                                                    \
  (((((status) & 0x7f) + 1) >> 1) > 0 && ((status) & 0x7f) != 0x7f)
#define WTERMSIG(status) ((status) & 0x7f)
#define WIFSTOPPED(status) (((status) & 0xff) == 0x7f)
#define WSTOPSIG(status) (((status) >> 8) & 0xff)
#define WIFCONTINUED(status) ((status) == 0xffff)

#define SIG_DFL 0UL
#define SIG_IGN 1UL

#define SA_NOCLDSTOP 1U
#define SA_SIGINFO 4U
#define SA_RESTORER 0x04000000U
#define SA_NODEFER 0x40000000U
#define SA_RESETHAND 0x80000000U

#define SIG_BLOCK 0
#define SIG_UNBLOCK 1
#define SIG_SETMASK 2

struct stat {
  uint64_t st_dev;
  uint64_t st_ino;
  uint64_t st_nlink;
  uint32_t st_mode;
  uint32_t st_uid;
  uint32_t st_gid;
  uint32_t __pad0;
  uint64_t st_rdev;
  int64_t st_size;
  int64_t st_blksize;
  int64_t st_blocks;
  uint64_t st_atime;
  uint64_t st_atime_nsec;
  uint64_t st_mtime;
  uint64_t st_mtime_nsec;
  uint64_t st_ctime;
  uint64_t st_ctime_nsec;
  int64_t __unused[3];
};

struct timespec {
  int64_t tv_sec;
  int64_t tv_nsec;
};

struct timeval {
  int64_t tv_sec;
  int64_t tv_usec;
};

struct pollfd {
  int fd;
  short events;
  short revents;
};

size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
int strncmp(const char *a, const char *b, size_t n);
int memcmp(const void *left, const void *right, size_t count);
void *memcpy(void *dst, const void *src, size_t n);
void *memset(void *dst, int c, size_t n);
char *strchr(const char *s, int c);

long write(int fd, const void *buf, size_t count);
long read(int fd, void *buf, size_t count);
long lseek(int fd, long offset, int whence);
void exit(int status) __attribute__((noreturn));
long execve(const char *path, char *const argv[], char *const envp[]);
int open(const char *path, int flags, ...);
int ioctl(int fd, unsigned long req, void *arg);
int close(int fd);
int fork(void);
int wait(int *status);
int wait4(int pid, int *status, int options, void *rusage);
int waitpid(int pid, int *status, int options);
int setpgid(int pid, int pgid);
int getpgid(int pid);
int getpgrp(void);
int setsid(void);
int getsid(int pid);
int tcgetpgrp(int fd);
int tcsetpgrp(int fd, int pgrp);
int getpid(void);
int getppid(void);
int gettid(void);
int getuid(void);
int geteuid(void);
int getgid(void);
int getegid(void);
int setuid(unsigned int uid);
int setgid(unsigned int gid);
int pipe(int fds[2]);
int dup(int oldfd);
int dup2(int oldfd, int newfd);
int chdir(const char *path);
long getcwd(char *buf, size_t size);
int mkdir(const char *path, unsigned int mode);
int rmdir(const char *path);
int unlink(const char *path);
int rename(const char *old_path, const char *new_path);
int truncate(const char *path, long length);
int ftruncate(int fd, long length);
int symlink(const char *target, const char *linkpath);
long readlink(const char *path, char *buf, size_t bufsiz);
int lstat(const char *path, struct stat *buf);
int stat(const char *path, struct stat *buf);
int fstat(int fd, struct stat *buf);
int access(const char *path, int mode);
long getdents64(int fd, void *dirp, size_t count);
typedef struct atto_sigset {
  unsigned long bits[1];
} atto_sigset_t;

typedef struct atto_siginfo {
  int si_signo;
  int si_errno;
  int si_code;
  int __pad0;
  unsigned char __pad[128 - 16];
} atto_siginfo_t;

struct atto_sigaction {
  void (*sa_handler)(int);
  unsigned long sa_flags;
  void (*sa_restorer)(void);
  unsigned long sa_mask;
};

int kill(int pid, int sig);
unsigned long signal(int sig, unsigned long handler);
int sigaction(int sig, const struct atto_sigaction *act,
              struct atto_sigaction *oldact);
int sigprocmask(int how, const atto_sigset_t *set, atto_sigset_t *oldset);
int sigemptyset(atto_sigset_t *set);
int sigfillset(atto_sigset_t *set);
int sigaddset(atto_sigset_t *set, int sig);
int raise(int sig);
int sync(void);
int socket(int domain, int type, int protocol);
int bind(int fd, const void *address, unsigned int length);
int connect(int fd, const void *address, unsigned int length);
long sendto(int fd, const void *buffer, size_t length, int flags,
            const void *address, unsigned int address_length);
long recvfrom(int fd, void *buffer, size_t length, int flags, void *address,
              unsigned int *address_length);
long send(int fd, const void *buffer, size_t length, int flags);
long recv(int fd, void *buffer, size_t length, int flags);
int listen(int fd, int backlog);
int accept(int fd, void *address, unsigned int *length);
unsigned short htons(unsigned short value);
unsigned short ntohs(unsigned short value);
unsigned int htonl(unsigned int value);
unsigned int ntohl(unsigned int value);
int dhcp(uint32_t *ip, uint32_t *netmask, uint32_t *gateway, uint32_t *dns);
int dhcp_on(const char *device, uint32_t *ip, uint32_t *netmask,
            uint32_t *gateway, uint32_t *dns);
int dns_resolve(const char *name, uint32_t *address);
int dns_resolve6(const char *name, uint8_t address[16]);

#define ATTO_WIFI_CMD_INIT 1
#define ATTO_WIFI_CMD_DIAG 2
#define ATTO_WIFI_CMD_PATH 3
int atto_wifi(int cmd);

#define ATTO_CAP_CHOWN 0
#define ATTO_CAP_DAC_OVERRIDE 1
#define ATTO_CAP_DAC_READ_SEARCH 2
#define ATTO_CAP_FOWNER 3
#define ATTO_CAP_KILL 5
#define ATTO_CAP_SETGID 6
#define ATTO_CAP_SETUID 7
#define ATTO_CAP_NET_ADMIN 12
#define ATTO_CAP_SYS_MODULE 16
#define ATTO_CAP_SYS_RAWIO 17
#define ATTO_CAP_SYS_ADMIN 21
#define ATTO_CAP_SYS_RESOURCE 24

#define ATTO_CAP_BIT(n) (1ULL << (n))

struct atto_cap_set {
  uint64_t effective;
  uint64_t permitted;
  uint64_t inheritable;
};

int atto_capget(struct atto_cap_set *caps);
int atto_capset(const struct atto_cap_set *caps);
int atto_setfcap(const char *path, const struct atto_cap_set *caps);

#define RLIMIT_CPU 0
#define RLIMIT_FSIZE 1
#define RLIMIT_DATA 2
#define RLIMIT_STACK 3
#define RLIMIT_CORE 4
#define RLIMIT_RSS 5
#define RLIMIT_NPROC 6
#define RLIMIT_NOFILE 7
#define RLIMIT_AS 9
#define RLIM_INFINITY ((unsigned long long)~0ULL)

struct rlimit {
  unsigned long long rlim_cur;
  unsigned long long rlim_max;
};

int getrlimit(int resource, struct rlimit *rlim);
int setrlimit(int resource, const struct rlimit *rlim);
int prlimit64(int pid, int resource, const struct rlimit *new_limit,
              struct rlimit *old_limit);
int net_inject_ra(const void *packet, unsigned int length);
int dns_query(const char *name, uint32_t server, uint32_t *address);
int dns_query6(const char *name, uint32_t server, uint8_t address[16]);
int fcntl(int fd, int cmd, long arg);
int select(int nfds, uint64_t *readfds, uint64_t *writefds, uint64_t *exceptfds,
           struct timeval *timeout);
int poll(struct pollfd *fds, unsigned int nfds, int timeout);
int nanosleep(const struct timespec *req, struct timespec *rem);
int clock_gettime(int clock_id, struct timespec *tp);
int setsockopt(int fd, int level, int option, const void *value,
               unsigned int length);
int getsockopt(int fd, int level, int option, void *value,
               unsigned int *length);
int getsockname(int fd, void *address, unsigned int *length);
int getpeername(int fd, void *address, unsigned int *length);
long clone_thread(void (*entry)(void *), void *stack_top, void *arg,
                  unsigned long tls_base, uint32_t *ctid);
int futex_wait(volatile uint32_t *uaddr, uint32_t expected);
int futex_wake(volatile uint32_t *uaddr, uint32_t count);
void thread_exit(int status) __attribute__((noreturn));
int set_fs_base(unsigned long base);
int arch_prctl(int code, unsigned long addr);
void *mmap(void *addr, size_t length, int prot, int flags, int fd, long offset);
int munmap(void *addr, size_t length);
int msync(void *addr, size_t length, int flags);
int brk(void *addr);
void exit_group(int status) __attribute__((noreturn));

int puts(const char *s);
int putchar(int c);
