/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/acpi.h>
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
static bool g_hid_desc_valid;
static uint16_t g_hid_addr;
static uint16_t g_hid_desc_reg = 0x0020U;
static bool g_present;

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
  /*
   * This tree's ACPI layer currently parses MADT only. Full AML namespace walk
   * (DSDT/SSDT) is not implemented, so we cannot resolve PNP0C50/_CRS here.
   * We log the limitation explicitly and fall back to a conservative PCI scan
   * for Intel LPSS I2C (8086:9d60-9d65). On real X1 hardware the HID-over-I2C
   * device address comes from ACPI _CRS; without it we cannot safely guess.
   */
  printk("atto: hid2c acpi namespace walk not available (MADT-only parser)\n");
  printk("atto: hid2c expected ACPI HID PNP0C50 on INT344B I2C controller\n");
  printk("atto: hid2c fallback: scan PCI for Intel LPSS I2C 8086:9d60-65\n");
}

int i2c_hid_touchpad_init(void) {
  const struct pci_device *dev;
  uint32_t dev_index = 0;
  uint64_t bar0;
  uint64_t bar0_size;
  uint16_t cmd;

  g_present = false;
  g_hid_desc_valid = false;

  log_acpi_hint();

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

  /* Enable memory decode and bus mastering (safe for MMIO + DMA-capable IP). */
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

  /*
   * Without ACPI _CRS we do not know the I2C slave address or HID descriptor
   * register for the touchpad. Do NOT guess addresses: probing random I2C
   * addresses can hang/abort the bus. Report what is missing and stop.
   */
  printk("atto: hid2c missing ACPI _CRS: I2C address/HID desc reg unknown\n");
  printk("atto: hid2c no safe probe without ACPI device-specific data\n");
  printk(
      "atto: touchpad present=unknown (controller ready, device not probed)\n");
  (void)dev_index;
  g_present = true;
  return 0;
}

void i2c_hid_touchpad_diag(void) {
  printk("atto: touchpad diag\n");
  if (!g_i2c.ready) {
    printk("atto: touchpad controller not ready\n");
    return;
  }
  printk("atto: touchpad controller=%s base=%p\n",
         g_i2c.name != NULL ? g_i2c.name : "?", (void *)g_i2c.mmio_phys);
  printk("atto: touchpad i2c_addr=0x%x hid_desc_reg=0x%x\n",
         (unsigned int)g_hid_addr, (unsigned int)g_hid_desc_reg);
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
