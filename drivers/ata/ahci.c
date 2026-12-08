/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/ahci.h>
#include <atto/block.h>
#include <atto/cpu.h>
#include <atto/dma.h>
#include <atto/errno.h>
#include <atto/irq.h>
#include <atto/pci.h>
#include <atto/phys.h>
#include <atto/printk.h>
#include <atto/slab.h>
#include <atto/string.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AHCI_CLASS_STORAGE 0x01
#define AHCI_SUBCLASS_SATA 0x06
#define AHCI_PROG_IF_AHCI 0x01
#define AHCI_BAR_INDEX 5

#define AHCI_PORT_COUNT 32
#define AHCI_PORT_BASE 0x100
#define AHCI_PORT_SIZE 0x80
#define AHCI_TIMEOUT 10000000U
#define AHCI_BOUNCE_SIZE (64 * 1024)
#define AHCI_MAX_SECTORS 128

#define AHCI_GHC_AE (1U << 31)
#define AHCI_GHC_IE (1U << 1)

#define AHCI_PX_CMD_ST (1U << 0)
#define AHCI_PX_CMD_SUD (1U << 1)
#define AHCI_PX_CMD_POD (1U << 2)
#define AHCI_PX_CMD_FRE (1U << 4)
#define AHCI_PX_CMD_FR (1U << 14)
#define AHCI_PX_CMD_CR (1U << 15)

#define AHCI_PX_IS_TFES (1U << 30)
#define AHCI_PX_IS_HBFS (1U << 29)
#define AHCI_PX_IS_IFS (1U << 28)
#define AHCI_PX_TFD_ERR (1U << 0)
#define AHCI_PX_TFD_BSY (1U << 7)

#define AHCI_PX_SSTS_DET_MASK 0x0f
#define AHCI_PX_SSTS_DET_PRESENT 3

#define ATA_SIG_ATA 0x00000101
#define ATA_CMD_IDENTIFY 0xec
#define ATA_CMD_READ_DMA_EXT 0x25
#define ATA_CMD_WRITE_DMA_EXT 0x35

struct ahci_hba {
  volatile uint32_t cap;
  volatile uint32_t ghc;
  volatile uint32_t is;
  volatile uint32_t pi;
  volatile uint32_t vs;
  volatile uint32_t ccc_ctl;
  volatile uint32_t ccc_pts;
  volatile uint32_t em_loc;
  volatile uint32_t em_ctl;
  volatile uint32_t cap2;
  volatile uint32_t bohc;
};

struct ahci_port_regs {
  volatile uint32_t clb;
  volatile uint32_t clbu;
  volatile uint32_t fb;
  volatile uint32_t fbu;
  volatile uint32_t is;
  volatile uint32_t ie;
  volatile uint32_t cmd;
  volatile uint32_t rsv0;
  volatile uint32_t tfd;
  volatile uint32_t sig;
  volatile uint32_t ssts;
  volatile uint32_t sctl;
  volatile uint32_t serr;
  volatile uint32_t sact;
  volatile uint32_t ci;
  volatile uint32_t sntf;
  volatile uint32_t fbs;
  volatile uint32_t rsv1[11];
  volatile uint32_t vendor[4];
};

struct ahci_cmd_header {
  uint16_t flags;
  uint16_t prdtl;
  uint32_t prdbc;
  uint32_t ctba;
  uint32_t ctbau;
  uint32_t rsv[4];
};

struct ahci_prdt_entry {
  uint32_t dba;
  uint32_t dbau;
  uint32_t rsv;
  uint32_t dbc;
};

struct ahci_cmd_table {
  uint8_t cfis[64];
  uint8_t acmd[32];
  uint8_t rsv[32];
  struct ahci_prdt_entry prdt[1];
};

struct ahci_port {
  struct ahci_port_regs *regs;
  uint8_t *command_list;
  uint64_t command_list_phys;
  uint8_t *fis;
  uint64_t fis_phys;
  uint8_t *command_table;
  uint64_t command_table_phys;
  uint8_t *bounce;
  uint64_t bounce_phys;
  struct block_device block;
  volatile bool irq_done;
  volatile uint32_t irq_is;
  volatile uint32_t irq_tfd;
  bool use_irq;
};

struct ahci_controller {
  struct ahci_hba *hba;
  struct ahci_port *ports[AHCI_PORT_COUNT];
  bool use_irq;
  int irq_vector;
};

static bool wait_bits(volatile uint32_t *reg, uint32_t mask, bool set,
                      uint32_t timeout) {
  while (timeout-- > 0) {
    uint32_t value = *reg;

    if (set ? ((value & mask) == mask) : ((value & mask) == 0))
      return true;
    cpu_relax();
  }

  return false;
}

static bool wait_irq(struct ahci_port *port) {
  uint32_t timeout = AHCI_TIMEOUT;
  uint64_t flags = cpu_save_flags();
  bool done = false;

  cpu_enable_interrupts();
  while (timeout-- > 0) {
    if (port->irq_done) {
      done = true;
      break;
    }
    cpu_relax();
  }
  cpu_restore_flags(flags);
  return done;
}

static void ahci_irq(void *context) {
  struct ahci_controller *controller = context;
  uint32_t is = controller->hba->is;
  uint32_t index;

  if (is == 0)
    return;

  for (index = 0; index < AHCI_PORT_COUNT; index++) {
    struct ahci_port *port;

    if ((is & (1U << index)) == 0)
      continue;

    port = controller->ports[index];
    if (port == NULL)
      continue;

    port->irq_is = port->regs->is;
    port->irq_tfd = port->regs->tfd;
    port->regs->is = port->irq_is;
    port->irq_done = true;
  }

  controller->hba->is = is;
}

static struct ahci_port_regs *port_regs(struct ahci_hba *hba, uint32_t index) {
  return (struct ahci_port_regs *)((uint8_t *)hba + AHCI_PORT_BASE +
                                   index * AHCI_PORT_SIZE);
}

static bool port_stop(struct ahci_port *port) {
  struct ahci_port_regs *regs = port->regs;
  uint32_t command = regs->cmd;

  command &= ~(AHCI_PX_CMD_ST | AHCI_PX_CMD_FRE);
  regs->cmd = command;
  return wait_bits(&regs->cmd, AHCI_PX_CMD_CR | AHCI_PX_CMD_FR, false,
                   AHCI_TIMEOUT);
}

static bool port_start(struct ahci_port *port) {
  struct ahci_port_regs *regs = port->regs;
  uint32_t command;

  regs->clb = (uint32_t)port->command_list_phys;
  regs->clbu = (uint32_t)(port->command_list_phys >> 32);
  regs->fb = (uint32_t)port->fis_phys;
  regs->fbu = (uint32_t)(port->fis_phys >> 32);
  regs->serr = 0xffffffffu;
  regs->is = 0xffffffffu;

  command = regs->cmd;
  command |= AHCI_PX_CMD_FRE | AHCI_PX_CMD_SUD | AHCI_PX_CMD_POD;
  regs->cmd = command;
  command |= AHCI_PX_CMD_ST;
  regs->cmd = command;

  return wait_bits(&regs->cmd, AHCI_PX_CMD_CR, true, AHCI_TIMEOUT);
}

static void build_fis(uint8_t fis[20], uint8_t command, uint64_t lba,
                      uint16_t count, uint8_t device) {
  memset(fis, 0, 20);
  fis[0] = 0x27;
  fis[1] = 0x80;
  fis[2] = command;
  fis[4] = (uint8_t)(lba & 0xff);
  fis[5] = (uint8_t)((lba >> 8) & 0xff);
  fis[6] = (uint8_t)((lba >> 16) & 0xff);
  fis[7] = device;
  fis[8] = (uint8_t)((lba >> 24) & 0xff);
  fis[9] = (uint8_t)((lba >> 32) & 0xff);
  fis[10] = (uint8_t)((lba >> 40) & 0xff);
  fis[12] = (uint8_t)(count & 0xff);
  fis[13] = (uint8_t)((count >> 8) & 0xff);
}

static int issue_command(struct ahci_port *port, const uint8_t fis[20],
                         bool write, size_t bytes) {
  struct ahci_port_regs *regs = port->regs;
  struct ahci_cmd_header *header = (struct ahci_cmd_header *)port->command_list;
  struct ahci_cmd_table *table = (struct ahci_cmd_table *)port->command_table;
  uint32_t status;
  uint32_t tfd;

  if (bytes == 0 || bytes > AHCI_BOUNCE_SIZE)
    return -EIO;

  memset(header, 0, sizeof(*header));
  memset(table, 0, sizeof(*table));
  memcpy(table->cfis, fis, 20);
  header->flags = (uint16_t)(5 | (write ? (1U << 6) : 0));
  header->prdtl = 1;
  header->ctba = (uint32_t)port->command_table_phys;
  header->ctbau = (uint32_t)(port->command_table_phys >> 32);

  table->prdt[0].dba = (uint32_t)port->bounce_phys;
  table->prdt[0].dbau = (uint32_t)(port->bounce_phys >> 32);
  table->prdt[0].dbc = (uint32_t)(bytes - 1) | (1U << 31);

  regs->is = 0xffffffffu;
  port->irq_done = false;
  cpu_memory_barrier();
  regs->ci = 1;

  if (port->use_irq) {
    if (wait_irq(port)) {
      status = port->irq_is;
      tfd = port->irq_tfd;
    } else if ((regs->ci & 1U) == 0) {
      status = regs->is;
      tfd = regs->tfd;
    } else {
      return -ETIMEDOUT;
    }
  } else {
    if (!wait_bits(&regs->ci, 1, false, AHCI_TIMEOUT))
      return -ETIMEDOUT;
    status = regs->is;
    tfd = regs->tfd;
  }

  if ((status & (AHCI_PX_IS_TFES | AHCI_PX_IS_HBFS | AHCI_PX_IS_IFS)) != 0)
    return -EIO;
  if ((tfd & (AHCI_PX_TFD_ERR | AHCI_PX_TFD_BSY)) != 0)
    return -EIO;

  return 0;
}

static int ahci_transfer(struct ahci_port *port, uint64_t lba, void *buffer,
                         size_t count, bool write) {
  size_t done = 0;

  while (done < count) {
    uint8_t fis[20];
    size_t chunk = count - done;
    size_t bytes;
    int result;

    if (chunk > AHCI_MAX_SECTORS)
      chunk = AHCI_MAX_SECTORS;
    bytes = chunk * port->block.sector_size;
    if (bytes > AHCI_BOUNCE_SIZE)
      return -EIO;

    if (write)
      memcpy(port->bounce,
             (const uint8_t *)buffer + done * port->block.sector_size, bytes);

    build_fis(fis, write ? ATA_CMD_WRITE_DMA_EXT : ATA_CMD_READ_DMA_EXT,
              lba + done, (uint16_t)chunk, 0x40);
    result = issue_command(port, fis, write, bytes);
    if (result < 0)
      return result;

    if (!write)
      memcpy((uint8_t *)buffer + done * port->block.sector_size, port->bounce,
             bytes);

    done += chunk;
  }

  return 0;
}

static int ahci_read(struct block_device *device, uint64_t lba, void *buffer,
                     size_t count) {
  struct ahci_port *port = device->private_data;

  return ahci_transfer(port, lba, buffer, count, false);
}

static int ahci_write(struct block_device *device, uint64_t lba,
                      const void *buffer, size_t count) {
  struct ahci_port *port = device->private_data;

  return ahci_transfer(port, lba, (void *)buffer, count, true);
}

static const struct block_ops ahci_ops = {
    .read = ahci_read,
    .write = ahci_write,
};

static int identify_device(struct ahci_port *port) {
  uint8_t fis[20];
  const uint16_t *identity = (const uint16_t *)port->bounce;
  uint64_t sectors;
  int result;

  build_fis(fis, ATA_CMD_IDENTIFY, 0, 0, 0);
  result = issue_command(port, fis, false, 512);
  if (result < 0)
    return result;

  sectors = (uint64_t)identity[100] | ((uint64_t)identity[101] << 16) |
            ((uint64_t)identity[102] << 32) | ((uint64_t)identity[103] << 48);
  if (sectors == 0)
    sectors = (uint64_t)identity[60] | ((uint64_t)identity[61] << 16);
  if (sectors == 0)
    return -ENODEV;

  port->block.sectors = sectors;
  port->block.sector_size = 512;
  return 0;
}

static void free_port(struct ahci_port *port) {
  if (port == NULL)
    return;

  if (port->command_list != NULL)
    dma_free(port->command_list, ATTO_PAGE_SIZE);
  if (port->fis != NULL)
    dma_free(port->fis, ATTO_PAGE_SIZE);
  if (port->command_table != NULL)
    dma_free(port->command_table, ATTO_PAGE_SIZE);
  if (port->bounce != NULL)
    dma_free(port->bounce, AHCI_BOUNCE_SIZE);
  kfree(port);
}

static bool init_port(struct ahci_controller *controller, uint32_t index,
                      const char *name) {
  struct ahci_hba *hba = controller->hba;
  struct ahci_port_regs *regs = port_regs(hba, index);
  struct ahci_port *port;
  size_t length;

  if ((regs->ssts & AHCI_PX_SSTS_DET_MASK) != AHCI_PX_SSTS_DET_PRESENT)
    return false;
  if (regs->sig != ATA_SIG_ATA)
    return false;

  port = kmalloc(sizeof(*port));
  if (port == NULL)
    return false;
  memset(port, 0, sizeof(*port));
  port->regs = regs;
  port->block.sector_size = 512;

  port->command_list = dma_alloc(ATTO_PAGE_SIZE, &port->command_list_phys);
  port->fis = dma_alloc(ATTO_PAGE_SIZE, &port->fis_phys);
  port->command_table = dma_alloc(ATTO_PAGE_SIZE, &port->command_table_phys);
  port->bounce = dma_alloc(AHCI_BOUNCE_SIZE, &port->bounce_phys);
  if (port->command_list == NULL || port->fis == NULL ||
      port->command_table == NULL || port->bounce == NULL) {
    free_port(port);
    return false;
  }

  if (!port_stop(port) || !port_start(port)) {
    free_port(port);
    return false;
  }

  port->use_irq = controller->use_irq;
  controller->ports[index] = port;
  regs->ie = port->use_irq ? 0xffffffffu : 0;

  if (identify_device(port) < 0) {
    controller->ports[index] = NULL;
    free_port(port);
    return false;
  }

  length = strlen(name);
  if (length >= sizeof(port->block.name))
    length = sizeof(port->block.name) - 1;
  memcpy(port->block.name, name, length);
  port->block.name[length] = '\0';
  port->block.ops = &ahci_ops;
  port->block.private_data = port;

  if (!block_register(&port->block)) {
    controller->ports[index] = NULL;
    free_port(port);
    return false;
  }

  return true;
}

bool ahci_init(void) {
  uint32_t index;
  uint32_t found = 0;

  for (index = 0; index < pci_device_count(); index++) {
    const struct pci_device *device = pci_get_device(index);
    struct ahci_controller *controller;
    struct ahci_hba *hba;
    uint32_t implemented;
    uint32_t port;
    int vector;

    if (device->class_code != AHCI_CLASS_STORAGE ||
        device->subclass != AHCI_SUBCLASS_SATA ||
        device->prog_if != AHCI_PROG_IF_AHCI)
      continue;

    if (!pci_enable_memory(device) || !pci_enable_bus_master(device))
      continue;

    hba = pci_map_bar(device, AHCI_BAR_INDEX, NULL);
    if (hba == NULL)
      continue;

    controller = kmalloc(sizeof(*controller));
    if (controller == NULL)
      continue;
    memset(controller, 0, sizeof(*controller));
    controller->hba = hba;
    controller->irq_vector = -1;

    vector = irq_alloc(ahci_irq, controller);
    if (vector >= 0 && pci_msi_enable(device, (uint8_t)vector)) {
      controller->use_irq = true;
      controller->irq_vector = vector;
    } else if (vector >= 0) {
      irq_free(vector);
    }

    printk("atto: ahci %s\n",
           controller->use_irq ? "irq mode" : "polling mode");

    hba->ghc |= AHCI_GHC_AE;
    if (controller->use_irq)
      hba->ghc |= AHCI_GHC_IE;
    implemented = hba->pi;

    for (port = 0; port < AHCI_PORT_COUNT; port++) {
      char name[8];

      if ((implemented & (1U << port)) == 0)
        continue;
      if (found >= 26)
        break;

      name[0] = 's';
      name[1] = 'd';
      name[2] = (char)('a' + found);
      name[3] = '\0';
      length = 3;

      if (init_port(controller, port, name))
        found++;
    }

    if (!controller->use_irq)
      kfree(controller);
  }

  return true;
}
