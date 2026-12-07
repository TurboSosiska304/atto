/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/compiler.h>
#include <atto/gdt.h>
#include <atto/smp.h>

#include <stddef.h>
#include <stdint.h>

static struct gdt_cpu bsp_gdt;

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

void gdt_init_cpu(struct gdt_cpu *cpu_gdt) {
  uint64_t tss_base = (uint64_t)(uintptr_t)&cpu_gdt->tss;

  gdt_set_entry(&cpu_gdt->table.null, 0, 0, 0, 0);
  gdt_set_entry(&cpu_gdt->table.kernel_code, 0, 0, 0x9a, 0x20);
  gdt_set_entry(&cpu_gdt->table.kernel_data, 0, 0, 0x92, 0x00);
  gdt_set_entry(&cpu_gdt->table.user_data, 0, 0, 0xf2, 0x00);
  gdt_set_entry(&cpu_gdt->table.user_code, 0, 0, 0xfa, 0x20);
  tss_set_descriptor(&cpu_gdt->table.tss, tss_base,
                     (uint32_t)(sizeof(cpu_gdt->tss) - 1));

  cpu_gdt->tss.iomap_base = (uint16_t)sizeof(cpu_gdt->tss);
  cpu_gdt->tss.rsp0 = (uint64_t)(uintptr_t)&cpu_gdt->tss_stack[TSS_STACK_SIZE];
  cpu_gdt->tss.ist1 = (uint64_t)(uintptr_t)&cpu_gdt->df_stack[TSS_STACK_SIZE];
  cpu_gdt->tss.ist2 = (uint64_t)(uintptr_t)&cpu_gdt->nmi_stack[TSS_STACK_SIZE];
  cpu_gdt->tss.ist3 = (uint64_t)(uintptr_t)&cpu_gdt->mc_stack[TSS_STACK_SIZE];

  cpu_gdt->pointer.limit = (uint16_t)(sizeof(cpu_gdt->table) - 1);
  cpu_gdt->pointer.base = (uint64_t)(uintptr_t)&cpu_gdt->table;
}

void gdt_load_cpu(struct gdt_cpu *cpu_gdt) {
  uint16_t tss_selector = GDT_TSS_SELECTOR;

  gdt_flush(&cpu_gdt->pointer);
  __asm__ volatile("ltr %0" : : "r"(tss_selector) : "memory");
}

void gdt_init(void) {
  gdt_init_cpu(&bsp_gdt);
  gdt_load_cpu(&bsp_gdt);
}

void tss_set_kernel_stack(uint64_t stack_top) {
  struct cpu_local *cpu = cpu_local();

  if (cpu != NULL) {
    cpu->kernel_stack = stack_top;
    cpu->gdt.tss.rsp0 = stack_top;
  }
}

struct tss *gdt_current_tss(void) {
  struct cpu_local *cpu = cpu_local();

  return cpu != NULL ? &cpu->gdt.tss : NULL;
}
