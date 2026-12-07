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

static int run_loopback(void) {
  const char *message = "hello over udp";
  struct sockaddr_in server_address;
  struct sockaddr_in client_address;
  struct sockaddr_in source;
  unsigned int source_length;
  char buffer[64];
  int server;
  int client;
  long count;

  server = socket(AF_INET, SOCK_DGRAM, 0);
  client = socket(AF_INET, SOCK_DGRAM, 0);
  if (server < 0 || client < 0) {
    write(1, "udpecho: socket failed\n", 23);
    return 1;
  }

  memset(&server_address, 0, sizeof(server_address));
  server_address.sin_family = AF_INET;
  server_address.sin_port = htons(12345);
  server_address.sin_addr = IPV4(127, 0, 0, 1);
  if (bind(server, &server_address, sizeof(server_address)) < 0) {
    write(1, "udpecho: bind failed\n", 21);
    return 1;
  }

  memset(&client_address, 0, sizeof(client_address));
  client_address.sin_family = AF_INET;
  client_address.sin_addr = IPV4(127, 0, 0, 1);
  if (bind(client, &client_address, sizeof(client_address)) < 0) {
    write(1, "udpecho: client bind failed\n", 28);
    return 1;
  }

  if (sendto(client, message, strlen(message), 0, &server_address,
             sizeof(server_address)) < 0) {
    write(1, "udpecho: send failed\n", 21);
    return 1;
  }

  source_length = sizeof(source);
  count = recvfrom(server, buffer, sizeof(buffer), 0, &source, &source_length);
  if (count < 0) {
    write(1, "udpecho: recv failed\n", 21);
    return 1;
  }

  if (sendto(server, buffer, (size_t)count, 0, &source, sizeof(source)) < 0) {
    write(1, "udpecho: echo failed\n", 21);
    return 1;
  }

  count = recvfrom(client, buffer, sizeof(buffer), 0, NULL, NULL);
  if (count != (long)strlen(message) ||
      memcmp(buffer, message, (size_t)count) != 0) {
    write(1, "udpecho: verify failed\n", 23);
    return 1;
  }

  if (close(client) < 0 || close(server) < 0) {
    write(1, "udpecho: close failed\n", 22);
    return 1;
  }

  write(1, "udp echo ok\n", 12);
  return 0;
}

static int run_remote(const char *address_text) {
  const char *message = "hello over udp";
  struct sockaddr_in destination;
  struct sockaddr_in source;
  unsigned int source_length;
  char buffer[64];
  uint32_t address;
  int fd;
  int attempt;
  long count;
  int sent = 0;

  if (!parse_ip(address_text, &address)) {
    write(1, "udpecho: bad address\n", 21);
    return 1;
  }

  fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (fd < 0) {
    write(1, "udpecho: socket failed\n", 23);
    return 1;
  }

  memset(&destination, 0, sizeof(destination));
  destination.sin_family = AF_INET;
  destination.sin_port = htons(12345);
  destination.sin_addr = address;

  for (attempt = 0; attempt < 3 && !sent; attempt++) {
    if (sendto(fd, message, strlen(message), 0, &destination,
               sizeof(destination)) == 0) {
      sent = 1;
      break;
    }

    /* The first packet may only trigger ARP; poll it out and retry. */
    for (count = 0; count < 200000; count++) {
      if (recvfrom(fd, buffer, sizeof(buffer), MSG_DONTWAIT, NULL, NULL) >= 0)
        break;
    }
  }

  if (!sent) {
    write(1, "udpecho: send failed\n", 21);
    close(fd);
    return 1;
  }

  source_length = sizeof(source);
  count = recvfrom(fd, buffer, sizeof(buffer), 0, &source, &source_length);
  if (count < 0) {
    write(1, "udpecho: recv failed\n", 21);
    close(fd);
    return 1;
  }

  if (count != (long)strlen(message) ||
      memcmp(buffer, message, (size_t)count) != 0) {
    write(1, "udpecho: verify failed\n", 23);
    close(fd);
    return 1;
  }

  close(fd);
  write(1, "udp echo ok\n", 12);
  return 0;
}

int main(int argc, char **argv, char **envp) {
  (void)envp;

  if (argc > 1 && argv[1] != NULL && argv[1][0] != '\0')
    return run_remote(argv[1]);
  return run_loopback();
}
