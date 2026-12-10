/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

/*
 * Minimal RTL8153 (Realtek USB Ethernet, "ure") bring-up for atto.
 *
 * Register names/values and control-transfer semantics are taken from
 * OpenBSD's sys/dev/usb/if_urereg.h and sys/dev/usb/if_ure.c (BSD-2-Clause;
 * see drivers/third_party/openbsd-ure/). No register values were invented.
 *
 * This is a hardware-unverified minimal port: promiscuous off, checksum
 * offload off, RX aggregation disabled for raw Ethernet frames.
 */

#include <atto/printk.h>
#include <atto/string.h>

#include "../usb/usb_nic.h"

/* From OpenBSD if_urereg.h (BSD-2-Clause). */
#define URE_CTL_READ 0x01
#define URE_CTL_WRITE 0x02

#define URE_PLA_IDR 0xc000
#define URE_PLA_RCR 0xc010
#define URE_PLA_RMS 0xc016
#define URE_PLA_CR 0xe813
#define URE_PLA_CRWECR 0xe81c
#define URE_PLA_CONFIG34 0xe820
#define URE_PLA_PHY_PWR 0xe84c
#define URE_PLA_MISC_1 0xe85a
#define URE_PLA_PHYSTATUS 0xe908
#define URE_PLA_TCR0 0xe610
#define URE_PLA_RSTTALLY 0xe800

#define URE_USB_USB_CTRL 0xd406

#define URE_MCU_TYPE_PLA 0x0100
#define URE_MCU_TYPE_USB 0x0000

#define URE_BYTE_EN_DWORD 0xff
#define URE_BYTE_EN_WORD 0x33
#define URE_BYTE_EN_BYTE 0x11
#define URE_BYTE_EN_SIX_BYTES 0x3f

#define URE_RCR_AAP 0x00000001
#define URE_RCR_APM 0x00000002
#define URE_RCR_AM 0x00000004
#define URE_RCR_AB 0x00000008

#define URE_CR_RST 0x10
#define URE_CR_RE 0x08
#define URE_CR_TE 0x04

#define URE_RX_AGG_DISABLE 0x0010
#define URE_RX_ZERO_EN 0x0080

#define URE_TCR0_TX_EMPTY 0x0800
#define URE_TCR0_AUTO_FIFO 0x0080

#define URE_TXPKT_TX_FS 0x80000000U
#define URE_TXPKT_TX_LS 0x40000000U

struct ure_rxpkt_hdr {
  uint32_t pktlen;
  uint32_t csum_misc;
  uint32_t rsvd2;
  uint32_t rsvd3;
  uint32_t rsvd4;
  uint32_t rsvd5;
} __attribute__((packed));

struct ure_txpkt_hdr {
  uint32_t pktlen;
  uint32_t vlan;
} __attribute__((packed));

static bool ure_ctl(struct usb_nic *nic, uint8_t rw, uint16_t val,
                    uint16_t index, void *buf, uint16_t len) {
  uint8_t req_type;

  if (rw == URE_CTL_WRITE)
    req_type = 0x40; /* UT_WRITE_VENDOR_DEVICE */
  else
    req_type = 0xc0; /* UT_READ_VENDOR_DEVICE */
  /* bRequest is 0x05 (UR_SET_ADDRESS), as used by OpenBSD ure_ctl(). */
  return nic->ctrl(nic, req_type, 0x05, val, index, buf, len,
                   rw != URE_CTL_WRITE);
}

static bool ure_read_mem(struct usb_nic *nic, uint16_t addr, uint16_t index,
                         void *buf, uint16_t len) {
  return ure_ctl(nic, URE_CTL_READ, addr, index, buf, len);
}

static bool ure_write_mem(struct usb_nic *nic, uint16_t addr, uint16_t index,
                          const void *buf, uint16_t len) {
  return ure_ctl(nic, URE_CTL_WRITE, addr, index, (void *)buf, len);
}

static bool ure_read_1(struct usb_nic *nic, uint16_t reg, uint16_t index,
                       uint8_t *out) {
  uint8_t tmp[4];
  uint8_t shift = (uint8_t)((reg & 3U) << 3);
  uint16_t r = (uint16_t)(reg & ~3U);
  uint32_t val;

  if (!ure_read_mem(nic, r, index, tmp, sizeof(tmp)))
    return false;
  val = (uint32_t)tmp[0] | ((uint32_t)tmp[1] << 8) | ((uint32_t)tmp[2] << 16) |
        ((uint32_t)tmp[3] << 24);
  *out = (uint8_t)((val >> shift) & 0xffU);
  return true;
}

static bool ure_read_2(struct usb_nic *nic, uint16_t reg, uint16_t index,
                       uint16_t *out) {
  uint8_t tmp[4];
  uint8_t shift = (uint8_t)((reg & 2U) << 3);
  uint16_t r = (uint16_t)(reg & ~3U);
  uint32_t val;

  if (!ure_read_mem(nic, r, index, tmp, sizeof(tmp)))
    return false;
  val = (uint32_t)tmp[0] | ((uint32_t)tmp[1] << 8) | ((uint32_t)tmp[2] << 16) |
        ((uint32_t)tmp[3] << 24);
  *out = (uint16_t)((val >> shift) & 0xffffU);
  return true;
}

static bool ure_write_1(struct usb_nic *nic, uint16_t reg, uint16_t index,
                        uint8_t val) {
  uint8_t tmp[4];
  uint16_t byen = URE_BYTE_EN_BYTE;
  uint8_t shift = (uint8_t)(reg & 3U);
  uint16_t r = reg;
  uint32_t v = val;

  if ((reg & 3U) != 0) {
    byen = (uint16_t)(byen << shift);
    v <<= (shift << 3);
    r = (uint16_t)(reg & ~3U);
  }
  tmp[0] = (uint8_t)(v & 0xffU);
  tmp[1] = (uint8_t)((v >> 8) & 0xffU);
  tmp[2] = (uint8_t)((v >> 16) & 0xffU);
  tmp[3] = (uint8_t)((v >> 24) & 0xffU);
  return ure_write_mem(nic, r, (uint16_t)(index | byen), tmp, sizeof(tmp));
}

static bool ure_write_2(struct usb_nic *nic, uint16_t reg, uint16_t index,
                        uint16_t val) {
  uint8_t tmp[4];
  uint16_t byen = URE_BYTE_EN_WORD;
  uint8_t shift = (uint8_t)(reg & 2U);
  uint16_t r = reg;
  uint32_t v = val;

  if ((reg & 2U) != 0) {
    byen = (uint16_t)(byen << shift);
    v <<= (shift << 3);
    r = (uint16_t)(reg & ~3U);
  }
  tmp[0] = (uint8_t)(v & 0xffU);
  tmp[1] = (uint8_t)((v >> 8) & 0xffU);
  tmp[2] = (uint8_t)((v >> 16) & 0xffU);
  tmp[3] = (uint8_t)((v >> 24) & 0xffU);
  return ure_write_mem(nic, r, (uint16_t)(index | byen), tmp, sizeof(tmp));
}

static bool ure_write_4(struct usb_nic *nic, uint16_t reg, uint16_t index,
                        uint32_t val) {
  uint8_t tmp[4];

  tmp[0] = (uint8_t)(val & 0xffU);
  tmp[1] = (uint8_t)((val >> 8) & 0xffU);
  tmp[2] = (uint8_t)((val >> 16) & 0xffU);
  tmp[3] = (uint8_t)((val >> 24) & 0xffU);
  return ure_write_mem(nic, reg, (uint16_t)(index | URE_BYTE_EN_DWORD), tmp,
                       sizeof(tmp));
}

static bool ure_reset(struct usb_nic *nic) {
  uint8_t cr;
  uint32_t i;

  if (!ure_write_1(nic, URE_PLA_CR, URE_MCU_TYPE_PLA, URE_CR_RST))
    return false;
  for (i = 0; i < 1000; i++) {
    cr = 0xffU;
    if (!ure_read_1(nic, URE_PLA_CR, URE_MCU_TYPE_PLA, &cr))
      return false;
    if ((cr & URE_CR_RST) == 0)
      return true;
  }
  return false;
}

bool usb_nic_rtl8153_get_mac(struct usb_nic *nic, uint8_t mac[6]) {
  uint8_t buf[8];

  memset(buf, 0, sizeof(buf));
  if (!ure_read_mem(nic, URE_PLA_IDR, URE_MCU_TYPE_PLA | URE_BYTE_EN_SIX_BYTES,
                    buf, sizeof(buf)))
    return false;
  memcpy(mac, buf, 6);
  return mac[0] != 0 || mac[1] != 0 || mac[2] != 0 || mac[3] != 0 ||
         mac[4] != 0 || mac[5] != 0;
}

bool usb_nic_rtl8153_init(struct usb_nic *nic) {
  uint16_t phystatus = 0;
  uint8_t cr = 0;
  uint32_t rcr;

  /*
   * Minimal init derived from OpenBSD ure_reset()/ure_init() sequence for
   * RTL8153: reset, disable RX aggregation for raw frames, program RCR with
   * no promiscuous mode, set max frame size, enable RX/TX.
   * Hardware validation pending.
   */
  if (!ure_reset(nic)) {
    printk("atto: usb nic rtl8153 reset failed\n");
    return false;
  }

  /* Disable RX aggregation / zero-len to prefer raw Ethernet frames. */
  (void)ure_write_2(nic, URE_USB_USB_CTRL, URE_MCU_TYPE_USB,
                    URE_RX_AGG_DISABLE);

  /* Promiscuous off: accept directed, multicast, broadcast. */
  rcr = URE_RCR_AB | URE_RCR_AM | URE_RCR_APM;
  if (!ure_write_4(nic, URE_PLA_RCR, URE_MCU_TYPE_PLA, rcr)) {
    printk("atto: usb nic rtl8153 rcr write failed\n");
    return false;
  }

  /* Max RX frame size (1518 + VLAN). */
  (void)ure_write_2(nic, URE_PLA_RMS, URE_MCU_TYPE_PLA, 1522);

  /* Clear tally (best effort). */
  (void)ure_write_1(nic, URE_PLA_RSTTALLY, URE_MCU_TYPE_PLA, 0x01);

  /* Enable TX/RX. */
  if (!ure_write_1(nic, URE_PLA_CR, URE_MCU_TYPE_PLA, URE_CR_RE | URE_CR_TE)) {
    printk("atto: usb nic rtl8153 cr enable failed\n");
    return false;
  }

  (void)ure_read_1(nic, URE_PLA_CR, URE_MCU_TYPE_PLA, &cr);
  (void)ure_read_2(nic, URE_PLA_PHYSTATUS, URE_MCU_TYPE_PLA, &phystatus);
  printk("atto: usb nic rtl8153 init ok cr=%02x phystatus=%04x\n",
         (unsigned int)cr, (unsigned int)phystatus);
  return true;
}

void usb_nic_rtl8153_diag(struct usb_nic *nic) {
  uint16_t phystatus = 0;
  uint16_t rcr_lo = 0;
  uint8_t cr = 0;
  uint8_t ver[4] = {0};

  (void)ure_read_1(nic, URE_PLA_CR, URE_MCU_TYPE_PLA, &cr);
  (void)ure_read_2(nic, URE_PLA_PHYSTATUS, URE_MCU_TYPE_PLA, &phystatus);
  (void)ure_read_2(nic, URE_PLA_RCR, URE_MCU_TYPE_PLA, &rcr_lo);
  (void)ure_read_mem(nic, URE_PLA_TCR0, URE_MCU_TYPE_PLA, ver, sizeof(ver));
  printk("atto: net diag rtl8153 cr=%02x phystatus=%04x rcr_lo=%04x "
         "tcr0=%02x%02x%02x%02x (hw-unverified)\n",
         (unsigned int)cr, (unsigned int)phystatus, (unsigned int)rcr_lo,
         (unsigned int)ver[3], (unsigned int)ver[2], (unsigned int)ver[1],
         (unsigned int)ver[0]);
}

bool usb_nic_rtl8153_rx_fixup(struct usb_nic *nic, const uint8_t *buf,
                              size_t len, const uint8_t **frame,
                              size_t *frame_len) {
  const struct ure_rxpkt_hdr *hdr;
  uint32_t pktlen;

  (void)nic;
  if (buf == NULL || frame == NULL || frame_len == NULL)
    return false;

  /*
   * When RX aggregation is disabled some chips deliver raw Ethernet frames.
   * If aggregation is still active, frames are prefixed by ure_rxpkt.
   * Detect the header case by validating pktlen.
   */
  if (len >= sizeof(*hdr) + 14) {
    hdr = (const struct ure_rxpkt_hdr *)buf;
    pktlen = hdr->pktlen & 0x7fffU;
    if (pktlen >= 14 && pktlen <= 1518 &&
        (size_t)pktlen + sizeof(*hdr) <= len) {
      *frame = buf + sizeof(*hdr);
      *frame_len = pktlen;
      return true;
    }
  }

  if (len >= 14 && len <= 1518) {
    *frame = buf;
    *frame_len = len;
    return true;
  }
  return false;
}

size_t usb_nic_rtl8153_tx_wrap(struct usb_nic *nic, const uint8_t *frame,
                               size_t len, uint8_t *out, size_t out_max) {
  struct ure_txpkt_hdr *hdr;

  (void)nic;
  if (frame == NULL || out == NULL || len < 14 || len > 1518)
    return 0;
  if (out_max < sizeof(*hdr) + len)
    return 0;

  hdr = (struct ure_txpkt_hdr *)out;
  hdr->pktlen = (uint32_t)len | URE_TXPKT_TX_FS | URE_TXPKT_TX_LS;
  hdr->vlan = 0;
  memcpy(out + sizeof(*hdr), frame, len);
  return sizeof(*hdr) + len;
}
