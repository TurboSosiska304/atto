/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <atto/boot.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ACPI_MAX_CPUS 16
#define ACPI_MAX_IOAPICS 4
#define ACPI_MAX_ISO 16

struct acpi_cpu_info {
  uint32_t apic_id;
  uint32_t processor_id;
  bool enabled;
  bool bsp;
};

struct acpi_ioapic_info {
  uint32_t id;
  uint32_t address;
  uint32_t gsi_base;
};

struct acpi_iso_info {
  uint8_t bus;
  uint8_t source;
  uint32_t gsi;
  uint16_t flags;
};

struct acpi_info {
  bool valid;
  uint32_t lapic_address;
  uint32_t cpu_count;
  uint32_t ioapic_count;
  uint32_t iso_count;
  struct acpi_cpu_info cpus[ACPI_MAX_CPUS];
  struct acpi_ioapic_info ioapics[ACPI_MAX_IOAPICS];
  struct acpi_iso_info isos[ACPI_MAX_ISO];
};

#define ACPI_POWER_MAX_DEVICES 24

struct acpi_gas {
  uint8_t address_space_id;
  uint8_t bit_width;
  uint8_t bit_offset;
  uint8_t access_size;
  uint64_t address;
};

struct acpi_fadt_info {
  bool valid;
  uint32_t sci_int;
  uint32_t smi_cmd_port;
  uint8_t acpi_enable;
  uint8_t acpi_disable;
  uint32_t pm1a_evt_blk;
  uint32_t pm1b_evt_blk;
  uint32_t pm1a_cnt_blk;
  uint32_t pm1b_cnt_blk;
  uint32_t pm2_cnt_blk;
  uint32_t pm_tmr_blk;
  uint32_t gpe0_blk;
  uint32_t gpe1_blk;
  uint8_t pm1_evt_len;
  uint8_t pm1_cnt_len;
  uint8_t pm2_cnt_len;
  uint8_t pm_tmr_len;
  uint8_t gpe0_blk_len;
  uint8_t gpe1_blk_len;
  uint8_t gpe1_base;
  uint16_t cst_cnt;
  uint16_t iapc_boot_arch;
  uint32_t flags;
  struct acpi_gas reset_reg;
  uint8_t reset_value;
  uint64_t x_pm1a_evt_blk;
  uint64_t x_pm1b_evt_blk;
  uint64_t x_pm1a_cnt_blk;
  uint64_t x_pm1b_cnt_blk;
  uint64_t x_pm2_cnt_blk;
  uint64_t x_pm_tmr_blk;
  uint64_t x_gpe0_blk;
  uint64_t x_gpe1_blk;
  bool has_x_pm1a_evt;
  bool has_x_pm1b_evt;
  bool has_x_pm1a_cnt;
  bool has_x_pm1b_cnt;
  bool has_x_pm2_cnt;
  bool has_x_pm_tmr;
  bool has_x_gpe0;
  bool has_x_gpe1;
  bool has_reset_reg;
  uint8_t s4bios_req;
  uint8_t pstate_cnt;
};

struct acpi_power_device {
  char path[96];
  char hid[16];
  char cid[16];
  char uid[16];
  uint64_t adr;
  uint64_t sta;
  bool has_adr;
  bool has_sta;
  bool hid_method;
  bool cid_method;
  bool uid_method;
  bool adr_method;
  bool sta_method;
  bool crs_method;
  bool crs_static;
  uint8_t crs_data[32];
  uint8_t crs_len;
  const char *crs;
  const char *kind;
};

struct acpi_power_info {
  bool valid;
  struct acpi_fadt_info fadt;
  struct acpi_power_device devices[ACPI_POWER_MAX_DEVICES];
  size_t device_count;
  size_t ec_count;
  size_t battery_count;
  size_t ac_adapter_count;
  size_t lid_count;
  size_t thermal_count;
  size_t power_button_count;
  size_t sleep_button_count;
  bool s3_hint;
};

bool acpi_parse(const struct boot_info *boot, struct acpi_info *out);
const struct acpi_power_info *acpi_power_get(void);
void acpi_power_diag(void);

struct acpi_i2c_hid_info {
  bool found;
  bool method_backed;
  char acpi_path[96];
  char controller_path[96];
  char hid[16];
  uint16_t i2c_address;
  uint32_t i2c_speed;
  uint16_t hid_desc_reg;
  uint64_t controller_mmio;
  uint32_t controller_mmio_len;
  uint32_t controller_irq;
  bool controller_has_irq;
};

/*
 * Return the resolved I2C HID touchpad discovered during ACPI AML walk.
 * Returns true when a PNP0C50 device with a usable static _CRS and a
 * controller with static MMIO _CRS was found.  If a candidate was found
 * but its _CRS is method-backed, returns false and sets method_backed.
 */
bool acpi_get_i2c_hid_touchpad(struct acpi_i2c_hid_info *out);
