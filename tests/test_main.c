#include "harness.h"

int dq_test_checks;
int dq_test_failures;

void test_core_all(void);
void test_assets_all(void);
void test_memory_all(void);
void test_ds_mmio_all(void);
void test_ds_vram_all(void);
void test_overlay_all(void);
void test_guest_interp_all(void);
void test_cp15_all(void);
void test_cp15_guest_all(void);
void test_overlay_table_all(void);
void test_lz_all(void);
void test_savestate_all(void);
void test_guest_cpu_all(void);
void test_cpu_abi_all(void);
void test_generated_runtime_all(void);
void test_game_runtime_all(void);
void test_itcm_bank_all(void);
void test_update_all(void);
void test_research_log_all(void);
void test_report_digest_all(void);
void test_rom_window_all(void);
void test_trace_all(void);
void test_guest_irq_all(void);
void test_ipc_all(void);
void test_guest_bios_all(void);
void test_anim_speed_all(void);
void test_spr_all(void);
void test_tex_upload_all(void);
void test_nsbmd_all(void);
void test_nsbmd_mesh_all(void);
void test_nsbtx_all(void);
void test_scene_all(void);
void test_mln_state_all(void);
void test_nsbmd_pairings_all(void);

int main(void) {
    test_core_all();
    test_assets_all();
    test_memory_all();
    test_ds_mmio_all();
    test_ds_vram_all();
    test_overlay_all();
    test_guest_interp_all();
    test_cp15_all();
    test_cp15_guest_all();
    test_overlay_table_all();
    test_lz_all();
    test_savestate_all();
    test_guest_cpu_all();
    test_cpu_abi_all();
    test_generated_runtime_all();
    test_game_runtime_all();
    test_itcm_bank_all();
    test_update_all();
    test_research_log_all();
    test_report_digest_all();
    test_rom_window_all();
    test_trace_all();
    test_guest_irq_all();
    test_ipc_all();
    test_guest_bios_all();
    test_anim_speed_all();
    test_spr_all();
    test_tex_upload_all();
    test_nsbmd_all();
    test_nsbmd_mesh_all();
    test_nsbtx_all();
    test_scene_all();
    test_mln_state_all();
    test_nsbmd_pairings_all();

    printf("%d checks, %d failures\n", dq_test_checks, dq_test_failures);
    return dq_test_failures == 0 ? 0 : 1;
}
