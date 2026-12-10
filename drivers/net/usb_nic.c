/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "../usb/usb_nic.h"

#include <stddef.h>

const struct usb_nic_ops *usb_nic_ops_for_vidpid(uint16_t vid, uint16_t pid) {
  (void)vid;
  (void)pid;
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
