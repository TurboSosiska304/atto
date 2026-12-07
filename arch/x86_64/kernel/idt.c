/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/compiler.h>
#include <atto/gdt.h>
#include <atto/interrupts.h>
#include <atto/irq.h>

#include <stdint.h>

#define IDT_ENTRIES 256
#define IDT_INTERRUPT_GATE 0x8e

#define IPI_RESCHEDULE_VECTOR 0xfd
#define IPI_TLB_SHOOTDOWN_VECTOR 0xfe
#define IPI_CALL_VECTOR 0xff

#define IST_DOUBLE_FAULT 1
#define IST_NMI 2
#define IST_MACHINE_CHECK 3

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

_Static_assert(sizeof(struct idt_entry) == 16, "IDT gate must be 16 bytes");

static struct idt_entry idt[IDT_ENTRIES] ATTO_ALIGN(16);
static struct idt_pointer idt_pointer ATTO_ALIGN(16);

extern void (*const isr_stub_table[32])(void);
extern void (*const irq_stub_table[IRQ_COUNT])(void);
extern void lapic_timer_stub(void);
extern void ipi_reschedule_stub(void);
extern void ipi_tlb_stub(void);
extern void ipi_call_stub(void);

static uint8_t ist_for_vector(uint8_t vector) {
  switch (vector) {
  case 2:
    return IST_NMI;
  case 8:
    return IST_DOUBLE_FAULT;
  case 18:
    return IST_MACHINE_CHECK;
  default:
    return 0;
  }
}

static void idt_set_gate(uint8_t vector, void (*handler)(void),
                         uint16_t selector, uint8_t type_attr, uint8_t ist) {
  uint64_t offset = (uint64_t)(uintptr_t)handler;

  idt[vector].offset_low = (uint16_t)(offset & 0xffff);
  idt[vector].selector = selector;
  idt[vector].ist = ist;
  idt[vector].type_attr = type_attr;
  idt[vector].offset_mid = (uint16_t)((offset >> 16) & 0xffff);
  idt[vector].offset_high = (uint32_t)((offset >> 32) & 0xffffffff);
  idt[vector].zero = 0;
}

void interrupts_load(void) {
  __asm__ volatile("lidt %0" : : "m"(idt_pointer) : "memory");
}

void interrupts_init(void) {
  uint32_t vector;

  for (vector = 0; vector < 32; vector++) {
    uint8_t ist = ist_for_vector((uint8_t)vector);

    idt_set_gate((uint8_t)vector, isr_stub_table[vector],
                 GDT_KERNEL_CODE_SELECTOR, IDT_INTERRUPT_GATE, ist);
  }

  idt_set_gate(32, lapic_timer_stub, GDT_KERNEL_CODE_SELECTOR,
               IDT_INTERRUPT_GATE, 0);

  for (vector = 0; vector < IRQ_COUNT; vector++) {
    idt_set_gate((uint8_t)(IRQ_BASE_VECTOR + vector), irq_stub_table[vector],
                 GDT_KERNEL_CODE_SELECTOR, IDT_INTERRUPT_GATE, 0);
  }

  idt_set_gate(IPI_RESCHEDULE_VECTOR, ipi_reschedule_stub,
               GDT_KERNEL_CODE_SELECTOR, IDT_INTERRUPT_GATE, 0);
  idt_set_gate(IPI_TLB_SHOOTDOWN_VECTOR, ipi_tlb_stub, GDT_KERNEL_CODE_SELECTOR,
               IDT_INTERRUPT_GATE, 0);
  idt_set_gate(IPI_CALL_VECTOR, ipi_call_stub, GDT_KERNEL_CODE_SELECTOR,
               IDT_INTERRUPT_GATE, 0);

  idt_pointer.limit = (uint16_t)(sizeof(idt) - 1);
  idt_pointer.base = (uint64_t)(uintptr_t)&idt;

  interrupts_load();
}
