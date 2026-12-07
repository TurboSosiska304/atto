/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <atto/compiler.h>

#include <stdint.h>

#define GDT_NULL_SELECTOR 0x00
#define GDT_KERNEL_CODE_SELECTOR 0x08
#define GDT_KERNEL_DATA_SELECTOR 0x10
#define GDT_USER_DATA_SELECTOR 0x18
#define GDT_USER_CODE_SELECTOR 0x20
#define GDT_TSS_SELECTOR 0x28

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

struct gdt_table {
  struct gdt_entry null;
  struct gdt_entry kernel_code;
  struct gdt_entry kernel_data;
  struct gdt_entry user_data;
  struct gdt_entry user_code;
  struct tss_descriptor tss;
} ATTO_PACKED;

struct gdt_pointer {
  uint16_t limit;
  uint64_t base;
} ATTO_PACKED;

struct gdt_cpu {
  struct gdt_table table;
  struct tss tss;
  struct gdt_pointer pointer;
  uint8_t tss_stack[TSS_STACK_SIZE] ATTO_ALIGN(16);
  uint8_t df_stack[TSS_STACK_SIZE] ATTO_ALIGN(16);
  uint8_t nmi_stack[TSS_STACK_SIZE] ATTO_ALIGN(16);
  uint8_t mc_stack[TSS_STACK_SIZE] ATTO_ALIGN(16);
};

void gdt_init(void);
void gdt_init_cpu(struct gdt_cpu *cpu_gdt);
void gdt_load_cpu(struct gdt_cpu *cpu_gdt);
void tss_set_kernel_stack(uint64_t stack_top);
struct tss *gdt_current_tss(void);
