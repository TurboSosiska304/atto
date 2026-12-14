# Signals

atto implements a minimal Linux x86_64-compatible signal model for user
processes.

## Delivery

Signals are queued as per-thread pending bits. `kill(pid, sig)` targets a
thread in the matching process (preferring a thread that does not block the
signal). `tgkill(tgid, tid, sig)` targets a specific thread.

Delivery is checked on return from syscalls to user mode. If a pending,
unblocked signal has a user handler, the kernel builds an `rt_sigframe` on the
user stack and transfers control to the handler. If no handler is installed,
default actions are applied:

- terminate: most signals (including `SIGSEGV`, `SIGTERM`, `SIGINT`, `SIGUSR1`)
- ignore: `SIGCHLD`, `SIGURG`, `SIGWINCH`
- `SIGKILL` and `SIGSTOP`: uncatchable; `SIGKILL` terminates

`SIGSTOP`/`SIGTSTP`/`SIGTTIN`/`SIGTTOU` stop defaults are not fully implemented;
they are currently treated as ignored unless a handler is installed.

## rt_sigframe layout

The frame follows the Linux x86_64 layout:

- `pretcode` (return address, points to restorer)
- `struct ucontext`
- `siginfo_t`
- FXSAVE `fpstate` image (512 bytes)

`ucontext.uc_mcontext` stores the interrupted general-purpose registers,
`rip`, `rsp`, `eflags`, segment selectors, and a pointer to `fpstate`.
`uc_sigmask` carries the blocked mask.

The handler is entered as:

- `rdi` = signal number
- `rsi` = pointer to `siginfo_t`
- `rdx` = pointer to `ucontext`
- `rsp` = frame address (`pretcode`)

`SA_SIGINFO` is accepted; handlers always receive Linux-style arguments.

## Restorer / rt_sigreturn

`rt_sigaction` accepts `SA_RESTORER`. For in-tree/legacy callers that do not
provide a restorer, the kernel installs a default restorer trampoline mapped at
`USER_SIGRETURN_TRAMPOLINE` (`0x900000`, RX user page, above the ASLR stack range) which executes:

```asm
mov $15, %eax   /* SYS_rt_sigreturn */
syscall
```

`rt_sigreturn` restores GPRs, `rip`/`rsp`/`rflags`, the saved signal mask, and
the saved FXSAVE state from the frame, then resumes user execution.

## Masks and flags

`rt_sigprocmask` supports `SIG_BLOCK`, `SIG_UNBLOCK`, and `SIG_SETMASK` with an
8-byte signal set. `SIGKILL` and `SIGSTOP` cannot be blocked.

Signal actions store `handler`, `flags`, `restorer`, and `sa_mask`. On delivery
the kernel applies `sa_mask`, adds the current signal unless `SA_NODEFER` is
set, and clears the action when `SA_RESETHAND` is set.

## Limitations

- Signals are delivered on syscall return to user mode; asynchronous delivery on
  arbitrary interrupt return to a userspace busy loop is not guaranteed.
- `sigaltstack` is not implemented.
- `SA_RESTART` is accepted but automatic syscall restart is not implemented.
- Stop/continue job control is implemented in minimal form (process groups,
  sessions, console foreground pgrp, `SIGSTOP`/`SIGTSTP`/`SIGTTIN`/`SIGTTOU`,
  `SIGCONT`, and `wait4` stop/continue reporting). Full tty line discipline,
  orphaned process-group rules, and PTYs are still out of scope. See
  `Documentation/job-control.md`.
- Signal queues are bitmask-based (no reliable queued-signal payload queue).
- Exception-generated `SIGSEGV` uses the default terminate action unless
  delivered through a supported return path.
