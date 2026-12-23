#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "d1001_slot.h"
#include "pkbd.h"

static void append_section(uint8_t *buf, size_t *offset, uint8_t *table_entry,
                           uint32_t kind, const uint8_t *data, size_t len) {
  const size_t start = *offset;
  d1001_pkbd_write_le32(table_entry, kind);
  d1001_pkbd_write_le32(table_entry + 4U, 0U);
  d1001_pkbd_write_le32(table_entry + 8U, (uint32_t)start);
  d1001_pkbd_write_le32(table_entry + 12U, (uint32_t)len);
  memcpy(buf + start, data, len);
  const size_t padded = d1001_pkbd_align(len);
  if (padded > len)
    memset(buf + start + len, 0, padded - len);
  *offset = start + padded;
}

static size_t build_test_bundle(uint8_t *buf, size_t cap, uint32_t host_abi,
                                const char *plan_json, uint32_t w, uint32_t h,
                                uint32_t pw, uint32_t ph,
                                const char *worker_js,
                                const uint8_t *worker_bc, size_t worker_bc_len,
                                uint64_t *out_payload_hash) {
  assert(cap >= 2048U);
  memset(buf, 0, cap);
  const uint32_t count = 4U;
  size_t offset = d1001_pkbd_align(D1001_PKBD_HEADER_BYTES +
                                   (size_t)count * D1001_PKBD_SECTION_BYTES);
  uint8_t *table = buf + D1001_PKBD_HEADER_BYTES;

  const size_t plan_len = strlen(plan_json);
  append_section(buf, &offset, table + 0U * D1001_PKBD_SECTION_BYTES,
                 D1001_PKBD_SECTION_PLAN, (const uint8_t *)plan_json, plan_len);

  uint8_t host_inputs[D1001_PKBD_HOST_INPUTS_BYTES];
  memset(host_inputs, 0, sizeof(host_inputs));
  d1001_pkbd_write_le32(host_inputs + 0U, D1001_PKBD_HOST_INPUTS_MAGIC);
  d1001_pkbd_write_le32(host_inputs + 4U, D1001_PKBD_HOST_INPUTS_VERSION);
  d1001_pkbd_write_le32(host_inputs + 8U, host_abi);
  d1001_pkbd_write_le32(host_inputs + 12U, 30U);
  d1001_pkbd_write_le32(host_inputs + 16U, w);
  d1001_pkbd_write_le32(host_inputs + 20U, h);
  d1001_pkbd_write_le32(host_inputs + 24U, pw);
  d1001_pkbd_write_le32(host_inputs + 28U, ph);
  d1001_pkbd_write_le32(host_inputs + 32U, 2U);
  d1001_pkbd_write_le32(host_inputs + 36U, 3U);
  append_section(buf, &offset, table + 1U * D1001_PKBD_SECTION_BYTES,
                 D1001_PKBD_SECTION_HOST_INPUTS, host_inputs,
                 sizeof(host_inputs));

  const size_t worker_len = strlen(worker_js) + 1U;
  append_section(buf, &offset, table + 2U * D1001_PKBD_SECTION_BYTES, 8U,
                 (const uint8_t *)worker_js, worker_len);

  append_section(buf, &offset, table + 3U * D1001_PKBD_SECTION_BYTES, 9U,
                 worker_bc, worker_bc_len);

  uint64_t payload_hash = D1001_PKBD_FNV_OFFSET;
  for (uint32_t i = 0; i < count; ++i) {
    const uint8_t *entry = table + (size_t)i * D1001_PKBD_SECTION_BYTES;
    const uint32_t start = d1001_pkbd_read_le32(entry + 8U);
    const uint32_t len = d1001_pkbd_read_le32(entry + 12U);
    payload_hash = d1001_pkbd_fnv_update(payload_hash, buf + start, len);
  }

  d1001_pkbd_write_le32(buf + 0U, D1001_PKBD_MAGIC);
  d1001_pkbd_write_le32(buf + 4U, D1001_PKBD_VERSION);
  d1001_pkbd_write_le32(buf + 8U, host_abi);
  d1001_pkbd_write_le32(buf + 12U, count);
  d1001_pkbd_write_le64(buf + 16U, payload_hash);
  const uint64_t footer =
      d1001_pkbd_fnv_update(D1001_PKBD_FNV_OFFSET, buf, offset);
  d1001_pkbd_write_le64(buf + offset, footer);
  *out_payload_hash = payload_hash;
  return offset + D1001_PKBD_FOOTER_BYTES;
}

int main(void) {
  char slot[17];
  /* Empty / NULL fail closed. */
  assert(!d1001_slot_for_app_id(NULL, 5U, slot));
  assert(!d1001_slot_for_app_id("", 0U, slot));
  assert(!d1001_slot_for_app_id("abc", 3U, NULL));

  /* Standard FIPS 180-4 SHA-256 prefix for "abc". */
  assert(d1001_slot_for_app_id("abc", 3U, slot));
  assert(strcmp(slot, "ba7816bf8f01cfea") == 0);

  /* Production showroom slot must stay identical for existing data.fs. */
  const char showroom_id[] = "dev.pocket-nexus.d1001.showroom-ha-panel";
  assert(d1001_slot_for_app_id(showroom_id, sizeof(showroom_id) - 1U, slot));
  assert(strcmp(slot, "0ded4505c4f03a3b") == 0);

  /* Build a valid PKBD v1 bundle and verify lookup + landscape patching. */
  uint8_t bundle[2048];
  const char plan[] =
      "{\"viewport\":{\"logical\":[400,640],\"physical\":[800,1280]}}";
  const char worker_js[] = "console.log('hi');";
  const uint8_t worker_bc[] = {0x51, 0x4a, 0x42, 0x43, 0x01};
  uint64_t initial_payload_hash = 0;
  const size_t total =
      build_test_bundle(bundle, sizeof(bundle), 12U, plan, 400U, 640U, 800U,
                        1280U, worker_js, worker_bc, sizeof(worker_bc),
                        &initial_payload_hash);

  assert(d1001_pkbd_valid_magic(bundle, total));

  const uint8_t *found = NULL;
  size_t found_len = 0;
  assert(d1001_pkbd_find_section(bundle, total, 12U, initial_payload_hash, 8U,
                                 &found, &found_len));
  assert(found_len == sizeof(worker_js));
  assert(memcmp(found, worker_js, sizeof(worker_js)) == 0);
  assert(d1001_pkbd_find_section(bundle, total, 12U, initial_payload_hash, 9U,
                                 &found, &found_len));
  assert(found_len == sizeof(worker_bc));
  assert(memcmp(found, worker_bc, sizeof(worker_bc)) == 0);
  assert(!d1001_pkbd_find_section(bundle, total, 11U, initial_payload_hash, 8U,
                                  &found, &found_len));
  assert(!d1001_pkbd_find_section(bundle, total, 12U, initial_payload_hash ^ 1U,
                                  8U, &found, &found_len));

  assert(d1001_pkbd_patch_landscape(bundle, total));
  const uint64_t patched_payload_hash = d1001_pkbd_read_le64(bundle + 16U);
  assert(patched_payload_hash != initial_payload_hash);

  uint64_t expected_payload = D1001_PKBD_FNV_OFFSET;
  for (uint32_t i = 0; i < 4U; ++i) {
    const uint8_t *entry =
        bundle + D1001_PKBD_HEADER_BYTES + (size_t)i * D1001_PKBD_SECTION_BYTES;
    const uint32_t start = d1001_pkbd_read_le32(entry + 8U);
    const uint32_t len = d1001_pkbd_read_le32(entry + 12U);
    expected_payload =
        d1001_pkbd_fnv_update(expected_payload, bundle + start, len);
  }
  assert(patched_payload_hash == expected_payload);
  const uint64_t expected_footer = d1001_pkbd_fnv_update(
      D1001_PKBD_FNV_OFFSET, bundle, total - D1001_PKBD_FOOTER_BYTES);
  assert(d1001_pkbd_read_le64(bundle + total - D1001_PKBD_FOOTER_BYTES) ==
         expected_footer);

  assert(d1001_pkbd_find_section(bundle, total, 12U, patched_payload_hash,
                                 D1001_PKBD_SECTION_PLAN, &found, &found_len));
  assert(strstr((const char *)found, "\"logical\":[640,400]") != NULL);
  assert(strstr((const char *)found, "\"physical\":[1280,800]") != NULL);

  assert(d1001_pkbd_find_section(bundle, total, 12U, patched_payload_hash,
                                 D1001_PKBD_SECTION_HOST_INPUTS, &found,
                                 &found_len));
  assert(d1001_pkbd_read_le32(found + 16U) == 640U);
  assert(d1001_pkbd_read_le32(found + 20U) == 400U);
  assert(d1001_pkbd_read_le32(found + 24U) == 1280U);
  assert(d1001_pkbd_read_le32(found + 28U) == 800U);

  /* Legacy PKJS (.pocket) magic must be rejected without modifying bytes. */
  uint8_t legacy[128];
  memset(legacy, 0xaa, sizeof(legacy));
  d1001_pkbd_write_le32(legacy, 0x534a4b50U); /* "PKJS" LE */
  d1001_pkbd_write_le32(legacy + 4U, 1U);
  uint8_t legacy_copy[128];
  memcpy(legacy_copy, legacy, sizeof(legacy));
  assert(!d1001_pkbd_valid_magic(legacy, sizeof(legacy)));
  assert(!d1001_pkbd_patch_landscape(legacy, sizeof(legacy)));
  assert(memcmp(legacy, legacy_copy, sizeof(legacy)) == 0);
  assert(!d1001_pkbd_find_section(legacy, sizeof(legacy), 12U, 0U, 8U, &found,
                                  &found_len));

  /* Truncated buffer must fail cleanly. */
  assert(!d1001_pkbd_valid_magic(bundle, D1001_PKBD_MIN_BYTES - 1U));
  assert(!d1001_pkbd_patch_landscape(bundle, D1001_PKBD_MIN_BYTES - 1U));

  printf("d1001_pkbd: all checks passed\n");
  return 0;
}
