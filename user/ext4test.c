/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/atto.h"

static void print(const char *text) { write(1, text, strlen(text)); }
static void fail(const char *text) {
  print(text);
  exit(1);
}

int main(int argc, char **argv, char **envp) {
  const char *msg = "hello from ext4\n";
  char buf[64];
  int fd;
  long n;

  (void)argc;
  (void)argv;
  (void)envp;

  fd = open("/mnt/hello.txt", O_CREAT | O_RDWR, 0644);
  if (fd < 0)
    fail("ext4test: create failed\n");
  n = write(fd, msg, strlen(msg));
  if (n != (long)strlen(msg))
    fail("ext4test: write failed\n");
  if (close(fd) < 0)
    fail("ext4test: close failed\n");

  for (n = 0; n < (long)sizeof(buf); n++)
    buf[n] = 0;
  fd = open("/mnt/hello.txt", O_RDONLY);
  if (fd < 0)
    fail("ext4test: reopen failed\n");
  n = read(fd, buf, sizeof(buf) - 1);
  if (n != (long)strlen(msg))
    fail("ext4test: read failed\n");
  buf[n] = '\0';
  if (strlen(buf) != strlen(msg))
    fail("ext4test: verify failed\n");
  for (n = 0; msg[n] != '\0'; n++) {
    if (buf[n] != msg[n])
      fail("ext4test: verify failed\n");
  }
  if (close(fd) < 0)
    fail("ext4test: close failed\n");

  if (mkdir("/mnt/dir", 0755) < 0)
    fail("ext4test: mkdir failed\n");
  fd = open("/mnt/dir/f.txt", O_CREAT | O_RDWR, 0644);
  if (fd < 0)
    fail("ext4test: create2 failed\n");
  if (write(fd, "x", 1) != 1)
    fail("ext4test: write2 failed\n");
  if (close(fd) < 0)
    fail("ext4test: close2 failed\n");
  if (unlink("/mnt/dir/f.txt") < 0)
    fail("ext4test: unlink failed\n");
  if (unlink("/mnt/dir") < 0)
    fail("ext4test: rmdir failed\n");

  print("ext4test: ok\n");
  return 0;
}
