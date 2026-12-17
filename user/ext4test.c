/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/atto.h"

static void print(const char *text) {
  write(1, text, strlen(text));
}

static void fail(const char *text) {
  print(text);
  exit(1);
}

static void verify_content(const char *path, const char *msg) {
  char buf[64];
  long n;
  int fd;

  for (n = 0; n < (long)sizeof(buf); n++)
    buf[n] = 0;
  fd = open(path, O_RDONLY);
  if (fd < 0)
    fail("ext4test: reopen failed\n");
  n = read(fd, buf, sizeof(buf) - 1);
  if (n != (long)strlen(msg))
    fail("ext4test: read failed\n");
  buf[n] = '\0';
  for (n = 0; msg[n] != '\0'; n++) {
    if (buf[n] != msg[n])
      fail("ext4test: verify failed\n");
  }
  if (close(fd) < 0)
    fail("ext4test: close failed\n");
}

int main(int argc, char **argv, char **envp) {
  const char *msg = "hello from ext4\n";
  char buf[5000];
  long n;
  int fd;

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
  verify_content("/mnt/hello.txt", msg);

  if (rename("/mnt/hello.txt", "/mnt/moved.txt") < 0)
    fail("ext4test: rename failed\n");
  verify_content("/mnt/moved.txt", msg);
  if (rename("/mnt/moved.txt", "/mnt/hello.txt") < 0)
    fail("ext4test: rename back failed\n");

  for (n = 0; n < (long)sizeof(buf); n++)
    buf[n] = 'A';
  fd = open("/mnt/trunc.txt", O_CREAT | O_RDWR, 0644);
  if (fd < 0)
    fail("ext4test: create trunc failed\n");
  {
    size_t written = 0;

    while (written < sizeof(buf)) {
      size_t chunk = sizeof(buf) - written;

      if (chunk > 2048)
        chunk = 2048;
      n = write(fd, buf + written, chunk);
      if (n != (long)chunk)
        fail("ext4test: write trunc failed\n");
      written += chunk;
    }
  }
  if (truncate("/mnt/trunc.txt", 1500) < 0)
    fail("ext4test: truncate 1500 failed\n");
  if (close(fd) < 0)
    fail("ext4test: close trunc failed\n");
  fd = open("/mnt/trunc.txt", O_RDONLY);
  if (fd < 0)
    fail("ext4test: reopen trunc failed\n");
  for (n = 0; n < (long)sizeof(buf); n++)
    buf[n] = 0;
  n = read(fd, buf, sizeof(buf));
  if (n != 1500)
    fail("ext4test: read trunc failed\n");
  for (n = 0; n < 1500; n++) {
    if (buf[n] != 'A')
      fail("ext4test: trunc content failed\n");
  }
  if (close(fd) < 0)
    fail("ext4test: close2 trunc failed\n");
  if (truncate("/mnt/trunc.txt", 100) < 0)
    fail("ext4test: truncate 100 failed\n");
  if (truncate("/mnt/trunc.txt", 0) < 0)
    fail("ext4test: truncate 0 failed\n");
  if (unlink("/mnt/trunc.txt") < 0)
    fail("ext4test: unlink trunc failed\n");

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
  if (rmdir("/mnt/dir") < 0)
    fail("ext4test: rmdir failed\n");

  print("ext4test: ok\n");
  return 0;
}
