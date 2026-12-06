/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/atto.h"

int main(int argc, char **argv, char **envp) {
  char buffer[32];
  int fd;
  int duplicate;
  long length;
  int output;

  (void)argc;
  (void)argv;
  (void)envp;

  fd = open("/hello.txt", O_RDONLY);
  if (fd < 0) {
    write(1, "open failed\n", 12);
    return 1;
  }

  duplicate = dup(fd);
  if (duplicate < 0) {
    write(1, "dup failed\n", 11);
    close(fd);
    return 1;
  }

  length = read(duplicate, buffer, sizeof(buffer));
  if (length > 0)
    write(1, buffer, (size_t)length);

  close(fd);
  close(duplicate);

  output = dup(1);
  if (output < 0) {
    write(1, "dup stdout failed\n", 18);
    return 1;
  }
  write(output, "dup works\n", 10);
  close(output);

  if (dup2(1, 7) < 0) {
    write(1, "dup2 failed\n", 12);
    return 1;
  }
  write(7, "dup2 works\n", 11);
  close(7);
  return 0;
}
