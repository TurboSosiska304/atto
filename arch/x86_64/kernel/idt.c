/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/compiler.h>
#include <atto/gdt.h>
#include <atto/idt.h>

#include <stdint.h>

#define IDT_ENTRIES 256
#define IDT_INTERRUPT_GATE 0x8e

struct idt_entry {
  uint16_t offset_low;
  uint16_t selector;
  uint8_t ist;
  uint8_t type_attr;
  uint16_t offset_mid;
  uint32_t offset_high;
  uint32_t zero;
} ATTO_PACKED;

struct idt_pointer {
  uint16_t limit;
  uint64_t base;
} ATTO_PACKED;

static struct idt_entry idt[IDT_ENTRIES];
static struct idt_pointer idt_pointer;

extern void (*const isr_stub_table[32])(void);
extern void lapic_timer_stub(void);

static void idt_set_gate(uint8_t vector, void (*handler)(void),
                         uint16_t selector, uint8_t type_attr) {
  uint64_t offset = (uint64_t)(uintptr_t)handler;

  idt[vector].offset_low = (uint16_t)(offset & 0xffff);
  idt[vector].selector = selector;
  idt[vector].ist = 0;
  idt[vector].type_attr = type_attr;
  idt[vector].offset_mid = (uint16_t)((offset >> 16) & 0xffff);
  idt[vector].offset_high = (uint32_t)((offset >> 32) & 0xffffffff);
  idt[vector].zero = 0;
}

void idt_init(void) {
  uint32_t vector;

  for (vector = 0; vector < 32; vector++)
    idt_set_gate((uint8_t)vector, isr_stub_table[vector],
                 GDT_KERNEL_CODE_SELECTOR, IDT_INTERRUPT_GATE);

  idt_set_gate(32, lapic_timer_stub, GDT_KERNEL_CODE_SELECTOR,
               IDT_INTERRUPT_GATE);

  idt_pointer.limit = (uint16_t)(sizeof(idt) - 1);
  idt_pointer.base = (uint64_t)(uintptr_t)&idt;

  __asm__ volatile("lidt %0" : : "m"(idt_pointer));
}
