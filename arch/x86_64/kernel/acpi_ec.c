/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/acpi.h>
#include <atto/acpi_ec.h>
#include <atto/acpi_power.h>
#include <atto/cpu.h>
#include <atto/io.h>
#include <atto/printk.h>
#include <atto/spinlock.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define EC_SC_OBF 0x01U
#define EC_SC_IBF 0x02U
#define EC_SC_SCI_EVT 0x20U

#define EC_CMD_READ 0x80U
#define EC_CMD_WRITE 0x81U
#define EC_CMD_BURST_ENABLE 0x82U
#define EC_CMD_BURST_DISABLE 0x83U
#define EC_CMD_QUERY 0x84U

#define EC_POLL_LIMIT 1000000U

static struct acpi_ec_info g_ec;
static struct spinlock g_ec_lock = SPINLOCK_INIT("acpi_ec");

static uint8_t ec_status(void) {
  return inb(g_ec.cmd_port);
}

static bool ec_wait_ibf_clear(void) {
  uint32_t i;

  for (i = 0; i < EC_POLL_LIMIT; i++) {
    if ((ec_status() & EC_SC_IBF) == 0)
      return true;
    cpu_relax();
  }
  g_ec.timeout_count++;
  return false;
}

static bool ec_wait_obf_set(void) {
  uint32_t i;

  for (i = 0; i < EC_POLL_LIMIT; i++) {
    if ((ec_status() & EC_SC_OBF) != 0)
      return true;
    cpu_relax();
  }
  g_ec.timeout_count++;
  return false;
}

static bool ec_write_cmd(uint8_t cmd) {
  if (!ec_wait_ibf_clear())
    return false;
  outb(g_ec.cmd_port, cmd);
  return true;
}

static bool ec_write_data(uint8_t data) {
  if (!ec_wait_ibf_clear())
    return false;
  outb(g_ec.data_port, data);
  return true;
}

static bool ec_read_data(uint8_t *value) {
  if (value == NULL)
    return false;
  if (!ec_wait_obf_set())
    return false;
  *value = inb(g_ec.data_port);
  return true;
}

static bool ec_transaction_read(uint8_t offset, uint8_t *value) {
  uint8_t v = 0;

  if (!g_ec.ready)
    return false;
  if (!ec_write_cmd(EC_CMD_READ))
    return false;
  if (!ec_write_data(offset))
    return false;
  if (!ec_read_data(&v))
    return false;
  if (value != NULL)
    *value = v;
  g_ec.tx_count++;
  return true;
}

static bool ec_transaction_write(uint8_t offset, uint8_t value) {
  if (!g_ec.ready)
    return false;
  if (!ec_write_cmd(EC_CMD_WRITE))
    return false;
  if (!ec_write_data(offset))
    return false;
  if (!ec_write_data(value))
    return false;
  g_ec.tx_count++;
  return true;
}

bool acpi_ec_read(uint8_t offset, uint8_t *value) {
  uint64_t flags;
  bool ok;

  if (!g_ec.ready || value == NULL)
    return false;
  flags = spin_lock_irqsave(&g_ec_lock);
  ok = ec_transaction_read(offset, value);
  if (!ok)
    g_ec.err_count++;
  spin_unlock_irqrestore(&g_ec_lock, flags);
  return ok;
}

bool acpi_ec_write(uint8_t offset, uint8_t value) {
  uint64_t flags;
  bool ok;

  if (!g_ec.ready)
    return false;
  flags = spin_lock_irqsave(&g_ec_lock);
  ok = ec_transaction_write(offset, value);
  if (!ok)
    g_ec.err_count++;
  spin_unlock_irqrestore(&g_ec_lock, flags);
  return ok;
}

static const struct acpi_power_device *ec_find_device(void) {
  const struct acpi_power_info *pi = acpi_power_get();
  size_t i;

  if (pi == NULL)
    return NULL;
  for (i = 0; i < pi->device_count; i++) {
    const struct acpi_power_device *d = &pi->devices[i];

    if (d->kind != NULL && acpi_power_hid_eq(d->kind, "ec"))
      return d;
  }
  return NULL;
}

bool acpi_ec_init(void) {
  const struct acpi_power_device *dev;
  uint16_t ports[2] = {0, 0};
  size_t port_count = 0;
  uint8_t probe[4] = {0, 0, 0, 0};
  size_t i;

  if (g_ec.present || g_ec.ready)
    return g_ec.ready;

  dev = ec_find_device();
  if (dev == NULL) {
    printk("atto: acpi ec: no PNP0C09 device\n");
    return false;
  }

  g_ec.present = true;
  printk("atto: acpi ec: dev=%s hid=%s crs=%s\n", dev->path,
         dev->hid[0] != '\0' ? dev->hid : "-",
         dev->crs != NULL ? dev->crs : "-");

  if (!dev->crs_static || dev->crs_len == 0) {
    printk("atto: acpi ec: CRS unavailable (method/absent), not probing\n");
    return false;
  }

  acpi_ec_decode_crs_io_ports(dev->crs_data, dev->crs_len, ports, &port_count);
  if (port_count < 2) {
    printk("atto: acpi ec: CRS IO ports insufficient count=%u\n",
           (unsigned int)port_count);
    return false;
  }

  /* ACPI EC _CRS: data port then command/status port. */
  g_ec.data_port = ports[0];
  g_ec.cmd_port = ports[1];
  printk("atto: acpi ec: ports data=0x%x cmd=0x%x (from CRS)\n",
         (unsigned int)g_ec.data_port, (unsigned int)g_ec.cmd_port);

  /* Bounded probe: check status port is readable. */
  {
    uint8_t st = ec_status();

    printk("atto: acpi ec: status=0x%x\n", (unsigned int)st);
    /* If bus floats to 0xff consistently, treat as absent. */
    if (st == 0xffU) {
      uint8_t st2 = ec_status();
      if (st2 == 0xffU) {
        printk("atto: acpi ec: status 0xff, not present\n");
        return false;
      }
    }
  }

  g_ec.ready = true;

  /* Best-effort identity probe: read 4 bytes, labeled raw. */
  for (i = 0; i < 4; i++) {
    uint8_t v = 0;

    if (!acpi_ec_read((uint8_t)i, &v)) {
      printk("atto: acpi ec: probe read[%u] failed (raw, not interpreted)\n",
             (unsigned int)i);
      break;
    }
    probe[i] = v;
  }
  if (i > 0) {
    printk("atto: acpi ec: probe raw[0..%u]=%x %x %x %x (vendor-specific)\n",
           (unsigned int)(i - 1), (unsigned int)probe[0],
           (unsigned int)probe[1], (unsigned int)probe[2],
           (unsigned int)probe[3]);
  }

  printk("atto: acpi ec: ready\n");
  return true;
}

bool acpi_ec_ready(void) {
  return g_ec.ready;
}

const struct acpi_ec_info *acpi_ec_get(void) {
  return &g_ec;
}

void acpi_ec_gpe_handler(void) {
  uint8_t st;
  uint8_t evt = 0;

  if (!g_ec.ready)
    return;
  st = ec_status();
  if ((st & EC_SC_SCI_EVT) == 0)
    return;
  /* Query EC for event. Bounded: one query per handler call. */
  {
    uint64_t flags = spin_lock_irqsave(&g_ec_lock);
    bool ok = ec_write_cmd(EC_CMD_QUERY);

    if (ok)
      ok = ec_read_data(&evt);
    spin_unlock_irqrestore(&g_ec_lock, flags);
    if (ok)
      printk("atto: acpi ec: query evt=0x%x\n", (unsigned int)evt);
    else
      printk("atto: acpi ec: query failed\n");
  }
}
