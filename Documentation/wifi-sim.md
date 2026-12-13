# Wi-Fi simulator (0.4.0 QEMU gate)

This is a small in-kernel virtual 802.11 device used to drive the 0.4.0
networking/Wi-Fi stack in QEMU. It is **not** the Intel 8265 driver and it does
not prove real-hardware Wi-Fi works.

## What it is

- `drivers/net/wifi_sim.c` registers a `wlan0` netdev and implements
  `struct net80211_drv_ops` (`include/atto/net80211_drv.h`).
- The Rust net80211 STA state machine (`rust/net80211`, C glue in
  `net/net80211_sta.c`) drives scan/auth/assoc. Open networks only for 0.4.0;
  WPA2/EAPOL is not exercised.
- A scripted in-kernel "radio" injects beacons/probe responses for configured
  APs and answers STA auth/assoc management frames.
- A virtual peer behind the simulated radio answers ARP, DHCP, DNS, ICMP and a
  minimal TCP echo service so the existing `net/` stack is exercised end to end.

## Scenarios

Selectable at build time with `-DATTO_WIFI_SIM_SCENARIO=<n>` (default `1`):

| Value | Name | Behavior |
| --- | --- | --- |
| 0 | `open` | One open AP (`atto-open`, RSSI -40). |
| 1 | `two-ap` | Two open APs with same SSID (`atto-open`) at RSSI -60 and -30. Scan/selection picks the stronger BSSID. |
| 2 | `disappear` | One open AP (`atto-open`) intended for disappear/reconnect tests. |

The boot selftest (`CONFIG_ATTO_WIFI_SIM_SELFTEST`) runs the full gate sequence:
scan, connect, DHCP, DNS, ping, TCP echo, then forces AP disappearance and
reconnects.

## Build / run

```sh
cmake -S . -B build/wifi-sim -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=cmake/x86_64-toolchain.cmake \
  -DATTO_WIFI_SIM=ON \
  -DATTO_WIFI_SIM_SELFTEST=ON \
  -DATTO_WIFI_SIM_SCENARIO=1 \
  -DATTO_RUST_NET80211=ON
cmake --build build/wifi-sim -j4
./tools/wifi-sim-check.sh build/wifi-sim/atto.iso
```

## Markers

The QEMU check (`tools/wifi-sim-check.sh`) fails on missing markers or panic and
expects:

- `atto: wifi-sim ready`
- `atto: wifi scan` / `atto: wifi-sim scan ap ...` / `atto: wifi-sim scan ok`
- `atto: wifi connect ssid=atto-open` / `atto: wifi-sim connect ok ...`
- `atto: wifi dhcp wlan0` / `atto: wifi-sim dhcp ok ip=...`
- `atto: wifi-sim dns ok`
- `atto: wifi-sim ping ...`
- `atto: wifi-sim tcp echo ok`
- `atto: wifi-sim disappear trigger` / `atto: wifi-sim disappear ok`
- `atto: wifi-sim reconnect ok ssid=atto-open`
- `atto: wifi-sim selftest PASS`

## Data path

Management frames (auth/assoc) are 802.11 frames handled by the net80211 STA
glue. The simulator answers them synchronously and delivers responses via
`net80211_sta_on_mgmt()`.

Data path is intentionally simple for QEMU: `wlan0` is a normal netdev. Ethernet
frames transmitted by the kernel network stack are delivered to the in-kernel
virtual peer, which crafts Ethernet replies injected back with `net_receive()`.
This exercises ARP/DHCP/DNS/ICMP/TCP through the real `net/` stack, but it does
not model 802.11 data encapsulation, encryption, aggregation, or airtime.

## Limitations / honesty

- Does not use the iwl8265/8265 hardware, firmware, PCIe, or mac80211.
- Open networks only; WPA2/RSN/EAPOL is not validated by this simulator.
- No real 802.11 data-frame encapsulation/decapsulation or crypto on the data
  path.
- Virtual peer implements only the minimal ARP/DHCP/DNS/ICMP/TCP echo behavior
  needed by the gate.
- Timing is synchronous/in-kernel; it does not model RF contention, retries, or
  real beacon timing.
- Passing this gate proves the simulated QEMU path only.
