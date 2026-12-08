# Third-party code policy

atto is licensed under the Mozilla Public License 2.0 (MPL-2.0). This
document explains which third-party code may be linked into the kernel, what
notices must be kept, and how third-party files are recorded.

The short version: **permissive licenses are fine, copyleft kernel code is
not**. Marking a directory as `third_party/` is useful bookkeeping, but it is
not a substitute for the license obligations themselves.

## Allowed licenses

The following licenses are compatible with MPL-2.0 and may be linked into the
kernel, provided their notices are preserved:

| License | Notes |
| --- | --- |
| BSD-2-Clause | Preferred for ported drivers. Keep the copyright notice, conditions, and disclaimer. |
| BSD-3-Clause | Same as above, plus the non-endorsement clause. |
| 0BSD | Public-domain-like; keep the notice as a courtesy. |
| MIT / Expat | Keep the copyright and permission notice. |
| ISC | Keep the copyright and permission notice. |
| Zlib | Keep the notice. |
| Apache-2.0 | Allowed. Preserve `NOTICE` if present, state changes, and keep the license text. |
| Public domain | Document the provenance; no license text is required. |

## Not allowed without an explicit project decision

| License | Reason |
| --- | --- |
| GPL-2.0-only | Strong copyleft; the whole kernel would have to be distributed under GPLv2. |
| GPL-3.0 / AGPL-3.0 | Strong copyleft; incompatible with the MPL-2.0 file model. |
| LGPL (any version) | Static linking would impose relinking obligations; avoid in the kernel. |
| 4-clause BSD | Advertising clause; avoid entirely. |
| Proprietary | Not acceptable for code linked into the kernel. |

Linux source code is GPL-2.0-only as a whole. It may be read as documentation
and used to understand hardware, but it must not be copied into atto. Write
original code from the hardware specifications. If a Linux file is clearly
marked with a permissive SPDX identifier, it is still subject to the rules in
this document and must be audited per file.

## Required layout

Third-party code lives in its own directory and keeps its original license
header in every file:

```text
drivers/third_party/<project>/
  README.atto       provenance, version/commit, files, modifications
  <original files>
LICENSES/
  BSD-2-Clause.txt
  BSD-3-Clause.txt
  Apache-2.0.txt
  ...
```

Rules:

1. Never remove or alter the original copyright, SPDX, or license notice.
2. Keep the full license text under `LICENSES/`.
3. Record the origin in `README.atto`: project, upstream version or commit,
   the files taken, and every change made for atto.
4. For Apache-2.0, preserve the upstream `NOTICE` contents and state that
   files were modified.
5. For BSD, preserve the copyright notice, the conditions, and the
   disclaimer; these must also appear in binary distribution materials.
6. Do not relicense third-party files as MPL-2.0. They remain under their own
   licenses. MPL-2.0 permits the combined work, but it does not change the
   license of the third-party files.
7. Do not copy third-party code into an MPL-2.0 file. If code is reused, keep
   it in a separate file with its original notice.
8. Include the license texts and notices in the bootable image or in the
   materials shipped with it, not only in the source tree.

## Compatibility notes

- MPL-2.0 is file-level copyleft. A file without the Exhibit B notice is also
  available under GPL-2.0-or-later, LGPL-2.1-or-later, and AGPL-3.0-or-later
  for the purpose of building a Larger Work under MPL-2.0 section 3.3. atto
  does not use this mechanism as a reason to accept GPL kernel code.
- Apache-2.0 is compatible with MPL-2.0 but not with GPL-2.0. Do not combine
  Apache-2.0 files with GPL-2.0-only code.
- A permissive license grants copyright permissions; it does not grant patent
  licenses except where the license says so. Apache-2.0 includes a patent
  grant; BSD and MIT do not. This is a separate risk from licensing.

## ABI compatibility and Linux UAPI

atto targets the Linux x86_64 syscall ABI, but that does not make the kernel a
derived work of Linux:

- Syscall numbers, ioctl numbers, struct layouts, flags, and error values are
  functional interface facts. They may be implemented independently from
  public ABI documentation and from musl's MIT-licensed headers.
- Do not copy Linux kernel implementation files (`fs/`, `mm/`, `net/`,
  `arch/x86/`, drivers, etc.). They are GPL-2.0-only.
- Linux UAPI headers carry `GPL-2.0 WITH Linux-syscall-note`; that exception
  permits ordinary programs to use the interface, but atto still prefers its
  own constants and structs written from the ABI description.
- If a specific UAPI header is copied, isolate it, keep its SPDX/license text,
  and record it in `README.atto`; do not paste it into an MPL-2.0 file.
- musl is MIT and dash is BSD-style. They live in separate userland
  directories with their own notices and `LICENSES/` texts.
- GNU coreutils are GPL and require an explicit project decision; they are not
  part of the kernel or the default userland.

## Public-domain assets

- `drivers/video/font8x8.c` contains an 8x8 font based on
  `font8x8_basic` by Daniel Hepper (public domain), itself based on Marcel
  Sondaar and IBM public-domain VGA fonts. No license text is required; the
  provenance is kept in the file header and here.

## Review checklist

Before merging third-party code:

- [ ] The license is in the allowed list.
- [ ] Every file keeps its original notice and SPDX identifier.
- [ ] `LICENSES/<license>.txt` exists.
- [ ] `README.atto` records the upstream source, version, and changes.
- [ ] Apache-2.0 `NOTICE` material is preserved if present.
- [ ] No GPL/LGPL/AGPL code was copied in.
- [ ] The license texts are shipped with the binary.
