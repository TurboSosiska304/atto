# Multiplexing (0.6)

This note describes the 0.6 multiplexing primitives.

## Descriptor readiness

`file_poll(file, events)` is the common readiness probe for descriptor types.
It is used by `poll`/`ppoll`/`select`/`pselect6` and by epoll readiness
collection. Regular files and block/GPU descriptors report ready for read/write
as simple non-blocking descriptors. Pipes, sockets, eventfd and timerfd report
state-specific readiness and hangup/error conditions.

## poll/select

`poll` copies a small user `pollfd` array, probes each fd, and sleeps until a
ready fd, timeout, or signal-interruptible wake. `ppoll` accepts a `timespec`
timeout. `select`/`pselect6` use fd-set bitmasks (up to 64 fds) over the same
`file_poll` probe.

Timeouts are converted to scheduler ticks. A zero timeout polls once.
Interrupted waits return `EINTR`.

## eventfd

`eventfd` stores a 64-bit counter. Reads return the counter (or 1 in semaphore
mode) and decrement it. Writes add to the counter and fail with `EINVAL` on
overflow sentinel or `EAGAIN` when the add would overflow the allowed range.
The wait queue is woken on successful read/write and on close.

## timerfd

`timerfd` tracks a monotonic/realtime clock id, next expiration tick,
interval, and accumulated expirations. `timerfd_settime` arms/disarms the
timer; absolute mode is accepted. Reads return the expiration count as a
64-bit value. Poll/read wake when expirations are available.

## epoll

`epoll` keeps a fixed table of watches (`fd`, `events`, `data`, file ref).
`epoll_ctl` validates operations and rejects unsupported `EPOLLET` and
`EPOLLONESHOT` flags with `EINVAL`. `epoll_wait`/`epoll_pwait` collect ready
events by probing watched files. If no events are ready, the call sleeps in
tick-sized intervals until timeout or interruption.

This is intentionally level-triggered and simple. It does not yet register
epoll watches directly with underlying object wait queues.
