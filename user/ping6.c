/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/atto.h"

static int hex_value(char c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return c - 'a' + 10;
  if (c >= 'A' && c <= 'F')
    return c - 'A' + 10;
  return -1;
}

static int parse_ipv6(const char *text, uint8_t out[16]) {
  uint16_t parts[8];
  size_t count = 0;
  size_t compress = 8;
  const char *cursor = text;
  size_t index;

  if (text == NULL || *text == '\0')
    return 0;

  if (*cursor == ':') {
    cursor++;
    if (*cursor != ':')
      return 0;
    compress = 0;
    cursor++;
    if (*cursor == '\0') {
      for (index = 0; index < 16; index++)
        out[index] = 0;
      return 1;
    }
  }

  while (*cursor != '\0') {
    uint32_t value = 0;
    int digits = 0;

    while (*cursor != '\0' && *cursor != ':') {
      int hex = hex_value(*cursor);

      if (hex < 0)
        return 0;
      value = (value << 4) | (uint32_t)hex;
      digits++;
      if (digits > 4)
        return 0;
      cursor++;
    }

    if (digits == 0)
      return 0;
    if (count >= 8)
      return 0;
    parts[count++] = (uint16_t)value;

    if (*cursor == '\0')
      break;
    cursor++;
    if (*cursor == ':') {
      if (compress != 8)
        return 0;
      compress = count;
      cursor++;
      if (*cursor == '\0')
        break;
    }
  }

  if (compress == 8) {
    if (count != 8)
      return 0;
  } else {
    size_t tail = count - compress;
    size_t zeros = 8 - count;
    size_t i;

    if (count > 8)
      return 0;
    for (i = 0; i < tail; i++)
      parts[7 - i] = parts[count - 1 - i];
    for (i = 0; i < zeros; i++)
      parts[compress + i] = 0;
    count = 8;
  }

  for (index = 0; index < 8; index++) {
    out[index * 2] = (uint8_t)(parts[index] >> 8);
    out[index * 2 + 1] = (uint8_t)(parts[index] & 0xffU);
  }
  return 1;
}

static void append_group(uint16_t group, char *text, size_t *position) {
  char digits[4];
  size_t count = 0;
  size_t index;

  if (group == 0) {
    text[(*position)++] = '0';
    return;
  }
  while (group != 0) {
    uint16_t nibble = (uint16_t)(group & 0x0fU);

    if (nibble < 10)
      digits[count++] = (char)('0' + nibble);
    else
      digits[count++] = (char)('a' + (nibble - 10));
    group = (uint16_t)(group >> 4);
  }
  for (index = 0; index < count; index++)
    text[(*position)++] = digits[count - index - 1];
}

static void print_ipv6(const uint8_t address[16]) {
  uint16_t groups[8];
  size_t best_start = 0;
  size_t best_len = 0;
  char text[64];
  size_t position = 0;
  size_t index;

  for (index = 0; index < 8; index++) {
    groups[index] = (uint16_t)((uint16_t)address[index * 2] << 8);
    groups[index] = (uint16_t)(groups[index] | address[index * 2 + 1]);
  }
  for (index = 0; index < 8;) {
    size_t start = index;

    while (index < 8 && groups[index] == 0)
      index++;
    if (index - start > best_len) {
      best_start = start;
      best_len = index - start;
    }
    if (index == start)
      index++;
  }
  if (best_len < 2)
    best_len = 0;

  for (index = 0; index < 8;) {
    if (best_len != 0 && index == best_start) {
      text[position++] = ':';
      text[position++] = ':';
      index += best_len;
      continue;
    }
    if (position != 0 && text[position - 1] != ':')
      text[position++] = ':';
    append_group(groups[index], text, &position);
    index++;
  }

  write(1, text, position);
}

int main(int argc, char **argv, char **envp) {
  const char *payload = "atto-ping6";
  struct sockaddr_in6 destination;
  uint8_t address[16];
  int fd;
  int replies = 0;
  int attempt;

  (void)envp;

  memset(address, 0, sizeof(address));
  address[15] = 1;
  if (argc > 1 && !parse_ipv6(argv[1], address)) {
    write(1, "ping6: bad address\n", 19);
    return 1;
  }

  fd = socket(AF_INET6, SOCK_DGRAM, IPPROTO_ICMPV6);
  if (fd < 0) {
    write(1, "ping6: socket failed\n", 21);
    return 1;
  }

  memset(&destination, 0, sizeof(destination));
  destination.sin6_family = AF_INET6;
  memcpy(destination.sin6_addr, address, 16);

  for (attempt = 0; attempt < 3; attempt++) {
    int replied = 0;
    int send_tries;
    int spin;

    for (send_tries = 0; send_tries < 3; send_tries++) {
      if (sendto(fd, payload, strlen(payload), 0, &destination,
                 sizeof(destination)) >= 0)
        break;

      for (spin = 0; spin < 100000; spin++) {
        struct sockaddr_in6 source;
        unsigned int source_length = sizeof(source);
        char buffer[64];

        (void)recvfrom(fd, buffer, sizeof(buffer), MSG_DONTWAIT, &source,
                       &source_length);
      }
    }

    if (send_tries >= 3) {
      write(1, "ping6: send failed\n", 19);
      continue;
    }

    for (spin = 0; spin < 200000 && !replied; spin++) {
      struct sockaddr_in6 source;
      unsigned int source_length = sizeof(source);
      char buffer[64];
      long count = recvfrom(fd, buffer, sizeof(buffer), MSG_DONTWAIT, &source,
                            &source_length);

      if (count >= 0) {
        write(1, "ping6 reply from ", 17);
        print_ipv6(source.sin6_addr);
        write(1, "\n", 1);
        replied = 1;
        replies++;
      }
    }

    if (!replied)
      write(1, "ping6 timeout\n", 14);
  }

  close(fd);

  if (replies == 0) {
    write(1, "ping6 failed\n", 13);
    return 1;
  }

  write(1, "ping6 ok\n", 9);
  return 0;
}
