/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/boot.h>
#include <atto/console.h>
#include <atto/cpu.h>
#include <atto/idt.h>
#include <atto/panic.h>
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

  idt_init();
  printk("atto: idt loaded\n");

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
