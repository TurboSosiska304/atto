# Host unit tests

atto has a small host-side unit-test harness for pure, architecture-
independent helpers. The tests run on the build host with the host compiler.
They do not boot the kernel, do not use QEMU, and do not require root or
network access.

## What is covered

The initial set covers self-contained modules that have no hardware, allocator,
or scheduler dependencies:

- `lib/string.c`: `strlen`, `strcmp`, `memcmp`, `memcpy`, `memmove`, `memset`
- `mm/page_ref.c`: reference counting, saturation/out-of-range behavior
- `net/checksum.c`: Internet checksum and split-buffer checksum calculation

The checksum implementation is shared with the kernel network stack; the host
tests compile the same C source.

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
4. Add the new source file (and any kernel source it compiles) to
   `tests/CMakeLists.txt`.

Keep tests focused and deterministic. Prefer one behavior per test.

## Limitations

- Host tests cover pure logic only. They do not exercise interrupt handlers,
  paging, SMP, device drivers, or syscall paths.
- There are no hardware mocks. Modules that depend on MMIO, allocators, the
  scheduler, or global kernel state are excluded until they have a clean
  host-test seam.
- Host integer sizes and ABI match the build host, not the kernel target.
  The tested modules are chosen so this does not change the result.
- Kernel behavior is still validated by the QEMU smoke and subsystem checks
  in CI and nightly.
