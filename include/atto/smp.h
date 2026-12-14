/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <atto/boot.h>
#include <atto/gdt.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MAX_CPUS 16
#define CPU_STACK_SIZE 16384

#define IPI_RESCHEDULE_VECTOR 0xfd
#define IPI_TLB_SHOOTDOWN_VECTOR 0xfe
#define IPI_CALL_VECTOR 0xff

struct task;

struct cpu_local {
  uint64_t kernel_stack;
  uint64_t user_rsp;
  uint64_t self;
  uint32_t cpu_index;
  uint32_t lapic_id;
  volatile uint32_t online;
  struct task *current_task;
  struct task *idle_task;
  struct task *switch_prev;
  struct gdt_cpu gdt;
  uint8_t stack[CPU_STACK_SIZE] __attribute__((aligned(16)));
};

void smp_init(const struct boot_info *info);
uint32_t cpu_count(void);
uint32_t cpu_online_count(void);
struct cpu_local *cpu_local(void);
struct cpu_local *cpu_by_index(uint32_t index);
uint32_t cpu_current_index(void);
bool cpu_is_bsp(void);
void smp_ap_entry(uint32_t cpu_index);

void ipi_send(uint32_t lapic_id, uint8_t vector);
void ipi_broadcast_others(uint8_t vector);
void ipi_send_eoi(void);

void smp_tlb_shootdown(uint64_t cr3);

typedef void (*ipi_call_func_t)(void *arg);
void smp_call_function(ipi_call_func_t func, void *arg);
void smp_call_handler(void);
void smp_tlb_shootdown_handler(void);
