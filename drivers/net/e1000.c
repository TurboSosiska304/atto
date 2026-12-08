/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/cpu.h>
#include <atto/dma.h>
#include <atto/e1000.h>
#include <atto/irq.h>
#include <atto/net.h>
#include <atto/pci.h>
#include <atto/printk.h>
#include <atto/string.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define E1000_VENDOR_INTEL 0x8086
#define E1000_DEVICE_82540EM 0x100e

#define E1000_REG_CTRL 0x0000
#define E1000_REG_STATUS 0x0008
#define E1000_REG_EERD 0x0014
#define E1000_REG_ICR 0x00c0
#define E1000_REG_IMS 0x00d0
#define E1000_REG_IMC 0x00d8
#define E1000_REG_RCTL 0x0100
#define E1000_REG_TCTL 0x0400
#define E1000_REG_RDBAL 0x2800
#define E1000_REG_RDBAH 0x2804
#define E1000_REG_RDLEN 0x2808
#define E1000_REG_RDH 0x2810
#define E1000_REG_RDT 0x2818
#define E1000_REG_TDBAL 0x3800
#define E1000_REG_TDBAH 0x3804
#define E1000_REG_TDLEN 0x3808
#define E1000_REG_TDH 0x3810
#define E1000_REG_TDT 0x3818
#define E1000_REG_RAL 0x5400
#define E1000_REG_RAH 0x5404

#define E1000_CTRL_SLU (1U << 6)
#define E1000_CTRL_RST (1U << 26)

#define E1000_RCTL_EN (1U << 1)
#define E1000_RCTL_MPE (1U << 4)
#define E1000_RCTL_BAM (1U << 15)
#define E1000_RCTL_SECRC (1U << 26)

#define E1000_TCTL_EN (1U << 1)
#define E1000_TCTL_PSP (1U << 3)
#define E1000_TCTL_CT_SHIFT 4
#define E1000_TCTL_COLD_SHIFT 12

#define E1000_TX_CMD_EOP (1U << 0)
#define E1000_TX_CMD_IFCS (1U << 1)
#define E1000_TX_CMD_RS (1U << 3)
#define E1000_TX_STATUS_DD (1U << 0)

#define E1000_RX_STATUS_DD (1U << 0)
#define E1000_RX_STATUS_EOP (1U << 1)

#define E1000_ICR_TXDW 0x00000001U
#define E1000_ICR_LSC 0x00000004U
#define E1000_ICR_RXT0 0x00000080U
#define E1000_IMS_RXT0 E1000_ICR_RXT0

#define E1000_EERD_START (1U << 0)
#define E1000_EERD_DONE (1U << 4)
#define E1000_EERD_ADDR_SHIFT 8
#define E1000_EERD_DATA_SHIFT 16

#define E1000_RX_RING_SIZE 32
#define E1000_TX_RING_SIZE 32
#define E1000_RX_BUF_SIZE 2048
#define E1000_TX_BUF_SIZE 2048
#define E1000_TIMEOUT 1000000U

struct e1000_rx_desc {
  uint64_t addr;
  uint16_t length;
  uint16_t checksum;
  uint8_t status;
  uint8_t errors;
  uint16_t special;
} __attribute__((packed));

struct e1000_tx_desc {
  uint64_t addr;
  uint16_t length;
  uint8_t cso;
  uint8_t cmd;
  uint8_t status;
  uint8_t css;
  uint16_t special;
} __attribute__((packed));

struct e1000_device {
  volatile uint8_t *regs;
  struct e1000_rx_desc *rx_descs;
  struct e1000_tx_desc *tx_descs;
  uint64_t rx_descs_phys;
  uint64_t tx_descs_phys;
  uint8_t *rx_bufs[E1000_RX_RING_SIZE];
  uint64_t rx_bufs_phys[E1000_RX_RING_SIZE];
  uint8_t *tx_bufs[E1000_TX_RING_SIZE];
  uint64_t tx_bufs_phys[E1000_TX_RING_SIZE];
  uint16_t rx_tail;
  uint16_t tx_tail;
  struct net_device netdev;
  /*
   * MSI state. The handler acknowledges the interrupt (ICR read) and marks
   * RX pending; packet processing stays in net_poll()/process context.
   */
  bool msi_enabled;
  int irq_vector;
  volatile bool irq_pending;
  volatile uint64_t rx_irq_count;
  bool rx_irq_logged;
};

static struct e1000_device e1000_state;

static uint32_t e1000_read32(struct e1000_device *dev, uint32_t reg) {
  return *(volatile uint32_t *)(dev->regs + reg);
}

static void e1000_write32(struct e1000_device *dev, uint32_t reg,
                          uint32_t value) {
  *(volatile uint32_t *)(dev->regs + reg) = value;
}

static bool e1000_eeprom_read(struct e1000_device *dev, uint8_t address,
                              uint16_t *value) {
  uint32_t timeout = E1000_TIMEOUT;
  uint32_t result;

  e1000_write32(dev, E1000_REG_EERD,
                ((uint32_t)address << E1000_EERD_ADDR_SHIFT) |
                    E1000_EERD_START);
  while (timeout-- > 0) {
    result = e1000_read32(dev, E1000_REG_EERD);
    if ((result & E1000_EERD_DONE) != 0) {
      *value = (uint16_t)(result >> E1000_EERD_DATA_SHIFT);
      return true;
    }
    cpu_relax();
  }

  return false;
}

static void e1000_read_mac(struct e1000_device *dev, uint8_t mac[6]) {
  uint32_t ral = e1000_read32(dev, E1000_REG_RAL);
  uint32_t rah = e1000_read32(dev, E1000_REG_RAH);

  if (ral != 0 || (rah & 0xffffU) != 0) {
    mac[0] = (uint8_t)(ral & 0xffU);
    mac[1] = (uint8_t)((ral >> 8) & 0xffU);
    mac[2] = (uint8_t)((ral >> 16) & 0xffU);
    mac[3] = (uint8_t)((ral >> 24) & 0xffU);
    mac[4] = (uint8_t)(rah & 0xffU);
    mac[5] = (uint8_t)((rah >> 8) & 0xffU);
    return;
  }

  {
    uint16_t word = 0;
    uint8_t index;

    for (index = 0; index < 3; index++) {
      if (!e1000_eeprom_read(dev, index, &word))
        word = 0;
      mac[index * 2] = (uint8_t)(word & 0xffU);
      mac[index * 2 + 1] = (uint8_t)((word >> 8) & 0xffU);
    }
  }
}

static bool e1000_reset(struct e1000_device *dev) {
  uint32_t ctrl;
  uint32_t timeout = E1000_TIMEOUT;

  e1000_write32(dev, E1000_REG_IMC, 0xffffffffU);
  (void)e1000_read32(dev, E1000_REG_ICR);

  ctrl = e1000_read32(dev, E1000_REG_CTRL);
  e1000_write32(dev, E1000_REG_CTRL, ctrl | E1000_CTRL_RST);

  while (timeout-- > 0) {
    cpu_relax();
    if ((e1000_read32(dev, E1000_REG_CTRL) & E1000_CTRL_RST) == 0)
      break;
  }
  if (timeout == 0)
    return false;

  e1000_write32(dev, E1000_REG_IMC, 0xffffffffU);
  (void)e1000_read32(dev, E1000_REG_ICR);
  return true;
}

static bool e1000_setup_rx(struct e1000_device *dev) {
  size_t i;

  dev->rx_descs = dma_alloc(sizeof(struct e1000_rx_desc) * E1000_RX_RING_SIZE,
                            &dev->rx_descs_phys);
  if (dev->rx_descs == NULL)
    return false;

  for (i = 0; i < E1000_RX_RING_SIZE; i++) {
    dev->rx_bufs[i] = dma_alloc(E1000_RX_BUF_SIZE, &dev->rx_bufs_phys[i]);
    if (dev->rx_bufs[i] == NULL)
      return false;
    dev->rx_descs[i].addr = dev->rx_bufs_phys[i];
    dev->rx_descs[i].status = 0;
  }

  e1000_write32(dev, E1000_REG_RDBAL, (uint32_t)dev->rx_descs_phys);
  e1000_write32(dev, E1000_REG_RDBAH, (uint32_t)(dev->rx_descs_phys >> 32));
  e1000_write32(dev, E1000_REG_RDLEN,
                (uint32_t)(sizeof(struct e1000_rx_desc) * E1000_RX_RING_SIZE));
  e1000_write32(dev, E1000_REG_RDH, 0);
  e1000_write32(dev, E1000_REG_RDT, E1000_RX_RING_SIZE - 1);
  dev->rx_tail = E1000_RX_RING_SIZE - 1;

  e1000_write32(dev, E1000_REG_RCTL,
                E1000_RCTL_EN | E1000_RCTL_BAM | E1000_RCTL_MPE |
                    E1000_RCTL_SECRC);
  return true;
}

static bool e1000_setup_tx(struct e1000_device *dev) {
  size_t i;

  dev->tx_descs = dma_alloc(sizeof(struct e1000_tx_desc) * E1000_TX_RING_SIZE,
                            &dev->tx_descs_phys);
  if (dev->tx_descs == NULL)
    return false;

  for (i = 0; i < E1000_TX_RING_SIZE; i++) {
    dev->tx_bufs[i] = dma_alloc(E1000_TX_BUF_SIZE, &dev->tx_bufs_phys[i]);
    if (dev->tx_bufs[i] == NULL)
      return false;
    dev->tx_descs[i].addr = dev->tx_bufs_phys[i];
    dev->tx_descs[i].cmd = 0;
    dev->tx_descs[i].status = E1000_TX_STATUS_DD;
  }

  e1000_write32(dev, E1000_REG_TDBAL, (uint32_t)dev->tx_descs_phys);
  e1000_write32(dev, E1000_REG_TDBAH, (uint32_t)(dev->tx_descs_phys >> 32));
  e1000_write32(dev, E1000_REG_TDLEN,
                (uint32_t)(sizeof(struct e1000_tx_desc) * E1000_TX_RING_SIZE));
  e1000_write32(dev, E1000_REG_TDH, 0);
  e1000_write32(dev, E1000_REG_TDT, 0);
  dev->tx_tail = 0;

  e1000_write32(dev, E1000_REG_TCTL,
                E1000_TCTL_EN | E1000_TCTL_PSP |
                    (0x10U << E1000_TCTL_CT_SHIFT) |
                    (0x40U << E1000_TCTL_COLD_SHIFT));
  return true;
}

static void e1000_irq(void *context) {
  struct e1000_device *dev = context;
  uint32_t icr;

  if (dev == NULL)
    return;

  icr = e1000_read32(dev, E1000_REG_ICR);
  if (icr == 0)
    return;

  if ((icr & E1000_ICR_RXT0) != 0)
    __atomic_add_fetch(&dev->rx_irq_count, 1, __ATOMIC_RELAXED);

  __atomic_store_n(&dev->irq_pending, true, __ATOMIC_RELEASE);
}

static void e1000_poll(struct net_device *netdev) {
  struct e1000_device *dev = netdev->private_data;
  uint16_t index;

  if (dev->msi_enabled && !dev->rx_irq_logged &&
      __atomic_load_n(&dev->rx_irq_count, __ATOMIC_ACQUIRE) > 0) {
    dev->rx_irq_logged = true;
    printk("atto: e1000 msi rx-irq=1 vector=%d\n", dev->irq_vector);
  }
  __atomic_store_n(&dev->irq_pending, false, __ATOMIC_RELEASE);

  for (;;) {
    index = (uint16_t)((dev->rx_tail + 1U) % E1000_RX_RING_SIZE);
    cpu_memory_barrier();
    if ((dev->rx_descs[index].status & E1000_RX_STATUS_DD) == 0)
      break;

    if ((dev->rx_descs[index].status & E1000_RX_STATUS_EOP) != 0 &&
        dev->rx_descs[index].errors == 0) {
      net_receive(netdev, dev->rx_bufs[index], dev->rx_descs[index].length);
    }

    dev->rx_descs[index].status = 0;
    dev->rx_tail = index;
    e1000_write32(dev, E1000_REG_RDT, dev->rx_tail);
  }
}

static int e1000_transmit(struct net_device *netdev, const void *frame,
                          size_t length) {
  struct e1000_device *dev = netdev->private_data;
  uint16_t index = dev->tx_tail;
  struct e1000_tx_desc *desc = &dev->tx_descs[index];
  uint32_t timeout = E1000_TIMEOUT;
  size_t send_length = length;

  if (length == 0 || length > E1000_TX_BUF_SIZE)
    return -1;
  if (send_length < 60)
    send_length = 60;

  /* Reclaim completed descriptors by waiting for this slot if needed. */
  while (timeout-- > 0) {
    cpu_memory_barrier();
    if ((desc->status & E1000_TX_STATUS_DD) != 0)
      break;
    cpu_relax();
  }
  if ((desc->status & E1000_TX_STATUS_DD) == 0)
    return -1;

  memcpy(dev->tx_bufs[index], frame, length);
  if (send_length > length)
    memset(dev->tx_bufs[index] + length, 0, send_length - length);
  desc->length = (uint16_t)send_length;
  desc->cmd = E1000_TX_CMD_EOP | E1000_TX_CMD_IFCS | E1000_TX_CMD_RS;
  desc->status = 0;
  cpu_memory_barrier();

  dev->tx_tail = (uint16_t)((index + 1U) % E1000_TX_RING_SIZE);
  e1000_write32(dev, E1000_REG_TDT, dev->tx_tail);

  timeout = E1000_TIMEOUT;
  while (timeout-- > 0) {
    cpu_memory_barrier();
    if ((desc->status & E1000_TX_STATUS_DD) != 0)
      break;
    cpu_relax();
  }

  if ((desc->status & E1000_TX_STATUS_DD) == 0)
    return -1;

  /* Do not poll RX here: transmit can be called from IPv6 Neighbor
   * Advertisement handling, and re-entering net_receive would recurse. */
  return 0;
}

static const struct net_ops e1000_ops = {
    .transmit = e1000_transmit,
    .poll = e1000_poll,
};

static const struct pci_device *e1000_find(void) {
  uint32_t count = pci_device_count();
  uint32_t i;

  for (i = 0; i < count; i++) {
    const struct pci_device *device = pci_get_device(i);

    if (device == NULL)
      continue;
    if (device->vendor_id != E1000_VENDOR_INTEL)
      continue;
    if (device->device_id == E1000_DEVICE_82540EM)
      return device;
  }

  return NULL;
}

bool e1000_init(void) {
  const struct pci_device *pci;
  struct e1000_device *dev = &e1000_state;
  size_t bar_size = 0;
  uint8_t mac[6];

  memset(dev, 0, sizeof(*dev));

  pci = e1000_find();
  if (pci == NULL)
    return false;

  dev->regs = pci_map_bar(pci, 0, &bar_size);
  if (dev->regs == NULL) {
    printk("atto: e1000 BAR0 unavailable\n");
    return false;
  }

  if (!pci_enable_memory(pci) || !pci_enable_bus_master(pci)) {
    printk("atto: e1000 pci enable failed\n");
    return false;
  }

  if (!e1000_reset(dev)) {
    printk("atto: e1000 reset failed\n");
    return false;
  }

  e1000_read_mac(dev, mac);
  memcpy(dev->netdev.mac, mac, NET_MAC_SIZE);
  dev->netdev.name[0] = 'e';
  dev->netdev.name[1] = 't';
  dev->netdev.name[2] = 'h';
  dev->netdev.name[3] = '1';
  dev->netdev.name[4] = '\0';
  dev->netdev.mtu = 1500;
  dev->netdev.ops = &e1000_ops;
  dev->netdev.private_data = dev;

  if (!e1000_setup_rx(dev) || !e1000_setup_tx(dev)) {
    printk("atto: e1000 ring setup failed\n");
    return false;
  }

  /* Program the receive address registers so hardware accepts our frames. */
  e1000_write32(dev, E1000_REG_RAL,
                (uint32_t)mac[0] | ((uint32_t)mac[1] << 8) |
                    ((uint32_t)mac[2] << 16) | ((uint32_t)mac[3] << 24));
  e1000_write32(dev, E1000_REG_RAH,
                (uint32_t)mac[4] | ((uint32_t)mac[5] << 8) | (1U << 31));

  /* Set link up. */
  e1000_write32(dev, E1000_REG_CTRL,
                e1000_read32(dev, E1000_REG_CTRL) | E1000_CTRL_SLU);

  /*
   * Prefer MSI for RX interrupts. The handler only acks/marks pending;
   * net_poll() drains packets in process context. Polling remains active
   * as a fallback when MSI is unavailable.
   */
  dev->irq_vector = -1;
  dev->msi_enabled = false;
  {
    int vector = irq_alloc(e1000_irq, dev);

    if (vector >= 0) {
      if (pci_msi_enable(pci, (uint8_t)vector)) {
        dev->irq_vector = vector;
        dev->msi_enabled = true;
        e1000_write32(dev, E1000_REG_IMC, 0xffffffffU);
        (void)e1000_read32(dev, E1000_REG_ICR);
        e1000_write32(dev, E1000_REG_IMS, E1000_IMS_RXT0);
      } else {
        irq_free(vector);
        printk("atto: e1000 msi unavailable, using polling\n");
      }
    }
  }

  if (!net_register(&dev->netdev)) {
    printk("atto: e1000 net_register failed\n");
    return false;
  }

  printk("atto: e1000 ready mac=%02x:%02x:%02x:%02x:%02x:%02x\n",
         (unsigned int)mac[0], (unsigned int)mac[1], (unsigned int)mac[2],
         (unsigned int)mac[3], (unsigned int)mac[4], (unsigned int)mac[5]);
  if (dev->msi_enabled)
    printk("atto: e1000 msi vector=%d\n", dev->irq_vector);
  return true;
}
