#include "harness.h"

#include "dqix3ds/assetpack.h"
#include "dqix3ds/crc32.h"
#include "dqix3ds/input_map.h"
#include "dqix3ds/report.h"
#include "dqix3ds/rominfo.h"

#include <stdint.h>
#include <string.h>

static void put_u16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void put_u32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static void put_ascii(uint8_t *dst, const char *text, size_t len) {
    memset(dst, 0, len);
    memcpy(dst, text, strlen(text) < len ? strlen(text) : len);
}

static void build_rom_header(uint8_t *rom, const char *game_code) {
    memset(rom, 0xFF, 0x4000);
    memset(rom, 0, 0x200);
    put_ascii(rom + 0x00, "DRAGON QUEST IX", 12);
    put_ascii(rom + 0x0C, game_code, 4);
    put_ascii(rom + 0x10, "YJ", 2);
    rom[0x12] = 0;
    rom[0x13] = 0;
    rom[0x14] = 0x0A;
    put_u32(rom + 0x20, 0x4000);
    put_u32(rom + 0x24, 0x02000800);
    put_u32(rom + 0x28, 0x02000000);
    put_u32(rom + 0x2C, 0x100);
    put_u32(rom + 0x30, 0x4100);
    put_u32(rom + 0x34, 0x02380000);
    put_u32(rom + 0x38, 0x02380000);
    put_u32(rom + 0x3C, 0x80);
    put_u32(rom + 0x40, 0x4200);
    put_u32(rom + 0x44, 0x10);
    put_u32(rom + 0x48, 0x4210);
    put_u32(rom + 0x4C, 0x08);
    put_u32(rom + 0x6C, 0x4218);
    put_u32(rom + 0x70, 0x4000);
}

TEST_CASE(test_rom_parse) {
    uint8_t rom[0x4218];
    build_rom_header(rom, "YDQE");
    dq_rom_info info;
    CHECK_EQ_INT(dq_rom_parse(rom, sizeof rom, &info), DQ_ROM_OK);
    CHECK_EQ_STR(info.game_code, "YDQE");
    CHECK_EQ_STR(info.title, "DRAGON QUEST");
    CHECK_EQ_STR(dq_rom_region(&info), "USA");
    CHECK(dq_rom_is_dqix(&info));
    CHECK_EQ_INT(info.arm9_rom_offset, 0x4000);
    CHECK_EQ_INT(info.arm9_entry, 0x02000800);
    CHECK_EQ_INT(info.total_used, 0x4218);

    build_rom_header(rom, "YDQP");
    CHECK_EQ_INT(dq_rom_parse(rom, sizeof rom, &info), DQ_ROM_OK);
    CHECK_EQ_STR(dq_rom_region(&info), "Europe");

    build_rom_header(rom, "YDQJ");
    CHECK_EQ_INT(dq_rom_parse(rom, sizeof rom, &info), DQ_ROM_OK);
    CHECK_EQ_STR(dq_rom_region(&info), "Japan");

    build_rom_header(rom, "ABCD");
    CHECK_EQ_INT(dq_rom_parse(rom, sizeof rom, &info), DQ_ROM_OK);
    CHECK_EQ_STR(dq_rom_region(&info), "unknown");
    CHECK(!dq_rom_is_dqix(&info));

    /* Rejections. */
    CHECK_EQ_INT(dq_rom_parse(NULL, sizeof rom, &info), DQ_ROM_ERR_NULL);
    CHECK_EQ_INT(dq_rom_parse(rom, 0x100, &info), DQ_ROM_ERR_TOO_SMALL);

    build_rom_header(rom, "YDQE");
    put_u32(rom + 0x6C, 0x7FFFFF);
    CHECK_EQ_INT(dq_rom_parse(rom, sizeof rom, &info), DQ_ROM_ERR_TOTAL_USED);

    build_rom_header(rom, "YDQE");
    put_u32(rom + 0x2C, 0x7FFFFF);
    CHECK_EQ_INT(dq_rom_parse(rom, sizeof rom, &info), DQ_ROM_ERR_ARM9_RANGE);

    build_rom_header(rom, "YDQE");
    rom[0x0C] = 0x01;
    CHECK_EQ_INT(dq_rom_parse(rom, sizeof rom, &info), DQ_ROM_ERR_GAME_CODE);
}

/* Builds a package in memory: header, 3 entries, aligned payload. */
static size_t build_pack(uint8_t *pack, size_t cap) {
    memset(pack, 0, cap);
    const uint32_t count = 3;
    const uint32_t header_size = DQ_PACK_HEADER_SIZE + count * DQ_PACK_ENTRY_SIZE;
    const uint32_t data_offset = (header_size + 15u) & ~15u;
    const char *names[3] = {"ui/atlas.bin", "mesh/hero.mesh", "audio/bank.sdat"};
    const uint8_t types[3] = {DQ_ASSET_UI, DQ_ASSET_MESH, DQ_ASSET_AUDIO};
    const uint32_t sizes[3] = {16, 5, 33};
    uint32_t offset = data_offset;

    put_u32(pack + 0, DQ_PACK_MAGIC);
    put_u16(pack + 4, DQ_PACK_VERSION);
    put_u16(pack + 6, 0);
    put_u32(pack + 8, count);
    put_u32(pack + 12, header_size);
    put_u32(pack + 16, data_offset);
    for (unsigned i = 0; i < 20; i++) {
        pack[0x14 + i] = (uint8_t)(0xA0 + i);
    }
    put_ascii(pack + 0x28, "m1test", 8);

    for (uint32_t i = 0; i < count; i++) {
        offset = (offset + 7u) & ~7u;
        uint8_t *entry = pack + DQ_PACK_HEADER_SIZE + i * DQ_PACK_ENTRY_SIZE;
        put_u32(entry + 0, dq_asset_name_hash(names[i]));
        put_u32(entry + 4, offset);
        put_u32(entry + 8, sizes[i]);
        for (uint32_t b = 0; b < sizes[i]; b++) {
            pack[offset + b] = (uint8_t)(b * 3u + i);
        }
        put_u32(entry + 12, dq_crc32(pack + offset, sizes[i]));
        put_u16(entry + 16, types[i]);
        put_u16(entry + 18, 3);
        offset += sizes[i];
    }
    return offset;
}

TEST_CASE(test_asset_pack) {
    static uint8_t pack[512];
    const size_t pack_size = build_pack(pack, sizeof pack);

    dq_asset_pack parsed;
    CHECK_EQ_INT(dq_asset_pack_open(&parsed, pack, pack_size), DQ_PACK_OK);
    CHECK_EQ_INT(parsed.entry_count, 3);
    CHECK_EQ_STR(parsed.build_id, "m1test");
    CHECK_EQ_INT(parsed.rom_sha1[0], 0xA0);

    dq_asset_entry entry;
    CHECK_EQ_INT(dq_asset_pack_find(&parsed, "mesh/hero.mesh", &entry), DQ_PACK_OK);
    CHECK_EQ_INT(entry.size, 5);
    CHECK_EQ_INT(entry.type, DQ_ASSET_MESH);
    const uint8_t *data = dq_asset_pack_data(&parsed, &entry);
    CHECK(data != NULL);
    CHECK_EQ_INT(data[0], 1);
    CHECK_EQ_INT(data[4], 13);
    CHECK(dq_asset_pack_verify_crc(&parsed, &entry));

    dq_asset_entry missing;
    CHECK_EQ_INT(dq_asset_pack_find(&parsed, "nope", &missing), DQ_PACK_ERR_ENTRY_RANGE);

    /* Structural rejections. */
    uint8_t copy[512];
    memcpy(copy, pack, pack_size);
    put_u32(copy, 0x12345678);
    CHECK_EQ_INT(dq_asset_pack_open(&parsed, copy, pack_size), DQ_PACK_ERR_MAGIC);

    memcpy(copy, pack, pack_size);
    put_u16(copy + 4, 99);
    CHECK_EQ_INT(dq_asset_pack_open(&parsed, copy, pack_size), DQ_PACK_ERR_VERSION);

    memcpy(copy, pack, pack_size);
    put_u32(copy + 12, 0x40);
    CHECK_EQ_INT(dq_asset_pack_open(&parsed, copy, pack_size), DQ_PACK_ERR_HEADER);

    memcpy(copy, pack, pack_size);
    put_u32(copy + 16, 0x41);
    CHECK_EQ_INT(dq_asset_pack_open(&parsed, copy, pack_size), DQ_PACK_ERR_DATA_OFFSET);

    CHECK_EQ_INT(dq_asset_pack_open(&parsed, pack, 20), DQ_PACK_ERR_TOO_SMALL);
#if SIZE_MAX > UINT32_MAX
    CHECK_EQ_INT(dq_asset_pack_open(&parsed, pack, (size_t)UINT32_MAX + 1u),
                 DQ_PACK_ERR_SIZE);
#endif

    /* Corrupt one payload byte: CRC must fail, bounds must still hold. */
    memcpy(copy, pack, pack_size);
    CHECK_EQ_INT(dq_asset_pack_open(&parsed, copy, pack_size), DQ_PACK_OK);
    CHECK_EQ_INT(dq_asset_pack_find(&parsed, "ui/atlas.bin", &entry), DQ_PACK_OK);
    copy[entry.offset] ^= 0xFF;
    CHECK(!dq_asset_pack_verify_crc(&parsed, &entry));

    /* An entry pointing outside the file is rejected. */
    memcpy(copy, pack, pack_size);
    put_u32(copy + DQ_PACK_HEADER_SIZE + 4, 0xFFFFFF00);
    CHECK_EQ_INT(dq_asset_pack_open(&parsed, copy, pack_size), DQ_PACK_OK);
    CHECK_EQ_INT(dq_asset_pack_entry(&parsed, 0, &entry), DQ_PACK_ERR_ENTRY_RANGE);
}

TEST_CASE(test_python_pack_fixture) {
#ifdef DQ_TEST_FIXTURE_DIR
    static uint8_t file[4096];
    const char *path = DQ_TEST_FIXTURE_DIR "/sample.dqx3";
    FILE *fp = fopen(path, "rb");
    CHECK(fp != NULL);
    if (!fp) {
        return;
    }
    const size_t read = fread(file, 1, sizeof file, fp);
    fclose(fp);
    CHECK(read > DQ_PACK_HEADER_SIZE);

    dq_asset_pack pack;
    CHECK_EQ_INT(dq_asset_pack_open(&pack, file, read), DQ_PACK_OK);
    CHECK_EQ_INT(pack.entry_count, 3);

    dq_asset_entry entry;
    CHECK_EQ_INT(dq_asset_pack_find(&pack, "textures/tiles.bin", &entry), DQ_PACK_OK);
    CHECK(dq_asset_pack_verify_crc(&pack, &entry));
    CHECK_EQ_INT(entry.type, DQ_ASSET_TEXTURE);
    CHECK_EQ_INT(entry.align_log2, 6);
    CHECK_EQ_INT(entry.size, 128);
    const uint8_t *payload = dq_asset_pack_data(&pack, &entry);
    CHECK(payload != NULL);
    for (unsigned i = 0; i < entry.size; i++) {
        CHECK_EQ_INT(payload[i], (uint8_t)(i & 0xFF));
    }
#else
    CHECK(1);
#endif
}

TEST_CASE(test_touch_mapping) {
    CHECK_EQ_INT(dq_input_touch_to_ds_x(0, 320), 0);
    CHECK_EQ_INT(dq_input_touch_to_ds_x(160, 320), 128);
    CHECK_EQ_INT(dq_input_touch_to_ds_x(319, 320), 255);
    CHECK_EQ_INT(dq_input_touch_to_ds_x(-5, 320), 0);
    CHECK_EQ_INT(dq_input_touch_to_ds_x(500, 320), 255);
    CHECK_EQ_INT(dq_input_touch_to_ds_y(120, 240), 96);
    CHECK_EQ_INT(dq_input_touch_to_ds_y(239, 240), 191);
    CHECK_EQ_INT(dq_input_touch_to_ds_x(100, 0), 0);
}

TEST_CASE(test_touch_calibration) {
    /* 3DSident on the owner's New 3DS XL: raw (005,005)-(314,234). */
    const dq_touch_calibration panel = {5, 314, 5, 234};
    CHECK_EQ_INT(dq_input_touch_to_ds_x_cal(5, &panel), 0);
    CHECK_EQ_INT(dq_input_touch_to_ds_x_cal(314, &panel), 255);
    CHECK_EQ_INT(dq_input_touch_to_ds_x_cal(160, &panel), 128);
    CHECK_EQ_INT(dq_input_touch_to_ds_x_cal(0, &panel), 0);
    CHECK_EQ_INT(dq_input_touch_to_ds_x_cal(319, &panel), 255);
    CHECK_EQ_INT(dq_input_touch_to_ds_y_cal(5, &panel), 0);
    CHECK_EQ_INT(dq_input_touch_to_ds_y_cal(234, &panel), 191);
    CHECK_EQ_INT(dq_input_touch_to_ds_y_cal(120, &panel), 96);
    CHECK_EQ_INT(dq_input_touch_to_ds_x_cal(5, NULL), 0);

    /* A degenerate range saturates instead of dividing by zero. */
    const dq_touch_calibration single = {10, 10, 10, 10};
    CHECK_EQ_INT(dq_input_touch_to_ds_x_cal(10, &single), 0);
    CHECK_EQ_INT(dq_input_touch_to_ds_y_cal(200, &single), 0);

    /* The full-panel constructor keeps the documented uniform mapping. */
    const dq_touch_calibration full = dq_touch_calibration_full(320, 240);
    CHECK_EQ_INT(full.x_min, 0);
    CHECK_EQ_INT(full.x_max, 319);
    CHECK_EQ_INT(full.y_min, 0);
    CHECK_EQ_INT(full.y_max, 239);
    CHECK_EQ_INT(dq_input_touch_to_ds_x_cal(160, &full), 128);
    CHECK_EQ_INT(dq_input_touch_to_ds_x_cal(319, &full), 255);
    CHECK_EQ_INT(dq_input_touch_to_ds_y_cal(239, &full), 191);
}

TEST_CASE(test_input_mapping_calibrated_touch) {
    dq_input_mapper mapper;
    dq_input_mapper_init(&mapper);
    const dq_touch_calibration panel = {5, 314, 5, 234};
    dq_input_mapper_set_touch_calibration(&mapper, &panel);

    dq_host_input host;
    memset(&host, 0, sizeof host);
    host.native_width = 320;
    host.native_height = 240;
    host.touch_down = true;
    host.touch_x = 160;
    host.touch_y = 120;

    dq_input_state state;
    dq_input_map(&mapper, &host, &state);
    CHECK(state.touch_down);
    CHECK_EQ_INT(state.touch_x, 128);
    CHECK_EQ_INT(state.touch_y, 96);
    CHECK(state.keys & DQ_KEY_TOUCH);
}

TEST_CASE(test_input_mapping) {
    dq_input_mapper mapper;
    dq_input_mapper_init(&mapper);
    dq_host_input host;
    memset(&host, 0, sizeof host);
    host.native_width = 320;
    host.native_height = 240;

    dq_input_state state;
    dq_input_map(&mapper, &host, &state);
    CHECK_EQ_INT(state.keys, 0);
    CHECK_EQ_INT(state.dir8, 0xFF);

    host.a = true;
    host.start = true;
    host.up = true;
    dq_input_map(&mapper, &host, &state);
    CHECK(state.keys & DQ_KEY_A);
    CHECK(state.keys & DQ_KEY_START);
    CHECK(state.keys & DQ_KEY_UP);
    CHECK(!(state.keys & DQ_KEY_DOWN));

    host.a = host.start = host.up = false;
    host.touch_down = true;
    host.touch_x = 160;
    host.touch_y = 120;
    dq_input_map(&mapper, &host, &state);
    CHECK(state.touch_down);
    CHECK_EQ_INT(state.touch_x, 128);
    CHECK_EQ_INT(state.touch_y, 96);
    CHECK(state.keys & DQ_KEY_TOUCH);

    host.touch_down = false;
    host.pad_x = 156;
    host.pad_y = 0;
    dq_input_map(&mapper, &host, &state);
    CHECK_EQ_INT(state.dir8, 0);
    CHECK(state.keys & DQ_KEY_RIGHT);
    CHECK_EQ_INT(state.analog_x, 127);

    host.pad_x = 120;
    host.pad_y = 120;
    dq_input_map(&mapper, &host, &state);
    CHECK_EQ_INT(state.dir8, 7);
    CHECK(state.keys & DQ_KEY_DOWN);
    CHECK(state.keys & DQ_KEY_RIGHT);

    host.pad_x = 0;
    host.pad_y = -156;
    dq_input_map(&mapper, &host, &state);
    CHECK_EQ_INT(state.dir8, 2);
    CHECK(state.keys & DQ_KEY_UP);

    /* Hysteresis: below the exit threshold the direction is released. */
    host.pad_x = 70; /* 45% -> still held */
    host.pad_y = 0;
    dq_input_map(&mapper, &host, &state);
    CHECK_EQ_INT(state.dir8, 0);
    host.pad_x = 40; /* 26% -> released */
    dq_input_map(&mapper, &host, &state);
    CHECK_EQ_INT(state.dir8, 0xFF);
    CHECK(!(state.keys & DQ_KEY_RIGHT));

    /* Inside the deadzone nothing is synthesised. */
    host.pad_x = 10;
    host.pad_y = 10;
    dq_input_map(&mapper, &host, &state);
    CHECK_EQ_INT(state.dir8, 0xFF);
    CHECK_EQ_INT(state.keys & (DQ_KEY_UP | DQ_KEY_DOWN | DQ_KEY_LEFT | DQ_KEY_RIGHT), 0);
}

TEST_CASE(test_report_writer) {
    char buffer[2048];
    dq_diag diag;
    dq_diag_init(&diag);
    dq_diag_event(&diag, DQ_DIAG_BOOT, 0, 0);

    dq_report report;
    memset(&report, 0, sizeof report);
    report.test_id = "unit";
    report.workload = "synthetic";
    report.result = "pass";
    report.frames = 120;
    report.sim_steps = 120;
    dq_timing_init(&report.timing, 16667);
    for (int i = 0; i < 120; i++) {
        dq_timing_add(&report.timing, 16000);
    }
    report.device.model = "new3ds";
    report.device.launch = "3dsx";
    report.device.is_new3ds = true;
    report.device.display_mode = "dual-native";
    report.device.app_mem_kb = 126976;
    report.audio.available = true;
    report.audio.channels = 2;
    report.audio.sample_rate = 32728;
    report.arena_capacity = 4096;
    report.arena_high_water = 1024;
    report.diag = &diag;

    CHECK(dq_report_write(buffer, sizeof buffer, &report));
    CHECK(strchr(buffer, '{') == buffer);
    CHECK(buffer[strlen(buffer) - 1] == '}');
    CHECK(strstr(buffer, "\"schema\":1") != NULL);
    CHECK(strstr(buffer, "\"p50_us\":16250") != NULL);
    CHECK(strstr(buffer, "\"frames\":120") != NULL);
    CHECK(strstr(buffer, "\"model\":\"new3ds\"") != NULL);
    CHECK(strstr(buffer, "\"events\":{\"boot\":1}") != NULL);

    char summary[128];
    dq_report_summary(summary, sizeof summary, &report);
    CHECK(strstr(summary, "pass") != NULL);
    CHECK(strstr(summary, "frames=120") != NULL);

    /* Too-small buffers must fail cleanly, not produce invalid JSON silently. */
    char small[32];
    CHECK(!dq_report_write(small, sizeof small, &report));
}

TEST_CASE(test_report_smoke) {
    char buffer[4096];
    dq_report report;
    memset(&report, 0, sizeof report);
    report.test_id = "unit";
    report.workload = "ctr016-start";
    report.result = "pass";
    report.device.model = "new3ds";
    report.device.launch = "3dsx";
    report.device.display_mode = "dual-native";

    /* A build without a linked bank must not gain the key: the M1 document
     * keeps its exact bytes. */
    CHECK(dq_report_write(buffer, sizeof buffer, &report));
    CHECK(strstr(buffer, "\"smoke\":{") == NULL);

    dq_smoke_result smoke;
    memset(&smoke, 0, sizeof smoke);
    smoke.state = "returned";
    smoke.entry = 0x0208D9E8u;
    smoke.budget = 200000u;
    smoke.insns = 46u;
    smoke.dispatches = 1u;
    smoke.pushes = 1u;
    smoke.returns = 1u;
    smoke.fault = 5u;
    smoke.fault_pc = 0xFFFF0000u;
    smoke.r0 = 0x30u;
    smoke.r13 = 0x022FFF00u;
    smoke.r14 = 0x30u;
    smoke.r15 = 0xFFFF0000u;
    smoke.cpsr = 0x200000D3u;
    smoke.mem_hash = 0xB2B50AD4u;
    report.smoke = &smoke;

    CHECK(dq_report_write(buffer, sizeof buffer, &report));
    CHECK(strstr(buffer, "\"smoke\":{") != NULL);
    CHECK(strstr(buffer, "\"state\":\"returned\"") != NULL);
    CHECK(strstr(buffer, "\"entry\":34134504") != NULL);
    CHECK(strstr(buffer, "\"budget\":200000") != NULL);
    CHECK(strstr(buffer, "\"insns\":46") != NULL);
    CHECK(strstr(buffer, "\"fault\":5") != NULL);
    CHECK(strstr(buffer, "\"fault_str\":\"stop\"") != NULL);
    CHECK(strstr(buffer, "\"fault_pc\":4294901760") != NULL);
    CHECK(strstr(buffer, "\"cpsr\":536871123") != NULL);
    CHECK(strstr(buffer, "\"mem_hash\":") != NULL);
    /* The object closes before the event counters, so the document stays
     * well-formed. */
    CHECK(strstr(buffer, "\"events\":{") != NULL);
}

/* CTR-245: the console report must name why the guest never started. The
 * 08bf2e0 run simply had no `guest`, `smoke` or `entry` section, so the file
 * could not say whether init, registration or reset refused. */
TEST_CASE(test_report_runtime_names_the_refusing_step) {
    char buffer[4096];
    dq_report report;
    memset(&report, 0, sizeof report);
    report.test_id = "unit";
    report.workload = "ctr016-start";
    report.result = "pass";
    report.device.model = "new3ds";
    report.device.launch = "cia";
    report.device.display_mode = "dual-native";

    dq_report_runtime runtime;
    memset(&runtime, 0, sizeof runtime);
    runtime.init = "ds-io";
    runtime.register_bank = "skipped";
    runtime.reset = "skipped";
    runtime.ready = false;
    runtime.banks = 0u;
    report.runtime = &runtime;

    CHECK(dq_report_write(buffer, sizeof buffer, &report));
    CHECK(strstr(buffer,
                 "\"runtime\":{\"init\":\"ds-io\",\"register_bank\":"
                 "\"skipped\",\"reset\":\"skipped\",\"ready\":false,"
                 "\"banks\":0}") != NULL);

    /* A document that never filled the object keeps the earlier bytes. */
    report.runtime = NULL;
    CHECK(dq_report_write(buffer, sizeof buffer, &report));
    CHECK(strstr(buffer, "\"runtime\"") == NULL);
}

/* CTR-248: the report must say whether a window is actually on the bus, since a
 * present image the bus refused used to be indistinguishable from one that was
 * never attached. */
TEST_CASE(test_report_rom_attach_outcome) {
    char buffer[4096];
    dq_report report;
    memset(&report, 0, sizeof report);
    report.test_id = "unit";
    report.workload = "ctr016-start";
    report.result = "pass";
    report.device.model = "new3ds";
    report.device.launch = "cia";
    report.device.display_mode = "dual-native";

    dq_report_rom card;
    memset(&card, 0, sizeof card);
    card.present = true;
    card.size = 0x1000u;
    card.reads = 2u;
    card.refused = 0u;
    card.attached = false;
    report.card = &card;

    CHECK(dq_report_write(buffer, sizeof buffer, &report));
    CHECK(strstr(buffer,
                 "\"card\":{\"present\":true,\"size\":4096,\"reads\":2,"
                 "\"refused\":0,\"attached\":false}") != NULL);

    card.attached = true;
    CHECK(dq_report_write(buffer, sizeof buffer, &report));
    CHECK(strstr(buffer, "\"attached\":true") != NULL);
}

void test_assets_all(void);
void test_assets_all(void) {
    test_rom_parse();
    test_asset_pack();
    test_python_pack_fixture();
    test_touch_mapping();
    test_touch_calibration();
    test_input_mapping();
    test_input_mapping_calibrated_touch();
    test_report_writer();
    test_report_smoke();
    test_report_runtime_names_the_refusing_step();
    test_report_rom_attach_outcome();
}
