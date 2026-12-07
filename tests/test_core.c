#include "harness.h"

#include "dqix3ds/arena.h"
#include "dqix3ds/crc32.h"
#include "dqix3ds/diag.h"
#include "dqix3ds/framebuffer.h"
#include "dqix3ds/frame_clock.h"
#include "dqix3ds/json.h"
#include "dqix3ds/sha1.h"
#include "dqix3ds/timing.h"

#include <stdint.h>
#include <string.h>

#define DS_TICK_HZ 33513982ull
#define DS_FRAME_TICKS 560190ull

TEST_CASE(test_arena_basic) {
    static uint8_t buffer[1024] __attribute__((aligned(16)));
    dq_arena arena;
    dq_arena_init(&arena, buffer, sizeof buffer);
    CHECK_EQ_INT(dq_arena_used(&arena), 0);
    CHECK_EQ_INT(dq_arena_remaining(&arena), 1024);

    void *a = dq_arena_alloc(&arena, 10, 4);
    CHECK(a != NULL);
    CHECK_EQ_INT((uintptr_t)a % 4, 0);
    void *b = dq_arena_alloc(&arena, 20, 64);
    CHECK(b != NULL);
    CHECK_EQ_INT((uintptr_t)b % 64, 0);
    CHECK((uintptr_t)b > (uintptr_t)a);

    const size_t mark = dq_arena_mark(&arena);
    void *c = dq_arena_alloc(&arena, 100, 8);
    CHECK(c != NULL);
    CHECK(dq_arena_rewind(&arena, mark));
    CHECK_EQ_INT(dq_arena_used(&arena), mark);
    CHECK(!dq_arena_rewind(&arena, mark + 1));

    /* Alignment must be a power of two. */
    CHECK(dq_arena_alloc(&arena, 8, 3) == NULL);
    CHECK_EQ_INT(arena.fail_count, 1);

    /* Exhaustion must not move the offset or overflow. */
    const size_t before = dq_arena_used(&arena);
    CHECK(dq_arena_alloc(&arena, 4096, 8) == NULL);
    CHECK_EQ_INT(dq_arena_used(&arena), before);

    void *zeroed = dq_arena_calloc(&arena, 4, 8, 8);
    CHECK(zeroed != NULL);
    for (int i = 0; i < 32; i++) {
        CHECK_EQ_INT(((uint8_t *)zeroed)[i], 0);
    }
    CHECK(dq_arena_calloc(&arena, SIZE_MAX, 2, 8) == NULL);

    dq_arena_reset(&arena);
    CHECK_EQ_INT(dq_arena_used(&arena), 0);
    CHECK_EQ_INT(dq_arena_high_water(&arena), 0);
}

TEST_CASE(test_clock_rate) {
    dq_frame_clock clock;
    CHECK(dq_frame_clock_init(&clock, DS_TICK_HZ, 60, 4));
    CHECK_EQ_INT(clock.step_ticks, 558566);
    CHECK(!dq_frame_clock_init(&clock, 0, 60, 4));
    CHECK(!dq_frame_clock_init(&clock, 100, 0, 4));
    CHECK(!dq_frame_clock_init(&clock, 100, 60, 0));

    /* Exact DS frame: 560190 ticks at 33513982 Hz == 59.8261 Hz. */
    CHECK_EQ_INT(dq_frame_clock_step_ticks(DS_TICK_HZ, 33513982, 560190),
                 (long long)DS_FRAME_TICKS);
}

TEST_CASE(test_clock_advance) {
    dq_frame_clock clock;
    CHECK(dq_frame_clock_init(&clock, DS_TICK_HZ, 60, 4));
    const uint64_t step = clock.step_ticks;

    uint32_t alpha = 0;
    CHECK_EQ_INT(dq_frame_clock_advance(&clock, step, &alpha), 1);
    CHECK_EQ_INT(alpha, 0);
    CHECK_EQ_INT(clock.total_steps, 1);

    CHECK_EQ_INT(dq_frame_clock_advance(&clock, step / 2, &alpha), 0);
    CHECK(alpha > 30000 && alpha < 36000);
    CHECK_EQ_INT(dq_frame_clock_advance(&clock, step - step / 2, &alpha), 1);
    CHECK_EQ_INT(alpha, 0);

    /* A stall is capped, and the surplus is dropped rather than repaid. */
    dq_frame_clock stall;
    CHECK(dq_frame_clock_init(&stall, DS_TICK_HZ, 60, 4));
    CHECK_EQ_INT(dq_frame_clock_advance(&stall, stall.step_ticks * 10, &alpha), 4);
    CHECK_EQ_INT(stall.dropped_steps, 6);
    CHECK_EQ_INT(stall.last_steps, 4);
    CHECK_EQ_INT(alpha, 0);

    dq_frame_clock us_clock;
    CHECK(dq_frame_clock_init(&us_clock, 1000000, 60, 4));
    CHECK_EQ_INT(dq_frame_clock_advance_us(&us_clock, 16667, &alpha), 1);
    CHECK_EQ_INT(alpha, 0);
    CHECK_EQ_INT(dq_frame_clock_advance_us(&us_clock, 16666, &alpha), 0);
    CHECK(alpha > 65500);
    CHECK_EQ_INT(dq_frame_clock_advance_us(&us_clock, 16666, &alpha), 1);
    /* A tick of remainder stays pending for interpolation. */
    CHECK(alpha > 65000 && alpha < 65535);
}

TEST_CASE(test_json_document) {
    char buffer[512];
    dq_json json;
    dq_json_init(&json, buffer, sizeof buffer);
    dq_json_obj_begin(&json, NULL);
    dq_json_u32(&json, "schema", 1);
    dq_json_str(&json, "name", "a\"b\\c\n");
    dq_json_bool(&json, "ok", true);
    dq_json_arr_begin(&json, "values");
    dq_json_u32(&json, NULL, 7);
    dq_json_u32(&json, NULL, 9);
    dq_json_arr_end(&json);
    dq_json_obj_begin(&json, "nested");
    dq_json_i64(&json, "neg", -42);
    dq_json_q16_3(&json, "q", (uint32_t)(1.5 * 65536));
    dq_json_obj_end(&json);
    dq_json_obj_end(&json);

    CHECK(dq_json_ok(&json));
    CHECK_EQ_STR(buffer,
                 "{\"schema\":1,\"name\":\"a\\\"b\\\\c\\n\",\"ok\":true,"
                 "\"values\":[7,9],\"nested\":{\"neg\":-42,\"q\":1.500}}");
    CHECK_EQ_INT(json.len, strlen(buffer));

    char tiny[16];
    dq_json_init(&json, tiny, sizeof tiny);
    dq_json_obj_begin(&json, NULL);
    dq_json_str(&json, "a_long_key", "a_long_value");
    dq_json_obj_end(&json);
    CHECK(!dq_json_ok(&json));
    CHECK_EQ_INT(tiny[sizeof tiny - 1], 0);
}

TEST_CASE(test_hashes) {
    CHECK_EQ_INT(dq_crc32("123456789", 9), 0xCBF43926u);
    CHECK_EQ_INT(dq_crc32("", 0), 0u);
    CHECK_EQ_INT(dq_fnv1a_str(""), 2166136261u);
    CHECK_EQ_INT(dq_fnv1a_str("a"), 0xE40C292Cu);

    static const uint8_t expected_empty[20] = {
        0xda, 0x39, 0xa3, 0xee, 0x5e, 0x6b, 0x4b, 0x0d, 0x32, 0x55,
        0xbf, 0xef, 0x95, 0x60, 0x18, 0x90, 0xaf, 0xd8, 0x07, 0x09};
    uint8_t digest[20];
    dq_sha1("", 0, digest);
    CHECK_EQ_INT(memcmp(digest, expected_empty, 20), 0);

    static const uint8_t expected_abc[20] = {
        0xa9, 0x99, 0x3e, 0x36, 0x47, 0x06, 0x81, 0x6a, 0xba, 0x3e,
        0x25, 0x71, 0x78, 0x50, 0xc2, 0x6c, 0x9c, 0xd0, 0xd8, 0x9d};
    dq_sha1("abc", 3, digest);
    CHECK_EQ_INT(memcmp(digest, expected_abc, 20), 0);

    /* Streaming must match one-shot across block boundaries. */
    uint8_t data[200];
    for (unsigned i = 0; i < sizeof data; i++) {
        data[i] = (uint8_t)(i * 7u + 3u);
    }
    uint8_t one_shot[20];
    dq_sha1(data, sizeof data, one_shot);
    dq_sha1_ctx stream;
    dq_sha1_init(&stream);
    for (size_t i = 0; i < sizeof data; i += 37) {
        const size_t chunk = (sizeof data - i) < 37 ? (sizeof data - i) : 37;
        dq_sha1_update(&stream, data + i, chunk);
    }
    uint8_t streamed[20];
    dq_sha1_final(&stream, streamed);
    CHECK_EQ_INT(memcmp(one_shot, streamed, 20), 0);
}

TEST_CASE(test_timing) {
    dq_timing timing;
    dq_timing_init(&timing, 16667);
    for (int i = 0; i < 90; i++) {
        dq_timing_add(&timing, 16000);
    }
    for (int i = 0; i < 10; i++) {
        dq_timing_add(&timing, 40000);
    }
    CHECK_EQ_INT(timing.total, 100);
    CHECK_EQ_INT(timing.missed, 10);
    CHECK_EQ_INT(timing.min_us, 16000);
    CHECK_EQ_INT(timing.max_us, 40000);
    CHECK_EQ_INT(dq_timing_on_time_ratio_bp(&timing), 9000);
    CHECK(dq_timing_percentile_us(&timing, 50) >= 16000);
    CHECK(dq_timing_percentile_us(&timing, 50) <= 16250);
    CHECK(dq_timing_percentile_us(&timing, 99) >= 40000);

    dq_timing empty;
    dq_timing_init(&empty, 16667);
    CHECK_EQ_INT(dq_timing_percentile_us(&empty, 50), 0);
    CHECK_EQ_INT(dq_timing_mean_us(&empty), 0);
    CHECK_EQ_INT(dq_timing_on_time_ratio_bp(&empty), 0);
}

/* The New 3DS speedup check: the same fixed workload must finish in two thirds
 * of the ticks or fewer. Ratio 1.0 (a request that silently did nothing) and
 * any slowdown are rejected; the measured 268->804 transition is about 0.37. */
TEST_CASE(test_timing_speedup_gain) {
    CHECK(dq_timing_speedup_gain_ok(1000u, 666u));   /* 1.50x */
    CHECK(dq_timing_speedup_gain_ok(1000u, 370u));   /* 2.70x */
    CHECK(dq_timing_speedup_gain_ok(3u, 2u));        /* 1.50x, small */
    CHECK(!dq_timing_speedup_gain_ok(1000u, 667u));  /* 1.499x */
    CHECK(!dq_timing_speedup_gain_ok(1000u, 1000u)); /* no gain */
    CHECK(!dq_timing_speedup_gain_ok(1000u, 1200u)); /* slower */
    CHECK(!dq_timing_speedup_gain_ok(0u, 10u));      /* no measurement */
    CHECK(!dq_timing_speedup_gain_ok(10u, 0u));
}

TEST_CASE(test_diag_ring) {
    dq_diag diag;
    dq_diag_init(&diag);
    for (unsigned i = 0; i < DQ_DIAG_EVENTS + 5; i++) {
        dq_diag_event(&diag, (i & 1u) ? DQ_DIAG_FRAME_STALL : DQ_DIAG_BOOT,
                      (int32_t)i, i * 100u);
    }
    CHECK_EQ_INT(diag.count, DQ_DIAG_EVENTS);
    CHECK_EQ_INT(dq_diag_count(&diag, DQ_DIAG_FRAME_STALL), DQ_DIAG_EVENTS / 2 + 2);
    CHECK_EQ_INT(dq_diag_count(&diag, DQ_DIAG_BOOT), DQ_DIAG_EVENTS / 2 + 3);
    const dq_diag_entry *oldest = dq_diag_at(&diag, 0);
    CHECK(oldest != NULL);
    CHECK_EQ_INT(oldest->arg, 5);
    const dq_diag_entry *newest = dq_diag_at(&diag, DQ_DIAG_EVENTS - 1);
    CHECK(newest != NULL);
    CHECK_EQ_INT(newest->arg, DQ_DIAG_EVENTS + 4);
    CHECK(dq_diag_at(&diag, DQ_DIAG_EVENTS) == NULL);
}

TEST_CASE(test_framebuffer_mapping) {
    /* Bottom: 320x240 landscape into a 240x320 portrait buffer. */
    CHECK_EQ_INT(dq_fb_offset(0, 0, 240), 239);
    CHECK_EQ_INT(dq_fb_offset(0, 239, 240), 0);
    CHECK_EQ_INT(dq_fb_offset(319, 0, 240), 319u * 240u + 239u);
    CHECK_EQ_INT(dq_fb_offset(319, 239, 240), 319u * 240u);
    CHECK_EQ_INT(dq_fb_pixel_count(320, 240), 76800);

    /* The mapping must be a bijection onto the portrait buffer. */
    static uint8_t seen[240 * 400];
    memset(seen, 0, sizeof seen);
    for (uint32_t y = 0; y < 240; y++) {
        for (uint32_t x = 0; x < 400; x++) {
            const uint32_t offset = dq_fb_offset(x, y, 240);
            CHECK(offset < 240u * 400u);
            CHECK_EQ_INT(seen[offset], 0);
            seen[offset] = 1;
        }
    }
    uint32_t filled = 0;
    for (uint32_t i = 0; i < 240u * 400u; i++) {
        filled += seen[i];
    }
    CHECK_EQ_INT(filled, 400u * 240u);
}

TEST_CASE(test_framebuffer_blit) {
    /* 4x3 landscape into its portrait buffer: index x*3 + (2-y). */
    static uint16_t src[4 * 3];
    static uint16_t dst[4 * 3];
    for (uint32_t y = 0; y < 3; y++) {
        for (uint32_t x = 0; x < 4; x++) {
            src[y * 4 + x] = (uint16_t)(y * 16u + x + 1u);
        }
    }
    memset(dst, 0, sizeof dst);
    dq_fb_blit_rgb565(dst, src, 4, 3, 4, 3);
    for (uint32_t y = 0; y < 3; y++) {
        for (uint32_t x = 0; x < 4; x++) {
            CHECK_EQ_INT(dst[x * 3 + (2 - y)], src[y * 4 + x]);
        }
    }

    /* Downsample 4x3 -> 2x1: nearest neighbour picks columns 0 and 2. */
    static uint16_t small[2];
    memset(small, 0, sizeof small);
    dq_fb_blit_rgb565(small, src, 4, 3, 2, 1);
    CHECK_EQ_INT(small[0], src[0]);
    CHECK_EQ_INT(small[1], src[2]);

    /* Degenerate arguments must not write. */
    dq_fb_blit_rgb565(NULL, src, 4, 3, 4, 3);
    dq_fb_blit_rgb565(dst, NULL, 4, 3, 4, 3);
    dq_fb_blit_rgb565(dst, src, 0, 3, 4, 3);
    dq_fb_blit_rgb565(dst, src, 4, 3, 0, 3);
    dq_fb_blit_rgb565(dst, src, 4, 3, 4, 241);
}

void test_core_all(void);
void test_core_all(void) {
    test_arena_basic();
    test_clock_rate();
    test_clock_advance();
    test_json_document();
    test_hashes();
    test_timing();
    test_timing_speedup_gain();
    test_diag_ring();
    test_framebuffer_mapping();
    test_framebuffer_blit();
}
