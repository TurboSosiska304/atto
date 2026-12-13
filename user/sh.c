/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/atto.h"

#define SH_LINE_MAX 128
#define MAX_JOBS 8

struct job {
  int used;
  int id;
  int pgid;
  int stopped;
  char cmd[64];
};

static struct job jobs[MAX_JOBS];
static int next_job_id = 1;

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

static void write_int(int value) {
  char buf[16];
  size_t i = sizeof(buf);
  unsigned int v;

  if (value < 0) {
    write(1, "-", 1);
    v = (unsigned int)(-value);
  } else {
    v = (unsigned int)value;
  }
  if (v == 0) {
    write(1, "0", 1);
    return;
  }
  while (v > 0 && i > 0) {
    buf[--i] = (char)('0' + (v % 10));
    v /= 10;
  }
  write(1, buf + i, sizeof(buf) - i);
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

static int parse_int(const char *s, int *value) {
  unsigned int v = 0;
  int sign = 1;

  if (s == NULL || *s == '\0')
    return -1;
  if (*s == '-') {
    sign = -1;
    s++;
  }
  if (parse_uint(s, &v) < 0)
    return -1;
  *value = sign * (int)v;
  return 0;
}

static void copy_cmd(char *dst, size_t dst_size, const char *src) {
  size_t i = 0;

  if (dst_size == 0)
    return;
  if (src == NULL)
    src = "";
  while (i + 1 < dst_size && src[i] != '\0') {
    dst[i] = src[i];
    i++;
  }
  dst[i] = '\0';
}

static struct job *job_add(int pgid, const char *cmd, int stopped) {
  int i;

  for (i = 0; i < MAX_JOBS; i++) {
    if (!jobs[i].used) {
      jobs[i].used = 1;
      jobs[i].id = next_job_id++;
      jobs[i].pgid = pgid;
      jobs[i].stopped = stopped;
      copy_cmd(jobs[i].cmd, sizeof(jobs[i].cmd), cmd);
      return &jobs[i];
    }
  }
  return NULL;
}

static struct job *job_find_id(int id) {
  int i;

  for (i = 0; i < MAX_JOBS; i++) {
    if (jobs[i].used && jobs[i].id == id)
      return &jobs[i];
  }
  return NULL;
}

static struct job *job_find_pgid(int pgid) {
  int i;

  for (i = 0; i < MAX_JOBS; i++) {
    if (jobs[i].used && jobs[i].pgid == pgid)
      return &jobs[i];
  }
  return NULL;
}

static struct job *job_current(void) {
  int i;
  struct job *best = NULL;

  for (i = 0; i < MAX_JOBS; i++) {
    if (jobs[i].used) {
      if (best == NULL || jobs[i].id > best->id)
        best = &jobs[i];
    }
  }
  return best;
}

static void job_remove(struct job *job) {
  if (job != NULL)
    job->used = 0;
}

static void print_job(struct job *job, const char *state) {
  if (job == NULL)
    return;
  write_str("[");
  write_int(job->id);
  write_str("] ");
  write_str(state);
  write_str(" pgid=");
  write_int(job->pgid);
  write_str(" ");
  write_str(job->cmd);
  write_str("\n");
}

static void reap_jobs(void) {
  int i;

  for (i = 0; i < MAX_JOBS; i++) {
    int status = 0;
    int r;

    if (!jobs[i].used)
      continue;
    r = waitpid(-jobs[i].pgid, &status, WNOHANG | WUNTRACED | WCONTINUED);
    if (r == 0)
      continue;
    if (r < 0) {
      jobs[i].used = 0;
      continue;
    }
    if (WIFSTOPPED(status)) {
      jobs[i].stopped = 1;
      print_job(&jobs[i], "stopped");
    } else if (WIFCONTINUED(status)) {
      jobs[i].stopped = 0;
    } else if (WIFEXITED(status) || WIFSIGNALED(status)) {
      print_job(&jobs[i], "done");
      jobs[i].used = 0;
    }
  }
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

struct sh_dirent64 {
  uint64_t ino;
  int64_t off;
  uint16_t reclen;
  uint8_t type;
  char name[];
};

static void cmd_ls(const char *path) {
  char buffer[512];
  int fd;
  long count;

  if (path == NULL || path[0] == '\0')
    path = "/";
  if (path[0] == '-') {
    write_str("sh: ls: options are not supported\n");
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
    size_t offset = 0;

    count = getdents64(fd, buffer, sizeof(buffer));
    if (count < 0) {
      write_str("sh: ls failed\n");
      break;
    }
    if (count == 0)
      break;
    while (offset < (size_t)count) {
      struct sh_dirent64 *entry = (struct sh_dirent64 *)(buffer + offset);

      if (entry->reclen == 0)
        break;
      write_str(entry->name);
      write_str("  ");
      offset += entry->reclen;
    }
  }
  close(fd);
  write_str("\n");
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
  int pid = 0;
  unsigned int sig = 15;

  if (parse_int(pid_s, &pid) < 0) {
    write_str("sh: kill failed\n");
    return;
  }
  if (sig_s != NULL && sig_s[0] != '\0' && parse_uint(sig_s, &sig) < 0) {
    write_str("sh: kill failed\n");
    return;
  }
  if (kill(pid, (int)sig) < 0)
    write_str("sh: kill failed\n");
}

static void cmd_jobs(void) {
  int i;

  for (i = 0; i < MAX_JOBS; i++) {
    if (!jobs[i].used)
      continue;
    print_job(&jobs[i], jobs[i].stopped ? "stopped" : "running");
  }
}

static struct job *parse_job_arg(const char *arg) {
  int id;

  if (arg == NULL || arg[0] == '\0')
    return job_current();
  if (arg[0] == '%')
    arg++;
  if (parse_int(arg, &id) < 0)
    return NULL;
  return job_find_id(id);
}

static void wait_foreground(int pgid, const char *cmd) {
  int status = 0;

  for (;;) {
    int r = waitpid(-pgid, &status, WUNTRACED);

    if (r < 0)
      break;
    if (WIFSTOPPED(status)) {
      struct job *job = job_find_pgid(pgid);
      if (job == NULL)
        job = job_add(pgid, cmd, 1);
      if (job != NULL) {
        job->stopped = 1;
        print_job(job, "stopped");
      }
      break;
    }
    if (WIFEXITED(status) || WIFSIGNALED(status)) {
      struct job *job = job_find_pgid(pgid);
      if (job != NULL)
        job_remove(job);
      break;
    }
  }

  tcsetpgrp(0, getpgrp());
}

static void cmd_fg(const char *arg) {
  struct job *job = parse_job_arg(arg);

  if (job == NULL) {
    write_str("sh: fg: no such job\n");
    return;
  }
  job->stopped = 0;
  tcsetpgrp(0, job->pgid);
  kill(-job->pgid, SIGCONT);
  wait_foreground(job->pgid, job->cmd);
}

static void cmd_bg(const char *arg) {
  struct job *job = parse_job_arg(arg);

  if (job == NULL) {
    write_str("sh: bg: no such job\n");
    return;
  }
  job->stopped = 0;
  kill(-job->pgid, SIGCONT);
  print_job(job, "running");
}

static void run_external(const char *cmd, const char *arg, const char *arg2,
                         int background) {
  char path[SH_LINE_MAX + 5];
  char *argv[4];
  const char *prog;
  int pid;
  int argc = 0;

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

  argv[argc++] = (char *)prog;
  if (arg != NULL && arg[0] != '\0')
    argv[argc++] = (char *)arg;
  if (arg2 != NULL && arg2[0] != '\0')
    argv[argc++] = (char *)arg2;
  argv[argc] = NULL;

  pid = fork();
  if (pid < 0) {
    write_str("sh: fork failed\n");
    return;
  }

  if (pid == 0) {
    setpgid(0, 0);
    if (!background)
      tcsetpgrp(0, getpid());
    signal(SIGTSTP, SIG_DFL);
    signal(SIGTTIN, SIG_DFL);
    signal(SIGTTOU, SIG_DFL);
    signal(SIGINT, SIG_DFL);
    execve(prog, argv, NULL);
    write_str("sh: exec failed\n");
    exit(127);
  }

  setpgid(pid, pid);
  if (background) {
    struct job *job = job_add(pid, cmd, 0);
    if (job != NULL) {
      write_str("[");
      write_int(job->id);
      write_str("] ");
      write_int(pid);
      write_str("\n");
    }
  } else {
    tcsetpgrp(0, pid);
    wait_foreground(pid, cmd);
  }
}

static void run_line(char *line) {
  char *cmd;
  char *arg;
  char *arg2;
  int background = 0;
  size_t n;

  cmd = skip_spaces(line);
  if (*cmd == '\0')
    return;

  n = strlen(cmd);
  while (n > 0 && is_space(cmd[n - 1])) {
    cmd[n - 1] = '\0';
    n--;
  }
  if (n > 0 && cmd[n - 1] == '&') {
    background = 1;
    cmd[n - 1] = '\0';
    n--;
    while (n > 0 && is_space(cmd[n - 1])) {
      cmd[n - 1] = '\0';
      n--;
    }
  }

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

  /* Handle trailing & on arg/arg2 (simple parser). */
  if (!background) {
    size_t a2n = strlen(arg2);
    size_t an = strlen(arg);
    if (a2n > 0 && arg2[a2n - 1] == '&') {
      background = 1;
      arg2[a2n - 1] = '\0';
    } else if (an > 0 && arg[an - 1] == '&' && arg2[0] == '\0') {
      background = 1;
      arg[an - 1] = '\0';
      while (an > 0 && is_space(arg[an - 1])) {
        arg[an - 1] = '\0';
        an--;
      }
    }
  }

  if (strcmp(cmd, "exit") == 0) {
    exit(0);
  } else if (strcmp(cmd, "help") == 0) {
    write_str("built-ins: bg, cat, cd, drop, echo, exit, fg, help, id, "
              "jobs, kill, ls, mkdir, pwd, rm, stat, sync, wifi\n");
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
  } else if (strcmp(cmd, "ls") == 0) {
    cmd_ls(arg);
  } else if (strcmp(cmd, "cd") == 0) {
    if (arg[0] == '\0') {
      write_str("sh: cd: missing path\n");
    } else if (chdir(arg) < 0) {
      struct stat st;

      if (stat(arg, &st) == 0 && (st.st_mode & S_IFMT) != S_IFDIR)
        write_str("sh: cd: not a directory\n");
      else
        write_str("sh: cd: no such directory\n");
    }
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
  } else if (strcmp(cmd, "jobs") == 0) {
    cmd_jobs();
  } else if (strcmp(cmd, "fg") == 0) {
    cmd_fg(arg);
  } else if (strcmp(cmd, "bg") == 0) {
    cmd_bg(arg);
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
    run_external(cmd, arg, arg2, background);
  }
}

int main(int argc, char **argv, char **envp) {
  char line[SH_LINE_MAX];
  size_t len = 0;

  (void)argc;
  (void)argv;
  (void)envp;

  setpgid(0, 0);
  tcsetpgrp(0, getpgrp());
  signal(SIGTSTP, SIG_IGN);
  signal(SIGTTIN, SIG_IGN);
  signal(SIGTTOU, SIG_IGN);

  write_str("atto# ");
  for (;;) {
    char c;
    long n = read(0, &c, 1);

    if (n < 0) {
      /* Interrupted by signal; redraw prompt if line empty. */
      if (len == 0)
        write_str("\natto# ");
      continue;
    }
    if (n == 0)
      exit(0);

    if (c == '\r' || c == '\n') {
      write_str("\n");
      line[len] = '\0';
      run_line(line);
      reap_jobs();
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
  }
}
