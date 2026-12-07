/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/atto.h"

int main(int argc, char **argv, char **envp) {
  const char *message = "hello over udp";
  struct sockaddr_in server_address;
  struct sockaddr_in client_address;
  struct sockaddr_in source;
  unsigned int source_length;
  char buffer[64];
  int server;
  int client;
  long count;

  (void)argc;
  (void)argv;
  (void)envp;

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
  client_address.sin_port = 0;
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
