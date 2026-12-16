#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>

static int fail(const char *msg) {
  printf("ext4test: FAIL: %s\n", msg);
  return 1;
}

int main(void) {
  const char *base = "/mnt/ext4";
  char path[128];
  char buf[64];
  int fd;
  struct stat st;

  if (access(base, F_OK) != 0) {
    printf("ext4test: SKIP: %s not mounted\n", base);
    return 0;
  }

  snprintf(path, sizeof(path), "%s/hello.txt", base);
  fd = open(path, O_CREAT|O_TRUNC|O_WRONLY, 0644);
  if (fd < 0) return fail("open create");
  if (write(fd, "hello-ext4\n", 11) != 11) return fail("write");
  close(fd);

  fd = open(path, O_RDONLY);
  if (fd < 0) return fail("open read");
  memset(buf, 0, sizeof(buf));
  if (read(fd, buf, sizeof(buf)) < 11) return fail("read");
  close(fd);
  if (memcmp(buf, "hello-ext4\n", 11) != 0) return fail("content");

  if (stat(path, &st) != 0) return fail("stat");
  if (!S_ISREG(st.st_mode)) return fail("mode");

  snprintf(path, sizeof(path), "%s/dir", base);
  mkdir(path, 0755);
  if (stat(path, &st) != 0) return fail("mkdir stat");
  if (!S_ISDIR(st.st_mode)) return fail("mkdir mode");

  printf("ext4test: PASS\n");
  return 0;
}
