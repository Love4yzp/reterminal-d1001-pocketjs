/* Adapted from pocket-m5 pocket_system/src/services_host.c for PKBD v1. */
#include "worker_package.h"

#include "pkbd.h"
#include "pocket_profile.h"

static bool bundle_section(const d1001_package *package, uint32_t kind,
                           const uint8_t **payload, size_t *length) {
  return d1001_pkbd_find_section(package->source.data, package->source.size,
                                 pocket_profile.host_abi,
                                 package->facts.payload_hash, kind, payload,
                                 length);
}

bool d1001_package_worker(const d1001_package *package, const char **source,
                          size_t *size) {
  if (package == NULL || source == NULL || size == NULL)
    return false;
  const uint8_t *payload = NULL;
  size_t span = 0;
  if (!bundle_section(package, 8, &payload, &span) || span < 2 ||
      payload[span - 1] != 0)
    return false;
  *source = (const char *)payload;
  *size = span - 1;
  return true;
}

bool d1001_package_worker_bytecode(const d1001_package *package,
                                   const uint8_t **envelope, size_t *size) {
  return package != NULL && envelope != NULL && size != NULL &&
         bundle_section(package, 9, envelope, size);
}
