/* LZ10 decoder tests.
 *
 * The fixtures are synthetic streams in the format tools/l5compress.py
 * documents (a flags byte, eight operations, literals or back references).
 * They are not game data and are not overlay bytes: the overlays are stored
 * in BLZ, which is not decoded here (dq_lz_blz_supported is false).
 */
#include "harness.h"

#include "dqix3ds/lz.h"

#include <stdint.h>
#include <string.h>

TEST_CASE(test_lz10_literals) {
    /* One flags byte with every bit clear: eight literals follow, and the
     * caller's capacity is the exact decompressed size. */
    const uint8_t stream[] = { 0x00, 'a', 'b', 'c' };
    uint8_t out[8];
    size_t written = 0;
    memset(out, 0xFF, sizeof out);
    CHECK_EQ_INT(dq_lz10_decompress(stream, sizeof stream, out, 3, &written),
                 DQ_LZ_OK);
    CHECK_EQ_INT(written, 3u);
    CHECK_EQ_INT(out[0], 'a');
    CHECK_EQ_INT(out[1], 'b');
    CHECK_EQ_INT(out[2], 'c');
    /* Nothing beyond the written length is touched. */
    CHECK_EQ_INT(out[3], 0xFF);
}

TEST_CASE(test_lz10_back_reference) {
    /* Flags 0b0010_0000: two literals, then a back reference at distance
     * 2 for 4 bytes. The copy overlaps the bytes just written, exactly the
     * encoding's run. */
    const uint8_t stream[] = { 0x20, 'a', 'b', 0x10, 0x01 };
    uint8_t out[8];
    size_t written = 0;
    memset(out, 0, sizeof out);
    CHECK_EQ_INT(dq_lz10_decompress(stream, sizeof stream, out, 6, &written),
                 DQ_LZ_OK);
    CHECK_EQ_INT(written, 6u);
    CHECK_EQ_STR((const char *)out, "ababab");
}

TEST_CASE(test_lz10_run_length) {
    /* Flags 0b0100_0000: one literal, then distance 1 for 5 bytes: a run,
     * still copied byte-wise. */
    const uint8_t stream[] = { 0x40, 'z', 0x20, 0x00 };
    uint8_t out[8];
    size_t written = 0;
    memset(out, 0, sizeof out);
    CHECK_EQ_INT(dq_lz10_decompress(stream, sizeof stream, out, 6, &written),
                 DQ_LZ_OK);
    CHECK_EQ_INT(written, 6u);
    CHECK_EQ_STR((const char *)out, "zzzzzz");
}

TEST_CASE(test_lz10_refusals) {
    const uint8_t good[] = { 0x00, 'a' };
    uint8_t out[8];
    size_t written = 0;

    CHECK_EQ_INT(dq_lz10_decompress(NULL, 2, out, 1, &written), DQ_LZ_NULL);
    CHECK_EQ_INT(dq_lz10_decompress(good, sizeof good, NULL, 1, &written),
                 DQ_LZ_NULL);
    CHECK_EQ_INT(dq_lz10_decompress(good, sizeof good, out, 1, NULL),
                 DQ_LZ_NULL);

    CHECK_EQ_INT(dq_lz10_decompress(good, 0, out, 1, &written),
                 DQ_LZ_EMPTY_INPUT);
    CHECK_EQ_INT(dq_lz10_decompress(good, sizeof good, out, 0, &written),
                 DQ_LZ_EMPTY_OUTPUT);
    CHECK_EQ_INT(dq_lz10_decompress(good, sizeof good, out,
                                    DQ_LZ10_MAX_OUTPUT + 1u, &written),
                 DQ_LZ_UNBOUNDED);

    /* A flags byte that claims a literal which is not there. */
    const uint8_t short_literal[] = { 0x00 };
    CHECK_EQ_INT(dq_lz10_decompress(short_literal, sizeof short_literal,
                                    out, 1, &written),
                 DQ_LZ_TRUNCATED_LITERAL);
    /* A flags byte that claims a reference whose pair is cut. */
    const uint8_t short_reference[] = { 0x80, 0x10 };
    CHECK_EQ_INT(dq_lz10_decompress(short_reference,
                                    sizeof short_reference, out, 1, &written),
                 DQ_LZ_TRUNCATED_REFERENCE);
    /* Eight literals fill the flags byte, but the capacity asks for a
     * ninth: the next flags byte is missing. */
    const uint8_t short_flags[] = {
        0x00, 'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h'
    };
    CHECK_EQ_INT(dq_lz10_decompress(short_flags, sizeof short_flags,
                                    out, 9, &written),
                 DQ_LZ_TRUNCATED_FLAGS);

    /* Distance 2 with only one byte decoded so far. */
    const uint8_t bad_reference[] = { 0x40, 'a', 0x00, 0x01 };
    CHECK_EQ_INT(dq_lz10_decompress(bad_reference, sizeof bad_reference,
                                    out, 2, &written),
                 DQ_LZ_BAD_REFERENCE);

    /* The back reference would run past the caller's capacity. */
    const uint8_t too_small[] = { 0x40, 'a', 0x20, 0x00 };
    CHECK_EQ_INT(dq_lz10_decompress(too_small, sizeof too_small, out, 3,
                                    &written),
                 DQ_LZ_OUTPUT_TOO_SMALL);
}

TEST_CASE(test_lz_result_names) {
    CHECK_EQ_STR(dq_lz_result_name(DQ_LZ_OK), "ok");
    CHECK_EQ_STR(dq_lz_result_name(DQ_LZ_NULL), "null");
    CHECK_EQ_STR(dq_lz_result_name(DQ_LZ_EMPTY_INPUT), "empty-input");
    CHECK_EQ_STR(dq_lz_result_name(DQ_LZ_EMPTY_OUTPUT), "empty-output");
    CHECK_EQ_STR(dq_lz_result_name(DQ_LZ_OUTPUT_TOO_SMALL),
                 "output-too-small");
    CHECK_EQ_STR(dq_lz_result_name(DQ_LZ_TRUNCATED_FLAGS),
                 "truncated-flags");
    CHECK_EQ_STR(dq_lz_result_name(DQ_LZ_TRUNCATED_LITERAL),
                 "truncated-literal");
    CHECK_EQ_STR(dq_lz_result_name(DQ_LZ_TRUNCATED_REFERENCE),
                 "truncated-reference");
    CHECK_EQ_STR(dq_lz_result_name(DQ_LZ_BAD_REFERENCE), "bad-reference");
    CHECK_EQ_STR(dq_lz_result_name(DQ_LZ_UNBOUNDED), "unbounded");
    CHECK_EQ_STR(dq_lz_result_name((dq_lz_result)99), "unknown");

    /* BLZ is the overlays' encoding and stays a named gap, not a decoder
     * that was never checked against stored bytes. */
    CHECK(!dq_lz_blz_supported());
}

void test_lz_all(void);
void test_lz_all(void) {
    test_lz10_literals();
    test_lz10_back_reference();
    test_lz10_run_length();
    test_lz10_refusals();
    test_lz_result_names();
}
