/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/acpi.h>
#include <atto/cpu.h>
#include <atto/gdt.h>
#include <atto/interrupts.h>
#include <atto/lapic.h>
#include <atto/paging.h>
#include <atto/phys.h>
#include <atto/printk.h>
#include <atto/sched.h>
#include <atto/smp.h>
#include <atto/spinlock.h>
#include <atto/string.h>
#include <atto/syscall.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TRAMPOLINE_PHYS 0x8000ULL
#define TRAMPOLINE_DATA 0x8f00ULL

#define IA32_APIC_BASE_MSR 0x1b
#define IA32_GS_BASE_MSR 0xc0000101
#define IA32_KERNEL_GS_BASE_MSR 0xc0000102

extern uint8_t trampoline_start[];
extern uint8_t trampoline_end[];

struct trampoline_data {
  uint32_t cr3;
  uint32_t pad;
  uint64_t stack;
  uint64_t arg;
  uint64_t entry;
} __attribute__((packed));

static struct cpu_local cpus[MAX_CPUS];
static uint32_t cpu_total;
static volatile uint32_t cpus_online;
static bool smp_started;
static struct spinlock ipi_call_lock = SPINLOCK_INIT("ipi_call");
static volatile ipi_call_func_t ipi_call_func;
static void *volatile ipi_call_arg;
static volatile uint32_t ipi_call_remaining;

static void write_msr(uint32_t msr, uint64_t value) {
  uint32_t low = (uint32_t)value;
  uint32_t high = (uint32_t)(value >> 32);

  __asm__ volatile("wrmsr" : : "c"(msr), "a"(low), "d"(high) : "memory");
}

static void delay_loops(uint64_t loops) {
  volatile uint64_t index;

  for (index = 0; index < loops; index++)
    cpu_relax();
}

static struct cpu_local *cpu_by_lapic(uint32_t lapic_id) {
  uint32_t index;

  for (index = 0; index < cpu_total; index++) {
    if (cpus[index].lapic_id == lapic_id)
      return &cpus[index];
  }

  return NULL;
}

struct cpu_local *cpu_local(void) {
  uint32_t apic;
  struct cpu_local *cpu;

  if (!smp_started)
    return &cpus[0];

  apic = lapic_id();
  cpu = cpu_by_lapic(apic);
  if (cpu != NULL)
    return cpu;

  return &cpus[0];
}

struct cpu_local *cpu_by_index(uint32_t index) {
  if (index >= cpu_total)
    return NULL;
  return &cpus[index];
}

uint32_t cpu_current_index(void) {
  return cpu_local()->cpu_index;
}

uint32_t cpu_count(void) {
  return cpu_total;
}

uint32_t cpu_online_count(void) {
  return __atomic_load_n(&cpus_online, __ATOMIC_ACQUIRE);
}

bool cpu_is_bsp(void) {
  return cpu_current_index() == 0;
}

static void cpu_local_init(struct cpu_local *cpu, uint32_t index,
                           uint32_t lapic_id) {
  struct task *current = cpu->current_task;
  struct task *idle = cpu->idle_task;

  memset(cpu, 0, sizeof(*cpu));
  cpu->self = (uint64_t)(uintptr_t)cpu;
  cpu->cpu_index = index;
  cpu->lapic_id = lapic_id;
  cpu->online = 0;
  cpu->kernel_stack = (uint64_t)(uintptr_t)cpu->stack + sizeof(cpu->stack);
  cpu->current_task = current;
  cpu->idle_task = idle;
}

static void setup_cpu_gs(struct cpu_local *cpu) {
  write_msr(IA32_GS_BASE_MSR, (uint64_t)(uintptr_t)cpu);
  write_msr(IA32_KERNEL_GS_BASE_MSR, (uint64_t)(uintptr_t)cpu);
}

void smp_ap_entry(uint32_t cpu_index) {
  struct cpu_local *cpu = &cpus[cpu_index];

  gdt_load_cpu(&cpu->gdt);
  setup_cpu_gs(cpu);
  cpu_enable_hardening();
  lapic_init_ap();
  interrupts_load();
  syscall_init();
  cpu_set_kernel_stack(cpu->kernel_stack);

  __atomic_store_n(&cpu->online, 1, __ATOMIC_RELEASE);
  __atomic_fetch_add(&cpus_online, 1, __ATOMIC_ACQ_REL);

  printk("atto: cpu%u online lapic=%u\n", (unsigned int)cpu_index,
         (unsigned int)cpu->lapic_id);

  lapic_timer_start(lapic_timer_initial_count());
  sched_ap_entry(cpu);
}

static bool start_ap(struct cpu_local *cpu) {
  struct trampoline_data *data =
      (struct trampoline_data *)phys_to_virt(TRAMPOLINE_DATA);
  size_t trampoline_size =
      (size_t)((uintptr_t)trampoline_end - (uintptr_t)trampoline_start);
  uint32_t apic_id = cpu->lapic_id;
  uint32_t loops;

  if (trampoline_size > (TRAMPOLINE_DATA - TRAMPOLINE_PHYS))
    return false;

  /* The trampoline keeps executing at its low address after switching to
   * the kernel CR3, so the page must also be mapped in the kernel tables. */
  if (!paging_map_page(TRAMPOLINE_PHYS, TRAMPOLINE_PHYS, PAGING_WRITABLE))
    return false;

  memset(phys_to_virt(TRAMPOLINE_PHYS), 0, ATTO_PAGE_SIZE);
  memcpy(phys_to_virt(TRAMPOLINE_PHYS), trampoline_start, trampoline_size);

  data->cr3 = (uint32_t)(paging_kernel_cr3() & 0xffffffffULL);
  data->pad = 0;
  data->stack = cpu->kernel_stack;
  data->arg = cpu->cpu_index;
  data->entry = (uint64_t)(uintptr_t)smp_ap_entry;

  __atomic_store_n(&cpu->online, 0, __ATOMIC_RELEASE);

  lapic_send_init(apic_id);
  delay_loops(5000000);
  lapic_send_sipi(apic_id, (uint8_t)(TRAMPOLINE_PHYS >> 12));
  delay_loops(5000000);
  if (__atomic_load_n(&cpu->online, __ATOMIC_ACQUIRE) == 0)
    lapic_send_sipi(apic_id, (uint8_t)(TRAMPOLINE_PHYS >> 12));

  for (loops = 0; loops < 1000000; loops++) {
    if (__atomic_load_n(&cpu->online, __ATOMIC_ACQUIRE) != 0)
      return true;
    cpu_relax();
  }

  return __atomic_load_n(&cpu->online, __ATOMIC_ACQUIRE) != 0;
}

void ipi_send(uint32_t lapic_id, uint8_t vector) {
  lapic_send_ipi(lapic_id, vector);
}

void ipi_broadcast_others(uint8_t vector) {
  uint32_t self = cpu_current_index();
  uint32_t index;

  for (index = 0; index < cpu_total; index++) {
    if (index == self)
      continue;
    if (__atomic_load_n(&cpus[index].online, __ATOMIC_ACQUIRE) == 0)
      continue;
    ipi_send(cpus[index].lapic_id, vector);
  }
}

void smp_tlb_shootdown(uint64_t cr3) {
  (void)cr3;
  if (cpu_online_count() <= 1)
    return;
  ipi_broadcast_others(IPI_TLB_SHOOTDOWN_VECTOR);
}

void smp_tlb_shootdown_handler(void) {
  paging_flush_tlb();
}

void smp_call_function(ipi_call_func_t func, void *arg) {
  uint32_t online;
  uint32_t self;

  if (func == NULL)
    return;

  online = cpu_online_count();
  if (online <= 1) {
    func(arg);
    return;
  }

  spin_lock(&ipi_call_lock);
  ipi_call_func = func;
  ipi_call_arg = arg;
  self = cpu_current_index();
  ipi_call_remaining = 0;

  {
    uint32_t index;

    for (index = 0; index < cpu_total; index++) {
      if (index == self)
        continue;
      if (__atomic_load_n(&cpus[index].online, __ATOMIC_ACQUIRE) == 0)
        continue;
      __atomic_fetch_add(&ipi_call_remaining, 1, __ATOMIC_ACQ_REL);
    }
  }

  ipi_broadcast_others(IPI_CALL_VECTOR);
  func(arg);

  while (__atomic_load_n(&ipi_call_remaining, __ATOMIC_ACQUIRE) != 0)
    cpu_relax();

  ipi_call_func = NULL;
  ipi_call_arg = NULL;
  spin_unlock(&ipi_call_lock);
}

void smp_call_handler(void) {
  ipi_call_func_t func = ipi_call_func;
  void *arg = ipi_call_arg;

  if (func != NULL)
    func(arg);

  __atomic_fetch_sub(&ipi_call_remaining, 1, __ATOMIC_ACQ_REL);
}

void smp_init(const struct boot_info *info) {
  struct acpi_info acpi;
  uint32_t index;
  uint32_t bsp_lapic_id = lapic_id();

  cpu_total = 1;
  cpus_online = 1;
  smp_started = false;

  printk("atto: smp bsp lapic=%u\n", (unsigned int)bsp_lapic_id);
  cpu_local_init(&cpus[0], 0, bsp_lapic_id);
  cpus[0].online = 1;
  gdt_init_cpu(&cpus[0].gdt);
  gdt_load_cpu(&cpus[0].gdt);
  setup_cpu_gs(&cpus[0]);
  smp_started = true;
  printk("atto: smp gs ready\n");

  if (!acpi_parse(info, &acpi)) {
    printk("atto: smp single-cpu fallback\n");
    printk("atto: cpu%u online lapic=%u\n", 0U, (unsigned int)bsp_lapic_id);
    return;
  }

  printk("atto: acpi lapic=%p ioapics=%u cpus=%u\n",
         (void *)(uintptr_t)acpi.lapic_address, (unsigned int)acpi.ioapic_count,
         (unsigned int)acpi.cpu_count);

  cpu_total = 0;
  for (index = 0; index < acpi.cpu_count && cpu_total < MAX_CPUS; index++) {
    if (acpi.cpus[index].apic_id == bsp_lapic_id) {
      struct cpu_local *cpu = &cpus[cpu_total];
      cpu_local_init(cpu, cpu_total, acpi.cpus[index].apic_id);
      cpu->online = 1;
      gdt_init_cpu(&cpu->gdt);
      cpu_total++;
      break;
    }
  }

  if (cpu_total == 0) {
    struct cpu_local *cpu = &cpus[cpu_total++];
    cpu_local_init(cpu, 0, bsp_lapic_id);
    cpu->online = 1;
    gdt_init_cpu(&cpu->gdt);
  }

  for (index = 0; index < acpi.cpu_count && cpu_total < MAX_CPUS; index++) {
    const struct acpi_cpu_info *src = &acpi.cpus[index];
    struct cpu_local *cpu;

    if (src->apic_id == bsp_lapic_id)
      continue;
    cpu = &cpus[cpu_total];
    cpu_local_init(cpu, cpu_total, src->apic_id);
    gdt_init_cpu(&cpu->gdt);
    cpu_total++;
  }

  gdt_load_cpu(&cpus[0].gdt);
  setup_cpu_gs(&cpus[0]);
  cpu_set_kernel_stack(cpus[0].kernel_stack);
  __atomic_store_n(&cpus[0].online, 1, __ATOMIC_RELEASE);
  cpus_online = 1;

  printk("atto: cpu%u online lapic=%u\n", 0U, (unsigned int)cpus[0].lapic_id);

  for (index = 1; index < cpu_total; index++) {
    printk("atto: starting cpu%u lapic=%u\n", (unsigned int)index,
           (unsigned int)cpus[index].lapic_id);
    if (!start_ap(&cpus[index])) {
      printk("atto: cpu%u lapic=%u offline\n", (unsigned int)index,
             (unsigned int)cpus[index].lapic_id);
      __atomic_store_n(&cpus[index].online, 0, __ATOMIC_RELEASE);
    }
  }

  printk("atto: smp online=%u/%u\n", (unsigned int)cpu_online_count(),
         (unsigned int)cpu_total);
}

void ipi_reschedule_handler(void) {
  lapic_eoi();
  schedule();
}

void ipi_tlb_handler(void) {
  smp_tlb_shootdown_handler();
  lapic_eoi();
}

void ipi_call_handler_c(void) {
  smp_call_handler();
  lapic_eoi();
}
