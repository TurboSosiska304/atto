/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/atto.h"

/*
 * Kernel soak workload for the 0.5.0 release gate.
 *
 * Exercises page-cache-backed file I/O, fork/exec churn, mmap (anonymous and
 * file-backed demand paging), TCP loopback, and allocation churn. Prints
 * periodic memory counters and exits 0 only after the load and idle phases
 * complete without panics, lost wakeups, or counter errors.
 */

#define SOAK_DIR "/soakdir"
#define SOAK_FILE SOAK_DIR "/work.bin"
#define SOAK_FILE2 SOAK_DIR "/work2.bin"
#define SOAK_RENAME SOAK_DIR "/work.renamed"
#define SOAK_FILE_SIZE 4096
#define SOAK_MMAP_PAGES 4
#define SOAK_TCP_PORT 31337

static void putstr(const char *text) {
  write(1, text, strlen(text));
}

static void putu64(uint64_t value) {
  char digits[21];
  size_t index = sizeof(digits) - 1;

  digits[index] = '\0';
  if (value == 0) {
    putstr("0");
    return;
  }
  while (value > 0 && index > 0) {
    digits[--index] = (char)('0' + (value % 10));
    value /= 10;
  }
  putstr(digits + index);
}

static int g_control_stdin_flags = -1;

static void restore_control_stdin(void) {
  if (g_control_stdin_flags >= 0) {
    (void)fcntl(0, F_SETFL, g_control_stdin_flags);
    g_control_stdin_flags = -1;
  }
}

static void fail(const char *reason) {
  restore_control_stdin();
  putstr("soak: FAIL ");
  putstr(reason);
  putstr("\n");
  exit(1);
}

static int read_control_byte(void) {
  char c;
  int result = (int)read(0, &c, 1);

  if (result == 1)
    return (unsigned char)c;
  return -1;
}

static int64_t now_seconds(void) {
  struct timespec ts;

  if (clock_gettime(CLOCK_REALTIME, &ts) != 0)
    return -1;
  return ts.tv_sec;
}

static uint64_t parse_meminfo_kb(const char *key) {
  char buffer[512];
  int fd;
  long count;
  size_t key_len = strlen(key);
  const char *p;
  const char *end;

  fd = open("/proc/meminfo", O_RDONLY);
  if (fd < 0)
    return 0;
  count = read(fd, buffer, sizeof(buffer) - 1);
  close(fd);
  if (count <= 0)
    return 0;
  buffer[count] = '\0';

  p = buffer;
  end = buffer + count;
  while (p < end) {
    size_t line_len = 0;
    const char *line = p;

    while (p < end && *p != '\n') {
      p++;
      line_len++;
    }
    if (p < end)
      p++;
    if (line_len >= key_len && memcmp(line, key, key_len) == 0) {
      uint64_t value = 0;
      const char *cursor = line + key_len;

      while (cursor < line + line_len &&
             (*cursor == ' ' || *cursor == '\t' || *cursor == ':'))
        cursor++;
      while (cursor < line + line_len && *cursor >= '0' && *cursor <= '9') {
        value = value * 10 + (uint64_t)(*cursor - '0');
        cursor++;
      }
      return value;
    }
  }
  return 0;
}

static uint64_t parse_pagecache(const char *key) {
  char buffer[512];
  int fd;
  long count;
  size_t key_len = strlen(key);
  const char *p;
  const char *end;

  fd = open("/proc/pagecache", O_RDONLY);
  if (fd < 0)
    return 0;
  count = read(fd, buffer, sizeof(buffer) - 1);
  close(fd);
  if (count <= 0)
    return 0;
  buffer[count] = '\0';

  p = buffer;
  end = buffer + count;
  while (p < end) {
    size_t line_len = 0;
    const char *line = p;

    while (p < end && *p != '\n') {
      p++;
      line_len++;
    }
    if (p < end)
      p++;
    if (line_len >= key_len && memcmp(line, key, key_len) == 0) {
      uint64_t value = 0;
      const char *cursor = line + key_len;

      while (cursor < line + line_len &&
             (*cursor == ' ' || *cursor == '\t' || *cursor == ':'))
        cursor++;
      while (cursor < line + line_len && *cursor >= '0' && *cursor <= '9') {
        value = value * 10 + (uint64_t)(*cursor - '0');
        cursor++;
      }
      return value;
    }
  }
  return 0;
}

static void print_counters(const char *tag, uint64_t iter) {
  uint64_t memfree = parse_meminfo_kb("MemFree");
  uint64_t memavail = parse_meminfo_kb("MemAvailable");
  uint64_t pc_pages = parse_pagecache("Pages");
  uint64_t pc_hits = parse_pagecache("Hits");
  uint64_t pc_misses = parse_pagecache("Misses");

  putstr("soak: ");
  putstr(tag);
  putstr(" iter=");
  putu64(iter);
  putstr(" memfree_kb=");
  putu64(memfree);
  putstr(" memavail_kb=");
  putu64(memavail);
  putstr(" pc_pages=");
  putu64(pc_pages);
  putstr(" pc_hits=");
  putu64(pc_hits);
  putstr(" pc_misses=");
  putu64(pc_misses);
  putstr(" wall=");
  putu64((uint64_t)now_seconds());
  putstr("\n");
}

static int write_full(int fd, const void *buffer, size_t length) {
  const char *p = (const char *)buffer;
  size_t done = 0;

  while (done < length) {
    long count = write(fd, p + done, length - done);

    if (count <= 0)
      return -1;
    done += (size_t)count;
  }
  return 0;
}

static int read_exact(int fd, void *buffer, size_t length) {
  char *p = (char *)buffer;
  size_t done = 0;

  while (done < length) {
    long count = read(fd, p + done, length - done);

    if (count <= 0)
      return -1;
    done += (size_t)count;
  }
  return 0;
}

static int fill_pattern(char *buffer, size_t length, uint32_t seed) {
  size_t i;

  for (i = 0; i < length; i++) {
    seed = seed * 1664525U + 1013904223U + (uint32_t)i;
    buffer[i] = (char)(seed >> 24);
  }
  return 0;
}

static int check_pattern(const char *buffer, size_t length, uint32_t seed) {
  size_t i;

  for (i = 0; i < length; i++) {
    uint32_t expected = seed * 1664525U + 1013904223U + (uint32_t)i;
    char want = (char)(expected >> 24);

    if (buffer[i] != want)
      return -1;
    seed = expected;
  }
  return 0;
}

static int soak_file_io(uint64_t iter) {
  char buffer[SOAK_FILE_SIZE];
  char readback[SOAK_FILE_SIZE];
  int fd;
  uint32_t seed = (uint32_t)iter ^ 0x5a5a1234U;

  fill_pattern(buffer, sizeof(buffer), seed);

  fd = open(SOAK_FILE, O_WRONLY | O_CREAT, 0644);
  if (fd < 0)
    return -1;
  if (write_full(fd, buffer, sizeof(buffer)) != 0) {
    close(fd);
    return -1;
  }
  if (close(fd) < 0)
    return -1;

  fd = open(SOAK_FILE, O_RDONLY);
  if (fd < 0)
    return -1;
  if (read_exact(fd, readback, sizeof(readback)) != 0) {
    close(fd);
    return -1;
  }
  close(fd);
  if (check_pattern(readback, sizeof(readback), seed) != 0)
    return -1;

  /* Rewrite with a different pattern. */
  seed ^= 0x00ff00ffU;
  fill_pattern(buffer, sizeof(buffer), seed);
  fd = open(SOAK_FILE, O_WRONLY | O_CREAT, 0644);
  if (fd < 0)
    return -1;
  if (write_full(fd, buffer, sizeof(buffer)) != 0) {
    close(fd);
    return -1;
  }
  close(fd);

  fd = open(SOAK_FILE, O_RDONLY);
  if (fd < 0)
    return -1;
  if (read_exact(fd, readback, sizeof(readback)) != 0) {
    close(fd);
    return -1;
  }
  close(fd);
  if (check_pattern(readback, sizeof(readback), seed) != 0)
    return -1;

  /* Rename, read back, truncate, unlink. */
  unlink(SOAK_RENAME);
  if (rename(SOAK_FILE, SOAK_RENAME) != 0)
    return -1;
  fd = open(SOAK_RENAME, O_RDONLY);
  if (fd < 0)
    return -1;
  if (read_exact(fd, readback, sizeof(readback)) != 0) {
    close(fd);
    return -1;
  }
  close(fd);
  if (check_pattern(readback, sizeof(readback), seed) != 0)
    return -1;

  if (truncate(SOAK_RENAME, 128) != 0)
    return -1;
  fd = open(SOAK_RENAME, O_RDONLY);
  if (fd < 0)
    return -1;
  {
    long count = read(fd, readback, sizeof(readback));

    close(fd);
    if (count != 128)
      return -1;
  }
  if (unlink(SOAK_RENAME) != 0)
    return -1;

  return 0;
}

static int soak_fork_exec(void) {
  int pid;
  int status;

  /* Plain fork/exit churn. */
  pid = fork();
  if (pid < 0)
    return -1;
  if (pid == 0)
    exit(0);
  if (waitpid(pid, &status, 0) != pid)
    return -1;
  if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
    return -1;

  /* Fork + exec a small program. */
  pid = fork();
  if (pid < 0)
    return -1;
  if (pid == 0) {
    static char *argv[] = {(char *)"/bin/hello", NULL};
    static char *envp[] = {NULL};

    execve("/bin/hello", argv, envp);
    exit(127);
  }
  if (waitpid(pid, &status, 0) != pid)
    return -1;
  if (!WIFEXITED(status))
    return -1;
  if (WEXITSTATUS(status) != 0)
    return -1;

  return 0;
}

static int soak_mmap_anon(void) {
  size_t length = SOAK_MMAP_PAGES * 4096;
  volatile unsigned char *p;
  size_t i;

  p = (volatile unsigned char *)mmap(0, length, PROT_READ | PROT_WRITE,
                                     MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if ((long)p < 0 || p == 0)
    return -1;

  for (i = 0; i < length; i += 4096)
    p[i] = (unsigned char)(i ^ 0x5a);
  for (i = 0; i < length; i += 4096) {
    if (p[i] != (unsigned char)(i ^ 0x5a)) {
      munmap((void *)p, length);
      return -1;
    }
  }

  if (munmap((void *)p, length) != 0)
    return -1;
  return 0;
}

static int soak_mmap_file(void) {
  char buffer[SOAK_FILE_SIZE];
  volatile unsigned char *p;
  int fd;
  size_t i;
  uint32_t seed = 0x42c0ffeeU;

  fill_pattern(buffer, sizeof(buffer), seed);
  fd = open(SOAK_FILE2, O_WRONLY | O_CREAT, 0644);
  if (fd < 0)
    return -1;
  if (write_full(fd, buffer, sizeof(buffer)) != 0) {
    close(fd);
    return -1;
  }
  close(fd);

  fd = open(SOAK_FILE2, O_RDONLY);
  if (fd < 0)
    return -1;
  p = (volatile unsigned char *)mmap(0, SOAK_FILE_SIZE, PROT_READ, MAP_PRIVATE,
                                     fd, 0);
  if ((long)p < 0 || p == 0) {
    close(fd);
    return -1;
  }
  for (i = 0; i < SOAK_FILE_SIZE; i++) {
    uint32_t expected = seed * 1664525U + 1013904223U + (uint32_t)i;
    unsigned char want = (unsigned char)(expected >> 24);

    if (p[i] != want) {
      munmap((void *)p, SOAK_FILE_SIZE);
      close(fd);
      return -1;
    }
    seed = expected;
  }
  if (munmap((void *)p, SOAK_FILE_SIZE) != 0) {
    close(fd);
    return -1;
  }
  close(fd);
  unlink(SOAK_FILE2);
  return 0;
}

static int send_all(int fd, const char *buf, size_t len) {
  size_t sent = 0;

  while (sent < len) {
    long count = send(fd, buf + sent, len - sent, 0);

    if (count <= 0)
      return -1;
    sent += (size_t)count;
  }
  return 0;
}

static int recv_all(int fd, char *buf, size_t len) {
  size_t got = 0;

  while (got < len) {
    long count = recv(fd, buf + got, len - got, 0);

    if (count <= 0)
      return -1;
    got += (size_t)count;
  }
  return 0;
}

static int soak_tcp_loopback(uint64_t iter) {
  struct sockaddr_in addr;
  int server = -1;
  int client = -1;
  int conn = -1;
  unsigned int addr_len = sizeof(addr);
  char msg[32];
  char buf[32];
  size_t i;
  uint16_t port = (uint16_t)(SOAK_TCP_PORT + (iter % 100));

  for (i = 0; i < sizeof(msg); i++)
    msg[i] = (char)('A' + (i % 23));

  server = socket(AF_INET, SOCK_STREAM, 0);
  if (server < 0)
    return -1;
  client = socket(AF_INET, SOCK_STREAM, 0);
  if (client < 0) {
    close(server);
    return -1;
  }

  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);
  addr.sin_addr = IPV4(127, 0, 0, 1);
  if (bind(server, &addr, sizeof(addr)) != 0) {
    close(client);
    close(server);
    return -1;
  }
  if (listen(server, 1) != 0) {
    close(client);
    close(server);
    return -1;
  }
  if (connect(client, &addr, sizeof(addr)) != 0) {
    close(client);
    close(server);
    return -1;
  }

  conn = accept(server, &addr, &addr_len);
  if (conn < 0) {
    close(client);
    close(server);
    return -1;
  }

  if (send_all(client, msg, sizeof(msg)) != 0) {
    close(conn);
    close(client);
    close(server);
    return -1;
  }
  if (recv_all(conn, buf, sizeof(buf)) != 0) {
    close(conn);
    close(client);
    close(server);
    return -1;
  }
  if (memcmp(buf, msg, sizeof(msg)) != 0) {
    close(conn);
    close(client);
    close(server);
    return -1;
  }

  close(conn);
  close(client);
  close(server);
  return 0;
}

static int parse_u64(const char *text, uint64_t *value) {
  uint64_t result = 0;
  size_t i = 0;

  if (text == NULL || text[0] == '\0')
    return -1;
  while (text[i] >= '0' && text[i] <= '9') {
    result = result * 10 + (uint64_t)(text[i] - '0');
    i++;
  }
  if (i == 0)
    return -1;
  while (text[i] == ' ' || text[i] == '\t' || text[i] == '\r' ||
         text[i] == '\n')
    i++;
  if (text[i] != '\0')
    return -1;
  *value = result;
  return 0;
}

static void sleep_seconds(uint64_t seconds) {
  struct timespec req;

  req.tv_sec = (int64_t)seconds;
  req.tv_nsec = 0;
  while (nanosleep(&req, &req) != 0) {
    /* Retry on interrupt, keeping remaining time. */
    if (req.tv_sec <= 0 && req.tv_nsec <= 0)
      break;
  }
}

int main(int argc, char **argv, char **envp) {
  uint64_t load_seconds = 120;
  uint64_t idle_seconds = 30;
  uint64_t report_every = 25;
  uint64_t iter = 0;
  int64_t start;
  int64_t load_end;
  uint64_t baseline_free;
  int control_mode = 0;
  int arg_slot = 0;
  int arg_index;

  (void)envp;

  /*
   * Parse whitespace-separated tokens across argv so both normal shells and
   * shells that join arguments into one string work. The optional "ctl"
   * token switches the phases to host-driven control bytes for long runs
   * where guest timer ticks can lag behind wall time under TCG.
   */
  for (arg_index = 1; arg_index < argc; arg_index++) {
    const char *p = argv[arg_index];

    while (*p != '\0') {
      char token[32];
      size_t length = 0;

      while (*p == ' ' || *p == '\t')
        p++;
      if (*p == '\0')
        break;
      while (*p != '\0' && *p != ' ' && *p != '\t') {
        if (length + 1 < sizeof(token))
          token[length++] = *p;
        p++;
      }
      token[length] = '\0';
      if (strcmp(token, "ctl") == 0) {
        control_mode = 1;
        continue;
      }
      if (arg_slot == 0) {
        if (parse_u64(token, &load_seconds) != 0)
          fail("bad load_seconds");
      } else if (arg_slot == 1) {
        if (parse_u64(token, &idle_seconds) != 0)
          fail("bad idle_seconds");
      } else if (arg_slot == 2) {
        if (parse_u64(token, &report_every) != 0)
          fail("bad report_every");
      } else {
        fail("too many arguments");
      }
      arg_slot++;
    }
  }
  if (report_every == 0)
    report_every = 1;

  putstr("soak: start load=");
  putu64(load_seconds);
  putstr(" idle=");
  putu64(idle_seconds);
  putstr(" report_every=");
  putu64(report_every);
  putstr("\n");

  mkdir(SOAK_DIR, 0755);

  baseline_free = parse_meminfo_kb("MemFree");
  putstr("soak: baseline memfree_kb=");
  putu64(baseline_free);
  putstr(" memavail_kb=");
  putu64(parse_meminfo_kb("MemAvailable"));
  putstr(" pc_pages=");
  putu64(parse_pagecache("Pages"));
  putstr("\n");

  start = now_seconds();
  if (start < 0)
    fail("clock_gettime");
  load_end = start + (int64_t)load_seconds;

  if (control_mode) {
    g_control_stdin_flags = fcntl(0, F_GETFL, 0);
    if (g_control_stdin_flags < 0 ||
        fcntl(0, F_SETFL, g_control_stdin_flags | O_NONBLOCK) < 0)
      fail("fcntl stdin");
  }

  for (;;) {
    if (control_mode) {
      int command = read_control_byte();

      if (command == 's' || command == 'S' || command == 'q' || command == 'Q')
        break;
    } else if (now_seconds() >= load_end) {
      break;
    }
    iter++;
    if (soak_file_io(iter) != 0)
      fail("file_io");
    if (soak_fork_exec() != 0)
      fail("fork_exec");
    if (soak_mmap_anon() != 0)
      fail("mmap_anon");
    if (soak_mmap_file() != 0)
      fail("mmap_file");
    if (soak_tcp_loopback(iter) != 0)
      fail("tcp_loopback");
    if ((iter % report_every) == 0)
      print_counters("progress", iter);
  }

  putstr("soak: load done iter=");
  putu64(iter);
  putstr("\n");
  print_counters("after_load", iter);

  if (control_mode) {
    uint64_t ticks = 0;

    for (;;) {
      int command = read_control_byte();

      if (command == 'q' || command == 'Q')
        break;
      sleep_seconds(1);
      ticks++;
      if ((ticks % 10) == 0)
        print_counters("idle", iter);
    }
  } else if (idle_seconds > 0) {
    int64_t idle_start = now_seconds();
    int64_t idle_end = idle_start + (int64_t)idle_seconds;
    int64_t next_report = idle_start;

    while (now_seconds() < idle_end) {
      int64_t now = now_seconds();

      if (now >= next_report) {
        print_counters("idle", iter);
        next_report = now + 10;
      }
      {
        int64_t left = idle_end - now;

        if (left > 0)
          sleep_seconds((uint64_t)(left > 1 ? 1 : left));
      }
    }
    print_counters("idle", iter);
  }

  restore_control_stdin();
  print_counters("final", iter);
  putstr("soak: PASS iter=");
  putu64(iter);
  putstr("\n");
  return 0;
}
