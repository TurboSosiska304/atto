#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

bridge=atto-br0
tap=atto-tap0
address=10.0.2.2/24
address6=fec0::2/64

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

if ! ip link show "$bridge" >/dev/null 2>&1; then
  sudo_cmd ip link add "$bridge" type bridge
  sudo_cmd ip addr add "$address" dev "$bridge"
  sudo_cmd ip link set "$bridge" up
fi

# Neighbor Discovery uses multicast. A snooping bridge without an MLD querier
# may not forward the guest's Neighbor Solicitations to the host stack.
if [ "$(cat /sys/class/net/$bridge/bridge/multicast_snooping 2>/dev/null)" = "1" ]; then
  sudo_cmd sh -c "echo 0 > /sys/class/net/$bridge/bridge/multicast_snooping"
fi

if ! ip -6 addr show dev "$bridge" | grep -q "fec0::2/64"; then
  sudo_cmd ip -6 addr add "$address6" dev "$bridge" nodad || true
fi

# Some hosts do not auto-generate a link-local address on a bridge. Neighbor
# Advertisements must be sourced from one, so assign it explicitly.
if ! ip -6 addr show dev "$bridge" | grep -q "fe80::2/64"; then
  sudo_cmd ip -6 addr add fe80::2/64 dev "$bridge" nodad || true
fi

if ! ip link show "$tap" >/dev/null 2>&1; then
  sudo_cmd ip tuntap add dev "$tap" mode tap user "$(id -un)"
  sudo_cmd ip link set "$tap" master "$bridge"
  sudo_cmd ip link set "$tap" up
fi

echo "l2-setup6: $bridge $address $address6, tap $tap ready"
