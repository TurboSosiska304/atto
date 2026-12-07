/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/console.h>
#include <atto/io.h>
#include <atto/ps2.h>
#include <atto/ps2_mouse.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PS2_DATA_PORT 0x60U
#define PS2_STATUS_PORT 0x64U
#define PS2_CMD_PORT 0x64U

#define PS2_STATUS_OUTPUT_FULL 0x01U
#define PS2_STATUS_INPUT_FULL 0x02U
#define PS2_STATUS_AUX 0x20U

#define PS2_CMD_READ_CONFIG 0x20U
#define PS2_CMD_WRITE_CONFIG 0x60U
#define PS2_CMD_DISABLE_PORT2 0xA7U
#define PS2_CMD_ENABLE_PORT1 0xAEU
#define PS2_CMD_DISABLE_PORT1 0xADU
#define PS2_CMD_SELF_TEST 0xAAU

#define PS2_CFG_IRQ_PORT1 0x01U
#define PS2_CFG_IRQ_PORT2 0x02U
#define PS2_CFG_TRANSLATION 0x40U

#define PS2_KBD_ENABLE_SCANNING 0xF4U
#define PS2_KBD_ACK 0xFAU

#define PS2_TIMEOUT 100000U

static bool ps2_present;
static bool ps2_extended;
static bool ps2_left_shift;
static bool ps2_right_shift;
static bool ps2_caps_lock;

static bool ps2_wait_input_empty(void) {
  uint32_t spins = PS2_TIMEOUT;

  while (((inb(PS2_STATUS_PORT) & PS2_STATUS_INPUT_FULL) != 0U) && spins != 0U)
    spins--;
  return spins != 0U;
}

static bool ps2_wait_output_full(void) {
  uint32_t spins = PS2_TIMEOUT;

  while (((inb(PS2_STATUS_PORT) & PS2_STATUS_OUTPUT_FULL) == 0U) && spins != 0U)
    spins--;
  return spins != 0U;
}

static bool ps2_write_cmd(uint8_t cmd) {
  if (!ps2_wait_input_empty())
    return false;
  outb(PS2_CMD_PORT, cmd);
  return true;
}

static bool ps2_write_data(uint8_t data) {
  if (!ps2_wait_input_empty())
    return false;
  outb(PS2_DATA_PORT, data);
  return true;
}

static bool ps2_read_data(uint8_t *value) {
  if (!ps2_wait_output_full())
    return false;
  *value = inb(PS2_DATA_PORT);
  return true;
}

static void ps2_flush_output(void) {
  uint32_t count = 0;

  while (((inb(PS2_STATUS_PORT) & PS2_STATUS_OUTPUT_FULL) != 0U) &&
         count < 1024U) {
    (void)inb(PS2_DATA_PORT);
    count++;
  }
}

static bool ps2_send_kbd(uint8_t cmd) {
  uint8_t ack = 0;

  if (!ps2_write_data(cmd))
    return false;
  if (!ps2_read_data(&ack))
    return false;
  return ack == PS2_KBD_ACK;
}

static char ps2_map_key(uint8_t scancode, bool shift) {
  static const char normal[128] = {
      [0x02] = '1', [0x03] = '2',  [0x04] = '3',  [0x05] = '4',  [0x06] = '5',
      [0x07] = '6', [0x08] = '7',  [0x09] = '8',  [0x0A] = '9',  [0x0B] = '0',
      [0x0C] = '-', [0x0D] = '=',  [0x0E] = '\b', [0x0F] = '\t', [0x10] = 'q',
      [0x11] = 'w', [0x12] = 'e',  [0x13] = 'r',  [0x14] = 't',  [0x15] = 'y',
      [0x16] = 'u', [0x17] = 'i',  [0x18] = 'o',  [0x19] = 'p',  [0x1A] = '[',
      [0x1B] = ']', [0x1C] = '\n', [0x1E] = 'a',  [0x1F] = 's',  [0x20] = 'd',
      [0x21] = 'f', [0x22] = 'g',  [0x23] = 'h',  [0x24] = 'j',  [0x25] = 'k',
      [0x26] = 'l', [0x27] = ';',  [0x28] = '\'', [0x29] = '`',  [0x2B] = '\\',
      [0x2C] = 'z', [0x2D] = 'x',  [0x2E] = 'c',  [0x2F] = 'v',  [0x30] = 'b',
      [0x31] = 'n', [0x32] = 'm',  [0x33] = ',',  [0x34] = '.',  [0x35] = '/',
      [0x39] = ' ',
  };
  static const char shifted_map[128] = {
      [0x02] = '!', [0x03] = '@',  [0x04] = '#',  [0x05] = '$',  [0x06] = '%',
      [0x07] = '^', [0x08] = '&',  [0x09] = '*',  [0x0A] = '(',  [0x0B] = ')',
      [0x0C] = '_', [0x0D] = '+',  [0x0E] = '\b', [0x0F] = '\t', [0x10] = 'Q',
      [0x11] = 'W', [0x12] = 'E',  [0x13] = 'R',  [0x14] = 'T',  [0x15] = 'Y',
      [0x16] = 'U', [0x17] = 'I',  [0x18] = 'O',  [0x19] = 'P',  [0x1A] = '{',
      [0x1B] = '}', [0x1C] = '\n', [0x1E] = 'A',  [0x1F] = 'S',  [0x20] = 'D',
      [0x21] = 'F', [0x22] = 'G',  [0x23] = 'H',  [0x24] = 'J',  [0x25] = 'K',
      [0x26] = 'L', [0x27] = ':',  [0x28] = '"',  [0x29] = '~',  [0x2B] = '|',
      [0x2C] = 'Z', [0x2D] = 'X',  [0x2E] = 'C',  [0x2F] = 'V',  [0x30] = 'B',
      [0x31] = 'N', [0x32] = 'M',  [0x33] = '<',  [0x34] = '>',  [0x35] = '?',
      [0x39] = ' ',
  };

  if (scancode >= 128U)
    return 0;
  return shift ? shifted_map[scancode] : normal[scancode];
}

static bool ps2_is_letter(uint8_t scancode) {
  return (scancode >= 0x10U && scancode <= 0x19U) ||
         (scancode >= 0x1EU && scancode <= 0x26U) ||
         (scancode >= 0x2CU && scancode <= 0x32U);
}

static void ps2_handle_scancode(uint8_t scancode) {
  bool release = (scancode & 0x80U) != 0U;
  uint8_t code = (uint8_t)(scancode & 0x7FU);
  bool shift;
  bool use_shift;
  char ch;

  if (ps2_extended) {
    ps2_extended = false;
    /* Ignore extended keys (arrows, keypad etc.) for now. */
    (void)release;
    (void)code;
    return;
  }

  if (code == 0x2AU) {
    ps2_left_shift = !release;
    return;
  }
  if (code == 0x36U) {
    ps2_right_shift = !release;
    return;
  }
  if (code == 0x3AU) {
    if (!release)
      ps2_caps_lock = !ps2_caps_lock;
    return;
  }

  if (release)
    return;

  shift = ps2_left_shift || ps2_right_shift;
  use_shift = shift;
  if (ps2_is_letter(code))
    use_shift = shift ^ ps2_caps_lock;

  ch = ps2_map_key(code, use_shift);
  if (ch != 0)
    console_inject_char(ch);
}

void ps2_init(void) {
  uint8_t status;
  uint8_t config;
  uint8_t response;

  ps2_present = false;
  ps2_extended = false;
  ps2_left_shift = false;
  ps2_right_shift = false;
  ps2_caps_lock = false;

  status = inb(PS2_STATUS_PORT);
  if (status == 0xFFU)
    return;

  (void)ps2_write_cmd(PS2_CMD_DISABLE_PORT1);
  (void)ps2_write_cmd(PS2_CMD_DISABLE_PORT2);
  ps2_flush_output();

  if (!ps2_write_cmd(PS2_CMD_READ_CONFIG))
    return;
  if (!ps2_read_data(&config))
    config = PS2_CFG_TRANSLATION;

  config &= (uint8_t)~(PS2_CFG_IRQ_PORT1 | PS2_CFG_IRQ_PORT2);
  /* Keep translation enabled when present so QEMU's set 1 scancodes work. */
  config |= PS2_CFG_TRANSLATION;

  if (!ps2_write_cmd(PS2_CMD_WRITE_CONFIG))
    return;
  if (!ps2_write_data(config))
    return;

  if (ps2_write_cmd(PS2_CMD_SELF_TEST) && ps2_read_data(&response)) {
    if (response != 0x55U) {
      /* Self-test failed; continue best-effort on common emulators. */
    }
    /* Self-test may reset the controller config on some hardware. */
    (void)ps2_write_cmd(PS2_CMD_WRITE_CONFIG);
    (void)ps2_write_data(config);
  }

  if (!ps2_write_cmd(PS2_CMD_ENABLE_PORT1))
    return;

  /* Enable scanning; tolerate missing ACK so boot is not blocked. */
  (void)ps2_send_kbd(PS2_KBD_ENABLE_SCANNING);

  ps2_present = true;
}

void ps2_poll(void) {
  uint32_t budget = 64;

  if (!ps2_present)
    return;

  while (budget-- != 0U) {
    uint8_t status = inb(PS2_STATUS_PORT);
    uint8_t data;

    if ((status & PS2_STATUS_OUTPUT_FULL) == 0U)
      break;

    data = inb(PS2_DATA_PORT);

    if ((status & PS2_STATUS_AUX) != 0U) {
      ps2_mouse_handle_byte(data);
      continue;
    }

    if (data == 0xFAU || data == 0xFEU)
      continue;

    if (data == 0xE0U) {
      ps2_extended = true;
      continue;
    }

    ps2_handle_scancode(data);
  }
}
