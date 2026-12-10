# Rust net80211 leaf (stage 2)

This is an experimental leaf module. It does not own scheduling, memory
management, syscall policy, or Wi-Fi policy. The C kernel remains the authority.

## Build

Default kernel builds do not require Rust:

```sh
cmake -S . -B build -G Ninja -DCMAKE_C_COMPILER=clang
cmake --build build
```

To build and link the Rust leaf:

```sh
rustup default 1.98.1   # or pass ATTO_CARGO_TOOLCHAIN=+1.98.1
rustup target add x86_64-unknown-none --toolchain 1.98.1-x86_64-unknown-linux-gnu

cmake -S . -B build-rust -G Ninja -DCMAKE_C_COMPILER=clang -DATTO_RUST_NET80211=ON
cmake --build build-rust
```

CMake options: `ATTO_RUST_NET80211` (OFF), `ATTO_CARGO_EXECUTABLE` (`cargo`),
`ATTO_CARGO_TOOLCHAIN` (`+1.98.1`), `ATTO_RUST_NET80211_TARGET`
(`x86_64-unknown-none`).

The build runs:

```sh
cargo +1.98.1 build --release \
  --manifest-path rust/net80211/Cargo.toml \
  --target x86_64-unknown-none \
  --target-dir <build>/rust/net80211
```

and links `libatto_net80211.a` into `atto.elf`. The C glue
(`net/net80211_rust.c`) logs the Rust leaf version during `net_init()` when
`CONFIG_ATTO_RUST_NET80211` is enabled.

## Environment / fallback

- No third-party crates.
- If the `x86_64-unknown-none` target is unavailable (no network), build the
  crate for the host target for a compile check:
  `cargo +1.98.1 build --release --target x86_64-unknown-linux-gnu` and set
  `-DATTO_RUST_NET80211_TARGET=x86_64-unknown-linux-gnu` only for local host
  linkage experiments (not a bootable kernel artifact).
- Host tests: `cargo +1.98.1 test --manifest-path rust/net80211/Cargo.toml`.

## ABI (stage 1)

All functions are `extern "C"`, `#[no_mangle]`, no allocator.

- `uint32_t net80211_rust_version(void);`
- `int net80211_parse_header(const uint8_t *frame, size_t len, struct net80211_hdr *out);`
- `int net80211_build_header(uint8_t *buf, size_t cap, const struct net80211_hdr *hdr);`
- `int net80211_ie_next(const uint8_t *ies, size_t ies_len, size_t *offset, uint8_t *out_id, uint8_t *out_len, size_t *out_data_off);`
- `int net80211_parse_beacon(const uint8_t *frame, size_t len, struct net80211_beacon_info *out);`
- `int net80211_build_probe_request(...);`
- `int net80211_build_auth_request(...);`
- `int net80211_build_assoc_request(...);` (RSN placeholder IE when `rsn_len>0`)
- `int net80211_scan_init/start/state/feed(...)` (stage 1 skeleton, kept)

Error codes: `NET80211_OK=0`, `NET80211_ERR_INVAL=-1`,
`NET80211_ERR_TRUNC=-2`, `NET80211_ERR_RANGE=-3`, `NET80211_ERR_STATE=-4`.

## Stage 2 ABI additions

### STA management state machine

States: `IDLE -> SCANNING -> FOUND(list) -> AUTHENTICATING -> AUTHENTICATED ->
ASSOCIATING -> ASSOCIATED / FAILED`.

- C drives all transitions by feeding frames and calling explicit actions.
- Timeouts are supplied by the caller (`net80211_sta_tick(delta_ms)`); Rust has
  no clock.
- Scan results are fixed-size (`NET80211_SCAN_MAX_RESULTS=4`), deduped by BSSID;
  overflow keeps existing slots (no allocation).
- Entry points: `net80211_sta_init/scan_start/scan_feed/scan_count/scan_result/
  select/begin_auth/begin_assoc/feed_auth/feed_assoc/tick/state/reason`.
- Parse helpers: `net80211_parse_auth_resp`, `net80211_parse_assoc_resp`.

### WPA2 4-way handshake leaf

- EAPOL-Key parse/build: `net80211_eapol_parse`, `net80211_eapol_build`.
- Handshake state machine: `net80211_wpa_init/start/state/rx_msg1/set_snonce/rx_msg3`.
- Replay counter checked (`msg3 replay_counter` must be strictly greater than
  msg1 replay counter). Replayed/duplicate msg3 is rejected.
- MIC verification is delegated to a C callback (`net80211_mic_verify_fn`);
  Rust zeroes the MIC field in a caller-provided scratch buffer before calling.
- Key install is delegated to a C callback (`net80211_key_install_fn`) with the
  msg3 key-data pointer/length; Rust does not derive PTK/GTK.
- Policy (network selection, retries, PTK derivation, key storage) stays in C.

### CCMP helpers

- Header parse/build: `net80211_ccmp_parse_header`, `net80211_ccmp_build_header`.
- Nonce construction (13-byte 802.11 CCMP nonce: priority|A2|PN5..PN0):
  `net80211_ccmp_build_nonce`.
- AAD layout construction (caller provides masked FC/SC): `net80211_ccmp_build_aad`.
- AES-CCM delegation hook: `net80211_ccmp_crypt` calls a caller-supplied
  `net80211_ccm_crypt_fn` (no crypto in Rust).

## Remaining before a real radio

- Real Wi-Fi MAC/driver and C-side device/cfg80211-like interface; no driver yet.
- WPA2 PTK derivation, EAPOL MIC/CCMP AES-CCM crypto primitive in C behind the
  ABI (callbacks are defined but no in-kernel crypto provider is wired).
- MSG2/MSG4 frame construction helpers and full GTK/RSN IE validation.
- Association/authentication TX/RX wiring into net stack, timers/retry policy in C.
- Captured-frame fuzzing/property tests and interoperability vectors for CCMP.
