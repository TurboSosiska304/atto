/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/boot.h>
#include <atto/cpu.h>
#include <atto/dma.h>
#include <atto/errno.h>
#include <atto/fb.h>
#include <atto/paging.h>
#include <atto/pci.h>
#include <atto/phys.h>
#include <atto/printk.h>
#include <atto/slab.h>
#include <atto/string.h>
#include <atto/vfs.h>
#include <atto/virtio_gpu.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define VIRTIO_VENDOR_ID 0x1af4
#define VIRTIO_DEVICE_GPU_MODERN 0x1050
#define VIRTIO_DEVICE_GPU_LEGACY 0x1010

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

#define VIRTQ_DESC_F_NEXT 1
#define VIRTQ_DESC_F_WRITE 2

#define VIRTIO_GPU_QUEUE_CONTROL 0
#define VIRTIO_GPU_QUEUE_CURSOR 1
#define VIRTIO_GPU_QUEUE_SIZE 16

#define VIRTIO_GPU_MAX_SCANOUTS 16

#define VIRTIO_GPU_CMD_GET_DISPLAY_INFO 0x0100
#define VIRTIO_GPU_CMD_RESOURCE_CREATE_2D 0x0101
#define VIRTIO_GPU_CMD_SET_SCANOUT 0x0103
#define VIRTIO_GPU_CMD_RESOURCE_FLUSH 0x0104
#define VIRTIO_GPU_CMD_TRANSFER_TO_HOST_2D 0x0105
#define VIRTIO_GPU_CMD_RESOURCE_ATTACH_BACKING 0x0106
#define VIRTIO_GPU_CMD_UPDATE_CURSOR 0x0300
#define VIRTIO_GPU_CMD_MOVE_CURSOR 0x0301

#define VIRTIO_GPU_RESP_OK_NODATA 0x1100
#define VIRTIO_GPU_RESP_OK_DISPLAY_INFO 0x1101

#define VIRTIO_GPU_FORMAT_B8G8R8A8_UNORM 1
#define VIRTIO_GPU_FORMAT_B8G8R8X8_UNORM 2

#define VIRTIO_GPU_CURSOR_W 64
#define VIRTIO_GPU_CURSOR_H 64

struct virtq_desc {
  uint64_t addr;
  uint32_t len;
  uint16_t flags;
  uint16_t next;
};

struct virtq_avail {
  uint16_t flags;
  uint16_t idx;
  uint16_t ring[VIRTIO_GPU_QUEUE_SIZE];
};

struct virtq_used_elem {
  uint32_t id;
  uint32_t len;
};

struct virtq_used {
  uint16_t flags;
  uint16_t idx;
  struct virtq_used_elem ring[VIRTIO_GPU_QUEUE_SIZE];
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

struct virtio_gpu_ctrl_hdr {
  uint32_t type;
  uint32_t flags;
  uint64_t fence_id;
  uint32_t ctx_id;
  uint32_t padding;
};

struct virtio_gpu_rect {
  uint32_t x;
  uint32_t y;
  uint32_t width;
  uint32_t height;
};

struct virtio_gpu_display_one {
  struct virtio_gpu_rect rect;
  uint32_t enabled;
  uint32_t flags;
};

struct virtio_gpu_resp_display_info {
  struct virtio_gpu_ctrl_hdr hdr;
  struct virtio_gpu_display_one pmodes[VIRTIO_GPU_MAX_SCANOUTS];
};

struct virtio_gpu_resource_create_2d {
  struct virtio_gpu_ctrl_hdr hdr;
  uint32_t resource_id;
  uint32_t format;
  uint32_t width;
  uint32_t height;
};

struct virtio_gpu_set_scanout {
  struct virtio_gpu_ctrl_hdr hdr;
  struct virtio_gpu_rect rect;
  uint32_t scanout_id;
  uint32_t resource_id;
};

struct virtio_gpu_resource_flush {
  struct virtio_gpu_ctrl_hdr hdr;
  struct virtio_gpu_rect rect;
  uint32_t resource_id;
  uint32_t padding;
};

struct virtio_gpu_transfer_to_host_2d {
  struct virtio_gpu_ctrl_hdr hdr;
  struct virtio_gpu_rect rect;
  uint64_t offset;
  uint32_t resource_id;
  uint32_t padding;
};

struct virtio_gpu_resource_attach_backing {
  struct virtio_gpu_ctrl_hdr hdr;
  uint32_t resource_id;
  uint32_t nr_entries;
};

struct virtio_gpu_mem_entry {
  uint64_t addr;
  uint32_t length;
  uint32_t padding;
};

struct virtio_gpu_cursor_pos {
  uint32_t scanout_id;
  uint32_t x;
  uint32_t y;
  uint32_t padding;
};

struct virtio_gpu_update_cursor {
  struct virtio_gpu_ctrl_hdr hdr;
  struct virtio_gpu_cursor_pos pos;
  uint32_t resource_id;
  uint32_t hot_x;
  uint32_t hot_y;
  uint32_t padding;
};

struct virtio_queue {
  struct virtq_desc *desc;
  struct virtq_avail *avail;
  struct virtq_used *used;
  uint64_t desc_phys;
  uint64_t avail_phys;
  uint64_t used_phys;
  uint16_t size;
  uint16_t last_used;
  uint16_t next_avail;
  uint16_t notify_off;
};

#define VIRTIO_GPU_MAX_DUMBS 16

struct virtio_gpu_dumb {
  bool used;
  uint32_t handle;
  uint32_t width;
  uint32_t height;
  uint32_t pitch;
  uint32_t size;
  uint32_t format;
  void *addr;
  uint64_t phys;
  size_t alloc_size;
  uint32_t resource_id;
  bool attached;
};

struct virtio_gpu {
  const struct pci_device *pci;
  volatile struct virtio_pci_common_cfg *common;
  volatile uint8_t *notify_base;
  uint32_t notify_off_multiplier;
  struct virtio_queue controlq;
  struct virtio_queue cursorq;
  uint8_t *req;
  uint8_t *resp;
  uint64_t req_phys;
  uint64_t resp_phys;
  uint32_t width;
  uint32_t height;
  uint32_t pitch;
  uint32_t *scanout;
  uint64_t scanout_phys;
  size_t scanout_size;
  uint32_t *cursor;
  uint64_t cursor_phys;
  size_t cursor_size;
  uint32_t next_resource_id;
  uint32_t scanout_resource_id;
  struct virtio_gpu_dumb dumbs[VIRTIO_GPU_MAX_DUMBS];
};

static struct virtio_gpu *virtio_gpu_device;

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

static void virtio_set_status(struct virtio_gpu *dev, uint8_t status) {
  virtio_write8(&dev->common->device_status, status);
}

static uint8_t virtio_get_status(struct virtio_gpu *dev) {
  return virtio_read8(&dev->common->device_status);
}

static void virtio_reset(struct virtio_gpu *dev) {
  virtio_set_status(dev, 0);
  cpu_memory_barrier();
}

static uint64_t virtio_read_device_features(struct virtio_gpu *dev) {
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

static void virtio_write_driver_features(struct virtio_gpu *dev,
                                         uint64_t features) {
  virtio_write32(&dev->common->driver_feature_select, 0);
  virtio_write32(&dev->common->driver_feature, (uint32_t)features);
  virtio_write32(&dev->common->driver_feature_select, 1);
  virtio_write32(&dev->common->driver_feature, (uint32_t)(features >> 32));
}

static void virtio_notify(struct virtio_gpu *dev, struct virtio_queue *queue,
                          uint16_t queue_index) {
  volatile uint16_t *notify;

  notify =
      (volatile uint16_t *)(dev->notify_base + (uint64_t)queue->notify_off *
                                                   dev->notify_off_multiplier);
  cpu_memory_barrier();
  virtio_write16(notify, queue_index);
}

static void virtio_free_queue(struct virtio_queue *queue) {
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

static bool virtio_setup_queue(struct virtio_gpu *dev, uint16_t index,
                               struct virtio_queue *queue) {
  size_t desc_size;
  size_t avail_size;
  size_t used_size;
  uint16_t queue_size;

  virtio_write16(&dev->common->queue_select, index);
  cpu_memory_barrier();
  queue_size = virtio_read16(&dev->common->queue_size);
  if (queue_size == 0)
    return false;
  if (queue_size > VIRTIO_GPU_QUEUE_SIZE)
    queue_size = VIRTIO_GPU_QUEUE_SIZE;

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

  virtio_write64(&dev->common->queue_desc, queue->desc_phys);
  virtio_write64(&dev->common->queue_avail, queue->avail_phys);
  virtio_write64(&dev->common->queue_used, queue->used_phys);
  virtio_write16(&dev->common->queue_msix_vector, 0xffff);
  virtio_write16(&dev->common->queue_enable, 1);
  return true;
}

static bool virtio_gpu_wait_used(struct virtio_gpu *dev,
                                 struct virtio_queue *queue, uint16_t cookie) {
  uint32_t spins = 5000000;

  (void)dev;
  while (spins-- != 0) {
    cpu_memory_barrier();
    if (queue->last_used != queue->used->idx) {
      struct virtq_used_elem *used =
          &queue->used->ring[queue->last_used % queue->size];

      queue->last_used++;
      return used->id == cookie;
    }
    cpu_relax();
  }

  return false;
}

static bool virtio_gpu_submit(struct virtio_gpu *dev,
                              struct virtio_queue *queue, uint16_t queue_index,
                              const void *req, size_t req_len, void *resp,
                              size_t resp_len) {
  uint16_t head;
  uint16_t resp_desc;

  if (req_len == 0 || resp_len == 0 || req_len > 4096 || resp_len > 4096)
    return false;
  if (queue->size < 2)
    return false;

  memcpy(dev->req, req, req_len);
  memset(dev->resp, 0, resp_len);

  head = (uint16_t)(queue->next_avail % queue->size);
  resp_desc = (uint16_t)((head + 1) % queue->size);
  queue->next_avail = (uint16_t)(queue->next_avail + 2);

  queue->desc[head].addr = dev->req_phys;
  queue->desc[head].len = (uint32_t)req_len;
  queue->desc[head].flags = VIRTQ_DESC_F_NEXT;
  queue->desc[head].next = resp_desc;

  queue->desc[resp_desc].addr = dev->resp_phys;
  queue->desc[resp_desc].len = (uint32_t)resp_len;
  queue->desc[resp_desc].flags = VIRTQ_DESC_F_WRITE;
  queue->desc[resp_desc].next = 0;

  queue->avail->ring[queue->avail->idx % queue->size] = head;
  cpu_memory_barrier();
  queue->avail->idx++;
  cpu_memory_barrier();

  virtio_notify(dev, queue, queue_index);

  if (!virtio_gpu_wait_used(dev, queue, head)) {
    printk("atto: virtio-gpu: command timeout type=0x%x\n",
           (unsigned int)((const struct virtio_gpu_ctrl_hdr *)req)->type);
    return false;
  }

  memcpy(resp, dev->resp, resp_len);
  return true;
}

static bool virtio_gpu_cmd(struct virtio_gpu *dev, const void *req,
                           size_t req_len, void *resp, size_t resp_len,
                           uint32_t expected_type) {
  const struct virtio_gpu_ctrl_hdr *hdr = resp;

  if (!virtio_gpu_submit(dev, &dev->controlq, VIRTIO_GPU_QUEUE_CONTROL, req,
                         req_len, resp, resp_len))
    return false;

  if (hdr->type != expected_type) {
    printk("atto: virtio-gpu: bad response 0x%x expected 0x%x\n",
           (unsigned int)hdr->type, (unsigned int)expected_type);
    return false;
  }

  return true;
}

static bool virtio_gpu_get_display_info(struct virtio_gpu *dev, uint32_t *width,
                                        uint32_t *height) {
  struct virtio_gpu_ctrl_hdr req;
  struct virtio_gpu_resp_display_info resp;
  uint32_t i;

  memset(&req, 0, sizeof(req));
  req.type = VIRTIO_GPU_CMD_GET_DISPLAY_INFO;

  if (!virtio_gpu_cmd(dev, &req, sizeof(req), &resp, sizeof(resp),
                      VIRTIO_GPU_RESP_OK_DISPLAY_INFO))
    return false;

  printk("atto: virtio-gpu: display info ok\n");
  for (i = 0; i < VIRTIO_GPU_MAX_SCANOUTS; i++) {
    if (resp.pmodes[i].enabled != 0 && resp.pmodes[i].rect.width != 0 &&
        resp.pmodes[i].rect.height != 0) {
      *width = resp.pmodes[i].rect.width;
      *height = resp.pmodes[i].rect.height;
      printk("atto: virtio-gpu: display %u %ux%u\n", (unsigned int)i,
             (unsigned int)*width, (unsigned int)*height);
      return true;
    }
  }

  printk("atto: virtio-gpu: no enabled scanout reported\n");
  return false;
}

static bool virtio_gpu_create_2d(struct virtio_gpu *dev, uint32_t resource_id,
                                 uint32_t format, uint32_t width,
                                 uint32_t height) {
  struct virtio_gpu_resource_create_2d req;
  struct virtio_gpu_ctrl_hdr resp;

  memset(&req, 0, sizeof(req));
  req.hdr.type = VIRTIO_GPU_CMD_RESOURCE_CREATE_2D;
  req.resource_id = resource_id;
  req.format = format;
  req.width = width;
  req.height = height;

  return virtio_gpu_cmd(dev, &req, sizeof(req), &resp, sizeof(resp),
                        VIRTIO_GPU_RESP_OK_NODATA);
}

static bool virtio_gpu_attach_backing(struct virtio_gpu *dev,
                                      uint32_t resource_id, uint64_t addr,
                                      uint32_t length) {
  struct {
    struct virtio_gpu_resource_attach_backing req;
    struct virtio_gpu_mem_entry entry;
  } msg;
  struct virtio_gpu_ctrl_hdr resp;

  memset(&msg, 0, sizeof(msg));
  msg.req.hdr.type = VIRTIO_GPU_CMD_RESOURCE_ATTACH_BACKING;
  msg.req.resource_id = resource_id;
  msg.req.nr_entries = 1;
  msg.entry.addr = addr;
  msg.entry.length = length;
  msg.entry.padding = 0;

  return virtio_gpu_cmd(dev, &msg, sizeof(msg), &resp, sizeof(resp),
                        VIRTIO_GPU_RESP_OK_NODATA);
}

static bool virtio_gpu_set_scanout(struct virtio_gpu *dev, uint32_t scanout_id,
                                   uint32_t resource_id, uint32_t x, uint32_t y,
                                   uint32_t width, uint32_t height) {
  struct virtio_gpu_set_scanout req;
  struct virtio_gpu_ctrl_hdr resp;

  memset(&req, 0, sizeof(req));
  req.hdr.type = VIRTIO_GPU_CMD_SET_SCANOUT;
  req.rect.x = x;
  req.rect.y = y;
  req.rect.width = width;
  req.rect.height = height;
  req.scanout_id = scanout_id;
  req.resource_id = resource_id;

  return virtio_gpu_cmd(dev, &req, sizeof(req), &resp, sizeof(resp),
                        VIRTIO_GPU_RESP_OK_NODATA);
}

static bool virtio_gpu_transfer(struct virtio_gpu *dev, uint32_t resource_id,
                                uint32_t x, uint32_t y, uint32_t width,
                                uint32_t height) {
  struct virtio_gpu_transfer_to_host_2d req;
  struct virtio_gpu_ctrl_hdr resp;

  memset(&req, 0, sizeof(req));
  req.hdr.type = VIRTIO_GPU_CMD_TRANSFER_TO_HOST_2D;
  req.rect.x = x;
  req.rect.y = y;
  req.rect.width = width;
  req.rect.height = height;
  req.offset = (uint64_t)y * dev->pitch + (uint64_t)x * 4;
  req.resource_id = resource_id;

  return virtio_gpu_cmd(dev, &req, sizeof(req), &resp, sizeof(resp),
                        VIRTIO_GPU_RESP_OK_NODATA);
}

static bool virtio_gpu_flush(struct virtio_gpu *dev, uint32_t resource_id,
                             uint32_t x, uint32_t y, uint32_t width,
                             uint32_t height) {
  struct virtio_gpu_resource_flush req;
  struct virtio_gpu_ctrl_hdr resp;

  memset(&req, 0, sizeof(req));
  req.hdr.type = VIRTIO_GPU_CMD_RESOURCE_FLUSH;
  req.rect.x = x;
  req.rect.y = y;
  req.rect.width = width;
  req.rect.height = height;
  req.resource_id = resource_id;

  return virtio_gpu_cmd(dev, &req, sizeof(req), &resp, sizeof(resp),
                        VIRTIO_GPU_RESP_OK_NODATA);
}

/*
 * Cursor commands carry no response buffer in the virtio-gpu protocol:
 * the device consumes the request and only updates its cursor state. Queue
 * a single writable-free descriptor and wait for the used-ring entry so the
 * shared request buffer can be reused safely.
 */
static bool virtio_gpu_cursor_cmd(struct virtio_gpu *dev, const void *req,
                                  size_t req_len) {
  struct virtio_queue *queue = &dev->cursorq;
  uint16_t head;

  if (req_len == 0 || req_len > 4096 || queue->size < 1)
    return false;

  memcpy(dev->req, req, req_len);
  head = (uint16_t)(queue->next_avail % queue->size);
  queue->next_avail++;

  queue->desc[head].addr = dev->req_phys;
  queue->desc[head].len = (uint32_t)req_len;
  queue->desc[head].flags = 0;
  queue->desc[head].next = 0;

  queue->avail->ring[queue->avail->idx % queue->size] = head;
  cpu_memory_barrier();
  queue->avail->idx++;
  cpu_memory_barrier();

  virtio_notify(dev, queue, VIRTIO_GPU_QUEUE_CURSOR);

  if (!virtio_gpu_wait_used(dev, queue, head)) {
    printk("atto: virtio-gpu: cursor command timeout type=0x%x\n",
           (unsigned int)((const struct virtio_gpu_ctrl_hdr *)req)->type);
    return false;
  }
  return true;
}

static bool virtio_gpu_update_cursor(struct virtio_gpu *dev,
                                     uint32_t resource_id, uint32_t x,
                                     uint32_t y) {
  struct virtio_gpu_update_cursor req;

  memset(&req, 0, sizeof(req));
  req.hdr.type = VIRTIO_GPU_CMD_UPDATE_CURSOR;
  req.pos.scanout_id = 0;
  req.pos.x = x;
  req.pos.y = y;
  req.resource_id = resource_id;
  req.hot_x = 0;
  req.hot_y = 0;
  return virtio_gpu_cursor_cmd(dev, &req, sizeof(req));
}

static bool virtio_gpu_move_cursor(struct virtio_gpu *dev, uint32_t resource_id,
                                   uint32_t x, uint32_t y) {
  struct virtio_gpu_update_cursor req;

  memset(&req, 0, sizeof(req));
  req.hdr.type = VIRTIO_GPU_CMD_MOVE_CURSOR;
  req.pos.scanout_id = 0;
  req.pos.x = x;
  req.pos.y = y;
  req.resource_id = resource_id;
  return virtio_gpu_cursor_cmd(dev, &req, sizeof(req));
}

static void virtio_gpu_draw_pattern(struct virtio_gpu *dev) {
  static const uint32_t bars[8] = {
      0x00ffffffU, 0x00ffff00U, 0x0000ffffU, 0x0000ff00U,
      0x00ff00ffU, 0x00ff0000U, 0x000000ffU, 0x00000000U,
  };
  uint32_t x;
  uint32_t y;
  uint32_t bar_width;
  uint32_t bar_height;

  bar_width = dev->width / 8;
  if (bar_width == 0)
    bar_width = 1;
  bar_height = dev->height / 2;

  for (y = 0; y < dev->height; y++) {
    for (x = 0; x < dev->width; x++) {
      uint32_t color;
      uint32_t *pixel = &dev->scanout[y * (dev->pitch / 4) + x];

      if (y < bar_height) {
        uint32_t bar = x / bar_width;

        if (bar > 7)
          bar = 7;
        color = bars[bar];
      } else {
        /* Checkerboard test block below bars. */
        uint32_t bx = (x / 32) & 1;
        uint32_t by = ((y - bar_height) / 32) & 1;

        color = (bx ^ by) != 0 ? 0x00c0c0c0U : 0x00202020U;
      }

      /* Distinct marker block for screendump verification. */
      if (x >= 32 && x < 96 && y >= (bar_height + 32) && y < (bar_height + 96))
        color = 0x00ff8000U;

      *pixel = color;
    }
  }
}

static void virtio_gpu_draw_cursor(struct virtio_gpu *dev) {
  uint32_t x;
  uint32_t y;

  for (y = 0; y < VIRTIO_GPU_CURSOR_H; y++) {
    for (x = 0; x < VIRTIO_GPU_CURSOR_W; x++)
      dev->cursor[y * VIRTIO_GPU_CURSOR_W + x] = 0x00000000U;
  }

  /* Arrow pointer: black outline, white fill, transparent background. */
  for (y = 0; y < 20; y++) {
    uint32_t width = y + 1;

    for (x = 0; x <= width && x < VIRTIO_GPU_CURSOR_W; x++) {
      uint32_t color = 0xffffffffU;

      if (x == 0 || x == width || y == 19)
        color = 0xff000000U;
      dev->cursor[y * VIRTIO_GPU_CURSOR_W + x] = color;
    }
  }

  /* Stem. */
  for (y = 20; y < 30; y++) {
    for (x = 4; x <= 10 && x < VIRTIO_GPU_CURSOR_W; x++) {
      uint32_t color = 0xffffffffU;

      if (x == 4 || x == 10 || y == 29)
        color = 0xff000000U;
      dev->cursor[y * VIRTIO_GPU_CURSOR_W + x] = color;
    }
  }
}

static bool virtio_gpu_probe_device(const struct pci_device *pci) {
  struct virtio_gpu *dev;
  uint8_t common_bar = 0;
  uint8_t notify_bar = 0;
  uint32_t common_off = 0;
  uint32_t notify_off = 0;
  uint32_t notify_mul = 0;
  void *bars[6] = {0};
  uint64_t features;
  uint64_t accepted;
  uint8_t status;
  uint32_t width = 1024;
  uint32_t height = 768;

  if (pci->vendor_id != VIRTIO_VENDOR_ID)
    return false;
  if (pci->device_id != VIRTIO_DEVICE_GPU_MODERN &&
      pci->device_id != VIRTIO_DEVICE_GPU_LEGACY)
    return false;

  if (!virtio_find_cap(pci, VIRTIO_PCI_CAP_COMMON, &common_bar, &common_off,
                       NULL, NULL) ||
      !virtio_find_cap(pci, VIRTIO_PCI_CAP_NOTIFY, &notify_bar, &notify_off,
                       NULL, &notify_mul)) {
    printk("atto: virtio-gpu: missing modern PCI capabilities\n");
    return false;
  }

  if (!pci_enable_memory(pci) || !pci_enable_bus_master(pci))
    return false;

  bars[common_bar] = pci_map_bar(pci, common_bar, NULL);
  bars[notify_bar] = pci_map_bar(pci, notify_bar, NULL);
  if (bars[common_bar] == NULL || bars[notify_bar] == NULL)
    return false;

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
  dev->next_resource_id = 3;
  dev->scanout_resource_id = 1;

  virtio_reset(dev);
  virtio_set_status(dev, VIRTIO_STATUS_ACKNOWLEDGE);
  virtio_set_status(dev,
                    (uint8_t)(virtio_get_status(dev) | VIRTIO_STATUS_DRIVER));

  features = virtio_read_device_features(dev);
  accepted = VIRTIO_F_VERSION_1;
  (void)features;
  if ((features & VIRTIO_F_VERSION_1) == 0) {
    printk("atto: virtio-gpu: missing VERSION_1\n");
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
    printk("atto: virtio-gpu: FEATURES_OK rejected\n");
    virtio_set_status(dev, VIRTIO_STATUS_FAILED);
    kfree(dev);
    return false;
  }

  if (!virtio_setup_queue(dev, VIRTIO_GPU_QUEUE_CONTROL, &dev->controlq) ||
      !virtio_setup_queue(dev, VIRTIO_GPU_QUEUE_CURSOR, &dev->cursorq)) {
    printk("atto: virtio-gpu: queue setup failed\n");
    virtio_free_queue(&dev->controlq);
    virtio_free_queue(&dev->cursorq);
    virtio_set_status(dev, VIRTIO_STATUS_FAILED);
    kfree(dev);
    return false;
  }

  dev->req = dma_alloc(4096, &dev->req_phys);
  dev->resp = dma_alloc(4096, &dev->resp_phys);
  if (dev->req == NULL || dev->resp == NULL) {
    printk("atto: virtio-gpu: dma buffer alloc failed\n");
    if (dev->req != NULL)
      dma_free(dev->req, 4096);
    if (dev->resp != NULL)
      dma_free(dev->resp, 4096);
    virtio_free_queue(&dev->controlq);
    virtio_free_queue(&dev->cursorq);
    virtio_set_status(dev, VIRTIO_STATUS_FAILED);
    kfree(dev);
    return false;
  }

  virtio_set_status(
      dev, (uint8_t)(virtio_get_status(dev) | VIRTIO_STATUS_DRIVER_OK));

  if (!virtio_gpu_get_display_info(dev, &width, &height)) {
    width = 1024;
    height = 768;
    printk("atto: virtio-gpu: display info default %ux%u\n",
           (unsigned int)width, (unsigned int)height);
  } else {
    printk("atto: virtio-gpu: display info ok\n");
  }

  if (width == 0 || height == 0 || width > 4096 || height > 4096) {
    width = 1024;
    height = 768;
  }

  dev->width = width;
  dev->height = height;
  dev->pitch = width * 4;
  dev->scanout_size = (size_t)dev->pitch * (size_t)height;
  dev->scanout = dma_alloc(dev->scanout_size, &dev->scanout_phys);
  if (dev->scanout == NULL) {
    printk("atto: virtio-gpu: scanout alloc failed\n");
    goto fail;
  }

  if (!virtio_gpu_create_2d(dev, 1, VIRTIO_GPU_FORMAT_B8G8R8X8_UNORM, width,
                            height)) {
    printk("atto: virtio-gpu: create 2d failed\n");
    goto fail;
  }
  if (!virtio_gpu_attach_backing(dev, 1, dev->scanout_phys,
                                 (uint32_t)dev->scanout_size)) {
    printk("atto: virtio-gpu: attach backing failed\n");
    goto fail;
  }
  if (!virtio_gpu_set_scanout(dev, 0, 1, 0, 0, width, height)) {
    printk("atto: virtio-gpu: set scanout failed\n");
    goto fail;
  }

  virtio_gpu_draw_pattern(dev);
  if (!virtio_gpu_transfer(dev, 1, 0, 0, width, height) ||
      !virtio_gpu_flush(dev, 1, 0, 0, width, height)) {
    printk("atto: virtio-gpu: flush failed\n");
    goto fail;
  }
  printk("atto: virtio-gpu: modeset %ux%u resource=1\n", (unsigned int)width,
         (unsigned int)height);
  printk("atto: virtio-gpu: flush ok\n");

  dev->cursor_size = VIRTIO_GPU_CURSOR_W * VIRTIO_GPU_CURSOR_H * 4;
  dev->cursor = dma_alloc(dev->cursor_size, &dev->cursor_phys);
  if (dev->cursor == NULL) {
    printk("atto: virtio-gpu: cursor alloc failed\n");
    goto fail_scanout;
  }

  virtio_gpu_draw_cursor(dev);
  if (!virtio_gpu_create_2d(dev, 2, VIRTIO_GPU_FORMAT_B8G8R8A8_UNORM,
                            VIRTIO_GPU_CURSOR_W, VIRTIO_GPU_CURSOR_H) ||
      !virtio_gpu_attach_backing(dev, 2, dev->cursor_phys,
                                 (uint32_t)dev->cursor_size) ||
      !virtio_gpu_transfer(dev, 2, 0, 0, VIRTIO_GPU_CURSOR_W,
                           VIRTIO_GPU_CURSOR_H) ||
      !virtio_gpu_flush(dev, 2, 0, 0, VIRTIO_GPU_CURSOR_W,
                        VIRTIO_GPU_CURSOR_H)) {
    printk("atto: virtio-gpu: cursor resource setup failed\n");
    dma_free(dev->cursor, dev->cursor_size);
    dev->cursor = NULL;
  } else if (!virtio_gpu_update_cursor(dev, 2, 100, 100)) {
    printk("atto: virtio-gpu: cursor update failed\n");
  } else {
    printk("atto: virtio-gpu: cursor update ok\n");
    if (!virtio_gpu_move_cursor(dev, 2, 100, 100))
      printk("atto: virtio-gpu: cursor move failed\n");
    else
      printk("atto: virtio-gpu: cursor move ok pos=100,100\n");
  }

  if (!fb_available()) {
    printk(
        "atto: virtio-gpu: no boot framebuffer, scanout keeps test pattern\n");
  }

  virtio_gpu_device = dev;
  {
    struct vfs_node *dev_dir = vfs_lookup("/dev");
    struct vfs_node *dri_dir = vfs_lookup("/dev/dri");
    struct vfs_node *card;

    if (dev_dir == NULL)
      dev_dir = vfs_create("/dev", VFS_DIR);
    if (dev_dir != NULL && dri_dir == NULL)
      dri_dir = vfs_create("/dev/dri", VFS_DIR);
    (void)dri_dir;
    card = vfs_lookup("/dev/dri/card0");
    if (card == NULL)
      card = vfs_create("/dev/dri/card0", VFS_GPU);
    if (card != NULL) {
      card->mode = 0666;
      printk("atto: virtio-gpu: /dev/dri/card0 ready\n");
    }
  }
  printk("atto: virtio-gpu ready %ux%u\n", (unsigned int)dev->width,
         (unsigned int)dev->height);
  return true;

fail_scanout:
  /* Keep scanout resource alive if already displayed; nothing to do. */
fail:
  if (dev->scanout != NULL)
    dma_free(dev->scanout, dev->scanout_size);
  if (dev->req != NULL)
    dma_free(dev->req, 4096);
  if (dev->resp != NULL)
    dma_free(dev->resp, 4096);
  virtio_free_queue(&dev->controlq);
  virtio_free_queue(&dev->cursorq);
  virtio_set_status(dev, VIRTIO_STATUS_FAILED);
  kfree(dev);
  return false;
}

static struct virtio_gpu_dumb *virtio_gpu_find_dumb(struct virtio_gpu *dev,
                                                    uint32_t handle) {
  uint32_t i;

  for (i = 0; i < VIRTIO_GPU_MAX_DUMBS; i++) {
    if (dev->dumbs[i].used && dev->dumbs[i].handle == handle)
      return &dev->dumbs[i];
  }
  return NULL;
}

#define VIRTIO_GPU_MMAP_SHIFT 24

static struct virtio_gpu_dumb *
virtio_gpu_dumb_from_offset(struct virtio_gpu *dev, uint64_t offset) {
  uint32_t handle = (uint32_t)(offset >> VIRTIO_GPU_MMAP_SHIFT);

  if (handle == 0)
    return NULL;
  return virtio_gpu_find_dumb(dev, handle);
}

bool virtio_gpu_available(void) {
  return virtio_gpu_device != NULL;
}

uint32_t virtio_gpu_width(void) {
  return virtio_gpu_device != NULL ? virtio_gpu_device->width : 0;
}

uint32_t virtio_gpu_height(void) {
  return virtio_gpu_device != NULL ? virtio_gpu_device->height : 0;
}

uint32_t virtio_gpu_pitch(void) {
  return virtio_gpu_device != NULL ? virtio_gpu_device->pitch : 0;
}

int virtio_gpu_mmap(uint64_t offset, uint64_t length, uint64_t *phys_out) {
  struct virtio_gpu *dev = virtio_gpu_device;
  struct virtio_gpu_dumb *dumb;
  uint64_t base;

  if (dev == NULL || phys_out == NULL)
    return -ENODEV;
  if ((offset & (ATTO_PAGE_SIZE - 1)) != 0 || length == 0) {
    printk("atto: virtio-gpu: mmap bad args off=%llx len=%llx\n",
           (unsigned long long)offset, (unsigned long long)length);
    return -EINVAL;
  }

  dumb = virtio_gpu_dumb_from_offset(dev, offset);
  if (dumb == NULL) {
    printk("atto: virtio-gpu: mmap no dumb off=%llx\n",
           (unsigned long long)offset);
    return -EINVAL;
  }

  base = offset & ((1ULL << VIRTIO_GPU_MMAP_SHIFT) - 1);
  if (base + length > dumb->alloc_size || base + length < base) {
    printk("atto: virtio-gpu: mmap oob base=%llx len=%llx alloc=%llx\n",
           (unsigned long long)base, (unsigned long long)length,
           (unsigned long long)dumb->alloc_size);
    return -EINVAL;
  }

  *phys_out = dumb->phys + base;
  return 0;
}

static int virtio_gpu_create_dumb(struct virtio_gpu *dev,
                                  struct atto_gpu_create_dumb *req) {
  struct virtio_gpu_dumb *dumb = NULL;
  uint32_t i;
  uint32_t pitch;
  uint64_t size;

  if (req == NULL || req->width == 0 || req->height == 0)
    return -EINVAL;
  if (req->bpp != 32)
    return -EINVAL;
  if (req->width > 4096 || req->height > 4096)
    return -EINVAL;

  pitch = req->width * 4;
  size = (uint64_t)pitch * req->height;
  if (size == 0 || size > (uint64_t)16 * 1024 * 1024)
    return -EINVAL;
  size = (size + ATTO_PAGE_SIZE - 1) & ~((uint64_t)ATTO_PAGE_SIZE - 1);

  for (i = 0; i < VIRTIO_GPU_MAX_DUMBS; i++) {
    if (!dev->dumbs[i].used) {
      dumb = &dev->dumbs[i];
      dumb->handle = i + 1;
      break;
    }
  }
  if (dumb == NULL)
    return -ENOMEM;

  dumb->addr = dma_alloc((size_t)size, &dumb->phys);
  if (dumb->addr == NULL)
    return -ENOMEM;
  memset(dumb->addr, 0, (size_t)size);

  dumb->used = true;
  dumb->width = req->width;
  dumb->height = req->height;
  dumb->pitch = pitch;
  dumb->size = (uint32_t)size;
  dumb->format = VIRTIO_GPU_FORMAT_B8G8R8X8_UNORM;
  dumb->alloc_size = (size_t)size;
  dumb->resource_id = 0;
  dumb->attached = false;

  req->handle = dumb->handle;
  req->pitch = pitch;
  req->size = (uint32_t)size;
  return 0;
}

static int virtio_gpu_ensure_resource(struct virtio_gpu *dev,
                                      struct virtio_gpu_dumb *dumb) {
  if (dumb->resource_id != 0)
    return 0;

  dumb->resource_id = dev->next_resource_id++;
  if (!virtio_gpu_create_2d(dev, dumb->resource_id, dumb->format, dumb->width,
                            dumb->height))
    return -EIO;
  if (!virtio_gpu_attach_backing(dev, dumb->resource_id, dumb->phys,
                                 dumb->size)) {
    dumb->resource_id = 0;
    return -EIO;
  }
  dumb->attached = true;
  return 0;
}

static int virtio_gpu_destroy_dumb(struct virtio_gpu *dev, uint32_t handle) {
  struct virtio_gpu_dumb *dumb = virtio_gpu_find_dumb(dev, handle);

  if (dumb == NULL)
    return -ENOENT;

  /* Resource destruction is not implemented; keep id unused by not reusing. */
  if (dumb->addr != NULL)
    dma_free(dumb->addr, dumb->alloc_size);
  memset(dumb, 0, sizeof(*dumb));
  return 0;
}

int virtio_gpu_ioctl(uint64_t req, void *arg) {
  struct virtio_gpu *dev = virtio_gpu_device;

  if (dev == NULL)
    return -ENODEV;

  switch (req) {
  case ATTO_GPU_IOCTL_GET_INFO: {
    struct atto_gpu_info *info = arg;

    memset(info, 0, sizeof(*info));
    info->width = dev->width;
    info->height = dev->height;
    info->pitch = dev->pitch;
    info->bpp = 32;
    info->format = ATTO_GPU_FORMAT_B8G8R8X8;
    return 0;
  }
  case ATTO_GPU_IOCTL_CREATE_DUMB:
    return virtio_gpu_create_dumb(dev, (struct atto_gpu_create_dumb *)arg);
  case ATTO_GPU_IOCTL_MAP_DUMB: {
    struct atto_gpu_map_dumb *map = arg;
    struct virtio_gpu_dumb *dumb = virtio_gpu_find_dumb(dev, map->handle);

    if (dumb == NULL)
      return -ENOENT;
    map->offset = (uint64_t)dumb->handle << VIRTIO_GPU_MMAP_SHIFT;
    return 0;
  }
  case ATTO_GPU_IOCTL_DESTROY_DUMB:
    return virtio_gpu_destroy_dumb(dev,
                                   ((struct atto_gpu_handle *)arg)->handle);
  case ATTO_GPU_IOCTL_SET_SCANOUT: {
    struct atto_gpu_scanout *scan = arg;
    struct virtio_gpu_dumb *dumb = virtio_gpu_find_dumb(dev, scan->handle);
    uint32_t width;
    uint32_t height;
    int ret;

    if (dumb == NULL)
      return -ENOENT;
    ret = virtio_gpu_ensure_resource(dev, dumb);
    if (ret != 0)
      return ret;
    width = scan->width != 0 ? scan->width : dumb->width;
    height = scan->height != 0 ? scan->height : dumb->height;
    if (width > dumb->width || height > dumb->height)
      return -EINVAL;
    if (!virtio_gpu_set_scanout(dev, 0, dumb->resource_id, scan->x, scan->y,
                                width, height))
      return -EIO;
    dev->scanout_resource_id = dumb->resource_id;
    return 0;
  }
  case ATTO_GPU_IOCTL_PAGE_FLIP: {
    struct atto_gpu_handle *handle = arg;
    struct virtio_gpu_dumb *dumb = virtio_gpu_find_dumb(dev, handle->handle);
    int ret;

    if (dumb == NULL)
      return -ENOENT;
    ret = virtio_gpu_ensure_resource(dev, dumb);
    if (ret != 0)
      return ret;
    if (!virtio_gpu_transfer(dev, dumb->resource_id, 0, 0, dumb->width,
                             dumb->height))
      return -EIO;
    if (!virtio_gpu_flush(dev, dumb->resource_id, 0, 0, dumb->width,
                          dumb->height))
      return -EIO;
    return 0;
  }
  case ATTO_GPU_IOCTL_CURSOR_SET: {
    struct atto_gpu_cursor *cur = arg;

    if (cur->handle == 0) {
      if (!virtio_gpu_update_cursor(dev, 0, 0, 0))
        return -EIO;
      return 0;
    }
    if (dev->cursor == NULL)
      return -ENODEV;
    if (!virtio_gpu_update_cursor(dev, 2, (uint32_t)cur->x, (uint32_t)cur->y))
      return -EIO;
    return 0;
  }
  case ATTO_GPU_IOCTL_CURSOR_MOVE: {
    struct atto_gpu_cursor *cur = arg;

    if (dev->cursor == NULL)
      return -ENODEV;
    if (!virtio_gpu_move_cursor(dev, 2, (uint32_t)cur->x, (uint32_t)cur->y))
      return -EIO;
    return 0;
  }
  default:
    return -ENOTTY;
  }
}

bool virtio_gpu_init(void) {
  uint32_t count;
  uint32_t index;

  if (virtio_gpu_device != NULL)
    return true;

  count = pci_device_count();
  for (index = 0; index < count; index++) {
    const struct pci_device *pci = pci_get_device(index);

    if (pci == NULL)
      continue;
    if (pci->vendor_id != VIRTIO_VENDOR_ID)
      continue;
    if (pci->device_id != VIRTIO_DEVICE_GPU_MODERN &&
        pci->device_id != VIRTIO_DEVICE_GPU_LEGACY)
      continue;
    if (virtio_gpu_probe_device(pci))
      return true;
  }

  printk("atto: virtio-gpu not found\n");
  return false;
}
