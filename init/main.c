/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/ahci.h>
#include <atto/audio.h>
#include <atto/block.h>
#include <atto/boot.h>
#include <atto/console.h>
#include <atto/cpu.h>
#include <atto/e1000.h>
#include <atto/ext2.h>
#include <atto/gdt.h>
#include <atto/initramfs.h>
#include <atto/interrupts.h>
#include <atto/lapic.h>
#include <atto/net.h>
#include <atto/nvme.h>
#include <atto/paging.h>
#include <atto/panic.h>
#include <atto/partition.h>
#include <atto/pci.h>
#include <atto/phys.h>
#include <atto/printk.h>
#include <atto/ps2.h>
#include <atto/ps2_mouse.h>
#include <atto/sched.h>
#include <atto/slab.h>
#include <atto/string.h>
#include <atto/syscall.h>
#include <atto/user.h>
#include <atto/vfs.h>
#include <atto/virtio_net.h>
#include <atto/xhci.h>

#include <stddef.h>
#include <stdint.h>

static volatile unsigned int workers_done;

static void worker(void *arg) {
  printk("atto: worker %s\n", (const char *)arg);
  workers_done++;
  task_exit(0);
}

void kernel_main(const struct boot_info *info) {
  console_init(info);
  ps2_init();
  (void)ps2_mouse_init();
  paging_init();
  printk("atto: booted\n");

  if (info->hhdm_available)
    printk("atto: hhdm offset=%p\n", (void *)info->hhdm_offset);
  else
    printk("atto: hhdm unavailable\n");

  printk("atto: memmap entries=%u\n", (unsigned int)info->memmap_entries);
  printk("atto: framebuffers=%u\n", (unsigned int)info->framebuffer_count);

  if (info->executable_virtual_base != 0) {
    uint64_t slide = info->executable_virtual_base - 0xffffffff80000000ULL;

    printk("atto: kaslr base=%p phys=%p slide=%p\n",
           (void *)info->executable_virtual_base,
           (void *)info->executable_physical_base, (void *)slide);
  } else {
    printk("atto: executable address unavailable\n");
  }

#ifdef CONFIG_ATTO_DEBUG_MEMMAP
  for (uint64_t index = 0; index < info->memmap_entries; index++) {
    const struct boot_memory_entry *entry = &info->memmap[index];

    printk("atto: memmap[%u] base=%p length=%p type=%u\n", (unsigned int)index,
           (void *)entry->base, (void *)entry->length,
           (unsigned int)entry->type);
  }
#endif

  gdt_init();
  printk("atto: gdt loaded\n");

  interrupts_init();
  printk("atto: idt loaded\n");

  syscall_init();

  cpu_enable_hardening();
  printk("atto: syscalls enabled, smep=%u smap=%u\n",
         (unsigned int)cpu_smep_enabled(), (unsigned int)cpu_smap_enabled());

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

    phys_free_page(page);
    if (phys_alloc_page() != page)
      panic("buddy allocator did not reuse the freed page");

    {
      uint64_t block = phys_alloc_order(2);

      if (block == 0)
        panic("buddy order allocation failed");

      phys_free_order(block, 2);
      if (phys_alloc_order(2) != block)
        panic("buddy allocator did not coalesce");

      phys_free_order(block, 2);
    }
  }

  slab_init();
  {
    void *objects[300];
    size_t index;

    for (index = 0; index < 300; index++) {
      objects[index] = kmalloc(32);
      if (objects[index] == NULL)
        panic("slab allocation failed");
      *(uint64_t *)objects[index] = 0x5a5a5a5a5a5a5a5aULL;
    }

    for (index = 0; index < 300; index++) {
      if (*(uint64_t *)objects[index] != 0x5a5a5a5a5a5a5a5aULL)
        panic("slab pattern mismatch");
      kfree(objects[index]);
    }
  }
  printk("atto: slab ready\n");

  if (!vfs_init())
    panic("vfs initialization failed");

  {
    struct vfs_node *file = vfs_create("/vfs-test.txt", VFS_FILE);
    struct vfs_node *directory;
    struct vfs_node *nested;
    const char *message = "hello atto\n";
    char buffer[32];
    int length;

    if (file == NULL)
      panic("vfs create failed");

    length = vfs_write(file, message, strlen(message), 0);
    if (length != (int)strlen(message))
      panic("vfs write failed");

    length = vfs_read(file, buffer, sizeof(buffer), 0);
    if (length != (int)strlen(message) ||
        memcmp(buffer, message, (size_t)length) != 0)
      panic("vfs read failed");

    directory = vfs_create("/dir", VFS_DIR);
    if (directory == NULL)
      panic("vfs directory create failed");

    nested = vfs_create("/dir/file", VFS_FILE);
    if (nested == NULL || vfs_lookup("/dir/file") != nested)
      panic("vfs lookup failed");

    if (vfs_write(nested, "nested", 6, 0) != 6)
      panic("vfs nested write failed");
  }
  printk("atto: vfs ready\n");

#ifdef CONFIG_ATTO_TEST_USB_HID
  {
    uint8_t report[8] = {0x02, 0, 0x04, 0, 0, 0, 0, 0};
    char out[8];
    size_t n = xhci_hid_report_to_ascii(report, out, sizeof(out));

    if (n == 1 && out[0] == 'A')
      printk("atto: usb hid parser ok\n");
    else
      printk("atto: usb hid parser failed n=%u c=%u\n", (unsigned int)n,
             (unsigned int)(n > 0 ? (uint8_t)out[0] : 0));
  }
#endif

  if (!initramfs_unpack(info))
    panic("initramfs unpack failed");

  {
    struct vfs_node *file = vfs_lookup("/hello.txt");
    const char *expected = "hello from initramfs\n";
    char buffer[32];
    int length;

    if (file == NULL)
      panic("initramfs hello.txt missing");

    length = vfs_read(file, buffer, sizeof(buffer), 0);
    if (length != (int)strlen(expected) ||
        memcmp(buffer, expected, (size_t)length) != 0)
      panic("initramfs hello.txt mismatch");
  }
  printk("atto: initramfs ready\n");

#ifdef CONFIG_ATTO_TEST_PANIC
  panic("panic self-test");
#endif

#ifdef CONFIG_ATTO_TEST_EXCEPTION
  {
    volatile uint64_t *null_pointer = (volatile uint64_t *)0;

    *null_pointer = 0;
  }
#endif

  bool lapic_available = lapic_init();

  if (lapic_available)
    printk("atto: lapic id=%u version=0x%x\n", (unsigned int)lapic_id(),
           (unsigned int)lapic_version());

  if (pci_init())
    printk("atto: pci devices=%u\n", (unsigned int)pci_device_count());
  else
    printk("atto: no pci devices\n");

  net_init();
  (void)ahci_init();
  (void)nvme_init();
  (void)xhci_init();
  (void)e1000_init();
  (void)virtio_net_init();
  if (hda_init()) {
#ifdef CONFIG_ATTO_TEST_AUDIO
    (void)hda_play_test_tone();
#endif
  }
  net_configure_default();
  net_print_devices();
  partition_scan_all();
  block_publish_devices();
  block_print_devices();

  if (vfs_lookup("/mnt") == NULL)
    (void)vfs_create("/mnt", VFS_DIR);
  {
    struct block_device *device;

    for (device = block_first(); device != NULL; device = block_next(device)) {
      if (ext2_mount(device, "/mnt"))
        break;
    }
  }

  sched_init();
  if (task_create("worker-a", worker, "a", 2) == NULL)
    panic("failed to create worker a");
  if (task_create("worker-b", worker, "b", 2) == NULL)
    panic("failed to create worker b");

  {
    uint64_t user_cr3;
    uint64_t user_entry;
    uint64_t user_stack;

    struct task *init_task;

    if (!user_load_init(&user_cr3, &user_entry, &user_stack))
      panic("failed to load /init");
    init_task = task_create_user("init", user_cr3, user_entry, user_stack, 4);
    if (init_task == NULL)
      panic("failed to create init task");
    task_set_init(init_task);
  }

  if (lapic_available) {
    lapic_timer_start(1000000);
    printk("atto: scheduler started\n");

    cpu_enable_interrupts();
    while (workers_done < 2 || !user_init_exited())
      cpu_wait_for_interrupt();
    cpu_disable_interrupts();
    lapic_timer_stop();

    printk("atto: scheduler done, ticks=%u\n",
           (unsigned int)lapic_timer_ticks());
  } else {
    printk("atto: lapic unavailable\n");
  }

  printk("atto: halting\n");
  cpu_halt_forever();
}
