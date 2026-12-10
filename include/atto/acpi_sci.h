/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stdint.h>

static inline uint16_t acpi_gpe_reg_index(uint8_t gpe) {
  return (uint16_t)(gpe / 8U);
}

static inline uint8_t acpi_gpe_bit_mask(uint8_t gpe) {
  return (uint8_t)(1U << (gpe % 8U));
}

struct acpi_sci_info {
  bool enabled;
  bool acpi_mode;
  bool sci_installed;
  int sci_vector;
  uint32_t sci_gsi;
  uint32_t pm1a_evt_port;
  uint32_t pm1a_cnt_port;
  uint32_t gpe0_blk;
  uint8_t gpe0_blk_len;
  uint32_t sci_count;
  uint32_t gpe_count;
  uint32_t spurious_count;
  uint32_t storm_count;
  uint32_t last_gpe_status0;
};

bool acpi_sci_init(void);
const struct acpi_sci_info *acpi_sci_get(void);
void acpi_sci_mask_gpe(uint8_t gpe, bool masked);
