#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

bridge=atto-br0
tap=atto-tap0

sudo_cmd() {
  if [ "$(id -u)" -eq 0 ]; then
    "$@"
    return
  fi
  if [ -n "${ATTO_SUDO_PASSWORD_FILE:-}" ]; then
    password=$(sed -n 's/^pass://p' "$ATTO_SUDO_PASSWORD_FILE")
    printf '%s\n' "$password" | sudo -S -p '' "$@"
    return
  fi
  sudo "$@"
}

sudo_cmd ip link del "$tap" 2>/dev/null || true
sudo_cmd ip link del "$bridge" 2>/dev/null || true
echo "l2-teardown: done"
