/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/atto.h"

#define SH_LINE_MAX 128

static void write_str(const char *s) {
  write(1, s, strlen(s));
}

static int is_space(char c) {
  return c == ' ' || c == '\t';
}

static char *skip_spaces(char *s) {
  while (*s != '\0' && is_space(*s))
    s++;
  return s;
}

static void write_uint(unsigned int value) {
  char buf[16];
  size_t i = sizeof(buf);

  if (value == 0) {
    write(1, "0", 1);
    return;
  }

  while (value > 0 && i > 0) {
    buf[--i] = (char)('0' + (value % 10));
    value /= 10;
  }
  write(1, buf + i, sizeof(buf) - i);
}

static void write_uoct(unsigned int value) {
  char buf[16];
  size_t i = sizeof(buf);

  if (value == 0) {
    write(1, "0", 1);
    return;
  }

  while (value > 0 && i > 0) {
    buf[--i] = (char)('0' + (value % 8));
    value /= 8;
  }
  write(1, buf + i, sizeof(buf) - i);
}

static int parse_uint(const char *s, unsigned int *value) {
  unsigned int result = 0;
  const char *p = s;

  if (p == NULL || *p < '0' || *p > '9')
    return -1;

  while (*p >= '0' && *p <= '9') {
    result = result * 10 + (unsigned int)(*p - '0');
    p++;
  }
  if (*p != '\0')
    return -1;
  *value = result;
  return 0;
}

static void cmd_cat(const char *path) {
  char buf[128];
  int fd;
  long n;

  if (path == NULL || path[0] == '\0') {
    write_str("sh: cannot open \n");
    return;
  }

  fd = open(path, O_RDONLY);
  if (fd < 0) {
    write_str("sh: cannot open ");
    write_str(path);
    write_str("\n");
    return;
  }

  for (;;) {
    n = read(fd, buf, sizeof(buf));
    if (n <= 0)
      break;
    write(1, buf, (size_t)n);
  }

  close(fd);
}

static void cmd_pwd(void) {
  char buf[128];
  long n;

  n = getcwd(buf, sizeof(buf));
  if (n < 0) {
    write_str("sh: pwd failed\n");
    return;
  }
  write(1, buf, (size_t)n);
  write_str("\n");
}

static void cmd_stat(const char *path) {
  struct stat st;

  if (path == NULL || path[0] == '\0' || stat(path, &st) < 0) {
    write_str("sh: stat failed\n");
    return;
  }

  write_str("type=");
  if ((st.st_mode & S_IFMT) == S_IFDIR)
    write_str("dir");
  else if ((st.st_mode & S_IFMT) == S_IFBLK)
    write_str("block");
  else
    write_str("file");
  write_str(" mode=");
  write_uoct((unsigned int)(st.st_mode & 07777));
  write_str(" uid=");
  write_uint((unsigned int)st.st_uid);
  write_str(" gid=");
  write_uint((unsigned int)st.st_gid);
  write_str(" size=");
  write_uint((unsigned int)st.st_size);
  write_str("\n");
}

static void cmd_kill(const char *pid_s, const char *sig_s) {
  unsigned int pid = 0;
  unsigned int sig = 15;

  if (parse_uint(pid_s, &pid) < 0) {
    write_str("sh: kill failed\n");
    return;
  }
  if (sig_s != NULL && sig_s[0] != '\0' && parse_uint(sig_s, &sig) < 0) {
    write_str("sh: kill failed\n");
    return;
  }
  if (kill((int)pid, (int)sig) < 0)
    write_str("sh: kill failed\n");
}

static void run_external(const char *cmd, const char *arg) {
  char path[SH_LINE_MAX + 5];
  char *argv[3];
  const char *prog;
  int pid;
  int status;

  if (strchr(cmd, '/') != NULL) {
    prog = cmd;
  } else {
    size_t i = 0;
    const char prefix[] = "/bin/";
    size_t j = 0;

    while (prefix[j] != '\0' && i + 1 < sizeof(path))
      path[i++] = prefix[j++];
    j = 0;
    while (cmd[j] != '\0' && i + 1 < sizeof(path))
      path[i++] = cmd[j++];
    path[i] = '\0';
    prog = path;
  }

  argv[0] = (char *)prog;
  argv[1] = (char *)arg;
  argv[2] = NULL;

  pid = fork();
  if (pid < 0) {
    write_str("sh: fork failed\n");
    return;
  }

  if (pid == 0) {
    execve(prog, argv, NULL);
    write_str("sh: exec failed\n");
    exit(127);
  }

  wait(&status);
}

static void run_line(char *line) {
  char *cmd;
  char *arg;
  char *arg2;

  cmd = skip_spaces(line);
  if (*cmd == '\0')
    return;

  arg = cmd;
  while (*arg != '\0' && !is_space(*arg))
    arg++;
  if (*arg != '\0') {
    *arg = '\0';
    arg++;
    arg = skip_spaces(arg);
  }

  arg2 = arg;
  while (*arg2 != '\0' && !is_space(*arg2))
    arg2++;
  if (*arg2 != '\0') {
    *arg2 = '\0';
    arg2++;
    arg2 = skip_spaces(arg2);
  }

  if (strcmp(cmd, "exit") == 0) {
    exit(0);
  } else if (strcmp(cmd, "help") == 0) {
    write_str("built-ins: cat, cd, drop, echo, exit, help, id, kill, mkdir, "
              "pwd, rm, stat, sync, wifi\n");
  } else if (strcmp(cmd, "echo") == 0) {
    write_str(arg);
    write_str("\n");
  } else if (strcmp(cmd, "id") == 0) {
    write_str("uid=");
    write_uint((unsigned int)getuid());
    write_str("\n");
  } else if (strcmp(cmd, "drop") == 0) {
    if (setuid(1000) == 0)
      write_str("uid=1000\n");
    else
      write_str("sh: operation not permitted\n");
  } else if (strcmp(cmd, "cat") == 0) {
    cmd_cat(arg);
  } else if (strcmp(cmd, "cd") == 0) {
    if (arg[0] == '\0' || chdir(arg) < 0)
      write_str("sh: cd failed\n");
  } else if (strcmp(cmd, "pwd") == 0) {
    cmd_pwd();
  } else if (strcmp(cmd, "mkdir") == 0) {
    if (arg[0] == '\0' || mkdir(arg, 0755) < 0)
      write_str("sh: mkdir failed\n");
  } else if (strcmp(cmd, "rm") == 0) {
    if (arg[0] == '\0' || unlink(arg) < 0)
      write_str("sh: rm failed\n");
  } else if (strcmp(cmd, "stat") == 0) {
    cmd_stat(arg);
  } else if (strcmp(cmd, "kill") == 0) {
    cmd_kill(arg, arg2);
  } else if (strcmp(cmd, "sync") == 0) {
    if (sync() < 0)
      write_str("sh: sync failed\n");
  } else if (strcmp(cmd, "wifi") == 0) {
    if (strcmp(arg, "init") == 0) {
      int rc = atto_wifi(ATTO_WIFI_CMD_INIT);
      if (rc == 0)
        write_str("wifi: init ok\n");
      else if (rc == -19)
        write_str("wifi: device not found (8086:24fd)\n");
      else if (rc == -38)
        write_str("wifi: not available in this build\n");
      else {
        write_str("wifi: init failed rc=");
        write_uint((unsigned int)(-rc));
        write_str("\n");
      }
    } else if (strcmp(arg, "diag") == 0) {
      int rc = atto_wifi(ATTO_WIFI_CMD_DIAG);
      if (rc == -38)
        write_str("wifi: not available in this build\n");
      else if (rc < 0) {
        write_str("wifi: diag failed rc=");
        write_uint((unsigned int)(-rc));
        write_str("\n");
      }
    } else if (strcmp(arg, "path") == 0) {
      int rc = atto_wifi(ATTO_WIFI_CMD_PATH);
      if (rc == -38)
        write_str("wifi: not available in this build\n");
      else if (rc < 0) {
        write_str("wifi: path failed rc=");
        write_uint((unsigned int)(-rc));
        write_str("\n");
      }
    } else {
      write_str("usage: wifi init|diag|path\n");
    }
  } else {
    run_external(cmd, arg);
  }
}

int main(int argc, char **argv, char **envp) {
  char line[SH_LINE_MAX];
  size_t len = 0;

  (void)argc;
  (void)argv;
  (void)envp;
  write_str("atto# ");
  for (;;) {
    char c;
    long n = read(0, &c, 1);

    if (n <= 0)
      exit(0);

    if (c == '\r' || c == '\n') {
      write_str("\n");
      line[len] = '\0';
      run_line(line);
      len = 0;
      write_str("atto# ");
      continue;
    }

    if (c == 0x7f || c == '\b') {
      if (len > 0) {
        len--;
        write_str("\b \b");
      }
      continue;
    }

    if ((unsigned char)c >= 0x20 && (unsigned char)c <= 0x7e) {
      if (len + 1 < SH_LINE_MAX) {
        line[len++] = c;
        write(1, &c, 1);
      }
      continue;
    }

    /* Ignore other control characters. */
  }
}
