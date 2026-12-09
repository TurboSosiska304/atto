/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/i2c_hid.h>
#include <atto/mmio.h>
#include <atto/printk.h>
#include <atto/string.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DW_IC_CON 0x00U
#define DW_IC_TAR 0x04U
#define DW_IC_DATA_CMD 0x10U
#define DW_IC_FS_SCL_HCNT 0x1cU
#define DW_IC_FS_SCL_LCNT 0x20U
#define DW_IC_INTR_STAT 0x2cU
#define DW_IC_INTR_MASK 0x30U
#define DW_IC_RAW_INTR_STAT 0x34U
#define DW_IC_RX_TL 0x38U
#define DW_IC_TX_TL 0x3cU
#define DW_IC_CLR_INTR 0x40U
#define DW_IC_CLR_RX_UNDER 0x44U
#define DW_IC_CLR_RX_OVER 0x48U
#define DW_IC_CLR_TX_OVER 0x4cU
#define DW_IC_CLR_TX_ABRT 0x54U
#define DW_IC_ENABLE 0x6cU
#define DW_IC_STATUS 0x70U
#define DW_IC_TXFLR 0x74U
#define DW_IC_RXFLR 0x78U
#define DW_IC_TX_ABRT_SOURCE 0x80U
#define DW_IC_ENABLE_STATUS 0x9cU
#define DW_IC_COMP_PARAM_1 0xf4U
#define DW_IC_COMP_TYPE 0xfcU

#define DW_IC_CON_MASTER_MODE (1U << 0)
#define DW_IC_CON_SPEED_FAST (2U << 1)
#define DW_IC_CON_IC_10BITADDR_MASTER (1U << 4)
#define DW_IC_CON_IC_RESTART_EN (1U << 5)
#define DW_IC_CON_IC_SLAVE_DISABLE (1U << 6)

#define DW_IC_DATA_CMD_READ (1U << 8)
#define DW_IC_DATA_CMD_STOP (1U << 9)
#define DW_IC_DATA_CMD_RESTART (1U << 10)

#define DW_IC_STATUS_ACTIVITY (1U << 0)
#define DW_IC_STATUS_TFNF (1U << 1)
#define DW_IC_STATUS_TFE (1U << 2)
#define DW_IC_STATUS_RFNE (1U << 3)

#define DW_IC_RAW_INTR_TX_ABRT (1U << 6)

#define DW_IC_ENABLE_ENABLE 1U

/* Intel LPSS private registers live at BAR0 + 0x200 on LPSS DW I2C blocks.
 * Offsets below are relative to the LPSS private base.  The reset/clock-gate
 * register at 0x04 is programmed to deassert i2c reset and release clock gate
 * (bits 0:1 = 0b11) as used by Linux intel-lpss for I2C.  This is a hardware
 * convention, not copied code; if it does not match the target, the controller
 * will fail to become ready and we log the error. */
#define LPSS_PRIV_OFFSET 0x200U
#define LPSS_PRIV_RESETS 0x04U
#define LPSS_PRIV_RESETS_FUNC (1U << 1)
#define LPSS_PRIV_RESETS_IDMA (1U << 2)

#define I2C_DW_TIMEOUT 100000U

static uint32_t dw_read32(const struct i2c_dw_controller *ctl, uint32_t reg) {
  volatile const uint32_t *addr = (volatile const uint32_t *)(ctl->base + reg);

  return *addr;
}

static void dw_write32(const struct i2c_dw_controller *ctl, uint32_t reg,
                       uint32_t value) {
  volatile uint32_t *addr = (volatile uint32_t *)(ctl->base + reg);

  *addr = value;
}

static bool dw_wait_enable(const struct i2c_dw_controller *ctl, bool enabled) {
  uint32_t spins = I2C_DW_TIMEOUT;
  uint32_t want = enabled ? DW_IC_ENABLE_ENABLE : 0U;

  while (spins-- != 0U) {
    uint32_t value = dw_read32(ctl, DW_IC_ENABLE_STATUS);

    if ((value & DW_IC_ENABLE_ENABLE) == want)
      return true;
  }
  return false;
}

static bool dw_set_enable(const struct i2c_dw_controller *ctl, bool enabled) {
  dw_write32(ctl, DW_IC_ENABLE, enabled ? DW_IC_ENABLE_ENABLE : 0U);
  return dw_wait_enable(ctl, enabled);
}

static void dw_clear_abrt(const struct i2c_dw_controller *ctl) {
  (void)dw_read32(ctl, DW_IC_CLR_TX_ABRT);
  (void)dw_read32(ctl, DW_IC_CLR_INTR);
}

static bool dw_wait_tx_free(const struct i2c_dw_controller *ctl) {
  uint32_t spins = I2C_DW_TIMEOUT;

  while (spins-- != 0U) {
    uint32_t status = dw_read32(ctl, DW_IC_STATUS);

    if ((status & DW_IC_STATUS_TFNF) != 0U)
      return true;
  }
  return false;
}

static bool dw_wait_rx(const struct i2c_dw_controller *ctl) {
  uint32_t spins = I2C_DW_TIMEOUT;

  while (spins-- != 0U) {
    uint32_t raw = dw_read32(ctl, DW_IC_RAW_INTR_STAT);

    if ((raw & DW_IC_RAW_INTR_TX_ABRT) != 0U)
      return false;
    if ((dw_read32(ctl, DW_IC_STATUS) & DW_IC_STATUS_RFNE) != 0U)
      return true;
  }
  return false;
}

static bool dw_wait_idle(const struct i2c_dw_controller *ctl) {
  uint32_t spins = I2C_DW_TIMEOUT;

  while (spins-- != 0U) {
    uint32_t raw = dw_read32(ctl, DW_IC_RAW_INTR_STAT);
    uint32_t status = dw_read32(ctl, DW_IC_STATUS);

    if ((raw & DW_IC_RAW_INTR_TX_ABRT) != 0U)
      return false;
    if ((status & DW_IC_STATUS_ACTIVITY) == 0U &&
        (status & DW_IC_STATUS_TFE) != 0U)
      return true;
  }
  return false;
}

static void dw_lpss_release(const struct i2c_dw_controller *ctl) {
  volatile uint32_t *resets =
      (volatile uint32_t *)(ctl->base + LPSS_PRIV_OFFSET + LPSS_PRIV_RESETS);
  uint32_t value = *resets;

  /* Deassert function reset and release clock gate. */
  value |= LPSS_PRIV_RESETS_FUNC | LPSS_PRIV_RESETS_IDMA;
  *resets = value;
  (void)*resets;
}

void i2c_dw_dump_regs(const struct i2c_dw_controller *ctl) {
  if (ctl == NULL || ctl->base == NULL)
    return;
  printk("atto: i2c-dw reg comp_type=0x%x param1=0x%x con=0x%x tar=0x%x\n",
         (unsigned int)dw_read32(ctl, DW_IC_COMP_TYPE),
         (unsigned int)dw_read32(ctl, DW_IC_COMP_PARAM_1),
         (unsigned int)dw_read32(ctl, DW_IC_CON),
         (unsigned int)dw_read32(ctl, DW_IC_TAR));
  printk("atto: i2c-dw reg enable=0x%x status=0x%x txflr=%u rxflr=%u\n",
         (unsigned int)dw_read32(ctl, DW_IC_ENABLE_STATUS),
         (unsigned int)dw_read32(ctl, DW_IC_STATUS),
         (unsigned int)dw_read32(ctl, DW_IC_TXFLR),
         (unsigned int)dw_read32(ctl, DW_IC_RXFLR));
}

bool i2c_dw_init(struct i2c_dw_controller *ctl, uintptr_t mmio_base,
                 size_t mmio_size, const char *name, bool has_lpss_priv) {
  uint32_t con;

  if (ctl == NULL || mmio_base == 0)
    return false;

  memset(ctl, 0, sizeof(*ctl));
  ctl->name = name;
  ctl->mmio_phys = mmio_base;
  ctl->mmio_size = mmio_size;
  ctl->has_lpss_priv = has_lpss_priv;
  ctl->base = (volatile uint8_t *)mmio_map(mmio_base, mmio_size);
  if (ctl->base == NULL) {
    printk("atto: i2c-dw %s map failed phys=%p size=%u\n",
           name != NULL ? name : "?", (void *)mmio_base,
           (unsigned int)mmio_size);
    return false;
  }

  if (has_lpss_priv)
    dw_lpss_release(ctl);

  if (!dw_set_enable(ctl, false)) {
    printk("atto: i2c-dw %s disable timeout\n", name != NULL ? name : "?");
    i2c_dw_dump_regs(ctl);
    return false;
  }

  dw_write32(ctl, DW_IC_INTR_MASK, 0);

  /*
   * Program Fast-mode (400 kHz) timing.  Values assume a 100 MHz input clock,
   * which is the common LPSS clock on Kaby Lake/Sunrise Point.  If the actual
   * clock differs, transfers will run at the wrong speed or fail; we log the
   * assumption.  HCNT/LCNT are conservative (tHIGH/tLOW for 400kHz @100MHz).
   */
  dw_write32(ctl, DW_IC_FS_SCL_HCNT, 0x60);
  dw_write32(ctl, DW_IC_FS_SCL_LCNT, 0xe0);
  dw_write32(ctl, DW_IC_RX_TL, 0);
  dw_write32(ctl, DW_IC_TX_TL, 0);

  con = DW_IC_CON_MASTER_MODE | DW_IC_CON_SPEED_FAST | DW_IC_CON_IC_RESTART_EN |
        DW_IC_CON_IC_SLAVE_DISABLE;
  dw_write32(ctl, DW_IC_CON, con);

  ctl->ready = true;
  printk("atto: i2c-dw %s ready phys=%p lpss=%u\n", name != NULL ? name : "?",
         (void *)mmio_base, has_lpss_priv ? 1U : 0U);
  i2c_dw_dump_regs(ctl);
  return true;
}

static bool dw_set_target(struct i2c_dw_controller *ctl, uint16_t addr) {
  if (!ctl->ready)
    return false;
  if (addr > 0x7fU) {
    printk("atto: i2c-dw %s 10-bit addr 0x%x unsupported\n",
           ctl->name != NULL ? ctl->name : "?", (unsigned int)addr);
    return false;
  }
  if (ctl->target_set && ctl->target_addr == addr)
    return true;
  if (!dw_set_enable(ctl, false))
    return false;
  dw_write32(ctl, DW_IC_TAR, addr);
  ctl->target_addr = addr;
  ctl->target_set = true;
  if (!dw_set_enable(ctl, true))
    return false;
  return true;
}

bool i2c_dw_write_read(struct i2c_dw_controller *ctl, uint16_t addr,
                       const uint8_t *tx, size_t tx_len, uint8_t *rx,
                       size_t rx_len) {
  size_t i;

  if (ctl == NULL || !ctl->ready)
    return false;
  if (tx_len == 0 && rx_len == 0)
    return false;
  if ((tx_len != 0 && tx == NULL) || (rx_len != 0 && rx == NULL))
    return false;
  if (tx_len > 256U || rx_len > 256U) {
    printk("atto: i2c-dw %s transfer too large tx=%u rx=%u\n",
           ctl->name != NULL ? ctl->name : "?", (unsigned int)tx_len,
           (unsigned int)rx_len);
    return false;
  }

  dw_clear_abrt(ctl);
  if (!dw_set_target(ctl, addr))
    return false;

  for (i = 0; i < tx_len; i++) {
    uint32_t cmd = tx[i];

    if (i == 0)
      cmd |= DW_IC_DATA_CMD_RESTART;
    if (rx_len == 0 && i == tx_len - 1U)
      cmd |= DW_IC_DATA_CMD_STOP;
    if (!dw_wait_tx_free(ctl)) {
      printk("atto: i2c-dw %s tx fifo timeout\n",
             ctl->name != NULL ? ctl->name : "?");
      i2c_dw_dump_regs(ctl);
      return false;
    }
    dw_write32(ctl, DW_IC_DATA_CMD, cmd);
  }

  for (i = 0; i < rx_len; i++) {
    uint32_t cmd = DW_IC_DATA_CMD_READ;

    if (i == 0 && tx_len == 0)
      cmd |= DW_IC_DATA_CMD_RESTART;
    if (i == rx_len - 1U)
      cmd |= DW_IC_DATA_CMD_STOP;
    if (!dw_wait_tx_free(ctl)) {
      printk("atto: i2c-dw %s rx cmd timeout\n",
             ctl->name != NULL ? ctl->name : "?");
      return false;
    }
    dw_write32(ctl, DW_IC_DATA_CMD, cmd);
  }

  for (i = 0; i < rx_len; i++) {
    uint32_t value;

    if (!dw_wait_rx(ctl)) {
      uint32_t abrt = dw_read32(ctl, DW_IC_TX_ABRT_SOURCE);

      printk("atto: i2c-dw %s rx timeout/abrt src=0x%x\n",
             ctl->name != NULL ? ctl->name : "?", (unsigned int)abrt);
      i2c_dw_dump_regs(ctl);
      dw_clear_abrt(ctl);
      return false;
    }
    value = dw_read32(ctl, DW_IC_DATA_CMD);
    rx[i] = (uint8_t)(value & 0xffU);
  }

  if (!dw_wait_idle(ctl)) {
    uint32_t abrt = dw_read32(ctl, DW_IC_TX_ABRT_SOURCE);

    if (abrt != 0) {
      printk("atto: i2c-dw %s idle abrt src=0x%x\n",
             ctl->name != NULL ? ctl->name : "?", (unsigned int)abrt);
      dw_clear_abrt(ctl);
      return false;
    }
  }

  return true;
}
