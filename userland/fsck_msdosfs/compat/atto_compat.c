/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static const char *atto_devname;

void setcdevname(const char *name, int preen) {
  (void)preen;
  atto_devname = name;
}

static void print_prefix(void) {
  if (atto_devname != NULL && atto_devname[0] != '\0') {
    fprintf(stderr, "%s: ", atto_devname);
  }
}

void pwarn(const char *fmt, ...) {
  va_list ap;

  print_prefix();
  va_start(ap, fmt);
  vfprintf(stderr, fmt, ap);
  va_end(ap);
}

void perr(const char *fmt, ...) {
  va_list ap;
  int err = errno;

  print_prefix();
  va_start(ap, fmt);
  vfprintf(stderr, fmt, ap);
  va_end(ap);
  fprintf(stderr, ": %s\n", strerror(err));
}

void pfatal(const char *fmt, ...) {
  va_list ap;

  print_prefix();
  va_start(ap, fmt);
  vfprintf(stderr, fmt, ap);
  va_end(ap);
  fprintf(stderr, "\n");
}

ssize_t atto_read_full(int fd, void *buf, size_t count) {
  size_t done = 0;
  unsigned char *p = (unsigned char *)buf;

  while (done < count) {
    ssize_t r = read(fd, p + done, count - done);

    if (r < 0) {
      if (errno == EINTR)
        continue;
      return -1;
    }
    if (r == 0)
      break;
    done += (size_t)r;
  }

  return (ssize_t)done;
}

ssize_t atto_write_full(int fd, const void *buf, size_t count) {
  size_t done = 0;
  const unsigned char *p = (const unsigned char *)buf;

  while (done < count) {
    ssize_t r = write(fd, p + done, count - done);

    if (r < 0) {
      if (errno == EINTR)
        continue;
      return -1;
    }
    if (r == 0) {
      errno = EIO;
      return -1;
    }
    done += (size_t)r;
  }

  return (ssize_t)done;
}
