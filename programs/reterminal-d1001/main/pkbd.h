#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* PKBD v1 bundle helpers (contracts/spec/bundle.ts), kept header-only like
 * hot_state.h so host C tests compile them directly without ESP-IDF. */
#define D1001_PKBD_MAGIC 0x44424b50U /* "PKBD" LE */
#define D1001_PKBD_VERSION 1U
#define D1001_PKBD_HEADER_BYTES 64U
#define D1001_PKBD_SECTION_BYTES 16U
#define D1001_PKBD_ALIGN_BYTES 16U
#define D1001_PKBD_FOOTER_BYTES 8U
#define D1001_PKBD_MIN_BYTES (D1001_PKBD_HEADER_BYTES + D1001_PKBD_FOOTER_BYTES)
#define D1001_PKBD_FNV_OFFSET 0xcbf29ce484222325ULL
#define D1001_PKBD_FNV_PRIME 0x100000001b3ULL
#define D1001_PKBD_SECTION_PLAN 2U
#define D1001_PKBD_SECTION_HOST_INPUTS 7U
#define D1001_PKBD_HOST_INPUTS_MAGIC 0x54534850U /* "PHST" LE */
#define D1001_PKBD_HOST_INPUTS_VERSION 1U
#define D1001_PKBD_HOST_INPUTS_BYTES 104U

static inline uint32_t d1001_pkbd_read_le32(const uint8_t *bytes) {
  return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
         ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

static inline void d1001_pkbd_write_le32(uint8_t *bytes, uint32_t value) {
  bytes[0] = (uint8_t)value;
  bytes[1] = (uint8_t)(value >> 8);
  bytes[2] = (uint8_t)(value >> 16);
  bytes[3] = (uint8_t)(value >> 24);
}

static inline uint64_t d1001_pkbd_read_le64(const uint8_t *bytes) {
  uint64_t value = 0;
  for (size_t i = 0; i < 8U; ++i)
    value |= (uint64_t)bytes[i] << (i * 8U);
  return value;
}

static inline void d1001_pkbd_write_le64(uint8_t *bytes, uint64_t value) {
  for (size_t i = 0; i < 8U; ++i)
    bytes[i] = (uint8_t)(value >> (i * 8U));
}

static inline size_t d1001_pkbd_align(size_t value) {
  return (value + D1001_PKBD_ALIGN_BYTES - 1U) & ~(D1001_PKBD_ALIGN_BYTES - 1U);
}

static inline uint64_t d1001_pkbd_fnv_update(uint64_t hash,
                                             const uint8_t *bytes,
                                             size_t size) {
  for (size_t i = 0; i < size; ++i) {
    hash ^= bytes[i];
    hash *= D1001_PKBD_FNV_PRIME;
  }
  return hash;
}

static inline bool d1001_pkbd_valid_magic(const uint8_t *bundle, size_t size) {
  return bundle != NULL && size >= D1001_PKBD_MIN_BYTES &&
         d1001_pkbd_read_le32(bundle) == D1001_PKBD_MAGIC &&
         d1001_pkbd_read_le32(bundle + 4U) == D1001_PKBD_VERSION;
}

static inline uint8_t *d1001_pkbd_find_bytes(uint8_t *data, size_t size,
                                             const char *needle,
                                             size_t needle_size) {
  if (needle_size == 0U || needle_size > size)
    return NULL;
  for (size_t i = 0; i + needle_size <= size; ++i)
    if (memcmp(data + i, needle, needle_size) == 0)
      return data + i;
  return NULL;
}

static inline bool d1001_pkbd_replace_all(uint8_t *data, size_t size,
                                          const char *from, const char *to) {
  const size_t from_size = strlen(from);
  const size_t to_size = strlen(to);
  if (from_size != to_size)
    return false;
  bool replaced = false;
  size_t offset = 0;
  while (offset + from_size <= size) {
    uint8_t *found =
        d1001_pkbd_find_bytes(data + offset, size - offset, from, from_size);
    if (found == NULL)
      break;
    memcpy(found, to, to_size);
    replaced = true;
    offset = (size_t)(found - data) + to_size;
  }
  return replaced;
}

/* Locate a section inside a PKBD v1 bundle matching hostAbi and payloadHash. */
static inline bool d1001_pkbd_find_section(const uint8_t *bundle, size_t size,
                                           uint32_t expected_host_abi,
                                           uint64_t expected_payload_hash,
                                           uint32_t kind,
                                           const uint8_t **payload,
                                           size_t *length) {
  if (!d1001_pkbd_valid_magic(bundle, size) || payload == NULL ||
      length == NULL)
    return false;
  if (d1001_pkbd_read_le32(bundle + 56U) != 0U ||
      d1001_pkbd_read_le32(bundle + 60U) != 0U)
    return false;
  if (d1001_pkbd_read_le32(bundle + 8U) != expected_host_abi ||
      d1001_pkbd_read_le64(bundle + 16U) != expected_payload_hash)
    return false;
  const size_t payload_end = size - D1001_PKBD_FOOTER_BYTES;
  const uint32_t section_count = d1001_pkbd_read_le32(bundle + 12U);
  if (section_count >
      (payload_end - D1001_PKBD_HEADER_BYTES) / D1001_PKBD_SECTION_BYTES)
    return false;
  for (uint32_t i = 0; i < section_count; ++i) {
    const uint8_t *section =
        bundle + D1001_PKBD_HEADER_BYTES + (size_t)i * D1001_PKBD_SECTION_BYTES;
    if (d1001_pkbd_read_le32(section + 4U) != 0U)
      return false;
    const uint32_t section_kind = d1001_pkbd_read_le32(section);
    const uint32_t offset = d1001_pkbd_read_le32(section + 8U);
    const uint32_t span = d1001_pkbd_read_le32(section + 12U);
    if (section_kind != kind)
      continue;
    if (span == 0U || (size_t)offset > payload_end ||
        (size_t)span > payload_end - (size_t)offset)
      return false;
    *payload = bundle + offset;
    *length = span;
    return true;
  }
  return false;
}

/* Rewrite the portrait plan and fixed-width ESP host-input record inside a
 * PKBD v1 bundle to the landscape viewport, then refresh header payloadHash
 * and the trailing FNV-1a64 footer. Validates header/table/layout before
 * modifying any byte so legacy PKJS (.pocket) or malformed bundles fail cleanly. */
static inline bool d1001_pkbd_patch_landscape(uint8_t *bundle, size_t size) {
  if (!d1001_pkbd_valid_magic(bundle, size))
    return false;
  if (d1001_pkbd_read_le32(bundle + 56U) != 0U ||
      d1001_pkbd_read_le32(bundle + 60U) != 0U)
    return false;
  const size_t payload_end = size - D1001_PKBD_FOOTER_BYTES;
  const uint32_t section_count = d1001_pkbd_read_le32(bundle + 12U);
  if (section_count == 0U ||
      section_count >
          (payload_end - D1001_PKBD_HEADER_BYTES) / D1001_PKBD_SECTION_BYTES)
    return false;

  /* Validate section table ordering, alignment and bounds before mutating. */
  size_t next_payload = d1001_pkbd_align(
      D1001_PKBD_HEADER_BYTES + (size_t)section_count * D1001_PKBD_SECTION_BYTES);
  uint32_t prev_kind = 0;
  bool found_plan = false;
  for (uint32_t i = 0; i < section_count; ++i) {
    const uint8_t *section =
        bundle + D1001_PKBD_HEADER_BYTES + (size_t)i * D1001_PKBD_SECTION_BYTES;
    const uint32_t kind = d1001_pkbd_read_le32(section);
    const uint32_t reserved = d1001_pkbd_read_le32(section + 4U);
    const uint32_t offset = d1001_pkbd_read_le32(section + 8U);
    const uint32_t length = d1001_pkbd_read_le32(section + 12U);
    if (reserved != 0U || (i > 0U && kind <= prev_kind) ||
        offset != next_payload || (size_t)offset > payload_end ||
        (size_t)length > payload_end - (size_t)offset)
      return false;
    prev_kind = kind;
    next_payload = d1001_pkbd_align((size_t)offset + (size_t)length);
    if (next_payload > payload_end)
      return false;
    if (kind == D1001_PKBD_SECTION_PLAN)
      found_plan = true;
    else if (kind == D1001_PKBD_SECTION_HOST_INPUTS) {
      if (length != D1001_PKBD_HOST_INPUTS_BYTES)
        return false;
      const uint8_t *host_inputs = bundle + offset;
      if (d1001_pkbd_read_le32(host_inputs) != D1001_PKBD_HOST_INPUTS_MAGIC ||
          d1001_pkbd_read_le32(host_inputs + 4U) !=
              D1001_PKBD_HOST_INPUTS_VERSION)
        return false;
    }
  }
  if (!found_plan || next_payload != payload_end)
    return false;

  uint64_t payload_hash = D1001_PKBD_FNV_OFFSET;
  bool patched_plan = false;
  for (uint32_t i = 0; i < section_count; ++i) {
    const uint8_t *section =
        bundle + D1001_PKBD_HEADER_BYTES + (size_t)i * D1001_PKBD_SECTION_BYTES;
    const uint32_t kind = d1001_pkbd_read_le32(section);
    const uint32_t offset = d1001_pkbd_read_le32(section + 8U);
    const uint32_t length = d1001_pkbd_read_le32(section + 12U);
    uint8_t *payload = bundle + offset;
    if (kind == D1001_PKBD_SECTION_PLAN) {
      if (!d1001_pkbd_replace_all(payload, length, "\"logical\":[400,640]",
                                  "\"logical\":[640,400]") ||
          !d1001_pkbd_replace_all(payload, length, "\"physical\":[800,1280]",
                                  "\"physical\":[1280,800]"))
        return false;
      patched_plan = true;
    } else if (kind == D1001_PKBD_SECTION_HOST_INPUTS) {
      d1001_pkbd_write_le32(payload + 16U, 640U);
      d1001_pkbd_write_le32(payload + 20U, 400U);
      d1001_pkbd_write_le32(payload + 24U, 1280U);
      d1001_pkbd_write_le32(payload + 28U, 800U);
    }
    payload_hash = d1001_pkbd_fnv_update(payload_hash, payload, length);
  }
  if (!patched_plan)
    return false;
  d1001_pkbd_write_le64(bundle + 16U, payload_hash);
  const uint64_t footer =
      d1001_pkbd_fnv_update(D1001_PKBD_FNV_OFFSET, bundle, payload_end);
  d1001_pkbd_write_le64(bundle + payload_end, footer);
  return true;
}
