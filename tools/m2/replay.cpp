// M2 bridge replay: run one generated bank through dq_runtime on the shared
// ArmCpuState storage and compare it with the reference IR interpreter.
//
// This is host evidence only. It does not boot the game, model interrupts or
// timing, or prove anything about target execution.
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

struct Snapshot {
    uint32_t r[16];
    uint32_t cpsr;
    uint32_t mem_hash;
    unsigned insns;
    bool completed;
    const char *failure;
};

Snapshot snapshot_of(const dq_guest_cpu *cpu, const uint8_t *mem,
                     const char *failure) {
    Snapshot out{};
    for (int i = 0; i < 16; ++i) {
        out.r[i] = cpu->r[i];
    }
    out.cpsr = cpu->cpsr;
    out.mem_hash = fnv1a(mem, kMainSize);
    out.insns = static_cast<unsigned>(g_insn_count[0]);
    out.failure = failure;
    out.completed = failure == nullptr;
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
    return dq_runtime_register_bank(&g_rt, &g_bank);
}

}  // namespace

extern "C" {

uint32_t bus_read_u32_slow(uint32_t addr) {
    uint32_t value = 0;
    if (!dq_bus_read32(&g_bus, addr, &value)) {
        dq_runtime_bus_fault(&g_rt, addr, 32, false);
    }
    return value;
}

uint16_t bus_read_u16_slow(uint32_t addr) {
    uint16_t value = 0;
    if (!dq_bus_read16(&g_bus, addr, &value)) {
        dq_runtime_bus_fault(&g_rt, addr, 16, false);
    }
    return value;
}

uint8_t bus_read_u8_slow(uint32_t addr) {
    uint8_t value = 0;
    if (!dq_bus_read8(&g_bus, addr, &value)) {
        dq_runtime_bus_fault(&g_rt, addr, 8, false);
    }
    return value;
}

void bus_write_u32_slow(uint32_t addr, uint32_t value) {
    if (!dq_bus_write32(&g_bus, addr, value)) {
        dq_runtime_bus_fault(&g_rt, addr, 32, true);
    }
}

void bus_write_u16_slow(uint32_t addr, uint16_t value) {
    if (!dq_bus_write16(&g_bus, addr, value)) {
        dq_runtime_bus_fault(&g_rt, addr, 16, true);
    }
}

void bus_write_u8_slow(uint32_t addr, uint8_t value) {
    if (!dq_bus_write8(&g_bus, addr, value)) {
        dq_runtime_bus_fault(&g_rt, addr, 8, true);
    }
}

// Test-only stop: the fixture returns to LR = 0xDEADBEEF, which is not a guest
// address. The bridge never reserves this value; only this host driver turns it
// into an explicit stop request (see M2_RUNTIME.md section 2.4).
static bool is_stop_pc(uint32_t pc) {
    return (pc & ~1u) == (kSentinel & ~1u);
}

void runtime_dispatch(uint32_t pc) {
    if (is_stop_pc(pc)) {
        dq_runtime_request_stop(&g_rt);
        return;
    }
    dq_runtime_dispatch(&g_rt, pc, true);
}

void runtime_dispatch_with_exchange(uint32_t pc) {
    if (is_stop_pc(pc)) {
        dq_runtime_request_stop(&g_rt);
        return;
    }
    dq_runtime_dispatch(&g_rt, pc, true);
}

void runtime_dispatch_bad_entry(uint32_t pc) {
    dq_runtime_dispatch_fault(&g_rt, pc);
}

void runtime_dispatch_miss(uint32_t pc) {
    dq_runtime_dispatch_fault(&g_rt, pc);
}

void runtime_link_call(NdsLinkSlot *slot) {
    if (!slot) {
        return;
    }
    dq_runtime_dispatch(&g_rt, slot->target_pc, true);
}

void runtime_link_branch(NdsLinkSlot *slot) {
    if (!slot) {
        return;
    }
    dq_runtime_dispatch(&g_rt, slot->target_pc, true);
}

void runtime_link_fallthrough(NdsLinkSlot *slot) {
    if (!slot) {
        return;
    }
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

struct RefBus final : armv4t::Bus {
    std::vector<uint8_t> *mem = nullptr;

    uint8_t *at(uint32_t addr) {
        return mem->data() + ((addr - kMainBase) & (kMainSize - 1u));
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

void prepare(uint32_t r0, uint32_t r1, uint32_t r2, uint32_t pc,
             bool with_switch_fixture) {
    fixture(g_ram);
    if (with_switch_fixture) {
        switch_fixture(g_ram);
    }
    if (!dq_bus_init(&g_bus, g_ram, sizeof g_ram, kMainBase)) {
        std::fprintf(stderr, "cannot initialize 4 MiB guest bus\n");
        std::exit(2);
    }
    std::memset(&g_cpu, 0, sizeof g_cpu);
    g_cpu.R[0] = r0;
    g_cpu.R[1] = r1;
    g_cpu.R[2] = r2;
    g_cpu.R[13] = kStack;
    g_cpu.R[14] = kSentinel;
    g_cpu.R[15] = pc;
    g_cpu.cpsr = 0x10u;  // User mode, ARM
    g_insn_count[0] = 0;
    g_insn_count[1] = 0;
    g_runtime_cycles = 0;
}

Snapshot run_bridge(uint32_t r0, uint32_t r1, uint32_t r2, uint32_t pc,
                    bool with_switch_fixture) {
    prepare(r0, r1, r2, pc, with_switch_fixture);
    if (!bind_runtime()) {
        std::fprintf(stderr, "runtime bind failed\n");
        std::exit(2);
    }

    const bool entered = dq_runtime_enter(&g_rt, pc);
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
    } else if (g_rt.fault != DQ_RUNTIME_FAULT_STOP) {
        failure = "run did not reach the stop request";
    }
    (void)entered;

    Snapshot out = snapshot_of(dq_runtime_active_cpu(), g_ram, failure);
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

Snapshot run_reference(uint32_t r0, uint32_t r1, uint32_t r2, uint32_t pc,
                       bool with_switch_fixture) {
    std::vector<uint8_t> mem(kMainSize);
    fixture(mem.data());
    if (with_switch_fixture) {
        switch_fixture(mem.data());
    }
    RefBus bus;
    bus.mem = &mem;

    armv4t::CPUState cpu{};
    cpu.R[0] = r0;
    cpu.R[1] = r1;
    cpu.R[2] = r2;
    cpu.R[13] = kStack;
    cpu.R[14] = kSentinel;
    cpu.R[15] = pc;
    cpu.cpsr.mode = 0x10;
    cpu.thumb = false;

    unsigned steps = 0;
    const char *failure = nullptr;
    while ((cpu.R[15] & ~1u) != (kSentinel & ~1u)) {
        if (steps >= 1000) {
            failure = "reference instruction limit";
            break;
        }
        const uint32_t word = bus.read32(cpu.R[15]);
        const auto instr = armv4t::ArmDecoder::decode(word, cpu.R[15]);
        uint32_t cycles = 0;
        const auto res = armv4t::Interpreter::step(cpu, bus, instr, &cycles);
        if (res != armv4t::Interpreter::Result::Normal &&
            res != armv4t::Interpreter::Result::Branched) {
            failure = "reference interpreter stopped";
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
    return out;
}

bool compare(const char *label, const Snapshot &gen, const Snapshot &ref) {
    bool regs = gen.cpsr == ref.cpsr;
    int first_bad = -1;
    for (int i = 0; i < 16; ++i) {
        if (gen.r[i] != ref.r[i] && first_bad < 0) {
            first_bad = i;
        }
        if (gen.r[i] != ref.r[i]) {
            regs = false;
        }
    }
    const bool memory = gen.mem_hash == ref.mem_hash;
    const bool completion = gen.completed && ref.completed;
    const bool insns = gen.insns == ref.insns;
    const bool pass = regs && memory && completion && insns;

    std::printf("%s: r0=0x%08X ref_r0=0x%08X regs=%s cpsr=%s memory=%s "
                "completion=%s insns=%s (%u/%u)",
                label, gen.r[0], ref.r[0], regs ? "PASS" : "FAIL",
                gen.cpsr == ref.cpsr ? "PASS" : "FAIL",
                memory ? "PASS" : "FAIL", completion ? "PASS" : "FAIL",
                insns ? "PASS" : "FAIL", gen.insns, ref.insns);
    if (!pass) {
        std::printf(" [");
        if (gen.failure) {
            std::printf("bridge=%s", gen.failure);
        }
        if (ref.failure) {
            std::printf(" reference=%s", ref.failure);
        }
        if (first_bad >= 0) {
            std::printf(" first_register_diff=r%d gen=0x%08X ref=0x%08X",
                        first_bad, gen.r[first_bad], ref.r[first_bad]);
        }
        std::printf("]");
    }
    std::printf("\n");
    return pass;
}

}  // namespace

int main(int argc, char **argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s ARM9.bin\n", argv[0]);
        return 2;
    }
    g_arm9_image = argv[1];

    bool all = true;

    const Snapshot gen = run_bridge(kList, 3, 0, kStart, false);
    const Snapshot ref = run_reference(kList, 3, 0, kStart, false);
    all = compare("start", gen, ref) && all;

    for (uint32_t selector = 0; selector < 9; ++selector) {
        char label[32];
        std::snprintf(label, sizeof label, "switch[%u]", selector);
        const Snapshot g = run_bridge(kSwitchObject, kSwitchIndex, selector,
                                      kSwitchStart, true);
        const Snapshot r = run_reference(kSwitchObject, kSwitchIndex, selector,
                                         kSwitchStart, true);
        all = compare(label, g, r) && all;
    }

    std::printf("replay: start+selectors=%d result=%s\n", 10,
                all ? "PASS" : "FAIL");
    return all ? 0 : 1;
}
