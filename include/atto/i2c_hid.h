/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct i2c_dw_controller {
  const char *name;
  volatile uint8_t *base;
  uintptr_t mmio_phys;
  size_t mmio_size;
  uint16_t target_addr;
  bool target_set;
  bool ready;
  bool has_lpss_priv;
};

bool i2c_dw_init(struct i2c_dw_controller *ctl, uintptr_t mmio_base,
                 size_t mmio_size, const char *name, bool has_lpss_priv);
bool i2c_dw_write_read(struct i2c_dw_controller *ctl, uint16_t addr,
                       const uint8_t *tx, size_t tx_len, uint8_t *rx,
                       size_t rx_len);
void i2c_dw_dump_regs(const struct i2c_dw_controller *ctl);

struct hid2c_desc {
  uint16_t w_hid_desc_length;
  uint16_t bcd_version;
  uint16_t w_report_desc_length;
  uint16_t w_report_desc_register;
  uint16_t w_input_register;
  uint16_t w_max_input_length;
  uint16_t w_output_register;
  uint16_t w_max_output_length;
  uint16_t w_command_register;
  uint16_t w_data_register;
  uint16_t w_vendor_id;
  uint16_t w_product_id;
  uint16_t w_version_id;
  uint32_t reserved;
};

struct hid2c_field {
  uint16_t usage_page;
  uint16_t usage;
  uint16_t report_id;
  uint16_t bit_offset;
  uint16_t bit_size;
  uint16_t report_count;
  int32_t logical_min;
  int32_t logical_max;
  bool is_signed;
};

struct hid2c_touchpad_report {
  bool found;
  uint16_t report_id;
  struct hid2c_field tip;
  struct hid2c_field contact_id;
  struct hid2c_field contact_count;
  struct hid2c_field x;
  struct hid2c_field y;
  uint16_t report_bits;
};

bool hid2c_read_descriptor(struct i2c_dw_controller *ctl, uint16_t addr,
                           uint16_t hid_desc_reg, struct hid2c_desc *out);
bool hid2c_parse_report_descriptor(const uint8_t *desc, size_t len,
                                   struct hid2c_touchpad_report *out);
void hid2c_print_touchpad_report(const struct hid2c_touchpad_report *report);
int i2c_hid_touchpad_init(void);
void i2c_hid_touchpad_diag(void);
