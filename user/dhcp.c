/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/atto.h"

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
  uint32_t ip = 0;
  uint32_t netmask = 0;
  uint32_t gateway = 0;
  uint32_t dns_server = 0;
  const char *device = NULL;
  int result;

  (void)envp;

  if (argc > 1 && argv != NULL && argv[1] != NULL)
    device = argv[1];

  if (device != NULL)
    result = dhcp_on(device, &ip, &netmask, &gateway, &dns_server);
  else
    result = dhcp(&ip, &netmask, &gateway, &dns_server);

  if (result < 0) {
    char buf[16];
    size_t i = sizeof(buf);
    unsigned int v = (unsigned int)(-result);

    write(1, "dhcp: failed rc=-", 17);
    if (v == 0) {
      buf[--i] = '0';
    } else {
      while (v > 0 && i > 0) {
        buf[--i] = (char)('0' + (v % 10U));
        v /= 10U;
      }
    }
    write(1, buf + i, sizeof(buf) - i);
    write(1, "\n", 1);
    return 1;
  }

  (void)netmask;
  write(1, "dhcp: ip=", 9);
  write_ip(ip);
  write(1, " gw=", 4);
  write_ip(gateway);
  write(1, " dns=", 5);
  write_ip(dns_server);
  write(1, "\n", 1);
  return 0;
}
