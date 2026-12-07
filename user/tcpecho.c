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

static int run_loopback(void) {
  const char *message = "hello over tcp";
  struct sockaddr_in server_address;
  struct sockaddr_in client_address;
  char buffer[64];
  int server;
  int client;
  int pid;

  server = socket(AF_INET, SOCK_STREAM, 0);
  if (server < 0) {
    print_err("tcpecho: socket failed\n");
    return 1;
  }

  memset(&server_address, 0, sizeof(server_address));
  server_address.sin_family = AF_INET;
  server_address.sin_port = htons(12345);
  server_address.sin_addr = IPV4(127, 0, 0, 1);
  if (bind(server, &server_address, sizeof(server_address)) < 0) {
    print_err("tcpecho: bind failed\n");
    close(server);
    return 1;
  }
  if (listen(server, 4) < 0) {
    print_err("tcpecho: listen failed\n");
    close(server);
    return 1;
  }

  pid = fork();
  if (pid < 0) {
    print_err("tcpecho: fork failed\n");
    close(server);
    return 1;
  }

  if (pid == 0) {
    struct sockaddr_in peer;
    unsigned int peer_len = sizeof(peer);
    int conn;
    int count;

    conn = accept(server, &peer, &peer_len);
    if (conn < 0) {
      print_err("tcpecho: accept failed\n");
      close(server);
      exit(1);
    }

    count = (int)recv(conn, buffer, sizeof(buffer), 0);
    if (count <= 0) {
      print_err("tcpecho: child recv failed\n");
      close(conn);
      close(server);
      exit(1);
    }

    if (send_all(conn, buffer, (size_t)count) < 0) {
      print_err("tcpecho: child send failed\n");
      close(conn);
      close(server);
      exit(1);
    }

    close(conn);
    close(server);
    exit(0);
  }

  client = socket(AF_INET, SOCK_STREAM, 0);
  if (client < 0) {
    print_err("tcpecho: client socket failed\n");
    close(server);
    return 1;
  }

  memset(&client_address, 0, sizeof(client_address));
  client_address.sin_family = AF_INET;
  client_address.sin_port = htons(12345);
  client_address.sin_addr = IPV4(127, 0, 0, 1);
  if (connect(client, &client_address, sizeof(client_address)) < 0) {
    print_err("tcpecho: connect failed\n");
    close(client);
    close(server);
    return 1;
  }

  if (send_all(client, message, strlen(message)) < 0) {
    print_err("tcpecho: send failed\n");
    close(client);
    close(server);
    return 1;
  }

  {
    int count = recv_all(client, buffer, strlen(message));

    if (count != (int)strlen(message) ||
        memcmp(buffer, message, (size_t)count) != 0) {
      print_err("tcpecho: verify failed\n");
      close(client);
      close(server);
      return 1;
    }
  }

  close(client);
  close(server);
  wait(NULL);
  print_err("tcp echo ok\n");
  return 0;
}

static int run_remote(const char *address_text) {
  const char *message = "hello over tcp";
  struct sockaddr_in destination;
  char buffer[64];
  uint32_t address;
  int fd;
  int count;

  if (!parse_ip(address_text, &address)) {
    print_err("tcpecho: bad address\n");
    return 1;
  }

  fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) {
    print_err("tcpecho: socket failed\n");
    return 1;
  }

  memset(&destination, 0, sizeof(destination));
  destination.sin_family = AF_INET;
  destination.sin_port = htons(12345);
  destination.sin_addr = address;

  if (connect(fd, &destination, sizeof(destination)) < 0) {
    print_err("tcpecho: connect failed\n");
    close(fd);
    return 1;
  }

  if (send_all(fd, message, strlen(message)) < 0) {
    print_err("tcpecho: send failed\n");
    close(fd);
    return 1;
  }

  count = recv_all(fd, buffer, strlen(message));
  if (count != (int)strlen(message) ||
      memcmp(buffer, message, (size_t)count) != 0) {
    print_err("tcpecho: verify failed\n");
    close(fd);
    return 1;
  }

  close(fd);
  print_err("tcp echo ok\n");
  return 0;
}

int main(int argc, char **argv, char **envp) {
  (void)envp;

  if (argc > 1 && argv[1] != NULL && argv[1][0] != '\0')
    return run_remote(argv[1]);
  return run_loopback();
}
