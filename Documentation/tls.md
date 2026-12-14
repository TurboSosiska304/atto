# TLS (0.6.0)

atto 0.6.0 ships a small userland TLS client for HTTPS fetches. TLS is not
implemented in the kernel; the kernel only provides the entropy source used by
userland.

## Components

- `userland/bearssl/`: vendored BearSSL snapshot (MIT, permissive). Built as a
  static library against the atto musl sysroot. See `userland/bearssl/README.atto`.
- `userland/tls/atto_tls.c`, `userland/tls/atto_tls.h`: small HTTPS GET client
  wrapper over BearSSL.
- `userland/tls/httpsfetch.c`: demo/diagnostic CLI.
- `tools/build-bearssl.sh`: builds BearSSL for the musl sysroot.
- `tools/tls-check.sh`: QEMU gate with a local test HTTPS server and test CA.

## Entropy

`getrandom(2)` is backed by x86_64 hardware RNG instructions (`RDSEED` when
available, otherwise `RDRAND`). The syscall fails with `-EIO` when no supported
hardware entropy source is present. The TLS client reads 64 bytes from
`getrandom()` before any TLS handshake and fails closed with
`ATTO_TLS_ERR_ENTROPY` if entropy is unavailable.

This means HTTPS certificate validation is refused on machines/QEMU CPU models
without RDRAND/RDSEED. There is no predictable fallback.

## CA bundle

Default trust store path: `/etc/ssl/ca-bundle.pem`.

The initramfs ships a copy of the host system Mozilla CA bundle as a convenience
default (`initramfs/etc/ssl/ca-bundle.pem`, documented in
`initramfs/etc/ssl/README.atto`). Replace it for a deployment-specific trust
store.

Install/update a CA bundle in a running image by rebuilding the initramfs with a
replacement `initramfs/etc/ssl/ca-bundle.pem`, or by passing a custom path:

```sh
httpsfetch -c /etc/ssl/my-ca.pem https://example.test/path
```

The test CA used by `tools/tls-check.sh` is installed as
`/etc/ssl/atto-test-ca.pem`; it is not a public trust anchor.

## Demo

```sh
httpsfetch https://example.com/
httpsfetch -c /etc/ssl/ca-bundle.pem -H example.com https://93.184.216.34/
```

The demo prints `status <code>`, the response body, and `httpsfetch ok` on
success. On failure it prints `httpsfetch: error: <name>` and exits non-zero.

## Validation behaviour

- Certificate chain is validated against the provided PEM CA bundle.
- Hostname/SNI verification is mandatory (`sni_host` / `-H`).
- Expired/not-yet-valid, wrong hostname, unknown CA, bad signature/chain and
  malformed certificates are rejected.
- The client uses the system realtime clock when it is set (>= 2024-01-01 UTC);
  if the clock is unset it falls back to 2024-01-01 UTC so local test
  certificates with a wide validity window remain checkable. This fallback does
  not bypass certificate validation.
- No insecure mode is provided.

## `.apkg` interface

The 0.6.0 package track can build on this API:

```c
struct atto_tls_config {
  const char *ca_path;      /* PEM CA bundle path */
  const char *connect_host; /* DNS name or IP to connect to */
  const char *sni_host;     /* hostname for SNI + certificate verification */
  const char *path;         /* HTTP path */
  uint16_t port;
};

int atto_https_get(const struct atto_tls_config *cfg, char *body_out,
                   size_t body_cap, struct atto_https_response *resp);
```

Return values are `ATTO_TLS_*` codes; `atto_tls_error_name()` maps them to
stable strings. The package client should treat any non-`ATTO_TLS_OK` result as
a hard failure and must not install unverified payloads. For package repository
fetches, `ca_path` must point to a trusted bundle and `sni_host` must be the
repository hostname.

Current limits (0.6.0): HTTPS GET only, HTTP/1.1 close-delimited response body,
no chunked transfer decoding, no redirects, no client certificates, no TLS 1.3,
no persistent connections. The API is intentionally small so the `.apkg`
fetch/verify layer can own retries, caching and index parsing.
