/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/atto.h"

static int parse_ip(const char *text, uint32_t *address) {
  uint32_t parts[4];
  size_t part = 0;
  const char *cursor = text;

  while (part < 4) {
    uint32_t value = 0;
    int digits = 0;

    while (*cursor >= '0' && *cursor <= '9') {
      value = value * 10U + (uint32_t)(*cursor - '0');
      cursor++;
      digits++;
      if (value > 255)
        return 0;
    }
    if (digits == 0)
      return 0;
    parts[part++] = value;
    if (part < 4) {
      if (*cursor != '.')
        return 0;
      cursor++;
    }
  }

  if (*cursor != '\0')
    return 0;
  *address = IPV4(parts[0], parts[1], parts[2], parts[3]);
  return 1;
}

static void write_ip(uint32_t address) {
  char text[16];
  size_t position = 0;
  unsigned int values[4] = {
      (unsigned int)(address & 0xffU),
      (unsigned int)((address >> 8) & 0xffU),
      (unsigned int)((address >> 16) & 0xffU),
      (unsigned int)((address >> 24) & 0xffU),
  };
  size_t index;

  for (index = 0; index < 4; index++) {
    unsigned int value = values[index];
    char digits[4];
    size_t count = 0;

    if (value == 0) {
      text[position++] = '0';
    } else {
      while (value != 0) {
        digits[count++] = (char)('0' + (value % 10U));
        value /= 10U;
      }
      while (count > 0)
        text[position++] = digits[--count];
    }
    if (index != 3)
      text[position++] = '.';
  }

  write(1, text, position);
}

int main(int argc, char **argv, char **envp) {
  uint32_t address = 0;
  uint32_t server = 0;
  const char *name;
  int result;

  (void)envp;

  if (argc < 2 || argv[1] == NULL || argv[1][0] == '\0') {
    write(1, "nslookup: missing name\n", 23);
    return 1;
  }

  name = argv[1];
  if (argc > 2 && argv[2] != NULL) {
    if (!parse_ip(argv[2], &server)) {
      write(1, "nslookup: bad server\n", 21);
      return 1;
    }
    result = dns_query(name, server, &address);
  } else {
    result = dns_resolve(name, &address);
  }

  if (result < 0) {
    write(1, "nslookup: failed\n", 17);
    return 1;
  }

  write(1, name, strlen(name));
  write(1, " -> ", 4);
  write_ip(address);
  write(1, "\n", 1);
  return 0;
}
