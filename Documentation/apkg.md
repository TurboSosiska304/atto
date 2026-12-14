# apkg package format and tools

This document describes the 0.6.0 `.apkg` format, the host build/sign tools,
the signed repository index, and the `apkg` userland manager.

Status: initial 0.6.0 implementation. HTTPS transport is out of scope for this
track; see "Repository and HTTPS" below.

## Format (v1)

An `.apkg` file is:

| offset | size | field |
| --- | ---: | --- |
| 0 | 64 | header |
| 64 | manifest_size | manifest (UTF-8 text) |
| 64 + manifest_size | payload_size | payload (ustar tar) |
| 64 + manifest_size + payload_size | 64 | Ed25519 signature |

All fixed-width integer fields are little-endian.

### Header

The header is 64 bytes:

- magic: `ATPKG1\0\0` (8 bytes)
- version: `1` (u32)
- header_size: `64` (u32)
- manifest_size: u64
- payload_size: u64
- signature_size: `64` (u32)
- flags: `0` (u32, must be zero in v1)
- reserved: 24 zero bytes

Unknown versions, sizes, flags, or non-zero reserved bytes are rejected.

### Manifest

The manifest is canonical UTF-8 text. The first line is:

    apkg-manifest-v1

Fields are single-space separated key/value lines:

    name <name>
    version <version>
    arch <arch>
    summary <text>
    payload_sha256 <64 hex>
    payload_size <decimal>
    depend <name> [>=|<=|= <version>]

File entries follow:

    dir <mode-octal> <path>
    symlink <mode-octal> <target> <path>
    file <mode-octal> <size> <sha256-hex> <path>

Rules:

- `name`, `version`, `arch`, `payload_sha256`, `payload_size` are required.
- paths are relative, use `/`, have no `.`/`..` segments, no backslashes, no
  empty segments, no leading slash, and are bounded by `APKG_MAX_PATH`.
- file hashes are SHA-256 over file contents.
- payload hash is SHA-256 over the exact payload bytes.
- the manifest is the source of truth for expected files; tar entries must
  match the manifest exactly (path, type, mode/size/hash as applicable).

### Payload

The payload is a ustar tar containing regular files, directories, and symbolic
links. The reader accepts the small subset needed by packages and rejects
unsupported entry types. Hard links, device nodes, xattrs, ACLs and pax
extensions are not part of v1.

The payload is not compressed in v1. Compression can be added as a future
versioned/flagged change without changing the manifest semantics.

### Signature

The signature is Ed25519 over this canonical signing payload:

    ATPKG-SIGN-V1
    manifest-sha256=<64 hex>
    payload-sha256=<64 hex>
    manifest-size=<decimal>
    payload-size=<decimal>

The signing payload binds the manifest bytes (by hash and size) and payload
bytes (by hash and size). Verification uses the in-tree Ed25519 and SHA-256
implementations (`crypto/ed25519.c`, `crypto/sha256.c`).

The private key is never stored in the package. The trusted public key is
provided to `apkg` (`--pubkey`, `--pubkey-file`, `APKG_PUBKEY_HEX`, or
`/etc/apkg/trusted.pub`).

## Repository index

A local repository is a directory containing `.apkg` files, `index`, and
`index.sig`.

`index` is canonical UTF-8 text:

    apkg-index-v1
    pkg <name> <version> <arch> <file> <sha256> <size> <deps|- >

Where `deps` is a comma-separated list of dependency tokens (`name`,
`name>=1.2.3`, `name=1.2.3`, `name<=1.2.3`) or `-`.

`index.sig` is a detached Ed25519 signature over the exact `index` bytes.
`apkg` verifies the index signature before trusting its contents, then verifies
the selected package file hash from the index, then verifies the package's own
signature and internal hashes.

## Host tools

Host tools live in `tools/`:

- `apkg-build` builds an unsigned `.apkg` from a root directory.
- `apkg-sign` signs an `.apkg` with an Ed25519 private key (PEM, via openssl).
- `apkg-mkindex` generates `index` and signs it.

These follow the existing atto-sign pattern (openssl for Ed25519 signing). The
format and verification are independent of openssl; verification is performed
by atto code.

Example:

    openssl genpkey -algorithm ed25519 -out apkg.key
    openssl pkey -in apkg.key -pubout -outform DER -out pub.der
    python3 tools/apkg-build --root pkgroot --name hello --version 1.0.0 -o hello.apkg
    python3 tools/apkg-sign hello.apkg --key apkg.key
    python3 tools/apkg-mkindex --repo repo --key apkg.key

## apkg userland tool

`apkg` is a musl-linked static userland binary installed as `/bin/apkg`.

Commands:

    apkg [--root DIR] [--db DIR] [--repo DIR] [--pubkey HEX]
         [--pubkey-file PATH] [--insecure-no-verify]
         <install|remove|upgrade|list|search|rollback> [arg]

Behaviour:

- `install <name|path>` installs from a local repository name or a local
  `.apkg` file. Dependencies are resolved from the signed local index.
- `remove <name>` removes files recorded in the local DB.
- `upgrade [name]` upgrades one package or all installed packages.
- `list` lists installed packages.
- `search [pattern]` searches the signed index.
- `rollback <name>` reinstalls the previously saved package copy when present.

Safety:

- signature verification is mandatory unless `--insecure-no-verify` is passed.
  The insecure mode is for local development only and prints a warning.
- package header/manifest/tar/path/hash/signature are validated before install.
- unsafe paths (`..`, absolute paths, backslashes, empty segments) are
  rejected.
- symlink targets containing `..` or absolute targets are rejected.
- dependency conflicts fail before installation.

Local DB:

- default DB: `/var/lib/apkg`
- installed metadata: `/var/lib/apkg/installed/<name>/manifest`,
  `version`, `files.list`, `package.apkg`
- rollback copy: `/var/lib/apkg/prev/<name>.apkg`

## Repository and HTTPS

The 0.6.0 implementation supports local file repositories and signed indexes.
The intended production transport is HTTPS with certificate validation; that
transport is part of the parallel TLS track and is not implemented by `apkg`
in this change. The repository/index/package verification model is designed so
that a future HTTPS fetch layer can download the same signed artifacts without
changing the package format.

## Atomicity and limitations

- DB is committed after extraction; a failed extraction does not commit the new
  DB record.
- Extraction is not fully atomic: a crash mid-extract can leave partial files.
  The tool reports the failure; rollback is available when a previous package
  copy exists.
- No scriptlets, no config merge, no file ownership beyond mode bits.
- No compression, no delta updates, no multi-arch selection beyond manifest
  metadata.
- No xattrs/ACLs/hardlinks/device nodes in v1 payloads.
- VFS gaps remain honest: hard links and xattrs are not supported by the
  package format or current VFS layer.

## Licence / provenance

- atto code in this change is MPL-2.0.
- The tar reader is an original minimal ustar parser (no GPL tar code).
- Host signing uses openssl as an external tool (not vendored).
- Ed25519/SHA-256 verification uses existing in-tree atto crypto code.
