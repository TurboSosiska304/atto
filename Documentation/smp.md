# SMP (first milestone)

This document describes the first SMP foundation in atto. It is a bring-up
milestone, not the full 0.2.0 SMP release.

## Status

Implemented:

- Limine RSDP request and `boot_info.rsdp_address`.
- ACPI RSDP/XSDT/RSDT/MADT parsing.
- MADT CPU and IOAPIC enumeration.
- Per-CPU `struct cpu_local` with CPU index, LAPIC ID, kernel stack, current
  task, idle task, GDT/TSS state, and online flag.
- BSP per-CPU GDT/TSS/GS setup.
- LAPIC init for BSP and APs, timer ticks, EOI, and IPI send helpers.
- IPI vectors: reschedule (`0xfd`), TLB shootdown (`0xfe`), call-function
  (`0xff`).
- SMP-aware scheduler: global run queue protected by a scheduler spinlock,
  per-CPU current task, per-CPU idle tasks, and reschedule on timer ticks.
- Spinlock primitives with interrupt save/restore.
- Per-subsystem locking added for the physical allocator, slab allocator,
  IRQ registry, and VFS lookup/create/mount/stat/unlink paths.
- SMP QEMU check script.
- Live AP bring-up validated with `-smp 1`, `-smp 4`, and `-smp 8`.
- Per-CPU syscall stack/scratch via `%gs`, `swapgs` on syscall entry/exit,
  and per-AP EFER.SCE/STAR/LSTAR/FMASK setup.
- Short stress exercises spinlock contention, call-function IPIs, and TLB
  shootdowns across all online CPUs.

Limitations:

- IOAPICs are enumerated but legacy IOAPIC routing is not enabled yet.
- Network and some filesystem operations still need a narrower lock audit.
- `paging_switch()` always writes CR3, so switching between kernel tasks
  also flushes the TLB. A per-CPU CR3 cache is a later optimization.
- No CPU hotplug in this milestone.
- The hourly stress remains a release-candidate/nightly run, not a subagent
  development gate.

## FPU/SSE state

The kernel enables FPU/SSE for userland (`CR0.EM` clear, `CR0.MP` set,
`CR4.OSFXSR`/`CR4.OSXMMEXCPT` set) on BSP and APs.

Each task owns an aligned 512-byte FXSAVE/FXRSTOR area. `sched_switch()`
saves the outgoing task and restores the incoming task around
`context_switch()`. New tasks start from a deterministic default FPU image
(captured once with `fninit` + `fxsave`); fork/clone copy the parent's
current FPU state so threads/processes get independent FPU context.

Rules/limitations:

- Kernel code remains compiled with `-mno-sse -mno-mmx -mno-80387`; FPU state
  is managed only by scheduler inline asm (`fxsave`/`fxrstor`/`fninit`).
- No AVX/XSAVE/XRSTOR support yet. musl and userland tests must be built
  without AVX (`-mno-avx -mno-avx2` as needed; x86_64 SSE2 baseline is fine).
- FPU state is per task (including clone threads), not shared.

## Boot flow

1. Limine provides the RSDP pointer.
2. `acpi_parse()` validates RSDP and reads XSDT/RSDT to find MADT.
3. MADT provides LAPIC address, enabled CPU LAPIC IDs, and IOAPIC records.
4. `smp_init()` builds `cpu_local` entries, loads BSP per-CPU GDT/TSS, and
   sets GS MSRs.
5. For each non-BSP CPU, the kernel copies a trampoline to physical `0x8000`,
   prepares trampoline data, sends INIT/SIPI/SIPI, and waits for the AP to mark
   itself online.
6. APs load the kernel GDT/TSS, enable LAPIC, load IDT, start LAPIC timer,
   and enter the idle scheduler loop.

## Per-CPU layout

`struct cpu_local` (`include/atto/smp.h`) contains:

- `kernel_stack` / `user_rsp` (syscall/stack scratch)
- `self`, `cpu_index`, `lapic_id`, `online`
- `current_task`, `idle_task`
- per-CPU `gdt_cpu` (GDT, TSS, IST stacks)
- 16 KiB kernel stack

`cpu_local()` resolves the current CPU by LAPIC ID after SMP start.

## IPI vectors

- `0xfd` - reschedule: EOI then `schedule()`
- `0xfe` - TLB shootdown: flush local TLB then EOI
- `0xff` - call function: execute callback, decrement pending counter, EOI

## Scheduler model

The scheduler uses a global run queue protected by `sched_lock` (spinlock with
IRQ save/restore). Each CPU has its own `current_task` and idle task. Timer
ticks preempt the current task and call `schedule()`. New tasks are enqueued on
the global queue and can be picked up by any online CPU.

## Locking rules

- `sched_lock`: protects run queue, task list linkage, PID allocation, and
  task state transitions.
- `phys_lock`: protects buddy allocator free lists.
- `slab_lock`: protects slab caches/objects.
- `irq_lock`: protects IRQ handler registration table.
- `vfs_lock`: protects VFS name resolution and mutations.

Locks are taken with interrupts disabled (`spin_lock_irqsave`) when they may be
used from interrupt or scheduler context. The scheduler lock is held across
context switch and released by the resumed context.

## TLB shootdown

`paging_map_page()` invalidates the local TLB with `invlpg` for the current
CR3. `smp_tlb_shootdown()` broadcasts an IPI to other online CPUs; handlers
flush local TLB. Full CR3-targeted shootdown tracking is a follow-up.

## Tests

Build:

```sh
cmake -S . -B build -G Ninja -DCMAKE_C_COMPILER=clang
cmake --build build
```

Smoke (single CPU, default):

```sh
./tools/smoke.sh build/atto.iso boot
```

SMP check (short):

```sh
./tools/smp-check.sh build/atto.iso 1
./tools/smp-check.sh build/atto.iso 4
./tools/smp-check.sh build/atto.iso 8
```

Userland smoke with four CPUs:

```sh
ATTO_QEMU_SMP=4 ./tools/shell-check.sh build/atto.iso
```

SMP stress (short, development):

```sh
cmake -S . -B build-smp-test -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=cmake/x86_64-toolchain.cmake \
  -DCMAKE_BUILD_TYPE=Debug -DATTO_TEST_SMP=ON
cmake --build build-smp-test
timeout 60 qemu-system-x86_64 -M q35 -accel tcg -cpu max -smp 4 -m 2G \
  -cdrom build-smp-test/atto.iso -boot d -serial stdio -monitor none \
  -display none -no-reboot
```

One-hour stress (nightly/RC only; builds its own temporary image):

```sh
./tools/smp-check.sh build/atto.iso 4 --long
```

Expected markers:

- `atto: acpi lapic=...`
- `atto: cpu0 online ...`
- `atto: smp online=...`
- `atto: smp stress ok` (SMP test build)

Long one-hour stress mode is built with `ATTO_TEST_SMP_LONG` and is reserved
for the nightly 00:00 MSK full build and for release candidates/major
releases. Development commits use the short run; subagents are not blocked on
the hourly run.
