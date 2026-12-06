/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "hid.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define HID_MOD_LSHIFT 0x02U
#define HID_MOD_RSHIFT 0x20U

static bool key_in_report(const uint8_t *report, uint8_t code) {
  size_t i;

  for (i = 2; i < USB_HID_REPORT_SIZE; i++) {
    if (report[i] == code)
      return true;
  }
  return false;
}

static char map_key(uint8_t code, bool shift, bool caps_lock) {
  static const char normal[] = {
      [0x04] = 'a',  [0x05] = 'b',  [0x06] = 'c',  [0x07] = 'd',  [0x08] = 'e',
      [0x09] = 'f',  [0x0a] = 'g',  [0x0b] = 'h',  [0x0c] = 'i',  [0x0d] = 'j',
      [0x0e] = 'k',  [0x0f] = 'l',  [0x10] = 'm',  [0x11] = 'n',  [0x12] = 'o',
      [0x13] = 'p',  [0x14] = 'q',  [0x15] = 'r',  [0x16] = 's',  [0x17] = 't',
      [0x18] = 'u',  [0x19] = 'v',  [0x1a] = 'w',  [0x1b] = 'x',  [0x1c] = 'y',
      [0x1d] = 'z',  [0x1e] = '1',  [0x1f] = '2',  [0x20] = '3',  [0x21] = '4',
      [0x22] = '5',  [0x23] = '6',  [0x24] = '7',  [0x25] = '8',  [0x26] = '9',
      [0x27] = '0',  [0x28] = '\n', [0x29] = 0x1b, [0x2a] = '\b', [0x2b] = '\t',
      [0x2c] = ' ',  [0x2d] = '-',  [0x2e] = '=',  [0x2f] = '[',  [0x30] = ']',
      [0x31] = '\\', [0x33] = ';',  [0x34] = '\'', [0x35] = '`',  [0x36] = ',',
      [0x37] = '.',  [0x38] = '/',
  };
  static const char shifted[] = {
      [0x04] = 'A', [0x05] = 'B',  [0x06] = 'C',  [0x07] = 'D',  [0x08] = 'E',
      [0x09] = 'F', [0x0a] = 'G',  [0x0b] = 'H',  [0x0c] = 'I',  [0x0d] = 'J',
      [0x0e] = 'K', [0x0f] = 'L',  [0x10] = 'M',  [0x11] = 'N',  [0x12] = 'O',
      [0x13] = 'P', [0x14] = 'Q',  [0x15] = 'R',  [0x16] = 'S',  [0x17] = 'T',
      [0x18] = 'U', [0x19] = 'V',  [0x1a] = 'W',  [0x1b] = 'X',  [0x1c] = 'Y',
      [0x1d] = 'Z', [0x1e] = '!',  [0x1f] = '@',  [0x20] = '#',  [0x21] = '$',
      [0x22] = '%', [0x23] = '^',  [0x24] = '&',  [0x25] = '*',  [0x26] = '(',
      [0x27] = ')', [0x28] = '\n', [0x29] = 0x1b, [0x2a] = '\b', [0x2b] = '\t',
      [0x2c] = ' ', [0x2d] = '_',  [0x2e] = '+',  [0x2f] = '{',  [0x30] = '}',
      [0x31] = '|', [0x33] = ':',  [0x34] = '"',  [0x35] = '~',  [0x36] = '<',
      [0x37] = '>', [0x38] = '?',
  };

  if (code >= sizeof(normal))
    return 0;

  if (code >= 0x04 && code <= 0x1d) {
    bool upper = shift ^ caps_lock;

    return upper ? shifted[code] : normal[code];
  }

  return shift ? shifted[code] : normal[code];
}

void usb_hid_keyboard_init(struct usb_hid_keyboard *kbd) {
  size_t i;

  for (i = 0; i < USB_HID_REPORT_SIZE; i++)
    kbd->last_report[i] = 0;
  kbd->caps_lock = false;
}

size_t usb_hid_keyboard_translate(struct usb_hid_keyboard *kbd,
                                  const uint8_t *report, char *out,
                                  size_t out_size) {
  size_t count = 0;
  size_t i;
  bool shift;

  if (report[0] == 0x01)
    return 0;

  shift = (report[0] & (HID_MOD_LSHIFT | HID_MOD_RSHIFT)) != 0;

  for (i = 2; i < USB_HID_REPORT_SIZE; i++) {
    uint8_t code = report[i];
    char ch;

    if (code == 0 || code == 1)
      continue;
    if (key_in_report(kbd->last_report, code))
      continue;
    if (code == 0x39) { /* Caps Lock */
      kbd->caps_lock = !kbd->caps_lock;
      continue;
    }

    ch = map_key(code, shift, kbd->caps_lock);
    if (ch == 0)
      continue;
    if (count < out_size)
      out[count] = ch;
    count++;
  }

  for (i = 0; i < USB_HID_REPORT_SIZE; i++)
    kbd->last_report[i] = report[i];

  return count < out_size ? count : out_size;
}
