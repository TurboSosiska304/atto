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

static void print_ip(uint32_t address) {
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
  const char *payload = "atto-ping";
  uint32_t address = IPV4(127, 0, 0, 1);
  struct sockaddr_in destination;
  int fd;
  int replies = 0;
  int attempt;
  int spin;

  (void)envp;

  if (argc > 1 && !parse_ip(argv[1], &address)) {
    write(1, "ping: bad address\n", 18);
    return 1;
  }

  fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_ICMP);
  if (fd < 0) {
    write(1, "ping: socket failed\n", 20);
    return 1;
  }

  for (attempt = 0; attempt < 3; attempt++) {
    int replied = 0;
    int send_tries;

    memset(&destination, 0, sizeof(destination));
    destination.sin_family = AF_INET;
    destination.sin_addr = address;

    for (send_tries = 0; send_tries < 3; send_tries++) {
      if (sendto(fd, payload, strlen(payload), 0, &destination,
                 sizeof(destination)) >= 0)
        break;

      for (spin = 0; spin < 100000; spin++) {
        struct sockaddr_in source;
        unsigned int source_length = sizeof(source);
        char buffer[64];

        (void)recvfrom(fd, buffer, sizeof(buffer), MSG_DONTWAIT, &source,
                       &source_length);
      }
    }

    if (send_tries >= 3) {
      write(1, "ping: send failed\n", 18);
      continue;
    }

    for (spin = 0; spin < 200000 && !replied; spin++) {
      struct sockaddr_in source;
      unsigned int source_length = sizeof(source);
      char buffer[64];
      long count = recvfrom(fd, buffer, sizeof(buffer), MSG_DONTWAIT, &source,
                            &source_length);

      if (count >= 0) {
        write(1, "ping reply from ", 16);
        print_ip(source.sin_addr);
        write(1, "\n", 1);
        replied = 1;
        replies++;
      }
    }

    if (!replied)
      write(1, "ping timeout\n", 13);
  }

  close(fd);

  if (replies == 0) {
    write(1, "ping failed\n", 12);
    return 1;
  }

  write(1, "ping ok\n", 8);
  return 0;
}
