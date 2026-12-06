/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/atto.h"

int main(int argc, char **argv, char **envp) {
  int pid;
  int status;

  (void)argc;
  (void)argv;
  (void)envp;

  pid = fork();
  if (pid < 0) {
    write(1, "sigtest: fork failed\n", 21);
    return 1;
  }

  if (pid == 0) {
    for (;;) {
    }
  }

  if (kill(pid, SIGTERM) < 0) {
    write(1, "sigtest: kill failed\n", 21);
    return 1;
  }

  if (wait(&status) < 0) {
    write(1, "sigtest: wait failed\n", 21);
    return 1;
  }

  write(1, "sigtest ok\n", 11);
  return 0;
}
