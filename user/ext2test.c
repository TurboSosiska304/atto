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

static void fail(const char *text) {
  print(text);
  exit(1);
}

int main(int argc, char **argv, char **envp) {
  const char *message = "hello from ext2\n";
  char buffer[64];
  int fd;
  long count;
  int result;

  (void)argc;
  (void)argv;
  (void)envp;

  fd = open("/mnt/hello.txt", O_CREAT | O_RDWR, 0644);
  if (fd < 0)
    fail("ext2test: create failed\n");

  count = write(fd, message, strlen(message));
  if (count != (long)strlen(message))
    fail("ext2test: write failed\n");
  if (close(fd) < 0)
    fail("ext2test: close failed\n");

  for (count = 0; count < (long)sizeof(buffer); count++)
    buffer[count] = 0;

  fd = open("/mnt/hello.txt", O_RDONLY);
  if (fd < 0)
    fail("ext2test: reopen failed\n");
  count = read(fd, buffer, sizeof(buffer) - 1);
  if (count != (long)strlen(message))
    fail("ext2test: read failed\n");
  buffer[count] = '\0';
  if (!starts_with(buffer, message))
    fail("ext2test: verify failed\n");
  if (close(fd) < 0)
    fail("ext2test: close2 failed\n");
  print("ext2 file ok\n");

  result = mkdir("/mnt/subdir", 0755);
  if (result < 0)
    fail("ext2test: mkdir failed\n");

  fd = open("/mnt/subdir/tmp.txt", O_CREAT | O_RDWR);
  if (fd < 0)
    fail("ext2test: create in dir failed\n");
  if (write(fd, "x", 1) != 1)
    fail("ext2test: write in dir failed\n");
  close(fd);

  if (unlink("/mnt/subdir/tmp.txt") < 0)
    fail("ext2test: unlink failed\n");
  print("ext2 dir ok\n");

  if (sync() < 0)
    fail("ext2test: sync failed\n");

  print("ext2test: all ok\n");
  return 0;
}
