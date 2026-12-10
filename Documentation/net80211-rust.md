# Rust net80211 leaf (stage 1)

This is an experimental leaf module. It does not own scheduling, memory
management, or syscall policy. The C kernel remains the authority.

## Build

Default kernel builds do not require Rust:

```sh
cmake -S . -B build -G Ninja
cmake --build build
```

To build and link the Rust leaf:

```sh
rustup default 1.98.1   # or pass ATTO_CARGO_TOOLCHAIN=+1.98.1
rustup target add x86_64-unknown-none --toolchain 1.98.1-x86_64-unknown-linux-gnu

cmake -S . -B build-rust -G Ninja -DATTO_RUST_NET80211=ON
cmake --build build-rust
```

Exact CMake options:

- `ATTO_RUST_NET80211=ON` enables the leaf.
- `ATTO_CARGO_EXECUTABLE` (default `cargo`).
- `ATTO_CARGO_TOOLCHAIN` (default `+1.98.1`; set empty to use cargo default).
- `ATTO_RUST_NET80211_TARGET` (default `x86_64-unknown-none`).

The build runs:

```sh
cargo +1.98.1 build --release \
  --manifest-path rust/net80211/Cargo.toml \
  --target x86_64-unknown-none \
  --target-dir <build>/rust/net80211
```

and links `libatto_net80211.a` into `atto.elf`. The C glue
(`net/net80211_rust.c`) logs the Rust module version at boot when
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
- `int net80211_build_assoc_request(...);`
- `int net80211_scan_init(struct net80211_scan_state *state);`
- `int net80211_scan_start(struct net80211_scan_state *state);`
- `uint32_t net80211_scan_state(const struct net80211_scan_state *state);`
- `int net80211_scan_feed(struct net80211_scan_state *state, const uint8_t *frame, size_t len);`

Error codes: `NET80211_OK=0`, `NET80211_ERR_INVAL=-1`,
`NET80211_ERR_TRUNC=-2`, `NET80211_ERR_RANGE=-3`, `NET80211_ERR_STATE=-4`.

## Stage 2 plan (honest)

- Integrate scan/assoc state machine with the existing net stack and a future
  Wi-Fi MAC/driver (not present today); keep policy in C.
- WPA2/RSN: add a small supplicant leaf for 4-way handshake state and CCMP
  nonce/header handling behind a C ABI; do not embed crypto policy in Rust.
- CCMP/AES: reuse a vetted crypto primitive (or kernel C implementation) behind
  an explicit ABI; do not pull third-party crates into the kernel build.
- Real frame RX/TX path, authentication/association control flow, and key
  install hooks need a Wi-Fi device model and cfg80211-like C interfaces first.
- Fuzz/property tests for parser/builders and host integration tests against
  captured 802.11 frames.
