#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

bridge=atto-br0
tap=atto-tap0
address=10.0.2.2/24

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

if ip link show "$bridge" >/dev/null 2>&1; then
  echo "l2-setup: $bridge already exists"
  exit 0
fi

sudo_cmd ip link add "$bridge" type bridge
sudo_cmd ip addr add "$address" dev "$bridge"
sudo_cmd ip link set "$bridge" up
sudo_cmd ip tuntap add dev "$tap" mode tap user "$(id -un)"
sudo_cmd ip link set "$tap" master "$bridge"
sudo_cmd ip link set "$tap" up

echo "l2-setup: $bridge $address, tap $tap ready"
