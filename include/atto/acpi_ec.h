/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct acpi_ec_info {
  bool present;
  bool ready;
  uint16_t data_port;
  uint16_t cmd_port;
  uint8_t gpe;
  bool gpe_valid;
  uint32_t tx_count;
  uint32_t err_count;
  uint32_t timeout_count;
};

static inline size_t acpi_ec_decode_crs_io_ports(const uint8_t *crs, size_t len,
                                                 uint16_t ports[2],
                                                 size_t *count) {
  size_t i = 0;

  if (count != NULL)
    *count = 0;
  if (crs == NULL || len == 0 || ports == NULL)
    return 0;

  while (i < len) {
    uint8_t tag = crs[i];

    if (tag == 0x79U)
      break;
    if ((tag & 0x80U) == 0) {
      uint8_t type = (uint8_t)((tag >> 3) & 0x0fU);
      uint8_t dlen = (uint8_t)(tag & 0x07U);

      if (i + 1U + (size_t)dlen > len)
        break;
      if (type == 0x08U && dlen >= 7U) {
        uint16_t min_port =
            (uint16_t)((uint16_t)crs[i + 2] | ((uint16_t)crs[i + 3] << 8));

        if (count != NULL && *count < 2) {
          ports[*count] = min_port;
          (*count)++;
        }
      }
      i += (size_t)1U + (size_t)dlen;
      continue;
    }

    {
      uint16_t dlen;

      if (i + 3 > len)
        break;
      dlen = (uint16_t)crs[i + 1] | ((uint16_t)crs[i + 2] << 8);
      if (i + 3U + (size_t)dlen > len)
        break;
      i += (size_t)3U + (size_t)dlen;
    }
  }

  return (count != NULL) ? *count : 0;
}

bool acpi_ec_init(void);
bool acpi_ec_ready(void);
const struct acpi_ec_info *acpi_ec_get(void);
bool acpi_ec_read(uint8_t offset, uint8_t *value);
bool acpi_ec_write(uint8_t offset, uint8_t value);
void acpi_ec_gpe_handler(void);
