/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct usb_nic;

typedef bool (*usb_nic_ctrl_fn)(struct usb_nic *nic, uint8_t request_type,
                                uint8_t request, uint16_t value, uint16_t index,
                                void *data, uint16_t length, bool in);

enum usb_nic_chip {
  USB_NIC_CHIP_NONE = 0,
  USB_NIC_CHIP_RTL8153,
  USB_NIC_CHIP_AX88179,
};

struct usb_nic_ops {
  const char *name;
  enum usb_nic_chip chip;
  /* Perform minimal chip init. Returns true on success. */
  bool (*init)(struct usb_nic *nic);
  /* Read MAC address into mac[6]. Returns true on success. */
  bool (*get_mac)(struct usb_nic *nic, uint8_t mac[6]);
  /* Log chip/diagnostic state (best effort). */
  void (*diag)(struct usb_nic *nic);
  /*
   * Unwrap a received USB bulk payload into one Ethernet frame.
   * Returns true if frame and frame_len point to a valid frame inside buf.
   * Default (NULL) means the whole payload is one Ethernet frame.
   */
  bool (*rx_fixup)(struct usb_nic *nic, const uint8_t *buf, size_t len,
                   const uint8_t **frame, size_t *frame_len);
  /*
   * Wrap an Ethernet frame for TX. Returns number of bytes written to out,
   * or 0 on error. NULL means copy frame as-is.
   */
  size_t (*tx_wrap)(struct usb_nic *nic, const uint8_t *frame, size_t len,
                    uint8_t *out, size_t out_max);
};

struct usb_nic {
  void *xfer_ctx;
  usb_nic_ctrl_fn ctrl;
  const struct usb_nic_ops *ops;
  uint16_t vid;
  uint16_t pid;
  uint32_t rx_buf_size;
  uint32_t tx_buf_size;
};

const struct usb_nic_ops *usb_nic_ops_for_vidpid(uint16_t vid, uint16_t pid);
const char *usb_nic_chip_name(enum usb_nic_chip chip);

bool usb_nic_rtl8153_init(struct usb_nic *nic);
bool usb_nic_rtl8153_get_mac(struct usb_nic *nic, uint8_t mac[6]);
void usb_nic_rtl8153_diag(struct usb_nic *nic);
bool usb_nic_rtl8153_rx_fixup(struct usb_nic *nic, const uint8_t *buf,
                              size_t len, const uint8_t **frame,
                              size_t *frame_len);

size_t usb_nic_rtl8153_tx_wrap(struct usb_nic *nic, const uint8_t *frame,
                               size_t len, uint8_t *out, size_t out_max);

bool usb_nic_ax88179_init(struct usb_nic *nic);
bool usb_nic_ax88179_get_mac(struct usb_nic *nic, uint8_t mac[6]);
void usb_nic_ax88179_diag(struct usb_nic *nic);
bool usb_nic_ax88179_rx_fixup(struct usb_nic *nic, const uint8_t *buf,
                              size_t len, const uint8_t **frame,
                              size_t *frame_len);
size_t usb_nic_ax88179_tx_wrap(struct usb_nic *nic, const uint8_t *frame,
                               size_t len, uint8_t *out, size_t out_max);
