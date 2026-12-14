/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/atto.h"

static int g_fail;

static void msg(const char *s) {
  (void)write(1, s, strlen(s));
}

static void putnum(long n) {
  char buf[32];
  unsigned int i = 0;
  unsigned long u = n < 0 ? (unsigned long)-n : (unsigned long)n;

  if (n < 0)
    (void)write(1, "-", 1);
  if (u == 0)
    buf[i++] = '0';
  while (u > 0 && i < sizeof(buf)) {
    buf[i++] = (char)('0' + (u % 10));
    u /= 10;
  }
  while (i > 0)
    (void)write(1, &buf[--i], 1);
}

static void ok(const char *name) {
  msg("MUXTEST OK ");
  msg(name);
  msg("\n");
}
static void bad(const char *name, long rc) {
  g_fail++;
  msg("MUXTEST FAIL ");
  msg(name);
  msg(" rc=");
  putnum(rc);
  msg("\n");
}

static inline long sc6(long n, long a1, long a2, long a3, long a4, long a5,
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
static inline long sc3(long n, long a1, long a2, long a3) {
  return sc6(n, a1, a2, a3, 0, 0, 0);
}
static inline long sc2(long n, long a1, long a2) {
  return sc6(n, a1, a2, 0, 0, 0, 0);
}
static inline long sc1(long n, long a1) {
  return sc6(n, a1, 0, 0, 0, 0, 0);
}

#define SYS_POLL 7
#define SYS_SELECT 23
#define SYS_PIPE2 293
#define SYS_SOCKET 41
#define SYS_BIND 49
#define SYS_LISTEN 50
#define SYS_ACCEPT 43
#define SYS_CONNECT 42
#define SYS_SHUTDOWN 48
#define SYS_FCNTL 72
#define SYS_EVENTFD2 290
#define SYS_EPOLL_CREATE1 291
#define SYS_EPOLL_CTL 233
#define SYS_EPOLL_WAIT 232
#define SYS_TIMERFD_CREATE 283
#define SYS_TIMERFD_SETTIME 286

#define EPOLL_CTL_ADD 1
#define EPOLL_CTL_DEL 2
#define EPOLL_CTL_MOD 3
#define EPOLLIN 0x001
#define EPOLLOUT 0x004
#define EPOLLHUP 0x010
#define EPOLLERR 0x008
#define EPOLLRDHUP 0x2000
#define EPOLLET (1U << 31)
#define EPOLLONESHOT (1U << 30)

#define POLLIN 0x001
#define POLLOUT 0x004

#define EAGAIN 11
#define EINTR 4
#define EINVAL 22

#define AF_INET 2
#define SOCK_STREAM 1
#define O_NONBLOCK 00004000
#define F_GETFL 3
#define F_SETFL 4

struct pollfd_l {
  int fd;
  short events;
  short revents;
};
struct epoll_event_l {
  uint32_t events;
  uint64_t data;
} __attribute__((packed));
struct ts64 {
  int64_t tv_sec;
  int64_t tv_nsec;
};
struct its64 {
  struct ts64 it_interval;
  struct ts64 it_value;
};
struct sockaddr_in_l {
  uint16_t sin_family;
  uint16_t sin_port;
  uint32_t sin_addr;
  uint8_t pad[8];
};

static uint16_t bswap16(uint16_t v) {
  return (uint16_t)((v << 8) | (v >> 8));
}

static void test_eventfd(void) {
  long fd = sc2(SYS_EVENTFD2, 0, 0);
  struct pollfd_l pfd;
  uint64_t v = 1;
  uint64_t out = 0;
  long r;

  if (fd < 0) {
    bad("eventfd_create", fd);
    return;
  }
  ok("eventfd_create");
  pfd.fd = (int)fd;
  pfd.events = POLLIN;
  pfd.revents = 0;
  r = sc3(SYS_POLL, (long)&pfd, 1, 0);
  if (r == 0 && pfd.revents == 0)
    ok("eventfd_poll_empty");
  else
    bad("eventfd_poll_empty", r);
  r = sc2(SYS_FCNTL, fd, F_GETFL);
  (void)r;
  r = write((int)fd, &v, sizeof(v));
  if (r == 8)
    ok("eventfd_write");
  else
    bad("eventfd_write", r);
  pfd.revents = 0;
  r = sc3(SYS_POLL, (long)&pfd, 1, 0);
  if (r == 1 && (pfd.revents & POLLIN))
    ok("eventfd_poll_ready");
  else
    bad("eventfd_poll_ready", r);
  r = read((int)fd, &out, sizeof(out));
  if (r == 8 && out == 1)
    ok("eventfd_read");
  else
    bad("eventfd_read", r);
  /* nonblocking empty read */
  (void)sc6(SYS_FCNTL, fd, F_SETFL, O_NONBLOCK, 0, 0, 0);
  r = read((int)fd, &out, sizeof(out));
  if (r == -EAGAIN)
    ok("eventfd_nonblock_eagain");
  else
    bad("eventfd_nonblock_eagain", r);
  close((int)fd);
}

static void test_timerfd(void) {
  long fd = sc2(SYS_TIMERFD_CREATE, 1 /* CLOCK_MONOTONIC */, 0);
  struct its64 its;
  struct pollfd_l pfd;
  uint64_t exp = 0;
  long r;
  int i;

  if (fd < 0) {
    bad("timerfd_create", fd);
    return;
  }
  ok("timerfd_create");
  memset(&its, 0, sizeof(its));
  its.it_value.tv_nsec = 10000000; /* 10ms */
  r = sc6(SYS_TIMERFD_SETTIME, fd, 0, (long)&its, 0, 0, 0);
  if (r == 0)
    ok("timerfd_settime");
  else
    bad("timerfd_settime", r);
  pfd.fd = (int)fd;
  pfd.events = POLLIN;
  pfd.revents = 0;
  for (i = 0; i < 100; i++) {
    r = sc3(SYS_POLL, (long)&pfd, 1, 10);
    if (r == 1)
      break;
  }
  if (r == 1 && (pfd.revents & POLLIN))
    ok("timerfd_poll_ready");
  else
    bad("timerfd_poll_ready", r);
  r = read((int)fd, &exp, sizeof(exp));
  if (r == 8 && exp >= 1)
    ok("timerfd_read");
  else
    bad("timerfd_read", r);
  /* nonblocking when not armed */
  (void)sc6(SYS_FCNTL, fd, F_SETFL, O_NONBLOCK, 0, 0, 0);
  r = read((int)fd, &exp, sizeof(exp));
  if (r == -EAGAIN)
    ok("timerfd_nonblock_eagain");
  else
    bad("timerfd_nonblock_eagain", r);
  close((int)fd);
}

static void test_epoll_basic(void) {
  long ep = sc1(SYS_EPOLL_CREATE1, 0);
  long efd = sc2(SYS_EVENTFD2, 0, 0);
  struct epoll_event_l ev;
  struct epoll_event_l out[4];
  uint64_t v = 7;
  long r;

  if (ep < 0) {
    bad("epoll_create1", ep);
    return;
  }
  ok("epoll_create1");
  if (efd < 0) {
    bad("epoll_eventfd", efd);
    close((int)ep);
    return;
  }
  memset(&ev, 0, sizeof(ev));
  ev.events = EPOLLIN;
  ev.data = 42;
  r = sc6(SYS_EPOLL_CTL, ep, EPOLL_CTL_ADD, efd, (long)&ev, 0, 0);
  if (r == 0)
    ok("epoll_ctl_add");
  else
    bad("epoll_ctl_add", r);
  r = sc6(SYS_EPOLL_WAIT, ep, (long)out, 4, 0, 0, 0);
  if (r == 0)
    ok("epoll_wait_empty");
  else
    bad("epoll_wait_empty", r);
  (void)write((int)efd, &v, sizeof(v));
  r = sc6(SYS_EPOLL_WAIT, ep, (long)out, 4, 0, 0, 0);
  if (r == 1 && out[0].data == 42 && (out[0].events & EPOLLIN))
    ok("epoll_wait_ready");
  else
    bad("epoll_wait_ready", r);

  /* MOD */
  ev.events = EPOLLIN;
  ev.data = 99;
  r = sc6(SYS_EPOLL_CTL, ep, EPOLL_CTL_MOD, efd, (long)&ev, 0, 0);
  if (r == 0)
    ok("epoll_ctl_mod");
  else
    bad("epoll_ctl_mod", r);
  r = sc6(SYS_EPOLL_WAIT, ep, (long)out, 4, 0, 0, 0);
  if (r == 1 && out[0].data == 99)
    ok("epoll_wait_mod_ready");
  else
    bad("epoll_wait_mod_ready", r);

  r = sc6(SYS_EPOLL_CTL, ep, EPOLL_CTL_DEL, efd, 0, 0, 0);
  if (r == 0)
    ok("epoll_ctl_del");
  else
    bad("epoll_ctl_del", r);
  close((int)efd);
  close((int)ep);
}

static void test_epoll_errors(void) {
  long ep = sc1(SYS_EPOLL_CREATE1, 0);
  long efd = sc2(SYS_EVENTFD2, 0, 0);
  struct epoll_event_l ev;
  struct epoll_event_l out[1];
  long r;

  if (ep < 0 || efd < 0) {
    bad("epoll_errors_setup", -EINVAL);
    return;
  }
  memset(&ev, 0, sizeof(ev));
  ev.events = EPOLLIN | EPOLLET;
  ev.data = 1;
  r = sc6(SYS_EPOLL_CTL, ep, EPOLL_CTL_ADD, efd, (long)&ev, 0, 0);
  if (r == -EINVAL)
    ok("epoll_reject_epollet");
  else
    bad("epoll_reject_epollet", r);

  ev.events = EPOLLIN | EPOLLONESHOT;
  r = sc6(SYS_EPOLL_CTL, ep, EPOLL_CTL_ADD, efd, (long)&ev, 0, 0);
  if (r == -EINVAL)
    ok("epoll_reject_oneshot");
  else
    bad("epoll_reject_oneshot", r);

  ev.events = EPOLLIN;
  (void)sc6(SYS_EPOLL_CTL, ep, EPOLL_CTL_ADD, efd, (long)&ev, 0, 0);
  r = sc6(SYS_EPOLL_WAIT, ep, (long)out, 1, 10, 0, 0);
  if (r == 0)
    ok("epoll_wait_timeout");
  else
    bad("epoll_wait_timeout", r);

  close((int)efd);
  close((int)ep);
}

static void test_pipe_poll_epoll(void) {
  int p[2] = {-1, -1};
  struct pollfd_l pfd[2];
  struct epoll_event_l ev;
  struct epoll_event_l out[2];
  long r;
  long ep;
  char c = 'x';

  r = sc2(SYS_PIPE2, (long)p, 0);
  if (r < 0) {
    bad("pipe2", r);
    return;
  }
  ok("pipe2");

  memset(pfd, 0, sizeof(pfd));
  pfd[0].fd = p[0];
  pfd[0].events = POLLIN;
  pfd[1].fd = p[1];
  pfd[1].events = POLLOUT;
  r = sc3(SYS_POLL, (long)pfd, 2, 0);
  if (r >= 1 && (pfd[1].revents & POLLOUT))
    ok("pipe_poll_writable");
  else
    bad("pipe_poll_writable", r);

  (void)write(p[1], &c, 1);
  pfd[0].revents = 0;
  r = sc3(SYS_POLL, (long)pfd, 1, 0);
  if (r == 1 && (pfd[0].revents & POLLIN))
    ok("pipe_poll_readable");
  else
    bad("pipe_poll_readable", r);

  ep = sc1(SYS_EPOLL_CREATE1, 0);
  if (ep < 0) {
    bad("pipe_epoll_create", ep);
    close(p[0]);
    close(p[1]);
    return;
  }
  memset(&ev, 0, sizeof(ev));
  ev.events = EPOLLIN;
  ev.data = 77;
  (void)sc6(SYS_EPOLL_CTL, ep, EPOLL_CTL_ADD, p[0], (long)&ev, 0, 0);
  r = sc6(SYS_EPOLL_WAIT, ep, (long)out, 2, 0, 0, 0);
  if (r == 1 && out[0].data == 77 && (out[0].events & EPOLLIN))
    ok("pipe_epoll_readable");
  else
    bad("pipe_epoll_readable", r);

  close(p[0]);
  close(p[1]);
  close((int)ep);
}

static void test_socket_accept_shutdown(void) {
  long srv = sc3(SYS_SOCKET, AF_INET, SOCK_STREAM, 0);
  struct sockaddr_in_l addr;
  struct pollfd_l pfd;
  struct epoll_event_l ev;
  struct epoll_event_l out[2];
  long ep;
  long r;
  int p[2] = {-1, -1};

  if (srv < 0) {
    bad("socket_create", srv);
    return;
  }
  ok("socket_create");

  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = bswap16(9099);
  addr.sin_addr = 0; /* 0.0.0.0 */
  r = sc3(SYS_BIND, srv, (long)&addr, sizeof(addr));
  if (r != 0) {
    bad("socket_bind", r);
    close((int)srv);
    return;
  }
  ok("socket_bind");
  r = sc2(SYS_LISTEN, srv, 8);
  if (r != 0) {
    bad("socket_listen", r);
    close((int)srv);
    return;
  }
  ok("socket_listen");

  /* nonblocking accept with no pending connection */
  (void)sc6(SYS_FCNTL, srv, F_SETFL, O_NONBLOCK, 0, 0, 0);
  r = sc3(SYS_ACCEPT, srv, 0, 0);
  if (r == -EAGAIN)
    ok("accept_nonblock_eagain");
  else
    bad("accept_nonblock_eagain", r);

  /* shutdown on listening socket */
  r = sc2(SYS_SHUTDOWN, srv, 2 /* SHUT_RDWR */);
  if (r == 0)
    ok("socket_shutdown");
  else
    bad("socket_shutdown", r);

  pfd.fd = (int)srv;
  pfd.events = POLLIN;
  pfd.revents = 0;
  r = sc3(SYS_POLL, (long)&pfd, 1, 0);
  if (r >= 1 && (pfd.revents & (POLLIN | EPOLLHUP | 0x10)))
    ok("accept_poll_ready");
  else
    bad("accept_poll_ready", r);
  close((int)srv);

  /* EPOLLHUP wakeup via pipe write-end close */
  r = sc2(SYS_PIPE2, (long)p, 0);
  if (r < 0) {
    bad("pipe2_hup_setup", r);
    return;
  }
  ep = sc1(SYS_EPOLL_CREATE1, 0);
  if (ep < 0) {
    bad("epoll_hup_create", ep);
    close(p[0]);
    close(p[1]);
    return;
  }
  memset(&ev, 0, sizeof(ev));
  ev.events = EPOLLIN;
  ev.data = 55;
  (void)sc6(SYS_EPOLL_CTL, ep, EPOLL_CTL_ADD, p[0], (long)&ev, 0, 0);
  close(p[1]); /* close writer -> HUP on read end */
  for (int i = 0; i < 100; i++) {
    r = sc6(SYS_EPOLL_WAIT, ep, (long)out, 2, 10, 0, 0);
    if (r > 0)
      break;
  }
  if (r >= 1 && (out[0].events & (EPOLLIN | EPOLLHUP)))
    ok("shutdown_epoll_wakeup");
  else
    bad("shutdown_epoll_wakeup", r);
  close((int)ep);
  close(p[0]);
}

static void test_select_timeout(void) {
  uint64_t readfds = 0;
  struct {
    long tv_sec;
    long tv_usec;
  } tv;
  long r;
  long efd = sc2(SYS_EVENTFD2, 0, 0);

  if (efd < 0) {
    bad("select_setup", efd);
    return;
  }
  if (efd < 64)
    readfds = 1ULL << efd;
  tv.tv_sec = 0;
  tv.tv_usec = 10000;
  r = sc6(SYS_SELECT, efd + 1, (long)&readfds, 0, 0, (long)&tv, 0);
  if (r == 0)
    ok("select_timeout");
  else
    bad("select_timeout", r);
  close((int)efd);
}

int main(int argc, char **argv, char **envp) {
  (void)argc;
  (void)argv;
  (void)envp;
  msg("MUXTEST START\n");
  test_eventfd();
  test_timerfd();
  test_epoll_basic();
  test_epoll_errors();
  test_pipe_poll_epoll();
  test_socket_accept_shutdown();
  test_select_timeout();
  if (g_fail == 0) {
    msg("MUXTEST PASS\n");
    return 0;
  }
  msg("MUXTEST FAIL\n");
  return 1;
}
