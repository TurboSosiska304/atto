/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/atto.h"

int main(int argc, char **argv, char **envp) {
  static const char msg[] = "pipe works\n";
  int fds[2];
  int pid;
  int status;
  char buf[32];
  long n;

  (void)argc;
  (void)argv;
  (void)envp;

  if (pipe(fds) < 0)
    return 1;

  pid = fork();
  if (pid < 0)
    return 1;

  if (pid == 0) {
    close(fds[0]);
    write(fds[1], msg, sizeof(msg) - 1);
    close(fds[1]);
    exit(0);
  }

  close(fds[1]);
  for (;;) {
    n = read(fds[0], buf, sizeof(buf));
    if (n <= 0)
      break;
    write(1, buf, (size_t)n);
  }
  close(fds[0]);
  wait(&status);
  return 0;
}
