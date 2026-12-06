/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/lapic.h>
#include <atto/paging.h>
#include <atto/phys.h>
#include <atto/sched.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define IA32_APIC_BASE_MSR 0x1b
#define APIC_BASE_ENABLE (1ULL << 11)

#define LAPIC_VIRTUAL_BASE 0xffffc00000000000ULL

#define LAPIC_REG_ID 0x020
#define LAPIC_REG_VERSION 0x030
#define LAPIC_REG_TPR 0x080
#define LAPIC_REG_EOI 0x0b0
#define LAPIC_REG_SVR 0x0f0
#define LAPIC_REG_LVT_TIMER 0x320
#define LAPIC_REG_TIMER_INIT 0x380
#define LAPIC_REG_TIMER_CURRENT 0x390
#define LAPIC_REG_TIMER_DIVIDE 0x3e0

#define LAPIC_TIMER_VECTOR 32
#define LAPIC_TIMER_PERIODIC (1U << 17)
#define LAPIC_TIMER_MASK (1U << 16)

static volatile uint32_t *lapic_regs;
static volatile uint64_t timer_ticks;
static bool lapic_ready;

void lapic_timer_handler(void);

static uint64_t read_msr(uint32_t msr) {
  uint32_t low;
  uint32_t high;

  __asm__ volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(msr));
  return ((uint64_t)high << 32) | low;
}

static void write_msr(uint32_t msr, uint64_t value) {
  uint32_t low = (uint32_t)value;
  uint32_t high = (uint32_t)(value >> 32);

  __asm__ volatile("wrmsr" : : "c"(msr), "a"(low), "d"(high) : "memory");
}

static uint32_t lapic_read(uint32_t reg) {
  return lapic_regs[reg / 4];
}

static void lapic_write(uint32_t reg, uint32_t value) {
  lapic_regs[reg / 4] = value;
}

bool lapic_init(void) {
  uint64_t apic_base = read_msr(IA32_APIC_BASE_MSR) & 0xfffff000ULL;
  uint32_t version;

  lapic_ready = false;
  if (apic_base == 0)
    return false;

  write_msr(IA32_APIC_BASE_MSR, apic_base | APIC_BASE_ENABLE);

  if (paging_virt_to_phys(LAPIC_VIRTUAL_BASE) != 0)
    return false;

  if (!paging_map_page(LAPIC_VIRTUAL_BASE, apic_base,
                       PAGING_WRITABLE | PAGING_CACHE_DISABLE |
                           PAGING_NO_EXECUTE))
    return false;

  lapic_regs = (volatile uint32_t *)LAPIC_VIRTUAL_BASE;

  version = lapic_read(LAPIC_REG_VERSION);
  if ((version & 0xff) == 0)
    return false;

  lapic_write(LAPIC_REG_SVR, lapic_read(LAPIC_REG_SVR) | 0x1ff);
  lapic_write(LAPIC_REG_TPR, 0);

  lapic_ready = true;
  return true;
}

bool lapic_available(void) {
  return lapic_ready;
}

uint32_t lapic_id(void) {
  if (lapic_regs == NULL)
    return 0;

  return lapic_read(LAPIC_REG_ID) >> 24;
}

uint32_t lapic_version(void) {
  if (lapic_regs == NULL)
    return 0;

  return lapic_read(LAPIC_REG_VERSION);
}

void lapic_timer_start(uint32_t initial_count) {
  lapic_write(LAPIC_REG_TIMER_DIVIDE, 0x3);
  lapic_write(LAPIC_REG_LVT_TIMER, LAPIC_TIMER_VECTOR | LAPIC_TIMER_PERIODIC);
  lapic_write(LAPIC_REG_TIMER_INIT, initial_count);
}

void lapic_timer_stop(void) {
  lapic_write(LAPIC_REG_LVT_TIMER, LAPIC_TIMER_VECTOR | LAPIC_TIMER_MASK);
  lapic_write(LAPIC_REG_TIMER_INIT, 0);
}

uint64_t lapic_timer_ticks(void) {
  return timer_ticks;
}

void lapic_eoi(void) {
  if (lapic_regs != NULL)
    lapic_write(LAPIC_REG_EOI, 0);
}

void lapic_timer_handler(void) {
  timer_ticks++;
  lapic_eoi();
  sched_tick();
}
