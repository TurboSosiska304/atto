/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/atto.h"

static int starts_with(const char *text, const char *prefix) {
  size_t index = 0;

  while (prefix[index] != '\0') {
    if (text[index] != prefix[index])
      return 0;
    index++;
  }

  return 1;
}

static void print(const char *text) {
  write(1, text, strlen(text));
}

int main(int argc, char **argv, char **envp) {
  char sector[512];
  char check[512];
  const char *magic = "ATTO-PART-TEST";
  const char *marker = "atto part wrote\n";
  int fd;
  int fd2;
  long count;
  size_t index;

  (void)argc;
  (void)argv;
  (void)envp;

  fd = open("/dev/sda1", O_RDONLY);
  if (fd < 0) {
    print("partitiontest: no /dev/sda1\n");
    return 1;
  }

  fd2 = open("/dev/sda2", O_RDONLY);
  if (fd2 >= 0) {
    print("partition found sda2\n");
    close(fd2);
  }

  count = read(fd, sector, sizeof(sector));
  close(fd);
  if (count != (long)sizeof(sector)) {
    print("partitiontest: read failed\n");
    return 1;
  }
  if (!starts_with(sector, magic)) {
    print("partitiontest: bad magic\n");
    return 1;
  }
  print("partition read ok\n");

  for (index = 0; index < sizeof(check); index++)
    check[index] = 0;
  for (index = 0; marker[index] != '\0'; index++)
    check[index] = marker[index];

  fd = open("/dev/sda1", O_RDWR);
  if (fd < 0) {
    print("partitiontest: reopen rw failed\n");
    return 1;
  }
  count = write(fd, check, sizeof(check));
  close(fd);
  if (count != (long)sizeof(check)) {
    print("partitiontest: write failed\n");
    return 1;
  }

  fd = open("/dev/sda1", O_RDONLY);
  if (fd < 0) {
    print("partitiontest: reopen failed\n");
    return 1;
  }
  count = read(fd, check, sizeof(check));
  close(fd);
  if (count != (long)sizeof(check)) {
    print("partitiontest: verify read failed\n");
    return 1;
  }
  if (!starts_with(check, marker)) {
    print("partitiontest: verify failed\n");
    return 1;
  }

  print("partition write ok\n");
  return 0;
}
