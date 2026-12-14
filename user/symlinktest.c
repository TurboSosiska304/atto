/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/atto.h"

struct linux_dirent64 {
  uint64_t d_ino;
  int64_t d_off;
  uint16_t d_reclen;
  uint8_t d_type;
  char d_name[];
};

static void print(const char *text) {
  write(1, text, strlen(text));
}

static void fail(const char *text) {
  print(text);
  exit(1);
}

static void write_all(const char *path, const char *text) {
  int fd = open(path, O_CREAT | O_RDWR);

  if (fd < 0)
    fail("symlinktest: open for write failed\n");
  if (ftruncate(fd, 0) < 0)
    fail("symlinktest: ftruncate failed\n");
  if (write(fd, text, strlen(text)) != (long)strlen(text))
    fail("symlinktest: write failed\n");
  if (close(fd) < 0)
    fail("symlinktest: close failed\n");
}

static void read_expect(const char *path, const char *text) {
  char buf[128];
  int fd;
  long n;
  size_t len = strlen(text);

  memset(buf, 0, sizeof(buf));
  fd = open(path, O_RDONLY);
  if (fd < 0)
    fail("symlinktest: open for read failed\n");
  n = read(fd, buf, sizeof(buf));
  if (n != (long)len)
    fail("symlinktest: read length mismatch\n");
  if (memcmp(buf, text, len) != 0)
    fail("symlinktest: read content mismatch\n");
  close(fd);
}

static void make_path(char *out, size_t out_size, const char *base,
                      const char *name) {
  size_t bl = strlen(base);
  size_t nl = strlen(name);

  if (bl + 1 + nl + 1 > out_size)
    fail("symlinktest: path too long\n");
  memcpy(out, base, bl);
  out[bl] = '/';
  memcpy(out + bl + 1, name, nl + 1);
}

static void test_getdents(const char *base) {
  char dir[128];
  char path[160];
  char buf[64];
  int fd;
  long n;
  int count = 0;
  int seen[12];
  int i;
  long first_off = -1;
  char first_name[64];

  make_path(dir, sizeof(dir), base, "gd");
  if (mkdir(dir, 0755) < 0)
    fail("symlinktest: mkdir gd failed\n");

  for (i = 0; i < 12; i++) {
    char name[16];
    size_t len = 0;

    name[len++] = 'f';
    if (i >= 10) {
      name[len++] = (char)('0' + (i / 10));
      name[len++] = (char)('0' + (i % 10));
    } else {
      name[len++] = (char)('0' + i);
    }
    name[len] = '\0';
    make_path(path, sizeof(path), dir, name);
    write_all(path, "x");
    seen[i] = 0;
  }

  fd = open(dir, O_RDONLY);
  if (fd < 0)
    fail("symlinktest: open gd failed\n");

  first_name[0] = '\0';
  while ((n = getdents64(fd, buf, sizeof(buf))) > 0) {
    long pos = 0;

    while (pos < n) {
      struct linux_dirent64 *de = (struct linux_dirent64 *)(buf + pos);
      const char *nm = de->d_name;

      if (nm[0] == 'f' && nm[1] >= '0' && nm[1] <= '9') {
        int idx = nm[1] - '0';

        if (nm[2] >= '0' && nm[2] <= '9' && nm[3] == '\0')
          idx = idx * 10 + (nm[2] - '0');
        else if (nm[2] != '\0')
          idx = -1;
        if (idx >= 0 && idx < 12) {
          if (seen[idx])
            fail("symlinktest: duplicate getdents entry\n");
          seen[idx] = 1;
          count++;
          if (first_off < 0) {
            first_off = de->d_off;
            /* Save name for lseek round-trip check. */
            {
              size_t nl = strlen(nm);
              if (nl >= sizeof(first_name))
                nl = sizeof(first_name) - 1;
              memcpy(first_name, nm, nl);
              first_name[nl] = '\0';
            }
          }
        }
      }
      pos += de->d_reclen;
    }
  }
  if (count != 12)
    fail("symlinktest: getdents missing entries\n");

  /* d_off round trip: seek to first_off and ensure first_name is not repeated
   * and remaining entries are still present. */
  if (first_off >= 0) {
    int seen_after[12];
    int count_after = 0;

    for (i = 0; i < 12; i++)
      seen_after[i] = 0;
    if (lseek(fd, (long)first_off, 0) < 0)
      fail("symlinktest: lseek dir failed\n");
    while ((n = getdents64(fd, buf, sizeof(buf))) > 0) {
      long pos = 0;

      while (pos < n) {
        struct linux_dirent64 *de = (struct linux_dirent64 *)(buf + pos);
        const char *nm = de->d_name;

        if (nm[0] == 'f' && nm[1] >= '0' && nm[1] <= '9') {
          int idx = nm[1] - '0';

          if (nm[2] >= '0' && nm[2] <= '9' && nm[3] == '\0')
            idx = idx * 10 + (nm[2] - '0');
          else if (nm[2] != '\0')
            idx = -1;
          if (idx >= 0 && idx < 12) {
            if (seen_after[idx])
              fail("symlinktest: duplicate after lseek\n");
            seen_after[idx] = 1;
            count_after++;
          }
        }
        pos += de->d_reclen;
      }
    }
    if (count_after != 11)
      fail("symlinktest: lseek round trip count mismatch\n");
  }

  close(fd);
  print("symlinktest getdents ok\n");
}

int main(int argc, char **argv, char **envp) {
  char base[96];
  char dir[128];
  char target[160];
  char link[160];
  char link2[160];
  char namebuf[160];
  char buf[64];
  struct stat st;
  struct stat lst;
  long n;
  int fd;

  (void)envp;
  if (argc > 1 && argv[1] != NULL) {
    size_t l = strlen(argv[1]);
    if (l >= sizeof(base))
      fail("symlinktest: base too long\n");
    memcpy(base, argv[1], l + 1);
  } else {
    memcpy(base, "/tmp", 5);
  }

  if (argc > 2 && argv[2] != NULL && strcmp(argv[2], "nosymlink") == 0) {
    int rc;

    make_path(dir, sizeof(dir), base, "slt");
    mkdir(dir, 0755);
    make_path(link, sizeof(link), dir, "nosym");
    unlink(link);
    rc = symlink("target", link);
    if (rc != -95 && rc != -38)
      fail("symlinktest: FAT32 symlink should return EOPNOTSUPP/ENOSYS\n");
    print("symlinktest fat32 nosymlink ok\n");
    return 0;
  }

  /* Clean leftovers from previous runs. */
  make_path(dir, sizeof(dir), base, "slt");
  /* best effort cleanup */
  make_path(target, sizeof(target), dir, "target.txt");
  unlink(target);
  make_path(link, sizeof(link), dir, "link.txt");
  unlink(link);
  make_path(link2, sizeof(link2), dir, "renamed.txt");
  unlink(link2);
  make_path(target, sizeof(target), dir, "dangling");
  unlink(target);
  make_path(target, sizeof(target), dir, "dirlink");
  unlink(target);
  make_path(target, sizeof(target), dir, "abs");
  unlink(target);
  make_path(target, sizeof(target), dir, "loop1");
  unlink(target);
  make_path(target, sizeof(target), dir, "loop2");
  unlink(target);
  make_path(target, sizeof(target), dir, "gd");
  /* gd cleanup not exhaustive; ok if fresh */
  unlink(dir);
  mkdir(base, 0755);

  if (mkdir(dir, 0755) < 0)
    fail("symlinktest: mkdir base failed\n");

  /* Basic symlink to file. */
  make_path(target, sizeof(target), dir, "target.txt");
  make_path(link, sizeof(link), dir, "link.txt");
  write_all(target, "hello-symlink\n");
  if (symlink(target, link) < 0)
    fail("symlinktest: symlink failed\n");

  memset(buf, 0, sizeof(buf));
  n = readlink(link, buf, sizeof(buf));
  if (n != (long)strlen(target))
    fail("symlinktest: readlink length mismatch\n");
  if (memcmp(buf, target, (size_t)n) != 0)
    fail("symlinktest: readlink content mismatch\n");

  /* readlink truncation: buffer smaller than target. */
  memset(buf, 0, sizeof(buf));
  n = readlink(link, buf, 4);
  if (n != 4)
    fail("symlinktest: readlink truncation length mismatch\n");
  if (memcmp(buf, target, 4) != 0)
    fail("symlinktest: readlink truncation mismatch\n");

  if (lstat(link, &lst) < 0)
    fail("symlinktest: lstat failed\n");
  if ((lst.st_mode & S_IFMT) != S_IFLNK)
    fail("symlinktest: lstat not symlink\n");
  if (lst.st_size != (long)strlen(target))
    fail("symlinktest: lstat size mismatch\n");

  if (stat(link, &st) < 0)
    fail("symlinktest: stat through symlink failed\n");
  if ((st.st_mode & S_IFMT) != S_IFREG)
    fail("symlinktest: stat should follow symlink\n");
  if (st.st_size != (long)strlen("hello-symlink\n"))
    fail("symlinktest: stat target size mismatch\n");

  read_expect(link, "hello-symlink\n");
  print("symlinktest basic ok\n");

  /* Relative symlink. */
  make_path(link2, sizeof(link2), dir, "rel.txt");
  if (symlink("target.txt", link2) < 0)
    fail("symlinktest: relative symlink failed\n");
  read_expect(link2, "hello-symlink\n");
  memset(buf, 0, sizeof(buf));
  n = readlink(link2, buf, sizeof(buf));
  if (n != (long)strlen("target.txt"))
    fail("symlinktest: relative readlink length mismatch\n");
  print("symlinktest relative ok\n");

  /* Dangling symlink. */
  make_path(namebuf, sizeof(namebuf), dir, "dangling");
  if (symlink("/no/such/target", namebuf) < 0)
    fail("symlinktest: dangling symlink create failed\n");
  if (lstat(namebuf, &lst) < 0)
    fail("symlinktest: dangling lstat failed\n");
  if ((lst.st_mode & S_IFMT) != S_IFLNK)
    fail("symlinktest: dangling lstat not symlink\n");
  if (stat(namebuf, &st) == 0)
    fail("symlinktest: stat on dangling should fail\n");
  fd = open(namebuf, O_RDONLY);
  if (fd >= 0) {
    close(fd);
    fail("symlinktest: open dangling should fail\n");
  }
  print("symlinktest dangling ok\n");

  /* O_NOFOLLOW on symlink. */
  fd = open(link, O_RDONLY | O_NOFOLLOW);
  if (fd >= 0) {
    close(fd);
    fail("symlinktest: O_NOFOLLOW should fail with ELOOP\n");
  }
  print("symlinktest nofollow ok\n");

  /* ELOOP. */
  make_path(target, sizeof(target), dir, "loop1");
  make_path(link2, sizeof(link2), dir, "loop2");
  unlink(target);
  unlink(link2);
  if (symlink(link2, target) < 0)
    fail("symlinktest: loop1 create failed\n");
  if (symlink(target, link2) < 0)
    fail("symlinktest: loop2 create failed\n");
  if (stat(target, &st) == 0)
    fail("symlinktest: loop stat should fail\n");
  fd = open(target, O_RDONLY);
  if (fd >= 0) {
    close(fd);
    fail("symlinktest: loop open should fail\n");
  }
  print("symlinktest eloop ok\n");

  /* Directory symlink traversal (if supported). */
  make_path(link2, sizeof(link2), dir, "dirlink");
  if (symlink(dir, link2) < 0)
    fail("symlinktest: dir symlink failed\n");
  make_path(namebuf, sizeof(namebuf), link2, "target.txt");
  read_expect(namebuf, "hello-symlink\n");
  print("symlinktest dirlink ok\n");

  /* getdents stability. */
  test_getdents(dir);

  /* Rename and unlink symlink. */
  make_path(target, sizeof(target), dir, "target.txt");
  make_path(link, sizeof(link), dir, "link.txt");
  make_path(link2, sizeof(link2), dir, "renamed.txt");
  /* Recreate link (it was renamed earlier conceptually? no - it still exists).
   */
  unlink(link);
  if (symlink(target, link) < 0)
    fail("symlinktest: recreate symlink failed\n");
  if (rename(link, link2) < 0)
    fail("symlinktest: rename symlink failed\n");
  if (lstat(link, &lst) == 0)
    fail("symlinktest: old symlink still exists after rename\n");
  if (lstat(link2, &lst) < 0)
    fail("symlinktest: renamed lstat failed\n");
  if ((lst.st_mode & S_IFMT) != S_IFLNK)
    fail("symlinktest: renamed not symlink\n");
  memset(buf, 0, sizeof(buf));
  n = readlink(link2, buf, sizeof(buf));
  if (n != (long)strlen(target) || memcmp(buf, target, (size_t)n) != 0)
    fail("symlinktest: renamed readlink mismatch\n");
  read_expect(link2, "hello-symlink\n");
  if (unlink(link2) < 0)
    fail("symlinktest: unlink symlink failed\n");
  if (lstat(link2, &lst) == 0)
    fail("symlinktest: symlink still exists after unlink\n");
  read_expect(target, "hello-symlink\n");
  print("symlinktest rename/unlink ok\n");

  print("symlinktest: all tests passed\n");
  return 0;
}
