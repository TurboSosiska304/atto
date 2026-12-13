/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/atto.h"

static void write_u16(uint8_t *p, uint16_t v) {
  p[0] = (uint8_t)(v >> 8);
  p[1] = (uint8_t)v;
}

static void write_u32(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)(v >> 24);
  p[1] = (uint8_t)(v >> 16);
  p[2] = (uint8_t)(v >> 8);
  p[3] = (uint8_t)v;
}

int main(int argc, char **argv, char **envp) {
  uint8_t pkt[64];
  uint8_t prefix[16] = {0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0,
                        0,    0,    0,    0,    0, 0, 0, 0};

  (void)argc;
  (void)argv;
  (void)envp;

  memset(pkt, 0, sizeof(pkt));
  pkt[0] = 134;            /* RA */
  pkt[4] = 64;             /* cur hop limit */
  write_u16(pkt + 6, 900); /* router lifetime */
  /* Prefix Information option */
  pkt[16] = 3;
  pkt[17] = 4;
  pkt[18] = 64;   /* prefix len */
  pkt[19] = 0xc0; /* L + A */
  write_u32(pkt + 20, 3600);
  write_u32(pkt + 24, 1800);
  memcpy(pkt + 32, prefix, 16);

  if (net_inject_ra(pkt, 48) < 0) {
    write(1, "ra6test: inject failed\n", 23);
    return 1;
  }

  write(1, "ra6 slaac ok\n", 13);
  return 0;
}
