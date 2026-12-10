#!/usr/bin/env bash
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
tmp="$(mktemp -d "${TMPDIR:-/tmp}/atto-iwl-fw.XXXXXX")"
trap 'rm -rf "$tmp"' EXIT

mkdir -p "$tmp/src" "$tmp/root"
printf 'fake-ucode' > "$tmp/src/iwlwifi-8265-36.ucode"

"$ROOT/tools/install-iwlwifi-firmware.sh" \
  "$tmp/src/iwlwifi-8265-36.ucode" "$tmp/root" "iwlwifi-8265-36.ucode"

test -f "$tmp/root/lib/firmware/iwlwifi-8265-36.ucode"
cmp -s "$tmp/src/iwlwifi-8265-36.ucode" \
  "$tmp/root/lib/firmware/iwlwifi-8265-36.ucode"

# .zst path
if command -v zstd >/dev/null 2>&1; then
  zstd -q -c "$tmp/src/iwlwifi-8265-36.ucode" > "$tmp/src/iwlwifi-8265-36.ucode.zst"
  rm -rf "$tmp/root2"
  mkdir -p "$tmp/root2"
  "$ROOT/tools/install-iwlwifi-firmware.sh" \
    "$tmp/src/iwlwifi-8265-36.ucode.zst" "$tmp/root2" "iwlwifi-8265-36.ucode"
  cmp -s "$tmp/src/iwlwifi-8265-36.ucode" \
    "$tmp/root2/lib/firmware/iwlwifi-8265-36.ucode"
fi

echo "iwl8265-fw-install-test: ok"
