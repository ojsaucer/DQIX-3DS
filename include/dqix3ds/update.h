/* In-app update manifest: a small, strict JSON document published beside the
 * install page, so a test build on the SD card can find and verify the next
 * one without the owner copying files by hand for every milestone (OA-004).
 *
 * Scope: this describes only the app's own packages (`dqix3ds.3dsx` and
 * `dqix3ds.cia`). It never names game data, and nothing here installs or
 * replaces the running binary: the app downloads to a new path and the owner
 * relaunches it or installs it.
 *
 * The parser is strict on purpose: every key is known, every value has the
 * declared type, and a manifest that fails any check is refused as a whole
 * instead of being partially trusted.
 */
#ifndef DQIX3DS_UPDATE_H
#define DQIX3DS_UPDATE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "dqix3ds/sha256.h"

#define DQ_UPDATE_MAX_FILES 4
#define DQ_UPDATE_NAME_MAX 32
#define DQ_UPDATE_VERSION_MAX 24
#define DQ_UPDATE_BUILD_MAX 24
#define DQ_UPDATE_URL_MAX 256
#define DQ_UPDATE_MANIFEST_MAX 2048
/* No package is anywhere near this: the CIA is ~149 KB and the .3dsx ~171 KB.
 * The cap is what keeps a hostile or broken manifest from filling the SD. */
#define DQ_UPDATE_MAX_ARTIFACT_BYTES (4u * 1024u * 1024u)

typedef struct dq_update_file {
    char name[DQ_UPDATE_NAME_MAX];
    char sha256[DQ_SHA256_HEX + 1];
    uint32_t size;
    char url[DQ_UPDATE_URL_MAX];
} dq_update_file;

typedef struct dq_update_manifest {
    char version[DQ_UPDATE_VERSION_MAX];
    char build_id[DQ_UPDATE_BUILD_MAX];
    unsigned file_count;
    dq_update_file files[DQ_UPDATE_MAX_FILES];
} dq_update_manifest;

typedef enum dq_update_status {
    DQ_UPDATE_MANIFEST_INVALID = 0,
    DQ_UPDATE_UP_TO_DATE,
    DQ_UPDATE_AVAILABLE,
    DQ_UPDATE_OLDER
} dq_update_status;

/* Parses exactly one JSON object with the keys `version`, `build_id` and a
 * non-empty `files` array of {`name`, `sha256`, `size`, `url`} objects.
 * `error` (optional) receives a short static reason on failure. */
bool dq_update_parse(const char *text, size_t size, dq_update_manifest *out,
                     const char **error);

/* Compares the published manifest with the running binary.
 *
 * Numeric components (one to three, dotted) order the versions: a higher
 * manifest is `available`, a lower one is `older`. When the numbers are equal
 * the suffix and the build id decide: an identical version and build id is
 * `up-to-date`; a different build id (a rebuilt binary for the same version)
 * or a different suffix is `available`. Either side failing to parse is
 * `manifest-invalid`. */
dq_update_status dq_update_compare(const dq_update_manifest *manifest,
                                   const char *version,
                                   const char *build_id);

const char *dq_update_status_name(dq_update_status status);

/* Returns the named file entry, or NULL. */
const dq_update_file *dq_update_find(const dq_update_manifest *manifest,
                                    const char *name);

/* True when `hex` is exactly 64 hexadecimal characters. */
bool dq_update_sha256_hex_ok(const char *hex);

/* Hashes the whole buffer and compares it with the manifest's hex digest
 * (case-insensitive). A length mismatch with the manifest is checked by the
 * caller against `file->size`. */
bool dq_update_verify_sha256(const char *expected_hex, const void *data,
                             size_t size);

/* True when `url` is `base_url` plus a path: same host, no scheme or port
 * change, and no `//`/`..` that could redirect the download elsewhere. */
bool dq_update_url_allowed(const char *url, const char *base_url);

#endif /* DQIX3DS_UPDATE_H */
