/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/console.h>
#include <atto/io.h>
#include <atto/ioapic.h>
#include <atto/irq.h>
#include <atto/printk.h>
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
static bool ps2_break;
static bool ps2_e1;
static uint8_t ps2_e1_bytes;
static bool ps2_left_shift;
static bool ps2_right_shift;
static bool ps2_left_ctrl;
static bool ps2_right_ctrl;
static bool ps2_left_alt;
static bool ps2_right_alt;
static bool ps2_caps_lock;
static bool ps2_set2;
static bool ps2_first_scancode_logged;
static int ps2_irq1_vector = -1;
static int ps2_irq12_vector = -1;
static volatile bool ps2_irq_mode;
static volatile uint32_t ps2_irq1_count;
static volatile uint32_t ps2_irq12_count;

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

static char ps2_map_set1(uint8_t scancode, bool shift) {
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

static char ps2_map_set2(uint8_t scancode, bool shift) {
  static const char normal[128] = {
      [0x0D] = '\t', [0x0E] = '`',  [0x15] = 'q',  [0x16] = '1', [0x1A] = 'z',
      [0x1B] = 's',  [0x1C] = 'a',  [0x1D] = 'w',  [0x1E] = '2', [0x21] = 'c',
      [0x22] = 'x',  [0x23] = 'd',  [0x24] = 'e',  [0x25] = '4', [0x26] = '3',
      [0x29] = ' ',  [0x2A] = 'v',  [0x2B] = 'f',  [0x2C] = 't', [0x2D] = 'r',
      [0x2E] = '5',  [0x31] = 'n',  [0x32] = 'b',  [0x33] = 'h', [0x34] = 'g',
      [0x35] = 'y',  [0x36] = '6',  [0x3A] = 'm',  [0x3B] = 'j', [0x3C] = 'u',
      [0x3D] = '7',  [0x3E] = '8',  [0x41] = ',',  [0x42] = 'k', [0x43] = 'i',
      [0x44] = 'o',  [0x45] = '0',  [0x46] = '9',  [0x49] = '.', [0x4A] = '/',
      [0x4B] = 'l',  [0x4C] = ';',  [0x4D] = 'p',  [0x4E] = '-', [0x52] = '\'',
      [0x54] = '[',  [0x55] = '=',  [0x5A] = '\n', [0x5B] = ']', [0x5D] = '\\',
      [0x66] = '\b', [0x76] = 0x1b,
  };
  static const char shifted_map[128] = {
      [0x0D] = '\t', [0x0E] = '~',  [0x15] = 'Q',  [0x16] = '!', [0x1A] = 'Z',
      [0x1B] = 'S',  [0x1C] = 'A',  [0x1D] = 'W',  [0x1E] = '@', [0x21] = 'C',
      [0x22] = 'X',  [0x23] = 'D',  [0x24] = 'E',  [0x25] = '$', [0x26] = '#',
      [0x29] = ' ',  [0x2A] = 'V',  [0x2B] = 'F',  [0x2C] = 'T', [0x2D] = 'R',
      [0x2E] = '%',  [0x31] = 'N',  [0x32] = 'B',  [0x33] = 'H', [0x34] = 'G',
      [0x35] = 'Y',  [0x36] = '^',  [0x3A] = 'M',  [0x3B] = 'J', [0x3C] = 'U',
      [0x3D] = '&',  [0x3E] = '*',  [0x41] = '<',  [0x42] = 'K', [0x43] = 'I',
      [0x44] = 'O',  [0x45] = ')',  [0x46] = '(',  [0x49] = '>', [0x4A] = '?',
      [0x4B] = 'L',  [0x4C] = ':',  [0x4D] = 'P',  [0x4E] = '_', [0x52] = '"',
      [0x54] = '{',  [0x55] = '+',  [0x5A] = '\n', [0x5B] = '}', [0x5D] = '|',
      [0x66] = '\b', [0x76] = 0x1b,
  };

  if (scancode >= 128U)
    return 0;
  return shift ? shifted_map[scancode] : normal[scancode];
}

static bool ps2_is_letter_set2(uint8_t scancode) {
  switch (scancode) {
  case 0x15U: /* Q */
  case 0x1DU: /* W */
  case 0x24U: /* E */
  case 0x2DU: /* R */
  case 0x2CU: /* T */
  case 0x35U: /* Y */
  case 0x3CU: /* U */
  case 0x43U: /* I */
  case 0x44U: /* O */
  case 0x4DU: /* P */
  case 0x1CU: /* A */
  case 0x1BU: /* S */
  case 0x23U: /* D */
  case 0x2BU: /* F */
  case 0x34U: /* G */
  case 0x33U: /* H */
  case 0x3BU: /* J */
  case 0x42U: /* K */
  case 0x4BU: /* L */
  case 0x1AU: /* Z */
  case 0x22U: /* X */
  case 0x21U: /* C */
  case 0x2AU: /* V */
  case 0x32U: /* B */
  case 0x31U: /* N */
  case 0x3AU: /* M */
    return true;
  default:
    return false;
  }
}

static void ps2_emit_char(char ch) {
  if (ch != 0)
    console_inject_char(ch);
}

static void ps2_handle_set1(uint8_t scancode) {
  bool release;
  uint8_t code;
  bool shift;
  bool use_shift;
  char ch;

  if (ps2_extended) {
    ps2_extended = false;
    /* Fake shifts for PrintScreen / Pause prefix bytes. */
    if (scancode == 0x2AU || scancode == 0xAAU || scancode == 0x36U ||
        scancode == 0xB6U)
      return;
    release = (scancode & 0x80U) != 0U;
    code = (uint8_t)(scancode & 0x7FU);
    if (code == 0x1DU) { /* Right Ctrl */
      ps2_right_ctrl = !release;
      return;
    }
    if (code == 0x38U) { /* Right Alt */
      ps2_right_alt = !release;
      return;
    }
    if (release)
      return;
    /* Keypad Enter and a few extended keys map to normal chars. */
    if (code == 0x1CU) {
      console_inject_char('\n');
      return;
    }
    if (code == 0x35U) {
      console_inject_char('/');
      return;
    }
    /* Ignore arrows, insert/delete/home/end/pgup/pgdn etc. cleanly. */
    return;
  }

  release = (scancode & 0x80U) != 0U;
  code = (uint8_t)(scancode & 0x7FU);

  if (code == 0x2AU) {
    ps2_left_shift = !release;
    return;
  }
  if (code == 0x36U) {
    ps2_right_shift = !release;
    return;
  }
  if (code == 0x1DU) {
    ps2_left_ctrl = !release;
    return;
  }
  if (code == 0x38U) {
    ps2_left_alt = !release;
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
  ch = ps2_map_set1(code, use_shift);
  if (ch != 0) {
    if ((ps2_left_ctrl || ps2_right_ctrl) && !ps2_left_alt && !ps2_right_alt) {
      char base = ch;

      if (base >= 'A' && base <= 'Z')
        base = (char)(base - 'A' + 'a');
      if (base >= 'a' && base <= 'z') {
        ps2_emit_char((char)(base - 'a' + 1));
        return;
      }
    }
    /* Alt combinations are ignored for now (no line discipline). */
    if (ps2_left_ctrl || ps2_right_ctrl || ps2_left_alt || ps2_right_alt)
      return;
    ps2_emit_char(ch);
  }
}

static void ps2_handle_set2(uint8_t scancode) {
  bool release = ps2_break;
  bool shift;
  bool use_shift;
  char ch;

  ps2_break = false;

  if (ps2_extended) {
    ps2_extended = false;
    /* Fake shifts and extended keys: ignore cleanly. */
    if (scancode == 0x12U || scancode == 0x59U)
      return;
    if (scancode == 0x14U) { /* Right Ctrl */
      ps2_right_ctrl = !release;
      return;
    }
    if (scancode == 0x11U) { /* Right Alt */
      ps2_right_alt = !release;
      return;
    }
    if (release)
      return;
    if (scancode == 0x5AU) { /* Keypad Enter */
      console_inject_char('\n');
      return;
    }
    if (scancode == 0x4AU) { /* Keypad / */
      console_inject_char('/');
      return;
    }
    return;
  }

  if (scancode == 0x12U) {
    ps2_left_shift = !release;
    return;
  }
  if (scancode == 0x59U) {
    ps2_right_shift = !release;
    return;
  }
  if (scancode == 0x14U) {
    ps2_left_ctrl = !release;
    return;
  }
  if (scancode == 0x11U) {
    ps2_left_alt = !release;
    return;
  }
  if (scancode == 0x58U) {
    if (!release)
      ps2_caps_lock = !ps2_caps_lock;
    return;
  }

  if (release)
    return;

  shift = ps2_left_shift || ps2_right_shift;
  use_shift = shift;
  if (ps2_is_letter_set2(scancode))
    use_shift = shift ^ ps2_caps_lock;
  ch = ps2_map_set2(scancode, use_shift);
  if (ch != 0) {
    if ((ps2_left_ctrl || ps2_right_ctrl) && !ps2_left_alt && !ps2_right_alt) {
      char base = ch;

      if (base >= 'A' && base <= 'Z')
        base = (char)(base - 'A' + 'a');
      if (base >= 'a' && base <= 'z') {
        ps2_emit_char((char)(base - 'a' + 1));
        return;
      }
    }
    if (ps2_left_ctrl || ps2_right_ctrl || ps2_left_alt || ps2_right_alt)
      return;
    ps2_emit_char(ch);
  }
}

static void ps2_handle_scancode(uint8_t scancode) {
  if (!ps2_first_scancode_logged) {
    printk("atto: ps2 kbd first scancode=0x%x\n", (unsigned int)scancode);
    ps2_first_scancode_logged = true;
  }

  if (scancode == 0xE1U) {
    ps2_e1 = true;
    ps2_e1_bytes = 1;
    return;
  }
  if (ps2_e1) {
    ps2_e1_bytes++;
    /* Pause is E1 1D 45 E1 9D C5 (6 bytes total). Ignore. */
    if (ps2_e1_bytes >= 6U) {
      ps2_e1 = false;
      ps2_e1_bytes = 0;
    }
    return;
  }

  if (scancode == 0xE0U) {
    ps2_extended = true;
    return;
  }

  if (ps2_set2) {
    if (scancode == 0xF0U) {
      ps2_break = true;
      return;
    }
    if (scancode == 0xFAU || scancode == 0xFEU || scancode == 0xAAU)
      return;
    ps2_handle_set2(scancode);
    return;
  }

  if (scancode == 0xFAU || scancode == 0xFEU)
    return;

  /* 0xF0 in a set-1/translated stream indicates untranslated set 2. */
  if (scancode == 0xF0U) {
    ps2_set2 = true;
    ps2_break = true;
    return;
  }

  ps2_handle_set1(scancode);
}

static void ps2_drain_output(void) {
  uint32_t budget = 128U;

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

    ps2_handle_scancode(data);
  }
}

static void ps2_irq1_handler(void *context) {
  uint32_t count;

  (void)context;
  count = __atomic_fetch_add(&ps2_irq1_count, 1, __ATOMIC_RELAXED) + 1U;
  if (count == 1U)
    printk("atto: ps2 irq1 first count=1\n");
  ps2_drain_output();
}

static void ps2_irq12_handler(void *context) {
  uint32_t count;

  (void)context;
  count = __atomic_fetch_add(&ps2_irq12_count, 1, __ATOMIC_RELAXED) + 1U;
  if (count == 1U)
    printk("atto: ps2 irq12 first count=1\n");
  ps2_drain_output();
}

void ps2_init(void) {
  uint8_t status;
  uint8_t config;
  uint8_t response;

  ps2_present = false;
  ps2_extended = false;
  ps2_break = false;
  ps2_e1 = false;
  ps2_e1_bytes = 0;
  ps2_left_shift = false;
  ps2_right_shift = false;
  ps2_left_ctrl = false;
  ps2_right_ctrl = false;
  ps2_left_alt = false;
  ps2_right_alt = false;
  ps2_caps_lock = false;
  ps2_set2 = false;
  ps2_first_scancode_logged = false;
  ps2_irq1_vector = -1;
  ps2_irq12_vector = -1;
  ps2_irq_mode = false;
  ps2_irq1_count = 0;
  ps2_irq12_count = 0;

  status = inb(PS2_STATUS_PORT);
  if (status == 0xFFU) {
    printk("atto: ps2 kbd absent (status=0xff)\n");
    return;
  }

  (void)ps2_write_cmd(PS2_CMD_DISABLE_PORT1);
  (void)ps2_write_cmd(PS2_CMD_DISABLE_PORT2);
  ps2_flush_output();

  if (!ps2_write_cmd(PS2_CMD_READ_CONFIG))
    return;
  if (!ps2_read_data(&config))
    config = PS2_CFG_TRANSLATION;

  /*
   * Keep IRQs masked until ioapic routing is configured. Translation stays
   * enabled so QEMU's default scancode set 1 works.
   */
  config &= (uint8_t)~(PS2_CFG_IRQ_PORT1 | PS2_CFG_IRQ_PORT2);
  config |= PS2_CFG_TRANSLATION;

  if (!ps2_write_cmd(PS2_CMD_WRITE_CONFIG))
    return;
  if (!ps2_write_data(config))
    return;

  if (ps2_write_cmd(PS2_CMD_SELF_TEST) && ps2_read_data(&response)) {
    if (response != 0x55U) {
      printk("atto: ps2 self-test response=0x%x\n", (unsigned int)response);
      /* Continue best-effort on emulators. */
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
  printk("atto: ps2 kbd ready (translated set1, polling)\n");
}

void ps2_enable_irqs(void) {
  uint8_t config;

  if (!ps2_present || ps2_irq_mode)
    return;
  if (!ioapic_available()) {
    printk("atto: ps2 irq unavailable, polling\n");
    return;
  }

  ps2_drain_output();

  ps2_irq1_vector = ioapic_route_isa_irq(1, ps2_irq1_handler, NULL);
  ps2_irq12_vector = ioapic_route_isa_irq(12, ps2_irq12_handler, NULL);
  if (ps2_irq1_vector < 0) {
    printk("atto: ps2 irq1 routing failed, polling\n");
    ps2_irq12_vector = -1;
    return;
  }
  if (ps2_irq12_vector < 0)
    printk("atto: ps2 irq12 routing failed, mouse polling only\n");

  if (!ps2_write_cmd(PS2_CMD_READ_CONFIG) || !ps2_read_data(&config))
    config = PS2_CFG_TRANSLATION;
  config |= PS2_CFG_IRQ_PORT1;
  if (ps2_irq12_vector >= 0)
    config |= PS2_CFG_IRQ_PORT2;
  config |= PS2_CFG_TRANSLATION;
  if (!ps2_write_cmd(PS2_CMD_WRITE_CONFIG) || !ps2_write_data(config)) {
    printk("atto: ps2 irq config write failed, polling\n");
    ps2_irq1_vector = -1;
    ps2_irq12_vector = -1;
    return;
  }

  ps2_drain_output();
  ps2_irq_mode = true;
  printk("atto: ps2 irq mode active irq1=%d irq12=%d\n", ps2_irq1_vector,
         ps2_irq12_vector);
}

bool ps2_irq_active(void) {
  return ps2_irq_mode;
}

void ps2_poll(void) {
  if (!ps2_present || ps2_irq_mode)
    return;
  ps2_drain_output();
}
