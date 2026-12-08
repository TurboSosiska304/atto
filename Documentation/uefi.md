# UEFI and USB boot

atto boots on x86_64 through Limine. The same kernel image is used for BIOS and
UEFI boots: Limine provides the HHDM, memory map, framebuffer, modules, RSDP,
and executable address information in both cases.

## Artifacts

`mkiso.sh` produces `atto.iso`, a hybrid ISO that boots from BIOS (Limine BIOS
stage) and from UEFI (Limine `BOOTX64.EFI` on the El Torito EFI image).

`mk-usb.sh` produces `atto-usb.img`, a GPT disk image with a single FAT32 EFI
System Partition. It is intended for real UEFI hardware and can be written
directly to a USB stick:

```sh
cmake --build --preset x86_64-debug --target iso
cmake --build --preset x86_64-debug --target usb-image

# Write the image to a USB stick (DESTROYS the selected device).
sudo dd if=build/x86_64-debug/atto-usb.img of=/dev/sdX bs=4M conv=fsync status=progress
```

The USB image layout is:

| Part | Contents |
| --- | --- |
| GPT | Protective MBR/GPT, first partition starts at 1 MiB (sector 2048) |
| Partition 1 | FAT32 ESP, type `C12A7328-F81F-11D2-BA4B-00A0C93EC93B`, label `ATTOEFI` |
| `/EFI/BOOT/BOOTX64.EFI` | Limine UEFI loader (removable-media boot path) |
| `/boot/limine.conf` | Limine configuration (also copied to `/limine.conf` and `/EFI/BOOT/limine.conf`) |
| `/boot/atto.elf` | atto kernel |
| `/boot/initramfs.cpio` | initramfs with `/init`, `/bin/sh`, and test programs |

The Limine config uses `boot():` paths so the kernel and initramfs are loaded
from the same boot volume that loaded Limine.

## OVMF harness

`tools/run-qemu.sh` supports UEFI boot with OVMF:

```sh
# BIOS (default)
./tools/run-qemu.sh build/x86_64-debug/atto.iso 10

# UEFI CD-ROM boot
ATTO_QEMU_FIRMWARE=uefi ./tools/run-qemu.sh build/x86_64-debug/atto.iso 30

# UEFI USB boot (xHCI + USB mass storage)
ATTO_QEMU_FIRMWARE=uefi ATTO_QEMU_BOOT=usb \
  ./tools/run-qemu.sh build/x86_64-debug/atto-usb.img 45
```

Environment variables:

| Variable | Default | Meaning |
| --- | --- | --- |
| `ATTO_QEMU_FIRMWARE` | `bios` | `bios` or `uefi` |
| `ATTO_QEMU_OVMF_CODE` | auto-detected | Read-only OVMF CODE pflash image |
| `ATTO_QEMU_OVMF_VARS` | auto-detected | OVMF VARS template; copied to a writable temp file |
| `ATTO_QEMU_BOOT` | `cdrom` | `cdrom` or `usb` |
| `ATTO_QEMU_SMP` | `1` | vCPU count |
| `ATTO_QEMU_DISPLAY` | `none` | QEMU display backend |
| `ATTO_QEMU_MONITOR` | `none` | QEMU monitor backend |

When UEFI mode is selected, run-qemu uses a read-only OVMF CODE pflash and a
writable copy of OVMF VARS. The copy is removed on exit. Common OVMF locations
under `/usr/share/OVMF` and `/usr/share/edk2` are detected automatically.

## Checks

The checks use serial stdio (`-serial stdio`) and no display, so they are
suitable for headless CI.

```sh
# UEFI CD-ROM boot: reaches /bin/sh prompt and clean halt.
./tools/uefi-boot-check.sh build/x86_64-debug/atto.iso

# USB image boot over OVMF + qemu-xhci + usb-storage.
./tools/usb-uefi-check.sh build/x86_64-debug/atto-usb.img

# Framebuffer rendering checks (BIOS and UEFI/OVMF).
./tools/fb-check.sh build/x86_64-debug/atto.iso
./tools/fb-check.sh build/x86_64-debug/atto.iso uefi
```

`uefi-boot-check.sh` waits for the `atto# ` prompt, runs `echo uefi-ok`, then
`exit`, and requires the markers `atto: booted`, `atto# `, `uefi-ok`, and
`atto: halting`.

`usb-uefi-check.sh` boots `atto-usb.img` with:

```text
-drive if=none,id=usbstick,format=raw,file=atto-usb.img
-device qemu-xhci,id=xhci
-device usb-storage,drive=usbstick,bus=xhci.0
```

plus OVMF pflash. It requires `atto: booted`, `atto# `, `usb-ok`, and
`atto: halting`.

`fb-check.sh` verifies that the serial log contains `atto: framebuffer ...`,
that no "no usable framebuffer" error is printed, and that a QEMU screendump
contains rendered text. The UEFI variant exercises the same console path over a
GOP framebuffer provided by OVMF.

## ThinkPad X1 Carbon Gen6 procedure

Target: ThinkPad X1 Carbon Gen6 (20KG), UEFI firmware, Intel 8th gen CPU.

This procedure was prepared from the QEMU/OVMF harness. Real-hardware
validation is pending access to the target machine; do not treat it as a
completed hardware sign-off.

1. Build the USB image:

   ```sh
   cmake --preset x86_64-release
   cmake --build --preset x86_64-release --target usb-image
   ```

2. Write it to a USB stick (this erases the stick):

   ```sh
   lsblk
   sudo dd if=build/x86_64-release/atto-usb.img of=/dev/sdX bs=4M conv=fsync status=progress
   sync
   ```

3. Prepare firmware:
   - Enter firmware setup (F1 on ThinkPad).
   - Keep UEFI boot enabled. CSM/Legacy boot is not required.
   - **Secure Boot:** either disable Secure Boot for the test, or enroll the
     Limine/your own signing key according to your Secure Boot policy. The
     stock Limine `BOOTX64.EFI` in the vendored binary release is not signed
     for a locked-down OEM Secure Boot configuration.
   - Boot from the USB stick using the UEFI boot menu (F12).

4. Expected serial markers (if a USB serial adapter captures COM1, or via the
   normal kernel serial path when available):

   ```text
   atto: framebuffer <width>x<height> <bpp>bpp pitch=<pitch>
   atto: booted
   ...
   atto# 
   ```

   On the local display, the Limine framebuffer console should show the same
   boot messages and the `atto# ` prompt. Typing `help` should print the shell
   built-ins; typing `exit` should print `atto: halting`.

5. If it fails, collect:
   - A photo of the last visible screen output.
   - Whether the machine reached Limine, reached `atto: booted`, or reached
     `atto# `.
   - Firmware settings: Secure Boot state, UEFI/CSM mode, USB boot enabled.
   - The exact USB image build commit (`git rev-parse HEAD`) and image SHA256.
   - If serial capture is possible, the complete serial log from power-on to
     failure/halt.
   - Whether the failure reproduces in QEMU with
     `tools/usb-uefi-check.sh build/x86_64-release/atto-usb.img`.

## Limitations

- Real ThinkPad X1 Carbon Gen6 hardware validation is not claimed by this
  change; only the QEMU/OVMF paths are exercised here.
- Secure Boot with a locked-down OEM key set requires signing/enrollment; the
  repository does not ship signed boot artifacts.
- The framebuffer console is text-only and depends on a usable RGB GOP
  framebuffer from Limine. If no usable framebuffer is provided, atto falls back
  to serial output and prints a clear error.
- The USB image is UEFI-only (no BIOS MBR boot code). Use `atto.iso` for BIOS
  or hybrid ISO boot.
