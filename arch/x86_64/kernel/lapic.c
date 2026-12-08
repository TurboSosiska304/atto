/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/io.h>
#include <atto/lapic.h>
#include <atto/paging.h>
#include <atto/phys.h>
#include <atto/printk.h>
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
#define LAPIC_REG_ICR_LOW 0x300
#define LAPIC_REG_ICR_HIGH 0x310
#define LAPIC_REG_LVT_TIMER 0x320
#define LAPIC_REG_TIMER_INIT 0x380
#define LAPIC_REG_TIMER_CURRENT 0x390
#define LAPIC_REG_TIMER_DIVIDE 0x3e0

#define LAPIC_TIMER_VECTOR 32
#define LAPIC_TIMER_PERIODIC (1U << 17)
#define LAPIC_TIMER_MASK (1U << 16)

#define LAPIC_ICR_DELIVERY_INIT 0x00000500U
#define LAPIC_ICR_DELIVERY_STARTUP 0x00000600U
#define LAPIC_ICR_DELIVERY_FIXED 0x00000000U
#define LAPIC_ICR_LEVEL_ASSERT 0x00004000U
#define LAPIC_ICR_TRIGGER_LEVEL 0x00008000U
#define LAPIC_ICR_PENDING 0x00001000U

#define PIT_CHANNEL2 0x42
#define PIT_COMMAND 0x43
#define PIT_PORT_61 0x61
#define PIT_FREQUENCY 1193182U
#define LAPIC_CALIBRATION_MS 50U
#define LAPIC_TIMER_DEFAULT_COUNT 1000000U

static volatile uint32_t *lapic_regs;
static volatile uint64_t timer_ticks;
static bool lapic_ready;
static uint32_t lapic_timer_count_per_tick;
static uint32_t lapic_timer_bus_frequency;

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

static bool lapic_wait_icr(void) {
  uint32_t timeout = 1000000;

  while ((lapic_read(LAPIC_REG_ICR_LOW) & LAPIC_ICR_PENDING) != 0) {
    if (--timeout == 0)
      return false;
    __asm__ volatile("pause");
  }

  return true;
}

bool lapic_init(void) {
  uint64_t apic_base = read_msr(IA32_APIC_BASE_MSR) & 0xfffff000ULL;
  uint32_t version;

  if (lapic_ready)
    return true;

  if (apic_base == 0)
    return false;

  write_msr(IA32_APIC_BASE_MSR, apic_base | APIC_BASE_ENABLE);

  if (paging_virt_to_phys(LAPIC_VIRTUAL_BASE) == 0) {
    if (!paging_map_page(LAPIC_VIRTUAL_BASE, apic_base,
                         PAGING_WRITABLE | PAGING_CACHE_DISABLE |
                             PAGING_NO_EXECUTE))
      return false;
  }

  lapic_regs = (volatile uint32_t *)LAPIC_VIRTUAL_BASE;

  version = lapic_read(LAPIC_REG_VERSION);
  if ((version & 0xff) == 0)
    return false;

  lapic_write(LAPIC_REG_SVR, lapic_read(LAPIC_REG_SVR) | 0x1ff);
  lapic_write(LAPIC_REG_TPR, 0);

  lapic_ready = true;
  return true;
}

void lapic_init_ap(void) {
  if (lapic_regs == NULL)
    return;

  lapic_write(LAPIC_REG_SVR, lapic_read(LAPIC_REG_SVR) | 0x1ff);
  lapic_write(LAPIC_REG_TPR, 0);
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

uint32_t lapic_timer_calibrate(void) {
  uint8_t port61;
  uint8_t port61_after;
  uint16_t pit_count;
  uint32_t start_count;
  uint32_t end_count;
  uint32_t elapsed;
  uint32_t count_per_tick;

  if (lapic_regs == NULL)
    return 0;

  pit_count = (uint16_t)((PIT_FREQUENCY * LAPIC_CALIBRATION_MS) / 1000U);
  if (pit_count == 0)
    pit_count = 1;

  port61 = inb(PIT_PORT_61);
  /* Disable speaker and clear gate while programming channel 2. */
  outb(PIT_PORT_61, (uint8_t)(port61 & 0xfcU));

  /* Channel 2, lobyte/hibyte, mode 0 (one-shot), binary. */
  outb(PIT_COMMAND, 0xb0);
  outb(PIT_CHANNEL2, (uint8_t)(pit_count & 0xffU));
  outb(PIT_CHANNEL2, (uint8_t)((pit_count >> 8) & 0xffU));

  /* Raise gate to start the countdown; keep speaker data disabled. */
  port61_after = (uint8_t)((port61 & 0xfcU) | 0x01U);
  outb(PIT_PORT_61, port61_after);

  /* Measure the PIT interval with the LAPIC timer running as a downcounter. */
  lapic_write(LAPIC_REG_TIMER_DIVIDE, 0x3);
  lapic_write(LAPIC_REG_LVT_TIMER, LAPIC_TIMER_VECTOR | LAPIC_TIMER_MASK);
  lapic_write(LAPIC_REG_TIMER_INIT, 0xffffffffU);

  start_count = lapic_read(LAPIC_REG_TIMER_CURRENT);
  {
    uint32_t timeout = 10000000U;

    while ((inb(PIT_PORT_61) & 0x20U) == 0) {
      /* Wait for PIT channel 2 output to signal terminal count. */
      if (--timeout == 0) {
        lapic_write(LAPIC_REG_LVT_TIMER, LAPIC_TIMER_VECTOR | LAPIC_TIMER_MASK);
        lapic_write(LAPIC_REG_TIMER_INIT, 0);
        outb(PIT_PORT_61, port61);
        printk("atto: lapic timer calibration timeout\n");
        return 0;
      }
      __asm__ volatile("pause");
    }
  }
  end_count = lapic_read(LAPIC_REG_TIMER_CURRENT);

  lapic_write(LAPIC_REG_LVT_TIMER, LAPIC_TIMER_VECTOR | LAPIC_TIMER_MASK);
  lapic_write(LAPIC_REG_TIMER_INIT, 0);
  outb(PIT_PORT_61, port61);

  elapsed = start_count - end_count;
  if (elapsed == 0) {
    printk("atto: lapic timer calibration failed\n");
    return 0;
  }

  lapic_timer_bus_frequency =
      (uint32_t)(((uint64_t)elapsed * 1000U) / LAPIC_CALIBRATION_MS);
  count_per_tick =
      (uint32_t)(((uint64_t)elapsed * 1000U) /
                 ((uint64_t)LAPIC_CALIBRATION_MS * LAPIC_TIMER_HZ));
  if (count_per_tick == 0) {
    printk("atto: lapic timer calibration failed\n");
    return 0;
  }

  lapic_timer_count_per_tick = count_per_tick;
  printk("atto: lapic timer calibrated rate=%uHz count=%u/10ms\n",
         (unsigned int)lapic_timer_bus_frequency,
         (unsigned int)lapic_timer_count_per_tick);
  return lapic_timer_count_per_tick;
}

uint32_t lapic_timer_initial_count(void) {
  if (lapic_timer_count_per_tick != 0)
    return lapic_timer_count_per_tick;
  return LAPIC_TIMER_DEFAULT_COUNT;
}

uint32_t lapic_timer_bus_hz(void) {
  return lapic_timer_bus_frequency;
}

void lapic_timer_start(uint32_t initial_count) {
  if (lapic_regs == NULL)
    return;
  lapic_write(LAPIC_REG_TIMER_DIVIDE, 0x3);
  lapic_write(LAPIC_REG_LVT_TIMER, LAPIC_TIMER_VECTOR | LAPIC_TIMER_PERIODIC);
  lapic_write(LAPIC_REG_TIMER_INIT, initial_count);
}

void lapic_timer_stop(void) {
  if (lapic_regs == NULL)
    return;
  lapic_write(LAPIC_REG_LVT_TIMER, LAPIC_TIMER_VECTOR | LAPIC_TIMER_MASK);
  lapic_write(LAPIC_REG_TIMER_INIT, 0);
}

uint64_t lapic_timer_ticks(void) {
  return __atomic_load_n(&timer_ticks, __ATOMIC_RELAXED);
}

void lapic_eoi(void) {
  if (lapic_regs != NULL)
    lapic_write(LAPIC_REG_EOI, 0);
}

void lapic_send_ipi(uint32_t apic_id, uint8_t vector) {
  if (lapic_regs == NULL)
    return;

  if (!lapic_wait_icr())
    return;
  lapic_write(LAPIC_REG_ICR_HIGH, apic_id << 24);
  lapic_write(LAPIC_REG_ICR_LOW, LAPIC_ICR_DELIVERY_FIXED | vector);
  (void)lapic_wait_icr();
}

void lapic_send_init(uint32_t apic_id) {
  if (lapic_regs == NULL)
    return;

  if (!lapic_wait_icr())
    return;
  lapic_write(LAPIC_REG_ICR_HIGH, apic_id << 24);
  lapic_write(LAPIC_REG_ICR_LOW, LAPIC_ICR_DELIVERY_INIT |
                                     LAPIC_ICR_LEVEL_ASSERT |
                                     LAPIC_ICR_TRIGGER_LEVEL);
  if (!lapic_wait_icr())
    return;
  lapic_write(LAPIC_REG_ICR_HIGH, apic_id << 24);
  lapic_write(LAPIC_REG_ICR_LOW,
              LAPIC_ICR_DELIVERY_INIT | LAPIC_ICR_TRIGGER_LEVEL);
  (void)lapic_wait_icr();
}

void lapic_send_sipi(uint32_t apic_id, uint8_t vector) {
  if (lapic_regs == NULL)
    return;

  if (!lapic_wait_icr())
    return;
  lapic_write(LAPIC_REG_ICR_HIGH, apic_id << 24);
  lapic_write(LAPIC_REG_ICR_LOW, LAPIC_ICR_DELIVERY_STARTUP | vector);
  (void)lapic_wait_icr();
}

void lapic_timer_handler(void) {
  __atomic_fetch_add(&timer_ticks, 1, __ATOMIC_RELAXED);
  lapic_eoi();
  sched_tick();
}
