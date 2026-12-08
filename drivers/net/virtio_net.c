/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/cpu.h>
#include <atto/dma.h>
#include <atto/errno.h>
#include <atto/irq.h>
#include <atto/net.h>
#include <atto/pci.h>
#include <atto/phys.h>
#include <atto/printk.h>
#include <atto/slab.h>
#include <atto/spinlock.h>
#include <atto/string.h>
#include <atto/virtio_net.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define VIRTIO_VENDOR_ID 0x1af4
#define VIRTIO_DEVICE_NET_MODERN 0x1041
#define VIRTIO_DEVICE_NET_LEGACY 0x1000

#define VIRTIO_PCI_CAP_VENDOR 0x09
#define VIRTIO_PCI_CAP_COMMON 1
#define VIRTIO_PCI_CAP_NOTIFY 2
#define VIRTIO_PCI_CAP_ISR 3
#define VIRTIO_PCI_CAP_DEVICE 4

#define VIRTIO_STATUS_ACKNOWLEDGE 1
#define VIRTIO_STATUS_DRIVER 2
#define VIRTIO_STATUS_DRIVER_OK 4
#define VIRTIO_STATUS_FEATURES_OK 8
#define VIRTIO_STATUS_FAILED 128

#define VIRTIO_F_VERSION_1 ((uint64_t)1 << 32)
#define VIRTIO_NET_F_MAC (1u << 5)

#define VIRTQ_DESC_F_NEXT 1
#define VIRTQ_DESC_F_WRITE 2

#define VIRTIO_NET_HDR_LEN 12
#define VIRTIO_NET_QUEUE_RX 0
#define VIRTIO_NET_QUEUE_TX 1
#define VIRTIO_NET_QUEUE_SIZE 16
#define VIRTIO_NET_BUF_SIZE (NET_MAX_FRAME + VIRTIO_NET_HDR_LEN)

struct virtq_desc {
  uint64_t addr;
  uint32_t len;
  uint16_t flags;
  uint16_t next;
};

struct virtq_avail {
  uint16_t flags;
  uint16_t idx;
  uint16_t ring[VIRTIO_NET_QUEUE_SIZE];
};

struct virtq_used_elem {
  uint32_t id;
  uint32_t len;
};

struct virtq_used {
  uint16_t flags;
  uint16_t idx;
  struct virtq_used_elem ring[VIRTIO_NET_QUEUE_SIZE];
};

struct virtio_pci_common_cfg {
  volatile uint32_t device_feature_select;
  volatile uint32_t device_feature;
  volatile uint32_t driver_feature_select;
  volatile uint32_t driver_feature;
  volatile uint16_t msix_config;
  volatile uint16_t num_queues;
  volatile uint8_t device_status;
  volatile uint8_t config_generation;
  volatile uint16_t queue_select;
  volatile uint16_t queue_size;
  volatile uint16_t queue_msix_vector;
  volatile uint16_t queue_enable;
  volatile uint16_t queue_notify_off;
  volatile uint64_t queue_desc;
  volatile uint64_t queue_avail;
  volatile uint64_t queue_used;
};

struct virtio_net_config {
  uint8_t mac[6];
  uint16_t status;
};

struct virtio_queue {
  struct virtq_desc *desc;
  struct virtq_avail *avail;
  struct virtq_used *used;
  uint64_t desc_phys;
  uint64_t avail_phys;
  uint64_t used_phys;
  uint8_t *buffers[VIRTIO_NET_QUEUE_SIZE];
  uint64_t buffer_phys[VIRTIO_NET_QUEUE_SIZE];
  uint16_t size;
  uint16_t last_used;
  uint16_t next_avail;
  uint16_t notify_off;
};

struct virtio_net {
  const struct pci_device *pci;
  volatile struct virtio_pci_common_cfg *common;
  volatile uint8_t *notify_base;
  uint32_t notify_off_multiplier;
  volatile uint8_t *isr;
  volatile struct virtio_net_config *device_cfg;
  struct virtio_queue rx;
  struct virtio_queue tx;
  bool tx_inflight[VIRTIO_NET_QUEUE_SIZE];
  struct net_device netdev;
  /*
   * MSI-X state. The interrupt handler only acknowledges the device and
   * marks RX pending; packet processing stays in net_poll()/process context
   * so the non-reentrant network stack and socket wait queues are not
   * touched from IRQ context.
   */
  bool msi_enabled;
  int irq_vector;
  volatile bool irq_pending;
  volatile uint64_t rx_irq_count;
  bool rx_irq_logged;
};

static struct virtio_net *virtio_net_device;
static bool virtio_net_rx_seen;

static uint16_t virtio_read16(volatile const uint16_t *value) {
  return *value;
}

static uint32_t virtio_read32(volatile const uint32_t *value) {
  return *value;
}

static uint8_t virtio_read8(volatile const uint8_t *value) {
  return *value;
}

static void virtio_write8(volatile uint8_t *value, uint8_t data) {
  *value = data;
}

static void virtio_write16(volatile uint16_t *value, uint16_t data) {
  *value = data;
}

static void virtio_write32(volatile uint32_t *value, uint32_t data) {
  *value = data;
}

static void virtio_write64(volatile uint64_t *value, uint64_t data) {
  *value = data;
}

static uint8_t pci_read8(const struct pci_device *device, uint8_t offset) {
  uint32_t value = pci_config_read32(device->bus, device->slot,
                                     device->function, (uint8_t)(offset & ~3u));
  return (uint8_t)(value >> ((offset & 3u) * 8u));
}

static uint16_t pci_read16(const struct pci_device *device, uint8_t offset) {
  uint32_t value = pci_config_read32(device->bus, device->slot,
                                     device->function, (uint8_t)(offset & ~3u));
  return (uint16_t)(value >> ((offset & 2u) * 8u));
}

static uint32_t pci_read32(const struct pci_device *device, uint8_t offset) {
  return pci_config_read32(device->bus, device->slot, device->function, offset);
}

static bool virtio_find_cap(const struct pci_device *device, uint8_t cfg_type,
                            uint8_t *bar, uint32_t *offset, uint32_t *length,
                            uint32_t *notify_mul) {
  uint16_t status;
  uint8_t pointer;

  status = pci_read16(device, 0x06);
  if ((status & (1u << 4)) == 0)
    return false;

  pointer = (uint8_t)(pci_read8(device, 0x34) & 0xfc);
  for (int depth = 0; depth < 64 && pointer != 0; depth++) {
    uint8_t id = pci_read8(device, pointer);
    uint8_t next = (uint8_t)(pci_read8(device, (uint8_t)(pointer + 1)) & 0xfc);

    if (id == VIRTIO_PCI_CAP_VENDOR) {
      uint8_t type = pci_read8(device, (uint8_t)(pointer + 3));
      uint8_t cap_bar = pci_read8(device, (uint8_t)(pointer + 4));
      uint32_t cap_offset = pci_read32(device, (uint8_t)(pointer + 8));
      uint32_t cap_length = pci_read32(device, (uint8_t)(pointer + 12));

      if (type == cfg_type) {
        if (bar != NULL)
          *bar = cap_bar;
        if (offset != NULL)
          *offset = cap_offset;
        if (length != NULL)
          *length = cap_length;
        if (notify_mul != NULL) {
          uint8_t cap_len = pci_read8(device, (uint8_t)(pointer + 2));

          if (cap_len >= 20)
            *notify_mul = pci_read32(device, (uint8_t)(pointer + 16));
          else
            *notify_mul = 0;
        }
        return true;
      }
    }

    pointer = next;
  }

  return false;
}

static void virtio_set_status(struct virtio_net *dev, uint8_t status) {
  virtio_write8(&dev->common->device_status, status);
}

static uint8_t virtio_get_status(struct virtio_net *dev) {
  return virtio_read8(&dev->common->device_status);
}

static void virtio_reset(struct virtio_net *dev) {
  virtio_set_status(dev, 0);
  cpu_memory_barrier();
}

static uint64_t virtio_read_device_features(struct virtio_net *dev) {
  uint32_t lo;
  uint32_t hi;

  virtio_write32(&dev->common->device_feature_select, 0);
  cpu_memory_barrier();
  lo = virtio_read32(&dev->common->device_feature);
  virtio_write32(&dev->common->device_feature_select, 1);
  cpu_memory_barrier();
  hi = virtio_read32(&dev->common->device_feature);
  return ((uint64_t)hi << 32) | lo;
}

static void virtio_write_driver_features(struct virtio_net *dev,
                                         uint64_t features) {
  virtio_write32(&dev->common->driver_feature_select, 0);
  virtio_write32(&dev->common->driver_feature, (uint32_t)features);
  virtio_write32(&dev->common->driver_feature_select, 1);
  virtio_write32(&dev->common->driver_feature, (uint32_t)(features >> 32));
}

static void virtio_notify(struct virtio_net *dev, uint16_t queue_index) {
  volatile uint16_t *notify;
  uint16_t off;

  if (queue_index == VIRTIO_NET_QUEUE_RX)
    off = dev->rx.notify_off;
  else
    off = dev->tx.notify_off;

  notify = (volatile uint16_t *)(dev->notify_base +
                                 (uint64_t)off * dev->notify_off_multiplier);
  cpu_memory_barrier();
  virtio_write16(notify, queue_index);
}

static void virtio_free_queue(struct virtio_queue *queue) {
  uint16_t index;

  for (index = 0; index < VIRTIO_NET_QUEUE_SIZE; index++) {
    if (queue->buffers[index] != NULL) {
      dma_free(queue->buffers[index], VIRTIO_NET_BUF_SIZE);
      queue->buffers[index] = NULL;
    }
  }

  if (queue->desc != NULL)
    dma_free(queue->desc, (size_t)queue->size * sizeof(struct virtq_desc));
  if (queue->avail != NULL)
    dma_free(queue->avail, sizeof(struct virtq_avail) + sizeof(uint16_t));
  if (queue->used != NULL)
    dma_free(queue->used,
             sizeof(struct virtq_used) + sizeof(struct virtq_used_elem));
  queue->desc = NULL;
  queue->avail = NULL;
  queue->used = NULL;
}

static bool virtio_setup_queue(struct virtio_net *dev, uint16_t index,
                               struct virtio_queue *queue) {
  size_t desc_size;
  size_t avail_size;
  size_t used_size;
  uint16_t queue_size;
  uint16_t i;

  virtio_write16(&dev->common->queue_select, index);
  cpu_memory_barrier();
  queue_size = virtio_read16(&dev->common->queue_size);
  if (queue_size == 0)
    return false;
  if (queue_size > VIRTIO_NET_QUEUE_SIZE)
    queue_size = VIRTIO_NET_QUEUE_SIZE;

  memset(queue, 0, sizeof(*queue));
  queue->size = queue_size;
  virtio_write16(&dev->common->queue_size, queue_size);
  queue->notify_off = virtio_read16(&dev->common->queue_notify_off);

  desc_size = (size_t)queue_size * sizeof(struct virtq_desc);
  avail_size = sizeof(uint16_t) * 2 + sizeof(uint16_t) * queue_size;
  used_size =
      sizeof(uint16_t) * 2 + sizeof(struct virtq_used_elem) * queue_size;

  queue->desc = dma_alloc(desc_size, &queue->desc_phys);
  queue->avail = dma_alloc(avail_size, &queue->avail_phys);
  queue->used = dma_alloc(used_size, &queue->used_phys);
  if (queue->desc == NULL || queue->avail == NULL || queue->used == NULL) {
    virtio_free_queue(queue);
    return false;
  }

  for (i = 0; i < queue_size; i++) {
    queue->buffers[i] = dma_alloc(VIRTIO_NET_BUF_SIZE, &queue->buffer_phys[i]);
    if (queue->buffers[i] == NULL) {
      virtio_free_queue(queue);
      return false;
    }
  }

  virtio_write64(&dev->common->queue_desc, queue->desc_phys);
  virtio_write64(&dev->common->queue_avail, queue->avail_phys);
  virtio_write64(&dev->common->queue_used, queue->used_phys);
  virtio_write16(&dev->common->queue_msix_vector, 0xffff);
  return true;
}

static void virtio_rx_refill(struct virtio_net *dev) {
  struct virtio_queue *rx = &dev->rx;
  uint16_t i;

  for (i = 0; i < rx->size; i++) {
    struct virtq_desc *desc = &rx->desc[i];

    desc->addr = rx->buffer_phys[i];
    desc->len = VIRTIO_NET_BUF_SIZE;
    desc->flags = VIRTQ_DESC_F_WRITE;
    desc->next = 0;
    rx->avail->ring[i] = i;
  }

  cpu_memory_barrier();
  rx->avail->idx = rx->size;
  rx->next_avail = 0;
  rx->last_used = 0;
  cpu_memory_barrier();
  virtio_notify(dev, VIRTIO_NET_QUEUE_RX);
}

static void virtio_net_poll_rx(struct virtio_net *dev) {
  struct virtio_queue *rx = &dev->rx;

  cpu_memory_barrier();
  while (rx->last_used != rx->used->idx) {
    struct virtq_used_elem *used = &rx->used->ring[rx->last_used % rx->size];
    uint32_t id = used->id;
    uint32_t len = used->len;

    if (id < rx->size && len > VIRTIO_NET_HDR_LEN) {
      uint8_t *frame = rx->buffers[id] + VIRTIO_NET_HDR_LEN;
      size_t frame_len = (size_t)len - VIRTIO_NET_HDR_LEN;

      if (!virtio_net_rx_seen) {
        virtio_net_rx_seen = true;
        printk("atto: virtio-net rx frame\n");
      }
      if (frame_len <= NET_MAX_FRAME)
        net_receive(&dev->netdev, frame, frame_len);
    }

    /* Repost the buffer. */
    rx->desc[id].addr = rx->buffer_phys[id];
    rx->desc[id].len = VIRTIO_NET_BUF_SIZE;
    rx->desc[id].flags = VIRTQ_DESC_F_WRITE;
    rx->desc[id].next = 0;
    rx->avail->ring[rx->avail->idx % rx->size] = (uint16_t)id;
    cpu_memory_barrier();
    rx->avail->idx++;
    cpu_memory_barrier();
    virtio_notify(dev, VIRTIO_NET_QUEUE_RX);

    rx->last_used++;
  }
}

static void virtio_net_poll_tx(struct virtio_net *dev) {
  struct virtio_queue *tx = &dev->tx;

  cpu_memory_barrier();
  while (tx->last_used != tx->used->idx) {
    struct virtq_used_elem *used = &tx->used->ring[tx->last_used % tx->size];
    uint32_t id = used->id;

    if (id < tx->size)
      dev->tx_inflight[id] = false;
    tx->last_used++;
  }
}

static void virtio_net_irq(void *context) {
  struct virtio_net *dev = context;

  if (dev == NULL)
    return;

  /* Acknowledge the virtio interrupt cause (ISR is read-to-clear). */
  if (dev->isr != NULL)
    (void)virtio_read8(dev->isr);

  __atomic_add_fetch(&dev->rx_irq_count, 1, __ATOMIC_RELAXED);
  __atomic_store_n(&dev->irq_pending, true, __ATOMIC_RELEASE);
}

static int virtio_net_transmit(struct net_device *device, const void *frame,
                               size_t length) {
  struct virtio_net *dev = device->private_data;
  struct virtio_queue *tx;
  uint16_t slot;
  struct virtq_desc *desc;
  uint8_t *buffer;

  if (dev == NULL || frame == NULL || length > NET_MAX_FRAME)
    return -EINVAL;

  tx = &dev->tx;
  virtio_net_poll_tx(dev);

  for (slot = 0; slot < tx->size; slot++) {
    if (!dev->tx_inflight[slot])
      break;
  }
  if (slot >= tx->size)
    return -EAGAIN;

  buffer = tx->buffers[slot];
  memset(buffer, 0, VIRTIO_NET_HDR_LEN);
  memcpy(buffer + VIRTIO_NET_HDR_LEN, frame, length);

  desc = &tx->desc[slot];
  desc->addr = tx->buffer_phys[slot];
  desc->len = (uint32_t)(VIRTIO_NET_HDR_LEN + length);
  desc->flags = 0;
  desc->next = 0;

  dev->tx_inflight[slot] = true;
  tx->avail->ring[tx->avail->idx % tx->size] = slot;
  cpu_memory_barrier();
  tx->avail->idx++;
  cpu_memory_barrier();
  virtio_notify(dev, VIRTIO_NET_QUEUE_TX);
  virtio_net_poll_tx(dev);
  return 0;
}

static void virtio_net_poll(struct net_device *device) {
  struct virtio_net *dev = device->private_data;

  if (dev == NULL)
    return;

  if (dev->isr != NULL)
    (void)virtio_read8(dev->isr);

  if (dev->msi_enabled && !dev->rx_irq_logged &&
      __atomic_load_n(&dev->rx_irq_count, __ATOMIC_ACQUIRE) > 0) {
    dev->rx_irq_logged = true;
    printk("atto: virtio-net msix rx-irq=1 vector=%d\n", dev->irq_vector);
  }

  __atomic_store_n(&dev->irq_pending, false, __ATOMIC_RELEASE);
  virtio_net_poll_tx(dev);
  virtio_net_poll_rx(dev);
}

static const struct net_ops virtio_net_ops = {
    .transmit = virtio_net_transmit,
    .poll = virtio_net_poll,
};

static bool virtio_net_probe_device(const struct pci_device *pci) {
  struct virtio_net *dev;
  uint8_t common_bar = 0;
  uint8_t notify_bar = 0;
  uint8_t device_bar = 0;
  uint8_t isr_bar = 0;
  uint32_t common_off = 0;
  uint32_t notify_off = 0;
  uint32_t device_off = 0;
  uint32_t isr_off = 0;
  uint32_t notify_mul = 0;
  void *bars[6] = {0};
  bool has_isr = false;
  uint64_t features;
  uint64_t accepted;
  uint8_t status;

  if (pci->vendor_id != VIRTIO_VENDOR_ID)
    return false;
  if (pci->device_id != VIRTIO_DEVICE_NET_MODERN &&
      pci->device_id != VIRTIO_DEVICE_NET_LEGACY)
    return false;

  if (!virtio_find_cap(pci, VIRTIO_PCI_CAP_COMMON, &common_bar, &common_off,
                       NULL, NULL) ||
      !virtio_find_cap(pci, VIRTIO_PCI_CAP_NOTIFY, &notify_bar, &notify_off,
                       NULL, &notify_mul) ||
      !virtio_find_cap(pci, VIRTIO_PCI_CAP_DEVICE, &device_bar, &device_off,
                       NULL, NULL)) {
    printk("atto: virtio-net: missing modern PCI capabilities\n");
    return false;
  }

  if (common_bar >= 6 || notify_bar >= 6 || device_bar >= 6) {
    printk("atto: virtio-net: invalid PCI BAR index\n");
    return false;
  }
  if (virtio_find_cap(pci, VIRTIO_PCI_CAP_ISR, &isr_bar, &isr_off, NULL,
                      NULL) &&
      isr_bar < 6)
    has_isr = isr_off != 0;

  if (!pci_enable_memory(pci) || !pci_enable_bus_master(pci))
    return false;

  bars[common_bar] = pci_map_bar(pci, common_bar, NULL);
  bars[notify_bar] = pci_map_bar(pci, notify_bar, NULL);
  bars[device_bar] = pci_map_bar(pci, device_bar, NULL);
  if (has_isr)
    bars[isr_bar] = pci_map_bar(pci, isr_bar, NULL);

  if (bars[common_bar] == NULL || bars[notify_bar] == NULL ||
      bars[device_bar] == NULL)
    return false;
  if (has_isr && bars[isr_bar] == NULL) {
    /* ISR is optional; continue without it. */
  }

  dev = kmalloc(sizeof(*dev));
  if (dev == NULL)
    return false;
  memset(dev, 0, sizeof(*dev));

  dev->pci = pci;
  dev->common =
      (volatile struct virtio_pci_common_cfg *)((uint8_t *)bars[common_bar] +
                                                common_off);
  dev->notify_base = (volatile uint8_t *)bars[notify_bar] + notify_off;
  dev->notify_off_multiplier = notify_mul;
  dev->device_cfg =
      (volatile struct virtio_net_config *)((uint8_t *)bars[device_bar] +
                                            device_off);
  if (has_isr && bars[isr_bar] != NULL)
    dev->isr = (volatile uint8_t *)bars[isr_bar] + isr_off;

  virtio_reset(dev);
  virtio_set_status(dev, VIRTIO_STATUS_ACKNOWLEDGE);
  virtio_set_status(dev,
                    (uint8_t)(virtio_get_status(dev) | VIRTIO_STATUS_DRIVER));

  features = virtio_read_device_features(dev);
  accepted = VIRTIO_F_VERSION_1;
  if ((features & VIRTIO_NET_F_MAC) != 0)
    accepted |= VIRTIO_NET_F_MAC;
  if ((features & accepted) != accepted) {
    printk("atto: virtio-net: missing required features\n");
    virtio_set_status(dev, VIRTIO_STATUS_FAILED);
    kfree(dev);
    return false;
  }

  virtio_write_driver_features(dev, accepted);
  cpu_memory_barrier();
  virtio_set_status(
      dev, (uint8_t)(virtio_get_status(dev) | VIRTIO_STATUS_FEATURES_OK));
  cpu_memory_barrier();
  status = virtio_get_status(dev);
  if ((status & VIRTIO_STATUS_FEATURES_OK) == 0) {
    printk("atto: virtio-net: FEATURES_OK rejected\n");
    virtio_set_status(dev, VIRTIO_STATUS_FAILED);
    kfree(dev);
    return false;
  }

  if (!virtio_setup_queue(dev, VIRTIO_NET_QUEUE_RX, &dev->rx) ||
      !virtio_setup_queue(dev, VIRTIO_NET_QUEUE_TX, &dev->tx)) {
    printk("virtio-net: queue setup failed\n");
    virtio_free_queue(&dev->rx);
    virtio_free_queue(&dev->tx);
    virtio_set_status(dev, VIRTIO_STATUS_FAILED);
    kfree(dev);
    return false;
  }

  memset(dev->netdev.name, 0, sizeof(dev->netdev.name));
  dev->netdev.name[0] = 'e';
  dev->netdev.name[1] = 't';
  dev->netdev.name[2] = 'h';
  dev->netdev.name[3] = '0';
  dev->netdev.name[4] = '\0';
  dev->netdev.mtu = NET_MAX_PAYLOAD;
  dev->netdev.ops = &virtio_net_ops;
  dev->netdev.private_data = dev;

  if ((accepted & VIRTIO_NET_F_MAC) != 0) {
    unsigned int i;

    for (i = 0; i < NET_MAC_SIZE; i++)
      dev->netdev.mac[i] = virtio_read8(&dev->device_cfg->mac[i]);
  }

  /*
   * Prefer MSI-X for RX notifications. The handler only acknowledges the
   * device and marks RX pending; net_poll() drains packets in process
   * context. Polling remains active as a fallback.
   */
  dev->irq_vector = -1;
  dev->msi_enabled = false;
  {
    int vector = irq_alloc(virtio_net_irq, dev);

    if (vector >= 0) {
      if (pci_msi_enable(pci, (uint8_t)vector)) {
        dev->irq_vector = vector;
        dev->msi_enabled = true;
      } else {
        irq_free(vector);
      }
    }
  }

  virtio_write16(&dev->common->queue_select, VIRTIO_NET_QUEUE_RX);
  virtio_write16(&dev->common->queue_msix_vector,
                 dev->msi_enabled ? 0 : 0xffff);
  if (dev->msi_enabled) {
    uint16_t v = virtio_read16(&dev->common->queue_msix_vector);
    if (v == 0xffff) {
      dev->msi_enabled = false;
      printk("atto: virtio-net msix unavailable, using polling\n");
      irq_free(dev->irq_vector);
      dev->irq_vector = -1;
    }
  }
  virtio_write16(&dev->common->queue_enable, 1);
  virtio_write16(&dev->common->queue_select, VIRTIO_NET_QUEUE_TX);
  virtio_write16(&dev->common->queue_msix_vector, 0xffff);
  virtio_write16(&dev->common->queue_enable, 1);
  virtio_rx_refill(dev);

  if (dev->msi_enabled)
    printk("atto: virtio-net msix vector=%d\n", dev->irq_vector);

  virtio_set_status(
      dev, (uint8_t)(virtio_get_status(dev) | VIRTIO_STATUS_DRIVER_OK));

  if (!net_register(&dev->netdev)) {
    printk("virtio-net: net_register failed\n");
    virtio_set_status(dev, VIRTIO_STATUS_FAILED);
    virtio_free_queue(&dev->rx);
    virtio_free_queue(&dev->tx);
    kfree(dev);
    return false;
  }

  virtio_net_device = dev;
  printk("atto: virtio-net ready mac=%02x:%02x:%02x:%02x:%02x:%02x\n",
         (unsigned int)dev->netdev.mac[0], (unsigned int)dev->netdev.mac[1],
         (unsigned int)dev->netdev.mac[2], (unsigned int)dev->netdev.mac[3],
         (unsigned int)dev->netdev.mac[4], (unsigned int)dev->netdev.mac[5]);
  return true;
}

bool virtio_net_init(void) {
  uint32_t count;
  uint32_t index;

  if (virtio_net_device != NULL)
    return true;

  count = pci_device_count();
  for (index = 0; index < count; index++) {
    const struct pci_device *pci = pci_get_device(index);

    if (pci == NULL)
      continue;
    if (pci->class_code != 0x02 || pci->subclass != 0x00)
      continue;
    if (virtio_net_probe_device(pci))
      return true;
  }

  printk("atto: virtio-net not found\n");
  return false;
}
