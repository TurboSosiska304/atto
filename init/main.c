/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/boot.h>
#include <atto/console.h>
#include <atto/cpu.h>
#include <atto/idt.h>
#include <atto/panic.h>
#include <atto/phys.h>
#include <atto/printk.h>

#include <stdint.h>

void kernel_main(const struct boot_info *info) {
  console_init();
  printk("atto: booted\n");

  if (info->hhdm_available)
    printk("atto: hhdm offset=%p\n", (void *)info->hhdm_offset);
  else
    printk("atto: hhdm unavailable\n");

  printk("atto: memmap entries=%u\n", (unsigned int)info->memmap_entries);
  printk("atto: framebuffers=%u\n", (unsigned int)info->framebuffer_count);

#ifdef CONFIG_ATTO_DEBUG_MEMMAP
  for (uint64_t index = 0; index < info->memmap_entries; index++) {
    const struct boot_memory_entry *entry = &info->memmap[index];

    printk("atto: memmap[%u] base=%p length=%p type=%u\n", (unsigned int)index,
           (void *)entry->base, (void *)entry->length,
           (unsigned int)entry->type);
  }
#endif

  idt_init();
  printk("atto: idt loaded\n");

  printk("atto: usable memory=%u MiB\n",
         (unsigned int)(phys_total_usable(info) >> 20));

  if (!phys_alloc_init(info))
    panic("no usable physical memory");

  {
    uint64_t page = phys_alloc_page();
    volatile uint64_t *probe;

    if (page == 0)
      panic("physical page allocation failed");

    probe = phys_to_virt(page);
    *probe = 0x6174746fULL;
    if (*probe != 0x6174746fULL)
      panic("HHDM probe failed for page=%p", (void *)page);

    printk("atto: first page=%p\n", (void *)page);
  }

#ifdef CONFIG_ATTO_TEST_PANIC
  panic("panic self-test");
#endif

#ifdef CONFIG_ATTO_TEST_EXCEPTION
  {
    volatile uint64_t *null_pointer = (volatile uint64_t *)0;

    *null_pointer = 0;
  }
#endif

  printk("atto: halting\n");
  cpu_halt_forever();
}
