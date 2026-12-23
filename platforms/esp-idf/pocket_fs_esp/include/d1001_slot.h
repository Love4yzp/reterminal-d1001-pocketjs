#pragma once

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Compute the PocketJS slot id (first 16 lowercase hex digits of SHA-256 over
 * the UTF-8 app_id, NUL-terminated). Matches tools/app-push.ts and the
 * pre-v0.18.0 pocket_idf_package_facts.slot contract so existing data.fs
 * directories keep resolving. Returns false if app_id is NULL/empty or out is
 * NULL. */
bool d1001_slot_for_app_id(const char *app_id, size_t app_id_len, char out[17]);

#ifdef __cplusplus
}
#endif
