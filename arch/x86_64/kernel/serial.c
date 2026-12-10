/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/boot.h>
#include <atto/console.h>
#include <atto/cpu.h>
#include <atto/errno.h>
#include <atto/fb.h>
#include <atto/i2c_hid.h>
#include <atto/ps2.h>
#include <atto/sched.h>
#include <atto/signal.h>
#include <atto/spinlock.h>
#include <atto/wait.h>
#include <atto/xhci.h>

#include <stdbool.h>
#include <stdint.h>

#define COM1_BASE 0x3f8
#define SERIAL_TX_SPIN_LIMIT 1000000U
#define CONSOLE_INPUT_RING 256U

static char console_input_ring[CONSOLE_INPUT_RING];
static uint32_t console_input_head;
static uint32_t console_input_tail;
static struct wait_queue console_wait;
static bool console_wait_ready;
static struct spinlock console_input_lock = SPINLOCK_INIT("console");

static inline void outb(uint16_t port, uint8_t value) {
  __asm__ volatile("outb %0, %1" : : "a"(value), "Nd"(port));
}

static inline uint8_t inb(uint16_t port) {
  uint8_t value;

  __asm__ volatile("inb %1, %0" : "=a"(value) : "Nd"(port));
  return value;
}

static void serial_wait_for_tx(void) {
  uint32_t spins = SERIAL_TX_SPIN_LIMIT;

  while ((inb(COM1_BASE + 5) & 0x20) == 0 && spins != 0)
    spins--;
}

static bool console_input_pop(char *c) {
  uint64_t flags = spin_lock_irqsave(&console_input_lock);
  bool ok = false;

  if (console_input_head != console_input_tail) {
    *c = console_input_ring[console_input_tail % CONSOLE_INPUT_RING];
    console_input_tail++;
    ok = true;
  }
  spin_unlock_irqrestore(&console_input_lock, flags);
  return ok;
}

void console_inject_char(char c) {
  uint64_t flags;

  if (c == 0x1a) {
    uint32_t fg = task_get_foreground_pgrp();

    if (fg != 0)
      (void)task_signal_pgrp(fg, SIGTSTP, 0, 0);
    return;
  }

  flags = spin_lock_irqsave(&console_input_lock);
  {
    uint32_t next = console_input_head + 1;

    if (next - console_input_tail > CONSOLE_INPUT_RING) {
      spin_unlock_irqrestore(&console_input_lock, flags);
      return;
    }
    console_input_ring[console_input_head % CONSOLE_INPUT_RING] = c;
    console_input_head = next;
  }
  spin_unlock_irqrestore(&console_input_lock, flags);
  if (console_wait_ready)
    wait_queue_wake_all(&console_wait);
}

void console_poll_input(void) {
  ps2_poll();
  xhci_poll();
}

void console_init(const struct boot_info *info) {
  wait_queue_init(&console_wait, "console");
  console_wait_ready = true;
  outb(COM1_BASE + 1, 0x00);
  outb(COM1_BASE + 3, 0x80);
  outb(COM1_BASE + 0, 0x01);
  outb(COM1_BASE + 1, 0x00);
  outb(COM1_BASE + 3, 0x03);
  outb(COM1_BASE + 2, 0xc7);
  outb(COM1_BASE + 4, 0x03);

  if (info != NULL && info->framebuffer_available) {
    if (!fb_init(&info->framebuffer))
      console_write("atto: framebuffer present but unusable\n");
  } else if (info != NULL && !info->framebuffer_available) {
    console_write("atto: no usable framebuffer\n");
  }
}

void console_putc(char c) {
  if (c == '\n') {
    serial_wait_for_tx();
    outb(COM1_BASE, '\r');
  }

  serial_wait_for_tx();
  outb(COM1_BASE, (uint8_t)c);
  fb_putc(c);
}

void console_write(const char *text) {
  while (*text != '\0') {
    console_putc(*text);
    text++;
  }
}

bool console_try_read(char *c) {
  console_poll_input();
  if (console_input_pop(c))
    return true;

  if ((inb(COM1_BASE + 5) & 0x01) == 0)
    return false;

  *c = (char)inb(COM1_BASE);
  return true;
}

int console_read(char *c, bool nonblock) {
  if (c == NULL)
    return -EINVAL;

  for (;;) {
    if (!task_current_in_foreground()) {
      uint32_t pgid = task_current_pgid();

      if (pgid != 0)
        (void)task_signal_pgrp(pgid, SIGTTIN, 0, 0);
      if (!task_current_in_foreground()) {
        if (nonblock)
          return -EAGAIN;
        cpu_enable_interrupts();
        cpu_wait_for_interrupt();
        cpu_disable_interrupts();
        continue;
      }
    }

    if (console_try_read(c)) {
      if (*c == 0x1a) {
        uint32_t fg = task_get_foreground_pgrp();

        if (fg != 0)
          (void)task_signal_pgrp(fg, SIGTSTP, 0, 0);
        continue;
      }
      return 1;
    }
    if (nonblock)
      return -EAGAIN;
    cpu_enable_interrupts();
    cpu_wait_for_interrupt();
    cpu_disable_interrupts();
  }
}
