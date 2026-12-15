/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdint.h>

/*
 * Linux x86_64 syscall numbers used by atto.
 * This is the user-visible ABI; the historical atto numbering is gone.
 */
#define SYS_read 0
#define SYS_write 1
#define SYS_open 2
#define SYS_close 3
#define SYS_stat 4
#define SYS_fstat 5
#define SYS_lstat 6
#define SYS_poll 7
#define SYS_lseek 8
#define SYS_mmap 9
#define SYS_mprotect 10
#define SYS_munmap 11
#define SYS_msync 26
#define SYS_brk 12
#define SYS_rt_sigaction 13
#define SYS_rt_sigprocmask 14
#define SYS_rt_sigreturn 15
#define SYS_ioctl 16
#define SYS_readv 19
#define SYS_writev 20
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
#define SYS_sendmsg 46
#define SYS_recvmsg 47
#define SYS_shutdown 48
#define SYS_bind 49
#define SYS_listen 50
#define SYS_getsockname 51
#define SYS_getpeername 52
#define SYS_setsockopt 54
#define SYS_getsockopt 55
#define SYS_clone 56
#define SYS_fork 57
#define SYS_vfork 58
#define SYS_execve 59
#define SYS_exit 60
#define SYS_wait4 61
#define SYS_kill 62
#define SYS_mount 165
#define SYS_umount2 166
#define SYS_uname 63
#define SYS_fcntl 72
#define SYS_fsync 74
#define SYS_truncate 76
#define SYS_ftruncate 77
#define SYS_getdents 78
#define SYS_getcwd 79
#define SYS_chdir 80
#define SYS_rename 82
#define SYS_mkdir 83
#define SYS_rmdir 84
#define SYS_creat 85
#define SYS_link 86
#define SYS_unlink 87
#define SYS_symlink 88
#define SYS_readlink 89
#define SYS_chmod 90
#define SYS_fchmod 91
#define SYS_chown 92
#define SYS_fchown 93
#define SYS_umask 95
#define SYS_gettimeofday 96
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
#define SYS_getresuid 118
#define SYS_getresgid 120
#define SYS_rt_sigpending 127
#define SYS_setrlimit 160
#define SYS_arch_prctl 158
#define SYS_gettid 186
#define SYS_futex 202
#define SYS_sethostname 170
#define SYS_setdomainname 171
#define SYS_getdents64 217
#define SYS_set_tid_address 218
#define SYS_clock_gettime 228
#define SYS_clock_getres 229
#define SYS_clock_nanosleep 230
#define SYS_exit_group 231
#define SYS_tgkill 234
#define SYS_openat 257
#define SYS_mkdirat 258
#define SYS_newfstatat 262
#define SYS_unlinkat 263
#define SYS_renameat 264
#define SYS_linkat 265
#define SYS_symlinkat 266
#define SYS_readlinkat 267
#define SYS_fchmodat 268
#define SYS_faccessat 269
#define SYS_epoll_wait 232
#define SYS_epoll_ctl 233
#define SYS_pselect6 270
#define SYS_ppoll 271
#define SYS_unshare 272
#define SYS_setns 308
#define SYS_set_robust_list 273
#define SYS_get_robust_list 274
#define SYS_epoll_pwait 281
#define SYS_timerfd_create 283
#define SYS_eventfd 284
#define SYS_timerfd_settime 286
#define SYS_timerfd_gettime 287
#define SYS_eventfd2 290
#define SYS_epoll_create1 291
#define SYS_dup3 292
#define SYS_pipe2 293
#define SYS_prlimit64 302
#define SYS_getrandom 318

#define SYS_atto_cgroup 450
#define ATTO_CGROUP_NEW 1
#define ATTO_CGROUP_JOIN 2
#define ATTO_CGROUP_SET 3
#define ATTO_CGROUP_KILL 4
#define ATTO_CGROUP_SET_PIDS_MAX 1
#define ATTO_CGROUP_SET_MEM_MAX 2
#define ATTO_CGROUP_SET_CPU_MAX 3
#define SYS_statx 332
#define SYS_faccessat2 439

/* atto extension syscalls kept on a Linux-reserved private range for tests. */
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

#define ATTO_WIFI_CMD_INIT 1
#define ATTO_WIFI_CMD_DIAG 2
#define ATTO_WIFI_CMD_PATH 3

#define AT_FDCWD -100
#define AT_SYMLINK_NOFOLLOW 0x100
#define AT_REMOVEDIR 0x200

#define LINUX_O_RDONLY 0
#define LINUX_O_WRONLY 1
#define LINUX_O_RDWR 2
#define LINUX_O_CREAT 0100
#define LINUX_O_EXCL 0200
#define LINUX_O_TRUNC 01000
#define LINUX_O_APPEND 02000
#define LINUX_O_NONBLOCK 04000
#define LINUX_O_CLOEXEC 02000000

#define LINUX_AF_INET 2
#define LINUX_AF_INET6 10

#define LINUX_PROT_READ 0x1
#define LINUX_PROT_WRITE 0x2
#define LINUX_PROT_EXEC 0x4
#define LINUX_MAP_SHARED 0x01
#define LINUX_MAP_PRIVATE 0x02
#define LINUX_MAP_FIXED 0x10
#define LINUX_MAP_ANONYMOUS 0x20

#define ARCH_SET_FS 0x1002
#define ARCH_GET_FS 0x1003

#define LINUX_CLOCK_REALTIME 0
#define LINUX_CLOCK_MONOTONIC 1

#define LINUX_F_DUPFD 0
#define LINUX_F_GETFD 1
#define LINUX_F_SETFD 2
#define LINUX_F_GETFL 3
#define LINUX_F_SETFL 4
#define LINUX_F_DUPFD_CLOEXEC 1030

#define LINUX_FD_CLOEXEC 1

#define LINUX_POLLIN 0x0001
#define LINUX_POLLPRI 0x0002
#define LINUX_POLLOUT 0x0004
#define LINUX_POLLERR 0x0008
#define LINUX_POLLHUP 0x0010
#define LINUX_POLLNVAL 0x0020
#define LINUX_POLLRDHUP 0x2000

#define LINUX_EFD_SEMAPHORE 00000001
#define LINUX_EFD_CLOEXEC 02000000
#define LINUX_EFD_NONBLOCK 00004000

#define LINUX_TFD_CLOEXEC 02000000
#define LINUX_TFD_NONBLOCK 00004000
#define LINUX_TFD_TIMER_ABSTIME 1

#define LINUX_EPOLL_CLOEXEC 02000000
#define LINUX_EPOLL_CTL_ADD 1
#define LINUX_EPOLL_CTL_DEL 2
#define LINUX_EPOLL_CTL_MOD 3

#define LINUX_EPOLLIN 0x00000001U
#define LINUX_EPOLLPRI 0x00000002U
#define LINUX_EPOLLOUT 0x00000004U
#define LINUX_EPOLLERR 0x00000008U
#define LINUX_EPOLLHUP 0x00000010U
#define LINUX_EPOLLRDHUP 0x00002000U
#define LINUX_EPOLLONESHOT (1U << 30)
#define LINUX_EPOLLET (1U << 31)

struct linux_epoll_event {
  uint32_t events;
  uint64_t data;
} __attribute__((packed));

#define WNOHANG 1
#define WUNTRACED 2
#define WCONTINUED 8

#define LINUX_TCGETS 0x5401
#define LINUX_TCSETS 0x5402
#define LINUX_TCSETSW 0x5403
#define LINUX_TCSETSF 0x5404
#define LINUX_TIOCGPGRP 0x540f
#define LINUX_TIOCSPGRP 0x5410
#define LINUX_TIOCGWINSZ 0x5413
#define LINUX_TIOCSWINSZ 0x5414

struct linux_timespec {
  int64_t tv_sec;
  int64_t tv_nsec;
};

struct linux_timeval {
  int64_t tv_sec;
  int64_t tv_usec;
};

struct linux_timezone {
  int tz_minuteswest;
  int tz_dsttime;
};

struct linux_stat {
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

struct linux_dirent64 {
  uint64_t d_ino;
  int64_t d_off;
  uint16_t d_reclen;
  uint8_t d_type;
  char d_name[];
};

#define LINUX_DT_UNKNOWN 0
#define LINUX_DT_DIR 4
#define LINUX_DT_REG 8
#define LINUX_DT_BLK 6
#define LINUX_DT_CHR 2
#define LINUX_DT_LNK 10

struct linux_pollfd {
  int fd;
  short events;
  short revents;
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
  struct linux_timeval ru_utime;
  struct linux_timeval ru_stime;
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

#define LINUX_SIGSET_BYTES 8

struct linux_sigaction {
  uint64_t sa_handler;
  uint64_t sa_flags;
  uint64_t sa_restorer;
  uint64_t sa_mask;
};

/* clone flags (subset) */
#define LINUX_CLONE_VM 0x00000100
#define LINUX_CLONE_FS 0x00000200
#define LINUX_CLONE_FILES 0x00000400
#define LINUX_CLONE_SIGHAND 0x00000800
#define LINUX_CLONE_NEWNS 0x00020000
#define LINUX_CLONE_THREAD 0x00010000
#define LINUX_CLONE_SETTLS 0x00080000
#define LINUX_CLONE_PARENT_SETTID 0x00100000
#define LINUX_CLONE_CHILD_CLEARTID 0x00200000
#define LINUX_CLONE_CHILD_SETTID 0x01000000
#define LINUX_CLONE_NEWUTS 0x04000000
#define LINUX_CLONE_NEWIPC 0x08000000
#define LINUX_CLONE_NEWPID 0x20000000

#define LINUX_FUTEX_WAIT 0
#define LINUX_FUTEX_WAKE 1
#define LINUX_FUTEX_PRIVATE_FLAG 128
#define LINUX_FUTEX_WAIT_PRIVATE (LINUX_FUTEX_WAIT | LINUX_FUTEX_PRIVATE_FLAG)
#define LINUX_FUTEX_WAKE_PRIVATE (LINUX_FUTEX_WAKE | LINUX_FUTEX_PRIVATE_FLAG)

/*
 * Linux x86_64 signal frame structures.
 * Layout follows the Linux userspace ABI for rt_sigreturn.
 */

typedef struct linux_stack {
  void *ss_sp;
  int ss_flags;
  uint64_t ss_size;
} linux_stack_t;

typedef struct linux_siginfo {
  int si_signo;
  int si_errno;
  int si_code;
  int __pad0;
  union {
    char __pad[128 - 16];
    struct {
      int pid;
      uint32_t uid;
    } _kill;
    struct {
      int pid;
      uint32_t uid;
      int status;
      int utime;
      int stime;
    } _sigchld;
    struct {
      void *addr;
      short addr_lsb;
      char __pad2[6];
    } _sigfault;
  } _sifields;
} linux_siginfo_t;

struct linux_fpstate {
  uint16_t cwd;
  uint16_t swd;
  uint16_t twd;
  uint16_t fop;
  uint64_t rip;
  uint64_t rdp;
  uint32_t mxcsr;
  uint32_t mxcsr_mask;
  uint32_t st_space[32];
  uint32_t xmm_space[64];
  uint32_t __reserved2[24];
};

struct linux_sigcontext {
  uint64_t r8;
  uint64_t r9;
  uint64_t r10;
  uint64_t r11;
  uint64_t r12;
  uint64_t r13;
  uint64_t r14;
  uint64_t r15;
  uint64_t rdi;
  uint64_t rsi;
  uint64_t rbp;
  uint64_t rbx;
  uint64_t rdx;
  uint64_t rax;
  uint64_t rcx;
  uint64_t rsp;
  uint64_t rip;
  uint64_t eflags;
  uint16_t cs;
  uint16_t gs;
  uint16_t fs;
  uint16_t __pad0;
  uint64_t err;
  uint64_t trapno;
  uint64_t oldmask;
  uint64_t cr2;
  uint64_t fpstate; /* pointer to struct linux_fpstate */
  uint64_t reserved1[8];
};

struct linux_ucontext {
  uint64_t uc_flags;
  struct linux_ucontext *uc_link;
  linux_stack_t uc_stack;
  struct linux_sigcontext uc_mcontext;
  uint64_t uc_sigmask[16];
};

struct linux_rt_sigframe {
  char *pretcode;
  struct linux_ucontext uc;
  linux_siginfo_t info;
  struct linux_fpstate fpstate;
};
