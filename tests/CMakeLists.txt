# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

cmake_minimum_required(VERSION 3.20)
project(atto_host_tests LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

option(ATTO_HOST_TEST_SANITIZERS
  "Build host tests with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)

enable_testing()

set(ATTO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/..")

add_executable(atto-unit-tests
  test_main.c
  test_string.c
  test_page_ref.c
  test_checksum.c
  test_iwl_fw.c
  test_hid_report.c
  test_acpi_aml.c
  test_usb_nic_parse.c
  test_acpi_power.c
  test_acpi_ec.c
  test_acpi_sci.c
  test_dns_parse.c
  test_dns_aaaa.c
  test_nd_ra.c
  test_dhcp_parse.c
  test_partition_parse.c
  test_ext2_bitmap.c
  test_iso9660.c
  test_crypto.c
  test_ed25519.c
  test_ao_modinfo.c
  test_debugfs.c
  test_wpa.c
  test_ldso_util.c
  test_wifi_sim.c
  test_aslr.c
  test_wl_proto.c
  test_page_cache.c
  test_security.c
  test_apkg.c
  ${ATTO_ROOT}/drivers/net/wifi_sim_proto.c
  ${ATTO_ROOT}/crypto/sha1.c
  ${ATTO_ROOT}/crypto/sha256.c
  ${ATTO_ROOT}/crypto/sha512.c
  ${ATTO_ROOT}/crypto/ed25519.c
  ${ATTO_ROOT}/crypto/aes.c
  ${ATTO_ROOT}/crypto/aes_ccm.c
  ${ATTO_ROOT}/crypto/aes_keywrap.c
  ${ATTO_ROOT}/net/wpa_supplicant.c
  ${ATTO_ROOT}/lib/string.c
  ${ATTO_ROOT}/lib/ao_modinfo.c
  ${ATTO_ROOT}/lib/ldso_util.c
  ${ATTO_ROOT}/lib/aslr.c
  ${ATTO_ROOT}/lib/apkg.c
  ${ATTO_ROOT}/mm/page_ref.c
  ${ATTO_ROOT}/mm/page_cache.c
  ${ATTO_ROOT}/net/checksum.c
  ${ATTO_ROOT}/drivers/net/iwlwifi/iwl8265_fw.c
  ${ATTO_ROOT}/drivers/i2c/hid_report.c
  ${ATTO_ROOT}/arch/x86_64/kernel/acpi_aml.c
  ${ATTO_ROOT}/net/dns_parse.c
  ${ATTO_ROOT}/net/nd_parse.c
  ${ATTO_ROOT}/net/dhcp_parse.c
  ${ATTO_ROOT}/block/partition_parse.c
  ${ATTO_ROOT}/fs/ext2_bitmap.c
  ${ATTO_ROOT}/fs/iso9660_parse.c
  ${ATTO_ROOT}/fs/debugfs_parse.c
)

target_include_directories(atto-unit-tests PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}
  ${ATTO_ROOT}/include
  ${ATTO_ROOT}/user
  ${ATTO_ROOT}/net
)

target_compile_options(atto-unit-tests PRIVATE
  -Wall
  -Wextra
  -Werror
  -fno-builtin
)

if(ATTO_HOST_TEST_SANITIZERS)
  target_compile_options(atto-unit-tests PRIVATE
    -fsanitize=address,undefined
    -fno-omit-frame-pointer
  )
  target_link_options(atto-unit-tests PRIVATE
    -fsanitize=address,undefined
  )
endif()

add_test(NAME atto-unit-tests COMMAND atto-unit-tests)

add_custom_target(check-unit
  COMMAND ${CMAKE_CTEST_COMMAND} --output-on-failure
  DEPENDS atto-unit-tests
  WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
  USES_TERMINAL
)
