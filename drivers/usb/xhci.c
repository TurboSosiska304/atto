/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/block.h>
#include <atto/console.h>
#include <atto/cpu.h>
#include <atto/dma.h>
#include <atto/errno.h>
#include <atto/irq.h>
#include <atto/net.h>
#include <atto/pci.h>
#include <atto/phys.h>
#include <atto/printk.h>
#include <atto/slab.h>
#include <atto/string.h>
#include <atto/xhci.h>

#include "hid.h"
#include "usb_cdc.h"
#include "usb_nic.h"
#include "usb_rndis.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define XHCI_CLASS_SERIAL 0x0c
#define XHCI_SUBCLASS_USB 0x03
#define XHCI_PROG_IF_XHCI 0x30

#define XHCI_TIMEOUT 10000000U
#define XHCI_TRANSFER_TIMEOUT 20000000U

/* Capability registers (offsets from BAR0). */
#define XHCI_CAP_CAPLENGTH 0x00
#define XHCI_CAP_HCSPARAMS1 0x04
#define XHCI_CAP_HCSPARAMS2 0x08
#define XHCI_CAP_HCCPARAMS1 0x10
#define XHCI_CAP_DBOFF 0x14
#define XHCI_CAP_RTSOFF 0x18

/* Operational registers (offsets from op base). */
#define XHCI_OP_USBCMD 0x00
#define XHCI_OP_USBSTS 0x04
#define XHCI_OP_PAGESIZE 0x08
#define XHCI_OP_CRCR 0x18
#define XHCI_OP_DCBAAP 0x30
#define XHCI_OP_CONFIG 0x38

/* USBCMD bits. */
#define XHCI_USBCMD_RUN (1U << 0)
#define XHCI_USBCMD_HCRST (1U << 1)
#define XHCI_USBCMD_INTE (1U << 2)

/* USBSTS bits. */
#define XHCI_USBSTS_HCH (1U << 0)
#define XHCI_USBSTS_CNR (1U << 11)

/* Port register offsets (from op base + 0x400 + (port-1)*0x10). */
#define XHCI_PORTSC 0x00

/* PORTSC bits. */
#define XHCI_PORTSC_CCS (1U << 0)
#define XHCI_PORTSC_PED (1U << 1)
#define XHCI_PORTSC_PR (1U << 4)
#define XHCI_PORTSC_PP (1U << 9)
#define XHCI_PORTSC_SPEED_SHIFT 10
#define XHCI_PORTSC_SPEED_MASK (0xfU << XHCI_PORTSC_SPEED_SHIFT)
#define XHCI_PORTSC_CSC (1U << 17)
#define XHCI_PORTSC_PEC (1U << 18)
#define XHCI_PORTSC_WRC (1U << 19)
#define XHCI_PORTSC_OCC (1U << 20)
#define XHCI_PORTSC_PRC (1U << 21)
#define XHCI_PORTSC_PLC (1U << 22)
#define XHCI_PORTSC_CEC (1U << 23)
#define XHCI_PORTSC_CHANGE_BITS                                                \
  (XHCI_PORTSC_CSC | XHCI_PORTSC_PEC | XHCI_PORTSC_WRC | XHCI_PORTSC_OCC |     \
   XHCI_PORTSC_PRC | XHCI_PORTSC_PLC | XHCI_PORTSC_CEC)

/* Interrupter registers (from runtime base + 0x20). */
#define XHCI_IMAN 0x00
#define XHCI_IMOD 0x04
#define XHCI_ERSTSZ 0x08
#define XHCI_ERSTBA 0x10
#define XHCI_ERDP 0x18

#define XHCI_IMAN_IP (1U << 0)
#define XHCI_IMAN_IE (1U << 1)

/* TRB types. */
#define TRB_NORMAL 1
#define TRB_SETUP_STAGE 2
#define TRB_DATA_STAGE 3
#define TRB_STATUS_STAGE 4
#define TRB_LINK 6
#define TRB_ENABLE_SLOT 9
#define TRB_DISABLE_SLOT 10
#define TRB_ADDRESS_DEVICE 11
#define TRB_CONFIGURE_ENDPOINT 12
#define TRB_EVALUATE_CONTEXT 13
#define TRB_NOOP_CMD 23
#define TRB_TRANSFER_EVENT 32
#define TRB_CMD_COMPLETION 33
#define TRB_PORT_STATUS_CHANGE 34

/* Completion codes. */
#define CC_SUCCESS 1
#define CC_SHORT_PACKET 13

/* USB requests. */
#define USB_REQ_GET_DESCRIPTOR 0x06
#define USB_REQ_SET_CONFIGURATION 0x09
#define USB_DESC_DEVICE 1
#define USB_DESC_CONFIGURATION 2

/* Mass storage. */
#define USB_CLASS_MASS_STORAGE 0x08
#define USB_SUBCLASS_SCSI 0x06
#define USB_PROTOCOL_BOT 0x50

/* HID boot keyboard. */
#define USB_CLASS_HID 0x03
#define USB_SUBCLASS_BOOT 0x01
#define USB_PROTOCOL_KEYBOARD 0x01
#define USB_REQ_SET_IDLE 0x0a
#define USB_REQ_SET_PROTOCOL 0x0b
#define USB_HID_PROTOCOL_BOOT 0
#define USB_HID_REPORT_LEN 8

/* CDC control requests. */
#define USB_REQ_GET_STRING 0x06
#define USB_REQ_SET_INTERFACE 0x0b
#define USB_DESC_STRING 3

#define USB_CDC_NTB_MAX USB_CDC_MAX_NTB
#define USB_CDC_RX_MAX_DATAGRAMS 16

/* USB hub class. */
#define USB_CLASS_HUB 0x09
#define USB_DESC_HUB 0x29
#define USB_DESC_SS_HUB 0x2a
#define USB_REQ_GET_STATUS 0x00
#define USB_REQ_CLEAR_FEATURE 0x01
#define USB_REQ_SET_FEATURE 0x03
#define USB_REQ_GET_HUB_DESCRIPTOR 0x06

#define USB_HUB_FEATURE_PORT_POWER 8
#define USB_HUB_FEATURE_C_PORT_CONNECTION 16
#define USB_HUB_FEATURE_C_PORT_ENABLE 17
#define USB_HUB_FEATURE_C_PORT_RESET 20

#define USB_PORT_STAT_CONNECTION 0x0001U
#define USB_PORT_STAT_ENABLE 0x0002U
#define USB_PORT_STAT_RESET 0x0010U
#define USB_PORT_STAT_POWER 0x0100U
#define USB_PORT_STAT_LOW_SPEED 0x0200U
#define USB_PORT_STAT_HIGH_SPEED 0x0400U

#define USB_PORT_STAT_C_CONNECTION 0x0001U
#define USB_PORT_STAT_C_ENABLE 0x0002U
#define USB_PORT_STAT_C_RESET 0x0010U

#define XHCI_MAX_SLOTS_TRACKED 32
#define XHCI_MAX_ROOT_PORTS 16
#define XHCI_MAX_HUB_PORTS 8

#define CBW_SIGNATURE 0x43425355U
#define CSW_SIGNATURE 0x53425355U

#define SCSI_INQUIRY 0x12
#define SCSI_READ_CAPACITY_10 0x25
#define SCSI_READ_10 0x28
#define SCSI_WRITE_10 0x2a

struct xhci_trb {
  uint32_t param_lo;
  uint32_t param_hi;
  uint32_t status;
  uint32_t control;
};

struct xhci_erst_entry {
  uint64_t base;
  uint32_t size;
  uint32_t rsvd;
};

struct xhci_ring {
  struct xhci_trb *trbs;
  uint64_t phys;
  uint32_t size;
  uint32_t enqueue;
  uint8_t cycle;
};

struct xhci_controller {
  uint8_t *base;
  uint8_t *op;
  uint8_t *rt;
  uint8_t *db;
  uint32_t context_size;
  uint8_t max_ports;
  uint8_t max_slots;

  uint64_t *dcbaa;
  uint64_t dcbaa_phys;

  struct xhci_ring cmd;
  struct xhci_ring event;
  struct xhci_erst_entry *erst;
  uint64_t erst_phys;

  uint8_t *scratchpad_array;
  uint64_t scratchpad_array_phys;
  uint8_t *scratchpad_bufs;
  uint64_t scratchpad_bufs_phys;
  uint32_t scratchpad_count;

  struct xhci_trb last_event;
  bool use_irq;
  int irq_vector;
  volatile bool event_pending;
};

struct xhci_device {
  struct xhci_controller *ctrl;
  uint8_t slot_id;
  uint8_t port_id;
  uint8_t speed;
  uint16_t max_packet0;

  uint8_t *input_ctx;
  uint64_t input_ctx_phys;
  uint8_t *device_ctx;
  uint64_t device_ctx_phys;

  struct xhci_ring ep0;
  struct xhci_ring bulk_in;
  struct xhci_ring bulk_out;
  uint8_t bulk_in_dci;
  uint8_t bulk_out_dci;
  uint8_t bulk_in_ep;
  uint8_t bulk_out_ep;
  uint16_t bulk_in_mps;
  uint16_t bulk_out_mps;

  uint8_t *dma_buf;
  uint64_t dma_buf_phys;
  uint32_t tag;
  struct block_device block;
};

struct xhci_hid_keyboard {
  struct xhci_controller *ctrl;
  uint8_t slot_id;
  uint8_t port_id;
  uint8_t speed;
  uint16_t max_packet0;

  uint8_t *input_ctx;
  uint64_t input_ctx_phys;
  uint8_t *device_ctx;
  uint64_t device_ctx_phys;

  struct xhci_ring ep0;
  struct xhci_ring intr_in;
  uint8_t intr_in_dci;
  uint8_t intr_in_ep;
  uint16_t intr_in_mps;
  uint8_t intr_interval;

  uint8_t *report_buf;
  uint64_t report_buf_phys;
  bool report_armed;
  struct usb_hid_keyboard kbd;
};

static struct xhci_hid_keyboard *g_hid_kbd;

struct xhci_cdc_net {
  struct xhci_controller *ctrl;
  uint8_t slot_id;
  uint8_t port_id;
  uint8_t speed;
  uint16_t max_packet0;

  uint8_t *input_ctx;
  uint64_t input_ctx_phys;
  uint8_t *device_ctx;
  uint64_t device_ctx_phys;

  struct xhci_ring ep0;
  struct xhci_ring bulk_in;
  struct xhci_ring bulk_out;
  uint8_t bulk_in_dci;
  uint8_t bulk_out_dci;
  uint8_t bulk_in_ep;
  uint8_t bulk_out_ep;
  uint16_t bulk_in_mps;
  uint16_t bulk_out_mps;

  uint8_t *ctrl_buf;
  uint64_t ctrl_buf_phys;
  uint8_t *rx_buf;
  uint64_t rx_buf_phys;
  uint8_t *tx_buf;
  uint64_t tx_buf_phys;

  bool rx_armed;
  bool tx_inflight;
  uint16_t tx_seq;
  uint32_t rx_packets;
  uint32_t tx_packets;
  uint32_t rx_errors;
  uint32_t tx_errors;

  struct usb_cdc_info info;
  struct net_device netdev;
};

static struct xhci_cdc_net *g_cdc_net;

struct xhci_usb_nic {
  struct xhci_controller *ctrl;
  uint8_t slot_id;
  uint8_t port_id;
  uint8_t speed;
  uint16_t max_packet0;

  uint8_t *input_ctx;
  uint64_t input_ctx_phys;
  uint8_t *device_ctx;
  uint64_t device_ctx_phys;

  struct xhci_ring ep0;
  struct xhci_ring bulk_in;
  struct xhci_ring bulk_out;
  uint8_t bulk_in_dci;
  uint8_t bulk_out_dci;
  uint8_t bulk_in_ep;
  uint8_t bulk_out_ep;
  uint16_t bulk_in_mps;
  uint16_t bulk_out_mps;

  uint8_t *ctrl_buf;
  uint64_t ctrl_buf_phys;
  uint8_t *rx_buf;
  uint64_t rx_buf_phys;
  uint8_t *tx_buf;
  uint64_t tx_buf_phys;

  bool rx_armed;
  bool tx_inflight;
  uint32_t rx_packets;
  uint32_t tx_packets;
  uint32_t rx_errors;
  uint32_t tx_errors;

  struct usb_nic nic;
  struct net_device netdev;
};

static struct xhci_usb_nic *g_usb_nic;

static struct xhci_controller g_ctrl;
static bool g_ctrl_ready;

enum xhci_slot_kind {
  XHCI_SLOT_NONE = 0,
  XHCI_SLOT_MSD,
  XHCI_SLOT_HID,
  XHCI_SLOT_CDC,
  XHCI_SLOT_HUB,
  XHCI_SLOT_USB_NIC
};

struct xhci_slot_info {
  enum xhci_slot_kind kind;
  void *ptr;
  uint8_t root_port;
  uint8_t hub_slot;
  uint8_t hub_port;
};

struct xhci_hub {
  struct xhci_controller *ctrl;
  uint8_t slot_id;
  uint8_t root_port;
  uint8_t speed;
  uint16_t max_packet0;

  uint8_t *input_ctx;
  uint64_t input_ctx_phys;
  uint8_t *device_ctx;
  uint64_t device_ctx_phys;

  struct xhci_ring ep0;
  uint8_t *dma_buf;
  uint64_t dma_buf_phys;

  uint8_t num_ports;
  uint8_t port_slot[XHCI_MAX_HUB_PORTS + 1];
  enum xhci_slot_kind port_kind[XHCI_MAX_HUB_PORTS + 1];
  bool port_connected[XHCI_MAX_HUB_PORTS + 1];
};

static struct xhci_slot_info g_slots[XHCI_MAX_SLOTS_TRACKED + 1];
static struct xhci_hub *g_hubs[4];
static uint8_t g_root_slot[XHCI_MAX_ROOT_PORTS + 1];
static enum xhci_slot_kind g_root_kind[XHCI_MAX_ROOT_PORTS + 1];
static bool g_root_connected[XHCI_MAX_ROOT_PORTS + 1];
static bool g_hotplug_enabled;

static void xhci_clear_slot_record(uint8_t slot_id);
static void xhci_record_slot(uint8_t slot_id, enum xhci_slot_kind kind,
                             void *ptr, uint8_t root_port, uint8_t hub_slot,
                             uint8_t hub_port);
struct xhci_hub;
static void hub_enumerate_port(struct xhci_hub *hub, uint8_t port);

static inline uint32_t mmio_read32(const void *base, uint32_t offset) {
  return *(volatile const uint32_t *)((const uint8_t *)base + offset);
}

static inline void mmio_write32(void *base, uint32_t offset, uint32_t value) {
  *(volatile uint32_t *)((uint8_t *)base + offset) = value;
}

static inline void mmio_write64(void *base, uint32_t offset, uint64_t value) {
  mmio_write32(base, offset, (uint32_t)value);
  mmio_write32(base, offset + 4, (uint32_t)(value >> 32));
}

static inline void mmio_write32_op(struct xhci_controller *ctrl, uint32_t reg,
                                   uint32_t value) {
  mmio_write32(ctrl->op, reg, value);
}

static inline uint32_t mmio_read32_op(struct xhci_controller *ctrl,
                                      uint32_t reg) {
  return mmio_read32(ctrl->op, reg);
}

static inline void mmio_write64_op(struct xhci_controller *ctrl, uint32_t reg,
                                   uint64_t value) {
  mmio_write64(ctrl->op, reg, value);
}

static uint32_t trb_type(const struct xhci_trb *trb) {
  return (trb->control >> 10) & 0x3fU;
}

static uint32_t trb_completion(const struct xhci_trb *trb) {
  return (trb->status >> 24) & 0xffU;
}

static uint8_t trb_slot_id(const struct xhci_trb *trb) {
  return (uint8_t)(trb->control >> 24);
}

static bool ring_init(struct xhci_ring *ring, uint32_t size) {
  uint64_t phys = 0;

  ring->trbs = dma_alloc(size * sizeof(struct xhci_trb), &phys);
  if (ring->trbs == NULL)
    return false;
  ring->phys = phys;
  ring->size = size;
  ring->enqueue = 0;
  ring->cycle = 1;

  /* Link TRB at the end points back to start and toggles cycle. */
  ring->trbs[size - 1].param_lo = (uint32_t)ring->phys;
  ring->trbs[size - 1].param_hi = (uint32_t)(ring->phys >> 32);
  ring->trbs[size - 1].status = 0;
  ring->trbs[size - 1].control = (TRB_LINK << 10) | (1U << 1) | ring->cycle;
  return true;
}

static void ring_push(struct xhci_ring *ring, const struct xhci_trb *src) {
  struct xhci_trb *dst = &ring->trbs[ring->enqueue];
  uint32_t control = src->control;

  dst->param_lo = src->param_lo;
  dst->param_hi = src->param_hi;
  dst->status = src->status;
  /* Set/clear cycle bit according to producer cycle. */
  if (ring->cycle)
    control |= 1U;
  else
    control &= ~1U;
  dst->control = control;

  ring->enqueue++;
  if (ring->enqueue == ring->size - 1) {
    uint32_t link_control = ring->trbs[ring->size - 1].control;

    /* Toggle cycle bit in link TRB and keep toggle-cycle flag. */
    if (ring->cycle)
      link_control |= 1U;
    else
      link_control &= ~1U;
    ring->trbs[ring->size - 1].control =
        (TRB_LINK << 10) | (1U << 1) | (link_control & 1U);
    ring->cycle ^= 1U;
    ring->enqueue = 0;
  }
}

static void ring_doorbell(struct xhci_controller *ctrl, uint8_t slot,
                          uint8_t target) {
  mmio_write32(ctrl->db, (uint32_t)slot * 4, target);
}

static bool wait_op_bits(struct xhci_controller *ctrl, uint32_t reg,
                         uint32_t mask, bool set, uint32_t timeout) {
  while (timeout-- > 0) {
    uint32_t value = mmio_read32_op(ctrl, reg);

    if (set ? ((value & mask) == mask) : ((value & mask) == 0))
      return true;
    cpu_relax();
  }

  return false;
}

static void xhci_irq(void *context) {
  struct xhci_controller *ctrl = context;
  uint32_t iman = mmio_read32(ctrl->rt, 0x20 + XHCI_IMAN);

  /* Clear interrupt pending (RW1C) and keep interrupt enable set. */
  mmio_write32(ctrl->rt, 0x20 + XHCI_IMAN,
               (iman & XHCI_IMAN_IE) | XHCI_IMAN_IE | XHCI_IMAN_IP);
  ctrl->event_pending = true;
}

static void event_ring_advance(struct xhci_controller *ctrl, uint32_t index) {
  uint64_t erdp = ctrl->event.phys + (uint64_t)index * sizeof(struct xhci_trb);

  /* Write ERDP with EHB (bit 3) to clear the busy condition. */
  mmio_write64(ctrl->rt, 0x20 + XHCI_ERDP, erdp | (1U << 3));
}

static bool poll_event(struct xhci_controller *ctrl, uint32_t timeout) {
  while (timeout-- > 0) {
    uint32_t index = ctrl->event.enqueue;
    struct xhci_trb *trb = &ctrl->event.trbs[index];
    uint32_t control = trb->control;
    uint8_t cycle = (uint8_t)(control & 1U);

    if (cycle == ctrl->event.cycle) {
      ctrl->last_event = *trb;
      ctrl->event.enqueue++;
      if (ctrl->event.enqueue == ctrl->event.size) {
        ctrl->event.enqueue = 0;
        ctrl->event.cycle ^= 1U;
      }
      event_ring_advance(ctrl, index);
      return true;
    }
    cpu_relax();
  }

  return false;
}

static bool wait_for_event(struct xhci_controller *ctrl, uint32_t expected_type,
                           uint32_t timeout) {
  uint64_t flags = cpu_save_flags();

  while (timeout-- > 0) {
    if (ctrl->use_irq)
      cpu_enable_interrupts();

    if (!poll_event(ctrl, 1)) {
      if (ctrl->use_irq) {
        cpu_disable_interrupts();
        ctrl->event_pending = false;
      }
      continue;
    }

    if (ctrl->use_irq)
      cpu_disable_interrupts();

    if (trb_type(&ctrl->last_event) == expected_type) {
      cpu_restore_flags(flags);
      return true;
    }
    /* Ignore port status change and other spurious events. */
  }

  cpu_restore_flags(flags);
  return false;
}

static bool submit_command(struct xhci_controller *ctrl,
                           const struct xhci_trb *cmd, uint32_t timeout) {
  ring_push(&ctrl->cmd, cmd);
  cpu_memory_barrier();
  ring_doorbell(ctrl, 0, 0);

  if (!wait_for_event(ctrl, TRB_CMD_COMPLETION, timeout)) {
    printk("atto: xhci cmd timeout\n");
    return false;
  }
  if (trb_completion(&ctrl->last_event) != CC_SUCCESS &&
      trb_completion(&ctrl->last_event) != CC_SHORT_PACKET) {
    printk("atto: xhci cmd cc=%u type=%u\n",
           (unsigned int)trb_completion(&ctrl->last_event),
           (unsigned int)trb_type(&ctrl->last_event));
    return false;
  }
  return true;
}

static uint8_t *ctx_ptr(uint8_t *base, uint32_t index, uint32_t ctx_size) {
  return base + index * ctx_size;
}

static void ctx_set32(uint8_t *ctx, uint32_t offset, uint32_t value) {
  *(volatile uint32_t *)(ctx + offset) = value;
}

static uint16_t speed_to_max_packet0(uint8_t speed) {
  switch (speed) {
  case 2: /* Low speed */
  case 1: /* Full speed */
    return 8;
  case 3: /* High speed */
    return 64;
  default: /* SuperSpeed and above */
    return 512;
  }
}

static uint32_t ep_type_bits(uint8_t ep, bool in) {
  /* xHCI endpoint type values: 4=control, 2=bulk out, 6=bulk in */
  if (ep == 0)
    return 4;
  return in ? 6 : 2;
}

static bool xhci_reset(struct xhci_controller *ctrl) {
  uint32_t cmd = mmio_read32_op(ctrl, XHCI_OP_USBCMD);

  /* Stop controller if running. */
  cmd &= ~XHCI_USBCMD_RUN;
  mmio_write32_op(ctrl, XHCI_OP_USBCMD, cmd);
  if (!wait_op_bits(ctrl, XHCI_OP_USBSTS, XHCI_USBSTS_HCH, true,
                    XHCI_TIMEOUT)) {
    printk("atto: xhci stop timeout\n");
    return false;
  }

  cmd = mmio_read32_op(ctrl, XHCI_OP_USBCMD);
  cmd |= XHCI_USBCMD_HCRST;
  mmio_write32_op(ctrl, XHCI_OP_USBCMD, cmd);

  if (!wait_op_bits(ctrl, XHCI_OP_USBCMD, XHCI_USBCMD_HCRST, false,
                    XHCI_TIMEOUT)) {
    printk("atto: xhci reset timeout\n");
    return false;
  }
  if (!wait_op_bits(ctrl, XHCI_OP_USBSTS, XHCI_USBSTS_CNR, false,
                    XHCI_TIMEOUT)) {
    printk("atto: xhci not ready\n");
    return false;
  }
  return true;
}

static bool xhci_setup_rings(struct xhci_controller *ctrl) {
  uint32_t crcr_lo;
  uint32_t crcr_hi;

  if (!ring_init(&ctrl->cmd, 256))
    return false;
  if (!ring_init(&ctrl->event, 256))
    return false;

  ctrl->erst = dma_alloc(sizeof(struct xhci_erst_entry), &ctrl->erst_phys);
  if (ctrl->erst == NULL)
    return false;
  ctrl->erst[0].base = ctrl->event.phys;
  ctrl->erst[0].size = ctrl->event.size;
  ctrl->erst[0].rsvd = 0;

  /* Command ring: RCS = 1. */
  crcr_lo = (uint32_t)ctrl->cmd.phys | 1U;
  crcr_hi = (uint32_t)(ctrl->cmd.phys >> 32);
  mmio_write64_op(ctrl, XHCI_OP_CRCR, ((uint64_t)crcr_hi << 32) | crcr_lo);

  /* Interrupter 0. */
  mmio_write32(ctrl->rt, 0x20 + XHCI_IMAN, 0);
  mmio_write32(ctrl->rt, 0x20 + XHCI_IMOD, 0);
  mmio_write32(ctrl->rt, 0x20 + XHCI_ERSTSZ, 1);
  mmio_write64(ctrl->rt, 0x20 + XHCI_ERSTBA, ctrl->erst_phys);
  mmio_write64(ctrl->rt, 0x20 + XHCI_ERDP, ctrl->event.phys | (1U << 3));
  if (ctrl->use_irq)
    mmio_write32(ctrl->rt, 0x20 + XHCI_IMAN, XHCI_IMAN_IE | XHCI_IMAN_IP);
  return true;
}

static bool xhci_setup_dcbaa(struct xhci_controller *ctrl) {
  uint32_t size = (uint32_t)(ctrl->max_slots + 1) * sizeof(uint64_t);
  uint32_t hcs2 = mmio_read32(ctrl->base, XHCI_CAP_HCSPARAMS2);
  uint32_t max_scratch_hi = (hcs2 >> 21) & 0x1fU;
  uint32_t max_scratch_lo = (hcs2 >> 27) & 0x1fU;

  ctrl->scratchpad_count = (max_scratch_hi << 5) | max_scratch_lo;
  ctrl->dcbaa = dma_alloc(size, &ctrl->dcbaa_phys);
  if (ctrl->dcbaa == NULL)
    return false;

  if (ctrl->scratchpad_count > 0) {
    uint32_t array_size = ctrl->scratchpad_count * sizeof(uint64_t);
    uint32_t buf_size = ctrl->scratchpad_count * ATTO_PAGE_SIZE;
    uint32_t i;

    ctrl->scratchpad_array =
        dma_alloc(array_size, &ctrl->scratchpad_array_phys);
    ctrl->scratchpad_bufs = dma_alloc(buf_size, &ctrl->scratchpad_bufs_phys);
    if (ctrl->scratchpad_array == NULL || ctrl->scratchpad_bufs == NULL)
      return false;

    for (i = 0; i < ctrl->scratchpad_count; i++) {
      uint64_t *arr = (uint64_t *)ctrl->scratchpad_array;

      arr[i] = ctrl->scratchpad_bufs_phys + (uint64_t)i * ATTO_PAGE_SIZE;
    }
    ctrl->dcbaa[0] = ctrl->scratchpad_array_phys;
  }

  mmio_write64_op(ctrl, XHCI_OP_DCBAAP, ctrl->dcbaa_phys);
  mmio_write32_op(ctrl, XHCI_OP_CONFIG, ctrl->max_slots);
  return true;
}

static bool xhci_start(struct xhci_controller *ctrl) {
  uint32_t cmd = mmio_read32_op(ctrl, XHCI_OP_USBCMD);

  cmd |= XHCI_USBCMD_RUN;
  if (ctrl->use_irq)
    cmd |= XHCI_USBCMD_INTE;
  else
    cmd &= ~XHCI_USBCMD_INTE;
  mmio_write32_op(ctrl, XHCI_OP_USBCMD, cmd);
  return wait_op_bits(ctrl, XHCI_OP_USBSTS, XHCI_USBSTS_HCH, false,
                      XHCI_TIMEOUT);
}

static uint32_t port_reg_offset(uint8_t port) {
  return 0x400U + (uint32_t)(port - 1) * 0x10U;
}

static uint32_t port_read(struct xhci_controller *ctrl, uint8_t port) {
  return mmio_read32_op(ctrl, port_reg_offset(port) + XHCI_PORTSC);
}

static void port_write(struct xhci_controller *ctrl, uint8_t port,
                       uint32_t value) {
  mmio_write32_op(ctrl, port_reg_offset(port) + XHCI_PORTSC, value);
}

static void port_clear_changes(struct xhci_controller *ctrl, uint8_t port) {
  uint32_t value = port_read(ctrl, port);

  value &= ~(XHCI_PORTSC_PED | XHCI_PORTSC_PR);
  value |= XHCI_PORTSC_CHANGE_BITS;
  port_write(ctrl, port, value);
}

static bool port_reset(struct xhci_controller *ctrl, uint8_t port) {
  uint32_t value;
  uint32_t timeout;

  value = port_read(ctrl, port);
  if ((value & XHCI_PORTSC_CCS) == 0)
    return false;

  /* Power on if needed. */
  if ((value & XHCI_PORTSC_PP) == 0) {
    value = (value & ~XHCI_PORTSC_CHANGE_BITS) | XHCI_PORTSC_PP;
    port_write(ctrl, port, value);
    for (timeout = 0; timeout < 1000000; timeout++)
      cpu_relax();
  }

  port_clear_changes(ctrl, port);
  value = port_read(ctrl, port);
  value &= ~XHCI_PORTSC_CHANGE_BITS;
  value |= XHCI_PORTSC_PR | XHCI_PORTSC_PP;
  port_write(ctrl, port, value);

  for (timeout = XHCI_TIMEOUT; timeout > 0; timeout--) {
    value = port_read(ctrl, port);
    if ((value & XHCI_PORTSC_PRC) != 0)
      break;
    cpu_relax();
  }
  if ((value & XHCI_PORTSC_PRC) == 0)
    return false;

  /* Clear PRC. */
  port_clear_changes(ctrl, port);
  value = port_read(ctrl, port);
  return (value & XHCI_PORTSC_PED) != 0;
}

static bool cmd_enable_slot(struct xhci_controller *ctrl, uint8_t *slot_id) {
  struct xhci_trb trb;

  memset(&trb, 0, sizeof(trb));
  trb.control = (TRB_ENABLE_SLOT << 10);
  if (!submit_command(ctrl, &trb, XHCI_TIMEOUT))
    return false;
  *slot_id = trb_slot_id(&ctrl->last_event);
  return *slot_id != 0 && *slot_id <= ctrl->max_slots;
}

static bool cmd_disable_slot(struct xhci_controller *ctrl, uint8_t slot_id) {
  struct xhci_trb trb;

  memset(&trb, 0, sizeof(trb));
  trb.control = (TRB_DISABLE_SLOT << 10) | ((uint32_t)slot_id << 24);
  return submit_command(ctrl, &trb, XHCI_TIMEOUT);
}

static bool cmd_address_device(struct xhci_controller *ctrl, uint8_t slot_id,
                               uint8_t speed, uint8_t root_port,
                               uint32_t route_string, uint8_t parent_slot,
                               uint8_t parent_port, bool mtt,
                               uint16_t max_packet0, uint8_t *input_ctx,
                               uint64_t input_ctx_phys, struct xhci_ring *ep0) {
  struct xhci_trb trb;
  uint8_t *ictl;
  uint8_t *slot;
  uint8_t *ep0_ctx;
  uint32_t ctx_size = ctrl->context_size;
  uint32_t slot_dw0;
  uint32_t slot_dw2 = 0;

  memset(input_ctx, 0, ctx_size * 33);
  ictl = ctx_ptr(input_ctx, 0, ctx_size);
  slot = ctx_ptr(input_ctx, 1, ctx_size);
  ep0_ctx = ctx_ptr(input_ctx, 2, ctx_size);

  /* Add slot and EP0 contexts. */
  ctx_set32(ictl, 0, 0);
  ctx_set32(ictl, 4, (1U << 0) | (1U << 1));

  /* Slot context. */
  slot_dw0 = (1U << 27) | ((uint32_t)speed << 20) | (route_string & 0xfffffU);
  if (mtt)
    slot_dw0 |= (1U << 25);
  ctx_set32(slot, 0, slot_dw0);
  ctx_set32(slot, 4, ((uint32_t)root_port << 16));
  if (parent_slot != 0) {
    slot_dw2 = ((uint32_t)parent_slot << 24) | ((uint32_t)parent_port << 16);
  }
  ctx_set32(slot, 8, slot_dw2);

  /* EP0 context. */
  ctx_set32(ep0_ctx, 0, 0);
  ctx_set32(ep0_ctx, 4,
            ((uint32_t)max_packet0 << 16) | (ep_type_bits(0, true) << 3) |
                (3U << 1));
  ctx_set32(ep0_ctx, 8, (uint32_t)ep0->phys | 1U);
  ctx_set32(ep0_ctx, 12, (uint32_t)(ep0->phys >> 32));
  ctx_set32(ep0_ctx, 16, 8);

  memset(&trb, 0, sizeof(trb));
  trb.param_lo = (uint32_t)input_ctx_phys;
  trb.param_hi = (uint32_t)(input_ctx_phys >> 32);
  trb.control = (TRB_ADDRESS_DEVICE << 10) | ((uint32_t)slot_id << 24);
  return submit_command(ctrl, &trb, XHCI_TIMEOUT);
}

static bool ep0_transfer(struct xhci_device *dev, uint8_t request_type,
                         uint8_t request, uint16_t value, uint16_t index,
                         void *data, uint16_t length, bool in) {
  struct xhci_controller *ctrl = dev->ctrl;
  struct xhci_trb trb;
  uint64_t data_phys = dev->dma_buf_phys;
  uint32_t setup0;
  uint32_t setup1;

  if (length > 4096)
    return false;

  setup0 = (uint32_t)request_type | ((uint32_t)request << 8) |
           ((uint32_t)value << 16);
  setup1 = (uint32_t)index | ((uint32_t)length << 16);

  memset(&trb, 0, sizeof(trb));
  trb.param_lo = setup0;
  trb.param_hi = setup1;
  trb.status = 8; /* setup packet length */
  /* TRT: 2=OUT data, 3=IN data, 0=no data. IDT=1 for setup. */
  if (length == 0)
    trb.control = (TRB_SETUP_STAGE << 10) | (1U << 6) | (1U << 1);
  else
    trb.control = (TRB_SETUP_STAGE << 10) | (1U << 6) | (1U << 1) |
                  ((in ? 3U : 2U) << 16);
  ring_push(&dev->ep0, &trb);

  if (length > 0) {
    if (in)
      memset(dev->dma_buf, 0, length);
    else
      memcpy(dev->dma_buf, data, length);

    memset(&trb, 0, sizeof(trb));
    trb.param_lo = (uint32_t)data_phys;
    trb.param_hi = (uint32_t)(data_phys >> 32);
    trb.status = length;
    trb.control = (TRB_DATA_STAGE << 10) | (1U << 1) | (in ? (1U << 16) : 0);
    ring_push(&dev->ep0, &trb);
  }

  /* Status stage: direction opposite of data, or IN if no data. */
  memset(&trb, 0, sizeof(trb));
  trb.param_lo = 0;
  trb.param_hi = 0;
  trb.status = 0;
  trb.control = (TRB_STATUS_STAGE << 10) | (1U << 5);
  if (length == 0 || !in)
    trb.control |= (1U << 16); /* IN */
  ring_push(&dev->ep0, &trb);

  cpu_memory_barrier();
  ring_doorbell(ctrl, dev->slot_id, 1);

  if (!wait_for_event(ctrl, TRB_TRANSFER_EVENT, XHCI_TRANSFER_TIMEOUT)) {
    printk("atto: usb ep0 timeout\n");
    return false;
  }
  if (trb_completion(&ctrl->last_event) != CC_SUCCESS &&
      trb_completion(&ctrl->last_event) != CC_SHORT_PACKET) {
    printk("atto: usb ep0 cc=%u\n",
           (unsigned int)trb_completion(&ctrl->last_event));
    return false;
  }

  if (length > 0 && in)
    memcpy(data, dev->dma_buf, length);
  return true;
}

static bool usb_get_descriptor(struct xhci_device *dev, uint8_t type,
                               uint8_t index, void *buf, uint16_t len) {
  return ep0_transfer(dev, 0x80, USB_REQ_GET_DESCRIPTOR,
                      (uint16_t)((type << 8) | index), 0, buf, len, true);
}

static bool usb_set_configuration(struct xhci_device *dev, uint8_t config) {
  return ep0_transfer(dev, 0x00, USB_REQ_SET_CONFIGURATION, config, 0, NULL, 0,
                      true);
}

static bool cmd_configure_endpoints(struct xhci_device *dev) {
  struct xhci_controller *ctrl = dev->ctrl;
  struct xhci_trb trb;
  uint32_t ctx_size = ctrl->context_size;
  uint8_t *ictl;
  uint8_t *slot;
  uint8_t *ep_out;
  uint8_t *ep_in;
  uint32_t max_dci = dev->bulk_in_dci;

  if (dev->bulk_out_dci > max_dci)
    max_dci = dev->bulk_out_dci;

  memset(dev->input_ctx, 0, ctx_size * 33);
  ictl = ctx_ptr(dev->input_ctx, 0, ctx_size);
  slot = ctx_ptr(dev->input_ctx, 1, ctx_size);
  ep_out = ctx_ptr(dev->input_ctx, 1 + dev->bulk_out_dci, ctx_size);
  ep_in = ctx_ptr(dev->input_ctx, 1 + dev->bulk_in_dci, ctx_size);

  ctx_set32(ictl, 0, 0);
  ctx_set32(ictl, 4,
            (1U << 0) | (1U << dev->bulk_out_dci) | (1U << dev->bulk_in_dci));

  /* Copy slot context info: context entries must include our endpoints. */
  ctx_set32(slot, 0, (max_dci << 27) | ((uint32_t)dev->speed << 20));
  ctx_set32(slot, 4, ((uint32_t)dev->port_id << 16));

  /* Bulk OUT endpoint. */
  ctx_set32(ep_out, 4,
            ((uint32_t)dev->bulk_out_mps << 16) | (3U << 1) |
                (ep_type_bits(dev->bulk_out_ep, false) << 3));
  ctx_set32(ep_out, 8, (uint32_t)dev->bulk_out.phys | 1U);
  ctx_set32(ep_out, 12, (uint32_t)(dev->bulk_out.phys >> 32));
  ctx_set32(ep_out, 16, dev->bulk_out_mps);

  /* Bulk IN endpoint. */
  ctx_set32(ep_in, 4,
            ((uint32_t)dev->bulk_in_mps << 16) | (3U << 1) |
                (ep_type_bits(dev->bulk_in_ep, true) << 3));
  ctx_set32(ep_in, 8, (uint32_t)dev->bulk_in.phys | 1U);
  ctx_set32(ep_in, 12, (uint32_t)(dev->bulk_in.phys >> 32));
  ctx_set32(ep_in, 16, dev->bulk_in_mps);

  memset(&trb, 0, sizeof(trb));
  trb.param_lo = (uint32_t)dev->input_ctx_phys;
  trb.param_hi = (uint32_t)(dev->input_ctx_phys >> 32);
  trb.control = (TRB_CONFIGURE_ENDPOINT << 10) | ((uint32_t)dev->slot_id << 24);
  return submit_command(ctrl, &trb, XHCI_TIMEOUT);
}

static bool bulk_transfer(struct xhci_device *dev, struct xhci_ring *ring,
                          uint8_t dci, void *buf, uint32_t len, bool in) {
  struct xhci_controller *ctrl = dev->ctrl;
  struct xhci_trb trb;

  if (len > 0) {
    if (!in)
      memcpy(dev->dma_buf, buf, len);
    else
      memset(dev->dma_buf, 0, len);
  }

  memset(&trb, 0, sizeof(trb));
  trb.param_lo = (uint32_t)dev->dma_buf_phys;
  trb.param_hi = (uint32_t)(dev->dma_buf_phys >> 32);
  trb.status = len;
  trb.control = (TRB_NORMAL << 10) | (1U << 5); /* IOC */
  ring_push(ring, &trb);

  cpu_memory_barrier();
  ring_doorbell(ctrl, dev->slot_id, dci);

  if (!wait_for_event(ctrl, TRB_TRANSFER_EVENT, XHCI_TRANSFER_TIMEOUT)) {
    printk("atto: usb bulk timeout\n");
    return false;
  }
  if (trb_completion(&ctrl->last_event) != CC_SUCCESS &&
      trb_completion(&ctrl->last_event) != CC_SHORT_PACKET) {
    printk("atto: usb bulk cc=%u\n",
           (unsigned int)trb_completion(&ctrl->last_event));
    return false;
  }

  if (in && len > 0)
    memcpy(buf, dev->dma_buf, len);
  return true;
}

static bool bot_command(struct xhci_device *dev, const void *cbw_cmd,
                        uint8_t cmd_len, void *data, uint32_t data_len,
                        bool in) {
  uint8_t cbw[31];
  uint8_t csw[13];
  uint32_t residue = 0;

  if (cmd_len > 16)
    return false;

  memset(cbw, 0, sizeof(cbw));
  *(uint32_t *)(cbw + 0) = CBW_SIGNATURE;
  *(uint32_t *)(cbw + 4) = ++dev->tag;
  *(uint32_t *)(cbw + 8) = data_len;
  cbw[12] = in ? 0x80 : 0x00;
  cbw[13] = 0; /* LUN */
  cbw[14] = cmd_len;
  memcpy(cbw + 15, cbw_cmd, cmd_len);

  if (!bulk_transfer(dev, &dev->bulk_out, dev->bulk_out_dci, cbw, sizeof(cbw),
                     false))
    return false;

  if (data_len > 0) {
    if (!bulk_transfer(dev, in ? &dev->bulk_in : &dev->bulk_out,
                       in ? dev->bulk_in_dci : dev->bulk_out_dci, data,
                       data_len, in)) {
      return false;
    }
  }

  memset(csw, 0, sizeof(csw));
  if (!bulk_transfer(dev, &dev->bulk_in, dev->bulk_in_dci, csw, sizeof(csw),
                     true))
    return false;

  if (*(uint32_t *)(csw + 0) != CSW_SIGNATURE)
    return false;
  if (*(uint32_t *)(csw + 4) != dev->tag)
    return false;
  residue = *(uint32_t *)(csw + 8);
  (void)residue;
  if (csw[12] != 0)
    return false;
  return true;
}

static void be16(uint8_t *p, uint16_t v) {
  p[0] = (uint8_t)(v >> 8);
  p[1] = (uint8_t)v;
}

static void be32(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)(v >> 24);
  p[1] = (uint8_t)(v >> 16);
  p[2] = (uint8_t)(v >> 8);
  p[3] = (uint8_t)v;
}

static uint32_t rd_be32(const uint8_t *p) {
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
         ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static bool scsi_inquiry(struct xhci_device *dev) {
  uint8_t cmd[6];
  uint8_t data[36];

  memset(cmd, 0, sizeof(cmd));
  cmd[0] = SCSI_INQUIRY;
  cmd[4] = sizeof(data);
  if (!bot_command(dev, cmd, sizeof(cmd), data, sizeof(data), true))
    return false;
  /* Accept peripheral type 0 (direct access). */
  if ((data[0] & 0x1f) != 0)
    return false;
  return true;
}

static bool scsi_read_capacity(struct xhci_device *dev, uint64_t *sectors,
                               uint32_t *sector_size) {
  uint8_t cmd[10];
  uint8_t data[8];
  uint32_t last_lba;
  uint32_t block_size;

  memset(cmd, 0, sizeof(cmd));
  cmd[0] = SCSI_READ_CAPACITY_10;
  if (!bot_command(dev, cmd, sizeof(cmd), data, sizeof(data), true))
    return false;

  last_lba = rd_be32(data + 0);
  block_size = rd_be32(data + 4);
  if (block_size == 0)
    return false;
  *sector_size = block_size;
  *sectors = (uint64_t)last_lba + 1;
  return true;
}

static bool scsi_read10(struct xhci_device *dev, uint32_t lba, uint16_t count,
                        void *buf) {
  uint8_t cmd[10];

  memset(cmd, 0, sizeof(cmd));
  cmd[0] = SCSI_READ_10;
  be32(cmd + 2, lba);
  be16(cmd + 7, count);
  return bot_command(dev, cmd, sizeof(cmd), buf,
                     (uint32_t)count * dev->block.sector_size, true);
}

static bool scsi_write10(struct xhci_device *dev, uint32_t lba, uint16_t count,
                         const void *buf) {
  uint8_t cmd[10];

  memset(cmd, 0, sizeof(cmd));
  cmd[0] = SCSI_WRITE_10;
  be32(cmd + 2, lba);
  be16(cmd + 7, count);
  return bot_command(dev, cmd, sizeof(cmd), (void *)buf,
                     (uint32_t)count * dev->block.sector_size, false);
}

#define USB_DMA_SIZE (64 * 1024)

static int usb_block_read(struct block_device *device, uint64_t lba,
                          void *buffer, size_t count) {
  struct xhci_device *dev = device->private_data;
  size_t done = 0;

  while (done < count) {
    size_t chunk = count - done;
    size_t max_chunk = USB_DMA_SIZE / device->sector_size;

    if (chunk > max_chunk)
      chunk = max_chunk;
    if (chunk > 65535)
      chunk = 65535;
    if (!scsi_read10(dev, (uint32_t)(lba + done), (uint16_t)chunk,
                     (uint8_t *)buffer + done * device->sector_size))
      return -EIO;
    done += chunk;
  }

  return 0;
}

static int usb_block_write(struct block_device *device, uint64_t lba,
                           const void *buffer, size_t count) {
  struct xhci_device *dev = device->private_data;
  size_t done = 0;

  while (done < count) {
    size_t chunk = count - done;
    size_t max_chunk = USB_DMA_SIZE / device->sector_size;

    if (chunk > max_chunk)
      chunk = max_chunk;
    if (chunk > 65535)
      chunk = 65535;
    if (!scsi_write10(dev, (uint32_t)(lba + done), (uint16_t)chunk,
                      (const uint8_t *)buffer + done * device->sector_size))
      return -EIO;
    done += chunk;
  }

  return 0;
}

static const struct block_ops usb_block_ops = {
    .read = usb_block_read,
    .write = usb_block_write,
};

static bool parse_config(struct xhci_device *dev, const uint8_t *buf,
                         uint16_t len) {
  uint16_t offset = 0;
  bool found_iface = false;
  uint8_t ep_in = 0;
  uint8_t ep_out = 0;
  uint16_t mps_in = 0;
  uint16_t mps_out = 0;

  while (offset + 2 <= len) {
    uint8_t dlen = buf[offset];
    uint8_t dtype = buf[offset + 1];

    if (dlen < 2 || offset + dlen > len)
      break;

    if (dtype == 2 && dlen >= 9) {
      /* Configuration descriptor - keep scanning. */
    } else if (dtype == 4 && dlen >= 9) {
      uint8_t class_code = buf[offset + 5];
      uint8_t subclass = buf[offset + 6];
      uint8_t protocol = buf[offset + 7];

      found_iface =
          (class_code == USB_CLASS_MASS_STORAGE &&
           subclass == USB_SUBCLASS_SCSI && protocol == USB_PROTOCOL_BOT);
      ep_in = 0;
      ep_out = 0;
      mps_in = 0;
      mps_out = 0;
    } else if (dtype == 5 && dlen >= 7 && found_iface) {
      uint8_t addr = buf[offset + 2];
      uint8_t attr = buf[offset + 3];
      uint16_t mps =
          (uint16_t)buf[offset + 4] | ((uint16_t)buf[offset + 5] << 8);
      uint8_t ep_num = addr & 0x0fU;
      bool is_in = (addr & 0x80U) != 0;

      if ((attr & 0x3U) == 2) { /* bulk */
        if (is_in && ep_in == 0) {
          ep_in = ep_num;
          mps_in = mps;
        } else if (!is_in && ep_out == 0) {
          ep_out = ep_num;
          mps_out = mps;
        }
      }
    }

    if (found_iface && ep_in != 0 && ep_out != 0) {
      dev->bulk_in_ep = ep_in;
      dev->bulk_out_ep = ep_out;
      dev->bulk_in_dci = (uint8_t)(ep_in * 2 + 1);
      dev->bulk_out_dci = (uint8_t)(ep_out * 2);
      dev->bulk_in_mps = mps_in;
      dev->bulk_out_mps = mps_out;
      return true;
    }

    offset = (uint16_t)(offset + dlen);
  }

  return false;
}

static void free_device(struct xhci_device *dev) {
  if (dev == NULL)
    return;
  if (dev->input_ctx != NULL)
    dma_free(dev->input_ctx, dev->ctrl->context_size * 33);
  if (dev->device_ctx != NULL)
    dma_free(dev->device_ctx, dev->ctrl->context_size * 32);
  if (dev->ep0.trbs != NULL)
    dma_free(dev->ep0.trbs, dev->ep0.size * sizeof(struct xhci_trb));
  if (dev->bulk_in.trbs != NULL)
    dma_free(dev->bulk_in.trbs, dev->bulk_in.size * sizeof(struct xhci_trb));
  if (dev->bulk_out.trbs != NULL)
    dma_free(dev->bulk_out.trbs, dev->bulk_out.size * sizeof(struct xhci_trb));
  if (dev->dma_buf != NULL)
    dma_free(dev->dma_buf, USB_DMA_SIZE);
  kfree(dev);
}

static bool parse_hid_keyboard_config(const uint8_t *buf, uint16_t len,
                                      uint8_t *ep, uint16_t *mps,
                                      uint8_t *interval) {
  uint16_t offset = 0;
  bool found_iface = false;

  *ep = 0;
  *mps = 0;
  *interval = 10;

  while (offset + 2 <= len) {
    uint8_t dlen = buf[offset];
    uint8_t dtype = buf[offset + 1];

    if (dlen < 2 || offset + dlen > len)
      break;

    if (dtype == 4 && dlen >= 9) {
      uint8_t class_code = buf[offset + 5];
      uint8_t subclass = buf[offset + 6];
      uint8_t protocol = buf[offset + 7];

      printk("atto: usb iface class=%u sub=%u proto=%u\n",
             (unsigned int)class_code, (unsigned int)subclass,
             (unsigned int)protocol);
      found_iface =
          (class_code == USB_CLASS_HID && subclass == USB_SUBCLASS_BOOT &&
           protocol == USB_PROTOCOL_KEYBOARD);
      *ep = 0;
      *mps = 0;
    } else if (dtype == 5 && dlen >= 7 && found_iface) {
      uint8_t addr = buf[offset + 2];
      uint8_t attr = buf[offset + 3];
      uint16_t ep_mps =
          (uint16_t)buf[offset + 4] | ((uint16_t)buf[offset + 5] << 8);
      uint8_t ep_num = addr & 0x0fU;
      bool is_in = (addr & 0x80U) != 0;

      if ((attr & 0x3U) == 3 && is_in && ep_num != 0) {
        *ep = ep_num;
        *mps = ep_mps;
        *interval = buf[offset + 6];
        if (*interval == 0)
          *interval = 10;
        return true;
      }
    }

    offset = (uint16_t)(offset + dlen);
  }

  return false;
}

static void free_hid_keyboard(struct xhci_hid_keyboard *kbd) {
  if (kbd == NULL)
    return;
  if (kbd->ctrl != NULL) {
    if (kbd->input_ctx != NULL)
      dma_free(kbd->input_ctx, kbd->ctrl->context_size * 33);
    if (kbd->device_ctx != NULL)
      dma_free(kbd->device_ctx, kbd->ctrl->context_size * 32);
  }
  if (kbd->ep0.trbs != NULL)
    dma_free(kbd->ep0.trbs, kbd->ep0.size * sizeof(struct xhci_trb));
  if (kbd->intr_in.trbs != NULL)
    dma_free(kbd->intr_in.trbs, kbd->intr_in.size * sizeof(struct xhci_trb));
  if (kbd->report_buf != NULL)
    dma_free(kbd->report_buf, 256);
  kfree(kbd);
}

static bool kbd_ep0_transfer(struct xhci_hid_keyboard *kbd,
                             uint8_t request_type, uint8_t request,
                             uint16_t value, uint16_t index, void *data,
                             uint16_t length, bool in) {
  struct xhci_controller *ctrl = kbd->ctrl;
  struct xhci_trb trb;
  uint64_t data_phys = kbd->report_buf_phys;
  uint32_t setup0;
  uint32_t setup1;

  if (length > 256)
    return false;

  setup0 = (uint32_t)request_type | ((uint32_t)request << 8) |
           ((uint32_t)value << 16);
  setup1 = (uint32_t)index | ((uint32_t)length << 16);

  memset(&trb, 0, sizeof(trb));
  trb.param_lo = setup0;
  trb.param_hi = setup1;
  trb.status = 8;
  if (length == 0)
    trb.control = (TRB_SETUP_STAGE << 10) | (1U << 6) | (1U << 1);
  else
    trb.control = (TRB_SETUP_STAGE << 10) | (1U << 6) | (1U << 1) |
                  ((in ? 3U : 2U) << 16);
  ring_push(&kbd->ep0, &trb);

  if (length > 0) {
    if (in)
      memset(kbd->report_buf, 0, length);
    else
      memcpy(kbd->report_buf, data, length);

    memset(&trb, 0, sizeof(trb));
    trb.param_lo = (uint32_t)data_phys;
    trb.param_hi = (uint32_t)(data_phys >> 32);
    trb.status = length;
    trb.control = (TRB_DATA_STAGE << 10) | (1U << 1) | (in ? (1U << 16) : 0);
    ring_push(&kbd->ep0, &trb);
  }

  memset(&trb, 0, sizeof(trb));
  trb.param_lo = 0;
  trb.param_hi = 0;
  trb.status = 0;
  trb.control = (TRB_STATUS_STAGE << 10) | (1U << 5);
  if (length == 0 || !in)
    trb.control |= (1U << 16);
  ring_push(&kbd->ep0, &trb);

  cpu_memory_barrier();
  ring_doorbell(ctrl, kbd->slot_id, 1);

  if (!wait_for_event(ctrl, TRB_TRANSFER_EVENT, XHCI_TRANSFER_TIMEOUT))
    return false;
  if (trb_completion(&ctrl->last_event) != CC_SUCCESS &&
      trb_completion(&ctrl->last_event) != CC_SHORT_PACKET)
    return false;
  return true;
}

static uint32_t encode_interval(uint8_t speed, uint8_t interval) {
  uint32_t value = interval;

  if (value == 0)
    value = 10;

  /* For high/super speed interval is 2^(interval-1) microframes. */
  if (speed >= 3) {
    uint32_t exp = 0;

    while ((1U << exp) < value && exp < 15)
      exp++;
    if (exp < 3)
      exp = 3;
    return exp;
  }

  /* For low/full speed convert ms-ish value to 2^(interval-1) frames. */
  {
    uint32_t exp = 3;

    while ((1U << (exp - 1)) < value && exp < 11)
      exp++;
    return exp;
  }
}

static bool kbd_cmd_configure_endpoint(struct xhci_hid_keyboard *kbd) {
  struct xhci_controller *ctrl = kbd->ctrl;
  struct xhci_trb trb;
  uint32_t ctx_size = ctrl->context_size;
  uint8_t *ictl;
  uint8_t *slot;
  uint8_t *ep_in;
  uint32_t interval;

  memset(kbd->input_ctx, 0, ctx_size * 33);
  ictl = ctx_ptr(kbd->input_ctx, 0, ctx_size);
  slot = ctx_ptr(kbd->input_ctx, 1, ctx_size);
  ep_in = ctx_ptr(kbd->input_ctx, 1 + kbd->intr_in_dci, ctx_size);

  ctx_set32(ictl, 0, 0);
  ctx_set32(ictl, 4, (1U << 0) | (1U << kbd->intr_in_dci));

  ctx_set32(slot, 0,
            ((uint32_t)kbd->intr_in_dci << 27) | ((uint32_t)kbd->speed << 20));
  ctx_set32(slot, 4, ((uint32_t)kbd->port_id << 16));

  interval = encode_interval(kbd->speed, kbd->intr_interval);
  ctx_set32(ep_in, 0, interval << 16);
  ctx_set32(ep_in, 4,
            ((uint32_t)kbd->intr_in_mps << 16) | (3U << 1) | (7U << 3));
  ctx_set32(ep_in, 8, (uint32_t)kbd->intr_in.phys | 1U);
  ctx_set32(ep_in, 12, (uint32_t)(kbd->intr_in.phys >> 32));
  ctx_set32(ep_in, 16, kbd->intr_in_mps);

  memset(&trb, 0, sizeof(trb));
  trb.param_lo = (uint32_t)kbd->input_ctx_phys;
  trb.param_hi = (uint32_t)(kbd->input_ctx_phys >> 32);
  trb.control = (TRB_CONFIGURE_ENDPOINT << 10) | ((uint32_t)kbd->slot_id << 24);
  return submit_command(ctrl, &trb, XHCI_TIMEOUT);
}

static bool kbd_submit_report(struct xhci_hid_keyboard *kbd) {
  struct xhci_trb trb;

  if (kbd->report_armed)
    return true;

  memset(kbd->report_buf, 0, USB_HID_REPORT_LEN);
  memset(&trb, 0, sizeof(trb));
  trb.param_lo = (uint32_t)kbd->report_buf_phys;
  trb.param_hi = (uint32_t)(kbd->report_buf_phys >> 32);
  trb.status = USB_HID_REPORT_LEN;
  trb.control = (TRB_NORMAL << 10) | (1U << 5);
  ring_push(&kbd->intr_in, &trb);
  cpu_memory_barrier();
  ring_doorbell(kbd->ctrl, kbd->slot_id, kbd->intr_in_dci);
  kbd->report_armed = true;
  return true;
}

static void cdc_net_log_info(const struct usb_cdc_info *info) {
  const char *kind = "ecm";

  if (info->kind == USB_CDC_KIND_NCM)
    kind = "ncm";
  else if (info->kind == USB_CDC_KIND_RNDIS)
    kind = "rndis";
  printk("atto: usb cdc %s comm=%u data=%u alt=%u mac_idx=%u\n", kind,
         (unsigned int)info->comm_interface, (unsigned int)info->data_interface,
         (unsigned int)info->data_alt_setting,
         (unsigned int)info->mac_string_index);
  printk("atto: usb cdc bulk in=%02x mps=%u out=%02x mps=%u\n",
         (unsigned int)info->bulk_in.address,
         (unsigned int)info->bulk_in.max_packet,
         (unsigned int)info->bulk_out.address,
         (unsigned int)info->bulk_out.max_packet);
  if (info->kind == USB_CDC_KIND_NCM) {
    printk("atto: usb ncm maxseg=%u ntb_in=%u ntb_out=%u ndp_div=%u "
           "ndp_rem=%u ndp_align=%u max_dg=%u\n",
           (unsigned int)info->max_segment_size,
           (unsigned int)info->ntb_in_max_size,
           (unsigned int)info->ntb_out_max_size,
           (unsigned int)info->ndp_out_divisor,
           (unsigned int)info->ndp_out_payload_remainder,
           (unsigned int)info->ndp_out_alignment,
           (unsigned int)info->ntb_out_max_datagrams);
  }
}

static bool cdc_ep0_transfer(struct xhci_cdc_net *net, uint8_t request_type,
                             uint8_t request, uint16_t value, uint16_t index,
                             void *data, uint16_t length, bool in) {
  struct xhci_controller *ctrl = net->ctrl;
  struct xhci_trb trb;
  uint64_t data_phys = net->ctrl_buf_phys;
  uint32_t setup0;
  uint32_t setup1;

  if (length > 4096)
    return false;

  setup0 = (uint32_t)request_type | ((uint32_t)request << 8) |
           ((uint32_t)value << 16);
  setup1 = (uint32_t)index | ((uint32_t)length << 16);

  memset(&trb, 0, sizeof(trb));
  trb.param_lo = setup0;
  trb.param_hi = setup1;
  trb.status = 8;
  if (length == 0)
    trb.control = (TRB_SETUP_STAGE << 10) | (1U << 6) | (1U << 1);
  else
    trb.control = (TRB_SETUP_STAGE << 10) | (1U << 6) | (1U << 1) |
                  ((in ? 3U : 2U) << 16);
  ring_push(&net->ep0, &trb);

  if (length > 0) {
    if (in)
      memset(net->ctrl_buf, 0, length);
    else
      memcpy(net->ctrl_buf, data, length);

    memset(&trb, 0, sizeof(trb));
    trb.param_lo = (uint32_t)data_phys;
    trb.param_hi = (uint32_t)(data_phys >> 32);
    trb.status = length;
    trb.control = (TRB_DATA_STAGE << 10) | (1U << 1) | (in ? (1U << 16) : 0);
    ring_push(&net->ep0, &trb);
  }

  memset(&trb, 0, sizeof(trb));
  trb.param_lo = 0;
  trb.param_hi = 0;
  trb.status = 0;
  trb.control = (TRB_STATUS_STAGE << 10) | (1U << 5);
  if (length == 0 || !in)
    trb.control |= (1U << 16);
  ring_push(&net->ep0, &trb);

  cpu_memory_barrier();
  ring_doorbell(ctrl, net->slot_id, 1);

  if (!wait_for_event(ctrl, TRB_TRANSFER_EVENT, XHCI_TRANSFER_TIMEOUT)) {
    printk("atto: usb cdc ep0 timeout req=%02x\n", (unsigned int)request);
    return false;
  }
  if (trb_completion(&ctrl->last_event) != CC_SUCCESS &&
      trb_completion(&ctrl->last_event) != CC_SHORT_PACKET) {
    printk("atto: usb cdc ep0 cc=%u req=%02x\n",
           (unsigned int)trb_completion(&ctrl->last_event),
           (unsigned int)request);
    return false;
  }

  if (length > 0 && in)
    memcpy(data, net->ctrl_buf, length);
  return true;
}

static bool cdc_get_string(struct xhci_cdc_net *net, uint8_t index,
                           uint8_t *buf, uint16_t len) {
  if (index == 0)
    return false;
  return cdc_ep0_transfer(net, 0x80, USB_REQ_GET_DESCRIPTOR,
                          (uint16_t)((USB_DESC_STRING << 8) | index), 0x0409,
                          buf, len, true);
}

static bool cdc_set_interface(struct xhci_cdc_net *net, uint8_t iface,
                              uint8_t alt) {
  return cdc_ep0_transfer(net, 0x01, USB_REQ_SET_INTERFACE, alt, iface, NULL, 0,
                          true);
}

static bool cdc_set_packet_filter(struct xhci_cdc_net *net) {
  uint16_t filter =
      (uint16_t)(USB_CDC_PACKET_TYPE_DIRECTED | USB_CDC_PACKET_TYPE_BROADCAST |
                 USB_CDC_PACKET_TYPE_MULTICAST);

  return cdc_ep0_transfer(net, 0x21, USB_CDC_REQ_SET_ETHERNET_PACKET_FILTER,
                          filter, net->info.comm_interface, NULL, 0, true);
}

static bool cdc_ncm_set_ntb_input_size(struct xhci_cdc_net *net,
                                       uint32_t size) {
  uint8_t buf[4];

  if (size > USB_CDC_NTB_MAX)
    size = USB_CDC_NTB_MAX;
  buf[0] = (uint8_t)(size & 0xffU);
  buf[1] = (uint8_t)((size >> 8) & 0xffU);
  buf[2] = (uint8_t)((size >> 16) & 0xffU);
  buf[3] = (uint8_t)((size >> 24) & 0xffU);
  return cdc_ep0_transfer(net, 0x21, USB_CDC_REQ_SET_NTB_INPUT_SIZE, 0,
                          net->info.comm_interface, buf, 4, false);
}

static void cdc_ncm_read_ntb_params(struct xhci_cdc_net *net) {
  uint8_t buf[28];
  uint16_t ntb_max;

  memset(buf, 0, sizeof(buf));
  if (!cdc_ep0_transfer(net, 0xa1, USB_CDC_REQ_GET_NTB_PARAMETERS, 0,
                        net->info.comm_interface, buf, sizeof(buf), true)) {
    printk("atto: usb ncm ntb params unavailable\n");
    return;
  }

  ntb_max = (uint16_t)((uint32_t)buf[2] | ((uint32_t)buf[3] << 8));
  if (ntb_max != 0)
    net->info.ntb_in_max_size = ntb_max;
  /* dwNtbInMaxSize */
  {
    uint32_t in_max = (uint32_t)buf[4] | ((uint32_t)buf[5] << 8) |
                      ((uint32_t)buf[6] << 16) | ((uint32_t)buf[7] << 24);
    uint32_t out_max = (uint32_t)buf[16] | ((uint32_t)buf[17] << 8) |
                       ((uint32_t)buf[18] << 16) | ((uint32_t)buf[19] << 24);
    uint16_t out_div = (uint16_t)buf[20] | ((uint16_t)buf[21] << 8);
    uint16_t out_rem = (uint16_t)buf[22] | ((uint16_t)buf[23] << 8);
    uint16_t out_align = (uint16_t)buf[24] | ((uint16_t)buf[25] << 8);
    uint16_t max_dg = (uint16_t)buf[26] | ((uint16_t)buf[27] << 8);

    if (in_max != 0 && in_max < USB_CDC_NTB_MAX)
      net->info.ntb_in_max_size = (uint16_t)in_max;
    if (out_max != 0 && out_max < USB_CDC_NTB_MAX)
      net->info.ntb_out_max_size = (uint16_t)out_max;
    if (out_div != 0)
      net->info.ndp_out_divisor = out_div;
    net->info.ndp_out_payload_remainder = out_rem;
    if (out_align != 0)
      net->info.ndp_out_alignment = out_align;
    if (max_dg != 0)
      net->info.ntb_out_max_datagrams = max_dg;
  }
  printk("atto: usb ncm ntb params in=%u out=%u\n",
         (unsigned int)net->info.ntb_in_max_size,
         (unsigned int)net->info.ntb_out_max_size);
}

static bool cdc_rndis_send(struct xhci_cdc_net *net, const void *msg,
                           uint16_t len) {
  return cdc_ep0_transfer(net, 0x21, USB_RNDIS_SEND_ENCAPSULATED, 0,
                          net->info.comm_interface, (void *)msg, len, false);
}

static bool cdc_rndis_recv(struct xhci_cdc_net *net, void *msg,
                           uint16_t max_len) {
  return cdc_ep0_transfer(net, 0xa1, USB_RNDIS_GET_ENCAPSULATED, 0,
                          net->info.comm_interface, msg, max_len, true);
}

static bool cdc_rndis_exchange(struct xhci_cdc_net *net,
                               const uint8_t *send_msg, uint16_t send_len,
                               uint8_t *resp, uint16_t resp_len) {
  uint32_t i;

  if (!cdc_rndis_send(net, send_msg, send_len))
    return false;

  for (i = 0; i < 50; i++) {
    memset(resp, 0, resp_len);
    if (cdc_rndis_recv(net, resp, resp_len))
      return true;
  }
  return false;
}

static bool cdc_rndis_init(struct xhci_cdc_net *net) {
  uint8_t msg[USB_RNDIS_CONTROL_MAX];
  uint8_t resp[USB_RNDIS_CONTROL_MAX];
  uint32_t len;
  uint32_t max_xfer = USB_RNDIS_MAX_TRANSFER;

  len = usb_rndis_build_initialize(msg, sizeof(msg), 1, USB_RNDIS_MAX_TRANSFER);
  if (len == 0)
    return false;
  if (!cdc_rndis_exchange(net, msg, (uint16_t)len, resp, sizeof(resp)))
    return false;
  if (!usb_rndis_parse_initialize_cmplt(resp, sizeof(resp), 1, &max_xfer))
    return false;
  if (max_xfer < 1514 || max_xfer > USB_CDC_NTB_MAX)
    max_xfer = USB_RNDIS_MAX_TRANSFER;
  net->info.ntb_in_max_size = (uint16_t)max_xfer;
  net->info.ntb_out_max_size = (uint16_t)max_xfer;
  printk("atto: usb rndis initialized max_xfer=%u\n", (unsigned int)max_xfer);
  return true;
}

static bool cdc_rndis_query_u32(struct xhci_cdc_net *net, uint32_t oid,
                                uint32_t request_id, uint32_t *value) {
  uint8_t msg[USB_RNDIS_CONTROL_MAX];
  uint8_t resp[USB_RNDIS_CONTROL_MAX];
  uint8_t out[8];
  uint32_t len;
  uint32_t out_len = 0;

  if (value != NULL)
    *value = 0;
  len = usb_rndis_build_query(msg, sizeof(msg), request_id, oid, NULL, 0);
  if (len == 0)
    return false;
  if (!cdc_rndis_exchange(net, msg, (uint16_t)len, resp, sizeof(resp)))
    return false;
  memset(out, 0, sizeof(out));
  if (!usb_rndis_parse_query_cmplt(resp, sizeof(resp), request_id, out,
                                   sizeof(out), &out_len))
    return false;
  if (out_len < 4)
    return false;
  if (value != NULL)
    *value = (uint32_t)out[0] | ((uint32_t)out[1] << 8) |
             ((uint32_t)out[2] << 16) | ((uint32_t)out[3] << 24);
  return true;
}

static bool cdc_rndis_query_mac(struct xhci_cdc_net *net, uint32_t oid,
                                uint32_t request_id, uint8_t mac[6]) {
  uint8_t msg[USB_RNDIS_CONTROL_MAX];
  uint8_t resp[USB_RNDIS_CONTROL_MAX];
  uint8_t out[32];
  uint32_t len;
  uint32_t out_len = 0;

  len = usb_rndis_build_query(msg, sizeof(msg), request_id, oid, NULL, 0);
  if (len == 0)
    return false;
  if (!cdc_rndis_exchange(net, msg, (uint16_t)len, resp, sizeof(resp)))
    return false;
  memset(out, 0, sizeof(out));
  if (!usb_rndis_parse_query_cmplt(resp, sizeof(resp), request_id, out,
                                   sizeof(out), &out_len))
    return false;
  if (out_len < 6)
    return false;
  for (len = 0; len < 6; len++)
    mac[len] = out[len];
  return true;
}

static bool cdc_rndis_set_packet_filter(struct xhci_cdc_net *net) {
  uint8_t msg[USB_RNDIS_CONTROL_MAX];
  uint8_t resp[USB_RNDIS_CONTROL_MAX];
  uint8_t filter[4];
  uint32_t value = USB_RNDIS_PACKET_FILTER_DIRECTED |
                   USB_RNDIS_PACKET_FILTER_BROADCAST |
                   USB_RNDIS_PACKET_FILTER_MULTICAST;
  uint32_t len;

  filter[0] = (uint8_t)(value & 0xffU);
  filter[1] = (uint8_t)((value >> 8) & 0xffU);
  filter[2] = (uint8_t)((value >> 16) & 0xffU);
  filter[3] = (uint8_t)((value >> 24) & 0xffU);

  len = usb_rndis_build_set(msg, sizeof(msg), 10,
                            USB_RNDIS_OID_GEN_CURRENT_PACKET_FILTER, filter,
                            sizeof(filter));
  if (len == 0)
    return false;
  if (!cdc_rndis_exchange(net, msg, (uint16_t)len, resp, sizeof(resp)))
    return false;
  return usb_rndis_parse_set_cmplt(resp, sizeof(resp), 10);
}

static bool cdc_rndis_setup(struct xhci_cdc_net *net, uint8_t mac[6]) {
  uint32_t value = 0;

  if (!cdc_rndis_init(net))
    return false;

  if (!cdc_rndis_query_mac(net, USB_RNDIS_OID_802_3_PERMANENT_ADDRESS, 2,
                           mac)) {
    if (!cdc_rndis_query_mac(net, USB_RNDIS_OID_802_3_CURRENT_ADDRESS, 3,
                             mac)) {
      printk("atto: usb rndis mac query failed, using fallback\n");
    }
  }

  if (cdc_rndis_query_u32(net, USB_RNDIS_OID_GEN_MAXIMUM_FRAME_SIZE, 4,
                          &value)) {
    printk("atto: usb rndis max_frame=%u\n", (unsigned int)value);
  }
  if (cdc_rndis_query_u32(net, USB_RNDIS_OID_GEN_LINK_SPEED, 5, &value)) {
    printk("atto: usb rndis link_speed=%u (100bps units)\n",
           (unsigned int)value);
  }
  if (cdc_rndis_query_u32(net, USB_RNDIS_OID_GEN_MEDIA_CONNECT_STATUS, 6,
                          &value)) {
    printk("atto: usb rndis media_status=%u\n", (unsigned int)value);
  }

  if (!cdc_rndis_set_packet_filter(net)) {
    printk("atto: usb rndis set packet filter failed\n");
    return false;
  }

  return true;
}

static bool cdc_cmd_configure_endpoints(struct xhci_cdc_net *net) {
  struct xhci_controller *ctrl = net->ctrl;
  struct xhci_trb trb;
  uint32_t ctx_size = ctrl->context_size;
  uint8_t *ictl;
  uint8_t *slot;
  uint8_t *ep_out;
  uint8_t *ep_in;
  uint32_t max_dci = net->bulk_in_dci;

  if (net->bulk_out_dci > max_dci)
    max_dci = net->bulk_out_dci;

  memset(net->input_ctx, 0, ctx_size * 33);
  ictl = ctx_ptr(net->input_ctx, 0, ctx_size);
  slot = ctx_ptr(net->input_ctx, 1, ctx_size);
  ep_out = ctx_ptr(net->input_ctx, 1 + net->bulk_out_dci, ctx_size);
  ep_in = ctx_ptr(net->input_ctx, 1 + net->bulk_in_dci, ctx_size);

  ctx_set32(ictl, 0, 0);
  ctx_set32(ictl, 4,
            (1U << 0) | (1U << net->bulk_out_dci) | (1U << net->bulk_in_dci));

  ctx_set32(slot, 0,
            ((uint32_t)(max_dci) << 27) | ((uint32_t)net->speed << 20));
  ctx_set32(slot, 4, ((uint32_t)net->port_id << 16));

  ctx_set32(ep_out, 0, 0);
  ctx_set32(ep_out, 4,
            ((uint32_t)net->bulk_out_mps << 16) | (2U << 3) | (6U << 1));
  ctx_set32(ep_out, 8, (uint32_t)net->bulk_out.phys | 1U);
  ctx_set32(ep_out, 12, (uint32_t)(net->bulk_out.phys >> 32));
  ctx_set32(ep_out, 16, net->bulk_out_mps);

  ctx_set32(ep_in, 0, 0);
  ctx_set32(ep_in, 4,
            ((uint32_t)net->bulk_in_mps << 16) | (6U << 3) | (6U << 1));
  ctx_set32(ep_in, 8, (uint32_t)net->bulk_in.phys | 1U);
  ctx_set32(ep_in, 12, (uint32_t)(net->bulk_in.phys >> 32));
  ctx_set32(ep_in, 16, net->bulk_in_mps);

  memset(&trb, 0, sizeof(trb));
  trb.param_lo = (uint32_t)net->input_ctx_phys;
  trb.param_hi = (uint32_t)(net->input_ctx_phys >> 32);
  trb.control = (TRB_CONFIGURE_ENDPOINT << 10) | ((uint32_t)net->slot_id << 24);
  return submit_command(ctrl, &trb, XHCI_TIMEOUT);
}

static void cdc_net_free(struct xhci_cdc_net *net) {
  if (net == NULL)
    return;
  if (net->ctrl != NULL) {
    if (net->input_ctx != NULL)
      dma_free(net->input_ctx, net->ctrl->context_size * 33);
    if (net->device_ctx != NULL)
      dma_free(net->device_ctx, net->ctrl->context_size * 32);
  }
  if (net->ep0.trbs != NULL)
    dma_free(net->ep0.trbs, net->ep0.size * sizeof(struct xhci_trb));
  if (net->bulk_in.trbs != NULL)
    dma_free(net->bulk_in.trbs, net->bulk_in.size * sizeof(struct xhci_trb));
  if (net->bulk_out.trbs != NULL)
    dma_free(net->bulk_out.trbs, net->bulk_out.size * sizeof(struct xhci_trb));
  if (net->ctrl_buf != NULL)
    dma_free(net->ctrl_buf, 4096);
  if (net->rx_buf != NULL)
    dma_free(net->rx_buf, USB_CDC_NTB_MAX);
  if (net->tx_buf != NULL)
    dma_free(net->tx_buf, USB_CDC_NTB_MAX);
  kfree(net);
}

static bool cdc_net_arm_rx(struct xhci_cdc_net *net) {
  struct xhci_trb trb;
  uint32_t len;

  if (net == NULL || net->rx_armed)
    return true;

  if (net->info.kind == USB_CDC_KIND_NCM ||
      net->info.kind == USB_CDC_KIND_RNDIS) {
    len = net->info.ntb_in_max_size;
  } else {
    len = NET_MAX_FRAME;
  }
  if (len == 0 || len > USB_CDC_NTB_MAX)
    len = USB_CDC_NTB_MAX;

  memset(&trb, 0, sizeof(trb));
  trb.param_lo = (uint32_t)net->rx_buf_phys;
  trb.param_hi = (uint32_t)(net->rx_buf_phys >> 32);
  trb.status = len;
  trb.control = (TRB_NORMAL << 10) | (1U << 5);
  ring_push(&net->bulk_in, &trb);
  cpu_memory_barrier();
  ring_doorbell(net->ctrl, net->slot_id, net->bulk_in_dci);
  net->rx_armed = true;
  return true;
}

static void cdc_net_receive_frame(struct xhci_cdc_net *net, const uint8_t *data,
                                  uint16_t len) {
  if (len < NET_ETHERNET_HEADER || len > NET_MAX_FRAME)
    return;
  net_receive(&net->netdev, data, len);
  net->rx_packets++;
}

static void cdc_net_handle_rx(struct xhci_cdc_net *net, uint32_t residual) {
  uint32_t ntb_len;
  uint8_t *rx = net->rx_buf;

  net->rx_armed = false;
  if (net->info.kind == USB_CDC_KIND_NCM) {
    uint16_t offsets[USB_CDC_RX_MAX_DATAGRAMS];
    uint16_t lengths[USB_CDC_RX_MAX_DATAGRAMS];
    uint16_t count;
    uint16_t i;

    ntb_len = net->info.ntb_in_max_size;
    if (residual < ntb_len)
      ntb_len = ntb_len - residual;
    if (ntb_len > USB_CDC_NTB_MAX)
      ntb_len = USB_CDC_NTB_MAX;
    count = usb_cdc_ncm_parse_ntb16(rx, (uint16_t)ntb_len, offsets, lengths,
                                    USB_CDC_RX_MAX_DATAGRAMS);
    if (count == 0) {
      net->rx_errors++;
    } else {
      for (i = 0; i < count; i++)
        cdc_net_receive_frame(net, rx + offsets[i], lengths[i]);
    }
  } else if (net->info.kind == USB_CDC_KIND_RNDIS) {
    const uint8_t *frame = NULL;
    uint32_t frame_len = 0;
    uint32_t msg_len;

    msg_len = net->info.ntb_in_max_size;
    if (residual < msg_len)
      msg_len = msg_len - residual;
    if (msg_len > USB_CDC_NTB_MAX)
      msg_len = USB_CDC_NTB_MAX;
    if (usb_rndis_parse_packet(rx, msg_len, &frame, &frame_len)) {
      if (frame_len >= NET_ETHERNET_HEADER && frame_len <= NET_MAX_FRAME)
        cdc_net_receive_frame(net, frame, (uint16_t)frame_len);
      else
        net->rx_errors++;
    } else {
      net->rx_errors++;
    }
  } else {
    uint16_t frame_len = NET_MAX_FRAME;

    if (residual < frame_len)
      frame_len = (uint16_t)(NET_MAX_FRAME - residual);
    if (frame_len >= NET_ETHERNET_HEADER)
      cdc_net_receive_frame(net, rx, frame_len);
  }

  (void)cdc_net_arm_rx(net);
}

static void cdc_net_handle_event(struct xhci_cdc_net *net,
                                 const struct xhci_trb *event) {
  uint32_t type = trb_type(event);
  uint8_t slot;
  uint8_t ep_id;
  uint32_t cc;

  if (net == NULL || type != TRB_TRANSFER_EVENT)
    return;

  slot = trb_slot_id(event);
  ep_id = (uint8_t)((event->control >> 16) & 0x1fU);
  if (slot != net->slot_id)
    return;

  cc = trb_completion(event);
  if (ep_id == net->bulk_in_dci) {
    net->rx_armed = false;
    if (cc == CC_SUCCESS || cc == CC_SHORT_PACKET) {
      cdc_net_handle_rx(net, event->status & 0xffffffU);
    } else {
      net->rx_errors++;
      (void)cdc_net_arm_rx(net);
    }
  } else if (ep_id == net->bulk_out_dci) {
    net->tx_inflight = false;
    if (cc != CC_SUCCESS && cc != CC_SHORT_PACKET)
      net->tx_errors++;
  }
}

static void xhci_handle_keyboard_report(void);

static void xhci_scan_root_ports(void);
static void xhci_scan_hubs(void);

static void usb_nic_handle_event(struct xhci_usb_nic *net,
                                 const struct xhci_trb *event);

static void xhci_drain_events(void) {
  struct xhci_controller *ctrl = &g_ctrl;
  bool port_change = false;

  if (!g_ctrl_ready)
    return;

  while (poll_event(ctrl, 1)) {
    uint32_t type = trb_type(&ctrl->last_event);

    if (type == TRB_PORT_STATUS_CHANGE) {
      port_change = true;
      continue;
    }

    if (type != TRB_TRANSFER_EVENT)
      continue;

    {
      uint8_t slot = trb_slot_id(&ctrl->last_event);
      uint8_t ep_id = (uint8_t)((ctrl->last_event.control >> 16) & 0x1fU);
      uint32_t cc = trb_completion(&ctrl->last_event);

      if (g_hid_kbd != NULL && slot == g_hid_kbd->slot_id &&
          ep_id == g_hid_kbd->intr_in_dci) {
        g_hid_kbd->report_armed = false;
        if (cc == CC_SUCCESS || cc == CC_SHORT_PACKET)
          xhci_handle_keyboard_report();
        (void)kbd_submit_report(g_hid_kbd);
        continue;
      }

      if (g_cdc_net != NULL && slot == g_cdc_net->slot_id &&
          (ep_id == g_cdc_net->bulk_in_dci ||
           ep_id == g_cdc_net->bulk_out_dci)) {
        cdc_net_handle_event(g_cdc_net, &ctrl->last_event);
        continue;
      }

      if (g_usb_nic != NULL && slot == g_usb_nic->slot_id &&
          (ep_id == g_usb_nic->bulk_in_dci ||
           ep_id == g_usb_nic->bulk_out_dci)) {
        usb_nic_handle_event(g_usb_nic, &ctrl->last_event);
        continue;
      }
    }
  }

  ctrl->event_pending = false;
  if (port_change) {
    xhci_scan_root_ports();
    xhci_scan_hubs();
  }
}

static void cdc_net_poll_events(struct xhci_cdc_net *net) {
  (void)net;
  xhci_drain_events();
}

static int cdc_net_transmit(struct net_device *device, const void *frame,
                            size_t length) {
  struct xhci_cdc_net *net = device->private_data;
  struct xhci_trb trb;
  uint32_t tx_len;
  uint32_t timeout;

  if (net == NULL || frame == NULL || length == 0 || length > NET_MAX_FRAME)
    return -1;

  /* Drain completions so tx_inflight is accurate. */
  cdc_net_poll_events(net);
  if (net->tx_inflight) {
    net->tx_errors++;
    return -1;
  }

  if (net->info.kind == USB_CDC_KIND_NCM) {
    const uint8_t *frames[1];
    uint16_t lengths[1];
    uint16_t built;

    frames[0] = (const uint8_t *)frame;
    lengths[0] = (uint16_t)length;
    built = usb_cdc_ncm_build_ntb16(
        net->tx_buf, net->info.ntb_out_max_size, net->info.ndp_out_alignment,
        net->info.ndp_out_divisor, net->info.ndp_out_payload_remainder, frames,
        lengths, 1, net->tx_seq++);
    if (built == 0) {
      net->tx_errors++;
      return -1;
    }
    tx_len = built;
  } else if (net->info.kind == USB_CDC_KIND_RNDIS) {
    uint32_t built = usb_rndis_build_packet(
        net->tx_buf, USB_CDC_NTB_MAX, (const uint8_t *)frame, (uint32_t)length);
    if (built == 0) {
      net->tx_errors++;
      return -1;
    }
    tx_len = built;
  } else {
    memcpy(net->tx_buf, frame, length);
    tx_len = (uint32_t)length;
  }

  memset(&trb, 0, sizeof(trb));
  trb.param_lo = (uint32_t)net->tx_buf_phys;
  trb.param_hi = (uint32_t)(net->tx_buf_phys >> 32);
  trb.status = tx_len;
  trb.control = (TRB_NORMAL << 10) | (1U << 5);
  ring_push(&net->bulk_out, &trb);
  cpu_memory_barrier();
  ring_doorbell(net->ctrl, net->slot_id, net->bulk_out_dci);
  net->tx_inflight = true;

  timeout = XHCI_TRANSFER_TIMEOUT;
  while (timeout-- > 0) {
    cdc_net_poll_events(net);
    if (!net->tx_inflight)
      break;
    cpu_relax();
  }

  if (net->tx_inflight) {
    net->tx_errors++;
    net->tx_inflight = false;
    return -1;
  }

  net->tx_packets++;
  return 0;
}

static void cdc_net_poll(struct net_device *device) {
  struct xhci_cdc_net *net = device->private_data;

  if (net == NULL)
    return;
  cdc_net_poll_events(net);
  if (!net->rx_armed)
    (void)cdc_net_arm_rx(net);
}

static const struct net_ops cdc_net_ops = {
    .transmit = cdc_net_transmit,
    .poll = cdc_net_poll,
};

#define USB_NIC_MAX_XFER 16384U

static bool usb_nic_ep0_transfer(struct xhci_usb_nic *net, uint8_t request_type,
                                 uint8_t request, uint16_t value,
                                 uint16_t index, void *data, uint16_t length,
                                 bool in) {
  struct xhci_controller *ctrl = net->ctrl;
  struct xhci_trb trb;
  uint64_t data_phys = net->ctrl_buf_phys;
  uint32_t setup0;
  uint32_t setup1;

  if (length > 4096)
    return false;

  setup0 = (uint32_t)request_type | ((uint32_t)request << 8) |
           ((uint32_t)value << 16);
  setup1 = (uint32_t)index | ((uint32_t)length << 16);

  memset(&trb, 0, sizeof(trb));
  trb.param_lo = setup0;
  trb.param_hi = setup1;
  trb.status = 8;
  if (length == 0)
    trb.control = (TRB_SETUP_STAGE << 10) | (1U << 6) | (1U << 1);
  else
    trb.control = (TRB_SETUP_STAGE << 10) | (1U << 6) | (1U << 1) |
                  ((in ? 3U : 2U) << 16);
  ring_push(&net->ep0, &trb);

  if (length > 0) {
    if (in)
      memset(net->ctrl_buf, 0, length);
    else
      memcpy(net->ctrl_buf, data, length);

    memset(&trb, 0, sizeof(trb));
    trb.param_lo = (uint32_t)data_phys;
    trb.param_hi = (uint32_t)(data_phys >> 32);
    trb.status = length;
    trb.control = (TRB_DATA_STAGE << 10) | (1U << 1) | (in ? (1U << 16) : 0);
    ring_push(&net->ep0, &trb);
  }

  memset(&trb, 0, sizeof(trb));
  trb.param_lo = 0;
  trb.param_hi = 0;
  trb.status = 0;
  trb.control = (TRB_STATUS_STAGE << 10) | (1U << 5);
  if (length == 0 || !in)
    trb.control |= (1U << 16);
  ring_push(&net->ep0, &trb);

  cpu_memory_barrier();
  ring_doorbell(ctrl, net->slot_id, 1);

  if (!wait_for_event(ctrl, TRB_TRANSFER_EVENT, XHCI_TRANSFER_TIMEOUT)) {
    printk("atto: usb nic ep0 timeout req=%02x\n", (unsigned int)request);
    return false;
  }
  if (trb_completion(&ctrl->last_event) != CC_SUCCESS &&
      trb_completion(&ctrl->last_event) != CC_SHORT_PACKET) {
    printk("atto: usb nic ep0 cc=%u req=%02x\n",
           (unsigned int)trb_completion(&ctrl->last_event),
           (unsigned int)request);
    return false;
  }

  if (length > 0 && in)
    memcpy(data, net->ctrl_buf, length);
  return true;
}

static bool usb_nic_ctrl_cb(struct usb_nic *nic, uint8_t request_type,
                            uint8_t request, uint16_t value, uint16_t index,
                            void *data, uint16_t length, bool in) {
  struct xhci_usb_nic *dev = (struct xhci_usb_nic *)nic->xfer_ctx;

  if (dev == NULL)
    return false;
  return usb_nic_ep0_transfer(dev, request_type, request, value, index, data,
                              length, in);
}

static void usb_nic_free(struct xhci_usb_nic *net) {
  if (net == NULL)
    return;
  if (net->ctrl != NULL) {
    if (net->input_ctx != NULL)
      dma_free(net->input_ctx, net->ctrl->context_size * 33);
    if (net->device_ctx != NULL)
      dma_free(net->device_ctx, net->ctrl->context_size * 32);
  }
  if (net->ep0.trbs != NULL)
    dma_free(net->ep0.trbs, net->ep0.size * sizeof(struct xhci_trb));
  if (net->bulk_in.trbs != NULL)
    dma_free(net->bulk_in.trbs, net->bulk_in.size * sizeof(struct xhci_trb));
  if (net->bulk_out.trbs != NULL)
    dma_free(net->bulk_out.trbs, net->bulk_out.size * sizeof(struct xhci_trb));
  if (net->ctrl_buf != NULL)
    dma_free(net->ctrl_buf, 4096);
  if (net->rx_buf != NULL)
    dma_free(net->rx_buf, USB_NIC_MAX_XFER);
  if (net->tx_buf != NULL)
    dma_free(net->tx_buf, USB_NIC_MAX_XFER);
  kfree(net);
}

static bool usb_nic_arm_rx(struct xhci_usb_nic *net) {
  struct xhci_trb trb;

  if (net == NULL || net->rx_armed)
    return true;

  memset(&trb, 0, sizeof(trb));
  trb.param_lo = (uint32_t)net->rx_buf_phys;
  trb.param_hi = (uint32_t)(net->rx_buf_phys >> 32);
  trb.status = USB_NIC_MAX_XFER;
  trb.control = (TRB_NORMAL << 10) | (1U << 5);
  ring_push(&net->bulk_in, &trb);
  cpu_memory_barrier();
  ring_doorbell(net->ctrl, net->slot_id, net->bulk_in_dci);
  net->rx_armed = true;
  return true;
}

static void usb_nic_handle_rx(struct xhci_usb_nic *net, uint32_t residual) {
  uint32_t len = USB_NIC_MAX_XFER;
  const uint8_t *frame = NULL;
  size_t frame_len = 0;

  net->rx_armed = false;
  if (residual < len)
    len -= residual;
  if (len == 0) {
    net->rx_errors++;
    (void)usb_nic_arm_rx(net);
    return;
  }

  if (net->nic.ops != NULL && net->nic.ops->rx_fixup != NULL) {
    if (!net->nic.ops->rx_fixup(&net->nic, net->rx_buf, len, &frame,
                                &frame_len)) {
      net->rx_errors++;
      (void)usb_nic_arm_rx(net);
      return;
    }
  } else {
    frame = net->rx_buf;
    frame_len = len;
  }

  if (frame_len >= NET_ETHERNET_HEADER && frame_len <= NET_MAX_FRAME) {
    net_receive(&net->netdev, frame, frame_len);
    net->rx_packets++;
  } else {
    net->rx_errors++;
  }

  (void)usb_nic_arm_rx(net);
}

static void usb_nic_handle_event(struct xhci_usb_nic *net,
                                 const struct xhci_trb *event) {
  uint32_t type = trb_type(event);
  uint8_t slot;
  uint8_t ep_id;
  uint32_t cc;

  if (net == NULL || type != TRB_TRANSFER_EVENT)
    return;

  slot = trb_slot_id(event);
  ep_id = (uint8_t)((event->control >> 16) & 0x1fU);
  if (slot != net->slot_id)
    return;

  cc = trb_completion(event);
  if (ep_id == net->bulk_in_dci) {
    net->rx_armed = false;
    if (cc == CC_SUCCESS || cc == CC_SHORT_PACKET) {
      usb_nic_handle_rx(net, event->status & 0xffffffU);
    } else {
      net->rx_errors++;
      (void)usb_nic_arm_rx(net);
    }
  } else if (ep_id == net->bulk_out_dci) {
    net->tx_inflight = false;
    if (cc != CC_SUCCESS && cc != CC_SHORT_PACKET)
      net->tx_errors++;
  }
}

static void usb_nic_poll_events(struct xhci_usb_nic *net) {
  (void)net;
  xhci_drain_events();
}

static int usb_nic_transmit(struct net_device *device, const void *frame,
                            size_t length) {
  struct xhci_usb_nic *net = device->private_data;
  struct xhci_trb trb;
  size_t tx_len = 0;
  uint32_t timeout;

  if (net == NULL || frame == NULL || length == 0 || length > NET_MAX_FRAME)
    return -1;

  usb_nic_poll_events(net);
  if (net->tx_inflight) {
    net->tx_errors++;
    return -1;
  }

  if (net->nic.ops != NULL && net->nic.ops->tx_wrap != NULL) {
    tx_len = net->nic.ops->tx_wrap(&net->nic, (const uint8_t *)frame, length,
                                   net->tx_buf, USB_NIC_MAX_XFER);
  } else {
    memcpy(net->tx_buf, frame, length);
    tx_len = length;
  }
  if (tx_len == 0 || tx_len > USB_NIC_MAX_XFER) {
    net->tx_errors++;
    return -1;
  }

  memset(&trb, 0, sizeof(trb));
  trb.param_lo = (uint32_t)net->tx_buf_phys;
  trb.param_hi = (uint32_t)(net->tx_buf_phys >> 32);
  trb.status = (uint32_t)tx_len;
  trb.control = (TRB_NORMAL << 10) | (1U << 5);
  ring_push(&net->bulk_out, &trb);
  cpu_memory_barrier();
  ring_doorbell(net->ctrl, net->slot_id, net->bulk_out_dci);
  net->tx_inflight = true;

  timeout = XHCI_TRANSFER_TIMEOUT;
  while (timeout-- > 0) {
    usb_nic_poll_events(net);
    if (!net->tx_inflight)
      break;
    cpu_relax();
  }

  if (net->tx_inflight) {
    net->tx_errors++;
    net->tx_inflight = false;
    return -1;
  }

  net->tx_packets++;
  return 0;
}

static void usb_nic_poll(struct net_device *device) {
  struct xhci_usb_nic *net = device->private_data;

  if (net == NULL)
    return;
  usb_nic_poll_events(net);
  if (!net->rx_armed)
    (void)usb_nic_arm_rx(net);
}

static const struct net_ops usb_nic_net_ops = {
    .transmit = usb_nic_transmit,
    .poll = usb_nic_poll,
};

static bool usb_nic_cmd_configure_endpoints(struct xhci_usb_nic *net) {
  struct xhci_controller *ctrl = net->ctrl;
  struct xhci_trb trb;
  uint32_t ctx_size = ctrl->context_size;
  uint8_t *ictl;
  uint8_t *slot;
  uint8_t *ep_out;
  uint8_t *ep_in;
  uint32_t max_dci = net->bulk_in_dci;

  if (net->bulk_out_dci > max_dci)
    max_dci = net->bulk_out_dci;

  memset(net->input_ctx, 0, ctx_size * 33);
  ictl = ctx_ptr(net->input_ctx, 0, ctx_size);
  slot = ctx_ptr(net->input_ctx, 1, ctx_size);
  ep_out = ctx_ptr(net->input_ctx, 1 + net->bulk_out_dci, ctx_size);
  ep_in = ctx_ptr(net->input_ctx, 1 + net->bulk_in_dci, ctx_size);

  ctx_set32(ictl, 0, 0);
  ctx_set32(ictl, 4,
            (1U << 0) | (1U << net->bulk_out_dci) | (1U << net->bulk_in_dci));

  ctx_set32(slot, 0,
            ((uint32_t)(max_dci) << 27) | ((uint32_t)net->speed << 20));
  ctx_set32(slot, 4, ((uint32_t)net->port_id << 16));

  ctx_set32(ep_out, 0, 0);
  ctx_set32(ep_out, 4,
            ((uint32_t)net->bulk_out_mps << 16) | (2U << 3) | (6U << 1));
  ctx_set32(ep_out, 8, (uint32_t)net->bulk_out.phys | 1U);
  ctx_set32(ep_out, 12, (uint32_t)(net->bulk_out.phys >> 32));
  ctx_set32(ep_out, 16, net->bulk_out_mps);

  ctx_set32(ep_in, 0, 0);
  ctx_set32(ep_in, 4,
            ((uint32_t)net->bulk_in_mps << 16) | (6U << 3) | (6U << 1));
  ctx_set32(ep_in, 8, (uint32_t)net->bulk_in.phys | 1U);
  ctx_set32(ep_in, 12, (uint32_t)(net->bulk_in.phys >> 32));
  ctx_set32(ep_in, 16, net->bulk_in_mps);

  memset(&trb, 0, sizeof(trb));
  trb.param_lo = (uint32_t)net->input_ctx_phys;
  trb.param_hi = (uint32_t)(net->input_ctx_phys >> 32);
  trb.control = (TRB_CONFIGURE_ENDPOINT << 10) | ((uint32_t)net->slot_id << 24);
  return submit_command(ctrl, &trb, XHCI_TIMEOUT);
}

static bool parse_usb_nic_config(const uint8_t *cfg, uint16_t len,
                                 uint8_t *bulk_in_ep, uint16_t *bulk_in_mps,
                                 uint8_t *bulk_out_ep, uint16_t *bulk_out_mps) {
  uint16_t offset = 0;
  bool have_in = false;
  bool have_out = false;

  if (cfg == NULL || bulk_in_ep == NULL || bulk_in_mps == NULL ||
      bulk_out_ep == NULL || bulk_out_mps == NULL)
    return false;

  while (offset + 2 <= len) {
    uint8_t dlen = cfg[offset];
    uint8_t dtype = cfg[offset + 1];

    if (dlen < 2 || (uint16_t)(offset + dlen) > len)
      break;
    if (dtype == 0x05 && dlen >= 7) {
      uint8_t addr = cfg[offset + 2];
      uint8_t attr = cfg[offset + 3];
      uint16_t mps =
          (uint16_t)cfg[offset + 4] | ((uint16_t)cfg[offset + 5] << 8);

      if ((attr & 0x3U) == 0x2U) {
        if ((addr & 0x80U) != 0 && !have_in) {
          *bulk_in_ep = (uint8_t)(addr & 0x0fU);
          *bulk_in_mps = mps;
          have_in = (*bulk_in_ep != 0 && mps != 0);
        } else if ((addr & 0x80U) == 0 && !have_out) {
          *bulk_out_ep = (uint8_t)(addr & 0x0fU);
          *bulk_out_mps = mps;
          have_out = (*bulk_out_ep != 0 && mps != 0);
        }
      }
    }
    offset = (uint16_t)(offset + dlen);
  }

  return have_in && have_out;
}

static void usb_nic_detach(struct xhci_usb_nic *net) {
  if (net == NULL)
    return;
  (void)net_unregister(&net->netdev);
  if (net->ctrl != NULL && net->slot_id != 0) {
    net->ctrl->dcbaa[net->slot_id] = 0;
    (void)cmd_disable_slot(net->ctrl, net->slot_id);
    xhci_clear_slot_record(net->slot_id);
  }
  usb_nic_free(net);
  if (g_usb_nic == net)
    g_usb_nic = NULL;
}

static bool setup_usb_nic_device(struct xhci_controller *ctrl, uint8_t port,
                                 uint8_t config_value, const uint8_t *cfg,
                                 uint16_t cfg_len,
                                 const struct usb_nic_ops *ops, uint16_t vid,
                                 uint16_t pid, struct xhci_device *dev_template,
                                 uint8_t parent_slot, uint8_t parent_port) {
  struct xhci_usb_nic *net;
  uint8_t bulk_in_ep = 0;
  uint8_t bulk_out_ep = 0;
  uint16_t bulk_in_mps = 0;
  uint16_t bulk_out_mps = 0;
  uint8_t mac[6] = {0x02, 0x00, 0x00, 0x00, 0x00, 0x02};

  (void)port;
  (void)cfg_len;

  if (g_usb_nic != NULL || ops == NULL)
    return false;
  if (!parse_usb_nic_config(cfg, cfg_len, &bulk_in_ep, &bulk_in_mps,
                            &bulk_out_ep, &bulk_out_mps)) {
    printk("atto: usb nic %s no bulk endpoints\n", ops->name);
    return false;
  }

  net = kmalloc(sizeof(*net));
  if (net == NULL)
    return false;
  memset(net, 0, sizeof(*net));
  net->ctrl = ctrl;
  net->slot_id = dev_template->slot_id;
  net->port_id = dev_template->port_id;
  net->speed = dev_template->speed;
  net->max_packet0 = dev_template->max_packet0;
  net->input_ctx = dev_template->input_ctx;
  net->input_ctx_phys = dev_template->input_ctx_phys;
  net->device_ctx = dev_template->device_ctx;
  net->device_ctx_phys = dev_template->device_ctx_phys;
  net->ep0 = dev_template->ep0;
  net->bulk_in_ep = bulk_in_ep;
  net->bulk_out_ep = bulk_out_ep;
  net->bulk_in_dci = (uint8_t)(bulk_in_ep * 2 + 1);
  net->bulk_out_dci = (uint8_t)(bulk_out_ep * 2);
  net->bulk_in_mps = bulk_in_mps;
  net->bulk_out_mps = bulk_out_mps;
  net->nic.xfer_ctx = net;
  net->nic.ctrl = usb_nic_ctrl_cb;
  net->nic.ops = ops;
  net->nic.vid = vid;
  net->nic.pid = pid;
  net->nic.rx_buf_size = USB_NIC_MAX_XFER;
  net->nic.tx_buf_size = USB_NIC_MAX_XFER;

  dev_template->input_ctx = NULL;
  dev_template->device_ctx = NULL;
  dev_template->ep0.trbs = NULL;

  net->ctrl_buf = dma_alloc(4096, &net->ctrl_buf_phys);
  net->rx_buf = dma_alloc(USB_NIC_MAX_XFER, &net->rx_buf_phys);
  net->tx_buf = dma_alloc(USB_NIC_MAX_XFER, &net->tx_buf_phys);
  if (net->ctrl_buf == NULL || net->rx_buf == NULL || net->tx_buf == NULL) {
    ctrl->dcbaa[net->slot_id] = 0;
    (void)cmd_disable_slot(ctrl, net->slot_id);
    usb_nic_free(net);
    return false;
  }

  if (!ring_init(&net->bulk_in, 64) || !ring_init(&net->bulk_out, 64)) {
    ctrl->dcbaa[net->slot_id] = 0;
    (void)cmd_disable_slot(ctrl, net->slot_id);
    usb_nic_free(net);
    return false;
  }

  if (!usb_nic_ep0_transfer(net, 0x00, USB_REQ_SET_CONFIGURATION, config_value,
                            0, NULL, 0, true)) {
    printk("atto: usb nic %s set configuration failed\n", ops->name);
    ctrl->dcbaa[net->slot_id] = 0;
    (void)cmd_disable_slot(ctrl, net->slot_id);
    usb_nic_free(net);
    return false;
  }

  if (ops->init != NULL && !ops->init(&net->nic)) {
    printk("atto: usb nic %s init failed (hw-unverified)\n", ops->name);
    /* Continue with best effort so we still register for diagnostics. */
  }

  if (ops->get_mac != NULL) {
    uint8_t tmp[6];

    if (ops->get_mac(&net->nic, tmp))
      memcpy(mac, tmp, sizeof(mac));
  }

  if (ops->diag != NULL)
    ops->diag(&net->nic);

  if (!usb_nic_cmd_configure_endpoints(net)) {
    printk("atto: usb nic %s configure endpoints failed\n", ops->name);
    ctrl->dcbaa[net->slot_id] = 0;
    (void)cmd_disable_slot(ctrl, net->slot_id);
    usb_nic_free(net);
    return false;
  }

  memset(&net->netdev, 0, sizeof(net->netdev));
  memcpy(net->netdev.mac, mac, 6);
  net->netdev.mtu = 1500;
  net->netdev.ops = &usb_nic_net_ops;
  net->netdev.private_data = net;

  {
    uint32_t n;

    for (n = 0; n < 10; n++) {
      net->netdev.name[0] = 'u';
      net->netdev.name[1] = 's';
      net->netdev.name[2] = 'b';
      net->netdev.name[3] = (char)('0' + n);
      net->netdev.name[4] = '\0';
      if (net_register(&net->netdev))
        break;
    }
    if (n >= 10) {
      printk("atto: usb nic %s net_register failed\n", ops->name);
      ctrl->dcbaa[net->slot_id] = 0;
      (void)cmd_disable_slot(ctrl, net->slot_id);
      usb_nic_free(net);
      return false;
    }
  }

  g_usb_nic = net;
  xhci_record_slot(net->slot_id, XHCI_SLOT_USB_NIC, net, port, parent_slot,
                   parent_port);
  (void)usb_nic_arm_rx(net);
  printk("atto: usb nic %s %04x:%04x %s mac=%02x:%02x:%02x:%02x:%02x:%02x "
         "(hw-unverified)\n",
         ops->name, (unsigned int)vid, (unsigned int)pid, net->netdev.name,
         (unsigned int)mac[0], (unsigned int)mac[1], (unsigned int)mac[2],
         (unsigned int)mac[3], (unsigned int)mac[4], (unsigned int)mac[5]);
  printk("atto: usb nic %s bulk in=%02x mps=%u out=%02x mps=%u\n", ops->name,
         (unsigned int)bulk_in_ep, (unsigned int)bulk_in_mps,
         (unsigned int)bulk_out_ep, (unsigned int)bulk_out_mps);
  return true;
}

static bool setup_cdc_net_device(struct xhci_controller *ctrl, uint8_t port,
                                 uint8_t config_value, const uint8_t *cfg,
                                 uint16_t cfg_len,
                                 const struct usb_cdc_info *info,
                                 struct xhci_device *dev_template,
                                 uint8_t parent_slot, uint8_t parent_port) {
  struct xhci_cdc_net *net;
  uint8_t mac_desc[256];
  uint8_t mac[6] = {0x02, 0x00, 0x00, 0x00, 0x00, 0x01};

  (void)port;
  (void)cfg;
  (void)cfg_len;

  if (g_cdc_net != NULL)
    return false;

  net = kmalloc(sizeof(*net));
  if (net == NULL)
    return false;
  memset(net, 0, sizeof(*net));
  net->ctrl = ctrl;
  net->slot_id = dev_template->slot_id;
  net->port_id = dev_template->port_id;
  net->speed = dev_template->speed;
  net->max_packet0 = dev_template->max_packet0;
  net->input_ctx = dev_template->input_ctx;
  net->input_ctx_phys = dev_template->input_ctx_phys;
  net->device_ctx = dev_template->device_ctx;
  net->device_ctx_phys = dev_template->device_ctx_phys;
  net->ep0 = dev_template->ep0;
  net->info = *info;
  net->bulk_in_ep = (uint8_t)(info->bulk_in.address & 0x0fU);
  net->bulk_out_ep = (uint8_t)(info->bulk_out.address & 0x0fU);
  net->bulk_in_dci = (uint8_t)(net->bulk_in_ep * 2 + 1);
  net->bulk_out_dci = (uint8_t)(net->bulk_out_ep * 2);
  net->bulk_in_mps = info->bulk_in.max_packet;
  net->bulk_out_mps = info->bulk_out.max_packet;

  /* Take ownership of resources from the temporary device. */
  dev_template->input_ctx = NULL;
  dev_template->device_ctx = NULL;
  dev_template->ep0.trbs = NULL;

  net->ctrl_buf = dma_alloc(4096, &net->ctrl_buf_phys);
  net->rx_buf = dma_alloc(USB_CDC_NTB_MAX, &net->rx_buf_phys);
  net->tx_buf = dma_alloc(USB_CDC_NTB_MAX, &net->tx_buf_phys);
  if (net->ctrl_buf == NULL || net->rx_buf == NULL || net->tx_buf == NULL) {
    ctrl->dcbaa[net->slot_id] = 0;
    (void)cmd_disable_slot(ctrl, net->slot_id);
    cdc_net_free(net);
    return false;
  }

  cdc_net_log_info(&net->info);

  if (!ring_init(&net->bulk_in, 64) || !ring_init(&net->bulk_out, 64)) {
    ctrl->dcbaa[net->slot_id] = 0;
    (void)cmd_disable_slot(ctrl, net->slot_id);
    cdc_net_free(net);
    return false;
  }

  if (!cdc_ep0_transfer(net, 0x00, USB_REQ_SET_CONFIGURATION, config_value, 0,
                        NULL, 0, true)) {
    printk("atto: usb cdc set configuration failed\n");
    ctrl->dcbaa[net->slot_id] = 0;
    (void)cmd_disable_slot(ctrl, net->slot_id);
    cdc_net_free(net);
    return false;
  }

  if (net->info.kind != USB_CDC_KIND_RNDIS && net->info.has_data_interface &&
      net->info.data_alt_setting != 0) {
    if (!cdc_set_interface(net, net->info.data_interface,
                           net->info.data_alt_setting)) {
      printk("atto: usb cdc set interface failed\n");
      ctrl->dcbaa[net->slot_id] = 0;
      (void)cmd_disable_slot(ctrl, net->slot_id);
      cdc_net_free(net);
      return false;
    }
  }

  if (net->info.kind == USB_CDC_KIND_RNDIS) {
    if (!cdc_rndis_setup(net, mac)) {
      printk("atto: usb rndis setup failed\n");
      ctrl->dcbaa[net->slot_id] = 0;
      (void)cmd_disable_slot(ctrl, net->slot_id);
      cdc_net_free(net);
      return false;
    }
  } else {
    if (net->info.mac_string_index != 0) {
      memset(mac_desc, 0, sizeof(mac_desc));
      if (cdc_get_string(net, net->info.mac_string_index, mac_desc,
                         sizeof(mac_desc))) {
        if (!usb_cdc_parse_mac_string(mac_desc, (uint16_t)mac_desc[0], mac)) {
          /* Fallback: keep locally administered MAC. */
          printk("atto: usb cdc mac string parse failed\n");
        }
      } else {
        printk("atto: usb cdc mac string read failed\n");
      }
    }

    if (net->info.kind == USB_CDC_KIND_NCM) {
      cdc_ncm_read_ntb_params(net);
      if (net->info.ntb_in_max_size > USB_CDC_NTB_MAX)
        net->info.ntb_in_max_size = USB_CDC_NTB_MAX;
      if (net->info.ntb_out_max_size > USB_CDC_NTB_MAX)
        net->info.ntb_out_max_size = USB_CDC_NTB_MAX;
      (void)cdc_ncm_set_ntb_input_size(net, net->info.ntb_in_max_size);
    }

    if (!cdc_set_packet_filter(net)) {
      printk("atto: usb cdc set packet filter failed\n");
      /* Some devices may still work; continue. */
    }
  }

  if (!cdc_cmd_configure_endpoints(net)) {
    printk("atto: usb cdc configure endpoints failed\n");
    ctrl->dcbaa[net->slot_id] = 0;
    (void)cmd_disable_slot(ctrl, net->slot_id);
    cdc_net_free(net);
    return false;
  }

  memset(&net->netdev, 0, sizeof(net->netdev));
  memcpy(net->netdev.mac, mac, 6);
  net->netdev.mtu = 1500;
  net->netdev.ops = &cdc_net_ops;
  net->netdev.private_data = net;

  {
    uint32_t n;

    for (n = 0; n < 10; n++) {
      net->netdev.name[0] = 'u';
      net->netdev.name[1] = 's';
      net->netdev.name[2] = 'b';
      net->netdev.name[3] = (char)('0' + n);
      net->netdev.name[4] = '\0';
      if (net_register(&net->netdev))
        break;
    }
    if (n >= 10) {
      printk("atto: usb cdc net_register failed\n");
      ctrl->dcbaa[net->slot_id] = 0;
      (void)cmd_disable_slot(ctrl, net->slot_id);
      cdc_net_free(net);
      return false;
    }
  }

  g_cdc_net = net;
  xhci_record_slot(net->slot_id, XHCI_SLOT_CDC, net, port, parent_slot,
                   parent_port);
  (void)cdc_net_arm_rx(net);
  printk("atto: usb net %s mac=%02x:%02x:%02x:%02x:%02x:%02x\n",
         net->netdev.name, (unsigned int)mac[0], (unsigned int)mac[1],
         (unsigned int)mac[2], (unsigned int)mac[3], (unsigned int)mac[4],
         (unsigned int)mac[5]);
  return true;
}

static bool hub_ep0_transfer(struct xhci_hub *hub, uint8_t request_type,
                             uint8_t request, uint16_t value, uint16_t index,
                             void *data, uint16_t length, bool in) {
  struct xhci_controller *ctrl = hub->ctrl;
  struct xhci_trb trb;
  uint64_t data_phys = hub->dma_buf_phys;
  uint32_t setup0;
  uint32_t setup1;

  if (length > 4096)
    return false;

  setup0 = (uint32_t)request_type | ((uint32_t)request << 8) |
           ((uint32_t)value << 16);
  setup1 = (uint32_t)index | ((uint32_t)length << 16);

  memset(&trb, 0, sizeof(trb));
  trb.param_lo = setup0;
  trb.param_hi = setup1;
  trb.status = 8;
  if (length == 0)
    trb.control = (TRB_SETUP_STAGE << 10) | (1U << 6) | (1U << 1);
  else
    trb.control = (TRB_SETUP_STAGE << 10) | (1U << 6) | (1U << 1) |
                  ((in ? 3U : 2U) << 16);
  ring_push(&hub->ep0, &trb);

  if (length > 0) {
    if (in)
      memset(hub->dma_buf, 0, length);
    else
      memcpy(hub->dma_buf, data, length);

    memset(&trb, 0, sizeof(trb));
    trb.param_lo = (uint32_t)data_phys;
    trb.param_hi = (uint32_t)(data_phys >> 32);
    trb.status = length;
    trb.control = (TRB_DATA_STAGE << 10) | (1U << 1) | (in ? (1U << 16) : 0);
    ring_push(&hub->ep0, &trb);
  }

  memset(&trb, 0, sizeof(trb));
  trb.param_lo = 0;
  trb.param_hi = 0;
  trb.status = 0;
  trb.control = (TRB_STATUS_STAGE << 10) | (1U << 5);
  if (length == 0 || !in)
    trb.control |= (1U << 16);
  ring_push(&hub->ep0, &trb);

  cpu_memory_barrier();
  ring_doorbell(ctrl, hub->slot_id, 1);

  if (!wait_for_event(ctrl, TRB_TRANSFER_EVENT, XHCI_TRANSFER_TIMEOUT)) {
    printk("atto: usb hub ep0 timeout\n");
    return false;
  }
  if (trb_completion(&ctrl->last_event) != CC_SUCCESS &&
      trb_completion(&ctrl->last_event) != CC_SHORT_PACKET) {
    printk("atto: usb hub ep0 cc=%u\n",
           (unsigned int)trb_completion(&ctrl->last_event));
    return false;
  }

  if (length > 0 && in)
    memcpy(data, hub->dma_buf, length);
  return true;
}

static void hub_free(struct xhci_hub *hub) {
  if (hub == NULL)
    return;
  if (hub->dma_buf != NULL)
    dma_free(hub->dma_buf, 4096);
  if (hub->ep0.trbs != NULL)
    dma_free(hub->ep0.trbs, hub->ep0.size * sizeof(struct xhci_trb));
  if (hub->ctrl != NULL) {
    if (hub->input_ctx != NULL)
      dma_free(hub->input_ctx, hub->ctrl->context_size * 33);
    if (hub->device_ctx != NULL)
      dma_free(hub->device_ctx, hub->ctrl->context_size * 32);
  }
  kfree(hub);
}

static bool hub_get_port_status(struct xhci_hub *hub, uint8_t port,
                                uint16_t *status, uint16_t *change) {
  uint8_t buf[4];

  memset(buf, 0, sizeof(buf));
  if (!hub_ep0_transfer(hub, 0xa3, USB_REQ_GET_STATUS, 0, port, buf,
                        sizeof(buf), true))
    return false;
  *status = (uint16_t)buf[0] | ((uint16_t)buf[1] << 8);
  *change = (uint16_t)buf[2] | ((uint16_t)buf[3] << 8);
  return true;
}

static bool hub_clear_port_feature(struct xhci_hub *hub, uint8_t port,
                                   uint16_t feature) {
  return hub_ep0_transfer(hub, 0x23, USB_REQ_CLEAR_FEATURE, feature, port, NULL,
                          0, true);
}

static bool hub_set_port_feature(struct xhci_hub *hub, uint8_t port,
                                 uint16_t feature) {
  return hub_ep0_transfer(hub, 0x23, USB_REQ_SET_FEATURE, feature, port, NULL,
                          0, true);
}

static void hub_clear_port_record(struct xhci_hub *hub, uint8_t port) {
  uint8_t slot_id;

  if (port > XHCI_MAX_HUB_PORTS)
    return;
  slot_id = hub->port_slot[port];
  if (slot_id > 0 && slot_id <= XHCI_MAX_SLOTS_TRACKED) {
    g_slots[slot_id].kind = XHCI_SLOT_NONE;
    g_slots[slot_id].ptr = NULL;
    g_slots[slot_id].root_port = 0;
    g_slots[slot_id].hub_slot = 0;
    g_slots[slot_id].hub_port = 0;
  }
  hub->port_slot[port] = 0;
  hub->port_kind[port] = XHCI_SLOT_NONE;
  hub->port_connected[port] = false;
}

static void xhci_clear_slot_record(uint8_t slot_id) {
  uint8_t root_port;
  uint8_t hub_slot;
  uint8_t hub_port;

  if (slot_id == 0 || slot_id > XHCI_MAX_SLOTS_TRACKED)
    return;
  root_port = g_slots[slot_id].root_port;
  hub_slot = g_slots[slot_id].hub_slot;
  hub_port = g_slots[slot_id].hub_port;
  if (hub_slot == 0 && root_port > 0 && root_port <= XHCI_MAX_ROOT_PORTS &&
      g_root_slot[root_port] == slot_id) {
    g_root_slot[root_port] = 0;
    g_root_kind[root_port] = XHCI_SLOT_NONE;
    g_root_connected[root_port] = false;
  }
  if (hub_slot != 0) {
    size_t i;
    for (i = 0; i < sizeof(g_hubs) / sizeof(g_hubs[0]); i++) {
      struct xhci_hub *hub = g_hubs[i];
      if (hub != NULL && hub->slot_id == hub_slot &&
          hub_port <= XHCI_MAX_HUB_PORTS &&
          hub->port_slot[hub_port] == slot_id) {
        hub->port_slot[hub_port] = 0;
        hub->port_kind[hub_port] = XHCI_SLOT_NONE;
        hub->port_connected[hub_port] = false;
      }
    }
  }
  g_slots[slot_id].kind = XHCI_SLOT_NONE;
  g_slots[slot_id].ptr = NULL;
  g_slots[slot_id].root_port = 0;
  g_slots[slot_id].hub_slot = 0;
  g_slots[slot_id].hub_port = 0;
}

static void xhci_record_slot(uint8_t slot_id, enum xhci_slot_kind kind,
                             void *ptr, uint8_t root_port, uint8_t hub_slot,
                             uint8_t hub_port) {
  if (slot_id == 0 || slot_id > XHCI_MAX_SLOTS_TRACKED)
    return;
  g_slots[slot_id].kind = kind;
  g_slots[slot_id].ptr = ptr;
  g_slots[slot_id].root_port = root_port;
  g_slots[slot_id].hub_slot = hub_slot;
  g_slots[slot_id].hub_port = hub_port;
  if (hub_slot == 0 && root_port > 0 && root_port <= XHCI_MAX_ROOT_PORTS) {
    g_root_slot[root_port] = slot_id;
    g_root_kind[root_port] = kind;
    g_root_connected[root_port] = true;
  }
}

static void cdc_net_detach(struct xhci_cdc_net *net) {
  if (net == NULL)
    return;
  (void)net_unregister(&net->netdev);
  if (net->ctrl != NULL && net->slot_id != 0) {
    net->ctrl->dcbaa[net->slot_id] = 0;
    (void)cmd_disable_slot(net->ctrl, net->slot_id);
    xhci_clear_slot_record(net->slot_id);
  }
  cdc_net_free(net);
  if (g_cdc_net == net)
    g_cdc_net = NULL;
}

static void hid_detach(struct xhci_hid_keyboard *kbd) {
  if (kbd == NULL)
    return;
  if (kbd->ctrl != NULL && kbd->slot_id != 0) {
    kbd->ctrl->dcbaa[kbd->slot_id] = 0;
    (void)cmd_disable_slot(kbd->ctrl, kbd->slot_id);
    xhci_clear_slot_record(kbd->slot_id);
  }
  free_hid_keyboard(kbd);
  if (g_hid_kbd == kbd)
    g_hid_kbd = NULL;
}

static void msd_detach(struct xhci_device *dev) {
  if (dev == NULL)
    return;
  (void)block_unregister(&dev->block);
  if (dev->ctrl != NULL && dev->slot_id != 0) {
    dev->ctrl->dcbaa[dev->slot_id] = 0;
    (void)cmd_disable_slot(dev->ctrl, dev->slot_id);
    xhci_clear_slot_record(dev->slot_id);
  }
  free_device(dev);
}

static void hub_detach(struct xhci_hub *hub);

static void xhci_teardown_slot(uint8_t slot_id) {
  struct xhci_slot_info *info;

  if (slot_id == 0 || slot_id > XHCI_MAX_SLOTS_TRACKED)
    return;
  info = &g_slots[slot_id];
  if (info->kind == XHCI_SLOT_NONE || info->ptr == NULL)
    return;

  switch (info->kind) {
  case XHCI_SLOT_CDC:
    cdc_net_detach((struct xhci_cdc_net *)info->ptr);
    break;
  case XHCI_SLOT_USB_NIC:
    usb_nic_detach((struct xhci_usb_nic *)info->ptr);
    break;
  case XHCI_SLOT_HID:
    hid_detach((struct xhci_hid_keyboard *)info->ptr);
    break;
  case XHCI_SLOT_MSD:
    msd_detach((struct xhci_device *)info->ptr);
    break;
  case XHCI_SLOT_HUB:
    hub_detach((struct xhci_hub *)info->ptr);
    break;
  default:
    break;
  }
}

static bool hub_update_slot_context(struct xhci_hub *hub) {
  struct xhci_controller *ctrl = hub->ctrl;
  struct xhci_trb trb;
  uint32_t ctx_size = ctrl->context_size;
  uint8_t *ictl;
  uint8_t *slot;
  uint32_t slot_dw0;

  memset(hub->input_ctx, 0, ctx_size * 33);
  ictl = ctx_ptr(hub->input_ctx, 0, ctx_size);
  slot = ctx_ptr(hub->input_ctx, 1, ctx_size);
  ctx_set32(ictl, 0, 0);
  ctx_set32(ictl, 4, (1U << 0));
  slot_dw0 = (1U << 27) | ((uint32_t)hub->speed << 20) | (1U << 26);
  ctx_set32(slot, 0, slot_dw0);
  ctx_set32(slot, 4,
            ((uint32_t)hub->root_port << 16) |
                ((uint32_t)hub->num_ports << 24));
  ctx_set32(slot, 8, 0);

  memset(&trb, 0, sizeof(trb));
  trb.param_lo = (uint32_t)hub->input_ctx_phys;
  trb.param_hi = (uint32_t)(hub->input_ctx_phys >> 32);
  trb.control = (TRB_EVALUATE_CONTEXT << 10) | ((uint32_t)hub->slot_id << 24);
  return submit_command(ctrl, &trb, XHCI_TIMEOUT);
}

static bool setup_hub_from_device(struct xhci_controller *ctrl,
                                  struct xhci_device *dev, uint8_t config_value,
                                  uint8_t speed) {
  struct xhci_hub *hub;
  uint8_t desc[16];
  uint8_t dtype = (speed >= 3) ? USB_DESC_SS_HUB : USB_DESC_HUB;
  size_t i;

  for (i = 0; i < sizeof(g_hubs) / sizeof(g_hubs[0]); i++) {
    if (g_hubs[i] == NULL)
      break;
  }
  if (i == sizeof(g_hubs) / sizeof(g_hubs[0])) {
    printk("atto: usb hub limit reached\n");
    return false;
  }

  hub = kmalloc(sizeof(*hub));
  if (hub == NULL)
    return false;
  memset(hub, 0, sizeof(*hub));
  hub->ctrl = ctrl;
  hub->slot_id = dev->slot_id;
  hub->root_port = dev->port_id;
  hub->speed = speed;
  hub->max_packet0 = dev->max_packet0;
  hub->input_ctx = dev->input_ctx;
  hub->input_ctx_phys = dev->input_ctx_phys;
  hub->device_ctx = dev->device_ctx;
  hub->device_ctx_phys = dev->device_ctx_phys;
  hub->ep0 = dev->ep0;

  dev->input_ctx = NULL;
  dev->device_ctx = NULL;
  dev->ep0.trbs = NULL;

  hub->dma_buf = dma_alloc(4096, &hub->dma_buf_phys);
  if (hub->dma_buf == NULL) {
    ctrl->dcbaa[hub->slot_id] = 0;
    (void)cmd_disable_slot(ctrl, hub->slot_id);
    hub_free(hub);
    return false;
  }

  if (!hub_ep0_transfer(hub, 0x00, USB_REQ_SET_CONFIGURATION, config_value, 0,
                        NULL, 0, true)) {
    printk("atto: usb hub set config failed\n");
    ctrl->dcbaa[hub->slot_id] = 0;
    (void)cmd_disable_slot(ctrl, hub->slot_id);
    hub_free(hub);
    return false;
  }

  memset(desc, 0, sizeof(desc));
  if (!hub_ep0_transfer(hub, 0xa0, USB_REQ_GET_HUB_DESCRIPTOR,
                        (uint16_t)(dtype << 8), 0, desc, sizeof(desc), true)) {
    /* Try the other type as fallback. */
    dtype = (dtype == USB_DESC_HUB) ? USB_DESC_SS_HUB : USB_DESC_HUB;
    memset(desc, 0, sizeof(desc));
    if (!hub_ep0_transfer(hub, 0xa0, USB_REQ_GET_HUB_DESCRIPTOR,
                          (uint16_t)(dtype << 8), 0, desc, sizeof(desc),
                          true)) {
      printk("atto: usb hub descriptor failed\n");
      ctrl->dcbaa[hub->slot_id] = 0;
      (void)cmd_disable_slot(ctrl, hub->slot_id);
      hub_free(hub);
      return false;
    }
  }

  hub->num_ports = desc[2];
  if (hub->num_ports == 0 || hub->num_ports > XHCI_MAX_HUB_PORTS)
    hub->num_ports = XHCI_MAX_HUB_PORTS;

  printk("atto: usb hub ports=%u slot=%u speed=%u\n",
         (unsigned int)hub->num_ports, (unsigned int)hub->slot_id,
         (unsigned int)hub->speed);

  if (!hub_update_slot_context(hub)) {
    printk("atto: usb hub evaluate context failed\n");
    /* Continue anyway; some controllers may not require this. */
  }

  g_hubs[i] = hub;
  xhci_record_slot(hub->slot_id, XHCI_SLOT_HUB, hub, hub->root_port, 0, 0);

  for (uint8_t port = 1; port <= hub->num_ports; port++) {
    (void)hub_set_port_feature(hub, port, USB_HUB_FEATURE_PORT_POWER);
  }

  /* Give ports time to power up. */
  for (volatile uint32_t t = 0; t < 5000000; t++)
    cpu_relax();

  for (uint8_t port = 1; port <= hub->num_ports; port++) {
    hub_enumerate_port(hub, port);
  }

  return true;
}

static bool setup_mass_storage_device(struct xhci_controller *ctrl,
                                      uint8_t root_port, uint8_t speed,
                                      uint32_t route_string,
                                      uint8_t parent_slot, uint8_t parent_port,
                                      bool parent_is_hs_hub);

static void hub_detach_children(struct xhci_hub *hub) {
  uint8_t port;

  if (hub == NULL)
    return;
  for (port = 1; port <= hub->num_ports && port <= XHCI_MAX_HUB_PORTS; port++) {
    if (hub->port_slot[port] != 0)
      xhci_teardown_slot(hub->port_slot[port]);
    hub->port_slot[port] = 0;
    hub->port_kind[port] = XHCI_SLOT_NONE;
    hub->port_connected[port] = false;
  }
}

static void hub_detach(struct xhci_hub *hub) {
  size_t i;

  if (hub == NULL)
    return;
  hub_detach_children(hub);
  if (hub->ctrl != NULL && hub->slot_id != 0) {
    hub->ctrl->dcbaa[hub->slot_id] = 0;
    (void)cmd_disable_slot(hub->ctrl, hub->slot_id);
    xhci_clear_slot_record(hub->slot_id);
  }
  for (i = 0; i < sizeof(g_hubs) / sizeof(g_hubs[0]); i++) {
    if (g_hubs[i] == hub) {
      g_hubs[i] = NULL;
      break;
    }
  }
  hub_free(hub);
}

static uint8_t hub_port_speed(uint16_t status) {
  if ((status & USB_PORT_STAT_HIGH_SPEED) != 0)
    return 3;
  if ((status & USB_PORT_STAT_LOW_SPEED) != 0)
    return 2;
  return 1;
}

static void hub_enumerate_port(struct xhci_hub *hub, uint8_t port) {
  uint16_t status = 0;
  uint16_t change = 0;
  uint32_t route;
  uint8_t speed;
  bool ok;

  if (hub == NULL || port == 0 || port > hub->num_ports)
    return;
  if (hub->port_slot[port] != 0)
    return;

  if (!hub_get_port_status(hub, port, &status, &change))
    return;

  if ((change & USB_PORT_STAT_C_CONNECTION) != 0)
    (void)hub_clear_port_feature(hub, port, USB_HUB_FEATURE_C_PORT_CONNECTION);
  if ((change & USB_PORT_STAT_C_ENABLE) != 0)
    (void)hub_clear_port_feature(hub, port, USB_HUB_FEATURE_C_PORT_ENABLE);
  if ((change & USB_PORT_STAT_C_RESET) != 0)
    (void)hub_clear_port_feature(hub, port, USB_HUB_FEATURE_C_PORT_RESET);

  if ((status & USB_PORT_STAT_CONNECTION) == 0) {
    hub->port_connected[port] = false;
    return;
  }

  if ((status & USB_PORT_STAT_POWER) == 0) {
    (void)hub_set_port_feature(hub, port, USB_HUB_FEATURE_PORT_POWER);
    for (volatile uint32_t i = 0; i < 2000000; i++)
      cpu_relax();
    if (!hub_get_port_status(hub, port, &status, &change))
      return;
  }

  (void)hub_set_port_feature(hub, port, 4 /* PORT_RESET */);
  for (uint32_t timeout = 0; timeout < 2000000; timeout++) {
    cpu_relax();
    if (!hub_get_port_status(hub, port, &status, &change))
      return;
    if ((change & USB_PORT_STAT_C_RESET) != 0)
      break;
  }
  (void)hub_clear_port_feature(hub, port, USB_HUB_FEATURE_C_PORT_RESET);
  if (!hub_get_port_status(hub, port, &status, &change))
    return;

  if ((status & USB_PORT_STAT_CONNECTION) == 0 ||
      (status & USB_PORT_STAT_ENABLE) == 0) {
    printk("atto: usb hub port %u not enabled status=%x\n", (unsigned int)port,
           (unsigned int)status);
    return;
  }

  speed = hub_port_speed(status);
  route = port; /* one tier: route string is hub port number */
  printk("atto: usb hub port %u connected speed=%u\n", (unsigned int)port,
         (unsigned int)speed);

  ok = setup_mass_storage_device(hub->ctrl, hub->root_port, speed, route,
                                 hub->slot_id, port, hub->speed >= 3);
  hub->port_connected[port] = true;
  if (!ok) {
    /*
     * setup_mass_storage_device records the slot on success. On failure it
     * cleans up itself; nothing to record.
     */
    printk("atto: usb hub port %u enumerate failed\n", (unsigned int)port);
  }
}

static void hub_scan_ports(struct xhci_hub *hub) {
  uint8_t port;

  if (hub == NULL)
    return;
  for (port = 1; port <= hub->num_ports && port <= XHCI_MAX_HUB_PORTS; port++) {
    uint16_t status = 0;
    uint16_t change = 0;

    if (!hub_get_port_status(hub, port, &status, &change))
      continue;

    if ((change & USB_PORT_STAT_C_CONNECTION) != 0) {
      (void)hub_clear_port_feature(hub, port,
                                   USB_HUB_FEATURE_C_PORT_CONNECTION);
      if ((status & USB_PORT_STAT_CONNECTION) == 0) {
        printk("atto: usb hub port %u disconnected\n", (unsigned int)port);
        if (hub->port_slot[port] != 0)
          xhci_teardown_slot(hub->port_slot[port]);
        hub_clear_port_record(hub, port);
        continue;
      }
      /* Connect: fall through to enumerate. */
      hub->port_connected[port] = false;
      if (hub->port_slot[port] != 0) {
        xhci_teardown_slot(hub->port_slot[port]);
        hub_clear_port_record(hub, port);
      }
    }

    if ((status & USB_PORT_STAT_CONNECTION) != 0 && hub->port_slot[port] == 0 &&
        !hub->port_connected[port]) {
      hub_enumerate_port(hub, port);
    } else if ((status & USB_PORT_STAT_CONNECTION) == 0 &&
               hub->port_slot[port] != 0) {
      printk("atto: usb hub port %u lost device\n", (unsigned int)port);
      xhci_teardown_slot(hub->port_slot[port]);
      hub_clear_port_record(hub, port);
    }
  }
}

static bool setup_mass_storage_device(struct xhci_controller *ctrl,
                                      uint8_t root_port, uint8_t speed,
                                      uint32_t route_string,
                                      uint8_t parent_slot, uint8_t parent_port,
                                      bool parent_is_hs_hub) {
  struct xhci_device *dev;
  uint8_t dev_desc[18];
  uint8_t cfg_hdr[9];
  uint8_t cfg[256];
  uint16_t total_len;
  uint64_t sectors = 0;
  uint32_t sector_size = 0;
  uint8_t config_value;
  size_t name_len;
  char name[16];
  bool mtt = false;

  dev = kmalloc(sizeof(*dev));
  if (dev == NULL)
    return false;
  memset(dev, 0, sizeof(*dev));
  dev->ctrl = ctrl;
  dev->port_id = root_port;
  dev->speed = speed;
  dev->max_packet0 = speed_to_max_packet0(dev->speed);

  dev->input_ctx = dma_alloc(ctrl->context_size * 33, &dev->input_ctx_phys);
  dev->device_ctx = dma_alloc(ctrl->context_size * 32, &dev->device_ctx_phys);
  dev->dma_buf = dma_alloc(USB_DMA_SIZE, &dev->dma_buf_phys);
  if (dev->input_ctx == NULL || dev->device_ctx == NULL ||
      dev->dma_buf == NULL) {
    free_device(dev);
    return false;
  }
  if (!ring_init(&dev->ep0, 64)) {
    free_device(dev);
    return false;
  }

  if (!cmd_enable_slot(ctrl, &dev->slot_id)) {
    printk("atto: usb enable slot failed\n");
    free_device(dev);
    return false;
  }

  ctrl->dcbaa[dev->slot_id] = dev->device_ctx_phys;

  if (parent_is_hs_hub && (dev->speed == 1 || dev->speed == 2))
    mtt = false;
  printk("atto: usb addr slot=%u speed=%u mps=%u root=%u route=%x\n",
         (unsigned int)dev->slot_id, (unsigned int)dev->speed,
         (unsigned int)dev->max_packet0, (unsigned int)root_port,
         (unsigned int)route_string);
  if (!cmd_address_device(ctrl, dev->slot_id, dev->speed, root_port,
                          route_string, parent_slot, parent_port, mtt,
                          dev->max_packet0, dev->input_ctx, dev->input_ctx_phys,
                          &dev->ep0)) {
    printk("atto: usb address device failed\n");
    ctrl->dcbaa[dev->slot_id] = 0;
    (void)cmd_disable_slot(ctrl, dev->slot_id);
    free_device(dev);
    return false;
  }

  memset(dev_desc, 0, sizeof(dev_desc));
  if (!usb_get_descriptor(dev, USB_DESC_DEVICE, 0, dev_desc, 8)) {
    printk("atto: usb get device desc failed\n");
    ctrl->dcbaa[dev->slot_id] = 0;
    free_device(dev);
    return false;
  }

  if (!usb_get_descriptor(dev, USB_DESC_DEVICE, 0, dev_desc,
                          sizeof(dev_desc))) {
    printk("atto: usb get full device desc failed\n");
    ctrl->dcbaa[dev->slot_id] = 0;
    free_device(dev);
    return false;
  }

  memset(cfg_hdr, 0, sizeof(cfg_hdr));
  if (!usb_get_descriptor(dev, USB_DESC_CONFIGURATION, 0, cfg_hdr,
                          sizeof(cfg_hdr))) {
    printk("atto: usb get config desc failed\n");
    ctrl->dcbaa[dev->slot_id] = 0;
    free_device(dev);
    return false;
  }
  total_len = (uint16_t)cfg_hdr[2] | ((uint16_t)cfg_hdr[3] << 8);
  if (total_len > sizeof(cfg))
    total_len = sizeof(cfg);
  config_value = cfg_hdr[5];

  /* Hub class device: configure and enumerate downstream ports. */
  if (dev_desc[4] == USB_CLASS_HUB) {
    bool ok = setup_hub_from_device(ctrl, dev, config_value, dev->speed);

    dma_free(dev->dma_buf, USB_DMA_SIZE);
    dev->dma_buf = NULL;
    free_device(dev);
    return ok;
  }

  memset(cfg, 0, sizeof(cfg));
  if (!usb_get_descriptor(dev, USB_DESC_CONFIGURATION, 0, cfg, total_len)) {
    printk("atto: usb get full config failed\n");
    ctrl->dcbaa[dev->slot_id] = 0;
    free_device(dev);
    return false;
  }

  if (!parse_config(dev, cfg, total_len)) {
    struct usb_cdc_info cdc_info;
    uint8_t intr_ep = 0;
    uint16_t intr_mps = 0;
    uint8_t intr_interval = 10;

    {
      uint16_t vid = (uint16_t)dev_desc[8] | ((uint16_t)dev_desc[9] << 8);
      uint16_t pid = (uint16_t)dev_desc[10] | ((uint16_t)dev_desc[11] << 8);
      const struct usb_nic_ops *nic_ops = usb_nic_ops_for_vidpid(vid, pid);

      if (nic_ops != NULL && g_usb_nic == NULL) {
        if (setup_usb_nic_device(ctrl, root_port, config_value, cfg, total_len,
                                 nic_ops, vid, pid, dev, parent_slot,
                                 parent_port)) {
          dma_free(dev->dma_buf, USB_DMA_SIZE);
          dev->dma_buf = NULL;
          free_device(dev);
          return true;
        }
        if (dev->input_ctx == NULL) {
          dma_free(dev->dma_buf, USB_DMA_SIZE);
          dev->dma_buf = NULL;
          free_device(dev);
          return false;
        }
      }
    }

    memset(&cdc_info, 0, sizeof(cdc_info));
    if (usb_cdc_parse_config(cfg, total_len, &cdc_info) && g_cdc_net == NULL) {
      if (setup_cdc_net_device(ctrl, root_port, config_value, cfg, total_len,
                               &cdc_info, dev, parent_slot, parent_port)) {
        dma_free(dev->dma_buf, USB_DMA_SIZE);
        dev->dma_buf = NULL;
        free_device(dev);
        return true;
      }
      /*
       * CDC setup failed; resources may have been taken. If they were not
       * taken, fall through to HID/cleanup.
       */
      if (dev->input_ctx == NULL) {
        dma_free(dev->dma_buf, USB_DMA_SIZE);
        dev->dma_buf = NULL;
        free_device(dev);
        return false;
      }
    }

    if (parse_hid_keyboard_config(cfg, total_len, &intr_ep, &intr_mps,
                                  &intr_interval) &&
        g_hid_kbd == NULL) {
      struct xhci_hid_keyboard *kbd = kmalloc(sizeof(*kbd));

      if (kbd == NULL) {
        ctrl->dcbaa[dev->slot_id] = 0;
        (void)cmd_disable_slot(ctrl, dev->slot_id);
        free_device(dev);
        return false;
      }
      memset(kbd, 0, sizeof(*kbd));
      kbd->ctrl = ctrl;
      kbd->slot_id = dev->slot_id;
      kbd->port_id = dev->port_id;
      kbd->speed = dev->speed;
      kbd->max_packet0 = dev->max_packet0;
      kbd->input_ctx = dev->input_ctx;
      kbd->input_ctx_phys = dev->input_ctx_phys;
      kbd->device_ctx = dev->device_ctx;
      kbd->device_ctx_phys = dev->device_ctx_phys;
      kbd->ep0 = dev->ep0;
      kbd->intr_in_ep = intr_ep;
      kbd->intr_in_dci = (uint8_t)(intr_ep * 2 + 1);
      kbd->intr_in_mps = intr_mps;
      kbd->intr_interval = intr_interval;
      usb_hid_keyboard_init(&kbd->kbd);

      /* Prevent free_device from releasing transferred resources. */
      dev->input_ctx = NULL;
      dev->device_ctx = NULL;
      dev->ep0.trbs = NULL;
      dma_free(dev->dma_buf, USB_DMA_SIZE);
      dev->dma_buf = NULL;
      free_device(dev);

      kbd->report_buf = dma_alloc(256, &kbd->report_buf_phys);
      if (kbd->report_buf == NULL) {
        ctrl->dcbaa[kbd->slot_id] = 0;
        (void)cmd_disable_slot(ctrl, kbd->slot_id);
        free_hid_keyboard(kbd);
        return false;
      }

      if (!ring_init(&kbd->intr_in, 64)) {
        ctrl->dcbaa[kbd->slot_id] = 0;
        (void)cmd_disable_slot(ctrl, kbd->slot_id);
        free_hid_keyboard(kbd);
        return false;
      }

      if (!kbd_ep0_transfer(kbd, 0x00, USB_REQ_SET_CONFIGURATION, config_value,
                            0, NULL, 0, true)) {
        printk("atto: usb hid set config failed\n");
        ctrl->dcbaa[kbd->slot_id] = 0;
        (void)cmd_disable_slot(ctrl, kbd->slot_id);
        free_hid_keyboard(kbd);
        return false;
      }

      (void)kbd_ep0_transfer(kbd, 0x21, USB_REQ_SET_PROTOCOL,
                             USB_HID_PROTOCOL_BOOT, 0, NULL, 0, true);
      (void)kbd_ep0_transfer(kbd, 0x21, USB_REQ_SET_IDLE, 0, 0, NULL, 0, true);

      if (!kbd_cmd_configure_endpoint(kbd)) {
        printk("atto: usb hid configure ep failed\n");
        ctrl->dcbaa[kbd->slot_id] = 0;
        (void)cmd_disable_slot(ctrl, kbd->slot_id);
        free_hid_keyboard(kbd);
        return false;
      }

      if (!kbd_submit_report(kbd)) {
        printk("atto: usb hid submit report failed\n");
        ctrl->dcbaa[kbd->slot_id] = 0;
        (void)cmd_disable_slot(ctrl, kbd->slot_id);
        free_hid_keyboard(kbd);
        return false;
      }

      g_hid_kbd = kbd;
      xhci_record_slot(kbd->slot_id, XHCI_SLOT_HID, kbd, root_port, parent_slot,
                       parent_port);
      printk("atto: usb hid keyboard configured slot=%u ep=%u\n",
             (unsigned int)kbd->slot_id, (unsigned int)kbd->intr_in_ep);
      return true;
    }

    ctrl->dcbaa[dev->slot_id] = 0;
    (void)cmd_disable_slot(ctrl, dev->slot_id);
    free_device(dev);
    return false;
  }

  if (!ring_init(&dev->bulk_in, 64) || !ring_init(&dev->bulk_out, 64)) {
    ctrl->dcbaa[dev->slot_id] = 0;
    free_device(dev);
    return false;
  }

  if (!usb_set_configuration(dev, config_value)) {
    printk("atto: usb set configuration failed\n");
    ctrl->dcbaa[dev->slot_id] = 0;
    free_device(dev);
    return false;
  }

  if (!cmd_configure_endpoints(dev)) {
    printk("atto: usb configure endpoints failed\n");
    ctrl->dcbaa[dev->slot_id] = 0;
    free_device(dev);
    return false;
  }

  if (!scsi_inquiry(dev)) {
    printk("atto: usb scsi inquiry failed\n");
    ctrl->dcbaa[dev->slot_id] = 0;
    free_device(dev);
    return false;
  }
  if (!scsi_read_capacity(dev, &sectors, &sector_size)) {
    printk("atto: usb read capacity failed\n");
    ctrl->dcbaa[dev->slot_id] = 0;
    free_device(dev);
    return false;
  }
  if (sector_size != 512) {
    printk("atto: usb unsupported sector size %u\n", (unsigned int)sector_size);
    ctrl->dcbaa[dev->slot_id] = 0;
    free_device(dev);
    return false;
  }

  dev->block.sectors = sectors;
  dev->block.sector_size = sector_size;
  dev->block.read_only = false;
  dev->block.ops = &usb_block_ops;
  dev->block.private_data = dev;
  name_len = strlen("usb0");
  memcpy(name, "usb0", name_len + 1);
  memcpy(dev->block.name, name, name_len + 1);

  if (!block_register(&dev->block)) {
    printk("atto: usb block register failed\n");
    ctrl->dcbaa[dev->slot_id] = 0;
    (void)cmd_disable_slot(ctrl, dev->slot_id);
    xhci_clear_slot_record(dev->slot_id);
    free_device(dev);
    return false;
  }

  xhci_record_slot(dev->slot_id, XHCI_SLOT_MSD, dev, root_port, parent_slot,
                   parent_port);
  printk("atto: usb mass storage %s sectors=%u\n", dev->block.name,
         (unsigned int)dev->block.sectors);
  return true;
}

static void xhci_scan_hubs(void) {
  size_t i;

  for (i = 0; i < sizeof(g_hubs) / sizeof(g_hubs[0]); i++) {
    if (g_hubs[i] != NULL)
      hub_scan_ports(g_hubs[i]);
  }
}

static void xhci_scan_root_ports(void) {
  struct xhci_controller *ctrl = &g_ctrl;
  uint8_t port;

  if (!g_ctrl_ready)
    return;

  for (port = 1; port <= ctrl->max_ports && port <= XHCI_MAX_ROOT_PORTS;
       port++) {
    uint32_t portsc = port_read(ctrl, port);
    bool connected = (portsc & XHCI_PORTSC_CCS) != 0;
    bool changed = (portsc & XHCI_PORTSC_CSC) != 0;

    if (changed) {
      port_clear_changes(ctrl, port);
      portsc = port_read(ctrl, port);
      connected = (portsc & XHCI_PORTSC_CCS) != 0;
      printk("atto: usb port %u %s\n", (unsigned int)port,
             connected ? "connect" : "disconnect");
      if (g_root_slot[port] != 0) {
        xhci_teardown_slot(g_root_slot[port]);
        g_root_slot[port] = 0;
        g_root_kind[port] = XHCI_SLOT_NONE;
      }
      g_root_connected[port] = false;
      if (!connected)
        continue;
    }

    if (connected && g_root_slot[port] == 0 && !g_root_connected[port]) {
      uint8_t speed;

      if (!port_reset(ctrl, port)) {
        printk("atto: usb port %u reset failed\n", (unsigned int)port);
        continue;
      }
      portsc = port_read(ctrl, port);
      speed = (uint8_t)((portsc & XHCI_PORTSC_SPEED_MASK) >>
                        XHCI_PORTSC_SPEED_SHIFT);
      if (setup_mass_storage_device(ctrl, port, speed, 0, 0, 0, false)) {
        g_root_connected[port] = true;
      } else {
        /* Mark as connected to avoid retry loop; next CSC will retry. */
        g_root_connected[port] = true;
      }
    } else if (!connected && g_root_slot[port] != 0) {
      xhci_teardown_slot(g_root_slot[port]);
      g_root_slot[port] = 0;
      g_root_kind[port] = XHCI_SLOT_NONE;
      g_root_connected[port] = false;
    }
  }
}

static void xhci_hotplug_scan(void) {
  static uint32_t tick;

  if (!g_ctrl_ready || !g_hotplug_enabled)
    return;
  tick++;
  if ((tick % 64U) != 1U)
    return;
  xhci_scan_root_ports();
  xhci_scan_hubs();
}

static bool init_controller(const struct pci_device *pci_dev) {
  struct xhci_controller *ctrl = &g_ctrl;
  uint32_t caplength;
  uint32_t hcsparams1;
  uint32_t hccparams1;
  uint32_t dboff;
  uint32_t rtsoff;
  uint32_t port;
  int vector;

  memset(ctrl, 0, sizeof(*ctrl));
  ctrl->irq_vector = -1;

  if (!pci_enable_memory(pci_dev) || !pci_enable_bus_master(pci_dev))
    return false;

  ctrl->base = pci_map_bar(pci_dev, 0, NULL);
  if (ctrl->base == NULL)
    return false;

  caplength = mmio_read32(ctrl->base, XHCI_CAP_CAPLENGTH) & 0xffU;
  hcsparams1 = mmio_read32(ctrl->base, XHCI_CAP_HCSPARAMS1);
  hccparams1 = mmio_read32(ctrl->base, XHCI_CAP_HCCPARAMS1);
  dboff = mmio_read32(ctrl->base, XHCI_CAP_DBOFF) & ~0x3U;
  rtsoff = mmio_read32(ctrl->base, XHCI_CAP_RTSOFF) & ~0x1fU;

  ctrl->max_slots = (uint8_t)(hcsparams1 & 0xffU);
  ctrl->max_ports = (uint8_t)((hcsparams1 >> 24) & 0xffU);
  ctrl->context_size = ((hccparams1 & (1U << 2)) != 0) ? 64 : 32;
  ctrl->op = ctrl->base + caplength;
  ctrl->rt = ctrl->base + rtsoff;
  ctrl->db = ctrl->base + dboff;

  printk("atto: xhci ports=%u slots=%u ctx=%u\n", (unsigned int)ctrl->max_ports,
         (unsigned int)ctrl->max_slots, (unsigned int)ctrl->context_size);

  vector = irq_alloc(xhci_irq, ctrl);
  if (vector >= 0 && pci_msi_enable(pci_dev, (uint8_t)vector)) {
    ctrl->use_irq = true;
    ctrl->irq_vector = vector;
  } else if (vector >= 0) {
    irq_free(vector);
  }
  printk("atto: xhci %s\n", ctrl->use_irq ? "irq mode" : "polling mode");

  if (!xhci_reset(ctrl))
    return false;
  if (!xhci_setup_dcbaa(ctrl))
    return false;
  if (!xhci_setup_rings(ctrl))
    return false;
  if (!xhci_start(ctrl))
    return false;

  g_ctrl_ready = true;
  g_hotplug_enabled = true;

  for (port = 1; port <= ctrl->max_ports; port++) {
    uint32_t portsc = port_read(ctrl, port);
    uint8_t speed;

    if ((portsc & XHCI_PORTSC_CCS) == 0)
      continue;

    printk("atto: usb port %u connected\n", (unsigned int)port);
    if (!port_reset(ctrl, port)) {
      printk("atto: usb port %u reset failed\n", (unsigned int)port);
      continue;
    }
    portsc = port_read(ctrl, port);
    speed =
        (uint8_t)((portsc & XHCI_PORTSC_SPEED_MASK) >> XHCI_PORTSC_SPEED_SHIFT);
    if (setup_mass_storage_device(ctrl, (uint8_t)port, speed, 0, 0, 0, false)) {
      g_root_connected[port] = true;
    } else {
      /*
       * Keep port marked connected to avoid hotplug retry loops on an
       * unsupported device; a future connect-status change will retry.
       */
      g_root_connected[port] = true;
    }
  }

  return true;
}

static void xhci_handle_keyboard_report(void) {
  char chars[8];
  size_t count;
  size_t i;

  if (g_hid_kbd == NULL)
    return;

  count = usb_hid_keyboard_translate(&g_hid_kbd->kbd, g_hid_kbd->report_buf,
                                     chars, sizeof(chars));
  for (i = 0; i < count; i++)
    console_inject_char(chars[i]);
}

void xhci_poll(void) {
  xhci_drain_events();
  xhci_hotplug_scan();
}

#ifdef CONFIG_ATTO_TEST_USB_HID
size_t xhci_hid_report_to_ascii(const uint8_t *report, char *out,
                                size_t out_size) {
  struct usb_hid_keyboard kbd;

  usb_hid_keyboard_init(&kbd);
  return usb_hid_keyboard_translate(&kbd, report, out, out_size);
}
#endif

bool xhci_init(void) {
  uint32_t index;
  bool found = false;

  for (index = 0; index < pci_device_count(); index++) {
    const struct pci_device *device = pci_get_device(index);

    if (device->class_code != XHCI_CLASS_SERIAL ||
        device->subclass != XHCI_SUBCLASS_USB ||
        device->prog_if != XHCI_PROG_IF_XHCI)
      continue;

    printk("atto: xhci controller %02x:%02x.%u\n", (unsigned int)device->bus,
           (unsigned int)device->slot, (unsigned int)device->function);
    if (init_controller(device))
      found = true;
  }

  return found;
}
