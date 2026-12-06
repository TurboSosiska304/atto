/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/compiler.h>
#include <atto/gdt.h>

#include <stdint.h>

#define TSS_STACK_SIZE 4096

struct gdt_entry {
  uint16_t limit_low;
  uint16_t base_low;
  uint8_t base_middle;
  uint8_t access;
  uint8_t granularity;
  uint8_t base_high;
} ATTO_PACKED;

struct tss_descriptor {
  uint16_t limit_low;
  uint16_t base_low;
  uint8_t base_middle;
  uint8_t access;
  uint8_t granularity;
  uint8_t base_high;
  uint32_t base_upper;
  uint32_t reserved;
} ATTO_PACKED;

struct tss {
  uint32_t reserved0;
  uint64_t rsp0;
  uint64_t rsp1;
  uint64_t rsp2;
  uint64_t reserved1;
  uint64_t ist1;
  uint64_t ist2;
  uint64_t ist3;
  uint64_t ist4;
  uint64_t ist5;
  uint64_t ist6;
  uint64_t ist7;
  uint64_t reserved2;
  uint16_t reserved3;
  uint16_t iomap_base;
} ATTO_PACKED;

struct gdt_pointer {
  uint16_t limit;
  uint64_t base;
} ATTO_PACKED;

struct gdt {
  struct gdt_entry null;
  struct gdt_entry kernel_code;
  struct gdt_entry kernel_data;
  struct gdt_entry user_code;
  struct gdt_entry user_data;
  struct tss_descriptor tss;
} ATTO_PACKED;

static struct gdt gdt;
static struct tss tss;
static struct gdt_pointer gdt_pointer;
static uint8_t tss_stack[TSS_STACK_SIZE] ATTO_ALIGN(16);
static uint8_t double_fault_stack[TSS_STACK_SIZE] ATTO_ALIGN(16);
static uint8_t nmi_stack[TSS_STACK_SIZE] ATTO_ALIGN(16);
static uint8_t machine_check_stack[TSS_STACK_SIZE] ATTO_ALIGN(16);

extern void gdt_flush(const struct gdt_pointer *pointer);

static void gdt_set_entry(struct gdt_entry *entry, uint32_t limit,
                          uint64_t base, uint8_t access, uint8_t granularity) {
  entry->limit_low = (uint16_t)(limit & 0xffff);
  entry->base_low = (uint16_t)(base & 0xffff);
  entry->base_middle = (uint8_t)((base >> 16) & 0xff);
  entry->access = access;
  entry->granularity = (uint8_t)(((limit >> 16) & 0x0f) | (granularity & 0xf0));
  entry->base_high = (uint8_t)((base >> 24) & 0xff);
}

static void tss_set_descriptor(struct tss_descriptor *descriptor, uint64_t base,
                               uint32_t limit) {
  descriptor->limit_low = (uint16_t)(limit & 0xffff);
  descriptor->base_low = (uint16_t)(base & 0xffff);
  descriptor->base_middle = (uint8_t)((base >> 16) & 0xff);
  descriptor->access = 0x89;
  descriptor->granularity = (uint8_t)((limit >> 16) & 0x0f);
  descriptor->base_high = (uint8_t)((base >> 24) & 0xff);
  descriptor->base_upper = (uint32_t)(base >> 32);
  descriptor->reserved = 0;
}

void tss_set_kernel_stack(uint64_t stack_top) {
  tss.rsp0 = stack_top;
}

void gdt_init(void) {
  uint16_t tss_selector = GDT_TSS_SELECTOR;
  uint64_t tss_base = (uint64_t)(uintptr_t)&tss;

  gdt_set_entry(&gdt.null, 0, 0, 0, 0);
  gdt_set_entry(&gdt.kernel_code, 0, 0, 0x9a, 0x20);
  gdt_set_entry(&gdt.kernel_data, 0, 0, 0x92, 0x00);
  gdt_set_entry(&gdt.user_code, 0, 0, 0xfa, 0x20);
  gdt_set_entry(&gdt.user_data, 0, 0, 0xf2, 0x00);
  tss_set_descriptor(&gdt.tss, tss_base, (uint32_t)(sizeof(tss) - 1));

  tss.iomap_base = (uint16_t)sizeof(tss);
  tss_set_kernel_stack((uint64_t)(uintptr_t)&tss_stack[TSS_STACK_SIZE]);
  tss.ist1 = (uint64_t)(uintptr_t)&double_fault_stack[TSS_STACK_SIZE];
  tss.ist2 = (uint64_t)(uintptr_t)&nmi_stack[TSS_STACK_SIZE];
  tss.ist3 = (uint64_t)(uintptr_t)&machine_check_stack[TSS_STACK_SIZE];

  gdt_pointer.limit = (uint16_t)(sizeof(gdt) - 1);
  gdt_pointer.base = (uint64_t)(uintptr_t)&gdt;

  gdt_flush(&gdt_pointer);
  __asm__ volatile("ltr %0" : : "r"(tss_selector) : "memory");
}
