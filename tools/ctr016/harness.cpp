// CTR-016 block-bank harness. Every generated transfer that reaches the
// runtime is resolved through the emitted NdsDispatchEntry table. The bank's
// own direct C calls stay direct; no function address is hard-coded here.
#include "runtime_arm.h"
#include "dqix3ds/ds_mmio.h"
#include "dqix3ds/guest_bios.h"
#include "dqix3ds/guest_irq.h"

extern "C" {
#include "dqix3ds/crc32.h"
#include "dqix3ds/mln_state.h"
}
#include "dqix3ds/ipc.h"
#include "dqix3ds/cp15_guest.h"
#include "dqix3ds/ds_vram.h"
#include "dqix3ds/nds_math.h"
#include "arm_decode.h"
#include "thumb_decode.h"
#include "interpreter.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

extern "C" const NdsDispatchEntry g_dispatch_arm9_block[];
extern "C" const unsigned g_dispatch_arm9_block_len;
// The ITCM bank is linked only when the gate passes its generated objects
// (and defines CTR016_ITCM_BANK), so every other bank's build is unchanged.
#ifdef CTR016_ITCM_BANK
extern "C" const NdsDispatchEntry g_dispatch_arm9_itcm[];
extern "C" const unsigned g_dispatch_arm9_itcm_len;
#endif
extern "C" void runtime_dispatch_miss(uint32_t pc);

namespace {

constexpr uint32_t kMainBase = 0x02000000u;
constexpr uint32_t kMainSize = 0x01000000u;
constexpr uint32_t kList = 0x02100000u;
constexpr uint32_t kRecords = 0x02100100u;
constexpr uint32_t kStack = 0x022FFF00u;
constexpr uint32_t kStart = 0x0208D9E8u;
// A bank whose entry is not kStart (the reset path) passes --start. --stop
// bounds the comparison at the first transfer out of the bank: both sides end
// the run there instead of reporting a dispatch miss / running into data.
uint32_t g_start = kStart;
uint32_t g_stop = 0u;
constexpr uint32_t kSwitchStart = 0x0208DA18u;
constexpr uint32_t kSwitchObject = 0x02110000u;
constexpr uint32_t kSwitchRecords = 0x02111000u;
constexpr uint32_t kSwitchValues = 0x02112000u;
constexpr uint32_t kSwitchIndex = 12u;
constexpr uint32_t kConstStart = 0x0208D540u;
constexpr uint32_t kSentinel = 0xDEADBEEFu;
// The loader copies the ITCM module to 0x01FF8000 and the game branches into
// it during the reset path. The harness keeps that 32 KiB in its own array:
// without this the address aliased into main RAM by the mirror mask, so the
// interpreter executed different bytes from the ITCM bank the recompiler built
// from the same module image. `--itcm` seeds it, exactly as the loader would.
constexpr uint32_t kItcmBase = 0x01FF8000u;
constexpr uint32_t kItcmSize = 0x8000u;
// The card the game reads after the GBA-bus ownership callback (M2-218):
// func_020d16b0 DMAs 64 bytes from 0x08000080 into main RAM, and
// func_020d135c then validates the header, reading the halfword at
// 0x0801FFFE on its non-DSi path (M2-220). The window is therefore the
// owner's whole ROM, supplied with --card at run time and never tracked;
// without it the address stays unmapped and the DMA is refused.
constexpr uint32_t kCardBase = 0x08000000u;
// A shorter file than the header cannot answer even the DMA in M2-218.
constexpr uint32_t kCardHeaderSize = 0x200u;
// The ARM9 BIOS is 4 KiB ending at 0xFFFFFFFF; M2-221's stop reads 0xFFFF0020
// from it. Supplied with --bios9 from the owner's dump, read-only.
constexpr uint32_t kBio9Base = 0xFFFF0000u;
constexpr uint32_t kBio9Size = 0x1000u;
// The reset path clears tens of kilobytes word by word (thousands of
// instructions) before its first external call, so the wide bank's 1000-step
// bound is too small for a --start/--stop comparison.
// The 1000-step bound of the wide bank is too small once the reset path
// clears tens of kilobytes and walks the module table; this bound covers the
// crt0 body up to its first external transfer many times over.
constexpr unsigned kReferenceStepLimit = 2000000u;
/* The generated side gets the same bound (M2-206): a wait loop in the bank
 * cannot be bounded from outside, so runtime_should_yield_slow() enforces it. */
constexpr unsigned kGeneratedStepLimit = kReferenceStepLimit;
/* Both halves' bound, overridable with --steps so a run that stops on the
 * bound (rather than on missing code) can be pushed further and asked again. */
unsigned g_step_limit = kReferenceStepLimit;
const char* g_arm9_image = nullptr;
bool g_inject_dispatch_miss = false;

std::array<uint8_t, kMainSize> g_mem{};
// One ITCM array per side. The module image seeds both, but each run then
// owns its copy, so a guest write into ITCM (self-modifying code, patching)
// is not visible to the other side and cannot manufacture agreement.
std::array<uint8_t, kItcmSize> g_itcm_gen{};
std::array<uint8_t, kItcmSize> g_itcm_ref{};
std::vector<uint8_t> g_itcm_image;
std::vector<uint8_t> g_card_image;
uint32_t g_card_size = 0;
std::vector<uint8_t> g_bios9_image;
std::array<uint8_t, kMainSize> g_written{};
std::array<uint32_t, kMainSize / 4096> g_gen{};
std::vector<uint8_t> g_ref_mem;

struct Stats {
    unsigned link_calls = 0;
    unsigned branch_calls = 0;
    unsigned fallthroughs = 0;
    unsigned exchanges = 0;
    unsigned sentinel_dispatches = 0;
    unsigned return_checks = 0;
    unsigned returns = 0;
    unsigned pushes = 0;
    unsigned bad_entries = 0;
    unsigned dispatch_misses = 0;
    unsigned table_entries = 0;
};

Stats g_stats;
std::vector<uint32_t> g_return_stack;

void nl_out() { std::fputc(10, stdout); }
void nl_err() { std::fputc(10, stderr); }

// Palette RAM and OAM are the port's own dq_ds_vram stores (src/core/ds_vram.c),
// not mirrors of main RAM. Masking 0x05000000 onto main RAM made the crt0's
// 1 KiB palette clear zero the cartridge header, including the THUMB thunk at
// 0x020001C0, so the reference ran zeros there while the bank ran its compiled
// `swi 0x0B`.
dq_ds_vram g_vram;
uint8_t g_unmapped_scratch[8];

void record_unmapped_io(uint32_t addr);

// Read-only card window: the ROM bytes, or nullptr when no --card was given or
// the access falls outside the file.
const uint8_t* card_at(uint32_t addr, unsigned width) {
    if (g_card_image.empty()) return nullptr;
    const uint32_t off = addr - kCardBase;
    if (off >= g_card_size || width > g_card_size - off) return nullptr;
    return g_card_image.data() + off;
}

// Read-only BIOS window (M2-221): the reset path's copy loop reads a word from
// 0xFFFF0020, the ARM9 BIOS region. Supplied with --bios9, never tracked.
const uint8_t* bios9_at(uint32_t addr, unsigned width) {
    if (g_bios9_image.empty()) return nullptr;
    const uint32_t off = addr - kBio9Base;
    if (off >= kBio9Size || width > kBio9Size - off) return nullptr;
    return g_bios9_image.data() + off;
}

// Either read-only file window. Writes never reach these pointers; the bus
// records them instead of aliasing them into main RAM.
const uint8_t* readonly_at(uint32_t addr, unsigned width) {
    if (const uint8_t* c = card_at(addr, width)) return c;
    return bios9_at(addr, width);
}

uint8_t* mem_at(uint8_t* base, uint32_t addr) {
    // ITCM is a distinct 32 KiB region, not a mirror of main RAM.
    if ((addr - kItcmBase) < kItcmSize)
        return g_itcm_gen.data() + (addr - kItcmBase);
    // Main RAM and its mirrors, 0x02000000..0x02FFFFFF.
    if ((addr - kMainBase) < kMainSize)
        return base + (addr - kMainBase);
    if ((addr - DQ_DS_PALETTE_BASE) < DQ_DS_VRAM_WINDOW)
        return g_vram.palette + (addr - DQ_DS_PALETTE_BASE);
    if ((addr - DQ_DS_OAM_BASE) < DQ_DS_VRAM_WINDOW)
        return g_vram.oam + (addr - DQ_DS_OAM_BASE);
    // No model for this region: record the address and let the run stop there
    // instead of aliasing the access into main RAM.
    record_unmapped_io(addr);
    return g_unmapped_scratch;
}

// Restore the ITCM module image before each run, so the generated and the
// reference side both start from what the loader placed there.
void reset_itcm() {
    g_itcm_gen.fill(0);
    g_itcm_ref.fill(0);
    if (!g_itcm_image.empty()) {
        const size_t n = g_itcm_image.size() < kItcmSize ? g_itcm_image.size() : kItcmSize;
        std::memcpy(g_itcm_gen.data(), g_itcm_image.data(), n);
        std::memcpy(g_itcm_ref.data(), g_itcm_image.data(), n);
    }
}

uint32_t mem_read32(uint32_t addr) {
    if (const uint8_t* c = readonly_at(addr, 4)) {
        uint32_t v;
        std::memcpy(&v, c, sizeof(v));
        return v;
    }
    uint32_t v;
    std::memcpy(&v, mem_at(g_mem.data(), addr), sizeof(v));
    return v;
}

void mem_write32(uint32_t addr, uint32_t v) {
    std::memcpy(mem_at(g_mem.data(), addr), &v, sizeof(v));
}

// Documented bus model (docs/re/ARM9_ENTRY.md §4, M2_RUNTIME.md §2.13):
// VCOUNT reads 0, and the interrupt/timer block is the runtime's own model
// (src/core/guest_irq.c) rather than a second copy of it. Every other address
// in 0x04000000-0x04000FFF is unmapped on purpose, so "an unmodeled device is
// a recorded address rather than a fabricated zero". Time is NOT advanced
// here: the runtime's fixed-step loop owns time, so both sides of the
// comparison see the same write-driven register state.
struct DsIoFixture {
    /* The port's register model (src/core/ds_mmio.c). Every register it models —
     * DISPCNT, DISPCNTSUB, VCOUNT, TIMER0, EXMEMCNT, the DMA block, IME/IE/IF,
     * the IPC block and VRAMCNT_A..H — is answered by dq_ds_io_read/write over
     * this one object, so the gate and the runtime cannot drift apart. The
     * harness keeps no second copy of any register. */
    dq_ds_io regs;
} g_ds_io;
uint32_t g_unmapped_io_addr = 0;
uint32_t g_unmapped_io_pc = 0;
bool g_unmapped_io = false;

/* A BIOS SWI is a named service boundary, not something to execute: the port has
 * no recompiled BIOS, so both sides stop at the instruction after the SWI and the
 * gate records where. Same shape as an unmapped-device access. */
bool g_service_boundary = false;
uint32_t g_service_swi = 0;
uint32_t g_service_swi_pc = 0;
uint32_t g_service_next_pc = 0;

void record_service_boundary(uint32_t swi_imm, uint32_t at, uint32_t next) {
    if (g_service_boundary) return;
    g_service_boundary = true;
    g_service_swi = swi_imm;
    g_service_swi_pc = at & ~1u;
    g_service_next_pc = next & ~1u;
}

// The I/O handlers are consulted by the bus for every slow address (main
// RAM, mirrors, VRAM, the I/O page), so they must only answer inside the
// documented 4 KiB window; everything else keeps its ordinary mapping.
// ARM9 display I/O, 0x04000000..0x0400005F (GBATEK "DS Display I/O").
//
// DISPCNT, BGxCNT, BGxHOFS/VOFS, the affine parameters, the reference-point
// registers, the window registers and the blend/mosaic registers are read/write
// and read back what was last written. VCOUNT is raster-driven and reads 0 here
// because this run never advances time, and DISPSTAT's VBlank/HBlank/VCount
// status bits are 0 for the same reason while its enable and VCount-setting bits
// round-trip. Nothing else in the block is answered.
uint32_t g_display[0x60u / 4u];
// ARM9 divider/sqrt block, 0x04000280..0x040002BF (GBATEK "DS Maths"). The
// boot path copies it out wholesale at 0x020CD594, so the reads are of the
// written inputs, not of a result register.
dq_nds_math g_math;
void record_unmapped_io(uint32_t addr);

void display_fixture() {
    std::memset(g_display, 0, sizeof g_display);
    dq_nds_math_reset(&g_math);
}

bool display_read(uint32_t addr, uint32_t width, uint32_t *value) {
    const uint32_t off = addr - 0x04000000u;
    if (addr < 0x04000000u || off >= 0x60u) return false;
    if (off == 6u) { *value = 0u; return true; }            // VCOUNT
    if (off == 4u) {                                        // DISPSTAT
        *value = (width == 4u) ? (g_display[1] & 0xFFFFu)
                               : (g_display[1] & 0xFFFFu);
        if (width == 4u) *value = g_display[1] & 0xFFFFu;   // VCOUNT half is 0
        *value &= ~7u;                                      // status bits idle
        return true;
    }
    if ((off & 1u) != 0u || off + width > 0x60u) {
        record_unmapped_io(addr);
        *value = 0u;
        return true;
    }
    const uint32_t idx = off >> 2u;
    const uint32_t sh = (off & 3u) * 8u;
    if (width == 4u) *value = g_display[idx];
    else if (width == 2u) *value = (g_display[idx] >> sh) & 0xFFFFu;
    else *value = (g_display[idx] >> sh) & 0xFFu;
    return true;
}

bool display_write(uint32_t addr, uint32_t width, uint32_t value) {
    const uint32_t off = addr - 0x04000000u;
    if (addr < 0x04000000u || off >= 0x60u) return false;
    if (off == 6u) return true;                             // VCOUNT is read-only
    if (off == 4u) {                                        // DISPSTAT
        const uint32_t keep = g_display[1] & 0xFFFF0000u;
        g_display[1] = keep | (value & 0xFFFFu);
        return true;
    }
    if ((off & 1u) != 0u || off + width > 0x60u) {
        record_unmapped_io(addr);
        return true;
    }
    const uint32_t idx = off >> 2u;
    const uint32_t sh = (off & 3u) * 8u;
    const uint32_t mask = (width == 4u) ? 0xFFFFFFFFu
                          : ((width == 2u) ? (0xFFFFu << sh) : (0xFFu << sh));
    g_display[idx] = (g_display[idx] & ~mask) | ((value << sh) & mask);
    return true;
}

bool in_io_window(uint32_t addr) {
    // The 4 KiB ARM9 I/O page, plus engine B's DISPCNT at 0x04001000: the one
    // engine-B register the port models (DQ_DS_REG_DISPCNTSUB in ds_mmio.c) and
    // the one the crt0 touches (read, clear bit 16, write back).
    return (addr - 0x04000000u) < 0x1000u ||
           (addr - DQ_DS_REG_DISPCNTSUB) < 4u ||
           /* IPCFIFORECV sits at 0x04100000, outside the 4 KiB page, and the
            * guest polls it from the interrupt handler (CTR-213). */
           (addr - DQ_IPC_RECV) < 4u;
}

/* Ring of the most recent guest PCs, filled only while --irq-entry is on, so a
 * stop at an impossible PC can be read back instead of guessed at (CTR-214). */
/* Wall time of each half, so a code-generation change can be judged on the real
 * workload instead of a synthetic loop (CTR-216). Host only: this is a harness
 * timing, never a game or ARM11 measurement. */
static long long harness_now_ns(void) {
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (long long)ts.tv_sec * 1000000000LL + (long long)ts.tv_nsec;
}
static long long g_gen_run_ns = 0;

static uint32_t g_pc_ring[32];
static unsigned g_pc_ring_at = 0;
static unsigned g_pc_ring_count = 0;

void record_unmapped_io(uint32_t addr) {
    if (!g_unmapped_io) {
        g_unmapped_io = true;
        g_unmapped_io_addr = addr;
        g_unmapped_io_pc = g_cpu.R[15] & ~1u;
    }
}

// TIMER1-3 are the second to fourth 16-bit timer pairs, 0x04000104..0x0400010F.
// TIMER0 (0x04000100..103) is the port's own register and is answered below by
// the port's model; this fallback widens the window without copying it.
bool timer_reg(uint32_t addr, unsigned *index, unsigned *half) {
    const uint32_t off = addr - 0x04000100u;
    if (off < 4u || off >= 4u * DQ_GUEST_TIMER_COUNT) return false;
    *index = off >> 2u;
    *half = off & 3u;
    return true;
}

// The register layer is the port's model: dq_ds_io_read/write is the same
// handler table the runtime attaches to its bus (M2-208), so a register this
// gate sees behaves exactly as it does in the runtime and there is no sibling
// copy to drift. The harness answers only what that model leaves out on purpose
// — engine A's remaining display registers (0x04000004..0x0400005F, above) and
// TIMER1-3 — and records everything else as an unmodeled address, as before.
bool ds_io_read16(uint32_t addr, uint16_t *value) {
    if (!in_io_window(addr)) return false;
    uint32_t v32 = 0;
    if (dq_ds_io_read(&g_ds_io.regs, addr, 2u, &v32)) {
        *value = (uint16_t)v32;
        return true;
    }
    uint32_t d16 = 0;
    if (display_read(addr, 2u, &d16)) { *value = (uint16_t)d16; return true; }
    uint32_t m16 = 0;
    if (dq_nds_math_read(&g_math, addr, 2u, &m16)) { *value = (uint16_t)m16; return true; }
    unsigned index = 0, half = 0;
    if (timer_reg(addr, &index, &half)) {
        const dq_guest_timer *t = &g_ds_io.regs.irq.timers[index];
        *value = (half == 2u) ? t->control
                              : (half == 0u ? t->counter : 0u);
        return true;
    }
    record_unmapped_io(addr);
    *value = 0u;
    return true;
}

bool ds_io_write16(uint32_t addr, uint16_t value) {
    if (!in_io_window(addr)) return false;
    if (dq_ds_io_write(&g_ds_io.regs, addr, 2u, value)) return true;
    if (display_write(addr, 2u, value)) return true;
    if (dq_nds_math_write(&g_math, addr, 2u, value)) return true;
    unsigned index = 0, half = 0;
    if (timer_reg(addr, &index, &half)) {
        if (half == 0u)
            dq_guest_timer_write_counter(&g_ds_io.regs.irq, index, value);
        else if (half == 2u)
            dq_guest_timer_set_control(&g_ds_io.regs.irq, index, value);
        return true;
    }
    record_unmapped_io(addr);
    return true;
}

// Byte lanes existed only as a raw RAM access until M2-208: a `strb` into the
// I/O page (the video init's VRAMCNT_H write at 0x020C9C04 is one) went to
// mem_at() and the device model never saw it. Bytes now take the same route as
// halves and words.
bool ds_io_read8(uint32_t addr, uint8_t *value) {
    if (!in_io_window(addr)) return false;
    uint32_t v32 = 0;
    if (dq_ds_io_read(&g_ds_io.regs, addr, 1u, &v32)) {
        *value = (uint8_t)v32;
        return true;
    }
    uint32_t d8 = 0;
    if (display_read(addr, 1u, &d8)) { *value = (uint8_t)d8; return true; }
    uint32_t m8 = 0;
    if (dq_nds_math_read(&g_math, addr, 1u, &m8)) { *value = (uint8_t)m8; return true; }
    record_unmapped_io(addr);
    *value = 0u;
    return true;
}

bool ds_io_write8(uint32_t addr, uint8_t value) {
    if (!in_io_window(addr)) return false;
    if (dq_ds_io_write(&g_ds_io.regs, addr, 1u, value)) return true;
    if (display_write(addr, 1u, value)) return true;
    if (dq_nds_math_write(&g_math, addr, 1u, value)) return true;
    record_unmapped_io(addr);
    return true;
}

bool ds_io_read32(uint32_t addr, uint32_t *value) {
    if (!in_io_window(addr)) return false;
    if (dq_ds_io_read(&g_ds_io.regs, addr, 4u, value)) return true;
    if (display_read(addr, 4u, value)) return true;
    if (dq_nds_math_read(&g_math, addr, 4u, value)) return true;
    unsigned index = 0, half = 0;
    if (timer_reg(addr, &index, &half)) {
        const dq_guest_timer *t = &g_ds_io.regs.irq.timers[index];
        *value = (uint32_t)t->counter | ((uint32_t)t->control << 16);
        return true;
    }
    record_unmapped_io(addr);
    *value = 0u;
    return true;
}

bool ds_io_write32(uint32_t addr, uint32_t value) {
    if (!in_io_window(addr)) return false;
    if (dq_ds_io_write(&g_ds_io.regs, addr, 4u, value)) return true;
    if (display_write(addr, 4u, value)) return true;
    if (dq_nds_math_write(&g_math, addr, 4u, value)) return true;
    unsigned index = 0, half = 0;
    if (timer_reg(addr, &index, &half)) {
        dq_guest_timer_write_counter(&g_ds_io.regs.irq, index, (uint16_t)value);
        dq_guest_timer_set_control(&g_ds_io.regs.irq, index,
                                   (uint16_t)(value >> 16));
        return true;
    }
    record_unmapped_io(addr);
    return true;
}

// The generated bank resolves CP15 through the runtime's registry, so the
// comparison must give it the same guest model the port installs.
dq_guest_cp15 g_guest_cp15;

void fixture(uint8_t* mem) {
    dq_ds_vram_init(&g_vram);
    display_fixture();
    dq_guest_cp15_init(&g_guest_cp15);
    dq_guest_cp15_install(&g_guest_cp15);
    std::memset(mem, 0, kMainSize);
    static std::vector<uint8_t> image;
    if (image.empty()) {
        if (!g_arm9_image) {
            std::fprintf(stderr, "missing ARM9 image path");
            nl_err();
            std::exit(2);
        }
        std::ifstream in(g_arm9_image, std::ios::binary);
        if (!in) {
            std::fprintf(stderr, "cannot open ARM9 image: %s", g_arm9_image);
            nl_err();
            std::exit(2);
        }
        image.assign(std::istreambuf_iterator<char>(in),
                     std::istreambuf_iterator<char>());
        if (image.empty()) {
            std::fprintf(stderr, "empty ARM9 image: %s", g_arm9_image);
            nl_err();
            std::exit(2);
        }
    }
    const size_t n = image.size() < kMainSize ? image.size() : kMainSize;
    std::memcpy(mem, image.data(), n);

    auto put32 = [&](uint32_t addr, uint32_t v) {
        std::memcpy(mem_at(mem, addr), &v, 4);
    };
    auto put16 = [&](uint32_t addr, uint16_t v) {
        std::memcpy(mem_at(mem, addr), &v, 2);
    };
    put32(kList, kRecords);
    put16(kList + 4, 4);
    // The crt0 decompresses its first LZ77 block before the module walk.
    // The image word it would use is not a compressed block, so the fixture
    // hands it a null input; the BIOS decompressor's own null guard returns
    // immediately and the reference executes the same path.
    put32(0x02000BB4u, 0u);
    for (int i = 0; i < 4; ++i) {
        put16(kRecords + i * 24, static_cast<uint16_t>(i + 1));
        put32(kRecords + i * 24 + 4, 0x10u * static_cast<uint32_t>(i + 1));
    }
    /* The side-1 command mask is shared main RAM, not an IPC register. The
     * ARM7's boot registration ors bits 12 and 13 into [0x027FFC00+0x38C]
     * (0x02386618/0x02386620 and 0x0238F8A4/0x0238F8B8, setter
     * 0x02386C48..0x02386C80); the ARM9 polls that word at 0x020C986C and at
     * 0x020D163C. Both sides of the comparison start from this same fixture,
     * so the write is made here rather than by either run. */
    put32(DQ_IPC_SIDE_MASK1_ADDR, dq_ipc_peer_command_mask());
    reset_itcm();
}

void switch_fixture(uint8_t* mem) {
    auto put32 = [&](uint32_t addr, uint32_t v) {
        std::memcpy(mem_at(mem, addr), &v, 4);
    };
    auto put16 = [&](uint32_t addr, uint16_t v) {
        std::memcpy(mem_at(mem, addr), &v, 2);
    };

    // func_0208d994 walks a 24-byte record table and returns the record whose
    // first int16 equals the requested index. func_0208da18 then reads the
    // record's +12 pointer and selects one of eight 32-bit fields. All values
    // are synthetic; no guest data is used.
    put32(kSwitchObject, kSwitchRecords);
    put16(kSwitchObject + 4u, 4u);
    for (uint32_t i = 0; i < 4u; ++i) {
        put16(kSwitchRecords + i * 24u, static_cast<uint16_t>(10u + i));
        put32(kSwitchRecords + i * 24u + 12u, kSwitchValues);
    }
    for (uint32_t i = 0; i < 8u; ++i) {
        put32(kSwitchValues + i * 4u, 0x500u + i);
    }
}

uint32_t fnv1a(const uint8_t* data, size_t n) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; ++i) {
        h ^= data[i];
        h *= 16777619u;
    }
    return h;
}

uint32_t fnv1a_mix(uint32_t h, const uint8_t* data, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        h ^= data[i];
        h *= 16777619u;
    }
    return h;
}

// Main RAM, ITCM (a DMA can target it) and the device stores the port models
// outside main RAM, so a comparison covers every byte either side can change.
uint32_t state_hash(const uint8_t* mem, size_t n, const uint8_t* itcm,
                    size_t itcm_n) {
    uint32_t h = fnv1a(mem, n);
    h = fnv1a_mix(h, itcm, itcm_n);
    h = fnv1a_mix(h, g_vram.palette, sizeof g_vram.palette);
    h = fnv1a_mix(h, g_vram.oam, sizeof g_vram.oam);
    return h;
}

// Immediate DMA copies through the same windows the run itself uses, one view
// per side, so both the generated and the reference run retire the identical
// bytes. A device address is refused rather than fabricated; ds_mmio counts
// the refusal and leaves enable set, which then shows up as a bounded wait.
struct DmaView {
    bool reference;
    std::vector<uint8_t>* mem;
};

bool dma_resolve(DmaView* view, uint32_t addr, unsigned width, uint8_t** out) {
    uint8_t* p = nullptr;
    size_t left = 0;
    if ((addr - kItcmBase) < kItcmSize) {
        p = (view->reference ? g_itcm_ref : g_itcm_gen).data() +
            (addr - kItcmBase);
        left = kItcmSize - (addr - kItcmBase);
    } else if ((addr - kMainBase) < kMainSize) {
        p = (view->reference ? view->mem->data() : g_mem.data()) +
            (addr - kMainBase);
        left = kMainSize - (addr - kMainBase);
    } else if ((addr - DQ_DS_PALETTE_BASE) < DQ_DS_VRAM_WINDOW) {
        p = g_vram.palette + (addr - DQ_DS_PALETTE_BASE);
        left = DQ_DS_VRAM_WINDOW - (addr - DQ_DS_PALETTE_BASE);
    } else if ((addr - DQ_DS_OAM_BASE) < DQ_DS_VRAM_WINDOW) {
        p = g_vram.oam + (addr - DQ_DS_OAM_BASE);
        left = DQ_DS_VRAM_WINDOW - (addr - DQ_DS_OAM_BASE);
    } else {
        return false;
    }
    if (left < width) return false;
    *out = p;
    return true;
}

bool dma_read_cb(void* context, uint32_t address, unsigned width,
                 uint32_t* value) {
    // The card header is the only writable-memory-free source in the path.
    if (const uint8_t* c = readonly_at(address, width)) {
        uint32_t v = 0;
        std::memcpy(&v, c, width);
        *value = v;
        return true;
    }
    uint8_t* p = nullptr;
    if (!dma_resolve((DmaView*)context, address, width, &p)) return false;
    uint32_t v = 0;
    std::memcpy(&v, p, width);
    *value = v;
    return true;
}

bool dma_write_cb(void* context, uint32_t address, unsigned width,
                  uint32_t value) {
    // A DMA that targets the card is refused, not redirected to main RAM.
    if (readonly_at(address, width) != nullptr) return false;
    uint8_t* p = nullptr;
    if (!dma_resolve((DmaView*)context, address, width, &p)) return false;
    std::memcpy(p, &value, width);
    return true;
}

static DmaView g_dma_gen{false, nullptr};

uint32_t ref_cpsr(const armv4t::CPUState& c) {
    return (c.cpsr.n ? (1u << 31) : 0u) |
           (c.cpsr.z ? (1u << 30) : 0u) |
           (c.cpsr.c ? (1u << 29) : 0u) |
           (c.cpsr.v ? (1u << 28) : 0u) |
           (c.cpsr.q ? (1u << 27) : 0u) |
           (c.cpsr.i ? (1u << 7) : 0u) |
           (c.cpsr.f ? (1u << 6) : 0u) |
           (c.cpsr.t ? (1u << 5) : 0u) |
           static_cast<uint32_t>(c.cpsr.mode & 0x1Fu);
}

/* DS exception entry for the reference half (M3-004).
 *
 * armv4t::Interpreter::enter_irq() jumps to 0x00000018, the ARM ARM vector,
 * but the DS service routine lives in the BIOS and the ARM9 BIOS trampoline
 * (0xFFFF0274) calls the handler whose pointer sits at DTCM base + 0x3FFC.
 * That is the rule the generated side implements, so the reference builds the
 * same state here instead of using the generic vector. */
unsigned ref_bank_for_mode(unsigned mode) {
    switch (mode & 0x1Fu) {
    case 0x10u:
    case 0x1Fu:
        return armv4t::Bank_User;
    case 0x11u:
        return armv4t::Bank_FIQ;
    case 0x12u:
        return armv4t::Bank_IRQ;
    case 0x13u:
        return armv4t::Bank_Supervisor;
    case 0x17u:
        return armv4t::Bank_Abort;
    case 0x1Bu:
        return armv4t::Bank_Undefined;
    default:
        return armv4t::Bank_User;
    }
}

void ref_enter_irq(armv4t::CPUState& c, uint32_t return_pc, uint32_t handler) {
    const unsigned old_bank = ref_bank_for_mode(c.cpsr.mode);
    c.banked_sp[old_bank] = c.R[13];
    c.banked_lr[old_bank] = c.R[14];
    c.banked_spsr[armv4t::Bank_IRQ] = ref_cpsr(c);
    c.banked_lr[armv4t::Bank_IRQ] = return_pc + 4u;
    c.R[13] = c.banked_sp[armv4t::Bank_IRQ];
    c.R[14] = c.banked_lr[armv4t::Bank_IRQ];
    c.cpsr.mode = 0x12u;
    c.cpsr.i = true;
    c.cpsr.t = false;
    c.thumb = false;
    c.R[15] = handler;
}

/* The reference's return half, built from the same SPSR entry saved (CTR-215).
 * Without it the interpreter also kept running the interrupted function in IRQ
 * mode, so both halves agreed on a wrong state (PC 0x00000000). */
void ref_apply_cpsr(armv4t::CPUState& c, uint32_t spsr) {
    c.cpsr.n = (spsr & (1u << 31)) != 0u;
    c.cpsr.z = (spsr & (1u << 30)) != 0u;
    c.cpsr.c = (spsr & (1u << 29)) != 0u;
    c.cpsr.v = (spsr & (1u << 28)) != 0u;
    c.cpsr.q = (spsr & (1u << 27)) != 0u;
    c.cpsr.i = (spsr & (1u << 7)) != 0u;
    c.cpsr.f = (spsr & (1u << 6)) != 0u;
    c.cpsr.t = (spsr & (1u << 5)) != 0u;
    c.cpsr.mode = (uint8_t)(spsr & 0x1Fu);
    c.thumb = c.cpsr.t;
}

void ref_leave_irq(armv4t::CPUState& c) {
    const uint32_t spsr = c.banked_spsr[armv4t::Bank_IRQ];
    const unsigned target = ref_bank_for_mode(spsr);
    const uint32_t return_pc = c.banked_lr[armv4t::Bank_IRQ];
    c.banked_sp[armv4t::Bank_IRQ] = c.R[13];
    c.banked_lr[armv4t::Bank_IRQ] = c.R[14];
    ref_apply_cpsr(c, spsr);
    c.R[13] = c.banked_sp[target];
    c.R[14] = c.banked_lr[target];
    c.R[15] = return_pc;
}

struct RefBus final : armv4t::Bus {
    std::vector<uint8_t>* mem = nullptr;

    uint8_t* at(uint32_t addr) {
        // Same mapping as mem_at(): ITCM is its own region, not a main-RAM
        // mirror. Without this the interpreter fetched ITCM code from the
        // aliased main-RAM bytes while the generated bank ran the real ones.
        if ((addr - kItcmBase) < kItcmSize)
            return g_itcm_ref.data() + (addr - kItcmBase);
        if ((addr - kMainBase) < kMainSize)
            return mem->data() + (addr - kMainBase);
        if ((addr - DQ_DS_PALETTE_BASE) < DQ_DS_VRAM_WINDOW)
            return g_vram.palette + (addr - DQ_DS_PALETTE_BASE);
        if ((addr - DQ_DS_OAM_BASE) < DQ_DS_VRAM_WINDOW)
            return g_vram.oam + (addr - DQ_DS_OAM_BASE);
        record_unmapped_io(addr);
        return g_unmapped_scratch;
    }
    uint8_t read8(uint32_t addr) override {
        uint8_t io;
        if (ds_io_read8(addr, &io)) return io;
        // The card window is read-only and outside at()'s writable regions;
        // without these checks the generated bank read zeros where the
        // interpreter read the real header (M2-218).
        if (const uint8_t* c = readonly_at(addr, 1)) return *c;
        return *at(addr);
    }
    uint16_t read16(uint32_t addr) override {
        uint16_t io;
        if (ds_io_read16(addr, &io)) return io;
        if (const uint8_t* c = readonly_at(addr, 2)) {
            uint16_t v;
            std::memcpy(&v, c, 2);
            return v;
        }
        uint16_t v;
        std::memcpy(&v, at(addr), 2);
        return v;
    }
    uint32_t read32(uint32_t addr) override {
        uint32_t io;
        if (ds_io_read32(addr, &io)) return io;
        if (const uint8_t* c = readonly_at(addr, 4)) {
            uint32_t v;
            std::memcpy(&v, c, 4);
            return v;
        }
        uint32_t v;
        std::memcpy(&v, at(addr), 4);
        return v;
    }
    void write8(uint32_t addr, uint8_t v) override {
        if (ds_io_write8(addr, v)) return;
        if (readonly_at(addr, 1) != nullptr) {
            record_unmapped_io(addr);
            return;
        }
        *at(addr) = v;
    }
    void write16(uint32_t addr, uint16_t v) override {
        if (ds_io_write16(addr, v)) return;
        if (readonly_at(addr, 2) != nullptr) {
            record_unmapped_io(addr);
            return;
        }
        std::memcpy(at(addr), &v, 2);
    }
    void write32(uint32_t addr, uint32_t v) override {
        if (ds_io_write32(addr, v)) return;
        if (readonly_at(addr, 4) != nullptr) {
            record_unmapped_io(addr);
            return;
        }
        std::memcpy(at(addr), &v, 4);
    }
};

const NdsDispatchEntry* lookup_dispatch(uint32_t pc, unsigned thumb) {
    for (unsigned i = 0; i < g_dispatch_arm9_block_len; ++i) {
        const NdsDispatchEntry* e = &g_dispatch_arm9_block[i];
        if (e->addr == pc && e->thumb == thumb) return e;
    }
#ifdef CTR016_ITCM_BANK
    for (unsigned i = 0; i < g_dispatch_arm9_itcm_len; ++i) {
        const NdsDispatchEntry* e = &g_dispatch_arm9_itcm[i];
        if (e->addr == pc && e->thumb == thumb) return e;
    }
#endif
    return nullptr;
}

// The single exception-delivery boundary both halves use (CTR-209): **before
// any instruction**, which is what the hardware does. The emitted body already
// carries a per-instruction hook (`runtime_should_yield()`); it is how a slice
// and an unmapped-I/O stop bound a function that runs as one C call. Returning
// true from it makes the body return immediately, and each enclosing body does
// the same at its next instruction, so the whole chain unwinds with R15 still
// pointing at the instruction that has not run — exactly the state an exception
// needs. Delivery therefore happens where the driver regains control, at the
// same instruction on both halves.
//
// Before this, the generated half could only deliver at a function entry
// (0x02000467, instruction 601,346) while the reference delivered at any
// instruction (0x020CAF0C, 601,327), so the `--irq-entry` gate failed on
// registers and instruction count for a reason that had nothing to do with
// interrupts: the two sides disagreed about *when* a pending request is taken.
/* Pending mask whose delivery was refused, so it is not retried at every
 * instruction (the refusal does not change on its own). */
static uint32_t g_irq_refused_mask = 0;

// The IRQ stack the guest's own crt0 installs (CTR-211). At 0x02000830-0x02000850
// it switches to IRQ mode and computes SP from constants in its own image:
//   [0x02000930] = 0x027E0000 (DTCM base), + 0x3FC0, - 0x40, - 4, and the
//   bit-2 alignment step. 0x027E0000 + 0x3FC0 - 0x40 - 4 = 0x027E3F7C, whose
//   bit 2 is set, so the align branch is not taken.
// The firmware supplies SP_irq before the game's entry point, and this run
// reaches its first interrupt (WaitByLoop, 0x02000466) before the crt0's own
// stack block, so both halves seed the value the guest itself computes rather
// than an invented pointer. A zero base leaves the bank unset, which keeps the
// "no-irq-stack" refusal for images without that constant.
static uint32_t guest_irq_stack_from_image(void) {
    const uint32_t base = bus_read_u32_slow(DQ_GUEST_IRQ_STACK_CONST_PTR);
    return dq_guest_irq_stack_from_constants(base);
}

static bool irq_would_deliver(void) {
    /* The runtime's own predicate, not a harness copy (CTR-212). */
    if (!dq_guest_irq_deliverable(&g_ds_io.regs.irq, g_cpu.cpsr)) return false;
    const uint32_t pending =
        g_ds_io.regs.irq.ie & dq_guest_irq_read_if(&g_ds_io.regs.irq);
    /* A refusal is remembered for exactly the pending mask that caused it: the
     * guest cannot make it deliverable by executing more instructions, but a new
     * request (or a stack that appears later) must be tried again (CTR-210). */
    return pending != 0u && pending != g_irq_refused_mask;
}

}  // namespace

extern "C" {

ArmCpuState g_cpu{};
NdsCpu g_nds_active = NDS_ARM9;
uint64_t g_insn_count[2]{};
uint32_t g_insn_hook_armed = 0;
uint32_t g_runtime_deep_trace = 0;
unsigned long long g_runtime_cycles = 0;
unsigned long long g_nds_fast_limit = 0;
unsigned char g_nds_unwinding = 0;
/* Set when the generated run reaches kGeneratedStepLimit (a wait loop that
 * never returns to the driver). */
bool g_step_limit_hit = false;
bool g_oracle_tuple = false;
// --mln starts the run from a melonDS state instead of the fixture: the state's
// 16 MiB MainRAM replaces the fixture bytes and its r[15]/cpsr become the start
// point, so the run begins at the instruction the emulator was paused on.
std::vector<uint8_t> g_mln_file;
const uint8_t* g_mln_ram = nullptr;
uint32_t g_mln_pc = 0u;      // the executed instruction (melonDS's R[15] - 4)
uint32_t g_mln_fetch = 0u;   // R[15] as stored
uint32_t g_mln_cpsr = 0u;
uint32_t g_mln_regs[16]{};   // R[0..15] from the ARM9 section
// ARM9 IME/IE/IF from the state's "NDSG" section (index 0), so an --irq-entry
// run starts from the interrupt state the emulator had.
uint32_t g_mln_ime = 0u;
uint32_t g_mln_ie = 0u;
uint32_t g_mln_if = 0u;
bool g_mln_irq_loaded = false;
bool g_mln_loaded = false;
/* Exceptions entered at a dispatch boundary (M3-002). */
static uint32_t g_irq_entries = 0;
/* Where each half took the exception (M3-005): the interrupted PC and the
 * instruction count on each side at that moment. A difference here is the
 * first thing to rule out when the halves disagree only after entry. */
static uint32_t g_irq_gen_pc = 0;
static unsigned long long g_irq_gen_insns = 0;
static uint32_t g_irq_ref_pc = 0;
static unsigned g_irq_ref_steps = 0;
/* Latched instruction boundary for the generated half (CTR-209): the PC of the
 * instruction that has not run, and its instruction count. */
unsigned g_dbg_sw_to_irq = 0;
unsigned g_dbg_irq_returns = 0;
/* Last entry verdict, so a refusal is named in the report (CTR-210). */
static dq_guest_irq_entry_result g_irq_verdict = DQ_GUEST_IRQ_ENTERED;
static bool g_irq_yield = false;
static uint32_t g_irq_deliver_pc = 0;
static unsigned long long g_irq_deliver_insns = 0;
static void take_latched_irq(void);
/* Delivery is opt-in (--irq-entry). The reference half of the comparison has
 * no exception model, so taking one on the generated side alone makes the two
 * halves disagree; the gate therefore runs with delivery off and the flag
 * exists to measure the one-sided result explicitly. */
static bool g_irq_entry_enabled = false;
uint32_t g_last_data_addr[2]{};
uint32_t g_last_code_pc[2]{};
uint32_t g_memt_itcm_limit = 0;
uint32_t g_memt_dtcm_base = 0;
uint32_t g_memt_dtcm_size = 0;
uint8_t g_cp15_dcache_page[1u << 17]{};
uint8_t g_cp15_icache_page[1u << 17]{};
uint32_t g_cp15_class_ready = 0;
uint32_t g_cp15_timing_generation = 1;
uint32_t g_arm9_code_pub_gen = 1;
uint32_t g_arm9_code_class_shift = 0;
uint32_t g_arm9_itcm_code_limit = 0;
uint32_t g_runtime_live_transfer_trace = 0;
NdsBusFastWin g_busf_main{};
NdsBusFastWin g_busf_wram_lo[2]{};
NdsBusFastWin g_busf_wram_hi[2]{};
NdsBusFastWin g_busf_itcm{};
NdsBusFastWin g_busf_dtcm{};
uint32_t g_busf_itcm_limit = 0;
uint32_t g_busf_dtcm_base = 0;
uint32_t g_busf_dtcm_limit = 0;

uint32_t bus_read_u32_slow(uint32_t addr) {
    uint32_t io;
    if (ds_io_read32(addr, &io)) return io;
    if (const uint8_t* c = readonly_at(addr, 4)) {
        uint32_t v;
        std::memcpy(&v, c, 4);
        return v;
    }
    return mem_read32(addr);
}
uint16_t bus_read_u16_slow(uint32_t addr) {
    uint16_t io;
    if (ds_io_read16(addr, &io)) return io;
    if (const uint8_t* c = readonly_at(addr, 2)) {
        uint16_t v;
        std::memcpy(&v, c, 2);
        return v;
    }
    uint16_t v;
    std::memcpy(&v, mem_at(g_mem.data(), addr), 2);
    return v;
}
uint8_t bus_read_u8_slow(uint32_t addr) {
    uint8_t io;
    if (ds_io_read8(addr, &io)) return io;
    if (const uint8_t* c = readonly_at(addr, 1)) return *c;
    return *mem_at(g_mem.data(), addr);
}
void bus_write_u32_slow(uint32_t addr, uint32_t v) {
    if (ds_io_write32(addr, v)) return;
    if (readonly_at(addr, 4) != nullptr) {
        record_unmapped_io(addr);
        return;
    }
    mem_write32(addr, v);
}
void bus_write_u16_slow(uint32_t addr, uint16_t v) {
    if (ds_io_write16(addr, v)) return;
    if (readonly_at(addr, 2) != nullptr) {
        record_unmapped_io(addr);
        return;
    }
    std::memcpy(mem_at(g_mem.data(), addr), &v, 2);
}
void bus_write_u8_slow(uint32_t addr, uint8_t v) {
    if (ds_io_write8(addr, v)) return;
    if (readonly_at(addr, 1) != nullptr) {
        record_unmapped_io(addr);
        return;
    }
    *mem_at(g_mem.data(), addr) = v;
}

void runtime_note_code_write(void) {}
void runtime_note_code_write_pages(const uint32_t*, uint32_t) {}
void runtime_note_live_write(uint32_t, uint32_t, uint32_t, uint32_t) {}

uint32_t runtime_mem_cycles_slow(uint32_t, uint32_t, uint32_t) { return 1; }
uint32_t runtime_mul_cycles(uint32_t, uint32_t, uint32_t) { return 1; }
uint32_t runtime_code_cycles(uint32_t) { return 1; }
uint32_t arm9_refill_cycles(uint32_t) { return 3; }
uint32_t arm7_refill_cycles(uint32_t) { return 3; }
uint32_t arm7_cycle_combine(uint32_t flat, uint32_t numD, uint32_t, uint32_t) {
    return flat + numD;
}

void runtime_tick_slow(uint32_t cycles) { g_runtime_cycles += cycles; }
// The emitted bank runs a whole function as one C function, so a stop
// inside the bank must be honoured here. g_stop is the explicit
// sub-boundary; an unmapped I/O access (documented device boundary) stops
// at the instruction right after it, on both sides.
static void pc_ring_push(uint32_t pc) {
    g_pc_ring[g_pc_ring_at] = pc;
    g_pc_ring_at = (g_pc_ring_at + 1u) % 32u;
    if (g_pc_ring_count < 32u) ++g_pc_ring_count;
}

static void pc_ring_dump(const char *why) {
    std::fprintf(stderr, "recent pcs (%s, oldest first):", why);
    for (unsigned i = 0; i < g_pc_ring_count; ++i) {
        const unsigned idx =
            (g_pc_ring_at + 32u - g_pc_ring_count + i) % 32u;
        std::fprintf(stderr, " 0x%08X", g_pc_ring[idx]);
    }
    nl_err();
}

bool runtime_should_yield_slow(void) {
    /* Exception return (CTR-215): the guest's trampoline returns into the BIOS
     * stub, which restores CPSR and the interrupted bank. When the guest reaches
     * LR_irq while still in IRQ mode that stub is due; leaving it out made the
     * interrupted function run in IRQ mode on the IRQ stack, where its own
     * `pop {r3,pc}` at 0x020CAF14 popped a zero. */
    if (g_irq_entry_enabled) {
        dq_guest_cpu* cpu = dq_cpu_bind(&g_cpu);
        if (cpu != nullptr &&
            dq_guest_irq_leave(cpu) == DQ_GUEST_IRQ_LEFT) {
            ++g_dbg_irq_returns;
        }
        pc_ring_push(g_cpu.R[15]);
    }
    const uint32_t pc = g_cpu.R[15] & ~1u;
    /* g_stop arrives from the dispatch miss unchanged, so a THUMB target keeps
     * bit 0 set (0x020001C1). Compare the same masked form the PC uses, or a
     * THUMB sub-boundary can never be reached and both sides run past it. */
    if (g_stop != 0u && pc == (g_stop & ~1u)) return true;
    if (g_unmapped_io && pc != g_unmapped_io_pc) {
        if (g_irq_entry_enabled && g_pc_ring_count != 0u) {
            pc_ring_dump("unmapped-io unwind");
            g_pc_ring_count = 0u;
        }
        return true;
    }
    /* Exception delivery (CTR-209): latch the boundary once, at the first
     * instruction where a request is deliverable, then keep yielding so every
     * enclosing body unwinds to the driver, which takes the exception. */
    if (g_irq_yield) return true;
    if (g_irq_entry_enabled && irq_would_deliver()) {
        g_irq_deliver_pc = g_cpu.R[15];
        g_irq_deliver_insns = g_insn_count[0];
        g_irq_yield = true;
        return true;
    }
    /* A wait loop compiled into the bank never returns to the driver, so it
     * cannot be bounded from outside (M2-206). This is the bound the generated
     * side cannot escape: the driver then reports a step limit with the
     * polling PC instead of hanging. The reference uses the same number, so
     * both sides still stop at the same instruction. */
    if (g_insn_count[0] >= g_step_limit) {
        g_step_limit_hit = true;
        return true;
    }
    return false;
}
bool runtime_slice_yield(void) { return false; }
void runtime_clear_fast_limit(void) { g_nds_fast_limit = 0; }
void runtime_insn_slow(void) {}
void runtime_set_deep_trace(uint32_t on) { g_runtime_deep_trace = on; }

int arm_cond_passes(unsigned cond) {
    return ((cond & 0xEu) == 0xEu) ? 1 : 0;
}

void arm_set_nz(uint32_t result) {
    g_cpu.cpsr = (g_cpu.cpsr & ~(CPSR_N_BIT | CPSR_Z_BIT)) |
                 ((result & 0x80000000u) ? CPSR_N_BIT : 0u) |
                 (result == 0u ? CPSR_Z_BIT : 0u);
}
void arm_set_nzc_logic(uint32_t result, uint32_t shifter_carry) {
    arm_set_nz(result);
    g_cpu.cpsr = (g_cpu.cpsr & ~CPSR_C_BIT) |
                 (shifter_carry ? CPSR_C_BIT : 0u);
}
void arm_set_nzcv_add(uint32_t a, uint32_t b, uint32_t result) {
    const uint64_t wide = static_cast<uint64_t>(a) + b;
    const uint32_t carry = wide > 0xFFFFFFFFu;
    const uint32_t overflow = ((a ^ result) & (b ^ result)) >> 31;
    arm_set_nz(result);
    g_cpu.cpsr = (g_cpu.cpsr & ~(CPSR_C_BIT | CPSR_V_BIT)) |
                 (carry ? CPSR_C_BIT : 0u) |
                 (overflow ? CPSR_V_BIT : 0u);
}
void arm_set_nzcv_adc(uint32_t a, uint32_t b, uint32_t c_in, uint32_t result) {
    const uint64_t wide = static_cast<uint64_t>(a) + b + c_in;
    const uint32_t carry = wide > 0xFFFFFFFFu;
    const uint32_t overflow = ((a ^ result) & (b ^ result)) >> 31;
    arm_set_nz(result);
    g_cpu.cpsr = (g_cpu.cpsr & ~(CPSR_C_BIT | CPSR_V_BIT)) |
                 (carry ? CPSR_C_BIT : 0u) |
                 (overflow ? CPSR_V_BIT : 0u);
}
void arm_set_nzcv_sub(uint32_t a, uint32_t b, uint32_t result) {
    const uint32_t borrow = (a < b);
    const uint32_t overflow = ((a ^ b) & (a ^ result)) >> 31;
    arm_set_nz(result);
    g_cpu.cpsr = (g_cpu.cpsr & ~(CPSR_C_BIT | CPSR_V_BIT)) |
                 (borrow ? 0u : CPSR_C_BIT) |
                 (overflow ? CPSR_V_BIT : 0u);
}
void arm_set_nzcv_sbc(uint32_t a, uint32_t b, uint32_t c_in, uint32_t result) {
    const uint64_t rhs = static_cast<uint64_t>(b) + (c_in ? 0u : 1u);
    const uint32_t carry = static_cast<uint64_t>(a) >= rhs;
    const uint32_t overflow = ((a ^ b) & (a ^ result)) >> 31;
    arm_set_nz(result);
    g_cpu.cpsr = (g_cpu.cpsr & ~(CPSR_C_BIT | CPSR_V_BIT)) |
                 (carry ? CPSR_C_BIT : 0u) |
                 (overflow ? CPSR_V_BIT : 0u);
}
uint32_t arm_shift_lsl(uint32_t v, uint32_t n, int) {
    return n >= 32 ? 0u : (v << n);
}
uint32_t arm_shift_lsr(uint32_t v, uint32_t n, int) {
    return n >= 32 ? 0u : (v >> n);
}
uint32_t arm_shift_asr(uint32_t v, uint32_t n, int) {
    return n >= 32 ? (static_cast<int32_t>(v) >> 31)
                   : static_cast<uint32_t>(static_cast<int32_t>(v) >> n);
}
uint32_t arm_shift_ror(uint32_t v, uint32_t n, int) {
    n &= 31u;
    return n == 0u ? v : ((v >> n) | (v << (32u - n)));
}
uint32_t runtime_clz(uint32_t v) {
    if (!v) return 32;
    uint32_t n = 0;
    while (!(v & 0x80000000u)) {
        v <<= 1;
        ++n;
    }
    return n;
}

void runtime_call_push_return(uint32_t return_pc) {
    ++g_stats.pushes;
    g_return_stack.push_back(return_pc);
}
int runtime_call_should_return(uint32_t target_pc) {
    ++g_stats.return_checks;
    if (!g_return_stack.empty() && g_return_stack.back() == target_pc) {
        g_return_stack.pop_back();
        ++g_stats.returns;
        return 1;
    }
    return 0;
}
void runtime_call_cancel_return(uint32_t return_pc) {
    if (!g_return_stack.empty() && g_return_stack.back() == return_pc)
        g_return_stack.pop_back();
}

static bool deliver_irq_before(uint32_t* pc);

// This is the only generated-entry path. It always resolves through the
// emitted table; there is no per-function switch in the harness.
//
// An exception is taken here, before the entry's first instruction, so the
// generated half delivers at every entry the driver makes — including linked
// branches, calls and fallthroughs (M3-005). Before that, delivery hung off
// runtime_dispatch_with_exchange only, so the halves picked different PCs:
// the reference fires at any bank entry, the bank only at indirect ones. The
// stop check runs first, which is the reference loop's order too.
static void call_generated_at(uint32_t pc) {
    if (g_inject_dispatch_miss) {
        runtime_dispatch_miss(pc);
        return;
    }
    if (g_stop != 0u && (pc & ~1u) == (g_stop & ~1u)) {
        ++g_stats.sentinel_dispatches;
        return;
    }
    deliver_irq_before(&pc);
    const unsigned thumb = pc & 1u;
    const uint32_t addr = pc & ~1u;
    const NdsDispatchEntry* entry = lookup_dispatch(addr, thumb);
    if (!entry) {
        ++g_stats.dispatch_misses;
        std::fprintf(stderr, "dispatch miss: pc=0x%08X thumb=%u", pc, thumb);
        nl_err();
        if (g_irq_entry_enabled && g_pc_ring_count != 0u) {
            pc_ring_dump("dispatch miss");
        }
        return;
    }
    ++g_stats.table_entries;
    g_cpu.R[15] = addr;
    entry->fn();
    if (g_irq_yield) take_latched_irq();
}

void runtime_link_call(NdsLinkSlot* slot) {
    ++g_stats.link_calls;
    call_generated_at(slot->target_pc);
}
void runtime_link_branch(NdsLinkSlot* slot) {
    ++g_stats.branch_calls;
    call_generated_at(slot->target_pc);
}
void runtime_link_fallthrough(NdsLinkSlot* slot) {
    ++g_stats.fallthroughs;
    call_generated_at(slot->target_pc);
}
/* Exceptions (M3-002). A recompiled bank runs a whole function as one C call,
 * so the only boundary where an interrupt can be taken without abandoning the
 * generated stack is where the driver dispatches the next function: before its
 * first instruction. The return address is `pc` itself (that instruction has
 * not executed), which is what dq_guest_irq_enter's "interrupted PC + 4"
 * expresses: LR_irq = interrupted + 4, so the handler's `SUBS PC, LR, #4`
 * resumes at the instruction that had not run. The generated side used to pass
 * `interrupted - 4`, which left LR_irq = interrupted and resumed one
 * instruction early — an off-by-one the reference never had (CTR-209). With IF
 * empty this never fires, which is why the reset gate's stop does not move. */
static bool deliver_irq_before(uint32_t* pc) {
    if (!g_irq_entry_enabled) {
        return false;
    }
    dq_guest_cpu* cpu = dq_cpu_bind(&g_cpu);
    if (cpu == nullptr || (cpu->cpsr & DQ_CPSR_I_BIT) != 0u) {
        return false;
    }
    const uint32_t interrupted = *pc;
    const uint32_t handler = bus_read_u32_slow(DQ_GUEST_IRQ_HANDLER_PTR);
    g_irq_verdict =
        dq_guest_irq_enter(&g_ds_io.regs.irq, cpu, interrupted, handler);
    if (g_irq_verdict != DQ_GUEST_IRQ_ENTERED) {
        return false;
    }
    g_irq_gen_pc = interrupted;
    g_irq_gen_insns = g_insn_count[0];
    ++g_irq_entries;
    *pc = cpu->r[15];
    return true;
}

/* The driver regains control with an exception latched at an exact instruction
 * (CTR-209). Take it here — at the recorded PC, which has not executed — and
 * enter the handler. `dq_guest_irq_enter` builds LR_irq = interrupted + 4, the
 * value a `SUBS PC, LR, #4` return needs to resume at that instruction. */
static void take_latched_irq(void) {
    g_irq_yield = false;
    dq_guest_cpu* cpu = dq_cpu_bind(&g_cpu);
    if (cpu == nullptr) {
        return;
    }
    const uint32_t handler = bus_read_u32_slow(DQ_GUEST_IRQ_HANDLER_PTR);
    g_irq_verdict = dq_guest_irq_enter(&g_ds_io.regs.irq, cpu,
                                       g_irq_deliver_pc, handler);
    if (g_irq_verdict != DQ_GUEST_IRQ_ENTERED) {
        /* A refusal is a fact, not a stop: remember it and carry on from the
         * instruction that was about to run, so the two halves stay identical
         * (CTR-210). */
        g_irq_refused_mask =
            g_ds_io.regs.irq.ie & dq_guest_irq_read_if(&g_ds_io.regs.irq);
        const unsigned rthumb = (cpu->cpsr & DQ_CPSR_T_BIT) != 0u ? 1u : 0u;
        call_generated_at(g_irq_deliver_pc | rthumb);
        return;
    }
    g_irq_refused_mask = 0;
    g_irq_gen_pc = g_irq_deliver_pc;
    g_irq_gen_insns = g_irq_deliver_insns;
    ++g_irq_entries;
    const unsigned thumb = (cpu->cpsr & DQ_CPSR_T_BIT) != 0u ? 1u : 0u;
    call_generated_at(cpu->r[15] | thumb);
}

void runtime_dispatch_with_exchange(uint32_t pc) {
    if ((pc & ~1u) == (kSentinel & ~1u)) {
        ++g_stats.sentinel_dispatches;
        return;
    }
    ++g_stats.exchanges;
    call_generated_at(pc);
}
void runtime_dispatch_bad_entry(uint32_t pc) {
    ++g_stats.bad_entries;
    std::fprintf(stderr, "bad entry: pc=0x%08X", pc);
    nl_err();
}
void runtime_dispatch(uint32_t pc) { runtime_dispatch_with_exchange(pc); }
void runtime_dispatch_literal_branch(uint32_t pc) {
    runtime_dispatch_with_exchange(pc);
}
void runtime_dispatch_literal_call(uint32_t pc) {
    runtime_dispatch_with_exchange(pc);
}
void runtime_dispatch_literal_fallthrough(uint32_t pc) {
    runtime_dispatch_with_exchange(pc);
}
void runtime_dispatch_miss(uint32_t pc) {
    ++g_stats.dispatch_misses;
    std::fprintf(stderr, "runtime dispatch miss: pc=0x%08X", pc);
    nl_err();
}
void runtime_live_transfer_slow(uint32_t, uint32_t, uint32_t) {}
void runtime_trace_event_slow(uint32_t, uint32_t, uint32_t, uint32_t,
                              uint32_t) {}
void runtime_unimplemented_op(const char* op_name, uint32_t pc) {
    std::fprintf(stderr, "unimplemented op %s pc=0x%08X", op_name, pc);
    nl_err();
    std::abort();
}

// BIOS services go through the guest bus so a service that writes a device
// register still reaches the device model.
static uint32_t bios_mem_read(void *, uint32_t addr, unsigned width) {
    return width == 4u ? bus_read_u32_slow(addr) : bus_read_u16_slow(addr);
}

static void bios_mem_write(void *, uint32_t addr, unsigned width,
                           uint32_t value) {
    if (width == 4u)
        bus_write_u32_slow(addr, value);
    else
        bus_write_u16_slow(addr, (uint16_t)value);
}

// The generated bank calls this for every SWI with R15 already advanced past
// the instruction. A service the runtime models is executed here and the bank
// continues; anything else stays a recorded boundary and unwinds, exactly as
// before, so an unmodelled service is never guessed at.
void runtime_swi(uint32_t swi_imm) {
    dq_bios_mem mem{nullptr, bios_mem_read, bios_mem_write};
    if (dq_bios_swi(swi_imm, g_cpu.R, &mem)) {
        /* The emitter ends a function at its SWI, so the instruction after it
         * (here the thunk's `bx lr`) is emitted but unreachable from that
         * body. Hardware resumes at exactly that instruction once the service
         * returns, so resume the same bank entry there: the remaining
         * instruction executes for real (and is counted), the caller sees its
         * own return address, and nothing is skipped or double-counted. */
        const uint32_t resume = g_cpu.R[15] & ~1u;
        const unsigned thumb = (g_cpu.cpsr & CPSR_T_BIT) ? 1u : 0u;
        if (lookup_dispatch(resume, thumb)) {
            call_generated_at(resume | thumb);
        }
        return;
    }
    const uint32_t width = (g_cpu.cpsr & CPSR_T_BIT) ? 2u : 4u;
    const uint32_t next = g_cpu.R[15] & ~1u;
    record_service_boundary(swi_imm, next - width, next);
    g_nds_unwinding = 1;
}

}  // extern "C"

namespace {

struct GenResult {
    uint32_t r[16];
    uint32_t cpsr;
    uint32_t mem_hash;
    unsigned insn_count;
    bool completed;
};

struct RefResult {
    uint32_t r[16];
    uint32_t cpsr;
    uint32_t mem_hash;
    unsigned steps;
    bool completed;
};

void init_generated_bus() {
    g_busf_main.data = g_mem.data();
    g_busf_main.written = g_written.data();
    g_busf_main.gen = g_gen.data();
    g_busf_main.mask = kMainSize - 1u;
}

GenResult run_generated() {
    std::memset(g_written.data(), 0, g_written.size());
    std::memset(g_gen.data(), 0, g_gen.size() * sizeof(uint32_t));
    std::memset(&g_cpu, 0, sizeof(g_cpu));
    g_cpu.R[0] = kList;
    g_cpu.R[1] = 3;
    g_cpu.R[13] = kStack;
    g_cpu.R[14] = kSentinel;
    g_cpu.R[15] = g_start;
    g_cpu.cpsr = 0x10u;
    if (g_mln_loaded) {
        // The emulator's own pc and cpsr; unknown register contents (only r[15]
        // and cpsr are serialized for this transfer) stay at the harness's
        // seeds, and --oracle-tuple says so.
        for (unsigned r = 0; r < 15u; ++r) {
            g_cpu.R[r] = g_mln_regs[r];
        }
        g_cpu.R[15] = g_mln_pc;
        g_cpu.cpsr = g_mln_cpsr; /* packed word: mode in bits 0-4, T at 5 */
    }
    g_insn_count[0] = 0;
    g_insn_count[1] = 0;
    g_runtime_cycles = 0;
    g_return_stack.clear();
    g_stats = {};
    g_unmapped_io = false;
    dq_ds_io_init(&g_ds_io.regs);
    if (g_mln_irq_loaded) {
        dq_guest_irq_write_ime(&g_ds_io.regs.irq, g_mln_ime);
        dq_guest_irq_write_ie(&g_ds_io.regs.irq, g_mln_ie);
        dq_guest_irq_raise(&g_ds_io.regs.irq, g_mln_if);
    }
    dq_ds_io_set_dma_memory(&g_ds_io.regs, dma_read_cb, dma_write_cb,
                            &g_dma_gen);
    dq_ipc_enable_peer(&g_ds_io.regs.ipc);  // the reset path waits for this handshake
    // POSTFLG bit 0: a direct boot is already complete, like the runtime's seed.
    dq_ds_io_set_postflag(&g_ds_io.regs, DQ_DS_POSTFLG_BOOT_COMPLETE);
    g_unmapped_io_addr = 0;
    g_unmapped_io_pc = 0;
    g_service_boundary = false;
    g_service_swi = 0;
    g_service_swi_pc = 0;
    g_service_next_pc = 0;
    g_nds_unwinding = 0;
    g_step_limit_hit = false;
    init_generated_bus();
    if (g_mln_loaded) {
        std::memcpy(g_mem.data(), g_mln_ram, kMainSize);
    } else {
        fixture(g_mem.data());
    }
    g_cpu.banked_sp[2] = guest_irq_stack_from_image();

    const long long gen_t0 = harness_now_ns();
    call_generated_at(g_start);
    const long long gen_t1 = harness_now_ns();
    g_gen_run_ns = gen_t1 - gen_t0;
    /* A stop at an impossible PC is only explainable from the instructions that
     * led to it, so the ring is printed here, where the run has ended and the
     * ring still holds the last 32 (CTR-214). */
    if (g_irq_entry_enabled && g_unmapped_io && g_pc_ring_count != 0u) {
        pc_ring_dump("run stop");
    }

    GenResult out{};
    for (int i = 0; i < 16; ++i) out.r[i] = g_cpu.R[i];
    out.cpsr = g_cpu.cpsr;
    out.mem_hash = state_hash(g_mem.data(), g_mem.size(), g_itcm_gen.data(),
                              g_itcm_gen.size());
    out.insn_count = static_cast<unsigned>(g_insn_count[0]);
    out.completed = (g_stats.sentinel_dispatches > 0 || g_unmapped_io ||
                     g_service_boundary ||
                     (g_stop != 0u && (g_cpu.R[15] & ~1u) == (g_stop & ~1u))) &&
                    g_stats.bad_entries == 0 && g_stats.dispatch_misses == 0;
    return out;
}

GenResult run_switch_generated(uint32_t selector) {
    std::memset(g_written.data(), 0, g_written.size());
    std::memset(g_gen.data(), 0, g_gen.size() * sizeof(uint32_t));
    std::memset(&g_cpu, 0, sizeof(g_cpu));
    g_cpu.R[0] = kSwitchObject;
    g_cpu.R[1] = kSwitchIndex;
    g_cpu.R[2] = selector;
    g_cpu.R[13] = kStack;
    g_cpu.R[14] = kSentinel;
    g_cpu.R[15] = kSwitchStart;
    g_cpu.cpsr = 0x10u;
    g_insn_count[0] = 0;
    g_insn_count[1] = 0;
    g_runtime_cycles = 0;
    g_return_stack.clear();
    g_stats = {};
    init_generated_bus();
    fixture(g_mem.data());
    switch_fixture(g_mem.data());

    call_generated_at(kSwitchStart);

    GenResult out{};
    for (int i = 0; i < 16; ++i) out.r[i] = g_cpu.R[i];
    out.cpsr = g_cpu.cpsr;
    out.mem_hash = state_hash(g_mem.data(), g_mem.size(), g_itcm_gen.data(),
                              g_itcm_gen.size());
    out.insn_count = static_cast<unsigned>(g_insn_count[0]);
    out.completed = g_stats.sentinel_dispatches > 0 &&
                    g_stats.bad_entries == 0 && g_stats.dispatch_misses == 0;
    return out;
}

RefResult run_reference() {
    std::vector<uint8_t> mem(kMainSize);
    if (g_mln_loaded) {
        std::memcpy(mem.data(), g_mln_ram, kMainSize);
    } else {
        fixture(mem.data());
    }
    g_unmapped_io = false;
    dq_ds_io_init(&g_ds_io.regs);
    if (g_mln_irq_loaded) {
        dq_guest_irq_write_ime(&g_ds_io.regs.irq, g_mln_ime);
        dq_guest_irq_write_ie(&g_ds_io.regs.irq, g_mln_ie);
        dq_guest_irq_raise(&g_ds_io.regs.irq, g_mln_if);
    }
    dq_ipc_enable_peer(&g_ds_io.regs.ipc);  // the reset path waits for this handshake
    // POSTFLG bit 0: a direct boot is already complete, like the runtime's seed.
    dq_ds_io_set_postflag(&g_ds_io.regs, DQ_DS_POSTFLG_BOOT_COMPLETE);
    g_unmapped_io_addr = 0;
    g_unmapped_io_pc = 0;
    g_service_boundary = false;
    g_service_swi = 0;
    g_service_swi_pc = 0;
    g_service_next_pc = 0;
    RefBus bus;
    bus.mem = &mem;
    DmaView dma_view{true, &mem};
    dq_ds_io_set_dma_memory(&g_ds_io.regs, dma_read_cb, dma_write_cb,
                            &dma_view);

    armv4t::CPUState cpu{};
    cpu.R[0] = kList;
    cpu.R[1] = 3;
    cpu.R[13] = kStack;
    cpu.R[14] = kSentinel;
    cpu.R[15] = g_start;
    cpu.cpsr.mode = 0x10;
    cpu.thumb = false;
    if (g_mln_loaded) {
        for (unsigned r = 0; r < 15u; ++r) {
            cpu.R[r] = g_mln_regs[r];
        }
        cpu.R[15] = g_mln_pc;
        cpu.cpsr.mode = g_mln_cpsr & 0x1Fu;
        cpu.thumb = ((g_mln_cpsr >> 5) & 1u) != 0u;
        cpu.cpsr.n = ((g_mln_cpsr >> 31) & 1u) != 0u;
        cpu.cpsr.z = ((g_mln_cpsr >> 30) & 1u) != 0u;
        cpu.cpsr.c = ((g_mln_cpsr >> 29) & 1u) != 0u;
        cpu.cpsr.v = ((g_mln_cpsr >> 28) & 1u) != 0u;
    }
    cpu.banked_sp[armv4t::Bank_IRQ] = guest_irq_stack_from_image();

    unsigned steps = 0;
    while ((cpu.R[15] & ~1u) != (kSentinel & ~1u) &&
           !(g_stop != 0u && (cpu.R[15] & ~1u) == (g_stop & ~1u)) &&
           !g_unmapped_io && !g_service_boundary &&
           steps < g_step_limit) {
        if (g_irq_entry_enabled && (cpu.cpsr.mode & 0x1Fu) == 0x12u &&
            cpu.banked_lr[armv4t::Bank_IRQ] != 0u &&
            (cpu.R[15] & ~1u) == (cpu.banked_lr[armv4t::Bank_IRQ] & ~1u)) {
            ref_leave_irq(cpu);
            continue;  // the stub is not an executed instruction either
        }
        if (g_irq_entry_enabled && cpu.banked_sp[armv4t::Bank_IRQ] != 0u &&
            dq_guest_irq_deliverable(
                &g_ds_io.regs.irq,
                (uint32_t)(cpu.cpsr.mode & 0x1Fu) |
                    (cpu.cpsr.i ? DQ_CPSR_I_BIT : 0u))) {
            const uint32_t pending =
                g_ds_io.regs.irq.ie & dq_guest_irq_read_if(&g_ds_io.regs.irq);
            if (pending != 0u) {
                g_irq_ref_pc = cpu.R[15];
                g_irq_ref_steps = steps;
                ref_enter_irq(cpu, cpu.R[15],
                              bus.read32(DQ_GUEST_IRQ_HANDLER_PTR));
                continue;  // an exception is not an executed instruction
            }
        }
        // Decode in the state the CPU is in: the path now enters a THUMB BIOS
        // thunk, and decoding its halfwords as ARM words made the reference
        // execute data.
        const bool thumb = cpu.thumb;
        const uint32_t word = thumb ? bus.read16(cpu.R[15])
                                    : bus.read32(cpu.R[15]);
        const auto instr = thumb
            ? armv4t::ThumbDecoder::decode(static_cast<uint16_t>(word),
                                           cpu.R[15])
            : armv4t::ArmDecoder::decode(word, cpu.R[15]);
        if (instr.op == armv4t::IrOp::SWI) {
            // One implementation for both sides: the generated bank reaches
            // the same service through runtime_swi().
            dq_bios_mem mem{nullptr, bios_mem_read, bios_mem_write};
            const uint32_t next = instr.pc + (thumb ? 2u : 4u);
            if (dq_bios_swi(instr.swi_imm, cpu.R, &mem)) {
                cpu.R[15] = next;
                ++steps;
                continue;
            }
            // Unmodelled: finish the instruction (R15 = next PC) and stop,
            // without building a SVC frame the generated side never builds.
            record_service_boundary(instr.swi_imm, instr.pc, next);
            cpu.R[15] = next;
            ++steps;
            continue;
        }
        uint32_t cycles = 0;
        const auto res = armv4t::Interpreter::step(cpu, bus, instr, &cycles);
        if (res == armv4t::Interpreter::Result::Normal) {
            // The interpreter advanced PC itself.
        } else if (res == armv4t::Interpreter::Result::Branched) {
            // PC already set.
        } else {
            std::fprintf(stderr, "interpreter stopped: res=%u pc=0x%08X raw=0x%08X",
                         static_cast<unsigned>(res), cpu.R[15], word);
            nl_err();
            break;
        }
        ++steps;
    }

    RefResult out{};
    for (int i = 0; i < 16; ++i) out.r[i] = cpu.R[i];
    out.cpsr = ref_cpsr(cpu);
    out.mem_hash = state_hash(mem.data(), mem.size(), g_itcm_ref.data(),
                              g_itcm_ref.size());
    out.steps = steps;
    out.completed = (cpu.R[15] & ~1u) == (kSentinel & ~1u) ||
                    (g_stop != 0u &&
                     (cpu.R[15] & ~1u) == (g_stop & ~1u)) ||
                    g_unmapped_io || g_service_boundary;
    g_ref_mem = std::move(mem);
    return out;
}

GenResult run_const_generated() {
    std::memset(g_written.data(), 0, g_written.size());
    std::memset(g_gen.data(), 0, g_gen.size() * sizeof(uint32_t));
    std::memset(&g_cpu, 0, sizeof(g_cpu));
    g_cpu.R[13] = kStack;
    g_cpu.R[14] = kSentinel;
    g_cpu.R[15] = kConstStart;
    g_cpu.cpsr = 0x10u;
    g_insn_count[0] = 0;
    g_insn_count[1] = 0;
    g_runtime_cycles = 0;
    g_return_stack.clear();
    g_stats = {};
    init_generated_bus();
    fixture(g_mem.data());

    call_generated_at(kConstStart);

    GenResult out{};
    for (int i = 0; i < 16; ++i) out.r[i] = g_cpu.R[i];
    out.cpsr = g_cpu.cpsr;
    out.mem_hash = state_hash(g_mem.data(), g_mem.size(), g_itcm_gen.data(),
                              g_itcm_gen.size());
    out.insn_count = static_cast<unsigned>(g_insn_count[0]);
    out.completed = g_stats.sentinel_dispatches > 0 &&
                    g_stats.bad_entries == 0 && g_stats.dispatch_misses == 0;
    return out;
}

RefResult run_const_reference() {
    std::vector<uint8_t> mem(kMainSize);
    fixture(mem.data());
    RefBus bus;
    bus.mem = &mem;

    armv4t::CPUState cpu{};
    cpu.R[13] = kStack;
    cpu.R[14] = kSentinel;
    cpu.R[15] = kConstStart;
    cpu.cpsr.mode = 0x10;
    cpu.thumb = false;

    unsigned steps = 0;
    while ((cpu.R[15] & ~1u) != (kSentinel & ~1u) && steps < 1000) {
        const uint32_t word = bus.read32(cpu.R[15]);
        const auto instr = armv4t::ArmDecoder::decode(word, cpu.R[15]);
        uint32_t cycles = 0;
        const auto res = armv4t::Interpreter::step(cpu, bus, instr, &cycles);
        if (res == armv4t::Interpreter::Result::Normal) {
            // The interpreter advanced PC itself.
        } else if (res == armv4t::Interpreter::Result::Branched) {
            // PC already set.
        } else {
            std::fprintf(stderr, "const interpreter stopped: res=%u pc=0x%08X raw=0x%08X",
                         static_cast<unsigned>(res), cpu.R[15], word);
            nl_err();
            break;
        }
        ++steps;
    }

    RefResult out{};
    for (int i = 0; i < 16; ++i) out.r[i] = cpu.R[i];
    out.cpsr = ref_cpsr(cpu);
    out.mem_hash = state_hash(mem.data(), mem.size(), g_itcm_ref.data(),
                              g_itcm_ref.size());
    out.steps = steps;
    out.completed = (cpu.R[15] & ~1u) == (kSentinel & ~1u);
    g_ref_mem = std::move(mem);
    return out;
}

RefResult run_switch_reference(uint32_t selector) {
    std::vector<uint8_t> mem(kMainSize);
    fixture(mem.data());
    switch_fixture(mem.data());
    RefBus bus;
    bus.mem = &mem;

    armv4t::CPUState cpu{};
    cpu.R[0] = kSwitchObject;
    cpu.R[1] = kSwitchIndex;
    cpu.R[2] = selector;
    cpu.R[13] = kStack;
    cpu.R[14] = kSentinel;
    cpu.R[15] = kSwitchStart;
    cpu.cpsr.mode = 0x10;
    cpu.thumb = false;

    unsigned steps = 0;
    while ((cpu.R[15] & ~1u) != (kSentinel & ~1u) && steps < 1000) {
        const uint32_t word = bus.read32(cpu.R[15]);
        const auto instr = armv4t::ArmDecoder::decode(word, cpu.R[15]);
        uint32_t cycles = 0;
        const auto res = armv4t::Interpreter::step(cpu, bus, instr, &cycles);
        if (res == armv4t::Interpreter::Result::Normal) {
            // The interpreter advanced PC itself.
        } else if (res == armv4t::Interpreter::Result::Branched) {
            // PC already set.
        } else {
            std::fprintf(stderr, "switch interpreter stopped: res=%u pc=0x%08X raw=0x%08X",
                         static_cast<unsigned>(res), cpu.R[15], word);
            nl_err();
            break;
        }
        ++steps;
    }

    RefResult out{};
    for (int i = 0; i < 16; ++i) out.r[i] = cpu.R[i];
    out.cpsr = ref_cpsr(cpu);
    out.mem_hash = state_hash(mem.data(), mem.size(), g_itcm_ref.data(),
                              g_itcm_ref.size());
    out.steps = steps;
    out.completed = (cpu.R[15] & ~1u) == (kSentinel & ~1u);
    g_ref_mem = std::move(mem);
    return out;
}

uint32_t first_mem_diff() {
    for (uint32_t i = 0; i < kMainSize; ++i) {
        if (g_ref_mem.size() != kMainSize) break;
        if (g_ref_mem[i] != g_mem[i]) return kMainBase + i;
    }
    return 0;
}

int run_const_checks() {
    const GenResult gen = run_const_generated();
    const RefResult ref = run_const_reference();
    bool regs = gen.cpsr == ref.cpsr;
    for (int i = 0; i < 16; ++i) {
        if (gen.r[i] != ref.r[i]) regs = false;
    }
    const bool memory = gen.mem_hash == ref.mem_hash;
    const bool dispatch = g_stats.bad_entries == 0 &&
                          g_stats.dispatch_misses == 0;
    const bool completion = gen.completed && ref.completed;
    const bool insns = gen.insn_count == ref.steps;
    const bool pass = regs && memory && dispatch && completion && insns;
    std::printf("function[0x%08X]: r0=0x%08X ref_r0=0x%08X regs=%s cpsr=%s memory=%s dispatch=%s completion=%s insns=%s (%u/%u)",
                kConstStart, gen.r[0], ref.r[0],
                regs ? "PASS" : "FAIL",
                gen.cpsr == ref.cpsr ? "PASS" : "FAIL",
                memory ? "PASS" : "FAIL",
                dispatch ? "PASS" : "FAIL",
                completion ? "PASS" : "FAIL",
                insns ? "PASS" : "FAIL", gen.insn_count, ref.steps);
    nl_out();
    return pass ? 0 : 1;
}

int run_switch_checks() {
    bool all = true;
    for (uint32_t selector = 0; selector <= 8u; ++selector) {
        const GenResult gen = run_switch_generated(selector);
        const RefResult ref = run_switch_reference(selector);
        bool regs = gen.cpsr == ref.cpsr;
        for (int i = 0; i < 16; ++i) {
            if (gen.r[i] != ref.r[i]) regs = false;
        }
        const bool memory = gen.mem_hash == ref.mem_hash;
        const bool dispatch = g_stats.bad_entries == 0 &&
                              g_stats.dispatch_misses == 0;
        const bool completion = gen.completed && ref.completed;
        const bool insns = gen.insn_count == ref.steps;
        const bool pass = regs && memory && dispatch && completion && insns;
        std::printf("switch[%u]: r0=0x%08X ref_r0=0x%08X table=%u regs=%s cpsr=%s memory=%s dispatch=%s completion=%s insns=%s (%u/%u)",
                    selector, gen.r[0], ref.r[0], g_stats.table_entries,
                    regs ? "PASS" : "FAIL",
                    gen.cpsr == ref.cpsr ? "PASS" : "FAIL",
                    memory ? "PASS" : "FAIL",
                    dispatch ? "PASS" : "FAIL",
                    completion ? "PASS" : "FAIL",
                    insns ? "PASS" : "FAIL", gen.insn_count, ref.steps);
        nl_out();
        if (!regs) {
            for (int i = 0; i < 16; ++i) {
                if (gen.r[i] != ref.r[i]) {
                    std::printf("switch[%u]_first_register_diff=r%d gen=0x%08X ref=0x%08X",
                                selector, i, gen.r[i], ref.r[i]);
                    nl_out();
                    break;
                }
            }
        }
        if (!memory) {
            std::printf("switch[%u]_first_mem_diff=0x%08X", selector,
                        first_mem_diff());
            nl_out();
        }
        all = all && pass;
    }
    std::printf("switch: selectors=9 result=%s", all ? "PASS" : "FAIL");
    nl_out();
    return all ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s ARM9.bin [--check-switch|--check-function] [--start ADDR] [--stop ADDR] [--itcm PATH] [--card ROM] [--bios9 BIOS9.bin] [--irq-entry] [--oracle-tuple] [--mln STATE] [--inject-dispatch-miss]", argv[0]);
        nl_err();
        return 2;
    }
    g_arm9_image = argv[1];
    // The reset-path wrapper passes options through only where it knows
    // them, so the IRQ fixture is enabled by environment.
    for (int i = 2; i < argc; ++i) {
        if (std::strcmp(argv[i], "--check-switch") == 0) {
            return run_switch_checks();
        }
        if (std::strcmp(argv[i], "--check-function") == 0) {
            return run_const_checks();
        }
        if (std::strcmp(argv[i], "--mln") == 0 && i + 1 < argc) {
            const char* path = argv[++i];
            std::ifstream in(path, std::ios::binary | std::ios::ate);
            if (!in) {
                std::fprintf(stderr, "cannot open state: %s", path);
                nl_err();
                return 2;
            }
            const std::streamoff length = in.tellg();
            if (length <= 0 || length > static_cast<std::streamoff>(UINT32_MAX)) {
                std::fprintf(stderr, "bad state size: %s", path);
                nl_err();
                return 2;
            }
            g_mln_file.resize(static_cast<size_t>(length));
            in.seekg(0, std::ios::beg);
            in.read(reinterpret_cast<char*>(g_mln_file.data()), length);
            if (in.gcount() != length) {
                std::fprintf(stderr, "short read from state: %s", path);
                nl_err();
                return 2;
            }
            dq_mln state;
            dq_mln_error mln_err = DQ_MLN_ERR_SHORT;
            if (!dq_mln_parse(g_mln_file.data(), g_mln_file.size(), &state,
                              &mln_err)) {
                std::fprintf(stderr, "state refused: %s",
                             dq_mln_error_name(mln_err));
                nl_err();
                return 2;
            }
            dq_mln_arm9 cpu_words{};
            if (!dq_mln_arm9_cpu(&state, &cpu_words, &mln_err)) {
                std::fprintf(stderr, "state ARM9 refused: %s",
                             dq_mln_error_name(mln_err));
                nl_err();
                return 2;
            }
            uint32_t ram_size = 0u;
            if (!dq_mln_main_ram(&state, &g_mln_ram, &ram_size, &mln_err)) {
                std::fprintf(stderr, "state MainRAM refused: %s",
                             dq_mln_error_name(mln_err));
                nl_err();
                return 2;
            }
            if (ram_size != kMainSize) {
                std::fprintf(stderr, "state MainRAM is %u bytes, not %u",
                             ram_size, kMainSize);
                nl_err();
                return 2;
            }
            dq_mln_irq irq_state{};
            if (dq_mln_nds_irq(&state, &irq_state, &mln_err)) {
                g_mln_ime = irq_state.ime;
                g_mln_ie = irq_state.ie;
                g_mln_if = irq_state.iflags;
                g_mln_irq_loaded = true;
            } else {
                std::fprintf(stderr, "state IRQ refused: %s",
                             dq_mln_error_name(mln_err));
                nl_err();
                return 2;
            }
            g_mln_pc = cpu_words.pc_exec;
            g_mln_fetch = cpu_words.pc;
            g_mln_cpsr = cpu_words.cpsr;
            for (unsigned r = 0; r < 16u; ++r) {
                g_mln_regs[r] = cpu_words.regs[r];
            }
            g_mln_loaded = true;
            g_start = g_mln_pc;
            continue;
        }
        if (std::strcmp(argv[i], "--oracle-tuple") == 0) {
            g_oracle_tuple = true;
            continue;
        }
        if (std::strcmp(argv[i], "--irq-entry") == 0) {
            g_irq_entry_enabled = true;
            continue;
        }
        if (std::strcmp(argv[i], "--inject-dispatch-miss") == 0) {
            g_inject_dispatch_miss = true;
            continue;
        }
        if (std::strcmp(argv[i], "--start") == 0 && i + 1 < argc) {
            g_start = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 0));
            continue;
        }
        if (std::strcmp(argv[i], "--stop") == 0 && i + 1 < argc) {
            g_stop = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 0));
            continue;
        }
        if (std::strcmp(argv[i], "--steps") == 0 && i + 1 < argc) {
            g_step_limit = static_cast<unsigned>(std::strtoul(argv[++i], nullptr, 0));
            if (g_step_limit == 0u) {
                std::fprintf(stderr, "--steps needs a nonzero bound");
                nl_err();
                return 2;
            }
            continue;
        }
        if (std::strcmp(argv[i], "--itcm") == 0 && i + 1 < argc) {
            std::ifstream in(argv[++i], std::ios::binary);
            if (!in) {
                std::fprintf(stderr, "cannot open ITCM image: %s", argv[i]);
                nl_err();
                return 2;
            }
            g_itcm_image.assign(std::istreambuf_iterator<char>(in),
                                std::istreambuf_iterator<char>());
            if (g_itcm_image.empty() || g_itcm_image.size() > kItcmSize) {
                std::fprintf(stderr, "bad ITCM image: %s", argv[i]);
                nl_err();
                return 2;
            }
            continue;
        }
        if (std::strcmp(argv[i], "--card") == 0 && i + 1 < argc) {
            // The whole ROM is mapped: M2-220's header check reads the halfword
            // at 0x0801FFFE, which a 0x200-byte window cannot answer.
            const char* path = argv[++i];
            std::ifstream in(path, std::ios::binary | std::ios::ate);
            if (!in) {
                std::fprintf(stderr, "cannot open card image: %s", path);
                nl_err();
                return 2;
            }
            const std::streamoff length = in.tellg();
            if (length < static_cast<std::streamoff>(kCardHeaderSize) ||
                length > static_cast<std::streamoff>(UINT32_MAX)) {
                std::fprintf(stderr, "bad card image size: %s", path);
                nl_err();
                return 2;
            }
            in.seekg(0, std::ios::beg);
            g_card_image.resize(static_cast<size_t>(length));
            in.read(reinterpret_cast<char*>(g_card_image.data()), length);
            if (in.gcount() != length) {
                std::fprintf(stderr, "short read from card image: %s", path);
                nl_err();
                return 2;
            }
            g_card_size = static_cast<uint32_t>(length);
            continue;
        }
        if (std::strcmp(argv[i], "--bios9") == 0 && i + 1 < argc) {
            // The owner's 4 KiB ARM9 BIOS, mapped read-only at 0xFFFF0000.
            const char* path = argv[++i];
            std::ifstream in(path, std::ios::binary);
            if (!in) {
                std::fprintf(stderr, "cannot open bios9 image: %s", path);
                nl_err();
                return 2;
            }
            g_bios9_image.assign(std::istreambuf_iterator<char>(in),
                                 std::istreambuf_iterator<char>());
            if (g_bios9_image.size() != kBio9Size) {
                std::fprintf(stderr, "bad bios9 image size (want 4096): %s", path);
                nl_err();
                return 2;
            }
            continue;
        }
        std::fprintf(stderr, "unknown option: %s", argv[i]);
        nl_err();
        return 2;
    }

    const auto gen = run_generated();
    const auto ref = run_reference();

    std::printf("generated_ms: %.3f (host harness wall time for the generated half)",
                (double)g_gen_run_ns / 1e6);
    nl_err();
    std::printf("generated: r0=0x%08X r1=0x%08X r13=0x%08X r14=0x%08X r15=0x%08X cpsr=0x%08X insns=%u mem=%08X",
                gen.r[0], gen.r[1], gen.r[13], gen.r[14], gen.r[15],
                gen.cpsr, gen.insn_count, gen.mem_hash);
    nl_out();
    std::printf("reference: r0=0x%08X r1=0x%08X r13=0x%08X r14=0x%08X r15=0x%08X cpsr=0x%08X steps=%u mem=%08X",
                ref.r[0], ref.r[1], ref.r[13], ref.r[14], ref.r[15],
                ref.cpsr, ref.steps, ref.mem_hash);
    nl_out();
    std::printf("dispatch: table=%u entries=%u link=%u branch=%u fallthrough=%u exchange=%u sentinel=%u return_checks=%u returns=%u pushes=%u bad=%u misses=%u",
                g_dispatch_arm9_block_len, g_stats.table_entries,
                g_stats.link_calls, g_stats.branch_calls, g_stats.fallthroughs,
                g_stats.exchanges, g_stats.sentinel_dispatches,
                g_stats.return_checks, g_stats.returns, g_stats.pushes,
                g_stats.bad_entries, g_stats.dispatch_misses);
    nl_out();
    if (g_ds_io.regs.dma_transfers != 0u || g_ds_io.regs.dma_refusals != 0u) {
        std::printf("dma: transfers=%u units=%u refusals=%u refused=%s at=0x%08X w=%u",
                    g_ds_io.regs.dma_transfers, g_ds_io.regs.dma_units,
                    g_ds_io.regs.dma_refusals,
                    dq_ds_dma_refusal_name(g_ds_io.regs.dma_refused),
                    g_ds_io.regs.dma_refused_addr,
                    g_ds_io.regs.dma_refused_write ? 1u : 0u);
        nl_out();
    }
    // Say whether the read-only card window was supplied and how much of the
    // ROM it covers, so a run without --card cannot be mistaken for one in
    // which the card read succeeded.
    if (g_card_image.empty()) {
        std::printf("card: absent");
    } else {
        std::printf("card: header=0x08000000+%u", g_card_size);
    }
    nl_out();
    // Same for the BIOS window (M2-221).
    if (g_bios9_image.empty()) {
        std::printf("bios9: absent");
    } else {
        std::printf("bios9: mapped=0xFFFF0000+%u", kBio9Size);
    }
    nl_out();

    bool regs = gen.cpsr == ref.cpsr;
    for (int i = 0; i < 16; ++i)
        if (gen.r[i] != ref.r[i]) regs = false;
    const bool mem = gen.mem_hash == ref.mem_hash;
    const bool dispatch = g_stats.bad_entries == 0 &&
                          g_stats.dispatch_misses == 0;
    const bool completion = gen.completed && ref.completed;
    const bool insns = gen.insn_count == ref.steps;
    /* A bound is not completion, but it is a measured stop when both sides ran
     * to the same bound and arrived at the same PC with the same instruction
     * count. M2-206's bound is the only way a wait loop compiled into the bank
     * can be reported; this is the explicit verdict for that case, never a
     * silent substitute for a real terminal stop. */
    const bool gen_wait = g_step_limit_hit;
    const bool ref_wait = ref.steps >= g_step_limit;
    const bool wait_match = gen_wait && ref_wait && insns &&
                            ((gen.r[15] & ~1u) == (ref.r[15] & ~1u));
    if (g_unmapped_io) {
        std::printf("unmapped io: addr=0x%08X pc=0x%08X", g_unmapped_io_addr,
                    g_unmapped_io_pc);
        nl_out();
    }
    if (g_service_boundary) {
        // swi=/at= name the service; pc= is where both sides stop, which is
        // what the gate feeds back as --stop for the comparing run.
        std::printf("service boundary: swi=0x%02X at=0x%08X pc=0x%08X",
                    g_service_swi, g_service_swi_pc, g_service_next_pc);
        nl_out();
    }
    if (g_step_limit_hit) {
        /* A wait with no bounded exit: name the bound and the polling PC so the
         * stop is measured, not a hang. */
        std::printf("step limit: insns=%llu pc=0x%08X",
                    (unsigned long long)g_insn_count[0], g_cpu.R[15] & ~1u);
        nl_out();
        std::printf("wait: step-limit insns=%u pc=0x%08X", gen.insn_count,
                    gen.r[15] & ~1u);
        nl_out();
    }
    std::printf("irq: ie=0x%08X if=0x%08X ime=%u entry=%s irqs=%u t0=0x%04X",
                g_ds_io.regs.irq.ie, dq_guest_irq_read_if(&g_ds_io.regs.irq),
                g_ds_io.regs.irq.ime, g_irq_entry_enabled ? "on" : "off",
                g_irq_entries, g_ds_io.regs.irq.timers[0].counter);
    if (g_irq_entry_enabled) {
        std::printf(" gen_pc=0x%08X gen_at=%llu ref_pc=0x%08X ref_at=%u",
                    g_irq_gen_pc, g_irq_gen_insns, g_irq_ref_pc, g_irq_ref_steps);
    }
    /* Where the guest keeps its banked stacks (CTR-210). The reset path writes
     * SP in IRQ mode at 0x02000840, so an entry that pushes to 0xFFFFFFFC means
     * this bank did not keep that write. */
    std::printf(" sp=user:0x%08X svc:0x%08X irq:0x%08X sw_to_irq=%u",
                g_cpu.banked_sp[0], g_cpu.banked_sp[3], g_cpu.banked_sp[2],
                g_dbg_sw_to_irq);
    if (g_irq_verdict != DQ_GUEST_IRQ_ENTERED) {
        std::printf(" refused=%s", dq_guest_irq_entry_name(g_irq_verdict));
    }
    nl_err();
    std::printf("ipc: sent=%u taken=%u send=%u dropped=%u",
                g_ds_io.regs.ipc.words_sent, g_ds_io.regs.ipc.peer_words_taken,
                g_ds_io.regs.ipc.send_count, g_ds_io.regs.ipc.words_dropped_full);
    nl_err();
    std::printf("compare: registers=%s cpsr=%s memory=%s dispatch=%s completion=%s wait=%s insns=%s (%u/%u)",
                regs ? "PASS" : "FAIL", gen.cpsr == ref.cpsr ? "PASS" : "FAIL",
                mem ? "PASS" : "FAIL", dispatch ? "PASS" : "FAIL",
                completion ? "PASS" : "FAIL",
                wait_match ? "PASS" : ((gen_wait || ref_wait) ? "FAIL" : "n/a"),
                insns ? "PASS" : "FAIL", gen.insn_count, ref.steps);
    nl_out();
    if (!regs) {
        for (int i = 0; i < 16; ++i)
            if (gen.r[i] != ref.r[i])
                std::printf("first_register_diff=r%d gen=0x%08X ref=0x%08X",
                            i, gen.r[i], ref.r[i]), nl_out();
        if (gen.cpsr != ref.cpsr)
            std::printf("cpsr_diff gen=0x%08X ref=0x%08X", gen.cpsr, ref.cpsr),
                nl_out();
    }
    if (!mem) {
        std::printf("first_mem_diff=0x%08X", first_mem_diff());
        nl_out();
    }
    if (g_mln_loaded) {
        std::printf("mln irq: ime=0x%08X ie=0x%08X if=0x%08X (index 0, NDSG)",
                    g_mln_ime, g_mln_ie, g_mln_if);
        nl_out();
        std::printf("mln: exec=0x%08X fetch=0x%08X cpsr=0x%08X lr=0x%08X "
                    "sp=0x%08X mainram-bytes=%u started-at=0x%08X "
                    "(exec = R[15] - %u, melonDS src/ARM.cpp)",
                    g_mln_pc, g_mln_fetch, g_mln_cpsr, g_mln_regs[14],
                    g_mln_regs[13], kMainSize, g_start,
                    (g_mln_cpsr & 0x20u) != 0u ? 2u : 4u);
        nl_out();
    }
    if (g_oracle_tuple) {
        /* The native tuple for the differential (TASKS CTR-228/229): the same
         * fields dq_oracle_compare takes, computed by the harness that owns the
         * guest memory. Host evidence, never hardware. */
        const uint32_t ram = dq_fnv1a(g_mem.data(), g_mem.size());
        std::printf("oracle: pc=0x%08X cpsr=0x%08X mainram-bytes=%u "
                    "mainram-fnv1a=0x%08X",
                    gen.r[15], gen.cpsr, (unsigned)g_mem.size(), ram);
        nl_out();
    }
    return (regs && mem && dispatch && insns && (completion || wait_match)) ? 0
                                                                             : 1;
}
