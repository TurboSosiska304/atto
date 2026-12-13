/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/atto.h"

#define SYS_getdents64 217

struct linux_dirent64 {
  uint64_t d_ino;
  int64_t d_off;
  uint16_t d_reclen;
  uint8_t d_type;
  char d_name[];
};

static long sys_getdents64(int fd, void *dirp, size_t count) {
  long ret;

  __asm__ volatile("syscall"
                   : "=a"(ret)
                   : "a"((long)SYS_getdents64), "D"((long)fd), "S"(dirp),
                     "d"((long)count)
                   : "rcx", "r11", "memory");
  return ret;
}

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

static int list_dir(const char *path, int min_entries) {
  char buf[1024];
  int fd;
  long nread;
  int count = 0;

  fd = open(path, O_RDONLY);
  if (fd < 0)
    return -1;

  for (;;) {
    long pos = 0;

    nread = sys_getdents64(fd, buf, sizeof(buf));
    if (nread < 0) {
      close(fd);
      return -1;
    }
    if (nread == 0)
      break;

    while (pos < nread) {
      struct linux_dirent64 *de = (struct linux_dirent64 *)(buf + pos);

      if (de->d_reclen == 0) {
        close(fd);
        return -1;
      }
      if (de->d_name[0] != '\0')
        count++;
      pos += de->d_reclen;
    }
  }

  close(fd);
  return count >= min_entries ? count : -1;
}

int main(int argc, char **argv, char **envp) {
  const char *message = "hello from iso\n";
  char buffer[64];
  int fd;
  long count;
  struct stat st;

  (void)argc;
  (void)argv;
  (void)envp;

  fd = open("/mnt/seed.txt", O_RDONLY);
  if (fd < 0)
    fail("isotest: open seed failed\n");
  for (count = 0; count < (long)sizeof(buffer); count++)
    buffer[count] = 0;
  count = read(fd, buffer, sizeof(buffer) - 1);
  if (count != (long)strlen(message))
    fail("isotest: read seed failed\n");
  buffer[count] = '\0';
  if (!starts_with(buffer, message))
    fail("isotest: seed content failed\n");
  if (close(fd) < 0)
    fail("isotest: close seed failed\n");
  print("iso seed ok\n");

  if (list_dir("/mnt", 2) < 0)
    fail("isotest: readdir /mnt failed\n");
  if (list_dir("/mnt/dir", 3) < 0)
    fail("isotest: readdir /mnt/dir failed\n");
  print("iso readdir ok\n");

  if (stat("/mnt/seed.txt", &st) < 0)
    fail("isotest: stat failed\n");
  if (st.st_size != (long)strlen(message))
    fail("isotest: stat size failed\n");
  if ((st.st_mode & S_IFMT) != S_IFREG)
    fail("isotest: stat type failed\n");
  print("iso stat ok\n");

  fd = open("/mnt/seed.txt", O_RDWR);
  if (fd >= 0) {
    close(fd);
    fail("isotest: write open should fail\n");
  }
  fd = open("/mnt/new.txt", O_CREAT | O_RDWR, 0644);
  if (fd >= 0) {
    close(fd);
    fail("isotest: create should fail\n");
  }
  if (unlink("/mnt/seed.txt") == 0)
    fail("isotest: unlink should fail\n");
  print("iso erofs ok\n");

  print("isotest: all ok\n");
  return 0;
}
