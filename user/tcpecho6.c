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

static void print_err(const char *msg) {
  write(1, msg, strlen(msg));
}

static int send_all(int fd, const char *buf, size_t len) {
  size_t sent = 0;

  while (sent < len) {
    long result = send(fd, buf + sent, len - sent, 0);

    if (result < 0)
      return -1;
    if (result == 0)
      return -1;
    sent += (size_t)result;
  }

  return 0;
}

static int recv_all(int fd, char *buf, size_t len) {
  size_t got = 0;

  while (got < len) {
    long result = recv(fd, buf + got, len - got, 0);

    if (result < 0)
      return -1;
    if (result == 0)
      break;
    got += (size_t)result;
  }

  return (int)got;
}

static void fill_addr(struct sockaddr_in6 *addr, const uint8_t ip[16],
                      uint16_t port) {
  memset(addr, 0, sizeof(*addr));
  addr->sin6_family = AF_INET6;
  addr->sin6_port = htons(port);
  memcpy(addr->sin6_addr, ip, 16);
}

static int run_loopback(void) {
  const char *message = "hello over tcp6";
  struct sockaddr_in6 server_address;
  struct sockaddr_in6 client_address;
  struct sockaddr_in6 peer;
  unsigned int peer_len = sizeof(peer);
  uint8_t loopback[16];
  char buffer[64];
  int server;
  int client;
  int conn;
  int count;

  memset(loopback, 0, sizeof(loopback));
  loopback[15] = 1;

  server = socket(AF_INET6, SOCK_STREAM, 0);
  client = socket(AF_INET6, SOCK_STREAM, 0);
  if (server < 0 || client < 0) {
    print_err("tcpecho6: socket failed\n");
    return 1;
  }

  fill_addr(&server_address, loopback, 12346);
  if (bind(server, &server_address, sizeof(server_address)) < 0) {
    print_err("tcpecho6: bind failed\n");
    close(client);
    close(server);
    return 1;
  }
  if (listen(server, 4) < 0) {
    print_err("tcpecho6: listen failed\n");
    close(client);
    close(server);
    return 1;
  }

  fill_addr(&client_address, loopback, 12346);
  if (connect(client, &client_address, sizeof(client_address)) < 0) {
    print_err("tcpecho6: connect failed\n");
    close(client);
    close(server);
    return 1;
  }

  conn = accept(server, &peer, &peer_len);
  if (conn < 0) {
    print_err("tcpecho6: accept failed\n");
    close(client);
    close(server);
    return 1;
  }

  if (send_all(client, message, strlen(message)) < 0) {
    print_err("tcpecho6: send failed\n");
    close(conn);
    close(client);
    close(server);
    return 1;
  }

  count = (int)recv(conn, buffer, sizeof(buffer), 0);
  if (count <= 0) {
    print_err("tcpecho6: server recv failed\n");
    close(conn);
    close(client);
    close(server);
    return 1;
  }

  if (send_all(conn, buffer, (size_t)count) < 0) {
    print_err("tcpecho6: echo failed\n");
    close(conn);
    close(client);
    close(server);
    return 1;
  }

  count = recv_all(client, buffer, strlen(message));
  if (count != (int)strlen(message) ||
      memcmp(buffer, message, (size_t)count) != 0) {
    print_err("tcpecho6: verify failed\n");
    close(conn);
    close(client);
    close(server);
    return 1;
  }

  close(conn);
  close(client);
  close(server);
  print_err("tcp6 echo ok\n");
  return 0;
}

static int run_remote(const char *address_text) {
  const char *message = "hello over tcp6";
  struct sockaddr_in6 destination;
  char buffer[64];
  uint8_t address[16];
  int fd;
  int count;

  if (!parse_ipv6(address_text, address)) {
    print_err("tcpecho6: bad address\n");
    return 1;
  }

  fd = socket(AF_INET6, SOCK_STREAM, 0);
  if (fd < 0) {
    print_err("tcpecho6: socket failed\n");
    return 1;
  }

  fill_addr(&destination, address, 12345);
  if (connect(fd, &destination, sizeof(destination)) < 0) {
    print_err("tcpecho6: connect failed\n");
    close(fd);
    return 1;
  }

  if (send_all(fd, message, strlen(message)) < 0) {
    print_err("tcpecho6: send failed\n");
    close(fd);
    return 1;
  }

  count = recv_all(fd, buffer, strlen(message));
  if (count != (int)strlen(message) ||
      memcmp(buffer, message, (size_t)count) != 0) {
    print_err("tcpecho6: verify failed\n");
    close(fd);
    return 1;
  }

  close(fd);
  print_err("tcp6 echo ok\n");
  return 0;
}

int main(int argc, char **argv, char **envp) {
  (void)envp;

  if (argc <= 1)
    return run_loopback();
  return run_remote(argv[1]);
}
