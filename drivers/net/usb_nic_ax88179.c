/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

/*
 * Minimal AX88179 (ASIX USB3 Ethernet, "axen") bring-up for atto.
 *
 * Register names/values and control-transfer semantics are taken from
 * OpenBSD's sys/dev/usb/if_axenreg.h and sys/dev/usb/if_axen.c (ISC;
 * see drivers/third_party/openbsd-axen/). No register values were invented.
 *
 * This is a hardware-unverified minimal port: promiscuous off, checksum
 * offload off.
 */

#include <atto/printk.h>
#include <atto/string.h>

#include "../usb/usb_nic.h"

/* From OpenBSD if_axenreg.h (ISC). */
#define AXEN_CMD_LEN(x) (((x) & 0xF000) >> 12)
#define AXEN_CMD_DIR(x) (((x) & 0x0F00) >> 8)
#define AXEN_CMD_CMD(x) ((x) & 0x00FF)

#define AXEN_CMD_MAC_READ 0x1001
#define AXEN_CMD_MAC_WRITE 0x1101
#define AXEN_CMD_MAC_READ2 0x2001
#define AXEN_CMD_MAC_WRITE2 0x2101
#define AXEN_CMD_MAC_SET_RXSR 0x5101
#define AXEN_CMD_MAC_READ_ETHER 0x6001
#define AXEN_CMD_MAC_WRITE_ETHER 0x6101

#define AXEN_USB_UPLINK 0x02
#define AXEN_USB_FS 0x01
#define AXEN_USB_HS 0x02
#define AXEN_USB_SS 0x04

#define AXEN_PHYCLK 0x33
#define AXEN_PHYCLK_BCS 0x01
#define AXEN_PHYCLK_ACS 0x02
#define AXEN_PHYCLK_ULR 0x08

#define AXEN_RX_COE 0x34
#define AXEN_TX_COE 0x35
#define AXEN_RXCOE_OFF 0x00
#define AXEN_TXCOE_OFF 0x00

#define AXEN_PAUSE_HIGH_WATERMARK 0x54
#define AXEN_PAUSE_LOW_WATERMARK 0x55

#define AXEN_MAC_RXCTL 0x0b
#define AXEN_RXCTL_PROMISC 0x0001
#define AXEN_RXCTL_ACPT_ALL_MCAST 0x0002
#define AXEN_RXCTL_AUTOB 0x0008
#define AXEN_RXCTL_ACPT_BCAST 0x0010
#define AXEN_RXCTL_ACPT_PHY_MCAST 0x0020
#define AXEN_RXCTL_START 0x0080
#define AXEN_RXCTL_DROPCRCERR 0x0100
#define AXEN_RXCTL_IPE 0x0200

#define AXEN_MEDIUM_STATUS 0x22
#define AXEN_MEDIUM_GIGA 0x0001
#define AXEN_MEDIUM_FDX 0x0002
#define AXEN_MEDIUM_ALWAYS_ONE 0x0004
#define AXEN_MEDIUM_EN_125MHZ 0x0008
#define AXEN_MEDIUM_RXFLOW_CTRL_EN 0x0010
#define AXEN_MEDIUM_TXFLOW_CTRL_EN 0x0020
#define AXEN_MEDIUM_RECV_EN 0x0100

#define AXEN_PHYPWR_RSTCTL 0x26
#define AXEN_PHYPWR_RSTCTL_IPRL 0x0020

#define AXEN_MONITOR_MODE 0x24
#define AXEN_MONITOR_NONE 0x00
#define AXEN_MONITOR_RWMP 0x04
#define AXEN_MONITOR_PMEPOL 0x20
#define AXEN_MONITOR_PMETYPE 0x40

#define AXEN_RX_BULKIN_QCTRL 0x2e
#define AXEN_CMD_MAC_NODE_ID 0x10

#define AXEN_BUFSZ_LS 8
#define AXEN_BUFSZ_HS 16
#define AXEN_BUFSZ_SS 24

struct axen_qctrl {
  uint8_t ctrl;
  uint8_t timer_low;
  uint8_t timer_high;
  uint8_t bufsize;
  uint8_t ifg;
} __attribute__((packed));

static bool axen_cmd(struct usb_nic *nic, uint16_t cmd, uint16_t index,
                     uint16_t val, void *buf) {
  uint8_t req_type;
  uint16_t len = (uint16_t)AXEN_CMD_LEN(cmd);

  if (AXEN_CMD_DIR(cmd) != 0)
    req_type = 0x40; /* UT_WRITE_VENDOR_DEVICE */
  else
    req_type = 0xc0; /* UT_READ_VENDOR_DEVICE */
  return nic->ctrl(nic, req_type, (uint8_t)AXEN_CMD_CMD(cmd), val, index, buf,
                   len, AXEN_CMD_DIR(cmd) == 0);
}

static bool axen_read_1(struct usb_nic *nic, uint16_t cmd, uint16_t index,
                        uint16_t val, uint8_t *out) {
  uint8_t tmp = 0;

  if (!axen_cmd(nic, cmd, index, val, &tmp))
    return false;
  *out = tmp;
  return true;
}

static bool axen_write_1(struct usb_nic *nic, uint16_t cmd, uint16_t index,
                         uint16_t val, uint8_t v) {
  return axen_cmd(nic, cmd, index, val, &v);
}

static bool axen_read_2(struct usb_nic *nic, uint16_t cmd, uint16_t index,
                        uint16_t val, uint16_t *out) {
  uint8_t tmp[2] = {0};

  if (!axen_cmd(nic, cmd, index, val, tmp))
    return false;
  *out = (uint16_t)tmp[0] | ((uint16_t)tmp[1] << 8);
  return true;
}

static bool axen_write_2(struct usb_nic *nic, uint16_t cmd, uint16_t index,
                         uint16_t val, uint16_t v) {
  uint8_t tmp[2];

  tmp[0] = (uint8_t)(v & 0xffU);
  tmp[1] = (uint8_t)((v >> 8) & 0xffU);
  return axen_cmd(nic, cmd, index, val, tmp);
}

bool usb_nic_ax88179_get_mac(struct usb_nic *nic, uint8_t mac[6]) {
  memset(mac, 0, 6);
  if (!axen_cmd(nic, AXEN_CMD_MAC_READ_ETHER, AXEN_CMD_MAC_NODE_ID, 0, mac))
    return false;
  return mac[0] != 0 || mac[1] != 0 || mac[2] != 0 || mac[3] != 0 ||
         mac[4] != 0 || mac[5] != 0;
}

bool usb_nic_ax88179_init(struct usb_nic *nic) {
  uint8_t val = 0;
  uint16_t wval = 0;
  struct axen_qctrl qctrl;

  /*
   * Minimal init derived from OpenBSD axen_ax88179_init().
   * Checksum offload disabled; promiscuous off. Hardware validation pending.
   */

  /* Power up ethernet PHY. */
  (void)axen_write_2(nic, AXEN_CMD_MAC_WRITE2, AXEN_PHYPWR_RSTCTL, 0, 0);
  (void)axen_write_2(nic, AXEN_CMD_MAC_WRITE2, AXEN_PHYPWR_RSTCTL, 0,
                     AXEN_PHYPWR_RSTCTL_IPRL);

  /* Set clock mode. */
  val = (uint8_t)(AXEN_PHYCLK_ACS | AXEN_PHYCLK_BCS);
  (void)axen_write_1(nic, AXEN_CMD_MAC_WRITE, AXEN_PHYCLK, 0, val);

  /* Disable monitor mode. */
  (void)axen_write_1(nic, AXEN_CMD_MAC_WRITE, AXEN_MONITOR_MODE, 0,
                     AXEN_MONITOR_NONE);

  /* Bulkin queue setting based on uplink speed. */
  memset(&qctrl, 0, sizeof(qctrl));
  if (!axen_read_1(nic, AXEN_CMD_MAC_READ, AXEN_USB_UPLINK, 0, &val))
    val = AXEN_USB_HS;
  switch (val) {
  case AXEN_USB_FS:
    qctrl.ctrl = 0x07;
    qctrl.timer_low = 0xcc;
    qctrl.timer_high = 0x4c;
    qctrl.bufsize = (uint8_t)(AXEN_BUFSZ_LS - 1);
    qctrl.ifg = 0x08;
    break;
  case AXEN_USB_SS:
    qctrl.ctrl = 0x07;
    qctrl.timer_low = 0x4f;
    qctrl.timer_high = 0x00;
    qctrl.bufsize = (uint8_t)(AXEN_BUFSZ_SS - 1);
    qctrl.ifg = 0xff;
    break;
  case AXEN_USB_HS:
  default:
    qctrl.ctrl = 0x07;
    qctrl.timer_low = 0x02;
    qctrl.timer_high = 0xa0;
    qctrl.bufsize = (uint8_t)(AXEN_BUFSZ_HS - 1);
    qctrl.ifg = 0xff;
    break;
  }
  (void)axen_cmd(nic, AXEN_CMD_MAC_SET_RXSR, AXEN_RX_BULKIN_QCTRL, 0, &qctrl);

  /* Pause watermarks (values from OpenBSD axen_ax88179_init). */
  (void)axen_write_1(nic, AXEN_CMD_MAC_WRITE, AXEN_PAUSE_LOW_WATERMARK, 0,
                     0x34);
  (void)axen_write_1(nic, AXEN_CMD_MAC_WRITE, AXEN_PAUSE_HIGH_WATERMARK, 0,
                     0x52);

  /* Disable checksum offload (task requirement). */
  (void)axen_write_1(nic, AXEN_CMD_MAC_WRITE, AXEN_RX_COE, 0, AXEN_RXCOE_OFF);
  (void)axen_write_1(nic, AXEN_CMD_MAC_WRITE, AXEN_TX_COE, 0, AXEN_TXCOE_OFF);

  /*
   * RX control: start, drop CRC errors, accept broadcast and multicast.
   * Promiscuous off (no AXEN_RXCTL_PROMISC).
   */
  wval = (uint16_t)(AXEN_RXCTL_START | AXEN_RXCTL_DROPCRCERR | AXEN_RXCTL_IPE |
                    AXEN_RXCTL_AUTOB | AXEN_RXCTL_ACPT_BCAST |
                    AXEN_RXCTL_ACPT_PHY_MCAST | AXEN_RXCTL_ACPT_ALL_MCAST);
  if (!axen_write_2(nic, AXEN_CMD_MAC_WRITE2, AXEN_MAC_RXCTL, 0, wval)) {
    printk("atto: usb nic ax88179 rxctl write failed\n");
    return false;
  }

  /* Monitor mode (OpenBSD values). */
  val =
      (uint8_t)(AXEN_MONITOR_PMETYPE | AXEN_MONITOR_PMEPOL | AXEN_MONITOR_RWMP);
  (void)axen_write_1(nic, AXEN_CMD_MAC_WRITE, AXEN_MONITOR_MODE, 0, val);

  /* Medium status. */
  wval = (uint16_t)(AXEN_MEDIUM_GIGA | AXEN_MEDIUM_FDX |
                    AXEN_MEDIUM_ALWAYS_ONE | AXEN_MEDIUM_RXFLOW_CTRL_EN |
                    AXEN_MEDIUM_TXFLOW_CTRL_EN | AXEN_MEDIUM_RECV_EN);
  (void)axen_write_2(nic, AXEN_CMD_MAC_WRITE2, AXEN_MEDIUM_STATUS, 0, wval);

  printk("atto: usb nic ax88179 init ok uplink=%u (hw-unverified)\n",
         (unsigned int)val);
  return true;
}

void usb_nic_ax88179_diag(struct usb_nic *nic) {
  uint16_t rxctl = 0;
  uint16_t medium = 0;
  uint8_t uplink = 0;

  (void)axen_read_1(nic, AXEN_CMD_MAC_READ, AXEN_USB_UPLINK, 0, &uplink);
  (void)axen_read_2(nic, AXEN_CMD_MAC_READ2, AXEN_MAC_RXCTL, 0, &rxctl);
  (void)axen_read_2(nic, AXEN_CMD_MAC_WRITE2, AXEN_MEDIUM_STATUS, 0, &medium);
  printk("atto: net diag ax88179 uplink=%u rxctl=%04x medium=%04x "
         "(hw-unverified)\n",
         (unsigned int)uplink, (unsigned int)rxctl, (unsigned int)medium);
}

bool usb_nic_ax88179_rx_fixup(struct usb_nic *nic, const uint8_t *buf,
                              size_t len, const uint8_t **frame,
                              size_t *frame_len) {
  const uint8_t *p;
  uint32_t rx_hdr;
  uint16_t hdr_offset;
  uint16_t pkt_count;
  uint32_t pkt_hdr;
  size_t pkt_len;
  size_t padlen = 2 + 4; /* pseudo header + trailer padding for AX88179 */

  (void)nic;
  if (buf == NULL || frame == NULL || frame_len == NULL || len < 4)
    return false;

  /*
   * AX88179 RX layout (OpenBSD axen_rxeof): packets followed by per-packet
   * headers followed by a final 4-byte rx_hdr. We return the first valid
   * frame only (minimal single-packet path).
   */
  rx_hdr = (uint32_t)buf[len - 4] | ((uint32_t)buf[len - 3] << 8) |
           ((uint32_t)buf[len - 2] << 16) | ((uint32_t)buf[len - 1] << 24);
  hdr_offset = (uint16_t)(rx_hdr >> 16);
  pkt_count = (uint16_t)(rx_hdr & 0xffffU);
  if (pkt_count == 0 || hdr_offset >= len)
    return false;
  if ((size_t)hdr_offset + 4 > len - 4)
    return false;

  pkt_hdr = (uint32_t)buf[hdr_offset] | ((uint32_t)buf[hdr_offset + 1] << 8) |
            ((uint32_t)buf[hdr_offset + 2] << 16) |
            ((uint32_t)buf[hdr_offset + 3] << 24);
  pkt_len = (pkt_hdr >> 16) & 0x1fffU;
  if (pkt_len < 2 + 14)
    return false;
  if (pkt_len > len)
    return false;
  p = buf;
  if (p[0] != 0xee || p[1] != 0xee) {
    /* Some firmware/configs may deliver raw frames; accept raw as fallback. */
    if (len >= 14 && len <= 1518) {
      *frame = buf;
      *frame_len = len;
      return true;
    }
    return false;
  }
  if (pkt_len <= padlen)
    return false;
  *frame = p + 2;
  *frame_len = pkt_len - padlen;
  if (*frame_len < 14 || *frame_len > 1518)
    return false;
  return true;
}

size_t usb_nic_ax88179_tx_wrap(struct usb_nic *nic, const uint8_t *frame,
                               size_t len, uint8_t *out, size_t out_max) {
  uint32_t plen;

  (void)nic;
  if (frame == NULL || out == NULL || len < 14 || len > 1518)
    return 0;
  if (out_max < 8 + len)
    return 0;
  plen = (uint32_t)len;
  /* AX88179 TX header: pkt_len (LE32) + gso (LE32, 0). */
  out[0] = (uint8_t)(plen & 0xffU);
  out[1] = (uint8_t)((plen >> 8) & 0xffU);
  out[2] = (uint8_t)((plen >> 16) & 0xffU);
  out[3] = (uint8_t)((plen >> 24) & 0xffU);
  out[4] = 0;
  out[5] = 0;
  out[6] = 0;
  out[7] = 0;
  memcpy(out + 8, frame, len);
  return 8 + len;
}
