# Timers

## LAPIC timer calibration

The x86_64 port uses the Local APIC timer as the periodic scheduler tick.
The timer runs from the LAPIC bus frequency, which is platform-dependent, so
the kernel calibrates it at boot instead of assuming a fixed initial count.

Calibration runs on the BSP after the LAPIC is mapped and before the
scheduler starts periodic ticks:

1. Save port `0x61` (speaker/NMI gate state).
2. Program PIT channel 2 in one-shot mode (mode 0, lobyte/hibyte, binary)
   with a count for 50 ms (`1193182 Hz * 50 / 1000`).
3. Raise the channel 2 gate with the speaker data bit cleared.
4. Start the LAPIC timer as a masked downcounter from `0xffffffff` with
   divide-by-16.
5. Poll PIT channel 2 output (`port 0x61` bit 5) until terminal count.
6. Read the LAPIC current count, compute elapsed LAPIC ticks, stop the LAPIC
   timer, and restore `port 0x61`.

The calibrated count for a 10 ms periodic tick (100 Hz) is:

```
count_per_tick = elapsed * 1000 / (50 * 100)
```

The kernel logs the measured bus frequency and count. The calibrated count is
reused for AP LAPIC timers because APs share the same LAPIC bus frequency on
supported SMP systems.

## Tick rate and conversions

The scheduler tick rate is fixed at `LAPIC_TIMER_HZ` (100 Hz). After
calibration, `lapic_timer_ticks()` advances at that real rate.

Kernel time conversions use the shared tick rate:

- `clock_gettime` / `gettimeofday` convert scheduler ticks to seconds and
  nanoseconds/microseconds with `LAPIC_TIMER_HZ`.
- `nanosleep` / `clock_nanosleep` convert user time intervals to tick
  deadlines with `LAPIC_TIMER_HZ`.
- Socket `SO_RCVTIMEO` / `SO_SNDTIMEO` convert timeval values to ticks with
  `LAPIC_TIMER_HZ`.
- DHCP retry, T1, T2, and lease expiry deadlines are computed from lease
  seconds using `LAPIC_TIMER_HZ`.

## Fallback and limits

If calibration cannot run or produces an invalid result, the kernel keeps the
legacy fallback initial count and logs a warning. In that case wall-clock
timeouts may drift from real time on platforms where the LAPIC bus frequency
does not match the fallback assumption.

Limits:

- Calibration uses PIT channel 2 only; channel 0 is not reprogrammed.
- The measurement is a short polling window with interrupts disabled.
- The tick rate is fixed to 100 Hz; the calibration adjusts the LAPIC initial
  count, not the scheduler quantum unit.
