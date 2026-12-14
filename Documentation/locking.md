# Locking

This document records the lock ordering and the small set of rules the
kernel relies on for SMP correctness.

## Lock classes

- `run_queue.lock` (per CPU): protects the run queue list, depth and the
  scheduling state transitions that enqueue/dequeue tasks (READY/BLOCKED
  for wake/sleep). The normal wake, enqueue and dequeue paths take only
  the target CPU run queue lock.
- `sched_lock` (global): protects the task list (`all_tasks`), pid
  allocation, the futex waiter list and process-group/signal scans that
  walk `all_tasks`. It is not taken by `schedule()` or by
  `sched_enqueue()`.
- `wait_queue.lock`: protects a wait-queue head/tail list.
- `reap_lock` (global): serialises the deferred task free claim.
- per-object locks (`task_proc.lock`, `task_files.lock`,
  `task_signals.lock`, `task_mm->lock`, VFS/page-cache locks, etc.).

## Ordering

Allowed nesting:

1. `wait_queue.lock` -> `run_queue.lock` (sleep path blocks the current
   task under both locks, then schedules with the runqueue lock held).
2. `sched_lock` -> `run_queue.lock` (signal/stop/continue/futex paths
   that inspect global task state and then make a task runnable).

Forbidden:

- taking `sched_lock` while holding any `run_queue.lock`;
- taking any `run_queue.lock` while holding a different CPU's
  `run_queue.lock` (cross-CPU stealing is therefore not done under both
  locks).

## Sleep/wakeup rule

`wait_queue_wait()` enqueues the current task on the wait queue, sets its
state to `TASK_BLOCKED`, and calls `schedule_locked()` while still
holding the local runqueue lock. A waker takes the wait-queue lock to
remove the task, then takes the task's runqueue lock to make it runnable.
Holding the runqueue lock across the block-to-schedule transition closes
the lost-wakeup / double-run window.

## Deferred free

Task kernel stacks and `struct task` objects are not freed while a CPU may
still be running on them. `task_reap()` detaches the task from
`all_tasks`, releases file/mm/signal/proc resources, and marks the task
detached. The actual stack/struct free happens only when `on_cpu < 0`:

- by the reaper if the task is already off CPU; or
- by `sched_switch()`'s post-context-switch path on the CPU that resumed
  after switching away from the dead task.

This closes the exit/wait4 race where one CPU could reap a zombie while
another CPU was still executing on its kernel stack.

## Counters

`/sys/kernel/debug/scheduler/tasks` reports per-CPU runqueue depth,
context switches, wakeups and migrations. `/sys/kernel/debug/locks/state`
reports spinlock acquisition/contention counters for the core scheduler
locks.
