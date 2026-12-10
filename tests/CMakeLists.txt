#This Source Code Form is subject to the terms of the Mozilla Public
#License, v.2.0. If a copy of the MPL was not distributed with this
#file, You can obtain one at http: // mozilla.org/MPL/2.0/.

cmake_minimum_required(VERSION 3.20) project(atto_host_tests LANGUAGES C)

    set(CMAKE_C_STANDARD 11) set(CMAKE_C_STANDARD_REQUIRED ON) set(
        CMAKE_C_EXTENSIONS OFF)

        option(ATTO_HOST_TEST_SANITIZERS
               "Build host tests with AddressSanitizer and "
               "UndefinedBehaviorSanitizer" OFF)

            enable_testing()

                set(ATTO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/..")

                    add_executable(
                        atto - unit -
                        tests test_main.c test_string.c test_page_ref
                                .c test_checksum.c test_hid_report
                                .c test_acpi_aml.c test_dns_parse
                                .c test_dhcp_parse.c test_partition_parse
                                .c test_ext2_bitmap.c test_usb_nic_parse.c ${
                                    ATTO_ROOT} /
                            lib / string.c ${ATTO_ROOT} / mm /
                            page_ref.c ${ATTO_ROOT} / net /
                            checksum.c ${ATTO_ROOT} / drivers / i2c /
                            hid_report.c ${ATTO_ROOT} / arch / x86_64 / kernel /
                            acpi_aml.c ${ATTO_ROOT} / net /
                            dns_parse.c ${ATTO_ROOT} / net /
                            dhcp_parse.c ${ATTO_ROOT} / block /
                            partition_parse.c ${ATTO_ROOT} / fs / ext2_bitmap.c)

                        target_include_directories(
                            atto - unit -
                            tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${
                                ATTO_ROOT} /
                                include ${ATTO_ROOT} / net)

                            target_compile_options(atto - unit - tests PRIVATE -
                                                   Wall - Wextra - Werror -
                                                   fno - builtin)

                                if (ATTO_HOST_TEST_SANITIZERS)
                                    target_compile_options(
                                        atto - unit - tests PRIVATE -
                                            fsanitize = address,
                                        undefined - fno - omit - frame -
                                            pointer)
                                        target_link_options(
                                            atto - unit - tests PRIVATE -
                                                fsanitize = address,
                                            undefined) endif()

                                            add_test(NAME atto - unit -
                                                     tests COMMAND atto - unit -
                                                     tests)

                                                add_custom_target(
                                                    check -
                                                    unit COMMAND $ {
                                                      CMAKE_CTEST_COMMAND
                                                    } --output -
                                                    on - failure DEPENDS atto -
                                                    unit -
                                                    tests WORKING_DIRECTORY ${
                                                        CMAKE_CURRENT_BINARY_DIR} USES_TERMINAL)
