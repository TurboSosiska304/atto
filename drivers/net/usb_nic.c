/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "../usb/usb_nic.h"

#include <stddef.h>

static const struct usb_nic_ops ure_ops = {
    .name = "rtl8153",
    .chip = USB_NIC_CHIP_RTL8153,
    .init = usb_nic_rtl8153_init,
    .get_mac = usb_nic_rtl8153_get_mac,
    .diag = usb_nic_rtl8153_diag,
    .rx_fixup = usb_nic_rtl8153_rx_fixup,
    .tx_wrap = usb_nic_rtl8153_tx_wrap,
};

static const struct usb_nic_ops ax88179_ops = {
    .name = "ax88179",
    .chip = USB_NIC_CHIP_AX88179,
    .init = usb_nic_ax88179_init,
    .get_mac = usb_nic_ax88179_get_mac,
    .diag = usb_nic_ax88179_diag,
    .rx_fixup = usb_nic_ax88179_rx_fixup,
    .tx_wrap = usb_nic_ax88179_tx_wrap,
};

const struct usb_nic_ops *usb_nic_ops_for_vidpid(uint16_t vid, uint16_t pid) {
  if (vid == 0x0bda && pid == 0x8153)
    return &ure_ops;
  if (vid == 0x0b95 && pid == 0x1790)
    return &ax88179_ops;
  return NULL;
}

const char *usb_nic_chip_name(enum usb_nic_chip chip) {
  switch (chip) {
  case USB_NIC_CHIP_RTL8153:
    return "rtl8153";
  case USB_NIC_CHIP_AX88179:
    return "ax88179";
  default:
    return "none";
  }
}
