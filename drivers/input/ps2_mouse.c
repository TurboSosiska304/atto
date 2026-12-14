/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/console.h>
#include <atto/errno.h>
#include <atto/io.h>
#include <atto/printk.h>
#include <atto/ps2.h>
#include <atto/ps2_mouse.h>
#include <atto/string.h>
#include <atto/vfs.h>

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
#define PS2_CMD_ENABLE_PORT2 0xA8U
#define PS2_CMD_DISABLE_PORT2 0xA7U
#define PS2_CMD_WRITE_AUX 0xD4U

#define PS2_CFG_IRQ_PORT2 0x02U

#define PS2_MOUSE_RESET 0xFFU
#define PS2_MOUSE_DEFAULTS 0xF6U
#define PS2_MOUSE_ENABLE 0xF4U
#define PS2_MOUSE_ACK 0xFAU
#define PS2_MOUSE_SELF_TEST_OK 0xAAU
#define PS2_MOUSE_ID 0x00U

#define PS2_TIMEOUT 100000U
#define PS2_MOUSE_EVENT_RING 32U
#define PS2_MOUSE_LOG_LIMIT 8U

static bool ps2_mouse_present;
static uint8_t ps2_mouse_packet[3];
static uint8_t ps2_mouse_cycle;
static struct ps2_mouse_event ps2_mouse_events[PS2_MOUSE_EVENT_RING];
static uint32_t ps2_mouse_head;
static uint32_t ps2_mouse_tail;
static uint32_t ps2_mouse_log_count;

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

static bool ps2_read_aux(uint8_t *value) {
  uint32_t spins = PS2_TIMEOUT;

  while (spins-- != 0U) {
    uint8_t status = inb(PS2_STATUS_PORT);

    if ((status & PS2_STATUS_OUTPUT_FULL) == 0U)
      continue;
    *value = inb(PS2_DATA_PORT);
    if ((status & PS2_STATUS_AUX) != 0U)
      return true;
    /* Non-AUX byte during mouse init: leave it dropped. Early boot. */
  }
  return false;
}

static bool ps2_mouse_send(uint8_t cmd) {
  uint8_t ack = 0;

  if (!ps2_write_cmd(PS2_CMD_WRITE_AUX))
    return false;
  if (!ps2_write_data(cmd))
    return false;
  if (!ps2_read_aux(&ack))
    return false;
  return ack == PS2_MOUSE_ACK;
}

static void ps2_mouse_flush(void) {
  uint32_t count = 0;

  while (((inb(PS2_STATUS_PORT) & PS2_STATUS_OUTPUT_FULL) != 0U) &&
         count < 256U) {
    uint8_t status = inb(PS2_STATUS_PORT);

    if ((status & PS2_STATUS_AUX) == 0U)
      break;
    (void)inb(PS2_DATA_PORT);
    count++;
  }
}

static void ps2_mouse_push_event(const struct ps2_mouse_event *event) {
  uint32_t next = ps2_mouse_head + 1U;

  if (next - ps2_mouse_tail > PS2_MOUSE_EVENT_RING) {
    /* Drop oldest event when full. */
    ps2_mouse_tail++;
  }
  ps2_mouse_events[ps2_mouse_head % PS2_MOUSE_EVENT_RING] = *event;
  ps2_mouse_head = next;
}

static void ps2_mouse_log_event(const struct ps2_mouse_event *event) {
  if (ps2_mouse_log_count >= PS2_MOUSE_LOG_LIMIT)
    return;
  if (event->dx == 0 && event->dy == 0 && event->buttons == 0)
    return;
  printk("atto: ps2 mouse dx=%d dy=%d buttons=%u\n", (int)event->dx,
         (int)event->dy, (unsigned int)event->buttons);
  ps2_mouse_log_count++;
}

void ps2_mouse_handle_byte(uint8_t data) {
  struct ps2_mouse_event event;
  uint8_t first;

  if (!ps2_mouse_present)
    return;

  if (ps2_mouse_cycle == 0U && (data & 0x08U) == 0U) {
    /* Out of sync: first byte must have bit 3 set. */
    return;
  }

  ps2_mouse_packet[ps2_mouse_cycle++] = data;
  if (ps2_mouse_cycle < 3U)
    return;

  ps2_mouse_cycle = 0U;
  first = ps2_mouse_packet[0];
  if ((first & 0xC0U) != 0U) {
    /* Overflow; drop packet. */
    return;
  }

  event.buttons = (uint8_t)(first & 0x07U);
  event.left = (first & 0x01U) != 0U;
  event.right = (first & 0x02U) != 0U;
  event.middle = (first & 0x04U) != 0U;
  event.dx = (int16_t)ps2_mouse_packet[1];
  event.dy = (int16_t)ps2_mouse_packet[2];
  if ((first & 0x10U) != 0U)
    event.dx = (int16_t)(event.dx - 256);
  if ((first & 0x20U) != 0U)
    event.dy = (int16_t)(event.dy - 256);

  /* PS/2 reports Y as up-positive; keep raw convention. */
  ps2_mouse_push_event(&event);
  ps2_mouse_log_event(&event);
}

bool ps2_mouse_poll_event(struct ps2_mouse_event *event) {
  if (event == NULL)
    return false;
  if (ps2_mouse_head == ps2_mouse_tail)
    return false;
  *event = ps2_mouse_events[ps2_mouse_tail % PS2_MOUSE_EVENT_RING];
  ps2_mouse_tail++;
  return true;
}

static int mouse_dev_read(struct vfs_node *node, void *buffer, size_t size,
                          size_t offset) {
  struct ps2_mouse_event ev;

  (void)node;
  (void)offset;
  ps2_mouse_poll();
  if (size < sizeof(ev))
    return -EINVAL;
  if (!ps2_mouse_poll_event(&ev))
    return 0;
  memcpy(buffer, &ev, sizeof(ev));
  return (int)sizeof(ev);
}

void ps2_mouse_register_dev(void) {
  static const struct vfs_ops mouse_ops = {.read = mouse_dev_read};
  struct vfs_node *dev;
  struct vfs_node *input;
  struct vfs_node *node;

  dev = vfs_lookup("/dev");
  if (dev == NULL)
    dev = vfs_create("/dev", VFS_DIR);
  input = vfs_lookup("/dev/input");
  if (input == NULL)
    input = vfs_create("/dev/input", VFS_DIR);
  (void)dev;
  (void)input;
  node = vfs_lookup("/dev/input/mouse0");
  if (node == NULL)
    node = vfs_create("/dev/input/mouse0", VFS_FILE);
  if (node == NULL)
    return;
  node->ops = &mouse_ops;
  node->private_data = NULL;
  node->mode = 0444;
  node->size = 0;
}

void ps2_mouse_poll(void) {
  uint32_t budget = 64U;

  if (!ps2_mouse_present || ps2_irq_active())
    return;

  while (budget-- != 0U) {
    uint8_t status = inb(PS2_STATUS_PORT);
    uint8_t data;

    if ((status & PS2_STATUS_OUTPUT_FULL) == 0U)
      break;
    if ((status & PS2_STATUS_AUX) == 0U)
      break;
    data = inb(PS2_DATA_PORT);
    ps2_mouse_handle_byte(data);
  }
}

bool ps2_mouse_init(void) {
  uint8_t config;
  uint8_t response;
  uint8_t status;

  ps2_mouse_present = false;
  ps2_mouse_cycle = 0;
  ps2_mouse_head = 0;
  ps2_mouse_tail = 0;
  ps2_mouse_log_count = 0;

  status = inb(PS2_STATUS_PORT);
  if (status == 0xFFU)
    return false;

  if (!ps2_write_cmd(PS2_CMD_ENABLE_PORT2))
    return false;

  if (!ps2_write_cmd(PS2_CMD_READ_CONFIG))
    return false;
  if (!ps2_read_data(&config))
    config = 0;
  config &= (uint8_t)~PS2_CFG_IRQ_PORT2;
  if (!ps2_write_cmd(PS2_CMD_WRITE_CONFIG))
    return false;
  if (!ps2_write_data(config))
    return false;

  /* Reset mouse and consume ACK/AA/ID. */
  if (!ps2_write_cmd(PS2_CMD_WRITE_AUX) || !ps2_write_data(PS2_MOUSE_RESET))
    return false;
  if (!ps2_read_aux(&response) || response != PS2_MOUSE_ACK)
    return false;
  if (!ps2_read_aux(&response) || response != PS2_MOUSE_SELF_TEST_OK)
    return false;
  (void)ps2_read_aux(&response); /* device ID, usually 0x00 */

  if (!ps2_mouse_send(PS2_MOUSE_DEFAULTS))
    return false;
  if (!ps2_mouse_send(PS2_MOUSE_ENABLE))
    return false;

  ps2_mouse_flush();
  ps2_mouse_present = true;
  printk("atto: ps2 mouse ready\n");
  return true;
}
