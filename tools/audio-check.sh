#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

if [ "$#" -lt 1 ]; then
  echo "usage: $0 <atto.iso>" >&2
  exit 2
fi

# The ISO argument is accepted for CMake target compatibility. The audio
# self-test requires a dedicated build with ATTO_TEST_AUDIO=ON and captures
# the generated waveform through QEMU's wav backend.
src=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
build=$(mktemp -d "${TMPDIR:-/tmp}/atto-audio.XXXXXX")
log=$(mktemp)
wav=$(mktemp "${TMPDIR:-/tmp}/atto-audio.XXXXXX.wav")

cleanup() {
  rm -rf "$build"
  rm -f "$log" "$wav"
}
trap cleanup EXIT HUP INT TERM

limine="$src/external/limine"
if [ ! -d "$limine" ]; then
  limine="$src/.limine"
fi

CC_BIN="${CC:-clang}"
cmake -S "$src" -B "$build" -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$src/cmake/x86_64-toolchain.cmake" \
  -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_C_COMPILER="$CC_BIN" \
  -DATTO_TEST_AUDIO=ON \
  -DATTO_LIMINE_DIR="$limine" >/dev/null
cmake --build "$build" --target iso >/dev/null

qemu-system-x86_64 \
  -M q35 \
  -accel tcg \
  -cpu max \
  -m 2G \
  -cdrom "$build/atto.iso" \
  -boot d \
  -serial "file:$log" \
  -monitor none \
  -display none \
  -no-reboot \
  -audiodev "wav,id=snd0,path=$wav" \
  -device intel-hda \
  -device hda-output,audiodev=snd0,mixer=off >/dev/null 2>&1 &
qpid=$!

elapsed=0
while [ "$elapsed" -lt 60 ]; do
  if grep -q "atto: hda minuet done" "$log" 2>/dev/null; then
    sleep 1
    break
  fi
  if ! kill -0 "$qpid" 2>/dev/null; then
    break
  fi
  sleep 1
  elapsed=$((elapsed + 1))
done

kill "$qpid" 2>/dev/null || true
wait "$qpid" 2>/dev/null || true

for marker in \
  "atto: hda codec " \
  "atto: hda minuet notes=" \
  "atto: hda minuet done"; do
  if ! grep -q "$marker" "$log"; then
    echo "audio-check: missing marker: $marker" >&2
    cat "$log" >&2
    exit 1
  fi
done

python3 - "$wav" <<'PY'
import math
import struct
import sys
import wave

path = sys.argv[1]


def repair_wav(path):
    b = bytearray(open(path, 'rb').read())
    if len(b) < 44 or b[:4] != b'RIFF' or b[8:12] != b'WAVE':
        return False
    # Fix zeroed chunk sizes left by a killed QEMU.
    off = 12
    data_size_off = None
    data_off = None
    while off + 8 <= len(b):
        chunk_id = b[off:off + 4]
        chunk_sz = struct.unpack_from('<I', b, off + 4)[0]
        if chunk_id == b'data':
            data_size_off = off + 4
            data_off = off + 8
            if chunk_sz == 0:
                chunk_sz = len(b) - data_off
                struct.pack_into('<I', b, data_size_off, chunk_sz)
            break
        if chunk_sz == 0:
            break
        off += 8 + chunk_sz + (chunk_sz & 1)
    if data_off is None:
        data_size_off = 40
        data_off = 44
        if len(b) < data_off:
            return False
        struct.pack_into('<I', b, data_size_off, len(b) - data_off)
    struct.pack_into('<I', b, 4, len(b) - 8)
    open(path, 'wb').write(b)
    return True


if not repair_wav(path):
    print('audio-check: invalid WAV: missing RIFF/WAVE header', file=sys.stderr)
    sys.exit(1)

try:
    wf = wave.open(path, 'rb')
except Exception as e:
    print('audio-check: invalid WAV: %s' % e, file=sys.stderr)
    sys.exit(1)

channels = wf.getnchannels()
rate = wf.getframerate()
width = wf.getsampwidth()
frames = wf.getnframes()
duration = frames / float(rate) if rate else 0.0

if channels != 2 or width != 2 or rate not in (44100, 48000):
    print('audio-check: unexpected format channels=%d width=%d rate=%d' %
          (channels, width, rate), file=sys.stderr)
    sys.exit(1)

if duration < 14.0:
    print('audio-check: audio too short: %.2fs' % duration, file=sys.stderr)
    sys.exit(1)

data = wf.readframes(frames)
wf.close()

samples = struct.unpack('<' + 'h' * (len(data) // 2), data)
# Left channel only for analysis.
left = samples[0::2]

# Non-silence check.
rms_total = 0.0
step = 480
count = 0
for i in range(0, len(left), step):
    chunk = left[i:i + step]
    if not chunk:
        continue
    s = 0.0
    for v in chunk:
        s += float(v) * float(v)
    rms_total += math.sqrt(s / len(chunk))
    count += 1
avg_rms = rms_total / count if count else 0.0
if avg_rms < 500.0:
    print('audio-check: audio too quiet: avg_rms=%.1f' % avg_rms,
          file=sys.stderr)
    sys.exit(1)

# Goertzel-based pitch detection over 100 ms windows.
window = rate // 10
hop = window

# Candidate frequencies: notes used in the minuet.
candidates = [
    ('F#4', 370),
    ('G4', 392),
    ('A4', 440),
    ('B4', 494),
    ('C5', 523),
    ('D5', 587),
    ('E5', 659),
    ('F#5', 740),
    ('G5', 784),
]


def goertzel(buf, target, sr):
    n = len(buf)
    if n == 0:
        return 0.0
    k = int(0.5 + (n * target) / sr)
    w = (2.0 * math.pi / n) * k
    coeff = 2.0 * math.cos(w)
    s_prev = 0.0
    s_prev2 = 0.0
    for x in buf:
        s = x + coeff * s_prev - s_prev2
        s_prev2 = s_prev
        s_prev = s
    power = s_prev2 * s_prev2 + s_prev * s_prev - coeff * s_prev * s_prev2
    return power / (n * n)

detected = []
for start in range(0, len(left) - window, hop):
    buf = left[start:start + window]
    # Skip silent windows.
    s = 0.0
    for v in buf:
        s += float(v) * float(v)
    rms = math.sqrt(s / len(buf))
    if rms < 300.0:
        name = 'REST'
    else:
        best_name = None
        best_power = 0.0
        second = 0.0
        for name, hz in candidates:
            p = goertzel(buf, hz, rate)
            if p > best_power:
                second = best_power
                best_name = name
                best_power = p
            elif p > second:
                second = p
        # Require a clear dominant pitch.
        if best_name is None or best_power < 1000.0 or best_power < second * 1.2:
            name = 'UNK'
        else:
            name = best_name
    if not detected or detected[-1] != name:
        detected.append(name)

# Collapse out UNKNOWN/REST for sequence checking but keep order.
notes = [n for n in detected if n not in ('REST', 'UNK')]

# Expected distinct pitches in order (first occurrences in the minuet).
expected = ['D5', 'G4', 'A4', 'B4', 'C5', 'E5', 'F#5', 'G5']
pos = 0
for n in notes:
    if pos < len(expected) and n == expected[pos]:
        pos += 1

if pos < len(expected):
    print('audio-check: pitch sequence mismatch', file=sys.stderr)
    print('  expected in order: %s' % ' '.join(expected), file=sys.stderr)
    print('  matched: %d/%d' % (pos, len(expected)), file=sys.stderr)
    print('  detected: %s' % ' '.join(notes[:60]), file=sys.stderr)
    sys.exit(1)

# Also verify we saw a reasonable number of note changes.
if len(notes) < 20:
    print('audio-check: too few note segments: %d' % len(notes),
          file=sys.stderr)
    print('  detected: %s' % ' '.join(notes), file=sys.stderr)
    sys.exit(1)

print('audio-check: wav ok duration=%.2fs avg_rms=%.1f notes=%d matched=%d/%d' %
      (duration, avg_rms, len(notes), pos, len(expected)))
PY

echo "audio-check: passed"
