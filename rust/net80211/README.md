# atto-net80211 (Rust leaf)

Stage 1 Rust leaf module for atto 802.11 parsing/building.

## Scope

- `no_std` static library (`crate-type = ["staticlib"]`).
- Stable Rust, no third-party crates, no allocator.
- C ABI exports only (`extern "C"`, `#[no_mangle]`).
- Host tests use `std` (`cargo test`).

## Toolchain / target

The crate is built as a freestanding leaf for `x86_64-unknown-none`.
On this machine the installed toolchain is `rustup` `1.98.1-x86_64-unknown-linux-gnu`;
the `x86_64-unknown-none` target was installed with:

```sh
rustup target add x86_64-unknown-none --toolchain 1.98.1-x86_64-unknown-linux-gnu
```

If the target cannot be installed (no network), the crate can still be built as a
`no_std` staticlib for the host target for compile checks:

```sh
cargo +1.98.1 build --release --target x86_64-unknown-linux-gnu
```

The source uses `#![cfg_attr(all(not(test), target_os = "none"), no_std)]` so
host `cargo test` works on the default Linux target while bare-metal builds
(`target_os = "none"`) remain `no_std` with a panic handler.

## Commands

```sh
cargo +1.98.1 test --manifest-path rust/net80211/Cargo.toml
cargo +1.98.1 fmt --check --manifest-path rust/net80211/Cargo.toml
cargo +1.98.1 build --release --manifest-path rust/net80211/Cargo.toml \
  --target x86_64-unknown-none
```
