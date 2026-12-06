/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/block.h>
#include <atto/cpu.h>
#include <atto/dma.h>
#include <atto/errno.h>
#include <atto/irq.h>
#include <atto/nvme.h>
#include <atto/pci.h>
#include <atto/phys.h>
#include <atto/printk.h>
#include <atto/slab.h>
#include <atto/string.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NVME_CLASS_STORAGE 0x01
#define NVME_SUBCLASS 0x08
#define NVME_PROG_IF 0x02

#define NVME_REG_CAP 0x00
#define NVME_REG_VS 0x08
#define NVME_REG_INTMS 0x0c
#define NVME_REG_INTMC 0x10
#define NVME_REG_CC 0x14
#define NVME_REG_CSTS 0x1c
#define NVME_REG_AQA 0x24
#define NVME_REG_ASQ 0x28
#define NVME_REG_ACQ 0x30

#define NVME_CC_EN (1U << 0)
#define NVME_CC_CSS_NVM (0U << 4)
#define NVME_CC_MPS_SHIFT 7
#define NVME_CC_AMS_RR (0U << 11)
#define NVME_CC_SHN_NONE (0U << 14)
#define NVME_CC_IOSQES_SHIFT 16
#define NVME_CC_IOCQES_SHIFT 20

#define NVME_CSTS_RDY (1U << 0)
#define NVME_CSTS_CFS (1U << 1)

#define NVME_ADMIN_Q_DEPTH 16
#define NVME_IO_Q_DEPTH 16
#define NVME_TIMEOUT 10000000U
#define NVME_MAX_TRANSFER (ATTO_PAGE_SIZE)

#define NVME_SQE_SIZE 64
#define NVME_CQE_SIZE 16

#define NVME_ADMIN_OP_CREATE_SQ 0x01
#define NVME_ADMIN_OP_CREATE_CQ 0x05
#define NVME_ADMIN_OP_IDENTIFY 0x06
#define NVME_ADMIN_OP_SET_FEATURES 0x09

#define NVME_FEATURE_NUM_QUEUES 0x07

#define NVME_NVM_OP_WRITE 0x01
#define NVME_NVM_OP_READ 0x02

#define NVME_IDENTIFY_CNS_NS 0x00
#define NVME_IDENTIFY_CNS_CTRL 0x01

struct nvme_sqe {
  uint32_t cdw0;
  uint32_t nsid;
  uint64_t rsvd;
  uint64_t mptr;
  uint64_t prp1;
  uint64_t prp2;
  uint32_t cdw10;
  uint32_t cdw11;
  uint32_t cdw12;
  uint32_t cdw13;
  uint32_t cdw14;
  uint32_t cdw15;
};

struct nvme_cqe {
  uint32_t dw0;
  uint32_t dw1;
  uint16_t sq_head;
  uint16_t sq_id;
  uint16_t cid;
  uint16_t status;
};

struct nvme_queue {
  struct nvme_sqe *sq;
  struct nvme_cqe *cq;
  uint64_t sq_phys;
  uint64_t cq_phys;
  uint16_t sq_tail;
  uint16_t cq_head;
  uint16_t depth;
  uint16_t id;
  uint8_t phase;
};

struct nvme_controller {
  volatile uint8_t *regs;
  uint32_t doorbell_stride;
  uint32_t page_size;
  uint16_t next_cid;
  struct nvme_queue admin;
  struct nvme_queue io;
  uint8_t *id_buf;
  uint64_t id_buf_phys;
  uint8_t *bounce;
  uint64_t bounce_phys;
  volatile bool irq_done;
  bool use_irq;
  int irq_vector;
};

struct nvme_namespace {
  struct nvme_controller *ctrl;
  struct block_device block;
  uint32_t nsid;
};

static uint32_t nvme_read32(struct nvme_controller *ctrl, uint32_t offset) {
  return *(volatile uint32_t *)(ctrl->regs + offset);
}

static uint64_t nvme_read64(struct nvme_controller *ctrl, uint32_t offset) {
  return *(volatile uint64_t *)(ctrl->regs + offset);
}

static void nvme_write32(struct nvme_controller *ctrl, uint32_t offset,
                         uint32_t value) {
  *(volatile uint32_t *)(ctrl->regs + offset) = value;
}

static void nvme_write64(struct nvme_controller *ctrl, uint32_t offset,
                         uint64_t value) {
  *(volatile uint64_t *)(ctrl->regs + offset) = value;
}

static volatile uint32_t *nvme_sq_doorbell(struct nvme_controller *ctrl,
                                           uint16_t qid) {
  uint32_t offset = 0x1000 + (2U * qid * ctrl->doorbell_stride);

  return (volatile uint32_t *)(ctrl->regs + offset);
}

static volatile uint32_t *nvme_cq_doorbell(struct nvme_controller *ctrl,
                                           uint16_t qid) {
  uint32_t offset = 0x1000 + ((2U * qid + 1U) * ctrl->doorbell_stride);

  return (volatile uint32_t *)(ctrl->regs + offset);
}

static bool nvme_wait_ready(struct nvme_controller *ctrl, bool ready) {
  uint32_t timeout = NVME_TIMEOUT;

  while (timeout-- > 0) {
    uint32_t csts = nvme_read32(ctrl, NVME_REG_CSTS);

    if ((csts & NVME_CSTS_CFS) != 0)
      return false;
    if (ready ? ((csts & NVME_CSTS_RDY) != 0) : ((csts & NVME_CSTS_RDY) == 0))
      return true;
    cpu_relax();
  }

  return false;
}

static int nvme_submit_cmd(struct nvme_controller *ctrl, struct nvme_queue *q,
                           const struct nvme_sqe *cmd) {
  struct nvme_sqe *slot = &q->sq[q->sq_tail];
  uint16_t next = (uint16_t)((q->sq_tail + 1U) % q->depth);

  *slot = *cmd;
  cpu_memory_barrier();
  q->sq_tail = next;
  *nvme_sq_doorbell(ctrl, q->id) = q->sq_tail;
  return 0;
}

static int nvme_poll_cq(struct nvme_controller *ctrl, struct nvme_queue *q,
                        uint16_t cid) {
  uint32_t timeout = NVME_TIMEOUT;

  (void)ctrl;
  while (timeout-- > 0) {
    struct nvme_cqe *cqe = &q->cq[q->cq_head];
    uint16_t status;

    cpu_memory_barrier();
    if (((cqe->status & 1U) != 0) == (q->phase != 0)) {
      status = (uint16_t)(cqe->status >> 1);
      if (cqe->cid != cid)
        return -EIO;
      q->cq_head++;
      if (q->cq_head >= q->depth) {
        q->cq_head = 0;
        q->phase ^= 1U;
      }
      *nvme_cq_doorbell(ctrl, q->id) = q->cq_head;
      if (status != 0)
        return -EIO;
      return 0;
    }
    cpu_relax();
  }

  return -ETIMEDOUT;
}

static void nvme_irq(void *context) {
  struct nvme_controller *ctrl = context;

  ctrl->irq_done = true;
}

static bool wait_irq(struct nvme_controller *ctrl) {
  uint32_t timeout = NVME_TIMEOUT;
  uint64_t flags = cpu_save_flags();
  bool done = false;

  cpu_enable_interrupts();
  while (timeout-- > 0) {
    if (ctrl->irq_done) {
      done = true;
      break;
    }
    cpu_relax();
  }
  cpu_restore_flags(flags);
  return done;
}

static int nvme_admin_cmd(struct nvme_controller *ctrl, struct nvme_sqe *cmd) {
  uint16_t cid = ctrl->next_cid++;

  cmd->cdw0 = (cmd->cdw0 & 0x0000ffffU) | ((uint32_t)cid << 16);
  nvme_submit_cmd(ctrl, &ctrl->admin, cmd);
  return nvme_poll_cq(ctrl, &ctrl->admin, cid);
}

static int nvme_io_cmd(struct nvme_controller *ctrl, struct nvme_sqe *cmd) {
  uint16_t cid = ctrl->next_cid++;

  cmd->cdw0 = (cmd->cdw0 & 0x0000ffffU) | ((uint32_t)cid << 16);
  ctrl->irq_done = false;
  nvme_submit_cmd(ctrl, &ctrl->io, cmd);
  if (ctrl->use_irq)
    (void)wait_irq(ctrl);
  return nvme_poll_cq(ctrl, &ctrl->io, cid);
}

static bool nvme_setup_queue(struct nvme_queue *q, uint16_t id,
                             uint16_t depth) {
  q->sq = dma_alloc(ATTO_PAGE_SIZE, &q->sq_phys);
  q->cq = dma_alloc(ATTO_PAGE_SIZE, &q->cq_phys);
  if (q->sq == NULL || q->cq == NULL)
    return false;
  q->depth = depth;
  q->id = id;
  q->sq_tail = 0;
  q->cq_head = 0;
  q->phase = 1;
  return true;
}

static int nvme_create_cq(struct nvme_controller *ctrl) {
  struct nvme_sqe cmd;

  memset(&cmd, 0, sizeof(cmd));
  cmd.cdw0 = NVME_ADMIN_OP_CREATE_CQ;
  cmd.prp1 = ctrl->io.cq_phys;
  cmd.cdw10 = ((uint32_t)(ctrl->io.depth - 1U) << 16) | ctrl->io.id;
  cmd.cdw11 = 1U | (ctrl->use_irq ? (1U << 1) : 0);
  return nvme_admin_cmd(ctrl, &cmd);
}

static int nvme_create_sq(struct nvme_controller *ctrl) {
  struct nvme_sqe cmd;

  memset(&cmd, 0, sizeof(cmd));
  cmd.cdw0 = NVME_ADMIN_OP_CREATE_SQ;
  cmd.prp1 = ctrl->io.sq_phys;
  cmd.cdw10 = ((uint32_t)(ctrl->io.depth - 1U) << 16) | ctrl->io.id;
  cmd.cdw11 = ((uint32_t)ctrl->io.id << 16) | 1U; /* CQID + PC=1 */
  return nvme_admin_cmd(ctrl, &cmd);
}

static int nvme_identify(struct nvme_controller *ctrl, uint32_t nsid,
                         uint8_t cns) {
  struct nvme_sqe cmd;

  memset(&cmd, 0, sizeof(cmd));
  cmd.cdw0 = NVME_ADMIN_OP_IDENTIFY;
  cmd.nsid = nsid;
  cmd.prp1 = ctrl->id_buf_phys;
  cmd.cdw10 = cns;
  return nvme_admin_cmd(ctrl, &cmd);
}

static int nvme_rw(struct nvme_namespace *ns, uint64_t lba, void *buffer,
                   size_t count, bool write) {
  size_t done = 0;
  size_t max_sectors = NVME_MAX_TRANSFER / ns->block.sector_size;

  if (max_sectors == 0)
    return -EIO;

  while (done < count) {
    struct nvme_sqe cmd;
    size_t chunk = count - done;
    size_t bytes;
    int result;

    if (chunk > max_sectors)
      chunk = max_sectors;
    bytes = chunk * ns->block.sector_size;
    if (bytes > NVME_MAX_TRANSFER)
      return -EIO;

    if (write)
      memcpy(ns->ctrl->bounce,
             (const uint8_t *)buffer + done * ns->block.sector_size, bytes);

    memset(&cmd, 0, sizeof(cmd));
    cmd.cdw0 = write ? NVME_NVM_OP_WRITE : NVME_NVM_OP_READ;
    cmd.nsid = ns->nsid;
    cmd.prp1 = ns->ctrl->bounce_phys;
    cmd.cdw10 = (uint32_t)(lba + done);
    cmd.cdw11 = (uint32_t)((lba + done) >> 32);
    cmd.cdw12 = (uint32_t)(chunk - 1U);

    result = nvme_io_cmd(ns->ctrl, &cmd);
    if (result < 0)
      return result;

    if (!write)
      memcpy((uint8_t *)buffer + done * ns->block.sector_size, ns->ctrl->bounce,
             bytes);

    done += chunk;
  }

  return 0;
}

static int nvme_read(struct block_device *device, uint64_t lba, void *buffer,
                     size_t count) {
  struct nvme_namespace *ns = device->private_data;

  return nvme_rw(ns, lba, buffer, count, false);
}

static int nvme_write(struct block_device *device, uint64_t lba,
                      const void *buffer, size_t count) {
  struct nvme_namespace *ns = device->private_data;

  return nvme_rw(ns, lba, (void *)buffer, count, true);
}

static const struct block_ops nvme_ops = {
    .read = nvme_read,
    .write = nvme_write,
};

static void nvme_free_controller(struct nvme_controller *ctrl) {
  if (ctrl == NULL)
    return;
  if (ctrl->admin.sq != NULL)
    dma_free(ctrl->admin.sq, ATTO_PAGE_SIZE);
  if (ctrl->admin.cq != NULL)
    dma_free(ctrl->admin.cq, ATTO_PAGE_SIZE);
  if (ctrl->io.sq != NULL)
    dma_free(ctrl->io.sq, ATTO_PAGE_SIZE);
  if (ctrl->io.cq != NULL)
    dma_free(ctrl->io.cq, ATTO_PAGE_SIZE);
  if (ctrl->id_buf != NULL)
    dma_free(ctrl->id_buf, ATTO_PAGE_SIZE);
  if (ctrl->bounce != NULL)
    dma_free(ctrl->bounce, NVME_MAX_TRANSFER);
  if (ctrl->use_irq)
    irq_free(ctrl->irq_vector);
  kfree(ctrl);
}

static bool nvme_enable_controller(struct nvme_controller *ctrl) {
  uint64_t cap = nvme_read64(ctrl, NVME_REG_CAP);
  uint32_t dstrd = (uint32_t)((cap >> 32) & 0x0fU);
  uint32_t mpsmin = (uint32_t)((cap >> 48) & 0x0fU);
  uint32_t cc;

  ctrl->doorbell_stride = 4U << dstrd;
  ctrl->page_size = ATTO_PAGE_SIZE;
  if (mpsmin > 0) {
    printk("atto: nvme mpsmin %u unsupported\n", (unsigned int)mpsmin);
    return false;
  }

  if ((nvme_read32(ctrl, NVME_REG_CSTS) & NVME_CSTS_RDY) != 0) {
    nvme_write32(ctrl, NVME_REG_CC,
                 nvme_read32(ctrl, NVME_REG_CC) & ~NVME_CC_EN);
    if (!nvme_wait_ready(ctrl, false))
      return false;
  }

  if (!nvme_setup_queue(&ctrl->admin, 0, NVME_ADMIN_Q_DEPTH))
    return false;

  nvme_write32(ctrl, NVME_REG_AQA,
               ((uint32_t)(NVME_ADMIN_Q_DEPTH - 1U) << 16) |
                   (uint32_t)(NVME_ADMIN_Q_DEPTH - 1U));
  nvme_write64(ctrl, NVME_REG_ASQ, ctrl->admin.sq_phys);
  nvme_write64(ctrl, NVME_REG_ACQ, ctrl->admin.cq_phys);

  cc = NVME_CC_EN | NVME_CC_CSS_NVM | NVME_CC_AMS_RR | NVME_CC_SHN_NONE |
       (0U << NVME_CC_MPS_SHIFT) | (6U << NVME_CC_IOSQES_SHIFT) |
       (4U << NVME_CC_IOCQES_SHIFT);
  nvme_write32(ctrl, NVME_REG_CC, cc);

  if (!nvme_wait_ready(ctrl, true))
    return false;

  nvme_write32(ctrl, NVME_REG_INTMS, ctrl->use_irq ? 0 : 0xffffffffU);
  return true;
}

static bool nvme_setup_io_queues(struct nvme_controller *ctrl) {
  struct nvme_sqe cmd;

  memset(&cmd, 0, sizeof(cmd));
  cmd.cdw0 = NVME_ADMIN_OP_SET_FEATURES;
  cmd.cdw10 = NVME_FEATURE_NUM_QUEUES;
  cmd.cdw11 = 0; /* one submission and one completion queue */
  if (nvme_admin_cmd(ctrl, &cmd) < 0)
    return false;

  if (!nvme_setup_queue(&ctrl->io, 1, NVME_IO_Q_DEPTH))
    return false;
  if (nvme_create_cq(ctrl) < 0)
    return false;
  if (nvme_create_sq(ctrl) < 0)
    return false;
  return true;
}

static bool nvme_init_namespace(struct nvme_controller *ctrl, uint32_t nsid,
                                const char *name) {
  struct nvme_namespace *ns;
  const uint8_t *id;
  uint64_t nsze;
  uint8_t flbas;
  uint32_t lbaf;
  uint8_t lbads;
  uint32_t sector_size;
  size_t length;
  int result;

  result = nvme_identify(ctrl, nsid, NVME_IDENTIFY_CNS_NS);
  if (result < 0)
    return false;

  id = ctrl->id_buf;
  nsze = *(const uint64_t *)(id + 0);
  if (nsze == 0)
    return false;

  flbas = id[26] & 0x0fU;
  lbaf = *(const uint32_t *)(id + 128 + (size_t)flbas * 4);
  lbads = (uint8_t)((lbaf >> 16) & 0xffU);
  if (lbads < 9 || lbads > 12)
    return false;

  sector_size = 1U << lbads;
  if (sector_size == 0 || sector_size > NVME_MAX_TRANSFER)
    return false;

  ns = kmalloc(sizeof(*ns));
  if (ns == NULL)
    return false;
  memset(ns, 0, sizeof(*ns));
  ns->ctrl = ctrl;
  ns->nsid = nsid;
  ns->block.sectors = nsze;
  ns->block.sector_size = sector_size;
  ns->block.ops = &nvme_ops;
  ns->block.private_data = ns;

  length = strlen(name);
  if (length >= sizeof(ns->block.name))
    length = sizeof(ns->block.name) - 1;
  memcpy(ns->block.name, name, length);
  ns->block.name[length] = '\0';

  if (!block_register(&ns->block)) {
    kfree(ns);
    return false;
  }

  printk("atto: nvme %s nsid=%u sectors=%u sector_size=%u\n", ns->block.name,
         (unsigned int)nsid, (unsigned int)nsze, (unsigned int)sector_size);
  return true;
}

static bool nvme_init_controller(const struct pci_device *device) {
  struct nvme_controller *ctrl;
  void *bar;
  uint32_t nn;
  int vector;
  bool found = false;

  if (!pci_enable_bus_master(device)) {
    printk("atto: nvme bus master failed\n");
    return false;
  }

  bar = pci_map_bar(device, 0, NULL);
  if (bar == NULL) {
    printk("atto: nvme bar0 map failed\n");
    return false;
  }

  ctrl = kmalloc(sizeof(*ctrl));
  if (ctrl == NULL)
    return false;
  memset(ctrl, 0, sizeof(*ctrl));
  ctrl->regs = (volatile uint8_t *)bar;
  ctrl->next_cid = 1;
  ctrl->irq_vector = -1;

  vector = irq_alloc(nvme_irq, ctrl);
  if (vector >= 0 && pci_msi_enable(device, (uint8_t)vector)) {
    ctrl->use_irq = true;
    ctrl->irq_vector = vector;
  } else if (vector >= 0) {
    irq_free(vector);
  }

  printk("atto: nvme %s\n", ctrl->use_irq ? "irq mode" : "polling mode");

  ctrl->id_buf = dma_alloc(ATTO_PAGE_SIZE, &ctrl->id_buf_phys);
  ctrl->bounce = dma_alloc(NVME_MAX_TRANSFER, &ctrl->bounce_phys);
  if (ctrl->id_buf == NULL || ctrl->bounce == NULL) {
    nvme_free_controller(ctrl);
    return false;
  }

  if (!nvme_enable_controller(ctrl)) {
    printk("atto: nvme enable failed\n");
    nvme_free_controller(ctrl);
    return false;
  }

  if (!nvme_setup_io_queues(ctrl)) {
    printk("atto: nvme io queue setup failed\n");
    nvme_free_controller(ctrl);
    return false;
  }

  if (nvme_identify(ctrl, 0, NVME_IDENTIFY_CNS_CTRL) < 0) {
    printk("atto: nvme identify ctrl failed\n");
    nvme_free_controller(ctrl);
    return false;
  }

  nn = *(const uint32_t *)(ctrl->id_buf + 516);
  if (nn == 0)
    nn = 1;
  if (nn > 1)
    nn = 1;

  for (uint32_t nsid = 1; nsid <= nn; nsid++) {
    char name[16];

    name[0] = 'n';
    name[1] = 'v';
    name[2] = 'm';
    name[3] = 'e';
    name[4] = '0';
    name[5] = 'n';
    name[6] = (char)('0' + nsid);
    name[7] = '\0';

    if (nvme_init_namespace(ctrl, nsid, name))
      found = true;
  }

  if (!found) {
    nvme_free_controller(ctrl);
    return false;
  }

  return true;
}

bool nvme_init(void) {
  uint32_t index;
  bool found = false;

  for (index = 0; index < pci_device_count(); index++) {
    const struct pci_device *device = pci_get_device(index);

    if (device->class_code != NVME_CLASS_STORAGE ||
        device->subclass != NVME_SUBCLASS || device->prog_if != NVME_PROG_IF)
      continue;

    if (nvme_init_controller(device))
      found = true;
  }

  return found;
}
