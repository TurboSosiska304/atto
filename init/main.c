/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/acpi.h>
#include <atto/acpi_ec.h>
#include <atto/acpi_pm.h>
#include <atto/acpi_sci.h>
#include <atto/ahci.h>
#include <atto/ao.h>
#include <atto/audio.h>
#include <atto/block.h>
#include <atto/boot.h>
#include <atto/console.h>
#include <atto/cpu.h>
#include <atto/e1000.h>
#ifdef CONFIG_ATTO_IWLWIFI
#include <atto/iwl8265.h>
#endif
#include <atto/debugfs.h>
#include <atto/ext2.h>
#include <atto/fault_inject.h>
#include <atto/fs.h>
#include <atto/gdt.h>
#include <atto/i2c_hid.h>
#include <atto/i915.h>
#include <atto/initramfs.h>
#include <atto/interrupts.h>
#include <atto/ioapic.h>
#include <atto/kasan.h>
#include <atto/lapic.h>
#include <atto/lockdep.h>
#include <atto/net.h>
#include <atto/nvme.h>
#include <atto/page_cache.h>
#include <atto/paging.h>
#include <atto/panic.h>
#include <atto/partition.h>
#include <atto/pci.h>
#include <atto/phys.h>
#include <atto/printk.h>
#include <atto/procfs.h>
#include <atto/ps2.h>
#include <atto/ps2_mouse.h>
#include <atto/sched.h>
#include <atto/slab.h>
#include <atto/smp.h>
#include <atto/spinlock.h>
#include <atto/string.h>
#include <atto/syscall.h>
#include <atto/trace.h>
#include <atto/user.h>
#include <atto/vfs.h>
#include <atto/virtio_gpu.h>
#include <atto/virtio_net.h>
#include <atto/workqueue.h>
#ifdef CONFIG_ATTO_WIFI_SIM
#include <atto/wifi_sim.h>
#endif
#include <atto/xhci.h>

#include <stddef.h>
#include <stdint.h>

static volatile unsigned int workers_done;

static void worker(void *arg) {
  printk("atto: worker %s\n", (const char *)arg);
  workers_done++;
  task_exit(0);
}

#ifdef CONFIG_ATTO_TEST_SMP
static volatile uint64_t smp_counter;
static struct spinlock smp_test_lock = SPINLOCK_INIT("smp_test");
static volatile uint32_t smp_test_done;

static void smp_test_call(void *arg) {
  uint64_t *value = arg;

  __atomic_fetch_add(value, 1, __ATOMIC_RELAXED);
}

static void smp_test_worker(void *arg) {
  uint32_t loops = (uint32_t)(uintptr_t)arg;
  uint32_t i;

  for (i = 0; i < loops; i++) {
    uint64_t flags = spin_lock_irqsave(&smp_test_lock);
    smp_counter++;
    spin_unlock_irqrestore(&smp_test_lock, flags);
    if ((i & 0x3ffU) == 0)
      schedule();
  }

  __atomic_fetch_add(&smp_test_done, 1, __ATOMIC_ACQ_REL);
  task_exit(0);
}

static void smp_self_test(void) {
  uint64_t start = lapic_timer_ticks();
  uint64_t last = start;
  uint64_t call_counter = 0;
  uint32_t cpus = cpu_online_count();
  uint32_t i;
  uint32_t seconds = 5;

#ifdef CONFIG_ATTO_TEST_SMP_LONG
  seconds = 3600;
#endif

  printk("atto: smp test start cpus=%u seconds=%u\n", (unsigned int)cpus,
         (unsigned int)seconds);

  smp_counter = 0;
  smp_test_done = 0;
  for (i = 0; i < 4; i++) {
    if (task_create("smpw", smp_test_worker, (void *)(uintptr_t)200000U, 2) ==
        NULL)
      panic("smp test task create failed");
  }

  while (lapic_timer_ticks() - start < (uint64_t)seconds * 100ULL) {
    uint64_t now = lapic_timer_ticks();

    smp_call_function(smp_test_call, &call_counter);
    smp_tlb_shootdown(task_current_cr3());
    if (now != last) {
      last = now;
      schedule();
    }
    cpu_enable_interrupts();
    cpu_wait_for_interrupt();
    cpu_disable_interrupts();
  }

  while (__atomic_load_n(&smp_test_done, __ATOMIC_ACQUIRE) < 4)
    schedule();

  printk("atto: smp counter=%u calls=%u\n", (unsigned int)smp_counter,
         (unsigned int)call_counter);
  printk("atto: smp stress ok\n");
}
#endif

void kernel_main(const struct boot_info *info) {
  console_init(info);
  ps2_init();
  (void)ps2_mouse_init();
  paging_init();
  printk("atto: booted\n");
  printk("atto: build commit=%s aml=%s rust=%s fw=%s\n", ATTO_BUILD_COMMIT,
         ATTO_BUILD_AML, ATTO_BUILD_RUST, ATTO_BUILD_FW);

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
  kasan_init();
  lockdep_init();
  trace_init();
  fault_inject_init();
#ifdef CONFIG_ATTO_DEBUG_SELFTEST
  if (!kasan_selftest())
    printk("atto: kasan selftest failed\n");
  if (!lockdep_selftest())
    printk("atto: lockdep selftest failed\n");
  if (!trace_selftest())
    printk("atto: trace selftest failed\n");
  if (!fault_inject_selftest())
    printk("atto: fault inject selftest failed\n");
#endif
  if (!page_cache_kernel_init())
    printk("atto: page cache disabled (no memory)\n");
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

  paging_enforce_kernel_wx();
  paging_check_kernel_wx();

  if (!vfs_init())
    panic("vfs initialization failed");
  ps2_mouse_register_dev();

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
  ao_init();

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
  uint32_t timer_count = 0;

  if (lapic_available) {
    printk("atto: lapic id=%u version=0x%x\n", (unsigned int)lapic_id(),
           (unsigned int)lapic_version());
    timer_count = lapic_timer_calibrate();
    if (timer_count == 0)
      printk("atto: lapic timer using fallback count=%u\n",
             (unsigned int)lapic_timer_initial_count());
    if (ioapic_init(info))
      ps2_enable_irqs();
    else
      printk("atto: ioapic unavailable, ps2 polling\n");
  }

  if (pci_init())
    printk("atto: pci devices=%u\n", (unsigned int)pci_device_count());
  else
    printk("atto: no pci devices\n");

#ifdef CONFIG_ATTO_ACPI_POWER
  (void)acpi_ec_init();
  (void)acpi_sci_init();
  (void)acpi_pm_init();
#ifdef CONFIG_ATTO_ACPI_VERBOSE
  acpi_power_diag();
#endif
#endif
#if defined(CONFIG_ATTO_ACPI_POWER) && defined(CONFIG_ATTO_ACPI_VERBOSE)
  acpi_pm_diag();
#endif

  (void)i2c_hid_touchpad_init();

  net_init();
  (void)ahci_init();
  (void)nvme_init();
  (void)xhci_init();
  (void)e1000_init();
  (void)virtio_net_init();
#ifdef CONFIG_ATTO_WIFI_SIM
  (void)wifi_sim_init();
#endif
#ifdef CONFIG_ATTO_IWLWIFI
  (void)iwl8265_init();
#endif
  (void)i915_init();
  (void)virtio_gpu_init();
  if (hda_init()) {
#ifdef CONFIG_ATTO_TEST_AUDIO
    (void)hda_play_test_tone();
#endif
  }
  net_configure_default();
  net_print_devices();
#ifdef CONFIG_ATTO_WIFI_SIM_SELFTEST
  if (wifi_sim_run_selftest() != 0) {
    printk("atto: wifi-sim selftest FAILED\n");
  }
#endif
  partition_scan_all();
  block_publish_devices();
  block_print_devices();

  if (vfs_lookup("/proc") == NULL)
    (void)vfs_create("/proc", VFS_DIR);
  (void)procfs_mount("/proc");

  if (vfs_lookup("/sys") == NULL)
    (void)vfs_create("/sys", VFS_DIR);
  if (vfs_lookup("/sys/kernel") == NULL)
    (void)vfs_create("/sys/kernel", VFS_DIR);
  if (vfs_lookup("/sys/kernel/debug") == NULL)
    (void)vfs_create("/sys/kernel/debug", VFS_DIR);
  (void)debugfs_mount("/sys/kernel/debug");

  if (vfs_lookup("/mnt") == NULL)
    (void)vfs_create("/mnt", VFS_DIR);
  {
    struct block_device *device;

    for (device = block_first(); device != NULL; device = block_next(device)) {
      if (fs_mount_auto(device, "/mnt"))
        break;
    }
  }

  printk("atto: sched init\n");
  sched_init();
  if (!workqueue_init())
    printk("atto: workqueue disabled\n");
  else if (!workqueue_selftest())
    printk("atto: workqueue self-test FAILED\n");
  else
    page_cache_kernel_start_writeback();
  printk("atto: smp init\n");
  if (lapic_available)
    smp_init(info);
  else
    printk("atto: smp skipped (no lapic)\n");
  printk("atto: smp init done\n");

#ifdef CONFIG_ATTO_TEST_SMP
  if (lapic_available) {
    lapic_timer_start(lapic_timer_initial_count());
    cpu_enable_interrupts();
    smp_self_test();
    cpu_disable_interrupts();
    lapic_timer_stop();
    (void)vfs_sync();
    printk("atto: halting\n");
    cpu_halt_forever();
  }
#endif

  if (task_create("worker-a", worker, "a", 2) == NULL)
    panic("failed to create worker a");
  if (task_create("worker-b", worker, "b", 2) == NULL)
    panic("failed to create worker b");

  sched_check_stack_guard();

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
    lapic_timer_start(lapic_timer_initial_count());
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

  (void)vfs_sync();
  printk("atto: halting\n");
  cpu_halt_forever();
}
