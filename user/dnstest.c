/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/atto.h"

static void write_u16_be(uint8_t *buf, uint16_t value) {
  buf[0] = (uint8_t)(value >> 8);
  buf[1] = (uint8_t)value;
}

static uint16_t read_u16_be(const uint8_t *buf) {
  return (uint16_t)(((uint16_t)buf[0] << 8) | buf[1]);
}

static size_t skip_name(const uint8_t *packet, size_t length, size_t offset) {
  while (offset < length) {
    uint8_t value = packet[offset];

    if ((value & 0xc0U) == 0xc0U) {
      if (offset + 1 >= length)
        return 0;
      return offset + 2;
    }
    if (value == 0)
      return offset + 1;
    if ((value & 0xc0U) != 0)
      return 0;
    offset += 1U + value;
  }
  return 0;
}

static int run_server(void) {
  struct sockaddr_in address;
  struct sockaddr_in source;
  unsigned int source_length = sizeof(source);
  uint8_t request[512];
  uint8_t response[512];
  int fd;
  long count;
  size_t question_end;
  size_t response_length;
  uint16_t id;

  fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (fd < 0)
    return 1;

  memset(&address, 0, sizeof(address));
  address.sin_family = AF_INET;
  address.sin_port = htons(53);
  address.sin_addr = IPV4(127, 0, 0, 1);
  if (bind(fd, &address, sizeof(address)) < 0) {
    close(fd);
    return 1;
  }

  count = recvfrom(fd, request, sizeof(request), 0, &source, &source_length);
  if (count < 12) {
    close(fd);
    return 1;
  }

  id = read_u16_be(request);
  question_end = skip_name(request, (size_t)count, 12);
  if (question_end == 0 || question_end + 4 > (size_t)count) {
    close(fd);
    return 1;
  }
  question_end += 4;

  memset(response, 0, sizeof(response));
  write_u16_be(response + 0, id);
  write_u16_be(response + 2, 0x8180);
  write_u16_be(response + 4, 1);
  write_u16_be(response + 6, 1);
  write_u16_be(response + 8, 0);
  write_u16_be(response + 10, 0);
  memcpy(response + 12, request + 12, question_end - 12);
  response_length = question_end;

  /* Answer name is a compression pointer to the question name. */
  response[response_length++] = 0xc0;
  response[response_length++] = 0x0c;
  write_u16_be(response + response_length, 1);
  response_length += 2;
  write_u16_be(response + response_length, 1);
  response_length += 2;
  write_u16_be(response + response_length, 0);
  write_u16_be(response + response_length + 2, 60);
  response_length += 4;
  write_u16_be(response + response_length, 4);
  response_length += 2;
  response[response_length++] = 10;
  response[response_length++] = 0;
  response[response_length++] = 2;
  response[response_length++] = 15;

  (void)sendto(fd, response, response_length, 0, &source, source_length);
  close(fd);
  return 0;
}

int main(int argc, char **argv, char **envp) {
  uint32_t address = 0;
  int pid;
  int status = 0;

  (void)argc;
  (void)argv;
  (void)envp;

  pid = fork();
  if (pid < 0) {
    write(1, "dnstest: fork failed\n", 21);
    return 1;
  }

  if (pid == 0)
    exit(run_server());

  if (dns_query("atto.test", IPV4(127, 0, 0, 1), &address) < 0 ||
      address != IPV4(10, 0, 2, 15)) {
    (void)wait(&status);
    write(1, "dnstest: failed\n", 16);
    return 1;
  }

  (void)wait(&status);
  write(1, "dns ok\n", 7);
  return 0;
}
