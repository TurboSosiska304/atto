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

int main(int argc, char **argv, char **envp) {
  char sector[512];
  char check[512];
  const char *magic = "ATTO-DISK-TEST";
  const char *marker = "atto wrote this\n";
  int fd;
  long count;
  size_t index;

  (void)argc;
  (void)argv;
  (void)envp;

  fd = open("/dev/nvme0n1", O_RDWR);
  if (fd < 0) {
    write(1, "nvmetest: no /dev/nvme0n1\n", 26);
    return 1;
  }

  count = read(fd, sector, sizeof(sector));
  if (count != (long)sizeof(sector)) {
    write(1, "nvmetest: read failed\n", 22);
    close(fd);
    return 1;
  }
  if (!starts_with(sector, magic)) {
    write(1, "nvmetest: bad magic\n", 20);
    close(fd);
    return 1;
  }
  write(1, "disk read ok\n", 13);

  for (index = 0; index < sizeof(check); index++)
    check[index] = 0;
  for (index = 0; marker[index] != '\0'; index++)
    check[index] = marker[index];

  count = write(fd, check, sizeof(check));
  if (count != (long)sizeof(check)) {
    write(1, "nvmetest: write failed\n", 23);
    close(fd);
    return 1;
  }
  close(fd);

  fd = open("/dev/nvme0n1", O_RDONLY);
  if (fd < 0) {
    write(1, "nvmetest: reopen failed\n", 24);
    return 1;
  }

  count = read(fd, sector, sizeof(sector));
  (void)count;
  count = read(fd, check, sizeof(check));
  if (count != (long)sizeof(check)) {
    write(1, "nvmetest: verify read failed\n", 29);
    close(fd);
    return 1;
  }
  if (!starts_with(check, marker)) {
    write(1, "nvmetest: verify failed\n", 24);
    close(fd);
    return 1;
  }
  write(1, "disk write ok\n", 14);
  close(fd);
  return 0;
}
