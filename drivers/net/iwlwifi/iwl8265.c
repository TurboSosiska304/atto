/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

/*
 * Intel Wireless 8265 (8086:24fd) - stage A skeleton.
 *
 * Hardware sequences are based on the OpenBSD iwm driver (8000 family)
 * register definitions in if_iwmreg.h (BSD-licensed, see README.atto).
 * This C file is atto-native and does not copy OpenBSD .c code.
 *
 * NOT HARDWARE-VERIFIED. All hardware steps are bounded by timeouts and
 * fail safely.
 */

#include <atto/cpu.h>
#include <atto/dma.h>
#include <atto/errno.h>
#include <atto/irq.h>
#include <atto/iwl8265.h>
#include <atto/lapic.h>
#include <atto/mmio.h>
#include <atto/pci.h>
#include <atto/phys.h>
#include <atto/printk.h>
#include <atto/string.h>
#include <atto/vfs.h>

#include "../../third_party/openbsd-iwm/iwm_8265_port.h"
#include "iwl8265_fw.h"
#include "iwl8265_hw.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define IWL8265_VENDOR 0x8086U
#define IWL8265_DEVICE 0x24fdU

#define IWL8265_CMD_RING_SIZE 32U
#define IWL8265_RX_RING_SIZE 256U
#define IWL8265_CMD_BUF_SIZE 256U
#define IWL8265_RX_BUF_SIZE 4096U

#define IWL8265_TIMEOUT_SPINS 1000000U
#define IWL8265_FW_CHUNK_TIMEOUT 2000000U
/*
 * CPU/MMIO-bound backstop for the ALIVE wait. Firmware start runs with
 * interrupts disabled, so LAPIC timer ticks (IRQ-driven) may not advance;
 * this bound makes the wait provably terminating. No monotonic IRQ-off
 * time source exists in the tree (no TSC/HPET calibration).
 */
#define IWL8265_ALIVE_WAIT_ITERS 4000000U
#define IWL8265_MAX_FW_SECTIONS 64

/*
 * Conservative 32-bit DMA bound for legacy RX structures/buffers.
 * OpenBSD iwm does not request BUS_DMA_64BIT in if_iwm.c; keep addresses
 * below 4 GiB unless/until 64-bit DMA is proven.
 */
#define IWL8265_DMA_MAX_PHYS 0x100000000ULL

struct iwl8265_dma_ring {
  void *descs;
  uint64_t descs_phys;
  size_t descs_size;
  void *bufs;
  uint64_t bufs_phys;
  size_t bufs_size;
  uint16_t count;
  uint16_t head;
  uint16_t tail;
};

struct iwl_fw_section {
  const uint8_t *data;
  uint32_t len;
  uint32_t offset;
  uint32_t type;
};

/*
 * Legacy RX ring layout (OpenBSD iwm_nic_rx_legacy_init / if_iwmreg.h):
 * 256 receive buffers, queue size log 8, 4 KiB RBs.
 */
#define IWL8265_RX_BUFS 256
#define IWL8265_RX_QUEUE_LOG 8

struct iwl8265 {
  const struct pci_device *pci;
  volatile uint8_t *regs;
  size_t regs_size;
  int irq_vector;
  bool msi_enabled;
  volatile bool irq_pending;
  volatile uint64_t irq_count;
  volatile bool fw_chunk_done;
  struct iwl8265_dma_ring cmd;
  struct iwl8265_dma_ring rx;
  void *kw_page;
  uint64_t kw_page_phys;
  struct iwl_fw_summary fw;
  bool fw_loaded;
  bool fw_started;
  bool apm_ready;
  bool rfkill_hw;
  bool prph_ready;
  bool nic_ready;
  bool tx_ready;
  bool fw_load_ok;
  bool alive_seen;
  bool ltr_enabled;
  uint32_t int_mask;
  char fw_name[64];
  uint8_t *fw_image;
  size_t fw_image_size;
  struct iwl_fw_section sections[IWL8265_MAX_FW_SECTIONS];
  uint32_t section_count;
  struct iwl_fw_section sec_rt[IWL8265_MAX_FW_SECTIONS];
  uint32_t sec_rt_count;
  struct iwl_fw_section sec_init[IWL8265_MAX_FW_SECTIONS];
  uint32_t sec_init_count;
  /* Legacy RX (alive) */
  struct iwm_rb_status *rx_rb_status;
  uint64_t rx_rb_status_phys;
  uint32_t *rx_bd;
  uint64_t rx_bd_phys;
  uint8_t *rx_buf[IWL8265_RX_BUFS];
  uint64_t rx_buf_phys[IWL8265_RX_BUFS];
  uint16_t rx_read;
  bool rx_ready;
  uint32_t alive_status;
  uint32_t alive_error_table;
  uint32_t alive_log_table;
  uint32_t alive_scd_base;
};

static struct iwl8265 g_iwl8265;

#define IWL8265_MIN_BAR0_SIZE 0x100U

static bool iwl8265_can_access(const struct iwl8265 *dev, uint32_t offset,
                               uint32_t size) {
  if (dev == NULL || dev->regs == NULL)
    return false;
  if ((uint64_t)offset + (uint64_t)size > (uint64_t)dev->regs_size)
    return false;
  return true;
}

static uint32_t iwl_read32(struct iwl8265 *dev, uint32_t offset) {
  if (!iwl8265_can_access(dev, offset, sizeof(uint32_t)))
    return 0xffffffffU;
  return *(volatile uint32_t *)(dev->regs + offset);
}

static void iwl_write32(struct iwl8265 *dev, uint32_t offset, uint32_t value) {
  if (!iwl8265_can_access(dev, offset, sizeof(uint32_t)))
    return;
  *(volatile uint32_t *)(dev->regs + offset) = value;
  cpu_memory_barrier();
}

static void iwl_write8(struct iwl8265 *dev, uint32_t offset, uint8_t value) {
  if (!iwl8265_can_access(dev, offset, sizeof(uint8_t)))
    return;
  *(volatile uint8_t *)(dev->regs + offset) = value;
  cpu_memory_barrier();
}

/* OpenBSD iwm adapter glue (used by vendored/ported hardware-path code). */
uint32_t iwl8265_mmio_read32(struct iwl8265 *sc, uint32_t reg) {
  return iwl_read32(sc, reg);
}

void iwl8265_mmio_write32(struct iwl8265 *sc, uint32_t reg, uint32_t val) {
  iwl_write32(sc, reg, val);
}

void iwl8265_mmio_write8(struct iwl8265 *sc, uint32_t reg, uint8_t val) {
  iwl_write8(sc, reg, val);
}

static void iwl8265_rx_drain(struct iwl8265 *dev);

static void iwl8265_format_fh_int(char *buf, size_t size, uint32_t fh) {
  size_t n = 0;

  if (buf == NULL || size == 0)
    return;
  buf[0] = '\0';
  if ((fh & IWM_CSR_FH_INT_RX_MASK) != 0 && n + 5 < size) {
    buf[n++] = 'r';
    buf[n++] = 'x';
    buf[n++] = '0';
    buf[n++] = ' ';
    buf[n] = '\0';
  }
  if ((fh & IWM_CSR_FH_INT_TX_MASK) != 0 && n + 5 < size) {
    buf[n++] = 't';
    buf[n++] = 'x';
    buf[n++] = '0';
    buf[n++] = ' ';
    buf[n] = '\0';
  }
  if ((fh & IWM_CSR_FH_INT_ERR_MASK) != 0 && n + 4 < size) {
    buf[n++] = 'e';
    buf[n++] = 'r';
    buf[n++] = 'r';
    buf[n] = '\0';
  }
  if (n == 0) {
    buf[0] = '-';
    if (size > 1)
      buf[1] = '\0';
  } else if (n > 0 && buf[n - 1] == ' ') {
    buf[n - 1] = '\0';
  }
}

static void iwl8265_irq(void *context) {
  struct iwl8265 *dev = (struct iwl8265 *)context;
  uint32_t inta;
  uint32_t fh;
  static uint32_t last_rx_log_inta;
  static uint32_t last_rx_log_fh;
  static uint32_t last_rx_log_closed;
  static uint32_t last_rx_log_wptr;
  static bool rx_log_have;
  static bool alive_bit_logged;

  if (dev == NULL || dev->regs == NULL)
    return;

  inta = iwl_read32(dev, IWM_CSR_INT);
  if (inta == 0 || inta == 0xffffffffU)
    return;

  /* Ack. */
  iwl_write32(dev, IWM_CSR_INT, inta);
  fh = iwl_read32(dev, IWM_CSR_FH_INT_STATUS);
  if (fh != 0)
    iwl_write32(dev, IWM_CSR_FH_INT_STATUS, fh);

  if ((inta & IWM_CSR_INT_BIT_FH_TX) != 0)
    dev->fw_chunk_done = true;
  if ((inta & IWM_CSR_INT_BIT_FH_RX) != 0) {
    uint32_t closed = 0;
    uint32_t rbdcb_wptr = iwl_read32(dev, IWM_FH_RSCSR_CHNL0_RBDCB_WPTR_REG);

    if (dev->rx_rb_status != NULL)
      closed = (uint32_t)dev->rx_rb_status->closed_rb_num;
    if (!rx_log_have || inta != last_rx_log_inta || fh != last_rx_log_fh ||
        closed != last_rx_log_closed || rbdcb_wptr != last_rx_log_wptr) {
      char fh_name[24];
      iwl8265_format_fh_int(fh_name, sizeof(fh_name), fh);
      printk("atto: iwl8265 fh_rx csr_int=0x%x fh_int=0x%x(%s) closed=%u "
             "rbdcb_wptr=0x%x\n",
             (unsigned int)inta, (unsigned int)fh, fh_name,
             (unsigned int)closed, (unsigned int)rbdcb_wptr);
      last_rx_log_inta = inta;
      last_rx_log_fh = fh;
      last_rx_log_closed = closed;
      last_rx_log_wptr = rbdcb_wptr;
      rx_log_have = true;
    }
    iwl8265_rx_drain(dev);
  }
  if ((inta & IWM_CSR_INT_BIT_ALIVE) != 0 && !dev->alive_seen) {
    /*
     * Do not treat the CSR bit as alive proof. OpenBSD iwm_notif_intr()
     * marks alive only after parsing an IWM_ALIVE RX notification with
     * status IWM_ALIVE_STATUS_OK (0xCAFE).
     */
    iwl8265_rx_drain(dev);
    if (!dev->alive_seen && !alive_bit_logged) {
      uint32_t closed = 0;
      if (dev->rx_rb_status != NULL)
        closed = (uint32_t)dev->rx_rb_status->closed_rb_num;
      printk("atto: iwl8265 alive bit set but no valid packet int=0x%x "
             "fh=0x%x closed=%u\n",
             (unsigned int)inta, (unsigned int)fh, (unsigned int)closed);
      alive_bit_logged = true;
    }
  }

  dev->irq_pending = true;
  dev->irq_count++;
}

static void iwl8265_dump_state(struct iwl8265 *dev) {
  uint32_t hw_rev = 0;
  uint32_t gp = 0;
  uint32_t inta_mask = 0;

  if (dev == NULL || dev->regs == NULL) {
    printk("atto: iwl8265 diag: not mapped\n");
    return;
  }

  hw_rev = iwl_read32(dev, IWM_CSR_HW_REV);
  gp = iwl_read32(dev, IWM_CSR_GP_CNTRL);
  inta_mask = iwl_read32(dev, IWM_CSR_INT_MASK);

  printk("atto: iwl8265 diag pci=%02x:%02x.%x id=%04x:%04x\n",
         (unsigned int)dev->pci->bus, (unsigned int)dev->pci->slot,
         (unsigned int)dev->pci->function, (unsigned int)dev->pci->vendor_id,
         (unsigned int)dev->pci->device_id);
  printk("atto: iwl8265 diag bar0=%p size=0x%lx msi=%s vector=%d irqs=%lu\n",
         (void *)dev->regs, (unsigned long)dev->regs_size,
         dev->msi_enabled ? "on" : "off", dev->irq_vector,
         (unsigned long)dev->irq_count);
  printk("atto: iwl8265 diag hw_rev=0x%x gp_cntrl=0x%x int_mask=0x%x\n",
         (unsigned int)hw_rev, (unsigned int)gp, (unsigned int)inta_mask);
  printk("atto: iwl8265 diag fw_loaded=%s fw_started=%s name=%s\n",
         dev->fw_loaded ? "yes" : "no", dev->fw_started ? "yes" : "no",
         dev->fw_name[0] != '\0' ? dev->fw_name : "(none)");
  printk("atto: iwl8265 diag steps apm=%s prph=%s nic=%s load=%s alive=%s "
         "sections=%u\n",
         dev->apm_ready ? "yes" : "no", dev->prph_ready ? "yes" : "no",
         dev->nic_ready ? "yes" : "no", dev->fw_load_ok ? "yes" : "no",
         dev->alive_seen ? "yes" : "no", (unsigned int)dev->section_count);
  printk(
      "atto: iwl8265 diag rx ready=%s read=%u closed=%u status=0x%x err=0x%x "
      "log=0x%x scd=0x%x\n",
      dev->rx_ready ? "yes" : "no", (unsigned int)dev->rx_read,
      (unsigned int)(dev->rx_rb_status ? dev->rx_rb_status->closed_rb_num : 0),
      (unsigned int)dev->alive_status, (unsigned int)dev->alive_error_table,
      (unsigned int)dev->alive_log_table, (unsigned int)dev->alive_scd_base);
  if (dev->fw_loaded) {
    printk("atto: iwl8265 diag fw hdr major=%u minor=%u api=%u build=0x%x "
           "tlvs=%u\n",
           (unsigned int)dev->fw.major, (unsigned int)dev->fw.minor,
           (unsigned int)dev->fw.api, (unsigned int)dev->fw.build,
           (unsigned int)dev->fw.tlv_count);
    if (dev->fw.has_fw_version) {
      printk("atto: iwl8265 diag fw ver major=%u minor=%u api=%u\n",
             (unsigned int)dev->fw.fw_ver_major,
             (unsigned int)dev->fw.fw_ver_minor,
             (unsigned int)dev->fw.fw_ver_api);
    }
    printk("atto: iwl8265 diag fw sections inst=%u data=%u init=%u "
           "init_data=%u boot=%u paging=%u cpu=%u\n",
           (unsigned int)dev->fw.inst_sections,
           (unsigned int)dev->fw.data_sections,
           (unsigned int)dev->fw.init_sections,
           (unsigned int)dev->fw.init_data_sections,
           (unsigned int)dev->fw.boot_sections,
           (unsigned int)dev->fw.paging_sections,
           (unsigned int)dev->fw.num_of_cpu);
    printk("atto: iwl8265 diag fw sec rt=%u(%u) init=%u(%u) wowlan=%u(%u) "
           "rtf=%u(%u)\n",
           (unsigned int)dev->fw.sec_rt_sections,
           (unsigned int)dev->fw.sec_rt_bytes,
           (unsigned int)dev->fw.sec_init_sections,
           (unsigned int)dev->fw.sec_init_bytes,
           (unsigned int)dev->fw.sec_wowlan_sections,
           (unsigned int)dev->fw.sec_wowlan_bytes,
           (unsigned int)dev->fw.sec_rtf_sections,
           (unsigned int)dev->fw.sec_rtf_bytes);
  }
}

static void iwl8265_free_ring(struct iwl8265_dma_ring *ring) {
  if (ring->descs != NULL) {
    dma_free(ring->descs, ring->descs_size);
    ring->descs = NULL;
  }
  if (ring->bufs != NULL) {
    dma_free(ring->bufs, ring->bufs_size);
    ring->bufs = NULL;
  }
  ring->descs_phys = 0;
  ring->bufs_phys = 0;
  ring->descs_size = 0;
  ring->bufs_size = 0;
  ring->count = 0;
  ring->head = 0;
  ring->tail = 0;
}

static bool iwl8265_alloc_ring(struct iwl8265_dma_ring *ring, uint16_t count,
                               size_t desc_size, size_t buf_size) {
  size_t descs_size = (size_t)count * desc_size;
  size_t bufs_size = (size_t)count * buf_size;

  ring->descs = dma_alloc(descs_size, &ring->descs_phys);
  if (ring->descs == NULL)
    return false;
  ring->descs_size = descs_size;

  ring->bufs = dma_alloc(bufs_size, &ring->bufs_phys);
  if (ring->bufs == NULL) {
    iwl8265_free_ring(ring);
    return false;
  }
  ring->bufs_size = bufs_size;
  ring->count = count;
  return true;
}

static int iwl8265_load_firmware_file(struct iwl8265 *dev, const char *path) {
  struct vfs_node *node;
  uint8_t *buf;
  size_t size;
  int rc;

  if (dev == NULL || path == NULL)
    return -EINVAL;

  node = vfs_lookup(path);
  if (node == NULL) {
    printk("atto: iwl8265 firmware not found: %s\n", path);
    return -ENOENT;
  }
  if (node->type != VFS_FILE || node->size == 0) {
    printk("atto: iwl8265 firmware invalid node: %s\n", path);
    return -EINVAL;
  }

  size = node->size;
  buf = (uint8_t *)dma_alloc(size, NULL);
  if (buf == NULL) {
    if (node->data == NULL)
      return -ENOMEM;
    /* Fall back: parse in place (initramfs-backed node). */
    buf = node->data;
  } else if (node->data != NULL) {
    memcpy(buf, node->data, size);
  } else {
    int n = vfs_read(node, buf, size, 0);
    if (n < 0 || (size_t)n != size) {
      printk("atto: iwl8265 firmware read failed: %s rc=%d\n", path, n);
      dma_free(buf, size);
      return -EIO;
    }
  }

  rc = iwl_fw_parse(buf, size, &dev->fw);
  if (rc != 0) {
    printk("atto: iwl8265 firmware parse failed: %s rc=%d size=%lu\n", path, rc,
           (unsigned long)size);
    if (buf != node->data)
      dma_free(buf, size);
    return -EINVAL;
  }

  dev->fw_loaded = true;
  {
    size_t n = 0;
    while (path[n] != '\0' && n + 1 < sizeof(dev->fw_name)) {
      dev->fw_name[n] = path[n];
      n++;
    }
    dev->fw_name[n] = '\0';
  }

  printk("atto: iwl8265 firmware parsed %s size=%lu major=%u minor=%u api=%u "
         "build=0x%x tlvs=%u\n",
         path, (unsigned long)size, (unsigned int)dev->fw.major,
         (unsigned int)dev->fw.minor, (unsigned int)dev->fw.api,
         (unsigned int)dev->fw.build, (unsigned int)dev->fw.tlv_count);
  printk(
      "atto: iwl8265 firmware sections inst=%u data=%u init=%u init_data=%u "
      "boot=%u paging=%u cpu=%u\n",
      (unsigned int)dev->fw.inst_sections, (unsigned int)dev->fw.data_sections,
      (unsigned int)dev->fw.init_sections,
      (unsigned int)dev->fw.init_data_sections,
      (unsigned int)dev->fw.boot_sections,
      (unsigned int)dev->fw.paging_sections, (unsigned int)dev->fw.num_of_cpu);

  /* Keep image for section loading (stage A bring-up attempt). */
  dev->fw_image = buf;
  dev->fw_image_size = size;
  {
    struct iwl_fw_section_info infos[IWL8265_MAX_FW_SECTIONS];
    uint32_t count = 0;
    uint32_t i;
    int src;

    /* Reference: OpenBSD iwm_firmware_store_section() stores into per-type
     * fw_sects[type] arrays, preserving order (including separators). */
    dev->sec_init_count = 0;
    dev->sec_rt_count = 0;
    dev->section_count = 0;

    src = iwl_fw_collect_sections(buf, size, IWL_UCODE_TLV_SEC_INIT, infos,
                                  IWL8265_MAX_FW_SECTIONS, &count);
    if (src == 0) {
      dev->sec_init_count = count;
      for (i = 0; i < count; i++) {
        dev->sec_init[i].data = infos[i].data;
        dev->sec_init[i].len = infos[i].len;
        dev->sec_init[i].offset = infos[i].offset;
        dev->sec_init[i].type = infos[i].type;
      }
    } else {
      printk("atto: iwl8265 firmware section collect failed type=0x%x rc=%d\n",
             (unsigned int)IWL_UCODE_TLV_SEC_INIT, src);
    }
    printk("atto: iwl8265 fw image type=0x%x sections=%u\n",
           (unsigned int)IWL_UCODE_TLV_SEC_INIT,
           (unsigned int)dev->sec_init_count);

    src = iwl_fw_collect_sections(buf, size, IWL_UCODE_TLV_SEC_RT, infos,
                                  IWL8265_MAX_FW_SECTIONS, &count);
    if (src == 0) {
      dev->sec_rt_count = count;
      for (i = 0; i < count; i++) {
        dev->sec_rt[i].data = infos[i].data;
        dev->sec_rt[i].len = infos[i].len;
        dev->sec_rt[i].offset = infos[i].offset;
        dev->sec_rt[i].type = infos[i].type;
      }
    } else {
      printk("atto: iwl8265 firmware section collect failed type=0x%x rc=%d\n",
             (unsigned int)IWL_UCODE_TLV_SEC_RT, src);
    }
    printk("atto: iwl8265 fw image type=0x%x sections=%u\n",
           (unsigned int)IWL_UCODE_TLV_SEC_RT, (unsigned int)dev->sec_rt_count);

    printk(
        "atto: iwl8265 fw tlv init_errlog_ptr=%s0x%x runt_errlog_ptr=%s0x%x\n",
        dev->fw.has_init_errlog_ptr ? "" : "none:",
        (unsigned int)dev->fw.init_errlog_ptr,
        dev->fw.has_runt_errlog_ptr ? "" : "none:",
        (unsigned int)dev->fw.runt_errlog_ptr);
    printk("atto: iwl8265 fw tlv init_evtlog_ptr=%s0x%x size=%s%u "
           "runt_evtlog_ptr=%s0x%x size=%s%u\n",
           dev->fw.has_init_evtlog_ptr ? "" : "none:",
           (unsigned int)dev->fw.init_evtlog_ptr,
           dev->fw.has_init_evtlog_size ? "" : "none:",
           (unsigned int)dev->fw.init_evtlog_size,
           dev->fw.has_runt_evtlog_ptr ? "" : "none:",
           (unsigned int)dev->fw.runt_evtlog_ptr,
           dev->fw.has_runt_evtlog_size ? "" : "none:",
           (unsigned int)dev->fw.runt_evtlog_size);
  }
  return 0;
}

static bool iwl8265_hw_stop(struct iwl8265 *dev) {
  /* Mask and ack interrupts; do not touch device further if not mapped. */
  if (dev == NULL || dev->regs == NULL)
    return false;

  iwl_write32(dev, IWM_CSR_INT_MASK, 0);
  iwl_write32(dev, IWM_CSR_INT, 0xffffffffU);
  iwl_write32(dev, IWM_CSR_FH_INT_STATUS, 0xffffffffU);
  return true;
}

static bool iwl8265_poll(struct iwl8265 *dev, uint32_t offset, uint32_t mask,
                         uint32_t want, uint32_t timeout) {
  uint32_t i;

  for (i = 0; i < timeout; i++) {
    if ((iwl_read32(dev, offset) & mask) == want)
      return true;
    cpu_relax();
  }
  return false;
}

static void iwl8265_set_bits(struct iwl8265 *dev, uint32_t off, uint32_t bits) {
  iwl_write32(dev, off, iwl_read32(dev, off) | bits);
}

static void iwl8265_clear_bits(struct iwl8265 *dev, uint32_t off,
                               uint32_t bits) {
  iwl_write32(dev, off, iwl_read32(dev, off) & ~bits);
}

static bool iwl8265_nic_lock(struct iwl8265 *dev) {
  uint32_t i;

  iwl8265_set_bits(dev, IWM_CSR_GP_CNTRL,
                   IWM_CSR_GP_CNTRL_REG_FLAG_MAC_ACCESS_REQ);
  /* 8000 family: small delay after access request (reference: DELAY(2)). */
  for (i = 0; i < 2000; i++)
    cpu_relax();

  if (iwl8265_poll(dev, IWM_CSR_GP_CNTRL,
                   IWM_CSR_GP_CNTRL_REG_VAL_MAC_ACCESS_EN |
                       IWM_CSR_GP_CNTRL_REG_FLAG_MAC_CLOCK_READY |
                       IWM_CSR_GP_CNTRL_REG_FLAG_GOING_TO_SLEEP,
                   IWM_CSR_GP_CNTRL_REG_VAL_MAC_ACCESS_EN |
                       IWM_CSR_GP_CNTRL_REG_FLAG_MAC_CLOCK_READY,
                   IWL8265_TIMEOUT_SPINS)) {
    return true;
  }

  printk("atto: iwl8265 nic_lock timeout gp=0x%x\n",
         (unsigned int)iwl_read32(dev, IWM_CSR_GP_CNTRL));
  return false;
}

static void iwl8265_nic_unlock(struct iwl8265 *dev) {
  iwl8265_clear_bits(dev, IWM_CSR_GP_CNTRL,
                     IWM_CSR_GP_CNTRL_REG_FLAG_MAC_ACCESS_REQ);
}

static uint32_t iwl8265_prph_read(struct iwl8265 *dev, uint32_t addr) {
  iwl_write32(dev, IWM_HBUS_TARG_PRPH_RADDR,
              ((addr & 0x000fffffU) | (3U << 24)));
  (void)iwl_read32(dev, IWM_HBUS_TARG_PRPH_RADDR);
  return iwl_read32(dev, IWM_HBUS_TARG_PRPH_RDAT);
}

static void iwl8265_prph_write(struct iwl8265 *dev, uint32_t addr,
                               uint32_t val) {
  iwl_write32(dev, IWM_HBUS_TARG_PRPH_WADDR,
              ((addr & 0x000fffffU) | (3U << 24)));
  (void)iwl_read32(dev, IWM_HBUS_TARG_PRPH_WADDR);
  iwl_write32(dev, IWM_HBUS_TARG_PRPH_WDAT, val);
}

static void iwl8265_log_gp_cntrl(struct iwl8265 *dev, const char *tag) {
  uint32_t v = iwl_read32(dev, IWM_CSR_GP_CNTRL);

  printk("atto: iwl8265 %s gp_cntrl=0x%x clock_ready=%u init_done=%u "
         "mac_access_req=%u going_to_sleep=%u hw_rfkill_sw=%u\n",
         tag, (unsigned int)v,
         (unsigned int)((v & IWM_CSR_GP_CNTRL_REG_FLAG_MAC_CLOCK_READY) != 0U),
         (unsigned int)((v & IWM_CSR_GP_CNTRL_REG_FLAG_INIT_DONE) != 0U),
         (unsigned int)((v & IWM_CSR_GP_CNTRL_REG_FLAG_MAC_ACCESS_REQ) != 0U),
         (unsigned int)((v & IWM_CSR_GP_CNTRL_REG_FLAG_GOING_TO_SLEEP) != 0U),
         (unsigned int)((v & IWM_CSR_GP_CNTRL_REG_FLAG_HW_RF_KILL_SW) != 0U));
}

/*
 * Reference: OpenBSD if_iwm.c v1.419 iwm_check_rfkill().
 * "documentation" says HW_RF_KILL_SW indicates platform RF-Kill switch, but
 * apparently when it's off, it's on: bit clear => rfkill asserted.
 */
static bool iwl8265_check_rfkill(struct iwl8265 *dev) {
  uint32_t v;
  bool rv;

  v = iwl_read32(dev, IWM_CSR_GP_CNTRL);
  rv = (v & IWM_CSR_GP_CNTRL_REG_FLAG_HW_RF_KILL_SW) == 0U;
  dev->rfkill_hw = rv;
  printk("atto: iwl8265 rfkill hw=%s gp_cntrl=0x%x\n", rv ? "yes" : "no",
         (unsigned int)v);
  return rv;
}

/*
 * Reference: OpenBSD if_iwm.c v1.419 iwm_enable_rfkill_int() (non-MSIX path).
 */
static void iwl8265_enable_rfkill_int(struct iwl8265 *dev) {
  dev->int_mask = IWM_CSR_INT_BIT_RF_KILL;
  iwl_write32(dev, IWM_CSR_INT_MASK, dev->int_mask);
}

static uint8_t iwl8265_find_pcie_cap(struct iwl8265 *dev) {
  uint32_t reg;
  uint8_t off;

  reg = pci_config_read32(dev->pci->bus, dev->pci->slot, dev->pci->function,
                          0x34);
  off = (uint8_t)(reg & 0xfcU);
  while (off != 0U) {
    uint32_t cap = pci_config_read32(dev->pci->bus, dev->pci->slot,
                                     dev->pci->function, off);
    if ((cap & 0xffU) == 0x10U)
      return off;
    off = (uint8_t)((cap >> 8) & 0xfcU);
  }
  return 0;
}

static int iwl8265_prph_set_bits(struct iwl8265 *dev, uint32_t reg,
                                 uint32_t bits) {
  if (!iwl8265_nic_lock(dev))
    return -ETIMEDOUT;
  iwl8265_prph_write(dev, reg, iwl8265_prph_read(dev, reg) | bits);
  iwl8265_nic_unlock(dev);
  return 0;
}

/*
 * Verbatim logic from OpenBSD if_iwm.c v1.419 iwm_apm_config(), adapted only
 * for atto register/PCI accessors and printk.
 */
static void iwl8265_apm_config(struct iwl8265 *dev) {
  uint32_t lctl;
  uint32_t cap;
  uint8_t pcie_cap;

  /*
   * HW bug W/A for instability in PCIe bus L0S->L1 transition.
   * Check if BIOS (or OS) enabled L1-ASPM on this device.
   * If so (likely), disable L0S, so device moves directly L0->L1;
   *    costs negligible amount of power savings.
   * If not (unlikely), enable L0S, so there is at least some
   *    power savings, even without L1.
   */
  pcie_cap = iwl8265_find_pcie_cap(dev);
  if (pcie_cap == 0)
    return;

  lctl = pci_config_read32(dev->pci->bus, dev->pci->slot, dev->pci->function,
                           (uint8_t)(pcie_cap + IWM_PCI_PCIE_LCSR));
  if ((lctl & IWM_PCI_PCIE_LCSR_ASPM_L1) != 0U) {
    iwl8265_set_bits(dev, IWM_CSR_GIO_REG, IWM_CSR_GIO_REG_VAL_L0S_ENABLED);
  } else {
    iwl8265_clear_bits(dev, IWM_CSR_GIO_REG, IWM_CSR_GIO_REG_VAL_L0S_ENABLED);
  }

  cap = pci_config_read32(dev->pci->bus, dev->pci->slot, dev->pci->function,
                          (uint8_t)(pcie_cap + IWM_PCI_PCIE_DCSR2));
  dev->ltr_enabled = ((cap & IWM_PCI_PCIE_DCSR2_LTREN) != 0U);
  printk("atto: iwl8265 L1 %sabled - LTR %sabled\n",
         (lctl & IWM_PCI_PCIE_LCSR_ASPM_L1) ? "En" : "Dis",
         dev->ltr_enabled ? "En" : "Dis");
}

/*
 * Verbatim logic from OpenBSD if_iwm.c v1.419 iwm_apm_init(), adapted only
 * for atto register/PCI accessors and printk. 8265 is device family 8000.
 */
static int iwl8265_apm_init(struct iwl8265 *dev) {
  int err = 0;

  /* Disable L0S exit timer (platform NMI workaround) */
  if (0) { /* 8265 is 8000 family, not < 8000 */
    iwl8265_set_bits(dev, IWM_CSR_GIO_CHICKEN_BITS,
                     IWM_CSR_GIO_CHICKEN_BITS_REG_BIT_DIS_L0S_EXIT_TIMER);
  }

  /*
   * Disable L0s without affecting L1;
   *  don't wait for ICH L0s (ICH bug W/A)
   */
  iwl8265_set_bits(dev, IWM_CSR_GIO_CHICKEN_BITS,
                   IWM_CSR_GIO_CHICKEN_BITS_REG_BIT_L1A_NO_L0S_RX);

  /* Set FH wait threshold to maximum (HW error during stress W/A) */
  iwl8265_set_bits(dev, IWM_CSR_DBG_HPET_MEM_REG, IWM_CSR_DBG_HPET_MEM_REG_VAL);

  /*
   * Enable HAP INTA (interrupt from management bus) to
   * wake device's PCI Express link L1a -> L0s
   */
  iwl8265_set_bits(dev, IWM_CSR_HW_IF_CONFIG_REG,
                   IWM_CSR_HW_IF_CONFIG_REG_BIT_HAP_WAKE_L1A);

  iwl8265_apm_config(dev);

#if 0 /* not for 7k/8k */
  /* Configure analog phase-lock-loop before activating to D0A */
  if (trans->cfg->base_params->pll_cfg_val)
    IWM_SETBITS(trans, IWM_CSR_ANA_PLL_CFG,
                trans->cfg->base_params->pll_cfg_val);
#endif

  /*
   * Set "initialization complete" bit to move adapter from
   * D0U* --> D0A* (powered-up active) state.
   */
  iwl8265_set_bits(dev, IWM_CSR_GP_CNTRL, IWM_CSR_GP_CNTRL_REG_FLAG_INIT_DONE);

  /*
   * Wait for clock stabilization; once stabilized, access to
   * device-internal resources is supported, e.g. iwm_write_prph()
   * and accesses to uCode SRAM.
   */
  if (!iwl8265_poll(dev, IWM_CSR_GP_CNTRL,
                    IWM_CSR_GP_CNTRL_REG_FLAG_MAC_CLOCK_READY,
                    IWM_CSR_GP_CNTRL_REG_FLAG_MAC_CLOCK_READY, 25000)) {
    printk("atto: iwl8265 apm init: timeout waiting for clock stabilization\n");
    err = -ETIMEDOUT;
    goto out;
  }

  if (0) { /* host_interrupt_operation_mode: not used on 8265 bring-up */
    /*
     * This is a bit of an abuse - This is needed for 7260 / 3160
     * only check host_interrupt_operation_mode even if this is
     * not related to host_interrupt_operation_mode.
     *
     * Enable the oscillator to count wake up time for L1 exit. This
     * consumes slightly more power (100uA) - but allows to be sure
     * that we wake up from L1 on time.
     *
     * This looks weird: read twice the same register, discard the
     * value, set a bit, and yet again, read that same register
     * just to discard the value. But that's the way the hardware
     * seems to like it.
     */
    if (iwl8265_nic_lock(dev)) {
      (void)iwl8265_prph_read(dev, IWM_OSC_CLK);
      (void)iwl8265_prph_read(dev, IWM_OSC_CLK);
      iwl8265_nic_unlock(dev);
    }
    err = iwl8265_prph_set_bits(dev, IWM_OSC_CLK, IWM_OSC_CLK_FORCE_CONTROL);
    if (err != 0)
      goto out;
    if (iwl8265_nic_lock(dev)) {
      (void)iwl8265_prph_read(dev, IWM_OSC_CLK);
      (void)iwl8265_prph_read(dev, IWM_OSC_CLK);
      iwl8265_nic_unlock(dev);
    }
  }

  /*
   * Enable DMA clock and wait for it to stabilize.
   *
   * Write to "CLK_EN_REG"; "1" bits enable clocks, while "0" bits
   * do not disable clocks.  This preserves any hardware bits already
   * set by default in "CLK_CTRL_REG" after reset.
   */
  if (0) { /* IWM_DEVICE_FAMILY_7000 only */
    if (iwl8265_nic_lock(dev)) {
      iwl8265_prph_write(dev, IWM_APMG_CLK_EN_REG,
                         IWM_APMG_CLK_VAL_DMA_CLK_RQT);
      iwl8265_nic_unlock(dev);
    }
    /* DELAY(20) */
    {
      volatile uint32_t d;
      for (d = 0; d < 20000U; d++)
        cpu_relax();
    }

    /* Disable L1-Active */
    err = iwl8265_prph_set_bits(dev, IWM_APMG_PCIDEV_STT_REG,
                                IWM_APMG_PCIDEV_STT_VAL_L1_ACT_DIS);
    if (err != 0)
      goto out;

    /* Clear the interrupt in APMG if the NIC is in RFKILL */
    if (iwl8265_nic_lock(dev)) {
      iwl8265_prph_write(dev, IWM_APMG_RTC_INT_STT_REG,
                         IWM_APMG_RTC_INT_STT_RFKILL);
      iwl8265_nic_unlock(dev);
    }
  }
out:
  if (err != 0) {
    printk("atto: iwl8265 apm init error %d\n", err);
    return err;
  }
  dev->apm_ready = true;
  printk("atto: iwl8265 apm init ok gp=0x%x\n",
         (unsigned int)iwl_read32(dev, IWM_CSR_GP_CNTRL));
  return 0;
}

static bool iwl8265_wait_fw_chunk(struct iwl8265 *dev) {
  uint32_t i;

  for (i = 0; i < IWL8265_FW_CHUNK_TIMEOUT; i++) {
    uint32_t inta = iwl_read32(dev, IWM_CSR_INT);
    if ((inta & IWM_CSR_INT_BIT_FH_TX) != 0) {
      iwl_write32(dev, IWM_CSR_INT, IWM_CSR_INT_BIT_FH_TX);
      dev->fw_chunk_done = true;
      return true;
    }
    if (dev->fw_chunk_done)
      return true;
    cpu_relax();
  }
  printk("atto: iwl8265 fw chunk timeout int=0x%x fh=0x%x\n",
         (unsigned int)iwl_read32(dev, IWM_CSR_INT),
         (unsigned int)iwl_read32(dev, IWM_CSR_FH_INT_STATUS));
  return false;
}

static int iwl8265_load_chunk(struct iwl8265 *dev, uint32_t dst_addr,
                              const uint8_t *chunk, uint32_t byte_cnt) {
  void *dma_buf;
  uint64_t phys = 0;
  static bool logged_phys;

  if (chunk == NULL || byte_cnt == 0 || byte_cnt > IWM_FH_MEM_TB_MAX_LENGTH)
    return -EINVAL;

  dma_buf = dma_alloc(byte_cnt, &phys);
  if (dma_buf == NULL)
    return -ENOMEM;
  memcpy(dma_buf, chunk, byte_cnt);
  if (!logged_phys) {
    printk("atto: iwl8265 ucode dma src phys=0x%lx len=%u (first chunk)\n",
           (unsigned long)phys, (unsigned int)byte_cnt);
    logged_phys = true;
  }

  if (dst_addr >= IWM_FW_MEM_EXTENDED_START &&
      dst_addr <= IWM_FW_MEM_EXTENDED_END) {
    if (!iwl8265_nic_lock(dev)) {
      dma_free(dma_buf, byte_cnt);
      return -ETIMEDOUT;
    }
    iwl8265_prph_write(dev, IWM_LMPM_CHICK, IWM_LMPM_CHICK_EXTENDED_ADDR_SPACE);
    iwl8265_nic_unlock(dev);
  }

  dev->fw_chunk_done = false;
  if (!iwl8265_nic_lock(dev)) {
    dma_free(dma_buf, byte_cnt);
    return -ETIMEDOUT;
  }

  iwl_write32(dev, IWM_FH_TCSR_CHNL_TX_CONFIG_REG(IWM_FH_SRVC_CHNL),
              IWM_FH_TCSR_TX_CONFIG_REG_VAL_DMA_CHNL_PAUSE);
  (void)iwl_read32(dev, IWM_FH_TCSR_CHNL_TX_CONFIG_REG(IWM_FH_SRVC_CHNL));
  iwl_write32(dev, IWM_FH_SRVC_CHNL_SRAM_ADDR_REG(IWM_FH_SRVC_CHNL), dst_addr);
  iwl_write32(dev, IWM_FH_TFDIB_CTRL0_REG(IWM_FH_SRVC_CHNL),
              (uint32_t)phys & IWM_FH_MEM_TFDIB_DRAM_ADDR_LSB_MSK);
  iwl_write32(dev, IWM_FH_TFDIB_CTRL1_REG(IWM_FH_SRVC_CHNL),
              ((uint32_t)(phys >> 32) << IWM_FH_MEM_TFDIB_REG1_ADDR_BITSHIFT) |
                  byte_cnt);
  iwl_write32(dev, IWM_FH_TCSR_CHNL_TX_BUF_STS_REG(IWM_FH_SRVC_CHNL),
              (1U << IWM_FH_TCSR_CHNL_TX_BUF_STS_REG_POS_TB_NUM) |
                  (1U << IWM_FH_TCSR_CHNL_TX_BUF_STS_REG_POS_TB_IDX) |
                  IWM_FH_TCSR_CHNL_TX_BUF_STS_REG_VAL_TFDB_VALID);
  iwl_write32(dev, IWM_FH_TCSR_CHNL_TX_CONFIG_REG(IWM_FH_SRVC_CHNL),
              IWM_FH_TCSR_TX_CONFIG_REG_VAL_DMA_CHNL_ENABLE |
                  IWM_FH_TCSR_TX_CONFIG_REG_VAL_DMA_CREDIT_DISABLE |
                  IWM_FH_TCSR_TX_CONFIG_REG_VAL_CIRQ_HOST_ENDTFD);
  iwl8265_nic_unlock(dev);

  if (!iwl8265_wait_fw_chunk(dev)) {
    dma_free(dma_buf, byte_cnt);
    return -ETIMEDOUT;
  }

  dma_free(dma_buf, byte_cnt);
  return 0;
}

static int iwl8265_load_section(struct iwl8265 *dev, uint32_t dst_addr,
                                const uint8_t *section, uint32_t byte_cnt) {
  uint32_t offset = 0;

  if (section == NULL)
    return -EINVAL;

  while (offset < byte_cnt) {
    uint32_t len = byte_cnt - offset;
    int rc;
    if (len > IWM_FH_MEM_TB_MAX_LENGTH)
      len = IWM_FH_MEM_TB_MAX_LENGTH;
    rc = iwl8265_load_chunk(dev, dst_addr + offset, section + offset, len);
    if (rc < 0)
      return rc;
    offset += len;
  }
  return 0;
}

static int iwl8265_load_cpu_sections_8000(struct iwl8265 *dev, int cpu,
                                          const struct iwl_fw_section *sections,
                                          uint32_t section_count,
                                          uint32_t *first) {
  /*
   * OpenBSD iwm_load_cpu_sections_8000() (if_iwm.c v1.419):
   * - CPU1 uses shift_param=0, CPU2 uses shift_param=16.
   * - CPU2 starts at (*first_ucode_section)+1, skipping the
   *   CPU1_CPU2_SEPARATOR_SECTION entry.
   * - dst_addr is section offset (devoff) as stored in TLV payload.
   *   No shift/mask is applied to dst_addr; the same offset is passed to
   *   iwm_firmware_load_sect()/FH SRAM addr programming.
   * - Sections are loaded from the selected ucode type list only.
   *   OpenBSD first alive is INIT (SEC_INIT / IWM_UCODE_TYPE_INIT) via
   *   iwm_run_init_mvm_ucode(); REGULAR (SEC_RT) is loaded later, after
   *   alive/post_alive and after device stop/restart.
   */
  uint32_t shift = (cpu == 1) ? 0U : 16U;
  uint32_t sec_num = 1;
  uint32_t i = *first;
  uint32_t last = i;

  if (cpu == 2 && i < section_count)
    i++;

  for (; i < section_count; i++) {
    uint32_t offset = sections[i].offset;
    uint32_t dlen = sections[i].len;
    const uint8_t *data = sections[i].data;
    uint32_t type = sections[i].type;
    int rc;

    /* Reference: OpenBSD iwm_load_cpu_sections_8000() (if_iwm.c v1.419):
     * separator entries delimit CPU1/CPU2 and paging; break before loading.
     * Check separators before type filtering so a separator is never skipped.
     */
    {
      enum iwl_fw_section_action action =
          iwl_fw_classify_cpu_section(offset, type, type, data != NULL);

      if (action == IWL_FW_SECTION_STOP_CPU1_CPU2) {
        last = i;
        printk("atto: iwl8265 ucode section cpu=%d idx=%u type=0x%x off=0x%x "
               "len=%u kind=cpu1_cpu2_separator\n",
               cpu, (unsigned int)i, (unsigned int)type, (unsigned int)offset,
               (unsigned int)dlen);
        break;
      }
      if (action == IWL_FW_SECTION_STOP_PAGING) {
        last = i;
        printk("atto: iwl8265 ucode section cpu=%d idx=%u type=0x%x off=0x%x "
               "len=%u kind=paging_separator\n",
               cpu, (unsigned int)i, (unsigned int)type, (unsigned int)offset,
               (unsigned int)dlen);
        break;
      }
      if (action == IWL_FW_SECTION_SKIP)
        continue;
      last = i;
      if (action == IWL_FW_SECTION_STOP_NULL) {
        printk("atto: iwl8265 ucode section cpu=%d idx=%u type=0x%x off=0x%x "
               "len=%u kind=null_data\n",
               cpu, (unsigned int)i, (unsigned int)type, (unsigned int)offset,
               (unsigned int)dlen);
        break;
      }
    }

    printk("atto: iwl8265 ucode section cpu=%d idx=%u type=0x%x off=0x%x "
           "dst=0x%x len=%u chunks=%u kind=cpu\n",
           cpu, (unsigned int)i, (unsigned int)type, (unsigned int)offset,
           (unsigned int)offset, (unsigned int)dlen,
           (unsigned int)iwl_fw_chunk_count(dlen, IWM_FH_MEM_TB_MAX_LENGTH));
    rc = iwl8265_load_section(dev, offset, data, dlen);
    if (rc < 0) {
      printk("atto: iwl8265 ucode section load failed cpu=%d idx=%u rc=%d\n",
             cpu, (unsigned int)i, rc);
      return rc;
    }

    if (!iwl8265_nic_lock(dev))
      return -ETIMEDOUT;
    {
      uint32_t val = iwl_read32(dev, IWM_FH_UCODE_LOAD_STATUS);

      val |= (sec_num << shift);
      iwl_write32(dev, IWM_FH_UCODE_LOAD_STATUS, val);
    }
    iwl8265_nic_unlock(dev);
    sec_num = (sec_num << 1) | 1U;
  }

  *first = last;
  if (!iwl8265_nic_lock(dev))
    return -ETIMEDOUT;
  if (cpu == 1)
    iwl_write32(dev, IWM_FH_UCODE_LOAD_STATUS, 0xFFFF);
  else
    iwl_write32(dev, IWM_FH_UCODE_LOAD_STATUS, 0xFFFFFFFF);
  iwl8265_nic_unlock(dev);
  return 0;
}

static void iwl8265_rx_handle_alive(struct iwl8265 *dev, const uint8_t *pkt,
                                    uint32_t pkt_len) {
  struct iwl_rx_pkt_info info;
  struct iwl_alive_info alive;
  int rc;

  rc = iwl_rx_parse_packet(pkt, pkt_len, &info);
  if (rc < 0) {
    printk("atto: iwl8265 rx parse failed rc=%d\n", rc);
    return;
  }

  printk("atto: iwl8265 rx packet cmd=0x%x len=%u flags=0x%x seq=0x%x\n",
         (unsigned int)info.cmd, (unsigned int)info.len,
         (unsigned int)info.flags, (unsigned int)info.seq);

  if (info.cmd != IWM_ALIVE)
    return;

  rc = iwl_rx_parse_alive(info.payload, info.payload_len, &alive);
  if (rc < 0) {
    printk("atto: iwl8265 alive parse failed rc=%d\n", rc);
    return;
  }
  dev->alive_status = alive.status;
  dev->alive_error_table = alive.error_event_table_ptr;
  dev->alive_log_table = alive.log_event_table_ptr;
  dev->alive_scd_base = alive.scd_base_ptr;
  printk(
      "atto: iwl8265 alive status=0x%x flags=0x%x err=0x%x log=0x%x scd=0x%x\n",
      (unsigned int)alive.status, (unsigned int)alive.flags,
      (unsigned int)alive.error_event_table_ptr,
      (unsigned int)alive.log_event_table_ptr,
      (unsigned int)alive.scd_base_ptr);

  if (alive.status == IWM_ALIVE_STATUS_OK) {
    dev->alive_seen = true;
    dev->fw_started = true;
  } else {
    printk("atto: iwl8265 alive bad status=0x%x\n", (unsigned int)alive.status);
  }
}

static void iwl8265_rx_drain(struct iwl8265 *dev) {
  uint32_t consumed = 0;

  if (dev == NULL || !dev->rx_ready || dev->rx_rb_status == NULL)
    return;

  /*
   * Legacy RX ring: closed_rb_num points to the last closed RB.
   * Process entries from rx_read while different from closed index.
   * Bounded to ring size.
   */
  while (consumed < IWL8265_RX_BUFS) {
    uint16_t closed = (uint16_t)(dev->rx_rb_status->closed_rb_num & 0x0FFFU);
    uint16_t have = (uint16_t)(closed & (IWL8265_RX_BUFS - 1U));
    uint8_t *buf;
    uint32_t len_n_flags;
    uint32_t frame_len;

    if (have == dev->rx_read)
      break;

    buf = dev->rx_buf[dev->rx_read];
    if (buf != NULL) {
      len_n_flags = *(volatile uint32_t *)buf;
      frame_len = (len_n_flags & IWM_FH_RSCSR_FRAME_SIZE_MSK);
      if (frame_len == 0 || frame_len > (IWM_RB_SIZE_4K - 4)) {
        /* ignore empty/invalid slot */
      } else {
        iwl8265_rx_handle_alive(dev, buf, frame_len + 4);
        /* clear header to avoid reprocessing */
        *(volatile uint32_t *)buf = 0;
      }
    }

    dev->rx_read = (uint16_t)((dev->rx_read + 1U) & (IWL8265_RX_BUFS - 1U));
    consumed++;
  }

  /*
   * Release processed buffers (OpenBSD iwm_notif_intr, 8000 legacy RX):
   * hw = (hw == 0) ? count - 1 : hw - 1; write hw & ~7.
   * Always update WPTR, including the zero-consumed case.
   */
  {
    uint32_t old_wptr = iwl_read32(dev, IWM_FH_RSCSR_CHNL0_WPTR);
    uint16_t new_wptr =
        iwl8265_port_rx_release_wptr(dev->rx_read, IWL8265_RX_BUFS);

    iwl_write32(dev, IWM_FH_RSCSR_CHNL0_WPTR, (uint32_t)new_wptr);
    if (consumed != 0 || old_wptr != (uint32_t)new_wptr) {
      printk("atto: iwl8265 rx drain consumed=%u read=%u wptr=%u->%u\n",
             (unsigned int)consumed, (unsigned int)dev->rx_read,
             (unsigned int)old_wptr, (unsigned int)new_wptr);
    }
  }
}

static void iwl8265_rx_dump(struct iwl8265 *dev, const char *tag) {
  uint8_t *st = (uint8_t *)dev->rx_rb_status;

  if (dev == NULL)
    return;
  printk("atto: iwl8265 rx %s cfg=0x%x bd_base=0x%x stts=0x%x wptr=%u rdptr=%u "
         "rbdcb_wptr=0x%x\n",
         tag, (unsigned int)iwl_read32(dev, IWM_FH_MEM_RCSR_CHNL0_CONFIG_REG),
         (unsigned int)iwl_read32(dev, IWM_FH_RSCSR_CHNL0_RBDCB_BASE_REG),
         (unsigned int)iwl_read32(dev, IWM_FH_RSCSR_CHNL0_STTS_WPTR_REG),
         (unsigned int)iwl_read32(dev, IWM_FH_RSCSR_CHNL0_WPTR),
         (unsigned int)iwl_read32(dev, IWM_FH_RSCSR_CHNL0_RDPTR),
         (unsigned int)iwl_read32(dev, IWM_FH_MEM_RCSR_CHNL0_RBDCB_WPTR));
  {
    uint32_t fh = iwl_read32(dev, IWM_CSR_FH_INT_STATUS);
    char fh_name[24];

    iwl8265_format_fh_int(fh_name, sizeof(fh_name), fh);
    printk(
        "atto: iwl8265 rx %s csr_int=0x%x fh_int=0x%x(%s) closed=%u read=%u\n",
        tag, (unsigned int)iwl_read32(dev, IWM_CSR_INT), (unsigned int)fh,
        fh_name,
        (unsigned int)(dev->rx_rb_status ? dev->rx_rb_status->closed_rb_num
                                         : 0),
        (unsigned int)dev->rx_read);
  }
  if (st != NULL) {
    printk("atto: iwl8265 rx %s rb_stts=%02x%02x%02x%02x %02x%02x%02x%02x "
           "%02x%02x%02x%02x %02x%02x%02x%02x\n",
           tag, (unsigned int)st[0], (unsigned int)st[1], (unsigned int)st[2],
           (unsigned int)st[3], (unsigned int)st[4], (unsigned int)st[5],
           (unsigned int)st[6], (unsigned int)st[7], (unsigned int)st[8],
           (unsigned int)st[9], (unsigned int)st[10], (unsigned int)st[11],
           (unsigned int)st[12], (unsigned int)st[13], (unsigned int)st[14],
           (unsigned int)st[15]);
  }
  if (dev->rx_bd != NULL) {
    printk("atto: iwl8265 rx %s bd[0]=0x%x bd[1]=0x%x\n", tag,
           (unsigned int)dev->rx_bd[0], (unsigned int)dev->rx_bd[1]);
  }
}

static int iwl8265_nic_tx_init(struct iwl8265 *dev) {
  uint32_t qid;

  /*
   * Ported/adapted from OpenBSD iwm_nic_tx_init() (if_iwm.c v1.419).
   * 8000/8265 legacy path: deactivate scheduler, program KW page and CBBC queue
   * base addresses, then enable scheduler GP_CTRL bits.
   *
   * We only have a command-queue ring allocated; program queue 9
   * (IWM_CMD_QUEUE) with that ring and program other queue CBBC entries to 0
   * (no ring). This is the minimal faithful bring-up adaptation (no TX data
   * queues).
   */
  if (dev == NULL || dev->regs == NULL)
    return -EINVAL;
  if (dev->kw_page == NULL || dev->cmd.descs == NULL)
    return -EINVAL;
  if (dev->tx_ready)
    return 0;

  if (!iwl8265_nic_lock(dev)) {
    printk("atto: iwl8265 tx init nic_lock failed\n");
    return -ETIMEDOUT;
  }

  /* Deactivate TX scheduler. */
  iwl8265_prph_write(dev, IWM_SCD_TXFACT, 0);

  /* Set physical address of "keep warm" page (16-byte aligned). */
  iwl_write32(dev, IWM_FH_KW_MEM_ADDR_REG, (uint32_t)(dev->kw_page_phys >> 4));

  for (qid = 0; qid < IWM_NUM_TX_QUEUES; qid++) {
    uint64_t paddr = (qid == IWM_CMD_QUEUE) ? dev->cmd.descs_phys : 0;

    /* Set physical address of TX ring (256-byte aligned). */
    iwl_write32(dev, iwm_fh_mem_cbbc_queue(qid), (uint32_t)(paddr >> 8));
  }

  {
    uint32_t gp_ctrl = iwl8265_prph_read(dev, IWM_SCD_GP_CTRL);

    gp_ctrl |=
        IWM_SCD_GP_CTRL_AUTO_ACTIVE_MODE | IWM_SCD_GP_CTRL_ENABLE_31_QUEUES;
    iwl8265_prph_write(dev, IWM_SCD_GP_CTRL, gp_ctrl);
    iwl8265_nic_unlock(dev);

    dev->tx_ready = true;
    printk("atto: iwl8265 tx init ok kw=0x%lx cmd_q=%u cmd_bd=0x%lx "
           "gp_ctrl=0x%x (auto_active|enable_31_queues)\n",
           (unsigned long)dev->kw_page_phys, (unsigned int)IWM_CMD_QUEUE,
           (unsigned long)dev->cmd.descs_phys, (unsigned int)gp_ctrl);
  }
  return 0;
}

static int iwl8265_prepare_card_hw(struct iwl8265 *dev) {
  /*
   * OpenBSD iwm_prepare_card_hw()/iwm_set_hw_ready() (if_iwm.c v1.419).
   * Minimal bring-up: set NIC_READY, bounded poll, then set OS_ALIVE.
   * No CSR_RESET SW_RESET in this commit (separate experiment if needed).
   */
  uint32_t hw_before;
  uint32_t hw_after;
  uint32_t mbox_before;
  uint32_t mbox_after;
  bool ready;

  if (dev == NULL || dev->regs == NULL)
    return -EINVAL;

  hw_before = iwl_read32(dev, IWM_CSR_HW_IF_CONFIG_REG);
  iwl8265_set_bits(dev, IWM_CSR_HW_IF_CONFIG_REG,
                   IWM_CSR_HW_IF_CONFIG_REG_BIT_NIC_READY);
  ready = iwl8265_poll(dev, IWM_CSR_HW_IF_CONFIG_REG,
                       IWM_CSR_HW_IF_CONFIG_REG_BIT_NIC_READY,
                       IWM_CSR_HW_IF_CONFIG_REG_BIT_NIC_READY, 50000);
  hw_after = iwl_read32(dev, IWM_CSR_HW_IF_CONFIG_REG);

  mbox_before = iwl_read32(dev, IWM_CSR_MBOX_SET_REG);
  if (ready) {
    iwl_write32(dev, IWM_CSR_MBOX_SET_REG,
                mbox_before | IWM_CSR_MBOX_SET_REG_OS_ALIVE);
  }
  mbox_after = iwl_read32(dev, IWM_CSR_MBOX_SET_REG);

  printk("atto: iwl8265 prepare_card_hw nic_ready=%s hw_if=0x%x->0x%x "
         "mbox=0x%x->0x%x\n",
         ready ? "yes" : "no", (unsigned int)hw_before, (unsigned int)hw_after,
         (unsigned int)mbox_before, (unsigned int)mbox_after);

  return ready ? 0 : -ETIMEDOUT;
}

static void iwl8265_nic_config(struct iwl8265 *dev) {
  uint32_t reg_val;
  uint32_t mask;
  uint32_t before;
  uint32_t after;
  uint32_t hw_rev;

  if (dev == NULL || dev->regs == NULL)
    return;

  hw_rev = iwl_read32(dev, IWM_CSR_HW_REV);
  reg_val = iwl_hw_if_config_value(hw_rev, dev->fw.phy_sku);
  mask = iwl_hw_if_config_mask();
  before = iwl_read32(dev, IWM_CSR_HW_IF_CONFIG_REG);

  /*
   * OpenBSD iwm_nic_config() (if_iwm.c v1.419, ~2149-2215): masked RMW of
   * CSR_HW_IF_CONFIG_REG for all families (7000-only guard is only the APMG
   * PS_CTRL early-power-off W/A). a8 regressed because ref_val was computed
   * with wrong bit assumptions; use reference-derived helper and write only
   * documented mask bits. CSR_MAC_SHADOW_REG_CTRL is intentionally NOT set
   * here (one-variable rule; a8 changed two regs).
   */
  after = before & ~mask;
  after |= reg_val;
  iwl_write32(dev, IWM_CSR_HW_IF_CONFIG_REG, after);
  after = iwl_read32(dev, IWM_CSR_HW_IF_CONFIG_REG);

  printk("atto: iwl8265 nic_config hw_rev=0x%x phy_sku=0x%x has_phy=%s\n",
         (unsigned int)hw_rev, (unsigned int)dev->fw.phy_sku,
         dev->fw.has_phy_sku ? "yes" : "no");
  printk("atto: iwl8265 nic_config ref_val=0x%x before=0x%x after=0x%x "
         "(rmw)\n",
         (unsigned int)reg_val, (unsigned int)before, (unsigned int)after);
}

static void *iwl8265_dma_alloc_prefer_low32(size_t size, size_t align,
                                            uint64_t *phys_out, bool *low) {
  void *p;

  p = dma_alloc_low32(size, align, phys_out);
  if (p != NULL) {
    if (low != NULL)
      *low = true;
    return p;
  }
  p = dma_alloc(size, phys_out);
  if (low != NULL)
    *low = false;
  return p;
}

static bool iwl8265_rx_init(struct iwl8265 *dev) {
  uint32_t i;
  bool low = false;
  bool low_all = true;

  if (dev == NULL || dev->regs == NULL)
    return false;
  if (dev->rx_ready)
    return true;

  dev->rx_rb_status = (struct iwm_rb_status *)iwl8265_dma_alloc_prefer_low32(
      sizeof(struct iwm_rb_status), 16, &dev->rx_rb_status_phys, &low);
  low_all = low_all && low;
  if (dev->rx_rb_status == NULL) {
    printk("atto: iwl8265 rx status alloc failed\n");
    return false;
  }

  dev->rx_bd = (uint32_t *)iwl8265_dma_alloc_prefer_low32(
      IWL8265_RX_BUFS * sizeof(uint32_t), 256, &dev->rx_bd_phys, &low);
  low_all = low_all && low;
  if (dev->rx_bd == NULL) {
    printk("atto: iwl8265 rx bd alloc failed\n");
    return false;
  }

  for (i = 0; i < IWL8265_RX_BUFS; i++) {
    dev->rx_buf[i] = (uint8_t *)iwl8265_dma_alloc_prefer_low32(
        IWM_RB_SIZE_4K, 4096, &dev->rx_buf_phys[i], &low);
    low_all = low_all && low;
    if (dev->rx_buf[i] == NULL) {
      printk("atto: iwl8265 rx buf alloc failed idx=%u\n", (unsigned int)i);
      return false;
    }
    dev->rx_bd[i] = (uint32_t)(dev->rx_buf_phys[i] >> 8);
  }

  if (!iwl8265_nic_lock(dev)) {
    printk("atto: iwl8265 rx init nic_lock failed\n");
    return false;
  }

  /* Stop RX DMA (legacy). */
  iwl_write32(dev, IWM_FH_MEM_RCSR_CHNL0_CONFIG_REG, 0);
  if (!iwl8265_poll(dev, IWM_FH_MEM_RSSR_RX_STATUS_REG,
                    IWM_FH_RSSR_CHNL0_RX_STATUS_CHNL_IDLE,
                    IWM_FH_RSSR_CHNL0_RX_STATUS_CHNL_IDLE, 100000)) {
    /* Not fatal: continue to program registers. */
    printk("atto: iwl8265 rx dma idle wait timeout status=0x%x\n",
           (unsigned int)iwl_read32(dev, IWM_FH_MEM_RSSR_RX_STATUS_REG));
  }

  /*
   * Ported from OpenBSD iwm_nic_rx_legacy_init() (if_iwm.c v1.419):
   * reset pointers, program BD/status base, enable RX, set WPTR=8.
   */
  (void)iwl8265_port_rx_legacy_init(dev, dev->rx_bd_phys,
                                    dev->rx_rb_status_phys);

  iwl8265_nic_unlock(dev);
  dev->rx_read = 0;
  dev->rx_ready = true;

  printk("atto: iwl8265 rx alloc bd=0x%lx stts=0x%lx buf0=0x%lx bufs=%u "
         "size=4k low=%s\n",
         (unsigned long)dev->rx_bd_phys, (unsigned long)dev->rx_rb_status_phys,
         (unsigned long)dev->rx_buf_phys[0], (unsigned int)IWL8265_RX_BUFS,
         low_all ? "yes" : "no");
  iwl8265_rx_dump(dev, "armed");
  return true;
}

static int iwl8265_read_mem(struct iwl8265 *dev, uint32_t addr, void *buf,
                            uint32_t dwords) {
  uint32_t *out = (uint32_t *)buf;
  uint32_t i;

  if (buf == NULL)
    return -EINVAL;
  if (!iwl8265_nic_lock(dev))
    return -ETIMEDOUT;
  iwl_write32(dev, IWM_HBUS_TARG_MEM_RADDR, addr);
  for (i = 0; i < dwords; i++)
    out[i] = iwl_read32(dev, IWM_HBUS_TARG_MEM_RDAT);
  iwl8265_nic_unlock(dev);
  return 0;
}

static void iwl8265_dump_mem_window(struct iwl8265 *dev, const char *name,
                                    uint32_t addr, uint32_t dwords) {
  uint32_t buf[32];
  uint32_t i;

  if (dwords > (uint32_t)(sizeof(buf) / sizeof(buf[0])))
    dwords = (uint32_t)(sizeof(buf) / sizeof(buf[0]));
  printk("atto: iwl8265 %s addr=0x%x dwords=%u\n", name, (unsigned int)addr,
         (unsigned int)dwords);
  if (addr == 0U || dwords == 0U)
    return;
  if (iwl8265_read_mem(dev, addr, buf, dwords) != 0) {
    printk("atto: iwl8265 %s read failed (nic_lock)\n", name);
    return;
  }
  for (i = 0; i < dwords; i += 4) {
    uint32_t n = dwords - i;
    uint8_t bytes[16];
    char ascii[17];
    uint32_t j;

    if (n > 4U)
      n = 4U;
    for (j = 0; j < n; j++) {
      bytes[j * 4U + 0U] = (uint8_t)(buf[i + j] & 0xffU);
      bytes[j * 4U + 1U] = (uint8_t)((buf[i + j] >> 8) & 0xffU);
      bytes[j * 4U + 2U] = (uint8_t)((buf[i + j] >> 16) & 0xffU);
      bytes[j * 4U + 3U] = (uint8_t)((buf[i + j] >> 24) & 0xffU);
    }
    for (j = 0; j < n * 4U; j++) {
      uint8_t c = bytes[j];
      ascii[j] = (c >= 32U && c <= 126U) ? (char)c : '.';
    }
    ascii[n * 4U] = '\0';
    printk("atto: iwl8265 %s +0x%03x: %08x %08x %08x %08x |%s|\n", name,
           (unsigned int)(i * 4U), (unsigned int)(n > 0U ? buf[i + 0U] : 0U),
           (unsigned int)(n > 1U ? buf[i + 1U] : 0U),
           (unsigned int)(n > 2U ? buf[i + 2U] : 0U),
           (unsigned int)(n > 3U ? buf[i + 3U] : 0U), ascii);
  }
}

static void iwl8265_verify_loaded_section(struct iwl8265 *dev, int cpu,
                                          uint32_t idx,
                                          const struct iwl_fw_section *sec) {
  uint32_t want[4] = {0, 0, 0, 0};
  uint32_t got[4] = {0, 0, 0, 0};
  uint32_t n = sec->len;
  uint32_t i;
  int diff;

  if (sec->offset == IWM_CPU1_CPU2_SEPARATOR_SECTION ||
      sec->offset == IWM_PAGING_SEPARATOR_SECTION)
    return;
  if (n == 0U || sec->data == NULL)
    return;
  if (n > 16U)
    n = 16U;
  for (i = 0; i < n; i++)
    ((uint8_t *)want)[i] = sec->data[i];

  if (iwl8265_read_mem(dev, sec->offset, got, 4) != 0) {
    printk("atto: iwl8265 srcload cpu=%d idx=%u dst=0x%x match=read_error\n",
           cpu, (unsigned int)idx, (unsigned int)sec->offset);
    return;
  }

  diff = iwl_fw_first_diff((const uint8_t *)want, (const uint8_t *)got, n);
  if (diff < 0) {
    printk("atto: iwl8265 srcload cpu=%d idx=%u dst=0x%x match=yes "
           "src=%08x %08x %08x %08x dev=%08x %08x %08x %08x\n",
           cpu, (unsigned int)idx, (unsigned int)sec->offset,
           (unsigned int)want[0], (unsigned int)want[1], (unsigned int)want[2],
           (unsigned int)want[3], (unsigned int)got[0], (unsigned int)got[1],
           (unsigned int)got[2], (unsigned int)got[3]);
  } else {
    printk("atto: iwl8265 srcload cpu=%d idx=%u dst=0x%x match=no diff_off=%u "
           "src_byte=0x%x dev_byte=0x%x "
           "src=%08x %08x %08x %08x dev=%08x %08x %08x %08x\n",
           cpu, (unsigned int)idx, (unsigned int)sec->offset,
           (unsigned int)diff, (unsigned int)((const uint8_t *)want)[diff],
           (unsigned int)((const uint8_t *)got)[diff], (unsigned int)want[0],
           (unsigned int)want[1], (unsigned int)want[2], (unsigned int)want[3],
           (unsigned int)got[0], (unsigned int)got[1], (unsigned int)got[2],
           (unsigned int)got[3]);
  }
}

static void iwl8265_verify_loaded_image(struct iwl8265 *dev,
                                        const struct iwl_fw_section *sections,
                                        uint32_t section_count) {
  uint32_t i = 0;

  /* CPU1: from 0 until CPU1/CPU2 separator. */
  for (; i < section_count; i++) {
    if (sections[i].offset == IWM_CPU1_CPU2_SEPARATOR_SECTION ||
        sections[i].offset == IWM_PAGING_SEPARATOR_SECTION)
      break;
    iwl8265_verify_loaded_section(dev, 1, i, &sections[i]);
  }

  /* Skip separator. */
  if (i < section_count &&
      sections[i].offset == IWM_CPU1_CPU2_SEPARATOR_SECTION)
    i++;

  /* CPU2: until paging separator. */
  for (; i < section_count; i++) {
    if (sections[i].offset == IWM_PAGING_SEPARATOR_SECTION)
      break;
    if (sections[i].offset == IWM_CPU1_CPU2_SEPARATOR_SECTION)
      break;
    iwl8265_verify_loaded_section(dev, 2, i, &sections[i]);
  }
}

static void iwl8265_dump_ucode_state(struct iwl8265 *dev) {
  uint32_t gp1 = iwl_read32(dev, IWM_CSR_UCODE_DRV_GP1);
  uint32_t gp2 = iwl_read32(dev, IWM_CSR_UCODE_DRV_GP2);
  uint32_t gp = iwl_read32(dev, IWM_CSR_GP_CNTRL);

  printk("atto: iwl8265 alive-timeout gp_cntrl=0x%x gp1=0x%x gp2=0x%x\n",
         (unsigned int)gp, (unsigned int)gp1, (unsigned int)gp2);
  printk("atto: iwl8265 fw ver major=%u minor=%u api=%u build=0x%x "
         "human=%s\n",
         (unsigned int)dev->fw.major, (unsigned int)dev->fw.minor,
         (unsigned int)dev->fw.api, (unsigned int)dev->fw.build,
         dev->fw.human_readable[0] != '\0' ? dev->fw.human_readable : "(none)");

  if (dev->fw.has_init_errlog_ptr) {
    printk("atto: iwl8265 ucode errlog ptr=0x%x (INIT)\n",
           (unsigned int)dev->fw.init_errlog_ptr);
    iwl8265_dump_mem_window(dev, "errlog", dev->fw.init_errlog_ptr, 32);
  } else {
    printk("atto: iwl8265 ucode errlog ptr=none (INIT)\n");
  }

  if (dev->fw.has_init_evtlog_ptr) {
    uint32_t dwords = 16;
    printk("atto: iwl8265 ucode evtlog ptr=0x%x size=%u (INIT)\n",
           (unsigned int)dev->fw.init_evtlog_ptr,
           (unsigned int)dev->fw.init_evtlog_size);
    if (dev->fw.has_init_evtlog_size && dev->fw.init_evtlog_size < dwords * 4U)
      dwords = (dev->fw.init_evtlog_size + 3U) / 4U;
    iwl8265_dump_mem_window(dev, "evtlog", dev->fw.init_evtlog_ptr, dwords);
  } else {
    printk("atto: iwl8265 ucode evtlog ptr=none (INIT)\n");
  }
}

static int iwl8265_start_fw(struct iwl8265 *dev) {
  uint32_t first = 0;
  int rc;

  if (dev == NULL || dev->regs == NULL)
    return -EINVAL;
  if (!dev->fw_loaded || dev->fw_image == NULL || dev->sec_init_count == 0) {
    printk("atto: iwl8265 start_fw: no firmware image/init sections\n");
    return -ENOENT;
  }
  if (dev->fw_started && dev->alive_seen)
    return 0;

  printk("atto: iwl8265 start_fw: begin\n");
  dev->fw_started = false;
  dev->alive_seen = false;
  dev->fw_load_ok = false;

  {
    int rc_hw = iwl8265_prepare_card_hw(dev);
    if (rc_hw < 0) {
      printk("atto: iwl8265 prepare_card_hw failed rc=%d\n", rc_hw);
      return rc_hw;
    }
  }

  /*
   * Experiment 3 (Linux start_fw sequencing, documentation reference only):
   * align interrupt/rfkill ordering around nic init.
   */
  /* 1. Enable RF-kill interrupt only. */
  iwl8265_enable_rfkill_int(dev);
  printk("atto: iwl8265 int_mask rfkill=0x%x\n",
         (unsigned int)iwl_read32(dev, IWM_CSR_INT_MASK));
  /* 2. Ack all interrupts. */
  iwl_write32(dev, IWM_CSR_INT, ~0U);
  /* 3. Disable interrupts (mask=0, ack CSR_INT, ack FH_INT_STATUS). */
  iwl_write32(dev, IWM_CSR_INT_MASK, 0U);
  iwl_write32(dev, IWM_CSR_INT, ~0U);
  iwl_write32(dev, IWM_CSR_FH_INT_STATUS, ~0U);
  printk("atto: iwl8265 int_mask disabled=0x%x\n",
         (unsigned int)iwl_read32(dev, IWM_CSR_INT_MASK));

  /* 4. RF-kill check (existing, do not refuse incorrectly). */
  iwl8265_log_gp_cntrl(dev, "before_nic_init");
  if (iwl8265_check_rfkill(dev)) {
    printk("atto: iwl8265 rfkill asserted, refusing to start firmware "
           "(gp_cntrl=0x%x)\n",
           (unsigned int)iwl_read32(dev, IWM_CSR_GP_CNTRL));
    return -EPERM;
  }

  /* 5. GP1 clear RFKILL + CMD_BLOCKED. */
  iwl_write32(dev, IWM_CSR_UCODE_DRV_GP1_CLR, IWM_CSR_UCODE_SW_BIT_RFKILL);
  iwl_write32(dev, IWM_CSR_UCODE_DRV_GP1_CLR,
              IWM_CSR_UCODE_DRV_GP1_BIT_CMD_BLOCKED);
  /* 6. Ack all interrupts again. */
  iwl_write32(dev, IWM_CSR_INT, ~0U);

  /* 7. nic init (apm/router config/rx/tx/shadow). */
  {
    uint32_t reset_before = iwl_read32(dev, IWM_CSR_RESET);
    volatile uint32_t delay;

    iwl_write32(dev, IWM_CSR_RESET, IWM_CSR_RESET_REG_FLAG_SW_RESET);
    for (delay = 0; delay < 5000000U; delay++)
      cpu_relax();
    printk("atto: iwl8265 sw_reset done reset=0x%x->0x%x\n",
           (unsigned int)reset_before,
           (unsigned int)iwl_read32(dev, IWM_CSR_RESET));
  }

  {
    int apm_rc = iwl8265_apm_init(dev);
    if (apm_rc != 0) {
      printk("atto: iwl8265 start_fw: apm init failed rc=%d\n", apm_rc);
      return apm_rc;
    }
  }

  iwl8265_nic_config(dev);

  if (!iwl8265_rx_init(dev)) {
    printk("atto: iwl8265 rx init failed\n");
    return -EIO;
  }

  {
    int tx_rc = iwl8265_nic_tx_init(dev);
    if (tx_rc < 0) {
      printk("atto: iwl8265 tx init failed rc=%d\n", tx_rc);
      return tx_rc;
    }
  }

  /*
   * OpenBSD iwm_nic_init(): IWM_SETBITS(sc, IWM_CSR_MAC_SHADOW_REG_CTRL,
   * 0x800fffff) after TX init.
   */
  {
    uint32_t shadow_before = iwl_read32(dev, IWM_CSR_MAC_SHADOW_REG_CTRL);

    iwl_write32(dev, IWM_CSR_MAC_SHADOW_REG_CTRL, shadow_before | 0x800fffffU);
    printk("atto: iwl8265 mac_shadow before=0x%x after=0x%x\n",
           (unsigned int)shadow_before,
           (unsigned int)iwl_read32(dev, IWM_CSR_MAC_SHADOW_REG_CTRL));
  }

  /* 8. FH_TX-only mask. */
  iwl_write32(dev, IWM_CSR_INT_MASK, IWM_CSR_INT_BIT_FH_TX);
  (void)iwl_read32(dev, IWM_CSR_INT_MASK);
  printk("atto: iwl8265 int_mask fh_tx=0x%x\n",
         (unsigned int)iwl_read32(dev, IWM_CSR_INT_MASK));

  /* 9. GP1 clear RFKILL twice. */
  iwl_write32(dev, IWM_CSR_UCODE_DRV_GP1_CLR, IWM_CSR_UCODE_SW_BIT_RFKILL);
  iwl_write32(dev, IWM_CSR_UCODE_DRV_GP1_CLR, IWM_CSR_UCODE_SW_BIT_RFKILL);

  if (!iwl8265_nic_lock(dev)) {
    printk("atto: iwl8265 prph access failed\n");
    return -ETIMEDOUT;
  }
  (void)iwl8265_prph_read(dev, IWM_APMG_PS_CTRL_REG);
  iwl8265_nic_unlock(dev);
  dev->prph_ready = true;
  dev->nic_ready = true;
  printk("atto: iwl8265 prph ready\n");
  printk("atto: iwl8265 nic init ok\n");

  if (!iwl8265_nic_lock(dev))
    return -ETIMEDOUT;
  {
    /*
     * Experiment 1 (Linux 8000 loader, documentation reference only):
     * preload WFPM_GP2 before releasing CPU reset.
     */
    uint32_t gp2_before = iwl8265_prph_read(dev, IWM_WFPM_GP2);

    iwl8265_prph_write(dev, IWM_WFPM_GP2, 0x01010101U);
    printk("atto: iwl8265 wfpm_gp2 before=0x%x after=0x%x\n",
           (unsigned int)gp2_before,
           (unsigned int)iwl8265_prph_read(dev, IWM_WFPM_GP2));
  }
  iwl8265_prph_write(dev, IWM_RELEASE_CPU_RESET, IWM_RELEASE_CPU_RESET_BIT);
  iwl8265_nic_unlock(dev);

  printk("atto: iwl8265 before ucode load hw_if_cfg=0x%x int_mask=0x%x\n",
         (unsigned int)iwl_read32(dev, IWM_CSR_HW_IF_CONFIG_REG),
         (unsigned int)iwl_read32(dev, IWM_CSR_INT_MASK));
  /*
   * First alive comes from INIT image (OpenBSD iwm_run_init_mvm_ucode() loads
   * IWM_UCODE_TYPE_INIT / SEC_INIT). REGULAR (SEC_RT) is kept but not loaded
   * here; upstream loads it after alive/post_alive and after device
   * stop/restart.
   */
  rc = iwl8265_load_cpu_sections_8000(dev, 1, dev->sec_init,
                                      dev->sec_init_count, &first);
  if (rc < 0)
    return rc;

  /*
   * Experiment 2 (Linux 8000 loader sequencing, documentation reference only):
   * after CPU1 sections, enable full interrupt mask and finalize CPU1 status.
   */
  iwl_write32(dev, IWM_CSR_INT_MASK, IWM_CSR_INI_SET_MASK);
  (void)iwl_read32(dev, IWM_CSR_INT_MASK);
  if (!iwl8265_nic_lock(dev))
    return -ETIMEDOUT;
  iwl_write32(dev, IWM_FH_UCODE_LOAD_STATUS, 0xFFFFU);
  iwl8265_nic_unlock(dev);
  printk("atto: iwl8265 ucode cpu=1 finalize status=0xffff mask=0x%x\n",
         (unsigned int)iwl_read32(dev, IWM_CSR_INT_MASK));

  rc = iwl8265_load_cpu_sections_8000(dev, 2, dev->sec_init,
                                      dev->sec_init_count, &first);
  if (rc < 0)
    return rc;

  /* Experiment 2: after CPU2 sections, enable mask again and finalize. */
  iwl_write32(dev, IWM_CSR_INT_MASK, IWM_CSR_INI_SET_MASK);
  (void)iwl_read32(dev, IWM_CSR_INT_MASK);
  if (!iwl8265_nic_lock(dev))
    return -ETIMEDOUT;
  iwl_write32(dev, IWM_FH_UCODE_LOAD_STATUS, 0xFFFFFFFFU);
  iwl8265_nic_unlock(dev);
  printk("atto: iwl8265 ucode cpu=2 finalize status=0xffffffff mask=0x%x\n",
         (unsigned int)iwl_read32(dev, IWM_CSR_INT_MASK));

  /* Post-load SRAM readback verification (bounded, 16 bytes/section). */
  iwl8265_verify_loaded_image(dev, dev->sec_init, dev->sec_init_count);

  /*
   * Read-only ucode acceptance diagnostics. OpenBSD 8000 flow reads
   * FH_UCODE_LOAD_STATUS while loading and finalizes it (0xFFFF/0xFFFFFFFF)
   * under nic_lock. FreeBSD iwm reads SB_CPU_1_STATUS/SB_CPU_2_STATUS
   * (0xa01e30/0xa01e34) on alive timeout; the vendored OpenBSD CPU*_STATUS_ADDR
   * names map to 0x100 (suspicious) so we log them as legacy for comparison.
   */
  if (iwl8265_nic_lock(dev)) {
    uint32_t load_status = iwl_read32(dev, IWM_FH_UCODE_LOAD_STATUS);
    uint32_t sb_cpu1 = iwl8265_prph_read(dev, IWM_SB_CPU_1_STATUS);
    uint32_t sb_cpu2 = iwl8265_prph_read(dev, IWM_SB_CPU_2_STATUS);
    uint32_t legacy1 =
        iwl8265_prph_read(dev, IWM_CSR_SECURE_BOOT_CPU1_STATUS_ADDR);
    uint32_t legacy2 =
        iwl8265_prph_read(dev, IWM_CSR_SECURE_BOOT_CPU2_STATUS_ADDR);
    uint32_t reset = iwl_read32(dev, IWM_CSR_RESET);
    uint32_t gp_cntrl = iwl_read32(dev, IWM_CSR_GP_CNTRL);

    iwl8265_nic_unlock(dev);
    printk("atto: iwl8265 ucode status load=0x%x reset=0x%x gp_cntrl=0x%x\n",
           (unsigned int)load_status, (unsigned int)reset,
           (unsigned int)gp_cntrl);
    printk("atto: iwl8265 sb_cpu1 status=0x%x%s%s%s%s legacy=0x%x\n",
           (unsigned int)sb_cpu1,
           ((sb_cpu1 & IWM_CSR_SECURE_BOOT_CPU_STATUS_VERF_STATUS) ==
            IWM_CSR_SECURE_BOOT_CPU_STATUS_VERF_COMPLETED)
               ? " verf=completed"
               : " verf!=completed",
           (sb_cpu1 & IWM_CSR_SECURE_BOOT_CPU_STATUS_VERF_SUCCESS) ? " success"
                                                                   : "",
           (sb_cpu1 & IWM_CSR_SECURE_BOOT_CPU_STATUS_VERF_FAIL) ? " fail" : "",
           (sb_cpu1 & IWM_CSR_SECURE_BOOT_CPU_STATUS_SIGN_VERF_FAIL)
               ? " sign_fail"
               : "",
           (unsigned int)legacy1);
    printk("atto: iwl8265 sb_cpu2 status=0x%x%s%s%s%s legacy=0x%x\n",
           (unsigned int)sb_cpu2,
           ((sb_cpu2 & IWM_CSR_SECURE_BOOT_CPU_STATUS_VERF_STATUS) ==
            IWM_CSR_SECURE_BOOT_CPU_STATUS_VERF_COMPLETED)
               ? " verf=completed"
               : " verf!=completed",
           (sb_cpu2 & IWM_CSR_SECURE_BOOT_CPU_STATUS_VERF_SUCCESS) ? " success"
                                                                   : "",
           (sb_cpu2 & IWM_CSR_SECURE_BOOT_CPU_STATUS_VERF_FAIL) ? " fail" : "",
           (sb_cpu2 & IWM_CSR_SECURE_BOOT_CPU_STATUS_SIGN_VERF_FAIL)
               ? " sign_fail"
               : "",
           (unsigned int)legacy2);
  } else {
    printk("atto: iwl8265 ucode status read nic_lock failed\n");
  }
  printk("atto: iwl8265 ucode gp1=0x%x gp2=0x%x\n",
         (unsigned int)iwl_read32(dev, IWM_CSR_UCODE_DRV_GP1),
         (unsigned int)iwl_read32(dev, IWM_CSR_UCODE_DRV_GP2));

  dev->fw_load_ok = true;
  printk("atto: iwl8265 ucode loaded, waiting for alive\n");
  printk(
      "atto: iwl8265 pre-alive gp1=0x%x gp_cntrl=0x%x int_mask=0x%x int=0x%x "
      "rx_closed=%u rbdcb_wptr=0x%x\n",
      (unsigned int)iwl_read32(dev, IWM_CSR_UCODE_DRV_GP1),
      (unsigned int)iwl_read32(dev, IWM_CSR_GP_CNTRL),
      (unsigned int)iwl_read32(dev, IWM_CSR_INT_MASK),
      (unsigned int)iwl_read32(dev, IWM_CSR_INT),
      (unsigned int)(dev->rx_rb_status ? dev->rx_rb_status->closed_rb_num : 0),
      (unsigned int)iwl_read32(dev, IWM_FH_RSCSR_CHNL0_RBDCB_WPTR_REG));

  {
    /*
     * Bounded spin backstop: firmware start runs with interrupts disabled,
     * so LAPIC timer ticks (IRQ-driven) may not advance. No monotonic source
     * readable with IRQs off exists in the tree (no TSC/HPET calibration),
     * so use a hard iteration bound; do not invent TSC calibration here.
     */
    uint64_t start_ticks = lapic_timer_ticks();
    uint32_t iters = 0;
    uint32_t progress_iters = IWL8265_ALIVE_WAIT_ITERS / 2U;
    bool logged_progress = false;

    while (iters < IWL8265_ALIVE_WAIT_ITERS) {
      uint32_t inta = iwl_read32(dev, IWM_CSR_INT);

      if ((inta & IWM_CSR_INT_BIT_FH_RX) != 0) {
        iwl_write32(dev, IWM_CSR_INT, IWM_CSR_INT_BIT_FH_RX);
        iwl8265_rx_drain(dev);
      }
      if (dev->alive_seen) {
        uint64_t tick_delta = lapic_timer_ticks() - start_ticks;

        if (tick_delta != 0) {
          printk("atto: iwl8265 fw alive int=0x%x status=0x%x iters=%u "
                 "tick_delta=%u elapsed_ms=%u\n",
                 (unsigned int)inta, (unsigned int)dev->alive_status,
                 (unsigned int)iters, (unsigned int)tick_delta,
                 (unsigned int)((tick_delta * 1000U) / LAPIC_TIMER_HZ));
        } else {
          printk("atto: iwl8265 fw alive int=0x%x status=0x%x iters=%u "
                 "tick_delta=0 elapsed_ms=unknown (ticks frozen, irqs off)\n",
                 (unsigned int)inta, (unsigned int)dev->alive_status,
                 (unsigned int)iters);
        }
        return 0;
      }
      if ((inta & IWM_CSR_INT_BIT_ALIVE) != 0) {
        /*
         * Do not treat the CSR bit as alive proof. OpenBSD iwm_notif_intr()
         * marks alive only after parsing an IWM_ALIVE RX notification with
         * status IWM_ALIVE_STATUS_OK (0xCAFE).
         */
        static bool alive_bit_logged;
        uint32_t fh = iwl_read32(dev, IWM_CSR_FH_INT_STATUS);

        iwl_write32(dev, IWM_CSR_INT, IWM_CSR_INT_BIT_ALIVE);
        iwl8265_rx_drain(dev);
        if (dev->alive_seen) {
          uint64_t tick_delta = lapic_timer_ticks() - start_ticks;

          if (tick_delta != 0) {
            printk("atto: iwl8265 fw alive int=0x%x status=0x%x iters=%u "
                   "tick_delta=%u elapsed_ms=%u\n",
                   (unsigned int)inta, (unsigned int)dev->alive_status,
                   (unsigned int)iters, (unsigned int)tick_delta,
                   (unsigned int)((tick_delta * 1000U) / LAPIC_TIMER_HZ));
          } else {
            printk("atto: iwl8265 fw alive int=0x%x status=0x%x iters=%u "
                   "tick_delta=0 elapsed_ms=unknown (ticks frozen, irqs off)\n",
                   (unsigned int)inta, (unsigned int)dev->alive_status,
                   (unsigned int)iters);
          }
          return 0;
        }
        if (!alive_bit_logged) {
          uint32_t closed = 0;

          if (dev->rx_rb_status != NULL)
            closed = (uint32_t)dev->rx_rb_status->closed_rb_num;
          printk("atto: iwl8265 alive bit set but no valid packet int=0x%x "
                 "fh=0x%x closed=%u\n",
                 (unsigned int)inta, (unsigned int)fh, (unsigned int)closed);
          alive_bit_logged = true;
        }
      }
      if ((inta & (IWM_CSR_INT_BIT_HW_ERR | IWM_CSR_INT_BIT_SW_ERR)) != 0) {
        printk("atto: iwl8265 fw error int=0x%x fh=0x%x\n", (unsigned int)inta,
               (unsigned int)iwl_read32(dev, IWM_CSR_FH_INT_STATUS));
        return -EIO;
      }
      if (!logged_progress && iters >= progress_iters) {
        uint64_t tick_delta = lapic_timer_ticks() - start_ticks;

        if (tick_delta != 0) {
          printk("atto: iwl8265 alive wait progress iters=%u tick_delta=%u "
                 "elapsed_ms=%u\n",
                 (unsigned int)iters, (unsigned int)tick_delta,
                 (unsigned int)((tick_delta * 1000U) / LAPIC_TIMER_HZ));
        } else {
          printk("atto: iwl8265 alive wait progress iters=%u tick_delta=0 "
                 "elapsed_ms=unknown (ticks frozen, irqs off)\n",
                 (unsigned int)iters);
        }
        logged_progress = true;
      }
      iters++;
      cpu_relax();
    }

    {
      uint64_t tick_delta = lapic_timer_ticks() - start_ticks;

      if (tick_delta != 0) {
        printk("atto: iwl8265 alive wait elapsed iters=%u tick_delta=%u "
               "elapsed_ms=%u\n",
               (unsigned int)iters, (unsigned int)tick_delta,
               (unsigned int)((tick_delta * 1000U) / LAPIC_TIMER_HZ));
      } else {
        printk("atto: iwl8265 alive wait elapsed iters=%u tick_delta=0 "
               "elapsed_ms=unknown (ticks frozen, irqs off)\n",
               (unsigned int)iters);
      }
    }
  }

  {
    uint32_t fh = iwl_read32(dev, IWM_CSR_FH_INT_STATUS);
    char fh_name[24];

    iwl8265_format_fh_int(fh_name, sizeof(fh_name), fh);
    printk(
        "atto: iwl8265 alive timeout int=0x%x gp=0x%x rx_closed=%u rx_read=%u "
        "fh=0x%x(%s)\n",
        (unsigned int)iwl_read32(dev, IWM_CSR_INT),
        (unsigned int)iwl_read32(dev, IWM_CSR_GP_CNTRL),
        (unsigned int)(dev->rx_rb_status ? dev->rx_rb_status->closed_rb_num
                                         : 0),
        (unsigned int)dev->rx_read, (unsigned int)fh, fh_name);
  }
  iwl8265_dump_ucode_state(dev);
  iwl8265_rx_dump(dev, "timeout");
  return -ETIMEDOUT;
}

static int iwl8265_hw_start(struct iwl8265 *dev) {
  if (dev == NULL || dev->regs == NULL)
    return -EINVAL;

  iwl_write32(dev, IWM_CSR_INT_MASK, 0);
  iwl_write32(dev, IWM_CSR_INT, 0xffffffffU);
  (void)iwl_read32(dev, IWM_CSR_INT);
  iwl_write32(dev, IWM_CSR_FH_INT_STATUS, 0xffffffffU);

  return iwl8265_start_fw(dev);
}

static const char *iwl8265_firmware_path(void) {
  return iwl8265_firmware_default_path();
}

const char *iwl8265_firmware_path_name(void) {
  return iwl8265_firmware_path();
}

void iwl8265_diag(void) {
  printk("atto: iwl8265 firmware_path=%s\n", iwl8265_firmware_path());
  iwl8265_dump_state(&g_iwl8265);
}

bool iwl8265_init(void) {
  const struct pci_device *pci = NULL;
  struct iwl8265 *dev = &g_iwl8265;
  uint32_t i;

  if (dev->regs != NULL) {
    if (dev->fw_loaded && !dev->alive_seen) {
      int rc = iwl8265_start_fw(dev);
      if (rc < 0)
        printk("atto: iwl8265 start_fw retry failed rc=%d\n", rc);
    }
    return true;
  }

  for (i = 0; i < pci_device_count(); i++) {
    const struct pci_device *candidate = pci_get_device(i);

    if (candidate == NULL)
      continue;
    if (candidate->vendor_id == IWL8265_VENDOR &&
        candidate->device_id == IWL8265_DEVICE) {
      pci = candidate;
      break;
    }
  }

  if (pci == NULL) {
    printk("atto: iwl8265 not found (expected 8086:24fd)\n");
    return false;
  }

  memset(dev, 0, sizeof(*dev));
  dev->pci = pci;
  dev->irq_vector = -1;

  printk("atto: iwl8265 pci %02x:%02x.%x id=%04x:%04x rev=%02x irq=%u/%u\n",
         (unsigned int)pci->bus, (unsigned int)pci->slot,
         (unsigned int)pci->function, (unsigned int)pci->vendor_id,
         (unsigned int)pci->device_id, (unsigned int)pci->revision,
         (unsigned int)pci->irq_line, (unsigned int)pci->irq_pin);

  if (!pci_enable_memory(pci) || !pci_enable_bus_master(pci)) {
    printk("atto: iwl8265 pci enable failed\n");
    return false;
  }

  dev->regs = (volatile uint8_t *)pci_map_bar(pci, 0, &dev->regs_size);
  if (dev->regs == NULL) {
    printk("atto: iwl8265 bar0 map failed\n");
    return false;
  }

  printk("atto: iwl8265 bar0 mapped %p size=0x%lx\n", (void *)dev->regs,
         (unsigned long)dev->regs_size);

  if (dev->regs_size < IWL8265_MIN_BAR0_SIZE) {
    printk("atto: iwl8265 bar0 too small: 0x%lx (need >= 0x%x)\n",
           (unsigned long)dev->regs_size, (unsigned int)IWL8265_MIN_BAR0_SIZE);
    dev->regs = NULL;
    dev->regs_size = 0;
    return false;
  }

  /* Mask device interrupts before enabling MSI-X. */
  iwl_write32(dev, IWM_CSR_INT_MASK, 0);
  iwl_write32(dev, IWM_CSR_INT, 0xffffffffU);

  {
    int vector = irq_alloc(iwl8265_irq, dev);

    if (vector >= 0) {
      if (pci_msi_enable(pci, (uint8_t)vector)) {
        dev->irq_vector = vector;
        dev->msi_enabled = true;
        printk("atto: iwl8265 msi-x/msi vector=%d\n", vector);
      } else {
        irq_free(vector);
        printk("atto: iwl8265 msi unavailable, using polling/disabled irq\n");
      }
    } else {
      printk("atto: iwl8265 no irq vector available\n");
    }
  }

  if (!iwl8265_alloc_ring(&dev->cmd, IWL8265_CMD_RING_SIZE,
                          sizeof(struct iwm_tfd), IWL8265_CMD_BUF_SIZE)) {
    printk("atto: iwl8265 cmd ring alloc failed\n");
    goto fail;
  }
  if (!iwl8265_alloc_ring(&dev->rx, IWL8265_RX_RING_SIZE, 8,
                          IWL8265_RX_BUF_SIZE)) {
    printk("atto: iwl8265 rx ring alloc failed\n");
    goto fail;
  }
  dev->kw_page = dma_alloc(ATTO_PAGE_SIZE, &dev->kw_page_phys);
  if (dev->kw_page == NULL) {
    printk("atto: iwl8265 kw page alloc failed\n");
    goto fail;
  }

  printk("atto: iwl8265 rings cmd=%u*%u rx=%u*%u\n",
         (unsigned int)dev->cmd.count, (unsigned int)IWL8265_CMD_BUF_SIZE,
         (unsigned int)dev->rx.count, (unsigned int)IWL8265_RX_BUF_SIZE);

  /* Parse firmware if present. */
  (void)iwl8265_load_firmware_file(dev, iwl8265_firmware_path());

  /* Stage A bring-up attempt (bounded, fail-safe). */
  {
    int rc = iwl8265_hw_start(dev);
    if (rc < 0)
      printk("atto: iwl8265 hw_start failed rc=%d\n", rc);
  }

  iwl8265_dump_state(dev);
  return true;

fail:
  iwl8265_hw_stop(dev);
  if (dev->kw_page != NULL) {
    dma_free(dev->kw_page, ATTO_PAGE_SIZE);
    dev->kw_page = NULL;
    dev->kw_page_phys = 0;
  }
  iwl8265_free_ring(&dev->rx);
  iwl8265_free_ring(&dev->cmd);
  if (dev->msi_enabled && dev->irq_vector >= 0) {
    irq_free(dev->irq_vector);
    dev->msi_enabled = false;
    dev->irq_vector = -1;
  }
  dev->regs = NULL;
  return false;
}
