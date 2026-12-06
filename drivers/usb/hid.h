/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define USB_HID_REPORT_SIZE 8

struct usb_hid_keyboard {
  uint8_t last_report[USB_HID_REPORT_SIZE];
  bool caps_lock;
};

/** Initialize keyboard state. */
void usb_hid_keyboard_init(struct usb_hid_keyboard *kbd);

/**
 * Convert a boot-keyboard report to ASCII characters.
 *
 * Only newly pressed keys are emitted. Modifier-only changes produce no
 * characters. Returns the number of bytes written to out.
 */
size_t usb_hid_keyboard_translate(struct usb_hid_keyboard *kbd,
                                  const uint8_t *report, char *out,
                                  size_t out_size);
