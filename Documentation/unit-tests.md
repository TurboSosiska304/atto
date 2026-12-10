# Host unit tests

atto has a small host-side unit-test harness for pure, architecture-
independent helpers. The tests run on the build host with the host compiler.
They do not boot the kernel, do not use QEMU, and do not require root or
network access.

## What is covered

The harness covers self-contained modules that have no hardware, MMIO, scheduler,
or global kernel-state dependencies. Current coverage includes:

- `lib/string.c`: `strlen`, `strcmp`, `memcmp`, `memcpy`, `memmove`, `memset`
- `mm/page_ref.c`: reference counting, page alignment/indexing, saturation at
  `UINT16_MAX`, dec-from-zero, and out-of-range behavior
- `net/checksum.c`: Internet checksum and split-buffer checksum calculation
- `net/dns_parse.c`: DNS label encoding, compressed-name skipping, and
  case-sensitive DNS name comparison (shared with the kernel DNS resolver)
- `net/dhcp_parse.c`: DHCP packet build/parse, option parsing, and rejection of
  malformed/truncated packets (shared with the kernel DHCP client)
- `block/partition_parse.c`: MBR signature/protective-MBR detection, MBR entry
  parsing, and CRC32 (shared with the kernel partition scanner)
- `fs/ext2_bitmap.c`: ext2 bitmap set/test/clear behavior and bit-position
  boundaries (shared with the kernel ext2 code)

The parser/checksum/bitmap implementations are shared with the kernel; host
tests compile the same C sources.

## Running

```sh
./tools/unit-test.sh
```

The script configures a temporary build directory with
`-DATTO_BUILD_HOST_TESTS=ON`, builds the test binary, and runs CTest. Pass a
build directory as the first argument to keep it:

```sh
./tools/unit-test.sh build/host-tests
```

Run with AddressSanitizer and UndefinedBehaviorSanitizer:

```sh
./tools/unit-test.sh build/host-tests-asan --sanitize
```

With a CMake preset:

```sh
cmake --preset host-tests
cmake --build --preset host-tests
ctest --preset host-tests
```

The `check-unit` target is also available from a normal kernel build:

```sh
cmake --build --preset x86_64-debug --target check-unit
```

## Adding a test

1. Add a `test_*.c` file under `tests/` with `void test_name(void)` functions.
2. Include `tests/test.h` and use `TEST_ASSERT` / `TEST_ASSERT_EQ_*` macros.
3. Register the test in `tests/test_main.c` with `RUN_TEST(test_name)`.
4. Add the new test file (and any kernel source it compiles) to
   `tests/CMakeLists.txt`.

Keep tests focused and deterministic. Prefer one behavior per test.

## Stubs and seams

Host tests should prefer real shared code over copies. When a kernel module is
too entangled for host compilation, extract the pure parsing/metadata helper
into a small C file with no kernel dependencies and keep the kernel calling it.
Small test-only stubs belong under `tests/` only and must not change kernel
behavior.

Do not compile the whole kernel for host tests.

## Limitations

- Host tests cover pure logic only. They do not exercise interrupt handlers,
  paging, SMP, device drivers, or syscall paths.
- There are no hardware mocks. Modules that depend on MMIO, allocators, the
  scheduler, or global kernel state are excluded until they have a clean
  host-test seam.
- `mm/phys.c` and `mm/slab.c` are still not host-tested as full allocators:
  they depend on kernel locking, page state, and boot/runtime memory setup.
  The page-ref metadata they use is tested.
- Full partition table scanning (GPT I/O/registration), ext2 mount/read/write,
  TCP state machine, DHCP lease state machine, and socket scheduling remain
  covered by QEMU smoke/subsystem checks rather than host unit tests.
- Host integer sizes and ABI match the build host, not the kernel target.
  The tested modules are chosen so this does not change the result.
- Kernel behavior is still validated by the QEMU smoke and subsystem checks
  in CI and nightly.
