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
  }

  for (index = 0; index < 8; index++) {
    out[index * 2] = (uint8_t)(parts[index] >> 8);
    out[index * 2 + 1] = (uint8_t)(parts[index] & 0xffU);
  }
  return 1;
}

static void set_loopback(uint8_t address[16]) {
  memset(address, 0, 16);
  address[15] = 1;
}

static int run_loopback(void) {
  const char *message = "hello over udp6";
  struct sockaddr_in6 server_address;
  struct sockaddr_in6 client_address;
  struct sockaddr_in6 source;
  unsigned int source_length;
  char buffer[64];
  int server;
  int client;
  long count;
  uint8_t loopback[16];

  set_loopback(loopback);

  server = socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);
  client = socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);
  if (server < 0 || client < 0) {
    write(1, "udpecho6: socket failed\n", 24);
    return 1;
  }

  memset(&server_address, 0, sizeof(server_address));
  server_address.sin6_family = AF_INET6;
  server_address.sin6_port = htons(12345);
  memcpy(server_address.sin6_addr, loopback, 16);
  if (bind(server, &server_address, sizeof(server_address)) < 0) {
    write(1, "udpecho6: bind failed\n", 22);
    return 1;
  }

  memset(&client_address, 0, sizeof(client_address));
  client_address.sin6_family = AF_INET6;
  memcpy(client_address.sin6_addr, loopback, 16);
  if (bind(client, &client_address, sizeof(client_address)) < 0) {
    write(1, "udpecho6: client bind failed\n", 29);
    return 1;
  }

  if (sendto(client, message, strlen(message), 0, &server_address,
             sizeof(server_address)) < 0) {
    write(1, "udpecho6: send failed\n", 22);
    return 1;
  }

  source_length = sizeof(source);
  count = recvfrom(server, buffer, sizeof(buffer), 0, &source, &source_length);
  if (count < 0) {
    write(1, "udpecho6: recv failed\n", 22);
    return 1;
  }

  if (sendto(server, buffer, (size_t)count, 0, &source, sizeof(source)) < 0) {
    write(1, "udpecho6: echo failed\n", 22);
    return 1;
  }

  count = recvfrom(client, buffer, sizeof(buffer), 0, NULL, NULL);
  if (count != (long)strlen(message) ||
      memcmp(buffer, message, (size_t)count) != 0) {
    write(1, "udpecho6: verify failed\n", 24);
    return 1;
  }

  if (close(client) < 0 || close(server) < 0) {
    write(1, "udpecho6: close failed\n", 23);
    return 1;
  }

  write(1, "udp6 echo ok\n", 13);
  return 0;
}

static int run_remote(const char *address_text) {
  const char *message = "hello over udp6";
  struct sockaddr_in6 destination;
  struct sockaddr_in6 source;
  unsigned int source_length;
  char buffer[64];
  uint8_t address[16];
  int fd;
  int attempt;
  long count;
  int sent = 0;

  if (!parse_ipv6(address_text, address)) {
    write(1, "udpecho6: bad address\n", 22);
    return 1;
  }

  fd = socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);
  if (fd < 0) {
    write(1, "udpecho6: socket failed\n", 24);
    return 1;
  }

  memset(&destination, 0, sizeof(destination));
  destination.sin6_family = AF_INET6;
  destination.sin6_port = htons(12345);
  memcpy(destination.sin6_addr, address, 16);

  for (attempt = 0; attempt < 3 && !sent; attempt++) {
    if (sendto(fd, message, strlen(message), 0, &destination,
               sizeof(destination)) >= 0) {
      sent = 1;
      break;
    }

    for (count = 0; count < 200000; count++) {
      if (recvfrom(fd, buffer, sizeof(buffer), MSG_DONTWAIT, NULL, NULL) >= 0)
        break;
    }
  }

  if (!sent) {
    write(1, "udpecho6: send failed\n", 22);
    close(fd);
    return 1;
  }

  source_length = sizeof(source);
  count = recvfrom(fd, buffer, sizeof(buffer), 0, &source, &source_length);
  if (count < 0) {
    write(1, "udpecho6: recv failed\n", 22);
    close(fd);
    return 1;
  }

  if (count != (long)strlen(message) ||
      memcmp(buffer, message, (size_t)count) != 0) {
    write(1, "udpecho6: verify failed\n", 24);
    close(fd);
    return 1;
  }

  close(fd);
  write(1, "udp6 echo ok\n", 13);
  return 0;
}

int main(int argc, char **argv, char **envp) {
  (void)envp;

  if (argc > 1 && argv[1] != NULL && argv[1][0] != '\0')
    return run_remote(argv[1]);
  return run_loopback();
}
