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

static int run_fsck(char *const argv[]) {
  int pid;
  int status = 0;
  int r;

  pid = fork();
  if (pid < 0) {
    return -1;
  }
  if (pid == 0) {
    execve("/bin/fsck_msdosfs", argv, NULL);
    exit(127);
  }

  for (;;) {
    r = waitpid(pid, &status, 0);
    if (r == pid) {
      break;
    }
    if (r < 0) {
      return -1;
    }
  }

  /*
   * atto stores the raw exit code in wait status (not Linux-encoded
   * (code << 8)). Handle both forms defensively.
   */
  if (WIFEXITED(status)) {
    return WEXITSTATUS(status);
  }
  if ((status & 0x7f) == 0) {
    return (status >> 8) & 0xff;
  }
  return status & 0xff;
}

static void print_int(int value) {
  char buf[32];
  size_t i = sizeof(buf);
  unsigned int v;

  if (value < 0) {
    print("-");
    v = (unsigned int)(-value);
  } else {
    v = (unsigned int)value;
  }

  if (v == 0) {
    print("0");
    return;
  }

  while (v > 0 && i > 0) {
    buf[--i] = (char)('0' + (v % 10));
    v /= 10;
  }
  write(1, buf + i, sizeof(buf) - i);
}

static void expect_exit(const char *label, int got, int want_nonzero) {
  print(label);
  print(":");
  print_int(got);
  print("\n");
  if (want_nonzero) {
    if (got == 0) {
      fail("fsck-msdosfs: unexpected success\n");
    }
  } else {
    if (got != 0) {
      fail("fsck-msdosfs: unexpected failure\n");
    }
  }
}

int main(int argc, char **argv, char **envp) {
  int rc;
  char *clean_argv[] = {(char *)"fsck_msdosfs", (char *)"-n",
                        (char *)"/dev/sda", NULL};
  char *bad_check_argv[] = {(char *)"fsck_msdosfs", (char *)"-n",
                            (char *)"/dev/sdb", NULL};
  char *repair_argv[] = {(char *)"fsck_msdosfs", (char *)"-y",
                         (char *)"/dev/sdb", NULL};
  char *bad_after_argv[] = {(char *)"fsck_msdosfs", (char *)"-n",
                            (char *)"/dev/sdb", NULL};

  (void)argc;
  (void)argv;
  (void)envp;

  print("fsck-msdosfs: start\n");

  rc = run_fsck(clean_argv);
  expect_exit("fsck-msdosfs: clean-exit", rc, 0);
  print("fsck-msdosfs: clean ok\n");

  rc = run_fsck(bad_check_argv);
  expect_exit("fsck-msdosfs: bad-exit", rc, 1);
  print("fsck-msdosfs: corrupt detected\n");

  rc = run_fsck(repair_argv);
  expect_exit("fsck-msdosfs: repair-exit", rc, 0);
  print("fsck-msdosfs: repair ok\n");

  rc = run_fsck(bad_after_argv);
  expect_exit("fsck-msdosfs: repaired-exit", rc, 0);
  print("fsck-msdosfs: repaired clean\n");

  print("fsck-msdosfs: all ok\n");
  return 0;
}
