/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/atto.h"

static char message[32] = "original";

static void copy_string(char *destination, const char *source) {
  while ((*destination++ = *source++) != '\0')
    ;
}

int main(int argc, char **argv, char **envp) {
  int pid;
  int status;

  (void)argc;
  (void)argv;
  (void)envp;

  pid = fork();
  if (pid < 0) {
    write(1, "cowtest: fork failed\n", 21);
    return 1;
  }

  if (pid == 0) {
    copy_string(message, "child");
    if (strcmp(message, "child") != 0) {
      write(1, "cowtest: child write failed\n", 28);
      exit(1);
    }
    write(1, "cow child ok\n", 13);
    exit(0);
  }

  if (wait(&status) < 0) {
    write(1, "cowtest: wait failed\n", 21);
    return 1;
  }

  if (strcmp(message, "original") != 0) {
    write(1, "cowtest: parent saw child writes\n", 33);
    return 1;
  }

  copy_string(message, "parent");
  if (strcmp(message, "parent") != 0) {
    write(1, "cowtest: parent write failed\n", 28);
    return 1;
  }

  write(1, "cow parent ok\n", 14);
  return 0;
}
