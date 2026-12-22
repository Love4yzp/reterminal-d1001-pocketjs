/* PKAP extent validation follows pocket-m5 pocket_system/src/flash_store.c. */
#include "packages.h"

#include <stddef.h>
#include <string.h>

#include "d1001_slot.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "pkbd.h"
#include "pocket/package_facts.h"
#include "pocket_profile.h"
#include "pocketjs_bundle_app.h"
#include "sdkconfig.h"

#ifndef CONFIG_MMU_PAGE_SIZE
#define CONFIG_MMU_PAGE_SIZE 0x10000
#endif

#define PAGE_BYTES CONFIG_MMU_PAGE_SIZE
#define HEADER_BYTES 64U
#define HEADER_MAGIC 0x50414b50U
#define HEADER_VERSION 1U
#define STATE_LIVE 0xffffffffU
#define MIN_PACKAGE_BYTES D1001_PKBD_MIN_BYTES

static const char *TAG = "d1001_package";

static uint32_t read_u32(const uint8_t *bytes) {
  return d1001_pkbd_read_le32(bytes);
}

static uint64_t read_u64(const uint8_t *bytes) {
  return d1001_pkbd_read_le64(bytes);
}

static bool valid_slot(const uint8_t *slot) {
  for (size_t i = 0; i < 16U; ++i)
    if (!((slot[i] >= '0' && slot[i] <= '9') ||
          (slot[i] >= 'a' && slot[i] <= 'f')))
      return false;
  return true;
}

static void use_embedded(d1001_package *selected, const char *reason) {
  selected->source = (pocket_memory_package){
      .data = pocketjs_bundle_app.data,
      .size = pocketjs_bundle_app.size,
  };
  selected->external = false;
  selected->slot[0] = '\0';
  selected->hash = read_u64(selected->source.data + selected->source.size - 8U);
  selected->facts.struct_size = sizeof(selected->facts);
  const int32_t facts_status = pocket_idf_package_open(
      selected->source.data, selected->source.size, pocket_profile.facts,
      pocket_profile.host_abi, pocket_profile.profile_hash, &selected->facts);
  if (facts_status != POCKET_PACKAGE_OPEN_OK) {
    ESP_LOGW(TAG, "embedded package facts unavailable: %ld", (long)facts_status);
  } else if (!d1001_slot_for_app_id(selected->facts.app_id,
                                    selected->facts.app_id_length,
                                    selected->slot)) {
    ESP_LOGW(TAG, "embedded package slot unavailable");
  }
  ESP_LOGW(TAG, "source=embedded reason=%s size=%u hash=%016llx", reason,
           (unsigned)selected->source.size,
           (unsigned long long)selected->hash);
}

static const char *invalid_header(const esp_partition_t *partition,
                                  const uint8_t *mapped) {
  if (read_u32(mapped) != HEADER_MAGIC)
    return read_u32(mapped) == 0xffffffffU ? "empty-slot" : "bad-magic";
  if (read_u32(mapped + 4U) != HEADER_VERSION)
    return "bad-version";
  const uint32_t size = read_u32(mapped + 8U);
  const uint32_t pages = read_u32(mapped + 12U);
  if (size < MIN_PACKAGE_BYTES)
    return "short-package";
  if (pages == 0U || (uint64_t)pages * PAGE_BYTES > partition->size)
    return "bad-page-count";
  if ((uint64_t)size + HEADER_BYTES > (uint64_t)pages * PAGE_BYTES)
    return "bad-extent-size";
  if (!valid_slot(mapped + 32U))
    return "bad-slot";
  if (read_u32(mapped + 60U) != STATE_LIVE)
    return "not-live";
  if (read_u64(mapped + 24U) !=
      read_u64(mapped + HEADER_BYTES + size - 8U))
    return "footer-mismatch";
  if (!d1001_pkbd_valid_magic(mapped + HEADER_BYTES, size))
    return "bad-bundle-magic";
  return NULL;
}

void d1001_package_select(d1001_package *selected) {
  d1001_package_select_for(selected, false);
}

void d1001_package_select_for(d1001_package *selected, bool landscape) {
  *selected = (d1001_package){0};
  const esp_partition_t *partition = esp_partition_find_first(
      ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "apps");
  if (partition == NULL) {
    use_embedded(selected, "apps-not-found");
    return;
  }
  if (partition->size < PAGE_BYTES || partition->size % PAGE_BYTES != 0U ||
      partition->address % PAGE_BYTES != 0U) {
    use_embedded(selected, "bad-partition-layout");
    return;
  }
  ESP_LOGI(TAG, "apps partition offset=0x%lx size=%lu bytes",
           (unsigned long)partition->address, (unsigned long)partition->size);
  const void *memory = NULL;
  esp_partition_mmap_handle_t mapping = 0;
  const esp_err_t mapped =
      esp_partition_mmap(partition, 0, partition->size, ESP_PARTITION_MMAP_DATA,
                         &memory, &mapping);
  if (mapped != ESP_OK) {
    use_embedded(selected, esp_err_to_name(mapped));
    return;
  }
  const uint8_t *bytes = memory;
  const char *invalid = invalid_header(partition, bytes);
  if (invalid != NULL) {
    ESP_LOGW(TAG, "apps: invalid slot: %s", invalid);
    esp_partition_munmap(mapping);
    use_embedded(selected, invalid);
    return;
  }

  const uint32_t size = read_u32(bytes + 8U);
  uint64_t hash = read_u64(bytes + 24U);
  const uint8_t *package = bytes + HEADER_BYTES;
  uint8_t *copy = NULL;
  if (landscape) {
    copy = heap_caps_aligned_alloc(16U, HEADER_BYTES + size,
                                   MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (copy == NULL) {
      esp_partition_munmap(mapping);
      use_embedded(selected, "landscape-copy-failed");
      return;
    }
    memcpy(copy, bytes, HEADER_BYTES + size);
    uint8_t *patched = copy + HEADER_BYTES;
    if (!d1001_pkbd_patch_landscape(patched, size)) {
      ESP_LOGW(TAG, "apps: landscape package patch failed");
      heap_caps_free(copy);
      esp_partition_munmap(mapping);
      use_embedded(selected, "landscape-patch-failed");
      return;
    }
    const uint64_t patched_hash = d1001_pkbd_read_le64(patched + size - 8U);
    d1001_pkbd_write_le64(copy + 24U, patched_hash);
    hash = patched_hash;
    package = patched;
  }
  pocket_idf_package_facts opened = {.struct_size = sizeof(opened)};
  const int32_t opened_status = pocket_idf_package_open(
      package, size, pocket_profile.facts, pocket_profile.host_abi,
      pocket_profile.profile_hash, &opened);
  if (opened_status != POCKET_PACKAGE_OPEN_OK) {
    ESP_LOGW(TAG, "apps: package_open=%ld", (long)opened_status);
    if (copy != NULL)
      heap_caps_free(copy);
    esp_partition_munmap(mapping);
    use_embedded(selected, "package-open-failed");
    return;
  }
  char slot[17];
  if (opened.package_hash != hash ||
      !d1001_slot_for_app_id(opened.app_id, opened.app_id_length, slot) ||
      memcmp(slot, bytes + 32U, 16U) != 0) {
    if (copy != NULL)
      heap_caps_free(copy);
    esp_partition_munmap(mapping);
    use_embedded(selected, "facts-mismatch");
    return;
  }

  if (copy != NULL) {
    esp_partition_munmap(mapping);
    mapping = 0;
    selected->copy = copy;
  }
  selected->mapping = mapping;
  selected->hash = opened.package_hash;
  selected->facts = opened;
  memcpy(selected->slot, slot, sizeof(slot));
  selected->external = true;
  selected->source = (pocket_memory_package){
      .data = package,
      .size = size,
      .flags = POCKET_MEMORY_PACKAGE_VERIFIED,
  };
  ESP_LOGI(TAG, "source=apps slot=%s size=%lu hash=%016llx%s viewport=%lux%lu",
           selected->slot, (unsigned long)size,
           (unsigned long long)opened.package_hash,
           copy != NULL ? " landscape" : "", (unsigned long)opened.view_width,
           (unsigned long)opened.view_height);
}

void d1001_package_release(d1001_package *selected) {
  if (selected != NULL && selected->copy != NULL) {
    heap_caps_free(selected->copy);
    selected->copy = NULL;
  }
  if (selected != NULL && selected->mapping != 0) {
    esp_partition_munmap(selected->mapping);
    selected->mapping = 0;
  }
}
