/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/acpi.h>
#include <atto/acpi_aml.h>
#include <atto/i2c_hid.h>
#include <atto/pci.h>
#include <atto/printk.h>
#include <atto/string.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define HID2C_DESC_REG_DEFAULT 0x0001U
#define HID2C_RESET_CMD 0x0001U
#define HID2C_SET_POWER_CMD 0x0008U

static struct i2c_dw_controller g_i2c;
static struct hid2c_desc g_hid_desc;
static struct hid2c_touchpad_report g_touchpad;
static struct i2c_hid_touch_state g_touch_state;
static bool g_hid_desc_valid;
static uint16_t g_hid_addr;
static uint16_t g_hid_desc_reg = 0x0020U;
static bool g_present;
static bool g_touch_ready;
static uint32_t g_touch_poll_div;

static uint16_t le16(const uint8_t *p) {
  return (uint16_t)p[0] | (uint16_t)((uint16_t)p[1] << 8);
}

static uint32_t le32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

static void put_le16(uint8_t *p, uint16_t value) {
  p[0] = (uint8_t)(value & 0xffU);
  p[1] = (uint8_t)((value >> 8) & 0xffU);
}

static bool hid2c_read_reg(struct i2c_dw_controller *ctl, uint16_t addr,
                           uint16_t reg, uint8_t *out, size_t out_len) {
  uint8_t tx[2];

  put_le16(tx, reg);
  return i2c_dw_write_read(ctl, addr, tx, sizeof(tx), out, out_len);
}

static bool __attribute__((unused))
hid2c_write_cmd(struct i2c_dw_controller *ctl, uint16_t addr, uint16_t cmd_reg,
                uint8_t opcode) {
  uint8_t tx[4];
  uint16_t cmd = (uint16_t)((uint16_t)opcode & 0x000fU);

  /* HID-over-I2C command: 2-byte command register, 2-byte command (LE). */
  put_le16(tx, cmd_reg);
  put_le16(tx + 2, cmd);
  return i2c_dw_write_read(ctl, addr, tx, sizeof(tx), NULL, 0);
}

bool hid2c_read_descriptor(struct i2c_dw_controller *ctl, uint16_t addr,
                           uint16_t hid_desc_reg, struct hid2c_desc *out) {
  uint8_t buf[30];
  size_t len;

  if (ctl == NULL || out == NULL)
    return false;
  memset(buf, 0, sizeof(buf));
  if (!hid2c_read_reg(ctl, addr, hid_desc_reg, buf, sizeof(buf))) {
    printk("atto: hid2c read HID descriptor failed addr=0x%x reg=0x%x\n",
           (unsigned int)addr, (unsigned int)hid_desc_reg);
    return false;
  }

  out->w_hid_desc_length = le16(buf + 0);
  out->bcd_version = le16(buf + 2);
  out->w_report_desc_length = le16(buf + 4);
  out->w_report_desc_register = le16(buf + 6);
  out->w_input_register = le16(buf + 8);
  out->w_max_input_length = le16(buf + 10);
  out->w_output_register = le16(buf + 12);
  out->w_max_output_length = le16(buf + 14);
  out->w_command_register = le16(buf + 16);
  out->w_data_register = le16(buf + 18);
  out->w_vendor_id = le16(buf + 20);
  out->w_product_id = le16(buf + 22);
  out->w_version_id = le16(buf + 24);
  out->reserved = le32(buf + 26);

  len = out->w_hid_desc_length;
  if (len < 30U) {
    printk("atto: hid2c bad HID desc length=%u\n", (unsigned int)len);
    return false;
  }

  printk("atto: hid2c desc len=%u ver=0x%x report=0x%x/%u input=0x%x/%u\n",
         (unsigned int)out->w_hid_desc_length, (unsigned int)out->bcd_version,
         (unsigned int)out->w_report_desc_register,
         (unsigned int)out->w_report_desc_length,
         (unsigned int)out->w_input_register,
         (unsigned int)out->w_max_input_length);
  printk("atto: hid2c cmd=0x%x data=0x%x vid=0x%x pid=0x%x ver=0x%x\n",
         (unsigned int)out->w_command_register,
         (unsigned int)out->w_data_register, (unsigned int)out->w_vendor_id,
         (unsigned int)out->w_product_id, (unsigned int)out->w_version_id);
  return true;
}

void hid2c_print_touchpad_report(const struct hid2c_touchpad_report *report) {
  if (report == NULL)
    return;
  printk("atto: hid2c touchpad found=%u report_id=%u bits=%u\n",
         report->found ? 1U : 0U, (unsigned int)report->report_id,
         (unsigned int)report->report_bits);
  if (report->tip.report_count != 0U)
    printk("atto: hid2c field tip page=0x%x usage=0x%x bit=%u size=%u\n",
           (unsigned int)report->tip.usage_page,
           (unsigned int)report->tip.usage,
           (unsigned int)report->tip.bit_offset,
           (unsigned int)report->tip.bit_size);
  if (report->contact_id.report_count != 0U)
    printk("atto: hid2c field contact_id bit=%u size=%u\n",
           (unsigned int)report->contact_id.bit_offset,
           (unsigned int)report->contact_id.bit_size);
  if (report->contact_count.report_count != 0U)
    printk("atto: hid2c field contact_count bit=%u size=%u\n",
           (unsigned int)report->contact_count.bit_offset,
           (unsigned int)report->contact_count.bit_size);
  if (report->x.report_count != 0U)
    printk("atto: hid2c field x bit=%u size=%u min=%d max=%d\n",
           (unsigned int)report->x.bit_offset, (unsigned int)report->x.bit_size,
           (int)report->x.logical_min, (int)report->x.logical_max);
  if (report->y.report_count != 0U)
    printk("atto: hid2c field y bit=%u size=%u min=%d max=%d\n",
           (unsigned int)report->y.bit_offset, (unsigned int)report->y.bit_size,
           (int)report->y.logical_min, (int)report->y.logical_max);
}

static bool __attribute__((unused))
hid2c_fetch_report_descriptor(struct i2c_dw_controller *ctl, uint16_t addr,
                              const struct hid2c_desc *d, uint8_t *out,
                              size_t out_len) {
  size_t len = d->w_report_desc_length;

  if (out == NULL || out_len == 0)
    return false;
  if (len > out_len)
    len = out_len;
  if (!hid2c_read_reg(ctl, addr, d->w_report_desc_register, out, len)) {
    printk("atto: hid2c report descriptor read failed reg=0x%x len=%u\n",
           (unsigned int)d->w_report_desc_register, (unsigned int)len);
    return false;
  }
  printk("atto: hid2c report descriptor read len=%u\n", (unsigned int)len);
  return true;
}

static void __attribute__((unused))
hid2c_power_on(struct i2c_dw_controller *ctl, uint16_t addr, uint16_t cmd_reg) {
  /* Best-effort: HID-over-I2C power command. Failure is logged but not fatal
   * for discovery diagnostics. */
  if (!hid2c_write_cmd(ctl, addr, cmd_reg, HID2C_SET_POWER_CMD))
    printk("atto: hid2c power-on command failed (continuing)\n");
  else
    printk("atto: hid2c power-on command sent\n");
}

static void __attribute__((unused))
hid2c_reset(struct i2c_dw_controller *ctl, uint16_t addr, uint16_t cmd_reg) {
  if (!hid2c_write_cmd(ctl, addr, cmd_reg, HID2C_RESET_CMD))
    printk("atto: hid2c reset command failed (continuing)\n");
  else
    printk("atto: hid2c reset command sent\n");
}

static bool pci_is_lpss_i2c(const struct pci_device *dev) {
  /* Intel Sunrise Point-LP LPSS I2C controller IDs. */
  if (dev == NULL)
    return false;
  if (dev->vendor_id != 0x8086U)
    return false;
  return dev->device_id == 0x9d60U || dev->device_id == 0x9d61U ||
         dev->device_id == 0x9d62U || dev->device_id == 0x9d63U ||
         dev->device_id == 0x9d64U || dev->device_id == 0x9d65U;
}

static const struct pci_device *find_lpss_i2c(uint32_t *index_out) {
  uint32_t count = pci_device_count();
  uint32_t i;

  for (i = 0; i < count; i++) {
    const struct pci_device *dev = pci_get_device(i);

    if (pci_is_lpss_i2c(dev)) {
      if (index_out != NULL)
        *index_out = i;
      return dev;
    }
  }
  return NULL;
}

static void log_acpi_hint(void) {
  printk("atto: hid2c acpi namespace walk used for PNP0C50 resolution\n");
  printk("atto: hid2c fallback: scan PCI for Intel LPSS I2C 8086:9d60-65\n");
}

static bool hid2c_probe_device(struct i2c_dw_controller *ctl, uint16_t addr,
                               uint16_t hid_desc_reg) {
  uint8_t report_desc[256];

  if (ctl == NULL)
    return false;

  g_hid_addr = addr;
  g_hid_desc_reg = hid_desc_reg;
  g_hid_desc_valid = false;
  memset(&g_touchpad, 0, sizeof(g_touchpad));

  hid2c_reset(ctl, addr, HID2C_DESC_REG_DEFAULT);
  hid2c_power_on(ctl, addr, HID2C_DESC_REG_DEFAULT);

  if (!hid2c_read_descriptor(ctl, addr, hid_desc_reg, &g_hid_desc)) {
    /* Try common alternate register. */
    if (hid_desc_reg != HID2C_DESC_REG_DEFAULT &&
        hid2c_read_descriptor(ctl, addr, HID2C_DESC_REG_DEFAULT, &g_hid_desc)) {
      g_hid_desc_reg = HID2C_DESC_REG_DEFAULT;
    } else {
      return false;
    }
  }
  g_hid_desc_valid = true;

  memset(report_desc, 0, sizeof(report_desc));
  if (hid2c_fetch_report_descriptor(ctl, addr, &g_hid_desc, report_desc,
                                    sizeof(report_desc))) {
    if (!hid2c_parse_report_descriptor(
            report_desc, g_hid_desc.w_report_desc_length, &g_touchpad)) {
      printk("atto: hid2c report descriptor parse found no touchpad fields\n");
    }
    hid2c_print_touchpad_report(&g_touchpad);
  }

  if (g_touchpad.found) {
    g_touch_ready = true;
    i2c_hid_touch_state_init(&g_touch_state);
  }
  return g_touchpad.found;
}

static bool hid2c_init_controller(uintptr_t mmio_base, size_t mmio_size,
                                  const char *name) {
  return i2c_dw_init(&g_i2c, mmio_base, mmio_size, name, true);
}

int i2c_hid_touchpad_init(void) {
  struct acpi_i2c_hid_info info;
  const struct pci_device *dev;
  uint32_t dev_index = 0;
  uint64_t bar0;
  uint64_t bar0_size;
  uint16_t cmd;

  g_present = false;
  g_hid_desc_valid = false;
  g_touch_ready = false;
  g_touch_poll_div = 0;
  i2c_hid_touch_state_init(&g_touch_state);
  memset(&info, 0, sizeof(info));

  log_acpi_hint();

  if (acpi_get_i2c_hid_touchpad(&info)) {
    printk("atto: hid2c using ACPI touchpad %s addr=0x%x ctrl=%s\n",
           info.acpi_path, (unsigned int)info.i2c_address,
           info.controller_path);
    if (info.controller_mmio == 0 || info.controller_mmio_len == 0) {
      printk("atto: hid2c ACPI controller MMIO missing\n");
      printk("atto: hid2c touchpad not probed (missing controller MMIO)\n");
      return -1;
    }
    if (!hid2c_init_controller((uintptr_t)info.controller_mmio,
                               (size_t)info.controller_mmio_len, "acpi-i2c")) {
      printk("atto: hid2c ACPI controller init failed\n");
      printk("atto: hid2c touchpad not present (controller init failed)\n");
      return -1;
    }
    if (!hid2c_probe_device(&g_i2c, info.i2c_address, info.hid_desc_reg)) {
      printk("atto: hid2c probe failed addr=0x%x\n",
             (unsigned int)info.i2c_address);
      printk("atto: hid2c touchpad not present (probe failed)\n");
      return -1;
    }
    g_present = true;
    printk("atto: hid2c touchpad present (ACPI)\n");
    return 0;
  }

  if (info.method_backed) {
    printk("atto: hid2c touchpad _CRS method-backed at %s; cannot probe\n",
           info.acpi_path[0] != '\0' ? info.acpi_path : "?");
    printk("atto: hid2c touchpad not probed (method-backed CRS)\n");
    return -1;
  }

  if (info.acpi_path[0] != '\0' && !info.found) {
    printk("atto: hid2c touchpad %s not probed (incomplete ACPI CRS)\n",
           info.acpi_path);
    return -1;
  }

  /*
   * No ACPI-resolved touchpad. Fall back to PCI discovery of LPSS I2C
   * controller for diagnostics, but do NOT guess the I2C slave address.
   */
  dev = find_lpss_i2c(&dev_index);
  if (dev == NULL) {
    printk("atto: i2c-dw not found (no Intel LPSS I2C PCI device)\n");
    printk("atto: hid2c touchpad not present\n");
    return -1;
  }

  printk("atto: i2c-dw pci %u:%u.%u ven=0x%x dev=0x%x class=%u.%u irq=%u\n",
         (unsigned int)dev->bus, (unsigned int)dev->slot,
         (unsigned int)dev->function, (unsigned int)dev->vendor_id,
         (unsigned int)dev->device_id, (unsigned int)dev->class_code,
         (unsigned int)dev->subclass, (unsigned int)dev->irq_line);

  bar0 = dev->bar[0];
  bar0_size = dev->bar_size[0];
  printk("atto: i2c-dw bar0 phys=%p size=%p\n", (void *)(uintptr_t)bar0,
         (void *)(uintptr_t)bar0_size);
  if (bar0 == 0 || bar0_size == 0) {
    printk("atto: i2c-dw bar0 missing\n");
    return -1;
  }

  {
    uint32_t old = pci_config_read32(dev->bus, dev->slot, dev->function, 0x04);

    cmd = (uint16_t)(old & 0xffffU);
    pci_config_write32(dev->bus, dev->slot, dev->function, 0x04, old | 0x0006U);
  }
  printk("atto: i2c-dw pci cmd before=0x%x (enabled mem+bm)\n",
         (unsigned int)cmd);

  if (!i2c_dw_init(&g_i2c, (uintptr_t)bar0, (size_t)bar0_size, "lpss-i2c0",
                   true)) {
    printk("atto: i2c-dw init failed\n");
    return -1;
  }

  printk("atto: hid2c missing ACPI _CRS: I2C address/HID desc reg unknown\n");
  printk("atto: hid2c no safe probe without ACPI device-specific data\n");
  printk(
      "atto: touchpad present=unknown (controller ready, device not probed)\n");
  (void)dev_index;
  g_present = true;
  return 0;
}

void i2c_hid_touchpad_poll(void) {
  uint8_t buf[64];
  uint16_t reg;
  uint16_t len;
  struct i2c_hid_touch_event events[4];
  size_t count;
  size_t i;

  if (!g_touch_ready || !g_i2c.ready || !g_hid_desc_valid)
    return;
  /* Bounded poll rate: only poll every 64 calls. */
  g_touch_poll_div++;
  if ((g_touch_poll_div % 64U) != 0U)
    return;
  if (g_hid_desc.w_input_register == 0 || g_hid_desc.w_max_input_length == 0)
    return;

  len = g_hid_desc.w_max_input_length;
  if (len > (uint16_t)(sizeof(buf) - 2U))
    len = (uint16_t)(sizeof(buf) - 2U);
  reg = g_hid_desc.w_input_register;
  if (!hid2c_read_reg(&g_i2c, g_hid_addr, reg, buf, (size_t)len + 2U))
    return;

  /* HIDI2C input reports are prefixed with a 2-byte length. */
  {
    uint16_t report_len = (uint16_t)buf[0] | (uint16_t)((uint16_t)buf[1] << 8);
    const uint8_t *report = buf + 2;
    size_t report_bytes = (size_t)len;

    if (report_len == 0)
      return;
    if (report_len <= (uint16_t)(len + 2U))
      report_bytes = (size_t)report_len - 2U;
    if (report_bytes == 0 || report_bytes > len)
      return;

    count = i2c_hid_decode_report(&g_touchpad, report, report_bytes,
                                  &g_touch_state, events, 4);
    for (i = 0; i < count; i++) {
      if (events[i].type == I2C_HID_TOUCH_MOTION)
        printk("atto: i2c-hid touch motion dx=%d dy=%d buttons=%u\n",
               (int)events[i].dx, (int)events[i].dy,
               (unsigned int)events[i].buttons);
      else if (events[i].type == I2C_HID_TOUCH_BUTTON)
        printk("atto: i2c-hid touch button=%u\n",
               (unsigned int)events[i].buttons);
      else if (events[i].type == I2C_HID_TOUCH_SCROLL)
        printk("atto: i2c-hid touch scroll=%d\n", (int)events[i].scroll);
    }
  }
}

void i2c_hid_touchpad_diag(void) {
  printk("atto: touchpad diag\n");
  if (!g_i2c.ready) {
    printk("atto: touchpad controller not ready\n");
    return;
  }
  printk("atto: touchpad controller=%s base=%p\n",
         g_i2c.name != NULL ? g_i2c.name : "?", (void *)g_i2c.mmio_phys);
  printk("atto: touchpad i2c_addr=0x%x hid_desc_reg=0x%x present=%u\n",
         (unsigned int)g_hid_addr, (unsigned int)g_hid_desc_reg,
         g_present ? 1U : 0U);
  if (g_hid_desc_valid) {
    printk("atto: touchpad hid ver=0x%x report_len=%u input_reg=0x%x\n",
           (unsigned int)g_hid_desc.bcd_version,
           (unsigned int)g_hid_desc.w_report_desc_length,
           (unsigned int)g_hid_desc.w_input_register);
  } else {
    printk("atto: touchpad hid descriptor not read (no ACPI address)\n");
  }
  hid2c_print_touchpad_report(&g_touchpad);
  if (!g_present)
    printk("atto: touchpad not detected\n");
}
