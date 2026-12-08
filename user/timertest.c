/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/atto.h"

static void write_str(const char *text) {
  write(1, text, strlen(text));
}

static void write_u64(uint64_t value) {
  char buffer[32];
  size_t index = sizeof(buffer);

  if (value == 0) {
    write(1, "0", 1);
    return;
  }

  while (value != 0 && index > 0) {
    buffer[--index] = (char)('0' + (value % 10U));
    value /= 10U;
  }
  write(1, buffer + index, sizeof(buffer) - index);
}

static int64_t elapsed_ms(const struct timespec *start,
                          const struct timespec *end) {
  int64_t sec = (int64_t)end->tv_sec - (int64_t)start->tv_sec;
  int64_t nsec = (int64_t)end->tv_nsec - (int64_t)start->tv_nsec;

  if (nsec < 0) {
    sec--;
    nsec += 1000000000L;
  }
  return sec * 1000 + nsec / 1000000L;
}

int main(void) {
  struct timespec start;
  struct timespec end;
  struct timespec req;
  int64_t ms;

  if (clock_gettime(CLOCK_MONOTONIC, &start) != 0) {
    write_str("timertest: clock_gettime failed\n");
    return 1;
  }

  req.tv_sec = 2;
  req.tv_nsec = 0;
  if (nanosleep(&req, NULL) != 0) {
    write_str("timertest: nanosleep failed\n");
    return 1;
  }

  if (clock_gettime(CLOCK_MONOTONIC, &end) != 0) {
    write_str("timertest: clock_gettime failed\n");
    return 1;
  }

  ms = elapsed_ms(&start, &end);
  write_str("timertest: elapsed_ms=");
  write_u64((uint64_t)ms);
  write_str("\n");

  if (ms < 1800 || ms > 2200) {
    write_str("timertest: fail\n");
    return 1;
  }

  write_str("timertest: ok\n");
  return 0;
}
