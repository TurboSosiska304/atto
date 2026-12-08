# Job control

atto implements minimal POSIX-style job control for the single console tty and
the atto startup shell (`/bin/sh`).

## Process groups and sessions

- `struct task_proc` carries `pgid` and `sid` (inherited across `fork` and
  shared by threads in the same process group/thread group).
- The first user process becomes session leader, process-group leader, and
  owner of the controlling console (`tty_sid`/foreground pgrp).
- `setpgid(pid, pgid)` validates same-session membership, rejects session
  leaders and cross-session moves, and allows joining an existing process group
  in the same session or creating `pgid == pid`.
- `getpgid`/`getpgrp`/`setsid`/`getsid` are implemented. `setsid` creates a new
  session and process group and detaches the calling process from the
  controlling console when it owns it.

## Controlling terminal and foreground group

The console serial/PS/2 path is the only terminal. Global tty state tracks the
controlling session and foreground process group.

- `TIOCGPGRP` returns the foreground process group.
- `TIOCSPGRP` sets the foreground process group for the controlling session.
  The implementation is minimal: same-session callers may change it; it does not
  model full POSIX `SIGTTOU`/ignore/block behavior.
- Background reads (`console_read` when the caller is not in the foreground
  process group) send `SIGTTIN` to the caller's process group and retry/block.
- Ctrl-Z (`0x1a`) is intercepted in console input injection and sends `SIGTSTP`
  to the foreground process group. The character is not queued as normal input.
- Background writes are not stopped with `SIGTTOU` in this minimal console
  model.

## Stop and continue

- Default stop signals: `SIGSTOP`, `SIGTSTP`, `SIGTTIN`, `SIGTTOU`.
  `SIGSTOP` is uncatchable; the others stop by default unless caught/ignored.
- `SIGCONT` continues a stopped process group. When a handler is installed, the
  continuation still happens and `SIGCONT` is queued for handler delivery.
- Stopped tasks are removed from runnable scheduling (`TASK_STOPPED`) until
  continued. Stopping a running task parks it at syscall/signal-delivery
  boundaries.
- `wait4` reports exited children and supports `WNOHANG`, `WUNTRACED`, and
  `WCONTINUED` (status encoding: stop `((sig<<8)|0x7f)`, continue `0xffff`).
  `kill(0, sig)` and `kill(-pgid, sig)` target the caller/current process group
  or the named process group.

## Shell

`/bin/sh` remains the atto shell and adds minimal job control:

- ignores `SIGTSTP`/`SIGTTIN`/`SIGTTOU` in the shell;
- runs external commands in their own process group and makes foreground jobs
  the terminal foreground group;
- supports background `cmd &`, `jobs`, `fg [%n]`, and `bg [%n]`;
- reclaims the terminal after a foreground job stops or exits.

## Test

`tools/job-control-check.sh <atto.iso>` boots QEMU with a serial log and HMP
unix monitor, types `jobtest` through `sendkey`, waits for the ready/tick
markers, sends `ctrl-z`, verifies shell stop/job reporting, resumes with `bg`,
checks running job state, returns with `fg`, stops again, kills the job, and
confirms clean halt.

`user/jobtest.c` prints `JOBTEST_READY pid=... pgid=... sid=...`, handles
`SIGCONT`/`SIGTSTP` with markers, and ticks periodically.

## Limitations

- No full termios line discipline/canonical mode; Ctrl-Z is handled as a fixed
  console control character.
- `SIGTTOU` background-write policy and orphaned process-group rules are
  minimal.
- Only the console is a controlling terminal; no PTYs.
- Real X1 validation is pending.
