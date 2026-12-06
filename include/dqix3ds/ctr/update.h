/* In-app update check and download (libctru httpc).
 *
 * The app fetches one small manifest and, on request, one of its own packages
 * from the published install site, verifies the manifest's SHA-256 while
 * streaming to the SD card, and prints what to do next. It never installs or
 * replaces the running binary: a `.3dsx` is written beside the old one for a
 * Homebrew Launcher relaunch, and a `.cia` is written for FBI to install.
 *
 * Every request is bounded: one fixed https base URL (no redirects off it), a
 * few seconds of wall clock, and a size cap. Any failure leaves the SD card
 * untouched and the benchmark report unchanged.
 */
#ifndef DQIX3DS_CTR_UPDATE_H
#define DQIX3DS_CTR_UPDATE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "dqix3ds/update.h"

/* The published install page (scripts/build_cia.sh INSTALL_URL). */
#define DQ_UPDATE_BASE_URL "https://dqix-3ds-test-install-80nx6c-preview.freebuff.site"
#define DQ_UPDATE_MANIFEST_URL DQ_UPDATE_BASE_URL "/update.json"
#define DQ_UPDATE_TIMEOUT_MS 4000u

/* The running build check: fetches and compares the manifest. Returns
 * DQ_UPDATE_MANIFEST_INVALID for any network or manifest failure, with
 * `detail` naming the reason; nothing else changes on failure. */
dq_update_status dq_update_check(dq_update_manifest *manifest, char *detail,
                                 size_t detail_cap);

/* Downloads `file` to `dest`, hashing while it streams, and requires the
 * manifest size and SHA-256 to match. A failed download removes `dest`.
 * `detail` receives "verified" or a short reason. */
bool dq_update_download(const dq_update_file *file, const char *dest,
                        char *detail, size_t detail_cap);

/* Where an artifact is written: `/3ds/dqix3ds-new.3dsx` or `.cia`, or NULL
 * for any other name (the app only ever offers those two packages). */
const char *dq_update_destination(const char *artifact_name);

#endif /* DQIX3DS_CTR_UPDATE_H */
