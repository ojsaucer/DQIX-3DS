// M2 bridge replay: run one generated bank through dq_runtime on the shared
// ArmCpuState storage and compare it with the reference IR interpreter.
//
// This is host evidence only. It does not boot the game, model interrupts or
// timing, or prove anything about target execution.
//
// Coverage has two parts:
//   1. the ten recorded CTR-016 cases (start plus the nine func_0208da18
//      switch selectors), unchanged;
//   2. every function emitted into the bank, entered at its own entry address
//      with two uniform, caller-supplied fixtures. Function entries are
//      discovered from the dispatch table itself (the lowest address of each
//      generated body), so the list cannot drift from the emitted bank.
//
// A dispatch miss is the documented edge of a generated bank: by default it
// is a recorded skip. `--fallback interpreter` (default `none`) continues
// the trace instead: the reference interpreter runs from the transfer point
// until the guest returns to a banked PC, then the bridge resumes there.
// The fallback is bounded and the summary marks the run `mode=mixed`, so a
// mixed run can never be quoted as a pure bridge replay; the reference is
// never the bridge, and a mixed run is host evidence only.
//
// Each case runs twice: through the bridge, and through the reference IR
// interpreter, on identical memory and registers. Results are classified as
// executed (both reached the stop sentinel), fault parity (both stopped at the
// same instruction on a structural fault), bounded (both hit the same
// instruction limit), skipped (recorded, with a reason) or FAIL. A skip keeps
// the run passing only because it is printed with its reason and counted; it is
// never silent and never a substitute for a comparison.
//
// The reference bus rejects addresses outside the 4 MiB window instead of
// mirroring them, so an out-of-window access stops both sides at the same
// instruction. Without that, a bridge fault would be compared against a
// silently wrapped reference read and the mismatch would be meaningless.
//
// The generated bank is not part of the repository: pass the directory emitted
// by tools/ctr016/check_exact_size_boundary.sh --keep. Build with
// scripts/check_m2_replay.sh.
#include "runtime_arm.h"

#include "arm_decode.h"
#include "interpreter.h"

#include "dqix3ds/cpu_abi.h"
#include "dqix3ds/generated_runtime.h"
#include "dqix3ds/guest_cpu.h"
#include "dqix3ds/memory.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <set>
#include <vector>

namespace {

constexpr uint32_t kMainBase = 0x02000000u;
constexpr uint32_t kMainSize = 0x00400000u;  // DS main RAM: 4 MiB
constexpr uint32_t kList = 0x02100000u;
constexpr uint32_t kRecords = 0x02100100u;
constexpr uint32_t kStack = 0x022FFF00u;
constexpr uint32_t kStart = 0x0208D9E8u;
constexpr uint32_t kSwitchStart = 0x0208DA18u;
constexpr uint32_t kSwitchObject = 0x02110000u;
constexpr uint32_t kSwitchRecords = 0x02111000u;
constexpr uint32_t kSwitchValues = 0x02112000u;
constexpr uint32_t kSwitchIndex = 12u;
constexpr uint32_t kSentinel = 0xDEADBEEFu;

// Both sides stop at the same instruction count, so a function that does not
// terminate is a recorded "bounded" case rather than a hang.
constexpr uint32_t kInsnLimit = 4000u;

// The recorded CTR-016 wide-bank manifest; a different bank must not be
// silently reported as full per-function coverage.
constexpr unsigned kExpectedFunctions = 27u;

// Defaults are the recorded ARM9 wide bank. An overlay bank passes
// `--load-address` and `--expected-functions` (with `--overlay`): the ten
// recorded CTR-016 cases name ARM9 addresses, so they are not run against
// an overlay, whose own functions are entered at their own entries.
uint32_t g_load_address = kMainBase;
unsigned g_expected_functions = kExpectedFunctions;
bool g_overlay_mode = false;

// `--fallback interpreter` turns the bank edge into a reference segment
// instead of a skip. Default off, so the recorded behaviour is unchanged.
enum class FallbackMode { None, Interpreter };
FallbackMode g_fallback = FallbackMode::None;
unsigned g_fallback_step_limit = 2000u;   // reference steps past the bank
unsigned g_fallback_segment_limit = 32u;   // bridge resumes per trace

// `--fixture resume|mismatch|gaveup` is a self-contained test of the resume
// path: a hand-written bank plus a 0x30-byte image built here, never game
// bytes or generated game code. The recorded fixtures cannot exercise a
// resume because their computed targets are not valid code. Default off, and
// every fixture run prints `fixture=<name>` in the summary so it can never be
// quoted as evidence.
enum class SelfFixture { None, Resume, Mismatch, GaveUp };
SelfFixture g_self_fixture = SelfFixture::None;

const char *self_fixture_name() {
    switch (g_self_fixture) {
        case SelfFixture::Resume:
            return "resume";
        case SelfFixture::Mismatch:
            return "mismatch";
        case SelfFixture::GaveUp:
            return "gaveup";
        case SelfFixture::None:
            break;
    }
    return "none";
}

const char *g_arm9_image = nullptr;

// `--load ADDR:PATH` loads further images at their own addresses, so a
// computed target inside one of them is real memory rather than an unmapped
// address. It is not a claim about which overlay the game maps: several
// overlays share one load base, so loading a chosen one there would be a
// guess, not evidence.
struct ExtraImage {
    uint32_t addr;
    std::string path;
    std::vector<uint8_t> bytes;
};
std::vector<ExtraImage> g_extra_images;

uint8_t g_ram[kMainSize];
dq_bus g_bus;
dq_runtime g_rt;

uint8_t *mem_at(uint8_t *base, uint32_t addr) {
    return base + ((addr - kMainBase) & (kMainSize - 1u));
}

void put32(uint8_t *mem, uint32_t addr, uint32_t value) {
    std::memcpy(mem_at(mem, addr), &value, 4);
}

void put16(uint8_t *mem, uint32_t addr, uint16_t value) {
    std::memcpy(mem_at(mem, addr), &value, 2);
}

uint32_t fnv1a(const uint8_t *data, size_t n) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; ++i) {
        h ^= data[i];
        h *= 16777619u;
    }
    return h;
}

// The self-fixture image (tests only): 0x02000000 `b 0x02000020`,
// 0x02000004 `bx lr`, 0x02000008 `mov r0,#7`, 0x0200000C `bx lr`,
// 0x02000010 `bx lr`, and at 0x02000020 `b 0x02000008` (a self-loop in
// the gave-up variant, so the fallback can never resume).
const std::vector<uint8_t> &self_fixture_image() {
    static std::vector<uint8_t> image;
    // The negative control runs a mismatch fixture inside the same process,
    // so the image is rebuilt when the fixture changes; caching the first
    // one made the gave-up variant silently reuse the resume variant.
    static SelfFixture built = SelfFixture::None;
    if (built == g_self_fixture && !image.empty()) {
        return image;
    }
    const uint32_t words[12] = {
        0xEA000006u, 0xE12FFF1Eu, 0xE3A00007u, 0xE12FFF1Eu,
        0xE12FFF1Eu, 0u,         0u,         0u,
        g_self_fixture == SelfFixture::GaveUp ? 0xEAFFFFFEu : 0xEAFFFFF8u,
        0u,         0u,         0u,
    };
    image.resize(sizeof words);
    std::memcpy(image.data(), words, sizeof words);
    built = g_self_fixture;
    return image;
}

const std::vector<uint8_t> &arm9_image() {
    if (g_self_fixture != SelfFixture::None) {
        return self_fixture_image();
    }
    static std::vector<uint8_t> image;
    if (!image.empty()) {
        return image;
    }
    if (!g_arm9_image) {
        std::fprintf(stderr, "missing ARM9 image path\n");
        std::exit(2);
    }
    std::ifstream in(g_arm9_image, std::ios::binary);
    if (!in) {
        std::fprintf(stderr, "cannot open ARM9 image: %s\n", g_arm9_image);
        std::exit(2);
    }
    image.assign(std::istreambuf_iterator<char>(in),
                 std::istreambuf_iterator<char>());
    if (image.empty() || image.size() > kMainSize) {
        std::fprintf(stderr, "ARM9 image is empty or larger than 4 MiB\n");
        std::exit(2);
    }
    if (g_load_address < kMainBase ||
        g_load_address - kMainBase + image.size() > kMainSize) {
        std::fprintf(stderr,
                     "image at 0x%08X does not fit the 4 MiB guest window\n",
                     g_load_address);
        std::exit(2);
    }
    return image;
}

bool ranges_overlap(uint32_t a, size_t an, uint32_t b, size_t bn) {
    return a < b + bn && b < a + an;
}

bool inside_extra_image(uint32_t addr) {
    for (const auto &extra : g_extra_images) {
        if (addr >= extra.addr && addr - extra.addr < extra.bytes.size()) {
            return true;
        }
    }
    return false;
}

void load_extra_images() {
    if (g_extra_images.empty()) {
        return;
    }
    const auto &primary = arm9_image();
    for (auto &extra : g_extra_images) {
        std::ifstream in(extra.path, std::ios::binary);
        if (!in) {
            std::fprintf(stderr, "cannot open --load image: %s\n",
                         extra.path.c_str());
            std::exit(2);
        }
        extra.bytes.assign(std::istreambuf_iterator<char>(in),
                           std::istreambuf_iterator<char>());
        if (extra.bytes.empty() || extra.bytes.size() % 4u != 0) {
            std::fprintf(stderr,
                         "--load image %s is empty or not 4-byte aligned\n",
                         extra.path.c_str());
            std::exit(2);
        }
        if (extra.addr % 4u != 0) {
            std::fprintf(stderr,
                         "--load address 0x%08X is not 4-byte aligned\n",
                         extra.addr);
            std::exit(2);
        }
        if (extra.addr < kMainBase ||
            extra.addr - kMainBase + extra.bytes.size() > kMainSize) {
            std::fprintf(stderr,
                         "--load image at 0x%08X does not fit the 4 MiB "
                         "guest window\n",
                         extra.addr);
            std::exit(2);
        }
        if (ranges_overlap(extra.addr, extra.bytes.size(), g_load_address,
                           primary.size())) {
            std::fprintf(stderr,
                         "--load image 0x%08X-0x%08X overlaps the primary "
                         "image 0x%08X-0x%08X\n",
                         extra.addr,
                         static_cast<unsigned>(extra.addr + extra.bytes.size()),
                         g_load_address,
                         static_cast<unsigned>(g_load_address + primary.size()));
            std::exit(2);
        }
    }
    for (size_t i = 0; i < g_extra_images.size(); ++i) {
        for (size_t j = i + 1; j < g_extra_images.size(); ++j) {
            const auto &a = g_extra_images[i];
            const auto &b = g_extra_images[j];
            if (ranges_overlap(a.addr, a.bytes.size(), b.addr,
                               b.bytes.size())) {
                std::fprintf(stderr, "--load images %s and %s overlap\n",
                             a.path.c_str(), b.path.c_str());
                std::exit(2);
            }
        }
    }
}

// `perturb` alters one byte of the loaded image in this copy only: the
// negative control compares a normal bridge run with a perturbed reference,
// so a comparator that ignores the input cannot pass it. A register
// perturbation is not enough: a case can read no argument the fixture
// controls, and then the control would be vacuous.
void fixture(uint8_t *mem, bool perturb, uint32_t entry) {
    std::memset(mem, 0, kMainSize);
    const auto &image = arm9_image();
    // The image sits at its own load address: the ARM9 at 0x02000000, an
    // overlay at the address its loader copies it to.
    std::memcpy(mem + (g_load_address - kMainBase), image.data(),
                image.size());
    // Extra images load at their own addresses; anything the synthetic
    // fixture writes below still wins, as it does over the primary image.
    for (const auto &extra : g_extra_images) {
        std::memcpy(mem + (extra.addr - kMainBase), extra.bytes.data(),
                    extra.bytes.size());
    }
    if (perturb) {
        // Perturb the case's entry instruction, not the image base: the
        // base may be code the case never reaches.
        const uint32_t offset = entry - kMainBase;
        if (offset < kMainSize && (entry & ~1u) != (kSentinel & ~1u)) {
            mem[offset] ^= 0xFFu;
        }
    }

    put32(mem, kList, kRecords);
    put16(mem, kList + 4, 4);
    for (int i = 0; i < 4; ++i) {
        put16(mem, kRecords + i * 24, static_cast<uint16_t>(i + 1));
        put32(mem, kRecords + i * 24 + 4, 0x10u * static_cast<uint32_t>(i + 1));
    }
}

// Synthetic only: a 24-byte record table whose +12 pointers all reach one
// eight-word value block. No guest data is used.
void switch_fixture(uint8_t *mem) {
    put32(mem, kSwitchObject, kSwitchRecords);
    put16(mem, kSwitchObject + 4, 4);
    for (uint32_t i = 0; i < 4; ++i) {
        put16(mem, kSwitchRecords + i * 24, static_cast<uint16_t>(10u + i));
        put32(mem, kSwitchRecords + i * 24 + 12, kSwitchValues);
    }
    for (uint32_t i = 0; i < 8; ++i) {
        put32(mem, kSwitchValues + i * 4, 0x500u + i);
    }
}

// A uniform caller state. Two profiles are used for every function so no case
// is hand-tuned to the function it enters.
struct Fixture {
    const char *name;
    uint32_t r0;
    uint32_t r1;
    uint32_t r2;
    uint32_t r3;
    bool switch_object;
    bool perturb = false;  // reference-side negative control only
};

const Fixture kFixtures[] = {
    {"base", kList, 3u, 0u, 0u, false},
    {"zero", 0u, 0u, 0u, 0u, false},
};

// Guest state captured at the moment an instruction fails, on either side.
// After a bus fault the generated body keeps running to the next yield point,
// so registers written by the faulting instruction (with a fabricated zero from
// the failed read) are not part of any meaningful comparison. The fault point
// is.
struct FaultInfo {
    bool valid = false;
    bool dispatch = false;
    uint32_t pc = 0;
    uint32_t addr = 0;
    uint32_t r[16] = {};
    uint32_t cpsr = 0;
    uint32_t mem_hash = 0;
};

struct Snapshot {
    uint32_t r[16];
    uint32_t cpsr;
    uint32_t mem_hash;
    unsigned insns;
    bool completed;
    const char *failure;
    FaultInfo fault;
    // Fallback accounting: zero for a pure bridge run.
    unsigned fallback_steps = 0;
    unsigned fallback_segments = 0;
    unsigned fallback_functions = 0;
    unsigned fallback_resumes = 0;
    bool fallback_limit = false;
    // The fallback ran but never returned to a banked PC: the case is a
    // recorded skip, never a comparison and never a mismatch.
    bool fallback_gave_up = false;
};

Snapshot snapshot_of(const dq_guest_cpu *cpu, const uint8_t *mem,
                     const char *failure, const FaultInfo &fault) {
    Snapshot out{};
    for (int i = 0; i < 16; ++i) {
        out.r[i] = cpu->r[i];
    }
    out.cpsr = cpu->cpsr;
    out.mem_hash = fnv1a(mem, kMainSize);
    out.insns = static_cast<unsigned>(g_insn_count[0]);
    out.failure = failure;
    out.completed = failure == nullptr;
    out.fault = fault;
    return out;
}

}  // namespace

// ── generated-code ABI ────────────────────────────────────────────────
// Exactly the symbols llvm-nm reports undefined for this bank; nothing is
// invented beyond that set.
extern "C" {

ArmCpuState g_cpu{};
NdsCpu g_nds_active = NDS_ARM9;
uint64_t g_insn_count[2]{};
uint32_t g_insn_hook_armed = 0;
uint32_t g_runtime_deep_trace = 1;  // slow bus path, as the bridge requires
unsigned long long g_runtime_cycles = 0;
unsigned long long g_nds_fast_limit = 0;
unsigned char g_nds_unwinding = 0;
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

extern const NdsDispatchEntry g_dispatch_arm9_block[];
extern const unsigned g_dispatch_arm9_block_len;

}  // extern "C"

// The bank's type and the bridge's view must be the same object.
DQ_CPU_ABI_ASSERT(ArmCpuState);

namespace {

FaultInfo g_fault;

void capture_fault(bool dispatch, uint32_t pc, uint32_t addr) {
    if (g_fault.valid) {
        return;
    }
    g_fault.valid = true;
    g_fault.dispatch = dispatch;
    g_fault.pc = pc;
    g_fault.addr = addr;
    for (int i = 0; i < 16; ++i) {
        g_fault.r[i] = g_cpu.R[i];
    }
    g_fault.cpsr = g_cpu.cpsr;
    g_fault.mem_hash = fnv1a(g_ram, kMainSize);
}

}  // namespace

namespace {

// The self-fixture bank (tests only). Its bodies have the generated shape:
// a transfer goes through `runtime_dispatch`, and a stop goes through the
// same sentinel the harness arms LR with.
// A generated body counts each guest instruction it starts, writes PC and
// the T bit for a `bx`, then transfers through the runtime: these fixture
// bodies do exactly that, so their counts and stop state are comparable.
void fixture_stop(void) {
    ++g_insn_count[0];
    // The interpreter leaves PC at the aligned sentinel; matching it here
    // keeps the comparison about state, not about the sentinel's low bit.
    g_cpu.R[15] = kSentinel & ~1u;
    g_cpu.cpsr |= 0x20u;  // branch to an odd address: T set
    runtime_dispatch(kSentinel);
}

void fixture_a(void) {
    ++g_insn_count[0];  // b 0x02000020
    runtime_dispatch(0x02000020u);
}
void fixture_b(void) {
    ++g_insn_count[0];  // mov r0,#7
    g_cpu.R[0] = 7u;
    fixture_stop();
}
void fixture_b_mismatch(void) {
    ++g_insn_count[0];  // mov r0,#8: deliberate disagreement
    g_cpu.R[0] = 8u;
    fixture_stop();
}
void fixture_c(void) { fixture_stop(); }

bool bank_lookup(void *context, uint32_t addr, unsigned thumb,
                 void (**out_fn)(void)) {
    (void)context;
    if (g_self_fixture != SelfFixture::None) {
        if (thumb != 0u) {
            return false;
        }
        switch (addr) {
            case 0x02000000u:
                *out_fn = fixture_a;
                return true;
            case 0x02000008u:
                *out_fn = g_self_fixture == SelfFixture::Mismatch
                              ? fixture_b_mismatch
                              : fixture_b;
                return true;
            case 0x02000010u:
                *out_fn = fixture_c;
                return true;
            default:
                return false;
        }
    }
    for (unsigned i = 0; i < g_dispatch_arm9_block_len; ++i) {
        const NdsDispatchEntry &entry = g_dispatch_arm9_block[i];
        if (entry.addr != addr || entry.thumb != thumb) {
            continue;
        }
        if (entry.validation != nullptr) {
            return false;  // no target-side validator yet: refuse, never trust
        }
        *out_fn = entry.fn;
        return true;
    }
    return false;
}

// The count is filled in by `bind_runtime`: the self-fixture bank exists
// only in this driver and never in the linked bank, so the linked length is
// not its count.
dq_generated_bank g_bank = {
    "ctr016-wide",
    &bank_lookup,
    nullptr,
    0u,
};

bool bind_runtime() {
    dq_guest_cpu *view = dq_cpu_bind(&g_cpu);
    if (!view) {
        std::fprintf(stderr, "cpu bind rejected cpsr=0x%08X\n", g_cpu.cpsr);
        return false;
    }
    if (!dq_runtime_init(&g_rt, view, &g_bus)) {
        return false;
    }
    g_bank.count = g_self_fixture != SelfFixture::None
                       ? 3u
                       : static_cast<unsigned>(g_dispatch_arm9_block_len);
    if (!dq_runtime_register_bank(&g_rt, &g_bank)) {
        return false;
    }
    dq_runtime_set_instruction_budget(&g_rt, kInsnLimit);
    return true;
}

// Every emitted body owns a contiguous run of dispatch rows, so the first row
// of each run is that body's entry address.
std::vector<uint32_t> function_entries() {
    if (g_self_fixture != SelfFixture::None) {
        return {0x02000000u, 0x02000008u, 0x02000010u};
    }
    std::vector<uint32_t> entries;
    std::set<const void *> bodies;
    void (*previous)(void) = nullptr;
    for (unsigned i = 0; i < g_dispatch_arm9_block_len; ++i) {
        const NdsDispatchEntry &entry = g_dispatch_arm9_block[i];
        if (i == 0 || entry.fn != previous) {
            entries.push_back(entry.addr);
            bodies.insert(reinterpret_cast<const void *>(entry.fn));
            previous = entry.fn;
        }
    }
    if (bodies.size() != entries.size()) {
        std::fprintf(stderr,
                     "bank layout is not one contiguous row run per body: "
                     "%zu bodies, %zu runs\n",
                     bodies.size(), entries.size());
        std::exit(2);
    }
    return entries;
}

}  // namespace

extern "C" {

uint32_t bus_read_u32_slow(uint32_t addr) {
    uint32_t value = 0;
    if (!dq_bus_read32(&g_bus, addr, &value)) {
        capture_fault(false, g_cpu.R[15], addr);
        dq_runtime_bus_fault(&g_rt, addr, 32, false);
    }
    return value;
}

uint16_t bus_read_u16_slow(uint32_t addr) {
    uint16_t value = 0;
    if (!dq_bus_read16(&g_bus, addr, &value)) {
        capture_fault(false, g_cpu.R[15], addr);
        dq_runtime_bus_fault(&g_rt, addr, 16, false);
    }
    return value;
}

uint8_t bus_read_u8_slow(uint32_t addr) {
    uint8_t value = 0;
    if (!dq_bus_read8(&g_bus, addr, &value)) {
        capture_fault(false, g_cpu.R[15], addr);
        dq_runtime_bus_fault(&g_rt, addr, 8, false);
    }
    return value;
}

void bus_write_u32_slow(uint32_t addr, uint32_t value) {
    if (!dq_bus_write32(&g_bus, addr, value)) {
        capture_fault(false, g_cpu.R[15], addr);
        dq_runtime_bus_fault(&g_rt, addr, 32, true);
    }
}

void bus_write_u16_slow(uint32_t addr, uint16_t value) {
    if (!dq_bus_write16(&g_bus, addr, value)) {
        capture_fault(false, g_cpu.R[15], addr);
        dq_runtime_bus_fault(&g_rt, addr, 16, true);
    }
}

void bus_write_u8_slow(uint32_t addr, uint8_t value) {
    if (!dq_bus_write8(&g_bus, addr, value)) {
        capture_fault(false, g_cpu.R[15], addr);
        dq_runtime_bus_fault(&g_rt, addr, 8, true);
    }
}

// Test-only stop: the fixture returns to LR = 0xDEADBEEF, which is not a guest
// address. The bridge never reserves this value; only this host driver turns it
// into an explicit stop request (see M2_RUNTIME.md section 2.4).
static bool is_stop_pc(uint32_t pc) {
    return (pc & ~1u) == (kSentinel & ~1u);
}

// Records the transfer state before the bridge resolves the target, so a miss
// can be reported with the registers that produced it. A generated body always
// returns immediately after a dispatch call, so nothing else runs first.
static void capture_if_unresolved(uint32_t pc) {
    void (*fn)(void) = nullptr;
    if (!bank_lookup(nullptr, pc & ~1u, pc & 1u, &fn)) {
        capture_fault(true, g_cpu.R[15], pc & ~1u);
    }
}

void runtime_dispatch(uint32_t pc) {
    if (is_stop_pc(pc)) {
        dq_runtime_request_stop(&g_rt);
        return;
    }
    capture_if_unresolved(pc);
    dq_runtime_dispatch(&g_rt, pc, true);
}

void runtime_dispatch_with_exchange(uint32_t pc) {
    if (is_stop_pc(pc)) {
        dq_runtime_request_stop(&g_rt);
        return;
    }
    capture_if_unresolved(pc);
    dq_runtime_dispatch(&g_rt, pc, true);
}

void runtime_dispatch_bad_entry(uint32_t pc) {
    capture_fault(true, pc, pc & ~1u);
    dq_runtime_dispatch_fault(&g_rt, pc);
}

void runtime_dispatch_miss(uint32_t pc) {
    capture_fault(true, pc, pc & ~1u);
    dq_runtime_dispatch_fault(&g_rt, pc);
}

void runtime_link_call(NdsLinkSlot *slot) {
    if (!slot) {
        return;
    }
    capture_if_unresolved(slot->target_pc);
    dq_runtime_dispatch(&g_rt, slot->target_pc, true);
}

void runtime_link_branch(NdsLinkSlot *slot) {
    if (!slot) {
        return;
    }
    capture_if_unresolved(slot->target_pc);
    dq_runtime_dispatch(&g_rt, slot->target_pc, true);
}

void runtime_link_fallthrough(NdsLinkSlot *slot) {
    if (!slot) {
        return;
    }
    capture_if_unresolved(slot->target_pc);
    dq_runtime_dispatch(&g_rt, slot->target_pc, true);
}

void runtime_call_push_return(uint32_t return_pc) {
    dq_runtime_call_push(&g_rt, return_pc);
}

int runtime_call_should_return(uint32_t target_pc) {
    return dq_runtime_call_should_return(&g_rt, target_pc) ? 1 : 0;
}

void runtime_call_cancel_return(uint32_t return_pc) {
    dq_runtime_call_cancel(&g_rt, return_pc);
}

bool runtime_should_yield_slow(void) {
    g_rt.insns = static_cast<uint32_t>(g_insn_count[0]);
    return dq_runtime_should_yield(&g_rt);
}

bool runtime_slice_yield(void) { return false; }
void runtime_insn_slow(void) {}
void runtime_tick_slow(uint32_t cycles) { g_runtime_cycles += cycles; }
void runtime_note_code_write_pages(const uint32_t *, uint32_t) {}
void runtime_note_live_write(uint32_t, uint32_t, uint32_t, uint32_t) {}
void runtime_trace_event_slow(uint32_t, uint32_t, uint32_t, uint32_t,
                              uint32_t) {}

uint32_t runtime_mem_cycles_slow(uint32_t, uint32_t, uint32_t) { return 1; }
uint32_t runtime_mul_cycles(uint32_t, uint32_t, uint32_t) { return 1; }
uint32_t runtime_code_cycles(uint32_t) { return 1; }
uint32_t arm9_refill_cycles(uint32_t) { return 3; }
uint32_t arm7_refill_cycles(uint32_t) { return 3; }
uint32_t arm7_cycle_combine(uint32_t flat, uint32_t num_d, uint32_t, uint32_t) {
    return flat + num_d;
}

}  // extern "C"

namespace {

// Thrown by the reference bus when an access leaves the 4 MiB window. It is
// the reference-side equivalent of the bridge's bus fault: the instruction is
// abandoned instead of reading wrapped bytes.
struct OutOfWindow {
    uint32_t addr;
};

struct RefBus final : armv4t::Bus {
    std::vector<uint8_t> *mem = nullptr;

    uint8_t *at(uint32_t addr) {
        if (addr < kMainBase || addr - kMainBase >= kMainSize) {
            throw OutOfWindow{addr};
        }
        return mem->data() + (addr - kMainBase);
    }
    uint8_t read8(uint32_t addr) override { return *at(addr); }
    uint16_t read16(uint32_t addr) override {
        uint16_t v;
        std::memcpy(&v, at(addr), 2);
        return v;
    }
    uint32_t read32(uint32_t addr) override {
        uint32_t v;
        std::memcpy(&v, at(addr), 4);
        return v;
    }
    void write8(uint32_t addr, uint8_t v) override { *at(addr) = v; }
    void write16(uint32_t addr, uint16_t v) override {
        std::memcpy(at(addr), &v, 2);
    }
    void write32(uint32_t addr, uint32_t v) override {
        std::memcpy(at(addr), &v, 4);
    }
};

void prepare(const Fixture &fx, uint32_t pc) {
    g_fault = FaultInfo{};
    fixture(g_ram, false, pc);
    if (fx.switch_object) {
        switch_fixture(g_ram);
    }
    if (!dq_bus_init(&g_bus, g_ram, sizeof g_ram, kMainBase)) {
        std::fprintf(stderr, "cannot initialize 4 MiB guest bus\n");
        std::exit(2);
    }
    std::memset(&g_cpu, 0, sizeof g_cpu);
    g_cpu.R[0] = fx.r0;
    g_cpu.R[1] = fx.r1;
    g_cpu.R[2] = fx.r2;
    g_cpu.R[3] = fx.r3;
    g_cpu.R[13] = kStack;
    g_cpu.R[14] = kSentinel;
    g_cpu.R[15] = pc;
    g_cpu.cpsr = 0x10u;  // User mode, ARM
    g_insn_count[0] = 0;
    g_insn_count[1] = 0;
    g_runtime_cycles = 0;
}

Snapshot run_bridge(const Fixture &fx, uint32_t pc) {
    prepare(fx, pc);
    if (!bind_runtime()) {
        std::fprintf(stderr, "runtime bind failed\n");
        std::exit(2);
    }

    const bool entered = dq_runtime_enter(&g_rt, pc);
    (void)entered;

    const char *failure = nullptr;
    if (g_rt.misses != 0) {
        failure = "dispatch miss";
    } else if (g_rt.overflows != 0) {
        failure = g_rt.fault == DQ_RUNTIME_FAULT_RETURN_STACK
                      ? "return stack overflow"
                      : "dispatch depth exceeded";
    } else if (g_rt.fault == DQ_RUNTIME_FAULT_BUS) {
        failure = "bus fault";
    } else if (g_rt.fault == DQ_RUNTIME_FAULT_DISPATCH) {
        failure = "dispatch fault";
    } else if (g_rt.fault == DQ_RUNTIME_FAULT_UNIMPLEMENTED) {
        failure = "unimplemented operation";
    } else if (g_rt.fault != DQ_RUNTIME_FAULT_STOP) {
        if (g_rt.insns >= kInsnLimit) {
            failure = "instruction limit";
        } else {
            failure = "run did not reach the stop request";
        }
    }

    Snapshot out = snapshot_of(dq_runtime_active_cpu(), g_ram, failure, g_fault);
    out.completed = failure == nullptr;
    return out;
}

uint32_t ref_cpsr(const armv4t::CPUState &c) {
    return (c.cpsr.n ? (1u << 31) : 0u) | (c.cpsr.z ? (1u << 30) : 0u) |
           (c.cpsr.c ? (1u << 29) : 0u) | (c.cpsr.v ? (1u << 28) : 0u) |
           (c.cpsr.q ? (1u << 27) : 0u) | (c.cpsr.i ? (1u << 7) : 0u) |
           (c.cpsr.f ? (1u << 6) : 0u) | (c.cpsr.t ? (1u << 5) : 0u) |
           static_cast<uint32_t>(c.cpsr.mode & 0x1Fu);
}

Snapshot run_reference(const Fixture &fx, uint32_t pc) {
    std::vector<uint8_t> mem(kMainSize);
    fixture(mem.data(), fx.perturb, pc);
    if (fx.switch_object) {
        switch_fixture(mem.data());
    }
    RefBus bus;
    bus.mem = &mem;

    armv4t::CPUState cpu{};
    cpu.R[0] = fx.r0;
    cpu.R[1] = fx.r1;
    cpu.R[2] = fx.r2;
    cpu.R[3] = fx.r3;
    cpu.R[13] = kStack;
    cpu.R[14] = kSentinel;
    cpu.R[15] = pc;
    cpu.cpsr.mode = 0x10;
    cpu.thumb = false;

    unsigned steps = 0;
    const char *failure = nullptr;
    FaultInfo fault;
    while ((cpu.R[15] & ~1u) != (kSentinel & ~1u)) {
        if (steps >= kInsnLimit) {
            failure = "instruction limit";
            break;
        }
        const armv4t::CPUState pre = cpu;
        try {
            const uint32_t word = bus.read32(cpu.R[15]);
            const auto instr = armv4t::ArmDecoder::decode(word, cpu.R[15]);
            uint32_t cycles = 0;
            const auto res = armv4t::Interpreter::step(cpu, bus, instr, &cycles);
            if (res != armv4t::Interpreter::Result::Normal &&
                res != armv4t::Interpreter::Result::Branched) {
                failure = "reference interpreter stopped";
            }
        } catch (const OutOfWindow &faulted) {
            failure = "reference address outside 4 MiB window";
            fault.valid = true;
            fault.addr = faulted.addr;
        }
        if (failure) {
            // The instruction was abandoned before it committed, so the
            // pre-step state is the state at the fault point.
            fault.pc = pre.R[15];
            for (int i = 0; i < 16; ++i) {
                fault.r[i] = pre.R[i];
            }
            fault.cpsr = ref_cpsr(pre);
            fault.mem_hash = fnv1a(mem.data(), kMainSize);
            fault.valid = true;
            break;
        }
        ++steps;
    }

    Snapshot out{};
    for (int i = 0; i < 16; ++i) {
        out.r[i] = cpu.R[i];
    }
    out.cpsr = ref_cpsr(cpu);
    out.mem_hash = fnv1a(mem.data(), kMainSize);
    out.insns = steps;
    out.failure = failure;
    out.completed = failure == nullptr;
    out.fault = fault;
    return out;
}

// ── interpreter fallback ─────────────────────────────────────────────
// Host-only: the fallback runs the reference interpreter, never the bank.
// Both sides write the same guest bytes (`g_ram`), so a write in a segment
// is visible to the bridge when it resumes there.
struct RawRefBus final : armv4t::Bus {
    uint8_t *mem = nullptr;

    uint8_t *at(uint32_t addr) {
        if (addr < kMainBase || addr - kMainBase >= kMainSize) {
            throw OutOfWindow{addr};
        }
        return mem + (addr - kMainBase);
    }
    uint8_t read8(uint32_t addr) override { return *at(addr); }
    uint16_t read16(uint32_t addr) override {
        uint16_t v;
        std::memcpy(&v, at(addr), 2);
        return v;
    }
    uint32_t read32(uint32_t addr) override {
        uint32_t v;
        std::memcpy(&v, at(addr), 4);
        return v;
    }
    void write8(uint32_t addr, uint8_t v) override { *at(addr) = v; }
    void write16(uint32_t addr, uint16_t v) override {
        std::memcpy(at(addr), &v, 2);
    }
    void write32(uint32_t addr, uint32_t v) override {
        std::memcpy(at(addr), &v, 4);
    }
};

unsigned g_fallback_cases = 0;
unsigned g_fallback_steps = 0;
[[maybe_unused]] unsigned g_fallback_functions = 0;
unsigned g_fallback_segments = 0;
unsigned g_fallback_resumed = 0;
bool g_fallback_limit_hit = false;
unsigned g_last_fallback_steps = 0;
std::set<uint32_t> g_fallback_visited;

void bridge_to_ref(const ArmCpuState *g, armv4t::CPUState &ref) {
    for (int i = 0; i < 16; ++i) {
        ref.R[i] = g->R[i];
    }
    ref.thumb = ((g->cpsr >> 5) & 1u) != 0;
    ref.cpsr.n = ((g->cpsr >> 31) & 1u) != 0;
    ref.cpsr.z = ((g->cpsr >> 30) & 1u) != 0;
    ref.cpsr.c = ((g->cpsr >> 29) & 1u) != 0;
    ref.cpsr.v = ((g->cpsr >> 28) & 1u) != 0;
    ref.cpsr.q = ((g->cpsr >> 27) & 1u) != 0;
    ref.cpsr.i = ((g->cpsr >> 7) & 1u) != 0;
    ref.cpsr.f = ((g->cpsr >> 6) & 1u) != 0;
    ref.cpsr.t = ref.thumb;
    ref.cpsr.mode = g->cpsr & 0x1Fu;
}

void ref_to_bridge(const armv4t::CPUState &ref, ArmCpuState *g) {
    for (int i = 0; i < 16; ++i) {
        g->R[i] = ref.R[i];
    }
    g->cpsr = ref_cpsr(ref);
}

// Runs the reference from the transfer point until the guest reaches a
// banked address (resume) or the stop sentinel. Returns a failure string
// for anything else, including the step budget.
const char *run_reference_segment(armv4t::CPUState &cpu, unsigned *steps,
                                  bool *reached_stop, FaultInfo *fault,
                                  unsigned step_limit,
                                  std::set<uint32_t> *visited) {
    RawRefBus bus;
    bus.mem = g_ram;
    *reached_stop = false;
    unsigned taken = 0;
    while (true) {
        const uint32_t pc = cpu.R[15] & ~1u;
        if (pc == (kSentinel & ~1u)) {
            *steps = taken;
            *reached_stop = true;
            return nullptr;
        }
        if (!cpu.thumb && (cpu.R[15] & 1u) == 0) {
            void (*fn)(void) = nullptr;
            if (bank_lookup(nullptr, pc, 0u, &fn)) {
                *steps = taken;
                return nullptr;
            }
        }
        if (taken >= step_limit) {
            *steps = taken;
            return "fallback step limit";
        }
        if (visited != nullptr) {
            visited->insert(pc);
        }
        const armv4t::CPUState pre = cpu;
        const char *failure = nullptr;
        try {
            if (cpu.thumb) {
                failure = "fallback reached thumb code";
            } else {
                const uint32_t word = bus.read32(pc);
                const auto instr = armv4t::ArmDecoder::decode(word, pc);
                uint32_t cycles = 0;
                const auto res =
                    armv4t::Interpreter::step(cpu, bus, instr, &cycles);
                if (res != armv4t::Interpreter::Result::Normal &&
                    res != armv4t::Interpreter::Result::Branched) {
                    failure = "reference interpreter stopped";
                }
            }
        } catch (const OutOfWindow &faulted) {
            failure = "reference address outside 4 MiB window";
            fault->valid = true;
            fault->addr = faulted.addr;
        }
        if (failure) {
            fault->pc = pre.R[15];
            for (int i = 0; i < 16; ++i) {
                fault->r[i] = pre.R[i];
            }
            fault->cpsr = ref_cpsr(pre);
            fault->mem_hash = fnv1a(g_ram, kMainSize);
            *steps = taken;
            return failure;
        }
        ++taken;
    }
}

Snapshot run_mixed(const Fixture &fx, uint32_t pc) {
    prepare(fx, pc);
    if (!bind_runtime()) {
        std::fprintf(stderr, "runtime bind failed\n");
        std::exit(2);
    }

    armv4t::CPUState ref{};
    bridge_to_ref(&g_cpu, ref);

    std::set<uint32_t> visited;
    unsigned steps = 0;
    unsigned segments = 0;
    unsigned resumes = 0;
    const char *failure = nullptr;
    bool stopped = false;
    bool stopped_in_segment = false;  // the interpreter reached the sentinel
    bool limit = false;
    bool gave_up = false;
    uint32_t start = pc;

    while (true) {
        dq_runtime_enter(&g_rt, start);
        if (g_rt.overflows != 0) {
            failure = g_rt.fault == DQ_RUNTIME_FAULT_RETURN_STACK
                          ? "return stack overflow"
                          : "dispatch depth exceeded";
            break;
        }
        if (g_rt.fault == DQ_RUNTIME_FAULT_STOP) {
            stopped = true;
            break;
        }
        if (g_rt.fault == DQ_RUNTIME_FAULT_BUS) {
            failure = "bus fault";
            break;
        }
        if (g_rt.fault == DQ_RUNTIME_FAULT_UNIMPLEMENTED) {
            failure = "unimplemented operation";
            break;
        }
        // A dispatch miss is the bank edge: `misses` counts it and the
        // fault carries the transfer point. Both are the same event here,
        // so the fallback must accept either.
        if (g_rt.fault != DQ_RUNTIME_FAULT_DISPATCH && g_rt.misses == 0) {
            failure = g_rt.insns >= kInsnLimit ? "instruction limit"
                                               : "run did not reach the stop request";
            break;
        }
        if (!g_fault.valid || !g_fault.dispatch) {
            failure = "dispatch fault";
            break;
        }

        // Hand off from the captured transfer point: the registers and CPSR
        // the generated body had when it could not resolve the target.
        for (int i = 0; i < 16; ++i) {
            ref.R[i] = g_fault.r[i];
        }
        ref.thumb = ((g_fault.cpsr >> 5) & 1u) != 0;
        ref.cpsr.n = ((g_fault.cpsr >> 31) & 1u) != 0;
        ref.cpsr.z = ((g_fault.cpsr >> 30) & 1u) != 0;
        ref.cpsr.c = ((g_fault.cpsr >> 29) & 1u) != 0;
        ref.cpsr.v = ((g_fault.cpsr >> 28) & 1u) != 0;
        ref.cpsr.q = ((g_fault.cpsr >> 27) & 1u) != 0;
        ref.cpsr.i = ((g_fault.cpsr >> 7) & 1u) != 0;
        ref.cpsr.f = ((g_fault.cpsr >> 6) & 1u) != 0;
        ref.cpsr.t = ref.thumb;
        ref.cpsr.mode = g_fault.cpsr & 0x1Fu;
        ref.R[15] = g_fault.addr | (ref.thumb ? 1u : 0u);
        g_fault = FaultInfo{};

        const unsigned remaining = steps >= g_fallback_step_limit
                                       ? 0u
                                       : g_fallback_step_limit - steps;
        unsigned taken = 0;
        bool reached_stop = false;
        FaultInfo seg_fault;
        const char *segment = run_reference_segment(
            ref, &taken, &reached_stop, &seg_fault, remaining, &visited);
        steps += taken;
        ++segments;
        if (segment != nullptr) {
            failure = segment;
            limit = limit || std::strcmp(segment, "fallback step limit") == 0;
            gave_up = true;
            break;
        }
        if (reached_stop) {
            stopped = true;
            stopped_in_segment = true;
            break;
        }
        if (segments >= g_fallback_segment_limit) {
            failure = "fallback segment limit";
            limit = true;
            gave_up = true;
            break;
        }
        // The interpreter reached a banked PC, which is the resume point:
        // count it before the bridge continues there.
        ++resumes;
        // `dq_runtime_reset` re-initialises the CPU, so the interpreter
        // state is copied back after it, not before: otherwise the resumed
        // slice would start from a zeroed register file.
        dq_runtime_reset(&g_rt);
        ref_to_bridge(ref, &g_cpu);
        dq_runtime_set_instruction_budget(&g_rt, kInsnLimit);
        start = ref.R[15] & ~1u;
    }

    // Only a stop reached inside a reference segment leaves the interpreter
    // as the authority. A bridge that stopped after a resume is already the
    // final state: copying the stale interpreter state over it would
    // overwrite the resumed code's registers.
    if (stopped_in_segment) {
        ref_to_bridge(ref, &g_cpu);
    }

    Snapshot out{};
    for (int i = 0; i < 16; ++i) {
        out.r[i] = g_cpu.R[i];
    }
    out.cpsr = g_cpu.cpsr;
    out.mem_hash = fnv1a(g_ram, kMainSize);
    out.insns = static_cast<unsigned>(g_insn_count[0]) + steps;
    out.completed = stopped;
    out.failure = stopped ? nullptr : failure;
    out.fault = g_fault;
    out.fallback_steps = steps;
    out.fallback_segments = segments;
    out.fallback_resumes = resumes;
    out.fallback_functions = static_cast<unsigned>(visited.size());
    out.fallback_limit = limit;
    out.fallback_gave_up = gave_up;

    g_fallback_visited.insert(visited.begin(), visited.end());
    g_last_fallback_steps = steps;
    return out;
}

Snapshot run_generated(const Fixture &fx, uint32_t pc) {
    return g_fallback == FallbackMode::None ? run_bridge(fx, pc)
                                            : run_mixed(fx, pc);
}

enum class Outcome {
    Executed,
    FaultParity,
    Bounded,
    Skipped,
    Failed,
};

struct Verdict {
    Outcome outcome;
    bool pass;
    const char *note;
};

struct StateDiff {
    bool regs = true;
    bool cpsr = true;
    bool memory = true;
    unsigned insn_delta = 0;
    int first_bad = -1;
};

StateDiff diff_state(const Snapshot &gen, const Snapshot &ref) {
    StateDiff d;
    d.cpsr = gen.cpsr == ref.cpsr;
    for (int i = 0; i < 16; ++i) {
        if (gen.r[i] != ref.r[i]) {
            d.regs = false;
            if (d.first_bad < 0) {
                d.first_bad = i;
            }
        }
    }
    d.memory = gen.mem_hash == ref.mem_hash;
    d.insn_delta = gen.insns > ref.insns ? gen.insns - ref.insns
                                         : ref.insns - gen.insns;
    return d;
}

bool matches(const StateDiff &d, unsigned insn_slack) {
    return d.regs && d.cpsr && d.memory && d.insn_delta <= insn_slack;
}

bool fault_state_equal(const FaultInfo &a, const FaultInfo &b) {
    if (a.pc != b.pc || a.cpsr != b.cpsr || a.mem_hash != b.mem_hash) {
        return false;
    }
    for (int i = 0; i < 16; ++i) {
        if (a.r[i] != b.r[i]) {
            return false;
        }
    }
    return true;
}

const char *skip_note(const FaultInfo &f, char *buf, size_t n) {
    const size_t image = arm9_image().size();
    const bool primary = f.addr >= g_load_address &&
                         f.addr - g_load_address < image;
    if (primary || inside_extra_image(f.addr)) {
        std::snprintf(buf, n,
                      "target 0x%08X lies inside %s but "
                      "outside the generated bank; no interpreter fallback "
                      "by design%s",
                      f.addr, primary ? "the loaded image"
                                      : "a loaded image (--load)",
                      g_fallback == FallbackMode::None
                          ? ""
                          : " (the fallback ended without a banked PC)");
    } else {
        std::snprintf(buf, n,
                      "computed target 0x%08X lies outside the loaded "
                      "image (this fixture supplies no valid pointer "
                      "there); no interpreter fallback%s",
                      f.addr,
                      g_fallback == FallbackMode::None
                          ? ""
                          : " (the fallback ended without a banked PC)");
    }
    return buf;
}

Verdict evaluate(const Snapshot &gen, const Snapshot &ref, char *note,
                 size_t note_size) {
    const StateDiff d = diff_state(gen, ref);
    if (gen.completed && ref.completed) {
        return {Outcome::Executed, matches(d, 0), nullptr};
    }
    // A fallback that ran but never returned to a banked PC measured the
    // edge, not a comparison: it stays a recorded skip and is never counted
    // as a mismatch.
    if (gen.fallback_gave_up) {
        std::snprintf(note, note_size,
                      "fallback %s after %u reference step(s), %u "
                      "out-of-bank PC(s), %u segment(s); no banked PC to "
                      "resume at",
                      gen.failure ? gen.failure : "ended",
                      gen.fallback_steps, gen.fallback_functions,
                      gen.fallback_segments);
        return {Outcome::Skipped, true, note};
    }
    // The guest left the generated bank. That is the documented limit of a
    // bounded bank, not a divergence in the code that was compared.
    if (gen.fault.valid && gen.fault.dispatch) {
        return {Outcome::Skipped, true, skip_note(gen.fault, note, note_size)};
    }
    // Both sides stopped at the same instruction because it addressed memory
    // outside the 4 MiB window. Compare the fault-point state; the bridge
    // counts the faulting instruction, the reference does not.
    if (gen.fault.valid && ref.fault.valid) {
        const bool state = fault_state_equal(gen.fault, ref.fault);
        const bool pass = state && d.insn_delta == 1;
        std::snprintf(note, note_size,
                      "both stopped at 0x%08X, insn delta %u (the bridge "
                      "counts the faulting instruction)",
                      gen.fault.pc, d.insn_delta);
        return {Outcome::FaultParity, pass, note};
    }
    // Both sides hit the same instruction budget: nothing diverged, but the
    // function did not terminate for this fixture either.
    if (gen.failure && ref.failure &&
        std::strcmp(gen.failure, "instruction limit") == 0 &&
        std::strcmp(ref.failure, "instruction limit") == 0) {
        return {Outcome::Bounded, matches(d, 0), "both hit the instruction budget"};
    }
    std::snprintf(note, note_size,
                  "bridge=%s, reference=%s (one side completed, the other "
                  "did not)",
                  gen.failure ? gen.failure : "completed",
                  ref.failure ? ref.failure : "completed");
    return {Outcome::Failed, false, note};
}

Verdict run_case(const char *label, const Fixture &fx, uint32_t pc) {
    if (g_fallback == FallbackMode::None) {
        g_last_fallback_steps = 0;
    }
    const Snapshot gen = run_generated(fx, pc);
    const Snapshot ref = run_reference(fx, pc);
    // Accumulate once per case, from the case snapshot itself: the negative
    // control also runs the generated side, and its counts are not cases.
    if (gen.fallback_steps != 0) {
        ++g_fallback_cases;
        g_fallback_steps += gen.fallback_steps;
        g_fallback_segments += gen.fallback_segments;
        g_fallback_functions += gen.fallback_functions;
        g_fallback_resumed += gen.fallback_resumes;
        g_fallback_limit_hit = g_fallback_limit_hit || gen.fallback_limit;
    }
    char note[192] = {};
    const Verdict verdict = evaluate(gen, ref, note, sizeof note);
    StateDiff d = diff_state(gen, ref);

    if (verdict.outcome == Outcome::FaultParity) {
        // Post-fault registers are not meaningful: the generated body keeps
        // going to its next yield point. Show the fault-point comparison.
        bool regs = true;
        int first_bad = -1;
        for (int i = 0; i < 16; ++i) {
            if (gen.fault.r[i] != ref.fault.r[i]) {
                regs = false;
                if (first_bad < 0) {
                    first_bad = i;
                }
            }
        }
        std::printf("%s: r0=0x%08X ref_r0=0x%08X fault_pc=0x%08X/%08X "
                    "fault_regs=%s fault_cpsr=%s fault_memory=%s insns=%u/%u",
                    label, gen.r[0], ref.r[0], gen.fault.pc, ref.fault.pc,
                    regs ? "PASS" : "FAIL",
                    gen.fault.cpsr == ref.fault.cpsr ? "PASS" : "FAIL",
                    gen.fault.mem_hash == ref.fault.mem_hash ? "PASS" : "FAIL",
                    gen.insns, ref.insns);
        d.first_bad = first_bad;
    } else {
        std::printf("%s: r0=0x%08X ref_r0=0x%08X regs=%s cpsr=%s memory=%s "
                    "completion=%s insns=%u/%u",
                    label, gen.r[0], ref.r[0], d.regs ? "PASS" : "FAIL",
                    d.cpsr ? "PASS" : "FAIL", d.memory ? "PASS" : "FAIL",
                    gen.completed == ref.completed ? "PASS" : "FAIL",
                    gen.insns, ref.insns);
    }

    const char *tag = "FAIL";
    switch (verdict.outcome) {
        case Outcome::Executed:
            tag = "executed";
            break;
        case Outcome::FaultParity:
            tag = "fault-parity";
            break;
        case Outcome::Bounded:
            tag = "bounded";
            break;
        case Outcome::Skipped:
            tag = "skipped";
            break;
        case Outcome::Failed:
            tag = "FAIL";
            break;
    }
    std::printf(" [%s", tag);
    if (gen.failure) {
        std::printf(" bridge=%s", gen.failure);
    }
    if (ref.failure) {
        std::printf(" reference=%s", ref.failure);
    }
    if (d.first_bad >= 0) {
        std::printf(" first_register_diff=r%d gen=0x%08X ref=0x%08X",
                    d.first_bad, gen.r[d.first_bad], ref.r[d.first_bad]);
    }
    std::printf("]");
    if (verdict.note) {
        std::printf(" %s", verdict.note);
    }
    // A fallback-assisted case is labelled on its own line as well, so a
    // per-case reader cannot mistake it for a pure bridge comparison.
    if (gen.fallback_steps != 0) {
        std::printf(" fallback_steps=%u fallback_segments=%u",
                    gen.fallback_steps, gen.fallback_segments);
        if (gen.fallback_limit) {
            std::printf(" fallback_limit=1");
        }
    }
    std::printf(" %s\n", verdict.pass ? "PASS" : "FAIL");
    return verdict;
}

}  // namespace

int main(int argc, char **argv) {
    const char *image_path = nullptr;
    for (int i = 1; i < argc; ++i) {
        const char *arg = argv[i];
        if (std::strcmp(arg, "--overlay") == 0) {
            g_overlay_mode = true;
        } else if (std::strcmp(arg, "--load-address") == 0 && i + 1 < argc) {
            g_load_address =
                static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 0));
            g_overlay_mode = true;
        } else if (std::strcmp(arg, "--expected-functions") == 0 &&
                   i + 1 < argc) {
            g_expected_functions =
                static_cast<unsigned>(std::strtoul(argv[++i], nullptr, 0));
            g_overlay_mode = true;
        } else if (std::strcmp(arg, "--fallback") == 0 && i + 1 < argc) {
            const char *mode = argv[++i];
            if (std::strcmp(mode, "none") == 0) {
                g_fallback = FallbackMode::None;
            } else if (std::strcmp(mode, "interpreter") == 0) {
                g_fallback = FallbackMode::Interpreter;
            } else {
                std::fprintf(stderr,
                             "--fallback takes none or interpreter, not %s\n",
                             mode);
                return 2;
            }
        } else if (std::strcmp(arg, "--fallback-steps") == 0 &&
                   i + 1 < argc) {
            g_fallback_step_limit =
                static_cast<unsigned>(std::strtoul(argv[++i], nullptr, 0));
            if (g_fallback_step_limit == 0) {
                std::fprintf(stderr, "--fallback-steps must be positive\n");
                return 2;
            }
        } else if (std::strcmp(arg, "--fallback-segments") == 0 &&
                   i + 1 < argc) {
            g_fallback_segment_limit =
                static_cast<unsigned>(std::strtoul(argv[++i], nullptr, 0));
            if (g_fallback_segment_limit == 0) {
                std::fprintf(stderr, "--fallback-segments must be positive\n");
                return 2;
            }
        } else if (std::strcmp(arg, "--load") == 0 && i + 1 < argc) {
            const char *spec = argv[++i];
            const char *colon = std::strchr(spec, ':');
            if (colon == nullptr || colon == spec || colon[1] == '\0') {
                std::fprintf(stderr, "--load takes ADDR:PATH, not %s\n", spec);
                return 2;
            }
            char addr_text[32] = {};
            const size_t len = static_cast<size_t>(colon - spec);
            if (len >= sizeof addr_text) {
                std::fprintf(stderr, "--load address is too long: %s\n", spec);
                return 2;
            }
            std::memcpy(addr_text, spec, len);
            ExtraImage extra;
            extra.addr = static_cast<uint32_t>(
                std::strtoul(addr_text, nullptr, 0));
            extra.path = colon + 1;
            g_extra_images.push_back(std::move(extra));
        } else if (std::strcmp(arg, "--fixture") == 0 && i + 1 < argc) {
            const char *name = argv[++i];
            if (std::strcmp(name, "resume") == 0) {
                g_self_fixture = SelfFixture::Resume;
            } else if (std::strcmp(name, "mismatch") == 0) {
                g_self_fixture = SelfFixture::Mismatch;
            } else if (std::strcmp(name, "gaveup") == 0) {
                g_self_fixture = SelfFixture::GaveUp;
            } else {
                std::fprintf(stderr,
                             "--fixture takes resume, mismatch or gaveup, "
                             "not %s\n",
                             name);
                return 2;
            }
        } else if (arg[0] == '-') {
            std::fprintf(stderr, "unknown option: %s\n", arg);
            return 2;
        } else {
            image_path = arg;
        }
    }
    if (!image_path && g_self_fixture == SelfFixture::None) {
        std::fprintf(stderr,
                     "usage: %s IMAGE [--load-address HEX] "
                     "[--expected-functions N] [--overlay] "
                     "[--fallback none|interpreter] [--fallback-steps N] "
                     "[--fallback-segments N] [--load ADDR:PATH]... "
                     "[--fixture resume|mismatch|gaveup]\n"
                     "--load loads another image (e.g. the ARM9) at its own "
                     "address, so targets inside it are real bytes; it is \n"
                     "not a claim about which overlay the game maps, since \n"
                     "several overlays share one load base\n"
                     "--fallback interpreter follows the trace past the "
                     "bank's edge with the reference interpreter; the \n"
                     "summary then prints mode=mixed and the fallback counts, "
                     "and the result is PASS-WITH-FALLBACK\n"
                     "--fixture runs a hand-written three-function self-test "
                     "of the resume path (no game bytes); its summary is "
                     "marked fixture=<name> and is never evidence\n",
                     argv[0]);
        return 2;
    }
    if (g_self_fixture != SelfFixture::None) {
        // The self-fixture supplies its own image and bank.
        g_overlay_mode = true;
        g_load_address = kMainBase;
        g_expected_functions = 3u;
        g_arm9_image = image_path ? image_path : "self-fixture";
    } else {
        g_arm9_image = image_path;
    }
    if (!g_extra_images.empty() && g_self_fixture != SelfFixture::None) {
        std::fprintf(stderr, "--load is not used by the self-fixture\n");
        return 2;
    }
    load_extra_images();

    const std::vector<uint32_t> entries = function_entries();
    if (entries.size() != g_expected_functions) {
        std::fprintf(stderr, "bank has %zu emitted functions, expected %u%s\n",
                     entries.size(), g_expected_functions,
                     g_overlay_mode
                         ? " for this overlay"
                         : " for the recorded CTR-016 wide bank");
        return 2;
    }

    unsigned executed = 0;
    unsigned fault_parity = 0;
    unsigned bounded = 0;
    unsigned skipped = 0;
    unsigned failed = 0;
    unsigned mismatched = 0;
    unsigned cases = 0;
    bool unproven = false;

    const Fixture recorded{"recorded", kList, 3u, 0u, 0u, false};
    const Fixture switch_case{"switch", kSwitchObject, kSwitchIndex, 0u, 0u,
                              true};

    auto tally = [&](const Verdict &v) {
        ++cases;
        switch (v.outcome) {
            case Outcome::Executed:
                ++executed;
                break;
            case Outcome::FaultParity:
                ++fault_parity;
                break;
            case Outcome::Bounded:
                ++bounded;
                break;
            case Outcome::Skipped:
                ++skipped;
                break;
            case Outcome::Failed:
                ++failed;
                break;
        }
        if (!v.pass) {
            ++mismatched;
        }
    };

    // Negative control: a case with a perturbed reference must be rejected,
    // otherwise the comparator would be vacuous. It runs on the same entry
    // the case set starts from (the recorded ARM9 start, or an overlay's
    // first emitted function).
    auto selfcheck = [&](const Fixture &fx, uint32_t pc, bool quiet) -> bool {
        Fixture perturbed = fx;
        perturbed.perturb = true;
        const Snapshot g = run_generated(fx, pc);
        const Snapshot r = run_reference(perturbed, pc);
        char note[192] = {};
        const bool detected = !evaluate(g, r, note, sizeof note).pass;
        if (!quiet) {
            std::printf("selfcheck: perturbed reference detected=%s\n",
                        detected ? "YES" : "NO");
        }
        if (!detected && !quiet) {
            std::fprintf(stderr,
                         "comparator accepted a perturbed reference; the "
                         "replay result would be meaningless\n");
        }
        return detected;
    };

    if (!g_overlay_mode) {
        if (!selfcheck(recorded, kStart, false)) {
            return 2;
        }

        // The ten recorded CTR-016 cases, unchanged.
        tally(run_case("start", recorded, kStart));
        for (uint32_t selector = 0; selector < 9; ++selector) {
            char label[32];
            std::snprintf(label, sizeof label, "switch[%u]", selector);
            Fixture fx = switch_case;
            fx.r2 = selector;
            tally(run_case(label, fx, kSwitchStart));
        }
    } else if (g_self_fixture != SelfFixture::None) {
        // The self-fixture's negative control is a deliberate mismatch: the
        // bridge sets r0=8 where the reference computes 7, so a comparator
        // that ignores state cannot pass it.
        const SelfFixture requested = g_self_fixture;
        g_self_fixture = SelfFixture::Mismatch;
        const Snapshot g = run_generated(kFixtures[0], 0x02000008u);
        const Snapshot r = run_reference(kFixtures[0], 0x02000008u);
        g_self_fixture = requested;
        char note[192] = {};
        const bool detected = !evaluate(g, r, note, sizeof note).pass;
        std::printf("selfcheck: perturbed reference detected=%s\n",
                    detected ? "YES" : "NO");
        if (!detected) {
            std::fprintf(stderr,
                         "comparator accepted a perturbed reference; the "
                         "replay result would be meaningless\n");
            return 2;
        }
    } else {
        // A case that leaves the bank is skipped without comparing the
        // reference, so only a case that is actually compared can prove the
        // comparator works. Try every entry and require one detection; if
        // none, this overlay bank compared nothing and a PASS would be
        // vacuous.
        bool detected = false;
        for (uint32_t entry : entries) {
            for (const Fixture &fx : kFixtures) {
                if (selfcheck(fx, entry, true)) {
                    detected = true;
                    break;
                }
            }
            if (detected) {
                break;
            }
        }
        if (!detected) {
            // Every case leaves the bank before comparing anything, so the
            // run reports UNPROVEN rather than a vacuous PASS. The cases
            // still run below, printing their recorded skip reasons.
            unproven = true;
            std::fprintf(stderr,
                         "no entry of this bank reached a comparison, so "
                         "no generated code was proven; a skipped case is "
                         "not evidence\n");
        }
    }

    // Every emitted function, at its own entry, under both uniform fixtures.
    // "full" means every fixture for that function was compared (executed or
    // fault parity); "partial" means a fixture was skipped because the guest
    // left the generated bank.
    unsigned full = 0;
    unsigned partial = 0;
    for (uint32_t entry : entries) {
        bool function_ok = true;
        bool any_skipped = false;
        bool any_fallback = false;
        for (const Fixture &fx : kFixtures) {
            char label[64];
            std::snprintf(label, sizeof label, "func_0x%08X/%s", entry,
                          fx.name);
            const Verdict verdict = run_case(label, fx, entry);
            tally(verdict);
            function_ok = function_ok && verdict.pass;
            any_skipped = any_skipped || verdict.outcome == Outcome::Skipped;
            any_fallback = any_fallback || g_last_fallback_steps != 0;
        }
        // Only a function compared with no fallback at all counts as a full
        // bridge comparison: a fallback-assisted function must not satisfy
        // the requirement that makes a PASS meaningful.
        if (function_ok && !any_skipped && !any_fallback) {
            ++full;
        } else if (function_ok) {
            ++partial;
        }
    }

    // A PASS needs at least one function fully compared: 21 skipped cases
    // around one fault-parity case are not proof of a bank.
    const bool mixed = g_fallback == FallbackMode::Interpreter;
    const char *result =
        mismatched != 0 ? "FAIL"
                        : (unproven || full == 0
                               ? "UNPROVEN"
                               : (mixed ? "PASS-WITH-FALLBACK" : "PASS"));
    char suffix[256] = {};
    if (mixed) {
        std::snprintf(
            suffix, sizeof suffix,
            " fallback_cases=%u fallback_steps=%u fallback_functions=%u "
            "fallback_segments=%u fallback_resumes=%u fallback_limit=%u "
            "fallback_step_limit=%u fallback_segment_limit=%u mode=mixed",
            g_fallback_cases, g_fallback_steps,
            static_cast<unsigned>(g_fallback_visited.size()),
            g_fallback_segments, g_fallback_resumed,
            g_fallback_limit_hit ? 1u : 0u,
            g_fallback_step_limit, g_fallback_segment_limit);
    }
    char fixture_suffix[64] = {};
    if (g_self_fixture != SelfFixture::None) {
        std::snprintf(fixture_suffix, sizeof fixture_suffix, " fixture=%s",
                      self_fixture_name());
    }
    std::printf(
        "replay: cases=%u functions=%u full=%u partial=%u executed=%u "
        "faultparity=%u bounded=%u skipped=%u failed=%u mismatched=%u "
        "result=%s%s%s\n",
        cases, static_cast<unsigned>(entries.size()), full, partial, executed,
        fault_parity, bounded, skipped, failed, mismatched, result, suffix,
        fixture_suffix);
    if (mismatched != 0) {
        return 1;
    }
    return (unproven || full == 0) ? 2 : 0;
}
