# Audio

atto has a minimal Intel HDA output driver for QEMU's `intel-hda` controller
with an `hda-duplex` codec.

## Scope

- PCI device `8086:2668` (ICH6 HDA).
- BAR0 MMIO, controller reset, immediate command interface.
- Codec discovery, function group and widget scan, first audio-output DAC and
  output-capable pin.
- Unmute and output-enable the DAC/pin path.
- One output stream, 48 kHz, 16-bit, stereo.
- One BDL entry pointing at a DMA buffer.
- A built-in 440 Hz square-wave test tone, gated by `ATTO_TEST_AUDIO`.

The driver intentionally does not implement CORB/RIRB rings, interrupts,
position-buffer DMA, recording, mixer state, volume control, multiple streams,
or real hardware quirks.

## Build and test

Normal builds probe the controller and codec but stay quiet:

```sh
cmake --preset x86_64-debug
cmake --build --preset x86_64-debug
```

The audio check configures a separate temporary build with the self-test on,
boots QEMU with a null audio backend, and verifies the codec and stream
markers:

```sh
./tools/audio-check.sh build/x86_64-debug/atto.iso
```

Underlying QEMU devices:

```text
-audiodev none,id=snd0
-device intel-hda
-device hda-duplex,audiodev=snd0
```

Expected serial markers:

```text
atto: hda codec vendor=... afg=... dac=... pin=...
atto: hda tone done
```

The check proves that the controller, codec path, stream descriptor, and DMA
buffer were programmed and that the stream advanced. It does not prove that a
physical speaker produced sound.

## Future work

- CORB/RIRB and interrupts.
- A userland audio device with write/ioctl and format negotiation.
- Mixer and volume controls, recording, and multiple streams.
- AC'97 and USB audio class devices.
