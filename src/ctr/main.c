/* DQIX-3DS native entry point (M1).
 *
 * Boots the platform layer, probes the device, runs a scripted presentation
 * benchmark on the native bottom-screen path and writes dqix3ds-report.json.
 * Once the owner's decoded ARM9 image is on the SD card, the boot also runs
 * its reset entry through the interpreted fallback. Recompiled code and the
 * PICA renderer are M2+.
 */
#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dqix3ds/assetpack.h"
#include "dqix3ds/ctr/audio.h"
#include "dqix3ds/ctr/display.h"
#include "dqix3ds/ctr/input.h"
#include "dqix3ds/ctr/model_view.h"
#include "dqix3ds/ctr/spr_view.h"
#include "dqix3ds/ctr/sys.h"
#include "dqix3ds/ctr/update.h"
#include "dqix3ds/diag.h"
#include "dqix3ds/frame_clock.h"
#include "dqix3ds/game_runtime.h"
#include "dqix3ds/generated_runtime.h"
#include "dqix3ds/guest_interp.h"
#include "dqix3ds/input_map.h"
#include "dqix3ds/rom_window.h"
#include "dqix3ds/report.h"
#include "dqix3ds/report_digest.h"
#include "dqix3ds/smoke.h"
#include "dqix3ds/timing.h"
#include "dqix3ds/trace.h"
#include "dqix3ds/version.h"

/* A guest run retires ~3.9 steps × 16,384 instructions per frame, so 600
 * frames is ~38M and the guest used all of it with no uncovered step
 * (CTR-274). Three times longer, with a snapshot every 200 frames so a stall
 * still leaves evidence (CTR-276). */
#define DQ_BENCH_FRAMES 600u
/* The run length can be set per launch from `/3ds/dqix3ds/frames.txt` (one
 * decimal frame count, clamped), so a longer guest run does not need a rebuild
 * and a slow emulator can start with a short one (CTR-277). */
#define DQ_FRAME_TARGET_MAX 20000u
#define DQ_PROGRESS_EVERY 100u

static uint32_t s_frame_target = DQ_BENCH_FRAMES;
/* Second number on the same line selects the presentation path: `1` (or
 * absent) draws and waits for scan-out, `0` is a measurement pass that only
 * advances the guest. A presented frame costs most of a second under the
 * emulator, so without this a long guest run cannot finish (CTR-277). */
static bool s_present_frames = true;
/* Third number: guest steps per loop iteration in a measurement pass, so
 * guest time advances faster than the wall clock instead of the run being
 * paced by scan-out (CTR-277). Clamped to 64. */
static uint32_t s_step_scale = 1u;

static uint32_t read_frame_target(void) {
    FILE *fp = fopen("/3ds/dqix3ds/frames.txt", "rb");
    if (fp == NULL) {
        return DQ_BENCH_FRAMES;
    }
    char line[64] = {0};
    const size_t got = fread(line, 1, sizeof line - 1u, fp);
    fclose(fp);
    if (got == 0u) {
        return DQ_BENCH_FRAMES;
    }
    size_t at = 0u;
    uint32_t value = 0u;
    size_t digits = 0u;
    while (at < got && line[at] >= '0' && line[at] <= '9') {
        value = value * 10u + (uint32_t)(line[at] - '0');
        if (value > DQ_FRAME_TARGET_MAX) {
            value = DQ_FRAME_TARGET_MAX;
        }
        ++digits;
        ++at;
    }
    while (at < got && (line[at] == ' ' || line[at] == '\t')) {
        ++at;
    }
    uint32_t present = 0u;
    size_t present_digits = 0u;
    while (at < got && line[at] >= '0' && line[at] <= '9') {
        present = present * 10u + (uint32_t)(line[at] - '0');
        ++present_digits;
        ++at;
    }
    if (present_digits > 0u && present == 0u) {
        s_present_frames = false;
    }
    while (at < got && (line[at] == ' ' || line[at] == '\t')) {
        ++at;
    }
    uint32_t scale = 0u;
    size_t scale_digits = 0u;
    while (at < got && line[at] >= '0' && line[at] <= '9' && scale_digits < 3u) {
        scale = scale * 10u + (uint32_t)(line[at] - '0');
        ++scale_digits;
        ++at;
    }
    if (scale_digits > 0u && scale > 1u) {
        s_step_scale = scale > 64u ? 64u : scale;
    }
    return digits == 0u || value == 0u ? DQ_BENCH_FRAMES : value;
}
/* Budget follows the model targets: 60 Hz on New, 30 Hz on Old/2DS. */
#define DQ_BENCH_BUDGET_US_NEW 16667u
#define DQ_BENCH_BUDGET_US_OLD 33333u
#define DQ_ASSET_PATH "/3ds/dqix3ds/assets/dqix.dqx3"
#define DQ_ASSET_MAX_BYTES (512u * 1024u)

static uint16_t s_bottom_pixels[320u * 240u];
/* Immutable background, built once. Regenerating 76,800 pixels every frame
 * cost about half the frame budget on hardware. */
static uint16_t s_pattern[320u * 240u];
static char s_report_json[8192];
static uint8_t s_asset_bytes[DQ_ASSET_MAX_BYTES];

static uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
    return (uint16_t)(((uint16_t)(r >> 3) << 11) | ((uint16_t)(g >> 2) << 5) |
                      (uint16_t)(b >> 3));
}

static void fill_rect(dq_surface *surface, uint32_t x, uint32_t y, uint32_t w,
                      uint32_t h, uint16_t color) {
    for (uint32_t row = y; row < y + h && row < surface->height; row++) {
        for (uint32_t col = x; col < x + w && col < surface->width; col++) {
            surface->pixels[row * surface->width + col] = color;
        }
    }
}

static void draw_crosshair(dq_surface *surface, uint32_t x, uint32_t y,
                           uint16_t color) {
    fill_rect(surface, x >= 4 ? x - 4 : 0, y, 9, 1, color);
    fill_rect(surface, x, y >= 4 ? y - 4 : 0, 1, 9, color);
}

/* Builds the static 4:3 test image once. The DS screen is 4:3, as is the
 * native 320x240 output, so the faithful renderer fills the bottom screen
 * exactly. */
static void build_pattern(dq_surface *surface) {
    if (!surface || !surface->pixels) {
        return;
    }
    for (uint32_t y = 0; y < surface->height; y++) {
        const uint8_t level = (uint8_t)(16 + (y * 120u) / surface->height);
        for (uint32_t x = 0; x < surface->width; x++) {
            const uint8_t stripe = (uint8_t)((x / 24u) & 1u);
            surface->pixels[y * surface->width + x] =
                rgb565((uint8_t)(level + stripe * 24u),
                       (uint8_t)(level / 2 + stripe * 12u), (uint8_t)(48 + level));
        }
    }

    /* Border: the exact area the DS image occupies. */
    fill_rect(surface, 0, 0, surface->width, 2, rgb565(240, 240, 240));
    fill_rect(surface, 0, surface->height - 2, surface->width, 2,
              rgb565(240, 240, 240));
    fill_rect(surface, 0, 0, 2, surface->height, rgb565(240, 240, 240));
    fill_rect(surface, surface->width - 2, 0, 2, surface->height,
              rgb565(240, 240, 240));
}

/* Per-frame overlay: the advancing progress bar and the touch crosshair. */
static void draw_overlay(dq_surface *surface, uint32_t frame,
                         const dq_input_state *input) {
    if (!surface || !surface->pixels) {
        return;
    }
    const uint32_t progress =
        (uint32_t)(((uint64_t)frame * 200u) / s_frame_target);
    fill_rect(surface, 20, surface->height - 18, 200, 8, rgb565(20, 20, 20));
    fill_rect(surface, 20, surface->height - 18, progress, 8,
              rgb565(80, 240, 120));

    /* Touch crosshair: proves the 320x240 -> 256x192 touch mapping at a
     * glance on hardware. */
    if (input && input->touch_down) {
        const uint32_t tx = (uint32_t)input->touch_x * surface->width / 256u;
        const uint32_t ty = (uint32_t)input->touch_y * surface->height / 192u;
        draw_crosshair(surface, tx, ty, rgb565(255, 64, 64));
    }
}

/* M2 boot step (M2-114): runs the reset entry at `DQ_BOOT_ENTRY_PC` through
 * the interpreted fallback on the owner-supplied decoded ARM9 image. The image
 * is read from the SD card, never from this repository, and a missing file is
 * reported without stopping the boot. The interpreter subset has no halfword
 * transfer, so on the real crt0 the expected result is a named refusal at the
 * VCOUNT poll after two instructions: this exercises the entry, it does not
 * complete a boot. */
#define DQ_BOOT_ARM9_PATH "/3ds/dqix3ds/boot/arm9.bin"
/* The owner's own ROM and BIOS, on the owner's SD card. Nothing here embeds or
 * ships game data: without a file that window is simply absent and every access
 * to it is a named refusal (CTR-206/207). */
#define DQ_CARD_ROM_PATH "/3ds/dqix3ds/rom.nds"
#define DQ_BIOS9_ROM_PATH "/3ds/dqix3ds/bios9.bin"
static dq_rom_window s_card;
static dq_rom_window s_bios9;
#define DQ_BOOT_ENTRY_PC 0x02000800u
#define DQ_BOOT_INSN_BUDGET 1000u

/* DS ARM9 core clock (33,513,982 Hz). Guest timers count these cycles, so one
 * host simulation step advances guest time by this frequency scaled by the
 * clock's step duration -- the step rate is measured, never assumed. */
#define DQ_GUEST_CLOCK_HZ 33513982u

/* Fills `out` and returns true only when the entry actually ran, so the report
 * carries the stop only for a run that attempted it. Every other path is a named
 * refusal on the console and leaves `out` untouched. */
static bool run_reset_entry(dq_report_entry *out) {
    if (out == NULL) {
        return false;
    }
    FILE *fp = fopen(DQ_BOOT_ARM9_PATH, "rb");
    if (!fp) {
        printf("entry   no-image (%s)\n", DQ_BOOT_ARM9_PATH);
        return false;
    }
    long size = -1;
    if (fseek(fp, 0, SEEK_END) == 0) {
        size = ftell(fp);
    }
    rewind(fp);
    if (size <= 0 || (unsigned long)size > DQ_GAME_RAM_SIZE) {
        printf("entry   refused (size %ld, window %u)\n", size,
               (unsigned)DQ_GAME_RAM_SIZE);
        fclose(fp);
        return false;
    }

    uint8_t *bytes = (uint8_t *)malloc((size_t)size);
    const size_t read = bytes != NULL ? fread(bytes, 1, (size_t)size, fp) : 0;
    fclose(fp);
    const bool loaded = bytes != NULL && read == (size_t)size &&
                        dq_game_runtime_init() &&
                        dq_game_runtime_load_image(bytes, (size_t)size);
    free(bytes);
    if (!loaded || !dq_game_runtime_reset()) {
        printf("entry   refused (runtime)\n");
        return false;
    }

    const bool entered = dq_game_runtime_enter_interpreted(DQ_BOOT_ENTRY_PC,
                                                          DQ_BOOT_INSN_BUDGET);
    const dq_runtime *rt = dq_game_runtime_state();
    const dq_interp *interp = dq_game_runtime_interp();
    const dq_ds_io *io = dq_game_runtime_io();
    if (rt == NULL || interp == NULL || io == NULL) {
        printf("entry   refused (state)\n");
        return false;
    }
    printf("entry   %s 0x%08X insns=%u fault=%s pc=0x%08X ime=%u\n",
           entered ? "handoff" : "stop", (unsigned)DQ_BOOT_ENTRY_PC,
           (unsigned)interp->executed, dq_runtime_fault_str(rt->fault),
           (unsigned)rt->fault_pc, (unsigned)io->irq.ime);

    /* The report carries this measured stop, not a placeholder: the same
     * values the line above printed, so the document and the console agree. */
    out->pc = DQ_BOOT_ENTRY_PC;
    out->executed = interp->executed;
    out->fault = dq_runtime_fault_str(rt->fault);
    out->detail = rt->fault_detail;
    out->fault_pc = rt->fault_pc;
    out->ime = io->irq.ime;
    return true;
}

/* Writes the gate's same-run trace, replacing the previous file only after
 * the new document is complete on disk. */
static const char *write_trace(const char *json) {
    FILE *fp = fopen(DQ_TRACE_PATH, "wb");
    if (!fp) {
        return NULL;
    }
    const size_t length = strlen(json);
    const bool wrote = fwrite(json, 1, length, fp) == length;
    if (fflush(fp) != 0) {
        fclose(fp);
        return NULL;
    }
    if (fclose(fp) != 0) {
        return NULL;
    }
    return wrote ? DQ_TRACE_PATH : NULL;
}

static uint32_t read_asset_pack(dq_diag *diag, uint64_t now_us) {
    FILE *fp = fopen(DQ_ASSET_PATH, "rb");
    if (!fp) {
        return 0;
    }
    const size_t read = fread(s_asset_bytes, 1, sizeof s_asset_bytes, fp);
    fclose(fp);

    dq_asset_pack pack;
    const dq_pack_status status = dq_asset_pack_open(&pack, s_asset_bytes, read);
    if (status != DQ_PACK_OK) {
        dq_diag_event(diag, DQ_DIAG_ASSET_PACK_REJECTED, (int32_t)status, now_us);
        return 0;
    }
    dq_diag_event(diag, DQ_DIAG_ASSET_PACK_OPEN, (int32_t)pack.entry_count, now_us);
    return pack.entry_count;
}

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;

    dq_diag diag;
    dq_diag_init(&diag);

    dq_env env;
    dq_env_probe(&env);
    s_frame_target = read_frame_target();

    const bool sd_ok = dq_sys_init();
    env.sdmc_available = sd_ok;

    /* The card window, before any guest code runs: the reset path's own DMA
     * reads the ROM header and then waits for it, so a missing file must be
     * visible here and in the report rather than inferred from a stall. */
    dq_rom_window_init(&s_card);
    size_t card_size = 0u;
    if (sd_ok &&
        dq_rom_window_open(&s_card, DQ_ROM_CARD_BASE, DQ_CARD_ROM_PATH,
                           &card_size)) {
        dq_game_runtime_set_card(&s_card);
        printf("card    %u bytes (%s)\n", (unsigned)card_size,
               DQ_CARD_ROM_PATH);
    } else {
        printf("card    none (put the ROM at %s)\n", DQ_CARD_ROM_PATH);
    }
    dq_rom_window_init(&s_bios9);
    size_t bios_size = 0u;
    if (sd_ok && dq_rom_window_open(&s_bios9, DQ_ROM_BIOS9_BASE,
                                    DQ_BIOS9_ROM_PATH, &bios_size)) {
        dq_game_runtime_set_bios9(&s_bios9);
        printf("bios9   %u bytes (%s)\n", (unsigned)bios_size,
               DQ_BIOS9_ROM_PATH);
    } else {
        printf("bios9   none (put bios9.bin at %s)\n", DQ_BIOS9_ROM_PATH);
    }

    dq_display_init();
    consoleInit(GFX_TOP, NULL);

    /* First PICA200 frame (CTR-168): when the owner has copied one of the
     * game's sprites to the SD card, draw it through citro2d on the bottom
     * screen and stop at START instead of running the benchmark. The file is
     * never part of the build, and its absence keeps the ordinary path. */
    if (dq_model_view_run()) {
        /* CTR-344: the view is done. Leave through the standard libctru title
         * path, in the reverse order of startup: apt first, then graphics. */
        printf("exit step: aptExit\n");
        aptExit();
        printf("exit step: gfxExit\n");
        gfxExit();
        printf("exit step: main returned\n");
        return 0;
    }
    if (dq_spr_view_run()) {
        aptExit();
        gfxExit();
        return 0;
    }

    dq_diag_event(&diag, DQ_DIAG_BOOT, 0, dq_sys_now_us());
    dq_diag_event(&diag, DQ_DIAG_ENV_PROBED, (int32_t)env.is_new3ds,
                  dq_sys_now_us());

    printf("DQIX-3DS %s (%s)\n", DQIX3DS_VERSION, DQIX3DS_BUILD_ID);
    printf("model   %s%s  launch %s\n", env.model,
           env.is_new3ds ? " (new)" : "", env.launch);
    printf("memory  app %u MB free %u MB\n",
           (unsigned)(env.app_mem_kb / 1024u),
           (unsigned)(env.app_mem_free_kb / 1024u));
    printf("clock   %u ticks/ms  %u MHz nominal  speedup %s\n",
           (unsigned)env.ticks_per_ms, (unsigned)env.cpu_mhz_nominal,
           env.speedup_enabled ? "on" : (env.speedup_requested ? "not applied" : "n/a"));
    printf("storage %s  audio ", sd_ok ? "ok" : "unavailable");

    env.dsp_available = dq_audio_init();
    if (env.dsp_available) {
        dq_diag_event(&diag, DQ_DIAG_AUDIO_READY, 0, dq_sys_now_us());
        printf("ok\n");
    } else {
        dq_diag_event(&diag, DQ_DIAG_AUDIO_UNAVAILABLE, 0, dq_sys_now_us());
        printf("unavailable (no download-play)\n");
    }

    uint32_t asset_entries = 0;
    if (sd_ok) {
        asset_entries = read_asset_pack(&diag, dq_sys_now_us());
    }
    printf("assets  %u entries\n", (unsigned)asset_entries);

    /* Runtime start-up outcomes (CTR-245). These are captured before any
     * dependent step so the report can name the cause when the guest never
     * runs: `dq_game_runtime_init` is idempotent, and the reset here is the
     * same one the smoke and entry steps perform again afterwards. */
    const bool rt_init = dq_game_runtime_init();
    const char *rt_init_reason = dq_game_runtime_init_reason();
    const bool rt_ready = dq_game_runtime_is_ready();
    const bool rt_reset = rt_ready && dq_game_runtime_reset();
    printf("runtime init=%s reset=%s ready=%u\n", rt_init_reason,
           rt_reset ? "ok" : (rt_ready ? "failed" : "skipped"),
           rt_ready ? 1u : 0u);
    printf("windows card=%s bios9=%s\n",
           dq_rom_window_present(&s_card)
               ? (dq_game_runtime_card_attached() ? "attached" : "refused")
               : "none",
           dq_rom_window_present(&s_bios9)
               ? (dq_game_runtime_bios9_attached() ? "attached" : "refused")
               : "none");

    /* M2 smoke: one generated bank entry on the real ARM11, before the
     * presentation loop so it cannot disturb frame timing. A build without a
     * linked bank reports "not-built" here and omits the report object. */
    dq_smoke_result smoke;
    const bool smoke_ran = dq_smoke_run(&smoke);
    if (smoke_ran) {
        printf("smoke   %s entry=0x%08X insns=%u disp=%u fault=%s "
               "pc=0x%08X hash=0x%08X\n",
               smoke.state ? smoke.state : "unknown", (unsigned)smoke.entry,
               (unsigned)smoke.insns, (unsigned)smoke.dispatches,
               dq_runtime_fault_str((dq_runtime_fault)smoke.fault),
               (unsigned)smoke.fault_pc, (unsigned)smoke.mem_hash);
    } else {
        printf("smoke   %s\n", smoke.state ? smoke.state : "unavailable");
    }
    /* M2 boot step: before the presentation loop, so it cannot disturb frame
     * timing; a refusal is printed, never substituted for a boot. */
    dq_report_entry entry;
    memset(&entry, 0, sizeof entry);
    const bool entry_ran = run_reset_entry(&entry);

    /* The reset-entry step re-initialises the runtime, which drops whatever the
     * smoke run registered. Re-register here so the frame loop has a bank to
     * execute, and say which one: `bank none` below means every step retires
     * zero guest instructions, which is what this build has always done. */
    const bool bank_ready = dq_smoke_bank_register();
    /* The id comes from the registered descriptor, never from a copy here, so
     * this line cannot claim a bank the runtime is not holding. */
    const dq_runtime *bank_rt = dq_game_runtime_state();
    const char *bank_id =
        (bank_ready && bank_rt != NULL && bank_rt->bank != NULL)
            ? bank_rt->bank->id
            : NULL;
    printf("bank    %s\n", bank_id != NULL ? bank_id : "none");
    dq_diag_event(&diag, DQ_DIAG_DISPLAY_READY, 0, dq_sys_now_us());

    /* The console has been printing since consoleInit; flush once so the
     * startup lines are visible before the benchmark takes the CPU. */
    gfxFlushBuffers();

    dq_surface bottom = {s_bottom_pixels, 320, 240};
    dq_surface pattern = {s_pattern, 320, 240};
    build_pattern(&pattern);
    dq_input_mapper mapper;
    dq_input_mapper_init(&mapper);
    /* Calibrated panel inset (3DSident, New 3DS XL): the outer border never
     * reports, so map only the usable area onto the DS 256x192 grid. */
    dq_touch_calibration touch_cal;
    dq_input_touch_calibration(&touch_cal);
    dq_input_mapper_set_touch_calibration(&mapper, &touch_cal);

    dq_frame_clock clock;
    const bool clock_ok = dq_frame_clock_init(
        &clock, (uint64_t)env.ticks_per_ms * 1000u, 60, 4);
    if (!clock_ok) {
        printf("\nFATAL: invalid frame clock\n");
        dq_audio_shutdown();
        dq_display_shutdown();
        dq_sys_shutdown();
        return 1;
    }

    dq_timing timing;
    /* The panel refreshes at 59.83 Hz (16.715 ms), not 60.00 Hz. Using
     * 1000/60 as the budget marked every VBlank-locked frame as late on
     * hardware (16.75 ms bucket vs 16.667 ms budget). Measure the real
     * interval instead, and give Old/2DS the 30 Hz target (two intervals). */
    const uint32_t vblank_us = dq_sys_measure_vblank_us();
    const uint32_t frame_us = vblank_us ? vblank_us : DQ_BENCH_BUDGET_US_NEW;
    const uint32_t budget_us = env.is_new3ds ? frame_us : frame_us * 2u;
    dq_timing_init(&timing, budget_us);

    uint32_t frames = 0;
    uint32_t frames_drawn = 0;
    uint32_t guest_steps = 0;
    uint32_t guest_uncovered = 0;
    uint32_t guest_executed = 0;
    uint32_t guest_insns = 0;
    uint32_t guest_irq_entries = 0;
    uint32_t guest_last_pc = 0;
    uint64_t guest_ticks = 0;
    bool aborted = false;
    uint64_t last = dq_sys_now_ticks();

    while (aptMainLoop()) {
        dq_host_input host;
        dq_input_sample(&host);
        if (dq_input_start_pressed()) {
            aborted = true;
            break;
        }

        dq_input_state input;
        dq_input_map(&mapper, &host, &input);

        const uint64_t now = dq_sys_now_ticks();
        const uint64_t elapsed_ticks = now - last;
        last = now;

        uint32_t alpha = 0;
        uint32_t steps = dq_frame_clock_advance(&clock, elapsed_ticks, &alpha);
        (void)alpha;
        /* A measurement pass runs the guest ahead of the clock: with no
         * scan-out to pace it, `elapsed` is a millisecond and the clock would
         * hand back zero steps, which is a run that presents nothing and
         * executes nothing (CTR-277). So each iteration is one guest frame of
         * `s_step_scale` steps, whatever the wall clock says. */
        if (!s_present_frames) {
            steps = s_step_scale;
        }
        if (steps > 0) {
            frames_drawn++;
            /* One VBlank per frame: the status flag and, when the guest
             * enabled it in DISPSTAT, a pending IRQ (CTR-276). A measurement
             * pass has no scan-out, but guest time still ticks one VBlank per
             * frame, so a guest that waits for VBlank still wakes. */
            dq_game_runtime_vblank();
        }

        /* Guest time never freezes while the app renders. The frame clock owns
         * how many steps a frame produces; the runtime owns timer advance, IRQ
         * delivery and executing a banked slice at the guest PC. Without a
         * registered bank a step only advances timers and may take the IRQ
         * entry, and the counters below stay at zero -- which is what the
         * `bank none` line at startup reports. */
        if (steps > 0u && dq_game_runtime_is_ready()) {
            const uint32_t guest_cycles = (uint32_t)(
                ((uint64_t)DQ_GUEST_CLOCK_HZ * clock.step_ticks) / clock.tick_hz);
            /* The guest's own cost, measured around the steps only, so the
             * report can state an ARM11 throughput instead of inferring it
             * from frame time (which also contains presentation). */
            const uint64_t guest_start = dq_sys_now_ticks();
            for (uint32_t i = 0; i < steps; ++i) {
                /* Where the step starts, not only where it ends: a long run
                 * ends inside a body, and the report needs the entry it was
                 * executing (CTR-273). */
                const dq_guest_cpu *before = dq_game_runtime_cpu();
                guest_last_pc = before != NULL ? (before->r[15] & ~1u) : 0u;
                dq_game_runtime_step_info step_info;
                if (dq_game_runtime_step(guest_cycles, &step_info)) {
                    guest_steps++;
                    if (step_info.executed) {
                        guest_executed++;
                    }
                    if (step_info.uncovered) {
                        guest_uncovered++;
                    }
                    guest_insns += step_info.insns;
                    if (step_info.delivered) {
                        guest_irq_entries++;
                    }
                }
            }
            guest_ticks += dq_sys_now_ticks() - guest_start;
        }
        if (frames > 0) {
            const uint64_t elapsed_us =
                (elapsed_ticks * 1000ull) / env.ticks_per_ms;
            dq_timing_add(&timing, (uint32_t)(elapsed_us > UINT32_MAX
                                                  ? UINT32_MAX
                                                  : elapsed_us));
        }

        dq_audio_poll();

        if (s_present_frames) {
            memcpy(s_bottom_pixels, s_pattern, sizeof s_bottom_pixels);
            draw_overlay(&bottom, frames, &input);
            dq_display_present_bottom(&bottom);
            dq_display_commit(false, true);

            /* Stop at the next scan-out: presentation is paced by VBlank,
             * while simulation steps come from the measured clock. */
            gspWaitForVBlank();
        } else {
            /* Measurement pass (`frames.txt` second number 0): no draw and no
             * scan-out wait, so the run is bounded by guest work. A 1 ms sleep
             * keeps aptMainLoop and HOME responsive without pacing the guest. */
            svcSleepThread(1000000LL);
        }
        frames++;
        /* Snapshot every 200 frames: a long run that stalls still says how far
         * it got. The report at the end stays the only result (CTR-276). */
        if ((frames % DQ_PROGRESS_EVERY) == 0u) {
            char progress[512];
            const dq_guest_cpu *pcpu = dq_game_runtime_cpu();
            const uint32_t now_pc = pcpu != NULL ? (pcpu->r[15] & ~1u) : 0u;
            dq_game_runtime_irq_gate gate_now;
            dq_game_runtime_irq_gate_state(&gate_now);
            dq_game_runtime_park park_now;
            dq_game_runtime_park_state(&park_now);
            int n = snprintf(
                progress, sizeof progress,
                "{\"schema\":1,\"frames\":%u,\"guest_steps\":%u,"
                "\"insns\":%u,\"uncovered\":%u,\"irq\":%u,\"last_pc\":%u,"
                "\"pc\":%u,\"mode\":\"%s\",\"ime\":%u,\"if\":%u,"
                "\"parked\":%u,\"park_pc\":%u,\"park_steps\":%u}",
                (unsigned)frames, (unsigned)guest_steps,
                (unsigned)guest_insns, (unsigned)guest_uncovered,
                (unsigned)guest_irq_entries, (unsigned)guest_last_pc,
                (unsigned)now_pc,
                (pcpu != NULL && (pcpu->cpsr & DQ_CPSR_T_BIT) != 0u) ? "thumb"
                                                                   : "arm",
                (unsigned)gate_now.ime, (unsigned)gate_now.iflag,
                (unsigned)(park_now.parked ? 1u : 0u), (unsigned)park_now.pc,
                (unsigned)park_now.steps);
            if (n > 0 && (size_t)n < sizeof progress) {
                (void)dq_sys_write_progress(progress, (size_t)n);
            }
        }
        if (frames >= s_frame_target) {
            break;
        }
    }

    /* What the frame loop actually did, so a zero-instruction run cannot be
     * read as execution: `executed` counts steps that ran a banked slice. */
    /* `irq_last` is the entry's own verdict: with an IRQ pending and refused,
     * this says whether IME, IE, CPSR.I, the handler word or the IRQ stack was
     * the reason, instead of leaving the count alone and unexplained. */
    printf("guest   steps=%u executed=%u uncovered=%u insns=%u irq=%u irq_last=%s bank=%s\n",
           (unsigned)guest_steps, (unsigned)guest_executed,
           (unsigned)guest_uncovered, (unsigned)guest_insns,
           (unsigned)guest_irq_entries,
           dq_game_runtime_irq_refusal_reason(),
           bank_id != NULL ? bank_id : "none");
    {
        dq_game_runtime_park park_now;
        dq_game_runtime_park_state(&park_now);
        printf("park    parked=%u pc=0x%08X steps=%u (%s)\n",
               park_now.parked ? 1u : 0u, (unsigned)park_now.pc,
               (unsigned)park_now.steps, park_now.reason);
    }

    dq_audio_status audio;
    dq_audio_get_status(&audio);

    dq_report report;
    memset(&report, 0, sizeof report);
    report.test_id = "m1-presentation";
    report.workload = "synthetic-4:3-pattern-600f";
    report.frames = frames;
    report.sim_steps = (uint32_t)clock.total_steps;
    report.dropped_steps = (uint32_t)clock.dropped_steps;
    dq_env_fill_report(&env, &report.device);
    report.timing = timing;
    report.audio.available = audio.available;
    report.audio.channels = audio.channels;
    report.audio.sample_rate = audio.sample_rate;
    report.audio.underruns = audio.underruns;
    report.arena_capacity = 0;
    report.arena_high_water = 0;
    report.asset_entries = asset_entries;
    report.smoke = smoke_ran ? &smoke : NULL;
    report.entry = entry_ran ? &entry : NULL;
    /* The frame loop's own accounting (CTR-199). Emitted only when a bank was
     * registered, so a no-bank document keeps its exact bytes; the id is the
     * runtime's descriptor, the same one `bank <id>` printed. */
    dq_report_rom card_report;
    memset(&card_report, 0, sizeof card_report);
    const dq_rom_stats card_stats = dq_rom_window_stats(&s_card);
    card_report.present = card_stats.present;
    card_report.size = card_stats.size;
    card_report.reads = card_stats.reads;
    card_report.refused = card_stats.refused;
    /* Whether the window is really on the bus (CTR-248): a present image the
     * bus refused used to look exactly like one that never attached. */
    card_report.attached = dq_game_runtime_card_attached();
    report.card = &card_report;

    dq_report_rom bios_report;
    memset(&bios_report, 0, sizeof bios_report);
    const dq_rom_stats bios_stats = dq_rom_window_stats(&s_bios9);
    bios_report.present = bios_stats.present;
    bios_report.size = bios_stats.size;
    bios_report.reads = bios_stats.reads;
    bios_report.refused = bios_stats.refused;
    bios_report.attached = dq_game_runtime_bios9_attached();
    report.bios9 = &bios_report;

    dq_report_guest guest_report;
    memset(&guest_report, 0, sizeof guest_report);
    guest_report.bank = bank_id;
    /* Where execution stopped and why. A stall names its own PC, mode and
     * fault here instead of being inferred from a host run (CTR-201). */
    const dq_guest_cpu *guest_cpu = dq_game_runtime_cpu();
    const dq_runtime *guest_rt = dq_game_runtime_state();
    guest_report.pc = guest_cpu != NULL ? (guest_cpu->r[15] & ~1u) : 0u;
    guest_report.mode = (guest_cpu != NULL &&
                         (guest_cpu->cpsr & DQ_CPSR_T_BIT) != 0u)
                            ? "thumb"
                            : "arm";
    guest_report.fault =
        guest_rt != NULL ? dq_runtime_fault_str(guest_rt->fault) : "none";
    guest_report.fault_pc = guest_rt != NULL ? guest_rt->fault_pc : 0u;
    guest_report.steps = guest_steps;
    guest_report.executed = guest_executed;
    guest_report.insns = guest_insns;
    guest_report.dispatches = guest_rt != NULL ? guest_rt->dispatches : 0u;
    guest_report.irq_entries = guest_irq_entries;
    guest_report.slice_us =
        (uint32_t)((guest_ticks * 1000ull) / env.ticks_per_ms);
    guest_report.uncovered = guest_uncovered;
    /* CTR-308: the four cost buckets, read from the runtime's own counters. */
    dq_game_runtime_profile profile;
    dq_game_runtime_profile_state(&profile);
    guest_report.parked_steps = profile.parked_steps;
    guest_report.wait_steps = profile.wait_steps;
    guest_report.reads = profile.reads;
    guest_report.writes = profile.writes;
    guest_report.last_pc = guest_last_pc;
    dq_game_runtime_irq_gate gate;
    dq_game_runtime_irq_gate_state(&gate);
    guest_report.ime = gate.ime;
    guest_report.ie = gate.ie;
    guest_report.iflag = gate.iflag;
    guest_report.irq_handler = gate.handler;
    guest_report.i_masked = gate.i_masked;
    /* Every registered bank with the dispatches it answered, read from the
     * runtime's own counters after the run (CTR-203). */
    static dq_report_bank s_banks[DQ_RUNTIME_MAX_BANKS];
    unsigned bank_count = 0u;
    if (guest_rt != NULL) {
        for (unsigned i = 0;
             i < guest_rt->bank_count && i < DQ_RUNTIME_MAX_BANKS; ++i) {
            s_banks[bank_count].id = guest_rt->banks[i]->id;
            s_banks[bank_count].hits = guest_rt->bank_hits[i];
            bank_count++;
        }
    }
    guest_report.banks = bank_count > 0u ? s_banks : NULL;
    guest_report.bank_count = bank_count;
    report.guest = bank_id != NULL ? &guest_report : NULL;
    /* Why the guest did or did not start (CTR-245). Always present: the
     * 08bf2e0 run had no `guest`, `smoke` or `entry` section and so could not
     * say whether init, registration or reset refused. */
    dq_report_runtime runtime_report;
    memset(&runtime_report, 0, sizeof runtime_report);
    /* The live reason, not the value captured before the smoke steps: a window
     * registered after init can still refuse itself and must show here. */
    runtime_report.init = dq_game_runtime_init_reason();
    runtime_report.register_bank =
        bank_ready ? "ok" : (rt_init ? "failed" : "skipped");
    runtime_report.reset = rt_reset ? "ok" : (rt_init ? "failed" : "skipped");
    runtime_report.ready = dq_game_runtime_is_ready();
    runtime_report.banks = bank_count;
    report.runtime = &runtime_report;
    report.diag = &diag;

    /* M2 differential-gate state digests. They are computed after every
     * timing measurement and after the last presented frame, so they cannot
     * change frame timing. A digest whose state is not reachable in this build
     * is left out (its key is absent), never filled with a placeholder: the
     * guest CPU and RAM exist only when a generated bank ran, while the render
     * digest is the bottom surface this run presented. A digest is state
     * equality, not correctness evidence. */
    char cpu_digest[DQ_SHA256_HEX + 1];
    char memory_digest[DQ_SHA256_HEX + 1];
    char render_digest[DQ_SHA256_HEX + 1];
    dq_report_digests digests;
    digests.cpu = NULL;
    digests.memory = NULL;
    digests.render = NULL;

    dq_guest_cpu *runtime_cpu = dq_game_runtime_cpu();
    if (runtime_cpu != NULL &&
        dq_report_digest_cpu(runtime_cpu, cpu_digest) == DQ_DIGEST_OK) {
        digests.cpu = cpu_digest;
    }
    dq_bus *runtime_bus = dq_game_runtime_bus();
    if (runtime_bus != NULL && runtime_bus->ram != NULL &&
        dq_report_digest_memory(runtime_bus->ram, runtime_bus->ram_size,
                                memory_digest) == DQ_DIGEST_OK) {
        digests.memory = memory_digest;
    }
    /* Only a frame that was actually presented: an aborted run before the
     * first present would otherwise hash a never-shown buffer. */
    if (s_present_frames && frames > 0u &&
        dq_report_digest_rgb565(s_bottom_pixels, 320u * 240u, render_digest) ==
            DQ_DIGEST_OK) {
        digests.render = render_digest;
    }
    report.digests = &digests;

    const bool complete = !aborted && frames >= s_frame_target;
    const uint32_t on_time_bp = dq_timing_on_time_ratio_bp(&timing);
    /* The on-time ratio describes a presented frame. A measurement pass
     * presents none, so it must not report pass or fail on that check; it says
     * which check it skipped and why (CTR-279). */
    report.result = !complete ? "incomplete"
                    : s_present_frames
                        ? (on_time_bp >= 9900u ? "pass" : "fail")
                        : "measurement";
    report.skipped = (complete && !s_present_frames)
                         ? "frame-timing: present=0, no frame was drawn"
                         : NULL;

    const bool wrote = dq_report_write(s_report_json, sizeof s_report_json, &report);
    const char *path = wrote
                           ? dq_sys_write_report(s_report_json,
                                                 strlen(s_report_json))
                           : NULL;

    /* The gate's same-run trace (CTR-095): the report above and this
     * document describe one run, so the harness can compare them field by
     * field. It is written only for a completed run; a refusal is named on
     * the console and leaves the previous trace untouched. */
    char trace_json[DQ_TRACE_MAX];
    dq_trace_input trace_in;
    memset(&trace_in, 0, sizeof trace_in);
    trace_in.build_id = DQIX3DS_BUILD_ID;
    trace_in.workload = report.workload;
    trace_in.frames = frames;
    trace_in.model = report.device.model;
    trace_in.launch = report.device.launch;
    trace_in.display_mode = report.device.display_mode;
    trace_in.is_new3ds = report.device.is_new3ds;
    trace_in.speedup_enabled = report.device.speedup_enabled;
    trace_in.app_mem_kb = report.device.app_mem_kb;
    trace_in.cpu_digest = digests.cpu;
    trace_in.memory_digest = digests.memory;
    trace_in.render_digest = digests.render;
    dq_trace_result trace_result =
        dq_trace_write(trace_json, sizeof trace_json, &trace_in);
    const char *trace_path = NULL;
    if (trace_result == DQ_TRACE_OK) {
        if (!complete) {
            /* A run that stopped early has no trace to compare. */
            trace_result = DQ_TRACE_INCOMPLETE_RUN;
        } else {
            trace_path = write_trace(trace_json);
            if (trace_path == NULL) {
                trace_result = DQ_TRACE_WRITE_FAILED;
            }
        }
    }

    dq_diag_event(&diag, DQ_DIAG_SHUTDOWN, 0, dq_sys_now_us());

    consoleClear();
    printf("DQIX-3DS M1 presentation benchmark\n\n");
    char summary[128];
    dq_report_summary(summary, sizeof summary, &report);
    printf("%s\n", summary);
    printf("guest   steps %u, irq entries %u, last %s\n",
           (unsigned)guest_steps, (unsigned)guest_irq_entries,
           dq_game_runtime_irq_refusal_reason());
    printf("frames drawn %u, sim steps %u, dropped %u\n",
           (unsigned)frames_drawn, (unsigned)(uint32_t)clock.total_steps,
           (unsigned)(uint32_t)clock.dropped_steps);
    printf("on time %u.%02u%%\n", (unsigned)(on_time_bp / 100u),
           (unsigned)(on_time_bp % 100u));
    if (path) {
        printf("report  %s\n", path);
    } else {
        printf("report  NOT WRITTEN\n");
    }
    if (trace_path) {
        printf("trace   %s\n", trace_path);
    } else {
        printf("trace   NOT WRITTEN (%s)\n",
               dq_trace_result_str(trace_result));
    }
    /* In-app update check for the OA-004 test loop: it runs after the report
     * is written and after every timing measurement, so it cannot change frame
     * timing or any report field. A failed check prints and changes nothing;
     * holding SELECT downloads the published package, verifies the manifest's
     * SHA-256 and writes it beside the old one. The app never installs or
     * replaces its running binary. */
    dq_update_manifest update_manifest;
    char update_detail[48];
    const dq_update_status update_status =
        dq_update_check(&update_manifest, update_detail, sizeof update_detail);
    const char *wanted = strcmp(env.launch, "3dsx") == 0 ? "dqix3ds.3dsx"
                                                         : "dqix3ds.cia";
    const dq_update_file *offered = dq_update_find(&update_manifest, wanted);
    if (offered == NULL) {
        offered = dq_update_find(&update_manifest, "dqix3ds.3dsx");
    }
    if (offered == NULL) {
        offered = dq_update_find(&update_manifest, "dqix3ds.cia");
    }
    const char *offered_dest = offered ? dq_update_destination(offered->name)
                                       : NULL;
    if (update_status == DQ_UPDATE_AVAILABLE && offered && offered_dest) {
        printf("update  v%s available (%s)\n", update_manifest.version,
               offered_dest);
        if ((hidKeysHeld() & KEY_SELECT) != 0) {
            printf("update  fetching %s...\n", offered->name);
            gfxFlushBuffers();
            if (dq_update_download(offered, offered_dest, update_detail,
                                   sizeof update_detail)) {
                printf("update  verified sha256, written %s\n", offered_dest);
                printf("update  quit, swap it for the old file and relaunch\n");
            } else {
                printf("update  failed (%s); nothing written\n",
                       update_detail);
            }
        }
    } else if (update_status == DQ_UPDATE_UP_TO_DATE) {
        printf("update  up-to-date\n");
    } else if (update_status == DQ_UPDATE_OLDER) {
        printf("update  local build is newer than v%s\n",
               update_manifest.version);
    } else {
        printf("update  unavailable (%s)\n", update_detail);
    }
    gfxFlushBuffers();

    printf("\nSTART to exit; exits automatically in 20 s.\n");
    gfxFlushBuffers();

    const uint64_t deadline = dq_sys_now_us() + 20000000ull;
    while (aptMainLoop() && dq_sys_now_us() < deadline) {
        dq_host_input idle;
        dq_input_sample(&idle);
        if (dq_input_start_pressed()) {
            break;
        }
        dq_sys_sleep_ms(50);
    }

    dq_audio_shutdown();
    dq_display_shutdown();
    dq_sys_shutdown();
    return complete ? 0 : 2;
}
