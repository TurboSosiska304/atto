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

static int run_server(uint16_t qtype, const uint8_t *rdata, uint16_t rdlength) {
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
  uint16_t got_type;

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
  got_type = read_u16_be(request + question_end);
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

  response[response_length++] = 0xc0;
  response[response_length++] = 0x0c;
  write_u16_be(response + response_length, got_type);
  response_length += 2;
  write_u16_be(response + response_length, 1);
  response_length += 2;
  write_u16_be(response + response_length, 0);
  write_u16_be(response + response_length + 2, 60);
  response_length += 4;
  write_u16_be(response + response_length, rdlength);
  response_length += 2;
  memcpy(response + response_length, rdata, rdlength);
  response_length += rdlength;

  (void)sendto(fd, response, response_length, 0, &source, source_length);
  close(fd);
  return got_type == qtype ? 0 : 1;
}

static void sleep_100ms(void) {
  struct timespec req;

  req.tv_sec = 0;
  req.tv_nsec = 100000000;
  nanosleep(&req, NULL);
}

static int run_a_test(void) {
  uint32_t address = 0;
  int pid;
  int status = 0;
  static const uint8_t rdata[] = {10, 0, 2, 15};

  pid = fork();
  if (pid < 0)
    return 1;
  if (pid == 0)
    exit(run_server(1, rdata, 4));

  sleep_100ms();
  if (dns_query("loopback.atto", IPV4(127, 0, 0, 1), &address) < 0 ||
      address != IPV4(10, 0, 2, 15)) {
    (void)waitpid(pid, &status, 0);
    return 1;
  }
  (void)waitpid(pid, &status, 0);
  if ((status & 0x7f) != 0 || ((status >> 8) & 0xff) != 0)
    return 1;
  return 0;
}

static int run_aaaa_test(void) {
  uint8_t address[16];
  int pid;
  int status = 0;
  static const uint8_t rdata[16] = {0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0,
                                    0,    0,    0,    0,    0, 0, 0, 1};

  memset(address, 0, sizeof(address));
  pid = fork();
  if (pid < 0)
    return 1;
  if (pid == 0)
    exit(run_server(28, rdata, 16));

  sleep_100ms();
  if (dns_query6("loopback6.atto", IPV4(127, 0, 0, 1), address) < 0) {
    (void)waitpid(pid, &status, 0);
    return 1;
  }
  if (memcmp(address, rdata, 16) != 0) {
    (void)waitpid(pid, &status, 0);
    return 1;
  }
  (void)waitpid(pid, &status, 0);
  if ((status & 0x7f) != 0 || ((status >> 8) & 0xff) != 0)
    return 1;
  return 0;
}

int main(int argc, char **argv, char **envp) {
  (void)argc;
  (void)argv;
  (void)envp;

  if (run_a_test() != 0) {
    write(1, "dnstest: A failed\n", 18);
    return 1;
  }
  if (run_aaaa_test() != 0) {
    write(1, "dnstest: AAAA failed\n", 21);
    return 1;
  }

  write(1, "dns ok\n", 7);
  return 0;
}
