cmake_minimum_required(VERSION 3.20)
project(atto LANGUAGES C ASM)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(ATTO_BUILD_HOST_TESTS "Build host-side unit tests" OFF)

if(ATTO_BUILD_HOST_TESTS)
  enable_testing()
  add_subdirectory(tests)
  return()
endif()

if(NOT CMAKE_SYSTEM_PROCESSOR STREQUAL "x86_64")
  message(FATAL_ERROR "atto currently supports x86_64 only")
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

option(ATTO_TEST_PANIC "Trigger a panic during boot" OFF)
option(ATTO_TEST_EXCEPTION "Trigger a page fault during boot" OFF)
option(ATTO_DEBUG_MEMMAP "Print the boot memory map" OFF)
option(ATTO_DEBUG_MM "Print memory allocator state" OFF)
option(ATTO_DEBUG_PAGING "Print page-table entries for user code" OFF)
option(ATTO_TEST_USB_HID "Run USB HID parser self-test at boot" OFF)
option(ATTO_TEST_SMP "Run SMP stress self-test during boot" OFF)
option(ATTO_TEST_SMP_LONG "Run the one-hour SMP stress at boot" OFF)
option(ATTO_DEBUG_IMAGE "Enable debug-only checks (KASAN/lockdep/trace/fault)" OFF)
option(ATTO_KASAN "Enable kernel KASAN-like memory debugging" OFF)
option(ATTO_LOCKDEP "Enable lockdep-like lock checks in debug builds" OFF)
option(ATTO_TRACE "Enable lightweight tracepoints/debugfs trace buffers" OFF)
option(ATTO_FAULT_INJECT "Enable allocation fault injection hooks" OFF)
option(ATTO_DEBUG_SELFTEST "Run debug selftests (KASAN/lockdep/trace/fault) at boot" OFF)

if(ATTO_DEBUG_IMAGE)
  set(ATTO_KASAN ON CACHE BOOL "" FORCE)
  set(ATTO_LOCKDEP ON CACHE BOOL "" FORCE)
  set(ATTO_TRACE ON CACHE BOOL "" FORCE)
  set(ATTO_FAULT_INJECT ON CACHE BOOL "" FORCE)
  set(ATTO_DEBUG_SELFTEST ON CACHE BOOL "" FORCE)
endif()

option(ATTO_TEST_AUDIO "Play a short HDA test tone during boot" OFF)
option(ATTO_WIFI_SIM "Enable in-kernel Wi-Fi simulator (QEMU gate)" ON)
option(ATTO_FAT32 "Enable FAT32 filesystem driver" ON)
option(ATTO_WIFI_SIM_SELFTEST "Run Wi-Fi simulator selftest during boot" OFF)
set(ATTO_WIFI_SIM_SCENARIO "0" CACHE STRING "Wi-Fi simulator scenario (0=open,1=two-ap,2=disappear)")
if(ATTO_WIFI_SIM)
  set(ATTO_RUST_NET80211 ON CACHE BOOL "Build and link the experimental Rust net80211 leaf" FORCE)
  message(STATUS "ATTO_WIFI_SIM enabled: forcing ATTO_RUST_NET80211=ON")
endif()
option(ATTO_ASLR "Randomize userland layout (ASLR)" ON)
if(NOT ATTO_ASLR)
  add_compile_definitions(ATTO_ASLR_DISABLED=1)
endif()
option(ATTO_IWLWIFI "Enable Intel 8265 iwlwifi driver (stage A)" ON)
set(ATTO_IWLWIFI_FIRMWARE "" CACHE STRING "Path to iwlwifi-8265 ucode (.ucode or .ucode.zst) to embed")
set(ATTO_IWLWIFI_FIRMWARE_NAME "iwlwifi-8265-36.ucode" CACHE STRING "Firmware filename in initramfs")

option(ATTO_IWM_OPENBSD_PORT "Build OpenBSD iwm compat layer (WIP, OFF)" OFF)
option(ATTO_ACPI_AML_WALK "Walk DSDT/SSDT AML for device discovery" ON)
option(ATTO_ACPI_VERBOSE "Print per-table ACPI and power diagnostics" ON)
option(ATTO_ACPI_POWER "Initialise ACPI EC/SCI/PM (power management)" ON)
option(ATTO_ISO9660 "Enable ISO9660 read-only filesystem" ON)
execute_process(
  COMMAND git rev-parse --short HEAD
  WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
  OUTPUT_VARIABLE ATTO_GIT_COMMIT
  OUTPUT_STRIP_TRAILING_WHITESPACE
  ERROR_QUIET)
if(NOT ATTO_GIT_COMMIT)
  set(ATTO_GIT_COMMIT "unknown")
endif()
if(ATTO_ACPI_AML_WALK)
  set(ATTO_BANNER_AML "on")
else()
  set(ATTO_BANNER_AML "off")
endif()
if(ATTO_IWLWIFI_FIRMWARE)
  set(ATTO_BANNER_FW "${ATTO_IWLWIFI_FIRMWARE_NAME}")
else()
  set(ATTO_BANNER_FW "none")
endif()
if(ATTO_RUST_NET80211)
  set(ATTO_BANNER_RUST "on")
else()
  set(ATTO_BANNER_RUST "off")
endif()
set(_ATTO_IWLWIFI_FW_DEP)
if(ATTO_IWLWIFI_FIRMWARE)
  set(_ATTO_IWLWIFI_FW_DEP "${ATTO_IWLWIFI_FIRMWARE}")
endif()
set(ATTO_AO_SIG_POLICY "enforce" CACHE STRING "Default .ao signature policy: off|warn|enforce")

option(ATTO_RUST_NET80211 "Build and link the experimental Rust net80211 leaf" OFF)
set(ATTO_CARGO_EXECUTABLE "cargo" CACHE STRING "Cargo executable for Rust leaf modules")
set(ATTO_CARGO_TOOLCHAIN "+1.98.1" CACHE STRING
    "Rustup toolchain selector for cargo (empty to use cargo default)")
set(ATTO_RUST_NET80211_TARGET "x86_64-unknown-none" CACHE STRING
    "Rust target triple for the net80211 leaf staticlib")

set(ATTO_LIMINE_DIR "${CMAKE_SOURCE_DIR}/external/limine" CACHE PATH
    "Directory containing the pinned Limine release")

if(NOT EXISTS "${ATTO_LIMINE_DIR}/limine-bios.sys")
  message(STATUS "Fetching pinned Limine release")
  execute_process(
    COMMAND "${CMAKE_SOURCE_DIR}/tools/fetch-limine.sh" "${ATTO_LIMINE_DIR}"
    RESULT_VARIABLE atto_fetch_result
  )
  if(NOT atto_fetch_result EQUAL 0)
    message(FATAL_ERROR
      "Could not fetch Limine. Run tools/fetch-limine.sh manually or set "
      "ATTO_LIMINE_DIR to an existing Limine binary directory.")
  endif()
endif()

add_executable(atto.elf
  arch/x86_64/boot/entry.S
  arch/x86_64/boot/limine.c
  arch/x86_64/kernel/acpi.c
  arch/x86_64/kernel/acpi_aml.c
  arch/x86_64/kernel/acpi_ec.c
  arch/x86_64/kernel/acpi_sci.c
  arch/x86_64/kernel/acpi_pm.c
  arch/x86_64/kernel/context_switch.S
  arch/x86_64/kernel/cpu.c
  arch/x86_64/kernel/exception.c
  arch/x86_64/kernel/enter_user.S
  arch/x86_64/kernel/exception_stubs.S
  arch/x86_64/kernel/gdt.c
  arch/x86_64/kernel/gdt_flush.S
  arch/x86_64/kernel/idt.c
  arch/x86_64/kernel/ioapic.c
  arch/x86_64/kernel/irq.c
  arch/x86_64/kernel/irq_stubs.S
  arch/x86_64/kernel/lapic.c
  arch/x86_64/kernel/lapic_stub.S
  arch/x86_64/kernel/mmio.c
  arch/x86_64/kernel/paging.c
  arch/x86_64/kernel/pci.c
  arch/x86_64/kernel/serial.c
  arch/x86_64/kernel/smp.c
  arch/x86_64/kernel/smp_stubs.S
  arch/x86_64/kernel/syscall.c
  arch/x86_64/kernel/syscall_entry.S
  arch/x86_64/kernel/time.c
  arch/x86_64/kernel/trampoline.S
  arch/x86_64/kernel/user.c
  block/block.c
  block/partition.c
  block/partition_parse.c
  drivers/ata/ahci.c
  drivers/audio/hda.c
  drivers/i2c/i2c_dw.c
  drivers/i2c/i2c_hid.c
  drivers/i2c/hid_report.c
  drivers/input/ps2.c
  drivers/input/ps2_mouse.c
  drivers/net/e1000.c
  drivers/net/usb_nic.c
  drivers/net/usb_nic_ax88179.c
  drivers/net/usb_nic_ure.c
  drivers/net/virtio_net.c
  drivers/net/wifi_sim.c
  drivers/net/wifi_sim_proto.c
  drivers/nvme/nvme.c
  drivers/usb/hid.c
  drivers/usb/usb_cdc.c
  drivers/usb/usb_rndis.c
  drivers/usb/xhci.c
  drivers/video/fb.c
  drivers/video/font8x8.c
  drivers/video/virtio_gpu.c
  drivers/gpu/i915.c
  fs/ext2.c
  fs/ext3.c
  fs/ext4.c
  fs/fat32.c
  fs/fs.c
  fs/procfs.c
  fs/debugfs.c
  fs/debugfs_parse.c
  fs/ext2_bitmap.c
  fs/iso9660.c
  fs/iso9660_parse.c
  fs/epoll.c
  fs/eventfd.c
  fs/file.c
  fs/initramfs.c
  fs/pipe.c
  fs/timerfd.c
  fs/vfs.c
  net/arp.c
  net/checksum.c
  net/dhcp.c
  net/dhcp_parse.c
  net/dns.c
  net/dns_parse.c
  net/icmp.c
  net/icmpv6.c
  net/ipv4.c
  net/ipv6.c
  net/loopback.c
  net/nd.c
  net/nd_parse.c
  net/net.c
  net/socket.c
  net/tcp.c
  net/udp.c
  net/udp6.c
  init/main.c
  kernel/panic.c
  kernel/capability.c
  kernel/stack_protector.c
  kernel/sched.c
  kernel/namespace.c
  kernel/cgroup.c
  kernel/printk.c
  kernel/workqueue.c
  kernel/kasan.c
  kernel/lockdep.c
  kernel/trace.c
  kernel/fault_inject.c
  lib/string.c
  lib/aslr.c
  lib/ao_modinfo.c
  lib/ao_exports.c
  lib/ao_sig.c
  lib/ao_loader.c
  crypto/sha1.c
  crypto/sha256.c
  crypto/sha512.c
  crypto/ed25519.c
  crypto/aes.c
  crypto/aes_ccm.c
  crypto/aes_keywrap.c
  net/wpa_supplicant.c
  mm/dma.c
  mm/page_ref.c
  mm/phys.c
  mm/slab.c
  mm/page_cache.c
  mm/page_cache_kernel.c
  mm/vma.c
)

if(ATTO_RUST_NET80211)
  target_sources(atto.elf PRIVATE net/net80211_sta.c)
  set(ATTO_NET80211_CRATE_DIR "${CMAKE_SOURCE_DIR}/rust/net80211")
  set(ATTO_NET80211_TARGET_DIR "${CMAKE_BINARY_DIR}/rust/net80211")
  set(ATTO_NET80211_LIB
      "${ATTO_NET80211_TARGET_DIR}/${ATTO_RUST_NET80211_TARGET}/release/libatto_net80211.a")

  set(ATTO_NET80211_CARGO_ARGS
      build --release
      --manifest-path "${ATTO_NET80211_CRATE_DIR}/Cargo.toml"
      --target "${ATTO_RUST_NET80211_TARGET}"
      --target-dir "${ATTO_NET80211_TARGET_DIR}")
  if(ATTO_CARGO_TOOLCHAIN)
    list(PREPEND ATTO_NET80211_CARGO_ARGS "${ATTO_CARGO_TOOLCHAIN}")
  endif()

  add_custom_command(
    OUTPUT "${ATTO_NET80211_LIB}"
    COMMAND ${CMAKE_COMMAND} -E env
            "CARGO_TARGET_DIR=${ATTO_NET80211_TARGET_DIR}"
            "${ATTO_CARGO_EXECUTABLE}" ${ATTO_NET80211_CARGO_ARGS}
    WORKING_DIRECTORY "${ATTO_NET80211_CRATE_DIR}"
    DEPENDS
      "${ATTO_NET80211_CRATE_DIR}/Cargo.toml"
      "${ATTO_NET80211_CRATE_DIR}/src/lib.rs"
    COMMENT "Building Rust net80211 leaf (${ATTO_RUST_NET80211_TARGET})"
    VERBATIM)
  add_custom_target(atto_net80211_rust DEPENDS "${ATTO_NET80211_LIB}")
  add_dependencies(atto.elf atto_net80211_rust)
  target_sources(atto.elf PRIVATE net/net80211_rust.c)
  target_link_libraries(atto.elf PRIVATE "${ATTO_NET80211_LIB}")
  target_compile_definitions(atto.elf PRIVATE CONFIG_ATTO_RUST_NET80211=1)
  endif()
  if(ATTO_ACPI_AML_WALK)
    target_compile_definitions(atto.elf PRIVATE CONFIG_ATTO_ACPI_AML_WALK=1)
endif()

if(ATTO_ACPI_VERBOSE)
  target_compile_definitions(atto.elf PRIVATE CONFIG_ATTO_ACPI_VERBOSE=1)
endif()
if(ATTO_ACPI_POWER)
  target_compile_definitions(atto.elf PRIVATE CONFIG_ATTO_ACPI_POWER=1)
endif()

if(ATTO_FAT32)
  target_compile_definitions(atto.elf PRIVATE CONFIG_ATTO_FAT32=1)
endif()

if(ATTO_AO_SIG_POLICY STREQUAL "off")
  set(_ATTO_AO_SIG_POLICY_DEFAULT "AO_SIG_OFF")
elseif(ATTO_AO_SIG_POLICY STREQUAL "warn")
  set(_ATTO_AO_SIG_POLICY_DEFAULT "AO_SIG_WARN")
else()
  set(_ATTO_AO_SIG_POLICY_DEFAULT "AO_SIG_ENFORCE")
endif()

target_compile_definitions(atto.elf PRIVATE
  ATTO_BUILD_COMMIT="${ATTO_GIT_COMMIT}"
  ATTO_BUILD_AML="${ATTO_BANNER_AML}"
  ATTO_BUILD_FW="${ATTO_BANNER_FW}"
  ATTO_BUILD_RUST="${ATTO_BANNER_RUST}"
  ATTO_AO_SIG_POLICY_DEFAULT=${_ATTO_AO_SIG_POLICY_DEFAULT})

target_include_directories(atto.elf PRIVATE
  "${CMAKE_SOURCE_DIR}/include"
  "${CMAKE_SOURCE_DIR}/arch/x86_64/include"
  "${CMAKE_SOURCE_DIR}/third_party/limine"
)

target_compile_options(atto.elf PRIVATE
  -ffreestanding
  -fno-builtin
  -fstack-protector-strong
  -fPIE
  -fvisibility=hidden
  -fno-omit-frame-pointer
  -fno-asynchronous-unwind-tables
  -fno-unwind-tables
  -mno-red-zone
  -mno-sse
  -mno-sse2
  -mno-mmx
  -mno-80387
  -mno-avx
  -mno-avx2
  -Wall
  -Wextra
  -Werror
)

if(ATTO_IWLWIFI)
  target_sources(atto.elf PRIVATE
    drivers/net/iwlwifi/iwl8265.c
    drivers/net/iwlwifi/iwl8265_fw.c
    drivers/third_party/openbsd-iwm/iwm_8265_port.c)
  target_compile_definitions(atto.elf PRIVATE CONFIG_ATTO_IWLWIFI=1)
  target_compile_definitions(atto.elf PRIVATE
    CONFIG_ATTO_IWLWIFI_FIRMWARE_NAME=${ATTO_IWLWIFI_FIRMWARE_NAME})
  if(ATTO_IWLWIFI_FIRMWARE)
    target_compile_definitions(atto.elf PRIVATE CONFIG_ATTO_IWLWIFI_FIRMWARE=1)
  endif()
endif()

if(ATTO_IWM_OPENBSD_PORT)
  # WIP: if_iwm.c wired for opt-in port build; net80211/ifnet paths are
  # guarded/stubbed under IWM_ATTO_HW_ONLY. See README.atto.
  target_sources(atto.elf PRIVATE
    drivers/third_party/openbsd-iwm/iwm_atto_compat.c
    drivers/third_party/openbsd-iwm/if_iwm.c)
  target_include_directories(atto.elf PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/drivers/third_party/openbsd-iwm
    ${CMAKE_CURRENT_SOURCE_DIR}/drivers/third_party/openbsd-iwm/compat)
  target_compile_definitions(atto.elf PRIVATE IWM_ATTO_HW_ONLY=1)
  # Vendored OpenBSD source: show all errors in one pass; do not let upstream
  # warning style mask real port errors. atto-owned compat stays -Werror.
  set_source_files_properties(
    ${CMAKE_CURRENT_SOURCE_DIR}/drivers/third_party/openbsd-iwm/if_iwm.c
    PROPERTIES COMPILE_OPTIONS "-w;-ferror-limit=0")
endif()

if(ATTO_TEST_PANIC)
  target_compile_definitions(atto.elf PRIVATE CONFIG_ATTO_TEST_PANIC=1)
endif()

if(ATTO_TEST_EXCEPTION)
  target_compile_definitions(atto.elf PRIVATE CONFIG_ATTO_TEST_EXCEPTION=1)
endif()

if(ATTO_DEBUG_MEMMAP)
  target_compile_definitions(atto.elf PRIVATE CONFIG_ATTO_DEBUG_MEMMAP=1)
endif()

if(ATTO_DEBUG_MM)
  target_compile_definitions(atto.elf PRIVATE CONFIG_ATTO_DEBUG_MM=1)
endif()

if(ATTO_DEBUG_PAGING)
  target_compile_definitions(atto.elf PRIVATE CONFIG_ATTO_DEBUG_PAGING=1)
endif()

if(ATTO_TEST_USB_HID)
  target_compile_definitions(atto.elf PRIVATE CONFIG_ATTO_TEST_USB_HID=1)
endif()

if(ATTO_KASAN)
  target_compile_definitions(atto.elf PRIVATE CONFIG_ATTO_KASAN=1)
endif()

if(ATTO_LOCKDEP)
  target_compile_definitions(atto.elf PRIVATE CONFIG_ATTO_LOCKDEP=1)
endif()

if(ATTO_TRACE)
  target_compile_definitions(atto.elf PRIVATE CONFIG_ATTO_TRACE=1)
endif()

if(ATTO_FAULT_INJECT)
  target_compile_definitions(atto.elf PRIVATE CONFIG_ATTO_FAULT_INJECT=1)
endif()

if(ATTO_DEBUG_SELFTEST)
  target_compile_definitions(atto.elf PRIVATE CONFIG_ATTO_DEBUG_SELFTEST=1)
endif()

if(ATTO_TEST_SMP_LONG)
  set(ATTO_TEST_SMP ON)
endif()

if(ATTO_TEST_SMP)
  target_compile_definitions(atto.elf PRIVATE CONFIG_ATTO_TEST_SMP=1)
endif()

if(ATTO_TEST_SMP_LONG)
  target_compile_definitions(atto.elf PRIVATE CONFIG_ATTO_TEST_SMP_LONG=1)
endif()

if(ATTO_TEST_AUDIO)
  target_compile_definitions(atto.elf PRIVATE CONFIG_ATTO_TEST_AUDIO=1)
endif()

if(ATTO_WIFI_SIM)
  target_compile_definitions(atto.elf PRIVATE
    CONFIG_ATTO_WIFI_SIM=1
    CONFIG_ATTO_WIFI_SIM_SCENARIO=${ATTO_WIFI_SIM_SCENARIO})
  if(ATTO_WIFI_SIM_SELFTEST)
    target_compile_definitions(atto.elf PRIVATE CONFIG_ATTO_WIFI_SIM_SELFTEST=1)
  endif()
endif()

if(ATTO_ISO9660)
  target_compile_definitions(atto.elf PRIVATE CONFIG_ATTO_ISO9660=1)
endif()

set_target_properties(atto.elf PROPERTIES
  LINK_DEPENDS "${CMAKE_SOURCE_DIR}/arch/x86_64/linker.ld"
)

target_link_options(atto.elf PRIVATE
  -nostdlib
  -Wl,-pie
  -Wl,-Bsymbolic
  -fuse-ld=lld
  -Wl,-T,${CMAKE_SOURCE_DIR}/arch/x86_64/linker.ld
  -Wl,--build-id=none
  -Wl,--no-dynamic-linker
  -Wl,-z,max-page-size=0x1000
  -Wl,-Map,${CMAKE_BINARY_DIR}/atto.map
)

set(ATTO_INIT_ELF "${CMAKE_BINARY_DIR}/init.elf")
set(ATTO_SH_ELF "${CMAKE_BINARY_DIR}/sh.elf")
set(ATTO_HELLO_ELF "${CMAKE_BINARY_DIR}/hello.elf")
set(ATTO_PIPETEST_ELF "${CMAKE_BINARY_DIR}/pipetest.elf")
set(ATTO_DUPTEST_ELF "${CMAKE_BINARY_DIR}/duptest.elf")
set(ATTO_MUXTEST_ELF "${CMAKE_BINARY_DIR}/muxtest.elf")
set(ATTO_SIGTEST_ELF "${CMAKE_BINARY_DIR}/sigtest.elf")
set(ATTO_JOBTEST_ELF "${CMAKE_BINARY_DIR}/jobtest.elf")
set(ATTO_COWTEST_ELF "${CMAKE_BINARY_DIR}/cowtest.elf")
set(ATTO_DISKTEST_ELF "${CMAKE_BINARY_DIR}/disktest.elf")
set(ATTO_NVMETEST_ELF "${CMAKE_BINARY_DIR}/nvmetest.elf")
set(ATTO_USBTEST_ELF "${CMAKE_BINARY_DIR}/usbtest.elf")
set(ATTO_PARTITIONTEST_ELF "${CMAKE_BINARY_DIR}/partitiontest.elf")
set(ATTO_EXT2TEST_ELF "${CMAKE_BINARY_DIR}/ext2test.elf")
set(ATTO_EXT4TEST_ELF "${CMAKE_BINARY_DIR}/ext4test.elf")
set(ATTO_POSIXFSTEST_ELF "${CMAKE_BINARY_DIR}/posixfs.elf")
set(ATTO_SYMLINKTEST_ELF "${CMAKE_BINARY_DIR}/symlinktest.elf")
set(ATTO_PROCTEST_ELF "${CMAKE_BINARY_DIR}/proctest.elf")
set(ATTO_DEBUGFSTEST_ELF "${CMAKE_BINARY_DIR}/debugfstest.elf")
set(ATTO_NSTEST_ELF "${CMAKE_BINARY_DIR}/nstest.elf")
set(ATTO_ISOTEST_ELF "${CMAKE_BINARY_DIR}/isotest.elf")
set(ATTO_FAT32TEST_ELF "${CMAKE_BINARY_DIR}/fat32test.elf")
set(ATTO_KMSTEST_ELF "${CMAKE_BINARY_DIR}/kmstest.elf")
set(ATTO_CACHETEST_ELF "${CMAKE_BINARY_DIR}/cachetest.elf")
set(ATTO_SOAK_ELF "${CMAKE_BINARY_DIR}/soak.elf")
set(ATTO_FSCK_MSDOSFS_TEST_ELF "${CMAKE_BINARY_DIR}/fsck_msdosfs_test.elf")
set(ATTO_PING_ELF "${CMAKE_BINARY_DIR}/ping.elf")
set(ATTO_UDPECHO_ELF "${CMAKE_BINARY_DIR}/udpecho.elf")
set(ATTO_PING6_ELF "${CMAKE_BINARY_DIR}/ping6.elf")
set(ATTO_UDPECHO6_ELF "${CMAKE_BINARY_DIR}/udpecho6.elf")
set(ATTO_TCPECHO_ELF "${CMAKE_BINARY_DIR}/tcpecho.elf")
set(ATTO_TCPECHO6_ELF "${CMAKE_BINARY_DIR}/tcpecho6.elf")
set(ATTO_RA6TEST_ELF "${CMAKE_BINARY_DIR}/ra6test.elf")
set(ATTO_DHCP_ELF "${CMAKE_BINARY_DIR}/dhcp.elf")
set(ATTO_NSLOOKUP_ELF "${CMAKE_BINARY_DIR}/nslookup.elf")
set(ATTO_DNSTEST_ELF "${CMAKE_BINARY_DIR}/dnstest.elf")
set(ATTO_POSIXTEST_ELF "${CMAKE_BINARY_DIR}/posixtest.elf")
set(ATTO_PTHREADTEST_ELF "${CMAKE_BINARY_DIR}/pthreadtest.elf")
set(ATTO_ABITEST_ELF "${CMAKE_BINARY_DIR}/abitest.elf")
set(ATTO_SECURITYTEST_ELF "${CMAKE_BINARY_DIR}/securitytest.elf")
set(ATTO_MMAPFILE_ELF "${CMAKE_BINARY_DIR}/mmapfile.elf")
set(ATTO_MMAPFAULT_ELF "${CMAKE_BINARY_DIR}/mmapfault.elf")
set(ATTO_PIETEST_ELF "${CMAKE_BINARY_DIR}/pietest.elf")
set(ATTO_INTERPSTUB_ELF "${CMAKE_BINARY_DIR}/interpstub.elf")
set(ATTO_INTERPMAIN_ELF "${CMAKE_BINARY_DIR}/interpmain.elf")
set(ATTO_LDSO_ELF "${CMAKE_BINARY_DIR}/ld-atto.so")
set(ATTO_LIBDYN_SO "${CMAKE_BINARY_DIR}/libdyn.so")
set(ATTO_DYNTEST_ELF "${CMAKE_BINARY_DIR}/dyntest.elf")
set(ATTO_MUSLHELLO_DYN_ELF "${CMAKE_BINARY_DIR}/muslhello-dyn.elf")
set(ATTO_ECHO_DYN_ELF "${CMAKE_BINARY_DIR}/echo-dyn.elf")
set(ATTO_LIBDL_SO "${CMAKE_BINARY_DIR}/libdl.so")
set(ATTO_LIBPLUGIN_SO "${CMAKE_BINARY_DIR}/libplugin.so")
set(ATTO_DLTEST_ELF "${CMAKE_BINARY_DIR}/dltest.elf")
set(ATTO_RELROTEST_ELF "${CMAKE_BINARY_DIR}/relrotest.elf")
set(ATTO_DASH_DYN_BUILD "${CMAKE_BINARY_DIR}/dash-dyn-build")
set(ATTO_DASH_DYN_ELF "${ATTO_DASH_DYN_BUILD}/dash.elf")

set(ATTO_FSCK_MSDOSFS_SRC "${CMAKE_SOURCE_DIR}/userland/fsck_msdosfs")
set(ATTO_FSCK_MSDOSFS_BUILD "${CMAKE_BINARY_DIR}/fsck-msdosfs-build")
set(ATTO_FSCK_MSDOSFS_ELF "${ATTO_FSCK_MSDOSFS_BUILD}/fsck_msdosfs.elf")

set(ATTO_TOYBOX_SRC "${CMAKE_SOURCE_DIR}/userland/toybox")
set(ATTO_TOYBOX_BUILD "${CMAKE_BINARY_DIR}/toybox-build")
set(ATTO_TOYBOX_ELF "${ATTO_TOYBOX_BUILD}/toybox.elf")
set(ATTO_SSETEST_ELF "${CMAKE_BINARY_DIR}/ssetest.elf")
set(ATTO_TIMERTEST_ELF "${CMAKE_BINARY_DIR}/timertest.elf")
set(ATTO_MUSLHELLO_ELF "${CMAKE_BINARY_DIR}/muslhello.elf")

set(ATTO_APKG_ELF "${CMAKE_BINARY_DIR}/apkg.elf")
set(ATTO_APKG_SHIM_INCLUDE "${CMAKE_BINARY_DIR}/apkg-include")
set(ATTO_WL_COMPOSITOR_ELF "${CMAKE_BINARY_DIR}/wl_compositor.elf")
set(ATTO_WL_TERM_ELF "${CMAKE_BINARY_DIR}/wl_term.elf")
set(ATTO_WL_VIEW_ELF "${CMAKE_BINARY_DIR}/wl_view.elf")
set(ATTO_DASH_BUILD "${CMAKE_BINARY_DIR}/dash-build")
set(ATTO_DASH_ELF "${ATTO_DASH_BUILD}/dash.elf")

set(ATTO_MUSL_ARCH_FLAGS
  -march=x86-64
  -mno-avx
  -mno-avx2
  -mno-avx512f
)

set(ATTO_MUSL_SRC "${CMAKE_SOURCE_DIR}/userland/musl")
set(ATTO_MUSL_BUILD "${CMAKE_BINARY_DIR}/musl-build")
set(ATTO_MUSL_SYSROOT "${CMAKE_BINARY_DIR}/musl-sysroot")
set(ATTO_MUSL_LIBC "${ATTO_MUSL_SYSROOT}/lib/libc.a")
set(ATTO_DASH_SRC "${CMAKE_SOURCE_DIR}/userland/dash")

set(ATTO_BEARSSL_SRC "${CMAKE_SOURCE_DIR}/userland/bearssl")
set(ATTO_BEARSSL_BUILD "${CMAKE_BINARY_DIR}/bearssl-build")
set(ATTO_BEARSSL_LIB "${ATTO_BEARSSL_BUILD}/libbearssl.a")
set(ATTO_HTTPSFETCH_ELF "${CMAKE_BINARY_DIR}/httpsfetch.elf")

add_custom_command(
  OUTPUT "${ATTO_MUSL_LIBC}"
  COMMAND "${CMAKE_SOURCE_DIR}/tools/build-musl.sh"
          "${ATTO_MUSL_SRC}"
          "${ATTO_MUSL_BUILD}"
          "${ATTO_MUSL_SYSROOT}"
  DEPENDS "${CMAKE_SOURCE_DIR}/tools/build-musl.sh"
          "${ATTO_MUSL_SRC}/configure"
          "${ATTO_MUSL_SRC}/Makefile"
  COMMENT "Building musl sysroot"
  VERBATIM
)

add_custom_target(musl-sysroot DEPENDS "${ATTO_MUSL_LIBC}")

add_custom_command(
  OUTPUT "${ATTO_BEARSSL_LIB}"
  COMMAND ${CMAKE_COMMAND} -E env
          "CC=${CMAKE_C_COMPILER} --target=x86_64-unknown-linux-gnu"
          "CFLAGS=-O2 -march=x86-64 -mno-avx -mno-avx2 -mno-avx512f -ffreestanding -nostdlib -isystem ${ATTO_MUSL_SYSROOT}/include"
          "${CMAKE_SOURCE_DIR}/tools/build-bearssl.sh"
          "${ATTO_BEARSSL_SRC}"
          "${ATTO_BEARSSL_BUILD}"
          "${ATTO_MUSL_SYSROOT}"
  DEPENDS "${ATTO_MUSL_LIBC}"
          "${CMAKE_SOURCE_DIR}/tools/build-bearssl.sh"
          "${ATTO_BEARSSL_SRC}/Makefile"
  COMMENT "Building BearSSL"
  VERBATIM
)

add_custom_target(bearssl-lib DEPENDS "${ATTO_BEARSSL_LIB}")

add_custom_command(
  OUTPUT "${ATTO_HTTPSFETCH_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          --target=x86_64-unknown-linux-gnu
          -static -no-pie -O2 -g -nostdlib
          ${ATTO_MUSL_ARCH_FLAGS}
          -I "${CMAKE_SOURCE_DIR}/userland/tls"
          -isystem "${ATTO_MUSL_SYSROOT}/include"
          "${ATTO_MUSL_SYSROOT}/lib/crt1.o"
          "${ATTO_MUSL_SYSROOT}/lib/crti.o"
          "${CMAKE_SOURCE_DIR}/userland/tls/httpsfetch.c"
          "${CMAKE_SOURCE_DIR}/userland/tls/atto_tls.c"
          "${ATTO_BEARSSL_LIB}"
          "${ATTO_MUSL_SYSROOT}/lib/libc.a"
          "${ATTO_MUSL_SYSROOT}/lib/crtn.o"
          -o "${ATTO_HTTPSFETCH_ELF}"
  DEPENDS "${ATTO_MUSL_LIBC}"
          "${ATTO_BEARSSL_LIB}"
          "${CMAKE_SOURCE_DIR}/userland/tls/httpsfetch.c"
          "${CMAKE_SOURCE_DIR}/userland/tls/atto_tls.c"
          "${CMAKE_SOURCE_DIR}/userland/tls/atto_tls.h"
  COMMENT "Building httpsfetch"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_MUSLHELLO_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          --target=x86_64-unknown-linux-gnu
          -static -no-pie -O2 -g -nostdlib
          ${ATTO_MUSL_ARCH_FLAGS}
          -isystem "${ATTO_MUSL_SYSROOT}/include"
          "${ATTO_MUSL_SYSROOT}/lib/crt1.o"
          "${ATTO_MUSL_SYSROOT}/lib/crti.o"
          "${CMAKE_SOURCE_DIR}/user/muslhello.c"
          "${ATTO_MUSL_SYSROOT}/lib/libc.a"
          "${ATTO_MUSL_SYSROOT}/lib/crtn.o"
          -o "${ATTO_MUSLHELLO_ELF}"
  DEPENDS "${ATTO_MUSL_LIBC}"
          "${CMAKE_SOURCE_DIR}/user/muslhello.c"
  COMMENT "Building musl hello"
  VERBATIM
)

file(MAKE_DIRECTORY "${ATTO_APKG_SHIM_INCLUDE}/atto")
file(WRITE "${ATTO_APKG_SHIM_INCLUDE}/atto/string.h"
  "#pragma once\n#include <string.h>\n")

add_custom_command(
  OUTPUT "${ATTO_APKG_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          --target=x86_64-unknown-linux-gnu
          -static -no-pie -O2 -g -nostdlib
          ${ATTO_MUSL_ARCH_FLAGS}
          -I "${ATTO_APKG_SHIM_INCLUDE}"
          -I "${CMAKE_SOURCE_DIR}/include"
          -I "${CMAKE_SOURCE_DIR}/userland/tls"
          -isystem "${ATTO_MUSL_SYSROOT}/include"
          "${ATTO_MUSL_SYSROOT}/lib/crt1.o"
          "${ATTO_MUSL_SYSROOT}/lib/crti.o"
          "${CMAKE_SOURCE_DIR}/userland/apkg/apkg.c"
          "${CMAKE_SOURCE_DIR}/lib/apkg.c"
          "${CMAKE_SOURCE_DIR}/userland/tls/atto_tls.c"
          "${CMAKE_SOURCE_DIR}/crypto/sha256.c"
          "${CMAKE_SOURCE_DIR}/crypto/sha512.c"
          "${CMAKE_SOURCE_DIR}/crypto/ed25519.c"
          "${ATTO_BEARSSL_LIB}"
          "${ATTO_MUSL_SYSROOT}/lib/libc.a"
          "${ATTO_MUSL_SYSROOT}/lib/crtn.o"
          -o "${ATTO_APKG_ELF}"
  DEPENDS "${ATTO_MUSL_LIBC}"
          "${ATTO_BEARSSL_LIB}"
          "${CMAKE_SOURCE_DIR}/userland/apkg/apkg.c"
          "${CMAKE_SOURCE_DIR}/lib/apkg.c"
          "${CMAKE_SOURCE_DIR}/include/atto/apkg.h"
          "${CMAKE_SOURCE_DIR}/userland/tls/atto_tls.c"
          "${CMAKE_SOURCE_DIR}/userland/tls/atto_tls.h"
          "${CMAKE_SOURCE_DIR}/crypto/sha256.c"
          "${CMAKE_SOURCE_DIR}/crypto/sha512.c"
          "${CMAKE_SOURCE_DIR}/crypto/ed25519.c"
  COMMENT "Building apkg"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_DASH_ELF}"
  COMMAND "${CMAKE_SOURCE_DIR}/tools/build-dash.sh"
          "${ATTO_DASH_SRC}"
          "${ATTO_DASH_BUILD}"
          "${ATTO_MUSL_SYSROOT}"
          "${CMAKE_C_COMPILER}"
  DEPENDS "${ATTO_MUSL_LIBC}"
          "${CMAKE_SOURCE_DIR}/tools/build-dash.sh"
          "${CMAKE_SOURCE_DIR}/tools/dash-config.sh"
          "${CMAKE_SOURCE_DIR}/tools/dash-signames.sh"
          "${ATTO_DASH_SRC}/COPYING"
          "${ATTO_DASH_SRC}/src/main.c"
  COMMENT "Building dash"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_WL_COMPOSITOR_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          -nostdlib
          -static
          -no-pie
          -ffreestanding
          -fno-stack-protector
          -fno-builtin
          ${ATTO_MUSL_ARCH_FLAGS}
          -isystem "${ATTO_MUSL_SYSROOT}/include"
          -I "${CMAKE_SOURCE_DIR}/user/wayland"
          "${ATTO_MUSL_SYSROOT}/lib/crt1.o"
          "${ATTO_MUSL_SYSROOT}/lib/crti.o"
          "${CMAKE_SOURCE_DIR}/user/wayland/compositor.c"
          "${ATTO_MUSL_SYSROOT}/lib/libc.a"
          "${ATTO_MUSL_SYSROOT}/lib/crtn.o"
          -o "${ATTO_WL_COMPOSITOR_ELF}"
  DEPENDS "${ATTO_MUSL_LIBC}"
          "${CMAKE_SOURCE_DIR}/user/wayland/compositor.c"
          "${CMAKE_SOURCE_DIR}/user/wayland/wl_proto.h"
          "${CMAKE_SOURCE_DIR}/user/wayland/font8x8.h"
  COMMENT "Building wl_compositor (musl)"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_WL_TERM_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          -nostdlib
          -static
          -no-pie
          -ffreestanding
          -fno-stack-protector
          -fno-builtin
          ${ATTO_MUSL_ARCH_FLAGS}
          -isystem "${ATTO_MUSL_SYSROOT}/include"
          -I "${CMAKE_SOURCE_DIR}/user/wayland"
          "${ATTO_MUSL_SYSROOT}/lib/crt1.o"
          "${ATTO_MUSL_SYSROOT}/lib/crti.o"
          "${CMAKE_SOURCE_DIR}/user/wayland/wl_term.c"
          "${ATTO_MUSL_SYSROOT}/lib/libc.a"
          "${ATTO_MUSL_SYSROOT}/lib/crtn.o"
          -o "${ATTO_WL_TERM_ELF}"
  DEPENDS "${ATTO_MUSL_LIBC}"
          "${CMAKE_SOURCE_DIR}/user/wayland/wl_term.c"
          "${CMAKE_SOURCE_DIR}/user/wayland/wl_client.h"
          "${CMAKE_SOURCE_DIR}/user/wayland/wl_proto.h"
          "${CMAKE_SOURCE_DIR}/user/wayland/font8x8.h"
  COMMENT "Building wl_term (musl)"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_WL_VIEW_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          -nostdlib
          -static
          -no-pie
          -ffreestanding
          -fno-stack-protector
          -fno-builtin
          ${ATTO_MUSL_ARCH_FLAGS}
          -isystem "${ATTO_MUSL_SYSROOT}/include"
          -I "${CMAKE_SOURCE_DIR}/user/wayland"
          "${ATTO_MUSL_SYSROOT}/lib/crt1.o"
          "${ATTO_MUSL_SYSROOT}/lib/crti.o"
          "${CMAKE_SOURCE_DIR}/user/wayland/wl_view.c"
          "${ATTO_MUSL_SYSROOT}/lib/libc.a"
          "${ATTO_MUSL_SYSROOT}/lib/crtn.o"
          -o "${ATTO_WL_VIEW_ELF}"
  DEPENDS "${ATTO_MUSL_LIBC}"
          "${CMAKE_SOURCE_DIR}/user/wayland/wl_view.c"
          "${CMAKE_SOURCE_DIR}/user/wayland/wl_client.h"
          "${CMAKE_SOURCE_DIR}/user/wayland/wl_proto.h"
  COMMENT "Building wl_view (musl)"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_MUSLHELLO_DYN_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          --target=x86_64-unknown-linux-gnu
          -no-pie -O2 -g -nostdlib
          ${ATTO_MUSL_ARCH_FLAGS}
          -isystem "${ATTO_MUSL_SYSROOT}/include"
          "${ATTO_MUSL_SYSROOT}/lib/crt1.o"
          "${ATTO_MUSL_SYSROOT}/lib/crti.o"
          "${CMAKE_SOURCE_DIR}/user/muslhello.c"
          -L"${ATTO_MUSL_SYSROOT}/lib"
          -l:libc.so
          "${ATTO_MUSL_SYSROOT}/lib/crtn.o"
          -Wl,-dynamic-linker,/lib/ld-musl-x86_64.so.1
          -o "${ATTO_MUSLHELLO_DYN_ELF}"
  DEPENDS "${ATTO_MUSL_LIBC}"
          "${CMAKE_SOURCE_DIR}/user/muslhello.c"
  COMMENT "Building dynamic musl hello"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_ECHO_DYN_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          --target=x86_64-unknown-linux-gnu
          -no-pie -O2 -g -nostdlib
          ${ATTO_MUSL_ARCH_FLAGS}
          -isystem "${ATTO_MUSL_SYSROOT}/include"
          "${ATTO_MUSL_SYSROOT}/lib/crt1.o"
          "${ATTO_MUSL_SYSROOT}/lib/crti.o"
          "${CMAKE_SOURCE_DIR}/user/echo.c"
          -L"${ATTO_MUSL_SYSROOT}/lib"
          -l:libc.so
          "${ATTO_MUSL_SYSROOT}/lib/crtn.o"
          -Wl,-dynamic-linker,/lib/ld-musl-x86_64.so.1
          -o "${ATTO_ECHO_DYN_ELF}"
  DEPENDS "${ATTO_MUSL_LIBC}"
          "${CMAKE_SOURCE_DIR}/user/echo.c"
  COMMENT "Building dynamic echo"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_LIBDL_SO}"
  COMMAND "${CMAKE_C_COMPILER}"
          --target=x86_64-unknown-none-elf
          -ffreestanding -fno-builtin -fno-stack-protector
          -fPIC -mno-red-zone -mno-sse -mno-sse2 -mno-mmx -mno-80387
          -Wall -Wextra -Werror -O2 -nostdlib -fuse-ld=lld -Wl,-no-pie
          -Wl,-shared -Wl,--soname,libdl.so -Wl,--no-undefined
          -o "${ATTO_LIBDL_SO}"
          "${CMAKE_SOURCE_DIR}/user/libdl.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/libdl.c"
  COMMENT "Building libdl.so"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_LIBPLUGIN_SO}"
  COMMAND "${CMAKE_C_COMPILER}"
          --target=x86_64-unknown-none-elf
          -ffreestanding -fno-builtin -fno-stack-protector
          -fPIC -mno-red-zone -mno-sse -mno-sse2 -mno-mmx -mno-80387
          -Wall -Wextra -Werror -O2 -nostdlib -fuse-ld=lld -Wl,-no-pie
          -Wl,-shared -Wl,--soname,libplugin.so -Wl,--no-undefined
          -o "${ATTO_LIBPLUGIN_SO}"
          "${CMAKE_SOURCE_DIR}/user/plugin.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/plugin.c"
  COMMENT "Building libplugin.so"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_DLTEST_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          --target=x86_64-unknown-linux-gnu
          -ffreestanding -fno-builtin -fno-stack-protector
          -fPIC -mno-red-zone -mno-sse -mno-sse2 -mno-mmx -mno-80387
          -Wall -Wextra -Werror -O2 -nostdlib -fuse-ld=lld
          -Wl,-pie -Wl,-dynamic-linker,/lib/ld-atto.so
          -Wl,-e,_start -Wl,--build-id=none
          "${ATTO_LIBDL_SO}"
          -o "${ATTO_DLTEST_ELF}"
          "${CMAKE_SOURCE_DIR}/user/dltest.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/dltest.c" "${ATTO_LIBDL_SO}"
  COMMENT "Building dltest"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_RELROTEST_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          --target=x86_64-unknown-none-elf
          -ffreestanding -fno-builtin -fno-stack-protector
          -fPIC -mno-red-zone -mno-sse -mno-sse2 -mno-mmx -mno-80387
          -Wall -Wextra -Werror -O2 -nostdlib -fuse-ld=lld
          -Wl,-pie -Wl,-dynamic-linker,/lib/ld-atto.so
          -Wl,-z,relro -Wl,-z,now -Wl,-e,_start -Wl,--build-id=none
          -o "${ATTO_RELROTEST_ELF}"
          "${CMAKE_SOURCE_DIR}/user/relrotest.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/relrotest.c"
  COMMENT "Building relrotest"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_DASH_DYN_ELF}"
  COMMAND "${CMAKE_SOURCE_DIR}/tools/build-dash.sh"
          "${ATTO_DASH_SRC}"
          "${ATTO_DASH_DYN_BUILD}"
          "${ATTO_MUSL_SYSROOT}"
          "${CMAKE_C_COMPILER}"
          "dynamic"
  DEPENDS "${ATTO_MUSL_LIBC}"
          "${CMAKE_SOURCE_DIR}/tools/build-dash.sh"
          "${CMAKE_SOURCE_DIR}/tools/dash-config.sh"
          "${CMAKE_SOURCE_DIR}/tools/dash-signames.sh"
          "${ATTO_DASH_SRC}/COPYING"
          "${ATTO_DASH_SRC}/src/main.c"
  COMMENT "Building dynamic dash"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_FSCK_MSDOSFS_ELF}"
  COMMAND "${CMAKE_SOURCE_DIR}/tools/build-fsck-msdosfs.sh"
          "${ATTO_FSCK_MSDOSFS_SRC}"
          "${ATTO_FSCK_MSDOSFS_BUILD}"
          "${ATTO_MUSL_SYSROOT}"
          "${CMAKE_C_COMPILER}"
  DEPENDS "${ATTO_MUSL_LIBC}"
          "${CMAKE_SOURCE_DIR}/tools/build-fsck-msdosfs.sh"
          "${ATTO_FSCK_MSDOSFS_SRC}/boot.c"
          "${ATTO_FSCK_MSDOSFS_SRC}/check.c"
          "${ATTO_FSCK_MSDOSFS_SRC}/dir.c"
          "${ATTO_FSCK_MSDOSFS_SRC}/fat.c"
          "${ATTO_FSCK_MSDOSFS_SRC}/main.c"
          "${ATTO_FSCK_MSDOSFS_SRC}/ext.h"
          "${ATTO_FSCK_MSDOSFS_SRC}/dosfs.h"
          "${ATTO_FSCK_MSDOSFS_SRC}/compat/fsutil.h"
          "${ATTO_FSCK_MSDOSFS_SRC}/compat/atto_compat.c"
          "${ATTO_FSCK_MSDOSFS_SRC}/compat/sys/cdefs.h"
          "${ATTO_FSCK_MSDOSFS_SRC}/compat/sys/endian.h"
          "${ATTO_FSCK_MSDOSFS_SRC}/compat/sys/limits.h"
          "${ATTO_FSCK_MSDOSFS_SRC}/compat/sys/param.h"
          "${ATTO_FSCK_MSDOSFS_SRC}/compat/sys/queue.h"
  COMMENT "Building fsck_msdosfs"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_TOYBOX_ELF}"
  COMMAND "${CMAKE_SOURCE_DIR}/tools/build-toybox.sh"
          "${ATTO_TOYBOX_SRC}"
          "${ATTO_TOYBOX_BUILD}"
          "${ATTO_MUSL_SYSROOT}"
          "${CMAKE_C_COMPILER}"
  DEPENDS "${ATTO_MUSL_LIBC}"
          "${CMAKE_SOURCE_DIR}/tools/build-toybox.sh"
          "${ATTO_TOYBOX_SRC}/atto.config"
          "${ATTO_TOYBOX_SRC}/LICENSE"
          "${ATTO_TOYBOX_SRC}/Makefile"
          "${ATTO_TOYBOX_SRC}/main.c"
          "${ATTO_TOYBOX_SRC}/lib/portability.c"
          "${ATTO_TOYBOX_SRC}/lib/xwrap.c"
  COMMENT "Building toybox"
  VERBATIM
)

set(ATTO_USER_CFLAGS
  --target=x86_64-unknown-none-elf
  -ffreestanding
  -fno-builtin
  -fno-stack-protector
  -fno-pie
  -fno-pic
  -fno-asynchronous-unwind-tables
  -fno-unwind-tables
  -mno-red-zone
  -mno-sse
  -mno-sse2
  -mno-mmx
  -mno-80387
  -Wall
  -Wextra
  -Werror
  -O2
  -g
)

set(ATTO_USER_LDFLAGS
  -nostdlib
  -static
  -fuse-ld=lld
  -Wl,-T,${CMAKE_SOURCE_DIR}/user/user.ld
  -Wl,-e,_start
  -Wl,--build-id=none
)

file(GLOB ATTO_USER_LIBC_SOURCES CONFIGURE_DEPENDS
     "${CMAKE_SOURCE_DIR}/user/libc/*.c")

set(ATTO_USER_COMMON
  "${CMAKE_SOURCE_DIR}/user/libc/crt0.S"
  ${ATTO_USER_LIBC_SOURCES}
)

set(ATTO_USER_SSE_CFLAGS
  --target=x86_64-unknown-none-elf
  -march=x86-64
  -mno-avx
  -mno-avx2
  -mno-avx512f
  -ffreestanding
  -fno-builtin
  -fno-stack-protector
  -fno-pie
  -fno-pic
  -fno-asynchronous-unwind-tables
  -fno-unwind-tables
  -mno-red-zone
  -Wall
  -Wextra
  -Werror
  -O2
  -g
)

add_custom_command(
  OUTPUT "${ATTO_SSETEST_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_SSE_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_SSETEST_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/ssetest.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/ssetest.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user ssetest"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_TIMERTEST_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_TIMERTEST_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/timertest.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/timertest.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user timertest"
  VERBATIM
)


add_custom_command(
  OUTPUT "${ATTO_INIT_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_INIT_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/init.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/init.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user init"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_HELLO_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_HELLO_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/hello.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/hello.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user hello"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_PIPETEST_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_PIPETEST_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/pipetest.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/pipetest.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user pipetest"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_DUPTEST_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_DUPTEST_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/duptest.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/duptest.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user duptest"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_MUXTEST_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_MUXTEST_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/muxtest.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/muxtest.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user muxtest"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_SIGTEST_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_SIGTEST_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/sigtest.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/sigtest.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user sigtest"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_JOBTEST_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_JOBTEST_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/jobtest.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/jobtest.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user jobtest"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_COWTEST_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_COWTEST_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/cowtest.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/cowtest.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user cowtest"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_DISKTEST_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_DISKTEST_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/disktest.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/disktest.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user disktest"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_NVMETEST_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_NVMETEST_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/nvmetest.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/nvmetest.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user nvmetest"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_USBTEST_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_USBTEST_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/usbtest.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/usbtest.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user usbtest"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_PARTITIONTEST_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_PARTITIONTEST_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/partitiontest.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/partitiontest.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user partitiontest"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_EXT2TEST_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_EXT2TEST_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/ext2test.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/ext2test.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user ext2test"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_EXT4TEST_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_EXT4TEST_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/ext4test.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/ext4test.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user ext4test"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_POSIXFSTEST_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_POSIXFSTEST_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/posixfs.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/posixfs.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user posixfs"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_SYMLINKTEST_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_SYMLINKTEST_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/symlinktest.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/symlinktest.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user symlinktest"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_PROCTEST_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_PROCTEST_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/proctest.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/proctest.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user proctest"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_DEBUGFSTEST_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_DEBUGFSTEST_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/debugfstest.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/debugfstest.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user debugfstest"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_NSTEST_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_NSTEST_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/nstest.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/nstest.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user nstest"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_ISOTEST_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_ISOTEST_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/isotest.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/isotest.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user isotest"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_FAT32TEST_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_FAT32TEST_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/fat32test.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/fat32test.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user fat32test"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_KMSTEST_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_KMSTEST_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/kmstest.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/kmstest.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user kmstest"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_FSCK_MSDOSFS_TEST_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_FSCK_MSDOSFS_TEST_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/fsck_msdosfs_test.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/fsck_msdosfs_test.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user fsck_msdosfs_test"
  VERBATIM
)


add_custom_command(
  OUTPUT "${ATTO_CACHETEST_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_CACHETEST_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/cachetest.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/cachetest.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user cachetest"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_SOAK_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_SOAK_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/soak.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/soak.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user soak"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_PING_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_PING_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/ping.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/ping.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user ping"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_UDPECHO_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_UDPECHO_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/udpecho.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/udpecho.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user udpecho"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_PING6_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_PING6_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/ping6.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/ping6.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user ping6"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_UDPECHO6_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_UDPECHO6_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/udpecho6.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/udpecho6.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user udpecho6"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_TCPECHO_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_TCPECHO_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/tcpecho.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/tcpecho.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user tcpecho"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_TCPECHO6_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_TCPECHO6_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/tcpecho6.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/tcpecho6.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user tcpecho6"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_RA6TEST_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_RA6TEST_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/ra6test.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/ra6test.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user ra6test"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_DHCP_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_DHCP_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/dhcp.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/dhcp.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user dhcp"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_NSLOOKUP_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_NSLOOKUP_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/nslookup.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/nslookup.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user nslookup"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_DNSTEST_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_DNSTEST_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/dnstest.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/dnstest.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user dnstest"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_POSIXTEST_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_POSIXTEST_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/posixtest.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/posixtest.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user posixtest"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_PTHREADTEST_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_PTHREADTEST_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/pthreadtest.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/pthreadtest.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user pthreadtest"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_ABITEST_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_ABITEST_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/abitest.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/abitest.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user abitest"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_SECURITYTEST_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_SECURITYTEST_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/securitytest.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/securitytest.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user securitytest"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_MMAPFILE_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_MMAPFILE_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/mmapfile.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/mmapfile.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user mmapfile"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_MMAPFAULT_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_MMAPFAULT_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/mmapfault.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/mmapfault.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user mmapfault"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_PIETEST_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          --target=x86_64-unknown-none-elf
          -ffreestanding
          -nostdlib
          -fuse-ld=lld
          -Wl,-pie
          -Wl,--no-dynamic-linker
          -Wl,-e,_start
          -Wl,--build-id=none
          -o "${ATTO_PIETEST_ELF}"
          "${CMAKE_SOURCE_DIR}/user/pietest.S"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/pietest.S"
  COMMENT "Building user pietest"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_INTERPSTUB_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          --target=x86_64-unknown-none-elf
          -ffreestanding
          -nostdlib
          -fuse-ld=lld
          -Wl,-pie
          -Wl,--no-dynamic-linker
          -Wl,-e,_start
          -Wl,--build-id=none
          -o "${ATTO_INTERPSTUB_ELF}"
          "${CMAKE_SOURCE_DIR}/user/interpstub.S"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/interpstub.S"
  COMMENT "Building user interpstub"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_INTERPMAIN_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          --target=x86_64-unknown-none-elf
          -ffreestanding
          -fno-pie
          -nostdlib
          -fuse-ld=lld
          -no-pie
          -Wl,-no-pie
          -Wl,-T,${CMAKE_SOURCE_DIR}/user/interpmain.ld
          -Wl,-e,_start
          -Wl,--build-id=none
          -o "${ATTO_INTERPMAIN_ELF}"
          "${CMAKE_SOURCE_DIR}/user/interpmain.S"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/interpmain.S"
          "${CMAKE_SOURCE_DIR}/user/interpmain.ld"
  COMMENT "Building user interpmain"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_LDSO_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          --target=x86_64-unknown-none-elf
          -ffreestanding
          -fno-builtin
          -fno-stack-protector
          -fno-pie
          -fno-pic
          -fno-asynchronous-unwind-tables
          -fno-unwind-tables
          -mno-red-zone
          -mno-sse
          -mno-sse2
          -mno-mmx
          -mno-80387
          -Wall
          -Wextra
          -Werror
          -O2
          -nostdlib
          -fuse-ld=lld
          -Wl,-no-pie
          -Wl,-T,${CMAKE_SOURCE_DIR}/user/ldso.ld
          -Wl,-e,_start
          -Wl,--build-id=none
          -o "${ATTO_LDSO_ELF}"
          "${CMAKE_SOURCE_DIR}/user/ldso_start.S"
          "${CMAKE_SOURCE_DIR}/user/ldso.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/ldso_start.S"
          "${CMAKE_SOURCE_DIR}/user/ldso.c"
          "${CMAKE_SOURCE_DIR}/user/ldso.ld"
  COMMENT "Building user ld-atto"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_LIBDYN_SO}"
  COMMAND "${CMAKE_C_COMPILER}"
          --target=x86_64-unknown-none-elf
          -ffreestanding
          -fno-builtin
          -fno-stack-protector
          -fPIC
          -mno-red-zone
          -mno-sse
          -mno-sse2
          -mno-mmx
          -mno-80387
          -Wall
          -Wextra
          -Werror
          -O2
          -nostdlib
          -fuse-ld=lld
          -Wl,-no-pie
          -Wl,-shared
          -Wl,--soname,libdyn.so
          -Wl,--no-undefined
          -o "${ATTO_LIBDYN_SO}"
          "${CMAKE_SOURCE_DIR}/user/libdyn.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/libdyn.c"
  COMMENT "Building libdyn.so"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_DYNTEST_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          --target=x86_64-unknown-linux-gnu
          -ffreestanding
          -fno-builtin
          -fno-stack-protector
          -fPIC
          -mno-red-zone
          -mno-sse
          -mno-sse2
          -mno-mmx
          -mno-80387
          -Wall
          -Wextra
          -Werror
          -O2
          -nostdlib
          -fuse-ld=lld
          -Wl,-pie
          -Wl,-dynamic-linker,/lib/ld-atto.so
          -Wl,-e,_start
          -Wl,--build-id=none
          "${ATTO_LIBDYN_SO}"
          -o "${ATTO_DYNTEST_ELF}"
          "${CMAKE_SOURCE_DIR}/user/dyntest.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/dyntest.c"
          "${ATTO_LIBDYN_SO}"
  COMMENT "Building dyntest"
  VERBATIM
)

add_custom_command(
  OUTPUT "${ATTO_SH_ELF}"
  COMMAND "${CMAKE_C_COMPILER}"
          ${ATTO_USER_CFLAGS}
          ${ATTO_USER_LDFLAGS}
          -o "${ATTO_SH_ELF}"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/sh.c"
  DEPENDS "${CMAKE_SOURCE_DIR}/user/sh.c"
          ${ATTO_USER_COMMON}
          "${CMAKE_SOURCE_DIR}/user/user.ld"
  COMMENT "Building user shell"
  VERBATIM
)


set(ATTO_INITRAMFS "${CMAKE_BINARY_DIR}/initramfs.cpio")
set(ATTO_INITRAMFS_ROOT "${CMAKE_BINARY_DIR}/initramfs-root")
file(GLOB_RECURSE ATTO_INITRAMFS_FILES CONFIGURE_DEPENDS
     "${CMAKE_SOURCE_DIR}/initramfs/*")

add_custom_command(
  OUTPUT "${ATTO_INITRAMFS}"
  COMMAND "${CMAKE_COMMAND}" -E rm -rf "${ATTO_INITRAMFS_ROOT}"
  COMMAND "${CMAKE_COMMAND}" -E make_directory "${ATTO_INITRAMFS_ROOT}"
  COMMAND "${CMAKE_COMMAND}" -E copy_directory
          "${CMAKE_SOURCE_DIR}/initramfs"
          "${ATTO_INITRAMFS_ROOT}"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_INIT_ELF}"
          "${ATTO_INITRAMFS_ROOT}/init"
  COMMAND "${CMAKE_COMMAND}" -E make_directory
          "${ATTO_INITRAMFS_ROOT}/bin"
  COMMAND "${CMAKE_COMMAND}" -E make_directory
          "${ATTO_INITRAMFS_ROOT}/lib"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_SH_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/sh"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_HELLO_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/hello"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_PIPETEST_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/pipetest"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_DUPTEST_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/duptest"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_MUXTEST_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/muxtest"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_SIGTEST_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/sigtest"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_JOBTEST_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/jobtest"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_COWTEST_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/cowtest"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_DISKTEST_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/disktest"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_NVMETEST_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/nvmetest"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_USBTEST_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/usbtest"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_PARTITIONTEST_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/partitiontest"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_EXT2TEST_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/ext2test"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_EXT4TEST_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/ext4test"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_POSIXFSTEST_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/posixfs"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_SYMLINKTEST_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/symlinktest"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_PROCTEST_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/proctest"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_DEBUGFSTEST_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/debugfstest"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_NSTEST_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/nstest"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_ISOTEST_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/isotest"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_FAT32TEST_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/fat32test"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_KMSTEST_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/kmstest"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_CACHETEST_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/cachetest"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_SOAK_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/soak"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_FSCK_MSDOSFS_TEST_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/fsck_msdosfs_test"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_PING_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/ping"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_UDPECHO_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/udpecho"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_PING6_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/ping6"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_UDPECHO6_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/udpecho6"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_TCPECHO_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/tcpecho"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_TCPECHO6_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/tcpecho6"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_RA6TEST_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/ra6test"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_DHCP_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/dhcp"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_NSLOOKUP_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/nslookup"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_DNSTEST_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/dnstest"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_POSIXTEST_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/posixtest"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_PTHREADTEST_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/pthreadtest"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_ABITEST_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/abitest"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_SECURITYTEST_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/securitytest"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_MMAPFILE_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/mmapfile"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_MMAPFAULT_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/mmapfault"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_PIETEST_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/pietest"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_INTERPSTUB_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/interpstub"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_INTERPMAIN_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/interpmain"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_SSETEST_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/ssetest"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_TIMERTEST_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/timertest"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_MUSLHELLO_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/muslhello"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_HTTPSFETCH_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/httpsfetch"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_WL_COMPOSITOR_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/wl_compositor"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_WL_TERM_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/wl_term"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_WL_VIEW_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/wl_view"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_DASH_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/dash"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_FSCK_MSDOSFS_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/fsck_msdosfs"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_TOYBOX_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/toybox"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${CMAKE_SOURCE_DIR}/user/toyboxtest.sh"
          "${ATTO_INITRAMFS_ROOT}/bin/toyboxtest"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_LDSO_ELF}"
          "${ATTO_INITRAMFS_ROOT}/lib/ld-atto.so"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_LIBDYN_SO}"
          "${ATTO_INITRAMFS_ROOT}/lib/libdyn.so"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_DYNTEST_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/dyntest"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_MUSL_SYSROOT}/lib/libc.so"
          "${ATTO_INITRAMFS_ROOT}/lib/libc.so"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_MUSL_SYSROOT}/lib/libc.so"
          "${ATTO_INITRAMFS_ROOT}/lib/ld-musl-x86_64.so.1"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_MUSLHELLO_DYN_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/muslhello-dyn"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_ECHO_DYN_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/echo-dyn"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_DASH_DYN_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/dash-dyn"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_LIBDL_SO}"
          "${ATTO_INITRAMFS_ROOT}/lib/libdl.so"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_LIBPLUGIN_SO}"
          "${ATTO_INITRAMFS_ROOT}/lib/libplugin.so"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_DLTEST_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/dltest"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_RELROTEST_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/relrotest"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${ATTO_APKG_ELF}"
          "${ATTO_INITRAMFS_ROOT}/bin/apkg"
  COMMAND "${CMAKE_SOURCE_DIR}/tools/ao-build-module.sh"
          "${CMAKE_BINARY_DIR}"
          "${CMAKE_C_COMPILER}"
  COMMAND "${CMAKE_COMMAND}" -E make_directory
          "${ATTO_INITRAMFS_ROOT}/mod"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${CMAKE_BINARY_DIR}/mod/hello.ao"
          "${ATTO_INITRAMFS_ROOT}/mod/hello.ao"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${CMAKE_BINARY_DIR}/mod/hello-badsig.ao"
          "${ATTO_INITRAMFS_ROOT}/mod/hello-badsig.ao"
  COMMAND "${CMAKE_COMMAND}" -E copy
          "${CMAKE_BINARY_DIR}/mod/hello-badmeta.ao"
          "${ATTO_INITRAMFS_ROOT}/mod/hello-badmeta.ao"
  COMMAND chmod 600 "${ATTO_INITRAMFS_ROOT}/secret.txt"
  COMMAND "${CMAKE_SOURCE_DIR}/tools/install-iwlwifi-firmware.sh"
          "${ATTO_IWLWIFI_FIRMWARE}"
          "${ATTO_INITRAMFS_ROOT}"
          "${ATTO_IWLWIFI_FIRMWARE_NAME}"
  COMMAND "${CMAKE_SOURCE_DIR}/tools/mkinitramfs.sh"
          "${ATTO_INITRAMFS_ROOT}"
          "${ATTO_INITRAMFS}"
  DEPENDS ${ATTO_INITRAMFS_FILES}
          "${CMAKE_SOURCE_DIR}/user/toyboxtest.sh"
          ${_ATTO_IWLWIFI_FW_DEP}
          "${ATTO_INIT_ELF}"
          "${ATTO_SH_ELF}"
          "${ATTO_HELLO_ELF}"
          "${ATTO_PIPETEST_ELF}"
          "${ATTO_DUPTEST_ELF}"
          "${ATTO_MUXTEST_ELF}"
          "${ATTO_SIGTEST_ELF}"
          "${ATTO_JOBTEST_ELF}"
          "${ATTO_COWTEST_ELF}"
          "${ATTO_DISKTEST_ELF}"
          "${ATTO_NVMETEST_ELF}"
          "${ATTO_USBTEST_ELF}"
          "${ATTO_PARTITIONTEST_ELF}"
          "${ATTO_EXT2TEST_ELF}"
          "${ATTO_EXT4TEST_ELF}"
          "${ATTO_POSIXFSTEST_ELF}"
          "${ATTO_SYMLINKTEST_ELF}"
          "${ATTO_PROCTEST_ELF}"
          "${ATTO_DEBUGFSTEST_ELF}"
          "${ATTO_NSTEST_ELF}"
          "${ATTO_ISOTEST_ELF}"
          "${ATTO_FAT32TEST_ELF}"
          "${ATTO_KMSTEST_ELF}"
          "${ATTO_CACHETEST_ELF}"
          "${ATTO_SOAK_ELF}"
          "${ATTO_SECURITYTEST_ELF}"
          "${ATTO_FSCK_MSDOSFS_TEST_ELF}"
          "${ATTO_PING_ELF}"
          "${ATTO_UDPECHO_ELF}"
          "${ATTO_PING6_ELF}"
          "${ATTO_UDPECHO6_ELF}"
          "${ATTO_TCPECHO_ELF}"
          "${ATTO_TCPECHO6_ELF}"
          "${ATTO_RA6TEST_ELF}"
          "${ATTO_DHCP_ELF}"
          "${ATTO_NSLOOKUP_ELF}"
          "${ATTO_DNSTEST_ELF}"
          "${ATTO_POSIXTEST_ELF}"
          "${ATTO_PTHREADTEST_ELF}"
          "${ATTO_ABITEST_ELF}"
          "${ATTO_MMAPFILE_ELF}"
          "${ATTO_MMAPFAULT_ELF}"
          "${ATTO_PIETEST_ELF}"
          "${ATTO_INTERPSTUB_ELF}"
          "${ATTO_INTERPMAIN_ELF}"
          "${ATTO_SSETEST_ELF}"
          "${ATTO_TIMERTEST_ELF}"
          "${ATTO_MUSLHELLO_ELF}"
          "${ATTO_HTTPSFETCH_ELF}"
          "${ATTO_WL_COMPOSITOR_ELF}"
          "${ATTO_WL_TERM_ELF}"
          "${ATTO_WL_VIEW_ELF}"
          "${ATTO_DASH_ELF}"
          "${ATTO_FSCK_MSDOSFS_ELF}"
          "${ATTO_TOYBOX_ELF}"
          "${ATTO_LDSO_ELF}"
          "${ATTO_LIBDYN_SO}"
          "${ATTO_DYNTEST_ELF}"
          "${ATTO_MUSLHELLO_DYN_ELF}"
          "${ATTO_ECHO_DYN_ELF}"
          "${ATTO_DASH_DYN_ELF}"
          "${ATTO_LIBDL_SO}"
          "${ATTO_LIBPLUGIN_SO}"
          "${ATTO_DLTEST_ELF}"
          "${ATTO_RELROTEST_ELF}"
          "${ATTO_APKG_ELF}"
          "${CMAKE_SOURCE_DIR}/tools/mkinitramfs.sh"
          "${CMAKE_SOURCE_DIR}/tools/ao-build-module.sh"
          "${CMAKE_SOURCE_DIR}/tools/ao-mkmodinfo"
          "${CMAKE_SOURCE_DIR}/tools/atto-sign"
          "${CMAKE_SOURCE_DIR}/tools/keys/ao-test.key"
          "${CMAKE_SOURCE_DIR}/modules/hello_ao/hello.c"
  COMMENT "Building initramfs"
  VERBATIM
)

add_custom_target(initramfs DEPENDS "${ATTO_INITRAMFS}")

set(ATTO_ISO "${CMAKE_BINARY_DIR}/atto.iso")

add_custom_command(
  OUTPUT "${ATTO_ISO}"
  COMMAND "${CMAKE_SOURCE_DIR}/tools/mkiso.sh"
          "${CMAKE_BINARY_DIR}"
          "${CMAKE_SOURCE_DIR}"
          "${ATTO_LIMINE_DIR}"
          "${ATTO_ISO}"
  DEPENDS atto.elf "${ATTO_LIMINE_DIR}/limine-bios.sys" "${ATTO_INITRAMFS}"
  COMMENT "Building bootable ISO"
  VERBATIM
)

add_custom_target(iso ALL DEPENDS "${ATTO_ISO}" "${ATTO_INITRAMFS}")

set(ATTO_USB_IMG "${CMAKE_BINARY_DIR}/atto-usb.img")

add_custom_command(
  OUTPUT "${ATTO_USB_IMG}"
  COMMAND "${CMAKE_SOURCE_DIR}/tools/mk-usb.sh"
          "${CMAKE_BINARY_DIR}"
          "${CMAKE_SOURCE_DIR}"
          "${ATTO_LIMINE_DIR}"
          "${ATTO_USB_IMG}"
  DEPENDS atto.elf "${ATTO_LIMINE_DIR}/BOOTX64.EFI" "${ATTO_INITRAMFS}"
  COMMENT "Building bootable USB image"
  VERBATIM
)

add_custom_target(usb-image DEPENDS "${ATTO_USB_IMG}")

add_custom_target(run
  COMMAND "${CMAKE_SOURCE_DIR}/tools/run-qemu.sh" "${ATTO_ISO}"
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(smoke
  COMMAND "${CMAKE_SOURCE_DIR}/tools/smoke.sh" "${ATTO_ISO}" boot
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(kaslr-check
  COMMAND "${CMAKE_SOURCE_DIR}/tools/kaslr-check.sh" "${ATTO_ISO}"
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(shell-check
  COMMAND "${CMAKE_SOURCE_DIR}/tools/shell-check.sh" "${ATTO_ISO}"
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(disk-check
  COMMAND "${CMAKE_SOURCE_DIR}/tools/disk-check.sh" "${ATTO_ISO}"
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(nvme-check
  COMMAND "${CMAKE_SOURCE_DIR}/tools/nvme-check.sh" "${ATTO_ISO}"
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(usb-check
  COMMAND "${CMAKE_SOURCE_DIR}/tools/usb-check.sh" "${ATTO_ISO}"
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)
add_custom_target(partition-check
  COMMAND "${CMAKE_SOURCE_DIR}/tools/partition-check.sh" "${ATTO_ISO}"
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(usb-hid-check
  COMMAND "${CMAKE_SOURCE_DIR}/tools/usb-hid-check.sh" "${ATTO_ISO}"
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(usb-net-check
  COMMAND "${CMAKE_SOURCE_DIR}/tools/usb-net-check.sh" "${ATTO_ISO}"
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(ps2-check
  COMMAND "${CMAKE_SOURCE_DIR}/tools/ps2-check.sh" "${ATTO_ISO}"
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(ps2-kbd-check
  COMMAND "${CMAKE_SOURCE_DIR}/tools/ps2-kbd-check.sh" "${ATTO_ISO}"
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(pointer-check
  COMMAND "${CMAKE_SOURCE_DIR}/tools/pointer-check.sh" "${ATTO_ISO}"
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(audio-check
  COMMAND "${CMAKE_SOURCE_DIR}/tools/audio-check.sh" "${ATTO_ISO}"
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(ext2-check
  COMMAND "${CMAKE_SOURCE_DIR}/tools/ext2-check.sh" "${ATTO_ISO}"
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(ext3-check
  COMMAND "${CMAKE_SOURCE_DIR}/tools/ext3-check.sh" "${ATTO_ISO}"
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(ext4-check
  COMMAND "${CMAKE_SOURCE_DIR}/tools/ext4-check.sh" "${ATTO_ISO}"
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(iso9660-check
  COMMAND "${CMAKE_SOURCE_DIR}/tools/iso9660-check.sh" "${ATTO_ISO}"
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(fsck-msdosfs-check
  COMMAND "${CMAKE_SOURCE_DIR}/tools/fsck-msdosfs-check.sh" "${ATTO_ISO}"
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(toybox-check
  COMMAND "${CMAKE_SOURCE_DIR}/tools/toybox-check.sh" "${ATTO_ISO}"
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(fb-check
  COMMAND "${CMAKE_SOURCE_DIR}/tools/fb-check.sh" "${ATTO_ISO}"
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(uefi-boot-check
  COMMAND "${CMAKE_SOURCE_DIR}/tools/uefi-boot-check.sh" "${ATTO_ISO}"
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(usb-uefi-check
  COMMAND "${CMAKE_SOURCE_DIR}/tools/usb-uefi-check.sh" "${ATTO_USB_IMG}"
  DEPENDS "${ATTO_USB_IMG}"
  USES_TERMINAL
)

add_custom_target(fb-check-uefi
  COMMAND "${CMAKE_SOURCE_DIR}/tools/fb-check.sh" "${ATTO_ISO}" uefi
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(virtio-gpu-check
  COMMAND "${CMAKE_SOURCE_DIR}/tools/virtio-gpu-check.sh" "${ATTO_ISO}"
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(static-analysis
  COMMAND "${CMAKE_SOURCE_DIR}/tools/static-analysis.sh"
          "${CMAKE_BINARY_DIR}" --all
  USES_TERMINAL
)

add_custom_target(net-check
  COMMAND "${CMAKE_SOURCE_DIR}/tools/net-check.sh" "${ATTO_ISO}"
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(wifi-check
  COMMAND "${CMAKE_SOURCE_DIR}/tools/wifi-check.sh"
  USES_TERMINAL
)

add_custom_target(net-e1000-check
  COMMAND "${CMAKE_SOURCE_DIR}/tools/net-e1000-check.sh" "${ATTO_ISO}"
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(net-virtio-check
  COMMAND "${CMAKE_SOURCE_DIR}/tools/net-virtio-check.sh" "${ATTO_ISO}"
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(tcp-check
  COMMAND "${CMAKE_SOURCE_DIR}/tools/tcp-check.sh" "${ATTO_ISO}"
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(dhcp-check
  COMMAND "${CMAKE_SOURCE_DIR}/tools/dhcp-check.sh" "${ATTO_ISO}"
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(dns-check
  COMMAND "${CMAKE_SOURCE_DIR}/tools/dns-check.sh" "${ATTO_ISO}"
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(musl-check
  COMMAND "${CMAKE_SOURCE_DIR}/tools/musl-check.sh" "${ATTO_ISO}"
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(dash-check
  COMMAND "${CMAKE_SOURCE_DIR}/tools/dash-check.sh" "${ATTO_ISO}"
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(sse-check
  COMMAND "${CMAKE_SOURCE_DIR}/tools/sse-check.sh" "${ATTO_ISO}"
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(l2-check-virtio
  COMMAND "${CMAKE_SOURCE_DIR}/tools/l2-check.sh" "${ATTO_ISO}" virtio
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(l2-check-e1000
  COMMAND "${CMAKE_SOURCE_DIR}/tools/l2-check.sh" "${ATTO_ISO}" e1000
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(net6-virtio-check
  COMMAND "${CMAKE_SOURCE_DIR}/tools/net6-virtio-check.sh" "${ATTO_ISO}"
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(net6-e1000-check
  COMMAND "${CMAKE_SOURCE_DIR}/tools/net6-e1000-check.sh" "${ATTO_ISO}"
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(l2-check6-virtio
  COMMAND "${CMAKE_SOURCE_DIR}/tools/l2-check6.sh" "${ATTO_ISO}" virtio
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(l2-check6-e1000
  COMMAND "${CMAKE_SOURCE_DIR}/tools/l2-check6.sh" "${ATTO_ISO}" e1000
  DEPENDS "${ATTO_ISO}"
  USES_TERMINAL
)

add_custom_target(smp-check
  COMMAND "${CMAKE_SOURCE_DIR}/tools/smp-check.sh" "${ATTO_ISO}" 1
  COMMAND "${CMAKE_SOURCE_DIR}/tools/smp-check.sh" "${ATTO_ISO}" 4
  DEPENDS iso
  VERBATIM
)

add_custom_target(check-unit
  COMMAND "${CMAKE_SOURCE_DIR}/tools/unit-test.sh"
  WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
  USES_TERMINAL
)
