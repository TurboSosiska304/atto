# Audio

atto has a minimal Intel HDA output driver for QEMU's `intel-hda` controller
with an `hda-duplex` codec.

## Scope

- PCI device `8086:2668` (ICH6 HDA).
- BAR0 MMIO, controller reset, immediate command interface.
- Codec discovery, function group and widget scan, first audio-output DAC and
  output-capable pin.
- Unmute and output-enable the DAC/pin path.
- One output stream, 48 kHz, 16-bit, stereo (signed little-endian PCM).
- Two BDL entries forming a 64 KiB ring (2 x 8192 frames).
- A built-in Bach Minuet in G major (BWV Anh. 114, public domain; commonly
  attributed to Christian Petzold) sequenced at 120 BPM in 3/4, about 15
  seconds (10 bars, 40 notes).
- Test playback is gated by `ATTO_TEST_AUDIO`.

The driver intentionally does not implement CORB/RIRB rings, interrupts,
position-buffer DMA, recording, mixer state, volume control, multiple streams,
or real hardware quirks.

## Melody and synthesis

The melody is a note table (`frequency in Hz, duration in ms`) rendered on the
fly. Pitches use equal temperament with A4 = 440 Hz. Samples are generated with
a 256-entry sine table and a 5 ms linear attack/release envelope to avoid
clicks. The peak amplitude is below full scale so the signal does not clip.

The sequencer advances monotonically through the note table and renders silence
after the final note so the DMA ring can drain cleanly.

## Streaming design

A 15 second 48 kHz 16-bit stereo stream is ~2.75 MiB, so the driver does not
allocate one contiguous 15 s buffer. Instead it allocates a 2-entry BDL ring
(32 KiB per entry, 64 KiB total, 171 ms per chunk) and refills the chunk the
hardware is not currently reading.

Playback is polled from boot context. Interrupts are enabled during the bounded
wait so device interrupts can be serviced while the stream plays; the loop
polls LPIB every 100 us and is limited by a 20 s timeout. The stream is stopped
after the DMA position passes the rendered melody plus a small tail.

## Build and test

Normal builds probe the controller and codec but stay quiet:

```sh
cmake --preset x86_64-debug
cmake --build --preset x86_64-debug
```

The audio check builds a temporary `ATTO_TEST_AUDIO=ON` image, boots QEMU with
a WAV audio backend, waits for the completion marker, and analyzes the captured
WAV:

```sh
./tools/audio-check.sh build/x86_64-debug/atto.iso
```

Underlying QEMU devices:

```text
-audiodev wav,id=snd0,path=<file>
-device intel-hda
-device hda-duplex,audiodev=snd0
```

Expected serial markers:

```text
atto: hda codec vendor=... afg=... dac=... pin=...
atto: hda minuet notes=40 ms=15000
atto: hda minuet done
```

The WAV check requires a valid 48 kHz 16-bit stereo PCM file, at least 14
seconds of audio, non-silence, and at least 8 distinct expected note pitches in
order (Goertzel-based detection, no NumPy dependency). It proves the controller,
codec path, BDL/DMA ring, and synthesized note sequence were programmed and
captured; it does not prove that physical speakers produced sound.

## Real hardware

Real ThinkPad X1 Carbon Gen 6 (Intel HDA / Realtek codec) validation is
pending. The driver uses the minimal QEMU-proven ICH6 path and should be
treated as experimental on real hardware.

## Future work

- CORB/RIRB and interrupts.
- A userland audio device with write/ioctl and format negotiation.
- Mixer and volume controls, recording, and multiple streams.
- AC'97 and USB audio class devices.
