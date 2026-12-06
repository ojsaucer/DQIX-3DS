#include "harness.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "dqix3ds/sha256.h"
#include "dqix3ds/update.h"

#define BASE_URL "https://dqix-3ds-test-install-80nx6c-preview.freebuff.site"

static const char SHA256_ABC[] =
    "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
static char s_manifest_text[1024];

static void check_sha256_hex(const void *data, size_t size,
                             const char *expected) {
    char actual[DQ_SHA256_HEX + 1];
    dq_sha256_hex(data, size, actual);
    CHECK_EQ_STR(actual, expected);
}

TEST_CASE(test_sha256_vectors) {
    check_sha256_hex("", 0,
                     "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495"
                     "991b7852b855");
    check_sha256_hex("abc", 3, SHA256_ABC);
    check_sha256_hex(
        "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56,
        "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");

    /* The million-'a' vector, streamed in odd chunk sizes so the buffering
     * path (not just one-shot hashing) is exercised. */
    static char million[1000];
    memset(million, 'a', sizeof million);
    dq_sha256_ctx ctx;
    dq_sha256_init(&ctx);
    for (int i = 0; i < 1000; i++) {
        dq_sha256_update(&ctx, million, sizeof million);
    }
    uint8_t digest[DQ_SHA256_BYTES];
    dq_sha256_final(&ctx, digest);
    char hex[DQ_SHA256_HEX + 1];
    dq_sha256_digest_hex(digest, hex);
    CHECK_EQ_STR(
        hex,
        "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");

    /* Split input must equal one-shot input. */
    dq_sha256_ctx split;
    dq_sha256_init(&split);
    dq_sha256_update(&split, "a", 1);
    dq_sha256_update(&split, "bc", 2);
    uint8_t other[DQ_SHA256_BYTES];
    dq_sha256_final(&split, other);
    dq_sha256_digest_hex(other, hex);
    CHECK_EQ_STR(hex, SHA256_ABC);
}

static const char *valid_manifest(void) {
    strcpy(s_manifest_text,
           "{\n"
           "  \"version\": \"0.1.1\",\n"
           "  \"build_id\": \"abc1234\",\n"
           "  \"files\": [\n"
           "    {\n"
           "      \"name\": \"dqix3ds.3dsx\",\n"
           "      \"sha256\": \""
           "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
           "\",\n"
           "      \"size\": 170672,\n"
           "      \"url\": \"" BASE_URL "/dqix3ds.3dsx\"\n"
           "    }\n"
           "  ]\n"
           "}");
    return s_manifest_text;
}

TEST_CASE(test_manifest_valid) {
    dq_update_manifest manifest;
    const char *error = NULL;
    const char *text = valid_manifest();
    CHECK(dq_update_parse(text, strlen(text), &manifest, &error));
    CHECK(error == NULL);
    CHECK_EQ_STR(manifest.version, "0.1.1");
    CHECK_EQ_STR(manifest.build_id, "abc1234");
    CHECK_EQ_INT(manifest.file_count, 1);
    CHECK_EQ_STR(manifest.files[0].name, "dqix3ds.3dsx");
    CHECK_EQ_INT(manifest.files[0].size, 170672);
    CHECK_EQ_STR(manifest.files[0].url, BASE_URL "/dqix3ds.3dsx");
    CHECK(dq_update_sha256_hex_ok(manifest.files[0].sha256));
}

TEST_CASE(test_manifest_missing_field) {
    dq_update_manifest manifest;
    const char *error = NULL;
    const char *text =
        "{\"version\":\"0.1.1\",\"files\":[{\"name\":\"dqix3ds.3dsx\","
        "\"sha256\":\""
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
        "\",\"size\":10,\"url\":\"" BASE_URL "/dqix3ds.3dsx\"}]}";
    CHECK(!dq_update_parse(text, strlen(text), &manifest, &error));
    CHECK_EQ_STR(error, "the manifest is missing a field");

    /* A file object missing its url is refused too. */
    text = "{\"version\":\"0.1.1\",\"build_id\":\"abc1234\",\"files\":["
           "{\"name\":\"dqix3ds.3dsx\",\"sha256\":\""
           "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
           "\",\"size\":10}]}";
    CHECK(!dq_update_parse(text, strlen(text), &manifest, &error));
    CHECK_EQ_STR(error, "a file is missing a field");
}

TEST_CASE(test_manifest_wrong_type) {
    dq_update_manifest manifest;
    const char *error = NULL;
    const char *text =
        "{\"version\":\"0.1.1\",\"build_id\":\"abc1234\",\"files\":["
        "{\"name\":\"dqix3ds.3dsx\",\"sha256\":\""
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
        "\",\"size\":\"170672\",\"url\":\"" BASE_URL "/dqix3ds.3dsx\"}]}";
    CHECK(!dq_update_parse(text, strlen(text), &manifest, &error));
    CHECK_EQ_STR(error, "expected a positive integer");

    /* A size above the artifact cap is refused before any download starts. */
    text = "{\"version\":\"0.1.1\",\"build_id\":\"abc1234\",\"files\":["
           "{\"name\":\"dqix3ds.3dsx\",\"sha256\":\""
           "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
           "\",\"size\":"
           "4194305,\"url\":\"" BASE_URL "/dqix3ds.3dsx\"}]}";
    CHECK(!dq_update_parse(text, strlen(text), &manifest, &error));
    CHECK_EQ_STR(error, "size is larger than the artifact cap");
}

TEST_CASE(test_manifest_bad_sha256) {
    dq_update_manifest manifest;
    const char *error = NULL;
    const char *text = valid_manifest();
    /* 63 characters: one short. */
    char broken[1024];
    strcpy(broken, text);
    char *digest = strstr(broken, "aaaaaaaa");
    CHECK(digest != NULL);
    memmove(digest + 63, digest + 64, strlen(digest + 64) + 1);
    CHECK(!dq_update_parse(broken, strlen(broken), &manifest, &error));
    CHECK_EQ_STR(error, "sha256 is not 64 hexadecimal characters");

    /* A non-hexadecimal character is refused. */
    strcpy(broken, text);
    digest = strstr(broken, "aaaaaaaa");
    digest[10] = 'g';
    CHECK(!dq_update_parse(broken, strlen(broken), &manifest, &error));
    CHECK_EQ_STR(error, "sha256 is not 64 hexadecimal characters");
}

TEST_CASE(test_manifest_unknown_and_trailing) {
    dq_update_manifest manifest;
    const char *error = NULL;
    const char *text = valid_manifest();
    char changed[1024];
    strcpy(changed, text);
    char *key = strstr(changed, "\"version\"");
    CHECK(key != NULL);
    memcpy(key, "\"versioX\"", 9);
    CHECK(!dq_update_parse(changed, strlen(changed), &manifest, &error));
    CHECK_EQ_STR(error, "unknown manifest key");

    /* Trailing text after the object is not ignored. */
    strcpy(changed, text);
    strcat(changed, " {}");
    CHECK(!dq_update_parse(changed, strlen(changed), &manifest, &error));
    CHECK_EQ_STR(error, "trailing text after the manifest");

    /* A duplicated key never silently wins. */
    const char *duplicate =
        "{\"version\":\"0.1.1\",\"version\":\"0.1.2\","
        "\"build_id\":\"abc1234\",\"files\":[]}";
    CHECK(!dq_update_parse(duplicate, strlen(duplicate), &manifest, &error));
    CHECK_EQ_STR(error, "duplicate manifest key");
}

TEST_CASE(test_manifest_document_bounds) {
    dq_update_manifest manifest;
    const char *error = NULL;
    CHECK(!dq_update_parse("", 0, &manifest, &error));
    CHECK_EQ_STR(error, "empty document");
    CHECK(!dq_update_parse("[]", 2, &manifest, &error));
    CHECK(!dq_update_parse("{\"version\":\"0.1.1\"", 17, &manifest, &error));
    /* files must not be empty: an update with nothing to fetch is invalid. */
    const char *empty = "{\"version\":\"0.1.1\",\"build_id\":\"abc1234\","
                        "\"files\":[]}";
    CHECK(!dq_update_parse(empty, strlen(empty), &manifest, &error));
    CHECK_EQ_STR(error, "files is empty");
}

TEST_CASE(test_compare) {
    dq_update_manifest manifest;
    const char *error = NULL;
    const char *text = valid_manifest();
    CHECK(dq_update_parse(text, strlen(text), &manifest, &error));

    CHECK_EQ_INT(dq_update_compare(&manifest, "0.1.0", "old"), DQ_UPDATE_AVAILABLE);
    CHECK_EQ_INT(dq_update_compare(&manifest, "0.1.1", "abc1234"),
                 DQ_UPDATE_UP_TO_DATE);
    /* Same version, rebuilt binary. */
    CHECK_EQ_INT(dq_update_compare(&manifest, "0.1.1", "ffff"),
                 DQ_UPDATE_AVAILABLE);
    CHECK_EQ_INT(dq_update_compare(&manifest, "0.2.0", "abc1234"),
                 DQ_UPDATE_OLDER);
    /* A fourth dotted number is not a version, not a newer one. */
    CHECK_EQ_INT(dq_update_compare(&manifest, "0.1.1.2", "abc1234"),
                 DQ_UPDATE_MANIFEST_INVALID);
    /* A different suffix is a different build, even with equal numbers. */
    CHECK_EQ_INT(dq_update_compare(&manifest, "0.1.1-m1", "abc1234"),
                 DQ_UPDATE_AVAILABLE);
    /* An unparseable local version can never claim an update. */
    CHECK_EQ_INT(dq_update_compare(&manifest, "dev", "abc1234"),
                 DQ_UPDATE_MANIFEST_INVALID);
    CHECK_EQ_INT(dq_update_compare(NULL, "0.1.0", "x"),
                 DQ_UPDATE_MANIFEST_INVALID);
}

TEST_CASE(test_status_names) {
    CHECK_EQ_STR(dq_update_status_name(DQ_UPDATE_UP_TO_DATE), "up-to-date");
    CHECK_EQ_STR(dq_update_status_name(DQ_UPDATE_AVAILABLE),
                 "update-available");
    CHECK_EQ_STR(dq_update_status_name(DQ_UPDATE_OLDER), "older");
    CHECK_EQ_STR(dq_update_status_name(DQ_UPDATE_MANIFEST_INVALID),
                 "manifest-invalid");
}

TEST_CASE(test_verify_sha256) {
    CHECK(dq_update_verify_sha256(SHA256_ABC, "abc", 3));
    /* Uppercase digests compare equal. */
    CHECK(dq_update_verify_sha256(
        "BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD",
        "abc", 3));
    /* A size mismatch with the manifest never verifies. */
    CHECK(!dq_update_verify_sha256(SHA256_ABC, "abcd", 4));
    CHECK(!dq_update_verify_sha256("not-a-digest", "abc", 3));
    CHECK(!dq_update_verify_sha256(SHA256_ABC, NULL, 3));
}

TEST_CASE(test_url_allowed) {
    CHECK(dq_update_url_allowed(BASE_URL "/dqix3ds.3dsx", BASE_URL));
    CHECK(dq_update_url_allowed(BASE_URL "/sub/dqix3ds.cia", BASE_URL));
    /* Another host, another scheme, and any escape are refused. */
    CHECK(!dq_update_url_allowed("https://evil.example/dqix3ds.3dsx", BASE_URL));
    CHECK(!dq_update_url_allowed("http://dqix-3ds-test-install-80nx6c-"
                                 "preview.freebuff.site/dqix3ds.3dsx",
                                 BASE_URL));
    CHECK(!dq_update_url_allowed(BASE_URL "/../dqix3ds.3dsx", BASE_URL));
    CHECK(!dq_update_url_allowed(BASE_URL "//evil.example/dqix3ds.3dsx",
                                 BASE_URL));
    CHECK(!dq_update_url_allowed(BASE_URL "dqix3ds.3dsx", BASE_URL));
    CHECK(!dq_update_url_allowed(NULL, BASE_URL));
    CHECK(!dq_update_url_allowed(BASE_URL "/x", "http://example.com"));
}

TEST_CASE(test_find_file) {
    dq_update_manifest manifest;
    const char *error = NULL;
    const char *text = valid_manifest();
    CHECK(dq_update_parse(text, strlen(text), &manifest, &error));
    CHECK(dq_update_find(&manifest, "dqix3ds.3dsx") == &manifest.files[0]);
    CHECK(dq_update_find(&manifest, "dqix3ds.cia") == NULL);
    CHECK(dq_update_find(NULL, "dqix3ds.3dsx") == NULL);
}

void test_update_all(void);
void test_update_all(void) {
    test_sha256_vectors();
    test_manifest_valid();
    test_manifest_missing_field();
    test_manifest_wrong_type();
    test_manifest_bad_sha256();
    test_manifest_unknown_and_trailing();
    test_manifest_document_bounds();
    test_compare();
    test_status_names();
    test_verify_sha256();
    test_url_allowed();
    test_find_file();
}
