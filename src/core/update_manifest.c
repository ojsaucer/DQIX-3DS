#include "dqix3ds/update.h"

#include <string.h>

typedef struct reader {
    const char *p;
    const char *end;
    const char *error;
} reader;

static bool fail(reader *r, const char *error) {
    if (r && r->error == NULL) {
        r->error = error;
    }
    return false;
}

static void skip_ws(reader *r) {
    while (r->p < r->end) {
        const char c = *r->p;
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
            break;
        }
        r->p++;
    }
}

static bool take(reader *r, char expected, const char *error) {
    skip_ws(r);
    if (r->p >= r->end) {
        return fail(r, "unexpected end of document");
    }
    if (*r->p != expected) {
        return fail(r, error);
    }
    r->p++;
    return true;
}

static bool read_string(reader *r, char *out, size_t cap) {
    if (cap == 0) {
        return fail(r, "string buffer is empty");
    }
    skip_ws(r);
    if (r->p >= r->end || *r->p != '"') {
        return fail(r, "expected a string");
    }
    r->p++;
    size_t used = 0;
    while (r->p < r->end) {
        const unsigned char c = (unsigned char)*r->p++;
        if (c == '"') {
            out[used] = '\0';
            return true;
        }
        if (c == '\\') {
            /* The publisher writes plain ASCII; an escape would only make the
             * value ambiguous, so it is refused rather than decoded. */
            return fail(r, "escaped string");
        }
        if (c < 0x20u) {
            return fail(r, "control character in string");
        }
        if (used + 1 >= cap) {
            return fail(r, "string is too long");
        }
        out[used++] = (char)c;
    }
    return fail(r, "unterminated string");
}

static bool read_size(reader *r, uint32_t *out) {
    skip_ws(r);
    if (r->p >= r->end || *r->p < '0' || *r->p > '9') {
        return fail(r, "expected a positive integer");
    }
    uint32_t value = 0;
    unsigned digits = 0;
    while (r->p < r->end && *r->p >= '0' && *r->p <= '9') {
        if (++digits > 10) {
            return fail(r, "integer is too long");
        }
        value = value * 10u + (uint32_t)(*r->p - '0');
        r->p++;
    }
    if (value == 0) {
        return fail(r, "size must be positive");
    }
    if (value > DQ_UPDATE_MAX_ARTIFACT_BYTES) {
        return fail(r, "size is larger than the artifact cap");
    }
    *out = value;
    return true;
}

static bool is_hex(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
           (c >= 'A' && c <= 'F');
}

bool dq_update_sha256_hex_ok(const char *hex) {
    if (hex == NULL) {
        return false;
    }
    for (size_t i = 0; i < DQ_SHA256_HEX; i++) {
        if (!is_hex(hex[i])) {
            return false;
        }
    }
    return hex[DQ_SHA256_HEX] == '\0';
}

static bool build_id_ok(const char *text) {
    size_t len = 0;
    for (const char *p = text; *p; p++, len++) {
        const char c = *p;
        const bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
                        (c >= 'A' && c <= 'Z') || c == '-' || c == '_' ||
                        c == '.';
        if (!ok) {
            return false;
        }
    }
    return len > 0 && len < DQ_UPDATE_BUILD_MAX;
}

typedef struct version_number {
    uint32_t number[3];
    unsigned count;
    bool ok;
} version_number;

/* One to three dot-separated decimal components (at most five digits each)
 * and an optional suffix made of letters, digits, '.', '-' and '+'. */
static version_number parse_version(const char *text) {
    version_number v;
    memset(&v, 0, sizeof v);
    const char *p = text ? text : "";
    while (v.count < 3) {
        if (*p < '0' || *p > '9') {
            return v;
        }
        uint32_t value = 0;
        unsigned digits = 0;
        while (*p >= '0' && *p <= '9') {
            if (++digits > 5) {
                return v;
            }
            value = value * 10u + (uint32_t)(*p - '0');
            p++;
        }
        v.number[v.count++] = value;
        if (*p != '.') {
            break;
        }
        p++;
        if (*p < '0' || *p > '9') {
            return v;
        }
    }
    if (v.count == 0) {
        return v;
    }
    /* A fourth dotted number is not a version, so only a '-'- or '+'-led
     * suffix may follow the components. */
    if (*p != '\0' && *p != '-' && *p != '+') {
        return v;
    }
    size_t suffix = 0;
    for (; *p; p++, suffix++) {
        const char c = *p;
        const bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
                        (c >= 'A' && c <= 'Z') || c == '.' || c == '-' ||
                        c == '+';
        if (!ok || suffix + 1 >= DQ_UPDATE_VERSION_MAX) {
            return v;
        }
    }
    v.ok = true;
    return v;
}

static bool read_file(reader *r, dq_update_file *file) {
    if (!take(r, '{', "expected a file object")) {
        return false;
    }
    unsigned seen = 0;
    for (;;) {
        char key[16];
        if (!read_string(r, key, sizeof key)) {
            return false;
        }
        unsigned bit = 0;
        if (strcmp(key, "name") == 0) {
            bit = 1u;
        } else if (strcmp(key, "sha256") == 0) {
            bit = 2u;
        } else if (strcmp(key, "size") == 0) {
            bit = 4u;
        } else if (strcmp(key, "url") == 0) {
            bit = 8u;
        } else {
            return fail(r, "unknown file key");
        }
        if ((seen & bit) != 0) {
            return fail(r, "duplicate file key");
        }
        seen |= bit;
        if (!take(r, ':', "expected ':'")) {
            return false;
        }
        if (bit == 4u) {
            if (!read_size(r, &file->size)) {
                return false;
            }
        } else if (bit == 2u) {
            if (!read_string(r, file->sha256, sizeof file->sha256)) {
                return false;
            }
            if (!dq_update_sha256_hex_ok(file->sha256)) {
                return fail(r, "sha256 is not 64 hexadecimal characters");
            }
        } else if (bit == 1u) {
            if (!read_string(r, file->name, sizeof file->name)) {
                return false;
            }
        } else {
            if (!read_string(r, file->url, sizeof file->url)) {
                return false;
            }
        }
        skip_ws(r);
        if (r->p < r->end && *r->p == ',') {
            r->p++;
            continue;
        }
        if (!take(r, '}', "expected ',' or '}'")) {
            return false;
        }
        break;
    }
    if (seen != 15u) {
        return fail(r, "a file is missing a field");
    }
    if (file->name[0] == '\0') {
        return fail(r, "file name is empty");
    }
    if (file->url[0] == '\0') {
        return fail(r, "file url is empty");
    }
    return true;
}

static bool read_files(reader *r, dq_update_manifest *out) {
    if (!take(r, '[', "expected the files array")) {
        return false;
    }
    skip_ws(r);
    if (r->p < r->end && *r->p == ']') {
        return fail(r, "files is empty");
    }
    for (;;) {
        if (out->file_count >= DQ_UPDATE_MAX_FILES) {
            return fail(r, "too many files");
        }
        dq_update_file *file = &out->files[out->file_count];
        memset(file, 0, sizeof *file);
        if (!read_file(r, file)) {
            return false;
        }
        out->file_count++;
        skip_ws(r);
        if (r->p < r->end && *r->p == ',') {
            r->p++;
            continue;
        }
        if (!take(r, ']', "expected ',' or ']'")) {
            return false;
        }
        break;
    }
    return true;
}

static bool read_manifest(reader *r, dq_update_manifest *out) {
    if (!take(r, '{', "expected the manifest object")) {
        return false;
    }
    unsigned seen = 0;
    for (;;) {
        char key[16];
        if (!read_string(r, key, sizeof key)) {
            return false;
        }
        unsigned bit = 0;
        if (strcmp(key, "version") == 0) {
            bit = 1u;
        } else if (strcmp(key, "build_id") == 0) {
            bit = 2u;
        } else if (strcmp(key, "files") == 0) {
            bit = 4u;
        } else {
            return fail(r, "unknown manifest key");
        }
        if ((seen & bit) != 0) {
            return fail(r, "duplicate manifest key");
        }
        seen |= bit;
        if (!take(r, ':', "expected ':'")) {
            return false;
        }
        if (bit == 4u) {
            if (!read_files(r, out)) {
                return false;
            }
        } else {
            char *dest = bit == 1u ? out->version : out->build_id;
            const size_t cap = bit == 1u ? sizeof out->version
                                         : sizeof out->build_id;
            if (!read_string(r, dest, cap)) {
                return false;
            }
        }
        skip_ws(r);
        if (r->p < r->end && *r->p == ',') {
            r->p++;
            continue;
        }
        if (!take(r, '}', "expected ',' or '}'")) {
            return false;
        }
        break;
    }
    if (seen != 7u) {
        return fail(r, "the manifest is missing a field");
    }
    if (!parse_version(out->version).ok) {
        return fail(r, "version is not a dotted version");
    }
    if (!build_id_ok(out->build_id)) {
        return fail(r, "build_id is empty or malformed");
    }
    return true;
}

bool dq_update_parse(const char *text, size_t size, dq_update_manifest *out,
                     const char **error) {
    const char *ignored = NULL;
    if (error == NULL) {
        error = &ignored;
    }
    *error = NULL;
    if (text == NULL || size == 0 || out == NULL) {
        *error = "empty document";
        return false;
    }
    reader r;
    r.p = text;
    r.end = text + size;
    r.error = NULL;
    memset(out, 0, sizeof *out);
    if (!read_manifest(&r, out)) {
        *error = r.error ? r.error : "invalid manifest";
        return false;
    }
    skip_ws(&r);
    if (r.p != r.end) {
        *error = "trailing text after the manifest";
        return false;
    }
    return true;
}

dq_update_status dq_update_compare(const dq_update_manifest *manifest,
                                   const char *version,
                                   const char *build_id) {
    if (manifest == NULL || version == NULL || build_id == NULL) {
        return DQ_UPDATE_MANIFEST_INVALID;
    }
    const version_number remote = parse_version(manifest->version);
    const version_number local = parse_version(version);
    if (!remote.ok || !local.ok) {
        return DQ_UPDATE_MANIFEST_INVALID;
    }

    const unsigned count = remote.count > local.count ? remote.count
                                                      : local.count;
    for (unsigned i = 0; i < count; i++) {
        const uint32_t a = i < remote.count ? remote.number[i] : 0u;
        const uint32_t b = i < local.count ? local.number[i] : 0u;
        if (a > b) {
            return DQ_UPDATE_AVAILABLE;
        }
        if (a < b) {
            return DQ_UPDATE_OLDER;
        }
    }
    if (strcmp(manifest->version, version) != 0) {
        return DQ_UPDATE_AVAILABLE;
    }
    return strcmp(manifest->build_id, build_id) == 0 ? DQ_UPDATE_UP_TO_DATE
                                                     : DQ_UPDATE_AVAILABLE;
}

const char *dq_update_status_name(dq_update_status status) {
    switch (status) {
    case DQ_UPDATE_UP_TO_DATE: return "up-to-date";
    case DQ_UPDATE_AVAILABLE: return "update-available";
    case DQ_UPDATE_OLDER: return "older";
    case DQ_UPDATE_MANIFEST_INVALID: break;
    }
    return "manifest-invalid";
}

const dq_update_file *dq_update_find(const dq_update_manifest *manifest,
                                    const char *name) {
    if (manifest == NULL || name == NULL) {
        return NULL;
    }
    for (unsigned i = 0; i < manifest->file_count; i++) {
        if (strcmp(manifest->files[i].name, name) == 0) {
            return &manifest->files[i];
        }
    }
    return NULL;
}

bool dq_update_verify_sha256(const char *expected_hex, const void *data,
                             size_t size) {
    if (!dq_update_sha256_hex_ok(expected_hex) || (data == NULL && size != 0)) {
        return false;
    }
    char actual[DQ_SHA256_HEX + 1];
    dq_sha256_hex(data, size, actual);
    for (size_t i = 0; i < DQ_SHA256_HEX; i++) {
        const char a = actual[i];
        char e = expected_hex[i];
        if (e >= 'A' && e <= 'F') {
            e = (char)(e - 'A' + 'a');
        }
        if (a != e) {
            return false;
        }
    }
    return true;
}

bool dq_update_url_allowed(const char *url, const char *base_url) {
    if (url == NULL || base_url == NULL) {
        return false;
    }
    const size_t base = strlen(base_url);
    if (base < 9 || strncmp(base_url, "https://", 8) != 0) {
        return false;
    }
    if (strncmp(url, base_url, base) != 0) {
        return false;
    }
    const char *path = url + base;
    if (*path != '/') {
        return false;
    }
    for (const char *p = path; *p; p++) {
        const char c = *p;
        const bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
                        (c >= 'A' && c <= 'Z') || c == '/' || c == '.' ||
                        c == '-' || c == '_' || c == '~';
        if (!ok) {
            return false;
        }
    }
    if (strstr(path, "//") != NULL || strstr(path, "..") != NULL) {
        return false;
    }
    return true;
}
