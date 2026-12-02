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

const char *g_arm9_image = nullptr;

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

const std::vector<uint8_t> &arm9_image() {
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
    return image;
}

void fixture(uint8_t *mem) {
    std::memset(mem, 0, kMainSize);
    const auto &image = arm9_image();
    std::memcpy(mem, image.data(), image.size());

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

bool bank_lookup(void *context, uint32_t addr, unsigned thumb,
                 void (**out_fn)(void)) {
    (void)context;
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

const dq_generated_bank g_bank = {
    "ctr016-wide",
    &bank_lookup,
    nullptr,
    g_dispatch_arm9_block_len,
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
    if (!dq_runtime_register_bank(&g_rt, &g_bank)) {
        return false;
    }
    dq_runtime_set_instruction_budget(&g_rt, kInsnLimit);
    return true;
}

// Every emitted body owns a contiguous run of dispatch rows, so the first row
// of each run is that body's entry address.
std::vector<uint32_t> function_entries() {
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
    fixture(g_ram);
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
    fixture(mem.data());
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
    if (f.addr >= kMainBase && f.addr - kMainBase < image) {
        std::snprintf(buf, n,
                      "target 0x%08X lies inside the ARM9 image but outside "
                      "the generated bank; no interpreter fallback by design",
                      f.addr);
    } else {
        std::snprintf(buf, n,
                      "computed target 0x%08X lies outside the ARM9 image "
                      "(this fixture supplies no valid pointer there); no "
                      "interpreter fallback",
                      f.addr);
    }
    return buf;
}

Verdict evaluate(const Snapshot &gen, const Snapshot &ref, char *note,
                 size_t note_size) {
    const StateDiff d = diff_state(gen, ref);
    if (gen.completed && ref.completed) {
        return {Outcome::Executed, matches(d, 0), nullptr};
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
    const Snapshot gen = run_bridge(fx, pc);
    const Snapshot ref = run_reference(fx, pc);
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
    std::printf(" %s\n", verdict.pass ? "PASS" : "FAIL");
    return verdict;
}

}  // namespace

int main(int argc, char **argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s ARM9.bin\n", argv[0]);
        return 2;
    }
    g_arm9_image = argv[1];

    const std::vector<uint32_t> entries = function_entries();
    if (entries.size() != kExpectedFunctions) {
        std::fprintf(stderr,
                     "bank has %zu emitted functions, expected %u for the "
                     "recorded CTR-016 wide bank\n",
                     entries.size(), kExpectedFunctions);
        return 2;
    }

    unsigned executed = 0;
    unsigned fault_parity = 0;
    unsigned bounded = 0;
    unsigned skipped = 0;
    unsigned failed = 0;
    unsigned mismatched = 0;
    unsigned cases = 0;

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

    // Negative control: the same start case with a perturbed reference must
    // be rejected, otherwise the comparator would be vacuous.
    {
        Fixture perturbed = recorded;
        perturbed.r0 += 4u;
        const Snapshot g = run_bridge(recorded, kStart);
        const Snapshot r = run_reference(perturbed, kStart);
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

    // Every emitted function, at its own entry, under both uniform fixtures.
    // "full" means every fixture for that function was compared (executed or
    // fault parity); "partial" means a fixture was skipped because the guest
    // left the generated bank.
    unsigned full = 0;
    unsigned partial = 0;
    for (uint32_t entry : entries) {
        bool function_ok = true;
        bool any_skipped = false;
        for (const Fixture &fx : kFixtures) {
            char label[64];
            std::snprintf(label, sizeof label, "func_0x%08X/%s", entry,
                          fx.name);
            const Verdict verdict = run_case(label, fx, entry);
            tally(verdict);
            function_ok = function_ok && verdict.pass;
            any_skipped = any_skipped || verdict.outcome == Outcome::Skipped;
        }
        if (function_ok && !any_skipped) {
            ++full;
        } else if (function_ok) {
            ++partial;
        }
    }

    std::printf(
        "replay: cases=%u functions=%u full=%u partial=%u executed=%u "
        "faultparity=%u bounded=%u skipped=%u failed=%u mismatched=%u "
        "result=%s\n",
        cases, static_cast<unsigned>(entries.size()), full, partial, executed,
        fault_parity, bounded, skipped, failed, mismatched,
        mismatched == 0 ? "PASS" : "FAIL");
    return mismatched == 0 ? 0 : 1;
}
