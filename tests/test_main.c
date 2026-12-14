/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "test.h"

#include <stdio.h>

int atto_test_failures = 0;
int atto_test_passes = 0;
int atto_test_count = 0;

void test_strlen_basic(void);
void test_strcmp_ordering(void);
void test_memcmp_bytes(void);
void test_memcpy_copies(void);
void test_memmove_overlap(void);
void test_memset_fills(void);

void test_page_ref_set_get(void);
void test_page_ref_inc_dec(void);
void test_page_ref_dec_to_zero(void);
void test_page_ref_out_of_range(void);
void test_page_ref_page_alignment(void);
void test_page_ref_saturates_at_uint16_max(void);
void test_page_ref_dec_from_zero_stays_zero(void);
void test_page_ref_independent_pages(void);
void test_page_ref_high_boundary(void);

void test_checksum_empty(void);
void test_checksum_known(void);
void test_checksum_odd_length(void);
void test_checksum_parts_match_contiguous(void);

void test_iwl_fw_header_only(void);
void test_iwl_fw_tlvs(void);
void test_iwl_fw_bad_magic(void);
void test_iwl_fw_bad_zero(void);
void test_iwl_fw_truncated_header(void);
void test_iwl_fw_truncated_tlv(void);
void test_iwl_fw_trailing_garbage(void);
void test_iwl_fw_padding_at_end(void);
void test_iwl_fw_cpu_loader_stops_at_separators(void);
void test_iwl_fw_per_type_sections_ignore_other_type_separators(void);
void test_iwl_fw_errlog_ptr_tlvs(void);
void test_iwl_fw_first_diff(void);
void test_iwl_fw_path_default(void);
void test_iwl_fw_version_and_sections(void);
void test_iwl_fw_collect_sections(void);
void test_iwl_fw_section_matches_init_only(void);
void test_iwl_fw_chunk_count(void);
void test_iwl_rx_release_wptr(void);
void test_iwl_rx_parse_packet_alive(void);
void test_iwl_rx_parse_packet_truncated(void);
void test_iwl_rx_parse_alive_bad_status(void);
void test_iwl_rx_parse_alive_truncated(void);
void test_iwl_fw_phy_sku_tlv(void);
void test_iwl_hw_if_config_value(void);
void test_hid_report_touchpad_descriptor(void);
void test_hid_report_rejects_empty(void);
void test_hid_report_decode_move_and_click(void);
void test_hid_report_decode_two_finger_scroll(void);
void test_hid_report_decode_malformed_short(void);
void test_acpi_aml(void);
void test_acpi_power(void);
void test_acpi_ec(void);
void test_acpi_sci(void);

void test_dns_encode_simple_name(void);
void test_dns_encode_rejects_invalid_names(void);
void test_dns_encode_respects_buffer_size(void);
void test_dns_skip_name_plain_and_compressed(void);
void test_dns_skip_name_rejects_malformed(void);
void test_dns_name_equals_plain(void);
void test_dns_name_equals_compressed_pointer(void);
void test_dns_name_equals_rejects_truncated(void);
void test_dns_parse_aaaa_response_ok(void);
void test_dns_parse_aaaa_response_multiple_answers(void);
void test_dns_parse_aaaa_response_truncated_and_malformed(void);
void test_dns_parse_aaaa_response_no_aaaa(void);
void test_nd_parse_ra_prefix_and_rdnss(void);
void test_nd_parse_ra_rejects_malformed(void);

void test_dhcp_build_discover_layout(void);
void test_dhcp_parse_offer(void);
void test_dhcp_parse_rejects_bad_packets(void);
void test_dhcp_parse_rejects_truncated_option(void);

void test_partition_mbr_signature(void);
void test_partition_mbr_protective(void);
void test_partition_parse_mbr_entries(void);
void test_partition_parse_mbr_rejects_bad_sector(void);
void test_partition_crc32_known_vector(void);

void test_ext2_bitmap_set_test_clear(void);
void test_ext2_bitmap_bit_positions(void);
void test_ext2_bitmap_clear_isolated(void);
void test_ext2_bitmap_high_index(void);

void test_iso9660_parse_pvd_valid(void);
void test_iso9660_parse_pvd_rejects_bad_magic(void);
void test_iso9660_parse_pvd_rejects_bad_block_size(void);
void test_iso9660_parse_dir_record_plain_version_suffix(void);
void test_iso9660_parse_dir_record_malformed_length(void);
void test_iso9660_parse_dir_record_zero_padding(void);
void test_iso9660_parse_dir_record_rock_ridge_nm(void);
void test_iso9660_parse_dir_record_rock_ridge_px(void);

void test_usb_nic_frame_len_valid(void);
void test_usb_nic_parse_bulk_ep_desc(void);
void test_usb_nic_ax88179_parse_rx_hdr(void);

void test_crypto(void);
void test_ed25519(void);
void test_ao_modinfo(void);
void test_wpa(void);
void test_ldso_validate_ehdr_ok(void);
void test_ldso_validate_ehdr_rejects_bad_magic(void);
void test_ldso_validate_ehdr_rejects_overflow(void);
void test_ldso_reloc_relative(void);
void test_ldso_reloc_symbolic(void);
void test_ldso_reloc_unsupported(void);
void test_ldso_lookup_symbol_and_weak(void);
void test_ldso_collect_needed(void);
void test_ldso_auxv_build(void);
void test_wifi_sim(void);
void test_wl_msg_header(void);
void test_wl_msg_u32(void);
void test_wl_msg_string_padding(void);
void test_wl_msg_finish_size(void);
void test_wl_msg_bounds(void);
void test_wl_read_helpers(void);
void test_page_cache_init(void);
void test_page_cache_hit_miss(void);
void test_page_cache_eviction_lru(void);
void test_page_cache_dirty_not_evicted(void);
void test_page_cache_flush(void);
void test_page_cache_invalidate(void);
void test_page_cache_invalidate_owner(void);
void test_page_cache_invalidate_dirty(void);
void test_page_cache_get_page(void);
void test_page_cache_duplicate_insert(void);
void test_page_cache_readahead(void);
void test_aslr_prng_deterministic(void);
void test_aslr_prng_nonzero(void);
void test_aslr_layout_aligned_and_in_range(void);
void test_aslr_layout_fallback_on_zero_seed(void);

void test_debugfs_root_lookup(void);
void test_debugfs_file_lookup(void);
void test_debugfs_lookup_rejects_unknown(void);
void test_cap_bits(void);
void test_cap_bounding_set(void);
void test_rlimit_constants(void);

void test_apkg(void);

int main(void) {
  RUN_TEST(test_strlen_basic);
  RUN_TEST(test_strcmp_ordering);
  RUN_TEST(test_memcmp_bytes);
  RUN_TEST(test_memcpy_copies);
  RUN_TEST(test_memmove_overlap);
  RUN_TEST(test_memset_fills);

  RUN_TEST(test_page_ref_set_get);
  RUN_TEST(test_page_ref_inc_dec);
  RUN_TEST(test_page_ref_dec_to_zero);
  RUN_TEST(test_page_ref_out_of_range);
  RUN_TEST(test_page_ref_page_alignment);
  RUN_TEST(test_page_ref_saturates_at_uint16_max);
  RUN_TEST(test_page_ref_dec_from_zero_stays_zero);
  RUN_TEST(test_page_ref_independent_pages);
  RUN_TEST(test_page_ref_high_boundary);

  RUN_TEST(test_checksum_empty);
  RUN_TEST(test_checksum_known);
  RUN_TEST(test_checksum_odd_length);
  RUN_TEST(test_checksum_parts_match_contiguous);

  RUN_TEST(test_crypto);
  RUN_TEST(test_ed25519);
  RUN_TEST(test_ao_modinfo);
  RUN_TEST(test_debugfs_root_lookup);
  RUN_TEST(test_debugfs_file_lookup);
  RUN_TEST(test_debugfs_lookup_rejects_unknown);
  RUN_TEST(test_wpa);
  RUN_TEST(test_wifi_sim);
  RUN_TEST(test_wl_msg_header);
  RUN_TEST(test_wl_msg_u32);
  RUN_TEST(test_wl_msg_string_padding);
  RUN_TEST(test_wl_msg_finish_size);
  RUN_TEST(test_wl_msg_bounds);
  RUN_TEST(test_wl_read_helpers);
  RUN_TEST(test_page_cache_init);
  RUN_TEST(test_page_cache_hit_miss);
  RUN_TEST(test_page_cache_eviction_lru);
  RUN_TEST(test_page_cache_dirty_not_evicted);
  RUN_TEST(test_page_cache_flush);
  RUN_TEST(test_page_cache_invalidate);
  RUN_TEST(test_page_cache_invalidate_owner);
  RUN_TEST(test_page_cache_invalidate_dirty);
  RUN_TEST(test_page_cache_get_page);
  RUN_TEST(test_page_cache_duplicate_insert);

  RUN_TEST(test_iwl_fw_header_only);
  RUN_TEST(test_iwl_fw_tlvs);
  RUN_TEST(test_iwl_fw_bad_magic);
  RUN_TEST(test_iwl_fw_bad_zero);
  RUN_TEST(test_iwl_fw_truncated_header);
  RUN_TEST(test_iwl_fw_truncated_tlv);
  RUN_TEST(test_iwl_fw_trailing_garbage);
  RUN_TEST(test_iwl_fw_padding_at_end);
  RUN_TEST(test_iwl_fw_cpu_loader_stops_at_separators);
  RUN_TEST(test_iwl_fw_per_type_sections_ignore_other_type_separators);
  RUN_TEST(test_iwl_fw_errlog_ptr_tlvs);
  RUN_TEST(test_iwl_fw_first_diff);
  RUN_TEST(test_iwl_fw_path_default);
  RUN_TEST(test_iwl_fw_version_and_sections);
  RUN_TEST(test_iwl_fw_collect_sections);
  RUN_TEST(test_iwl_fw_section_matches_init_only);
  RUN_TEST(test_iwl_fw_chunk_count);
  RUN_TEST(test_iwl_rx_release_wptr);
  RUN_TEST(test_iwl_rx_parse_packet_alive);
  RUN_TEST(test_iwl_rx_parse_packet_truncated);
  RUN_TEST(test_iwl_rx_parse_alive_bad_status);
  RUN_TEST(test_iwl_rx_parse_alive_truncated);
  RUN_TEST(test_iwl_fw_phy_sku_tlv);
  RUN_TEST(test_iwl_hw_if_config_value);
  RUN_TEST(test_hid_report_touchpad_descriptor);
  RUN_TEST(test_hid_report_rejects_empty);
  RUN_TEST(test_hid_report_decode_move_and_click);
  RUN_TEST(test_hid_report_decode_two_finger_scroll);
  RUN_TEST(test_hid_report_decode_malformed_short);
  RUN_TEST(test_acpi_aml);
  RUN_TEST(test_acpi_power);
  RUN_TEST(test_acpi_ec);
  RUN_TEST(test_acpi_sci);

  RUN_TEST(test_dns_encode_simple_name);
  RUN_TEST(test_dns_encode_rejects_invalid_names);
  RUN_TEST(test_dns_encode_respects_buffer_size);
  RUN_TEST(test_dns_skip_name_plain_and_compressed);
  RUN_TEST(test_dns_skip_name_rejects_malformed);
  RUN_TEST(test_dns_name_equals_plain);
  RUN_TEST(test_dns_name_equals_compressed_pointer);
  RUN_TEST(test_dns_name_equals_rejects_truncated);
  RUN_TEST(test_dns_parse_aaaa_response_ok);
  RUN_TEST(test_dns_parse_aaaa_response_multiple_answers);
  RUN_TEST(test_dns_parse_aaaa_response_truncated_and_malformed);
  RUN_TEST(test_dns_parse_aaaa_response_no_aaaa);
  RUN_TEST(test_nd_parse_ra_prefix_and_rdnss);
  RUN_TEST(test_nd_parse_ra_rejects_malformed);

  RUN_TEST(test_dhcp_build_discover_layout);
  RUN_TEST(test_dhcp_parse_offer);
  RUN_TEST(test_dhcp_parse_rejects_bad_packets);
  RUN_TEST(test_dhcp_parse_rejects_truncated_option);

  RUN_TEST(test_partition_mbr_signature);
  RUN_TEST(test_partition_mbr_protective);
  RUN_TEST(test_partition_parse_mbr_entries);
  RUN_TEST(test_partition_parse_mbr_rejects_bad_sector);
  RUN_TEST(test_partition_crc32_known_vector);

  RUN_TEST(test_ext2_bitmap_set_test_clear);
  RUN_TEST(test_ext2_bitmap_bit_positions);
  RUN_TEST(test_ext2_bitmap_clear_isolated);
  RUN_TEST(test_ext2_bitmap_high_index);
  RUN_TEST(test_iso9660_parse_pvd_valid);
  RUN_TEST(test_iso9660_parse_pvd_rejects_bad_magic);
  RUN_TEST(test_iso9660_parse_pvd_rejects_bad_block_size);
  RUN_TEST(test_iso9660_parse_dir_record_plain_version_suffix);
  RUN_TEST(test_iso9660_parse_dir_record_malformed_length);
  RUN_TEST(test_iso9660_parse_dir_record_zero_padding);
  RUN_TEST(test_iso9660_parse_dir_record_rock_ridge_nm);
  RUN_TEST(test_iso9660_parse_dir_record_rock_ridge_px);

  RUN_TEST(test_usb_nic_frame_len_valid);
  RUN_TEST(test_usb_nic_parse_bulk_ep_desc);
  RUN_TEST(test_usb_nic_ax88179_parse_rx_hdr);

  RUN_TEST(test_ldso_validate_ehdr_ok);
  RUN_TEST(test_ldso_validate_ehdr_rejects_bad_magic);
  RUN_TEST(test_ldso_validate_ehdr_rejects_overflow);
  RUN_TEST(test_ldso_reloc_relative);
  RUN_TEST(test_ldso_reloc_symbolic);
  RUN_TEST(test_ldso_reloc_unsupported);
  RUN_TEST(test_ldso_lookup_symbol_and_weak);
  RUN_TEST(test_ldso_collect_needed);
  RUN_TEST(test_ldso_auxv_build);
  RUN_TEST(test_aslr_prng_deterministic);
  RUN_TEST(test_aslr_prng_nonzero);
  RUN_TEST(test_aslr_layout_aligned_and_in_range);
  RUN_TEST(test_aslr_layout_fallback_on_zero_seed);

  RUN_TEST(test_cap_bits);
  RUN_TEST(test_cap_bounding_set);
  RUN_TEST(test_rlimit_constants);
  RUN_TEST(test_apkg);

  printf("\n%d/%d tests passed\n", atto_test_passes, atto_test_count);
  if (atto_test_failures != 0) {
    printf("%d failures\n", atto_test_failures);
    return 1;
  }

  return 0;
}
