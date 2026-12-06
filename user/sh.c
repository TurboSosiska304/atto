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

static void cmd_cat(const char *path) {
  char buf[128];
  int fd;
  long n;

  if (path[0] == '\0') {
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

  if (strcmp(cmd, "exit") == 0) {
    exit(0);
  } else if (strcmp(cmd, "help") == 0) {
    write_str("built-ins: cat, drop, echo, exit, help, id\n");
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
  } else {
    run_external(cmd, arg);
  }
}

int main(void) {
  char line[SH_LINE_MAX];
  size_t len = 0;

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
