/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/atto.h"

static void fail(const char *msg) {
  puts(msg);
  exit(1);
}

static void test_clock_sleep(void) {
  struct timespec t0;
  struct timespec t1;
  struct timespec req;

  if (clock_gettime(CLOCK_MONOTONIC, &t0) < 0)
    fail("POSIX: clock_gettime failed");
  req.tv_sec = 0;
  req.tv_nsec = 20000000;
  if (nanosleep(&req, NULL) < 0)
    fail("POSIX: nanosleep failed");
  if (clock_gettime(CLOCK_MONOTONIC, &t1) < 0)
    fail("POSIX: clock_gettime2 failed");
  if (t1.tv_sec < t0.tv_sec ||
      (t1.tv_sec == t0.tv_sec && t1.tv_nsec <= t0.tv_nsec))
    fail("POSIX: clock did not advance");
}

static void test_pipe_poll_nonblock(void) {
  int fds[2];
  struct pollfd pfd;
  char buf[8];
  long r;

  if (pipe(fds) < 0)
    fail("POSIX: pipe failed");

  if (fcntl(fds[0], F_SETFL, O_NONBLOCK) < 0)
    fail("POSIX: fcntl setfl failed");
  r = read(fds[0], buf, sizeof(buf));
  if (r != -11)
    fail("POSIX: nonblock read not EAGAIN");

  pfd.fd = fds[0];
  pfd.events = POLLIN;
  pfd.revents = 0;
  if (poll(&pfd, 1, 0) < 0)
    fail("POSIX: poll failed");
  if ((pfd.revents & POLLIN) != 0)
    fail("POSIX: poll read ready unexpectedly");

  if (write(fds[1], "hi", 2) != 2)
    fail("POSIX: pipe write failed");

  pfd.fd = fds[0];
  pfd.events = POLLIN;
  pfd.revents = 0;
  if (poll(&pfd, 1, 100) < 0)
    fail("POSIX: poll2 failed");
  if ((pfd.revents & POLLIN) == 0)
    fail("POSIX: poll did not report readable");

  r = read(fds[0], buf, 2);
  if (r != 2 || buf[0] != 'h' || buf[1] != 'i')
    fail("POSIX: pipe read mismatch");

  close(fds[0]);
  close(fds[1]);
}

static void test_select_timeout(void) {
  struct timeval tv;
  uint64_t readfds = 0;
  int fds[2];
  int r;

  if (pipe(fds) < 0)
    fail("POSIX: pipe2 failed");
  readfds = 1ULL << fds[0];
  tv.tv_sec = 0;
  tv.tv_usec = 10000;
  r = select(fds[0] + 1, &readfds, 0, 0, &tv);
  if (r != 0)
    fail("POSIX: select timeout failed");
  close(fds[0]);
  close(fds[1]);
}

static void test_blocking_pipe(void) {
  int fds[2];
  int pid;
  char buf[4];
  long r;

  if (pipe(fds) < 0)
    fail("POSIX: pipe3 failed");
  pid = fork();
  if (pid < 0)
    fail("POSIX: fork failed");
  if (pid == 0) {
    struct timespec req;

    close(fds[0]);
    req.tv_sec = 0;
    req.tv_nsec = 30000000;
    (void)nanosleep(&req, NULL);
    (void)write(fds[1], "ok", 2);
    close(fds[1]);
    exit(0);
  }

  close(fds[1]);
  r = read(fds[0], buf, 2);
  if (r != 2 || buf[0] != 'o' || buf[1] != 'k')
    fail("POSIX: blocking pipe read failed");
  close(fds[0]);
  (void)wait(NULL);
}

static void test_socket_opts(void) {
  int fd;
  int one = 1;
  unsigned int len = sizeof(one);
  int err = 99;
  struct sockaddr_in addr;
  unsigned int addr_len = sizeof(addr);

  fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0)
    fail("POSIX: socket failed");

  if (setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one)) < 0)
    fail("POSIX: setsockopt reuseaddr failed");
  one = 0;
  if (getsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, &len) < 0 || one != 1)
    fail("POSIX: getsockopt reuseaddr failed");

  len = sizeof(err);
  err = 99;
  if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) < 0 || err != 0)
    fail("POSIX: getsockopt so_error failed");

  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = htons(12345);
  addr.sin_addr = IPV4(127, 0, 0, 1);
  if (bind(fd, &addr, sizeof(addr)) < 0)
    fail("POSIX: bind failed");

  memset(&addr, 0, sizeof(addr));
  addr_len = sizeof(addr);
  if (getsockname(fd, &addr, &addr_len) < 0)
    fail("POSIX: getsockname failed");
  if (ntohs(addr.sin_port) != 12345)
    fail("POSIX: getsockname port mismatch");

  close(fd);
}

static void test_udp_nonblock(void) {
  int fd;
  struct sockaddr_in addr;
  char buf[8];
  long r;

  fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (fd < 0)
    fail("POSIX: udp socket failed");
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = htons(12346);
  addr.sin_addr = IPV4(127, 0, 0, 1);
  if (bind(fd, &addr, sizeof(addr)) < 0)
    fail("POSIX: udp bind failed");
  if (fcntl(fd, F_SETFL, O_NONBLOCK) < 0)
    fail("POSIX: udp fcntl failed");
  r = recv(fd, buf, sizeof(buf), 0);
  if (r != -11)
    fail("POSIX: udp nonblock recv not EAGAIN");
  close(fd);
}

int main(int argc, char **argv) {
  (void)argc;
  (void)argv;

  test_clock_sleep();
  test_pipe_poll_nonblock();
  test_select_timeout();
  test_blocking_pipe();
  test_socket_opts();
  test_udp_nonblock();
  puts("POSIX: OK");
  return 0;
}
