/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/atto.h"

/*
 * Kernel soak workload for the 0.6.0 release gate.
 *
 * Exercises page-cache-backed file I/O, fork/exec churn, mmap (anonymous and
 * file-backed demand paging), TCP loopback, and allocation churn. Prints
 * periodic memory/page-cache/scheduler/TCP counters and exits 0 only after the
 * load and idle phases complete without panics, lost wakeups, or leak growth.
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

static int read_control_byte(void) {
  char c;
  int result = (int)read(0, &c, 1);

  if (result == 1)
    return (unsigned char)c;
  return -1;
}

static void fail(const char *reason) {
  restore_control_stdin();
  putstr("soak: FAIL ");
  putstr(reason);
  putstr("\n");
  exit(1);
}

static int64_t now_seconds(void) {
  struct timespec ts;

  if (clock_gettime(CLOCK_REALTIME, &ts) != 0)
    return -1;
  return ts.tv_sec;
}

static uint64_t parse_kv_u64(const char *text, size_t count, const char *key) {
  size_t key_len = strlen(key);
  const char *p = text;
  const char *end = text + count;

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

static int read_file(const char *path, char *buffer, size_t capacity) {
  int fd;
  long count;

  fd = open(path, O_RDONLY);
  if (fd < 0)
    return -1;
  count = read(fd, buffer, capacity - 1);
  close(fd);
  if (count <= 0)
    return -1;
  buffer[count] = '\0';
  return (int)count;
}

static uint64_t parse_meminfo_kb(const char *key) {
  char buffer[512];
  int count = read_file("/proc/meminfo", buffer, sizeof(buffer));

  if (count < 0)
    return 0;
  return parse_kv_u64(buffer, (size_t)count, key);
}

static uint64_t parse_pagecache(const char *key) {
  char buffer[512];
  int count = read_file("/proc/pagecache", buffer, sizeof(buffer));

  if (count < 0)
    return 0;
  return parse_kv_u64(buffer, (size_t)count, key);
}

static uint64_t sum_sched_counter(const char *key) {
  char buffer[2048];
  int count =
      read_file("/sys/kernel/debug/scheduler/tasks", buffer, sizeof(buffer));
  size_t key_len = strlen(key);
  const char *p;
  const char *end;
  uint64_t total = 0;

  if (count < 0)
    return 0;
  p = buffer;
  end = buffer + count;
  while (p < end) {
    const char *line = p;
    const char *line_end = p;

    while (line_end < end && *line_end != '\n')
      line_end++;
    p = line_end < end ? line_end + 1 : line_end;
    if ((size_t)(line_end - line) < 4 || memcmp(line, "cpu=", 4) != 0)
      continue;
    {
      const char *cursor = line;

      while (cursor < line_end) {
        if ((size_t)(line_end - cursor) > key_len &&
            memcmp(cursor, key, key_len) == 0 && cursor[key_len] == '=') {
          uint64_t value = 0;
          const char *q = cursor + key_len + 1;

          while (q < line_end && *q >= '0' && *q <= '9') {
            value = value * 10 + (uint64_t)(*q - '0');
            q++;
          }
          total += value;
          break;
        }
        while (cursor < line_end && *cursor != ' ')
          cursor++;
        while (cursor < line_end && *cursor == ' ')
          cursor++;
      }
    }
  }
  return total;
}

static void print_counters(const char *tag, uint64_t iter, uint64_t tcp_ok) {
  uint64_t memfree = parse_meminfo_kb("MemFree");
  uint64_t memavail = parse_meminfo_kb("MemAvailable");
  uint64_t pc_pages = parse_pagecache("Pages");
  uint64_t pc_hits = parse_pagecache("Hits");
  uint64_t pc_misses = parse_pagecache("Misses");
  uint64_t pc_dirty = parse_pagecache("Dirty");
  uint64_t sched_sw = sum_sched_counter("switches");
  uint64_t sched_wake = sum_sched_counter("wakeups");

  putstr("soak: ");
  putstr(tag);
  putstr(" iter=");
  putu64(iter);
  putstr(" tcp=");
  putu64(tcp_ok);
  putstr(" memfree_kb=");
  putu64(memfree);
  putstr(" memavail_kb=");
  putu64(memavail);
  putstr(" pc_pages=");
  putu64(pc_pages);
  putstr(" pc_dirty=");
  putu64(pc_dirty);
  putstr(" pc_hits=");
  putu64(pc_hits);
  putstr(" pc_misses=");
  putu64(pc_misses);
  putstr(" sched_switches=");
  putu64(sched_sw);
  putstr(" sched_wakeups=");
  putu64(sched_wake);
  putstr("\n");
}

static void check_leak_limits(uint64_t baseline_free, uint64_t baseline_avail,
                              uint64_t min_free_ratio, const char *phase) {
  uint64_t free_kb = parse_meminfo_kb("MemFree");
  uint64_t avail_kb = parse_meminfo_kb("MemAvailable");
  uint64_t min_free = baseline_free * min_free_ratio / 100;
  uint64_t min_avail = baseline_avail * min_free_ratio / 100;

  if (baseline_free == 0)
    return;
  if (free_kb < min_free && avail_kb < min_avail) {
    putstr("soak: leak limit ");
    putstr(phase);
    putstr(" memfree_kb=");
    putu64(free_kb);
    putstr(" min_free_kb=");
    putu64(min_free);
    putstr(" memavail_kb=");
    putu64(avail_kb);
    putstr(" min_avail_kb=");
    putu64(min_avail);
    putstr("\n");
    fail("leak_growth");
  }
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

  pid = fork();
  if (pid < 0)
    return -1;
  if (pid == 0)
    exit(0);
  if (waitpid(pid, &status, 0) != pid)
    return -1;
  if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
    return -1;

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
    uint64_t digit = (uint64_t)(text[i] - '0');

    if (result > ((uint64_t)-1 - digit) / 10)
      return -1;
    result = result * 10 + digit;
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

static size_t collect_u64_args(int argc, char **argv, uint64_t *values,
                               size_t max_values, int *control_mode) {
  size_t count = 0;
  int i;

  for (i = 1; i < argc; i++) {
    const char *p = argv[i];

    while (*p != '\0') {
      const char *q;
      size_t len;
      char token[32];

      while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
        p++;
      if (*p == '\0')
        break;
      q = p;
      while (*p != '\0' && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n')
        p++;
      len = (size_t)(p - q);
      if (len == 0 || len >= sizeof(token))
        fail("bad_arg");
      memcpy(token, q, len);
      token[len] = '\0';
      if (strcmp(token, "ctl") == 0) {
        *control_mode = 1;
        continue;
      }
      if (count >= max_values)
        fail("too many arguments");
      if (parse_u64(token, &values[count]) != 0)
        fail("bad_arg");
      count++;
    }
  }
  return count;
}

static void sleep_seconds(uint64_t seconds) {
  struct timespec req;

  req.tv_sec = (int64_t)seconds;
  req.tv_nsec = 0;
  while (nanosleep(&req, &req) != 0) {
    if (req.tv_sec <= 0 && req.tv_nsec <= 0)
      break;
  }
}

int main(int argc, char **argv, char **envp) {
  uint64_t load_seconds = 120;
  uint64_t idle_seconds = 30;
  uint64_t report_every = 25;
  uint64_t min_free_ratio = 40;
  uint64_t args[4];
  size_t arg_count;
  uint64_t iter = 0;
  uint64_t tcp_ok = 0;
  int64_t start;
  int64_t load_end;
  uint64_t baseline_free;
  uint64_t baseline_avail;
  int control_mode = 0;

  (void)envp;

  arg_count = collect_u64_args(argc, argv, args, 4, &control_mode);
  if (arg_count > 0)
    load_seconds = args[0];
  if (arg_count > 1)
    idle_seconds = args[1];
  if (arg_count > 2)
    report_every = args[2];
  if (arg_count > 3)
    min_free_ratio = args[3];
  if (report_every == 0)
    report_every = 1;
  if (min_free_ratio == 0 || min_free_ratio > 100)
    fail("bad_min_free_ratio");

  putstr("soak: start load=");
  putu64(load_seconds);
  putstr(" idle=");
  putu64(idle_seconds);
  putstr(" report_every=");
  putu64(report_every);
  putstr(" min_free_ratio=");
  putu64(min_free_ratio);
  putstr("\n");

  mkdir(SOAK_DIR, 0755);

  baseline_free = parse_meminfo_kb("MemFree");
  baseline_avail = parse_meminfo_kb("MemAvailable");
  if (baseline_avail == 0)
    baseline_avail = baseline_free;
  putstr("soak: baseline memfree_kb=");
  putu64(baseline_free);
  putstr(" memavail_kb=");
  putu64(baseline_avail);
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
    tcp_ok++;
    if ((iter % report_every) == 0) {
      print_counters("progress", iter, tcp_ok);
      check_leak_limits(baseline_free, baseline_avail, min_free_ratio,
                        "progress");
    }
  }

  putstr("soak: load done iter=");
  putu64(iter);
  putstr(" tcp=");
  putu64(tcp_ok);
  putstr("\n");
  print_counters("after_load", iter, tcp_ok);
  check_leak_limits(baseline_free, baseline_avail, min_free_ratio,
                    "after_load");

  if (control_mode) {
    uint64_t ticks = 0;

    for (;;) {
      int command = read_control_byte();

      if (command == 'q' || command == 'Q')
        break;
      sleep_seconds(1);
      ticks++;
      if ((ticks % 10) == 0) {
        print_counters("idle", iter, tcp_ok);
        check_leak_limits(baseline_free, baseline_avail, min_free_ratio,
                          "idle");
      }
    }
  } else if (idle_seconds > 0) {
    int64_t idle_start = now_seconds();
    int64_t idle_end = idle_start + (int64_t)idle_seconds;
    int64_t next_report = idle_start;

    while (now_seconds() < idle_end) {
      int64_t now = now_seconds();

      if (now >= next_report) {
        print_counters("idle", iter, tcp_ok);
        check_leak_limits(baseline_free, baseline_avail, min_free_ratio,
                          "idle");
        next_report = now + 10;
      }
      {
        int64_t left = idle_end - now;

        if (left > 0)
          sleep_seconds((uint64_t)(left > 1 ? 1 : left));
      }
    }
    print_counters("idle", iter, tcp_ok);
    check_leak_limits(baseline_free, baseline_avail, min_free_ratio, "idle");
  }
  restore_control_stdin();
  print_counters("final", iter, tcp_ok);
  check_leak_limits(baseline_free, baseline_avail, min_free_ratio, "final");
  putstr("soak: PASS iter=");
  putu64(iter);
  putstr(" tcp=");
  putu64(tcp_ok);
  putstr("\n");
  return 0;
}
