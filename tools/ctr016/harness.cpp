// CTR-016 block-bank harness. Every generated transfer that reaches the
// runtime is resolved through the emitted NdsDispatchEntry table. The bank's
// own direct C calls stay direct; no function address is hard-coded here.
#include "runtime_arm.h"
#include "arm_decode.h"
#include "interpreter.h"
#include "packed_cpu_view.h"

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
// The reset path clears tens of kilobytes word by word (thousands of
// instructions) before its first external call, so the wide bank's 1000-step
// bound is too small for a --start/--stop comparison.
// The 1000-step bound of the wide bank is too small once the reset path
// clears tens of kilobytes and walks the module table; this bound covers the
// crt0 body up to its first external transfer many times over.
constexpr unsigned kReferenceStepLimit = 2000000u;
const char* g_arm9_image = nullptr;
bool g_inject_dispatch_miss = false;
// IRQ/VBlank delivery (CTR-050). The DS BIOS vector table is not emulated,
// so the exception is applied with the interpreter's ARM IRQ entry,
// identically on the reference and the generated bank: SPSR<-CPSR, IRQ mode
// with its banked SP/LR, LR<-pc+4, CPSR I/F set and PC<-0x18. Delivery is
// gated on the fixture's IME/IE/IF state (--irq) at a bank entry, so the
// comparison then stops at the 0x18 vector. The BIOS trampoline from 0x18
// to the handler SetInterruptHandler installs is the next fixture item.
bool g_irq_delivery = false;
unsigned g_irq_deliveries = 0;

std::array<uint8_t, kMainSize> g_mem{};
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

uint8_t* mem_at(uint8_t* base, uint32_t addr) {
    return base + ((addr - kMainBase) & (kMainSize - 1u));
}

uint32_t mem_read32(uint32_t addr) {
    uint32_t v;
    std::memcpy(&v, mem_at(g_mem.data(), addr), sizeof(v));
    return v;
}

void mem_write32(uint32_t addr, uint32_t v) {
    std::memcpy(mem_at(g_mem.data(), addr), &v, sizeof(v));
}

// DS I/O fixture (CTR-050). The crt0 writes IME and polls VCOUNT, and
// ZeroInitializeIPCCommandHandling polls IPCSYNC (0x04000180) for a remote
// nibble. A constant zero makes that poll's outer loop reset every round
// (measured: the gate hung), so both sides run the same deterministic
// fixture instead:
//   - VCOUNT advances every 64 I/O reads; on wrap to 0 a VBlank is latched
//     into IF;
//   - IPCSYNC writes keep the local send nibble (bits 8-11); every read
//     returns the next remote nibble, so the "remote" value changes and the
//     poll terminates;
//   - IE, IF, IME and DISPSTAT are ordinary storage, so the interrupt mask
//     state is observable.
// No IRQ is delivered: the harness has no vector model, which is a recorded
// limitation of the fixture, not a reference/generated divergence.
struct DsIoFixture {
    uint32_t vcount = 0;
    uint32_t reads = 0;
    uint32_t local_send = 0;
    uint32_t remote = 0;
    uint32_t ie = 0;
    uint32_t ime = 0;
    uint32_t dispstat = 0;
    uint32_t irq_pending = 0;
} g_ds_io;

bool ds_io_read16(uint32_t addr, uint16_t* value) {
    if (addr == 0x04000006u) {  // VCOUNT
        if ((++g_ds_io.reads % 64u) == 0u) {
            if (++g_ds_io.vcount == 160u) {
                g_ds_io.vcount = 0u;
                g_ds_io.irq_pending |= 1u;  // VBlank
            }
        }
        *value = static_cast<uint16_t>(g_ds_io.vcount & 0xFFu);
        return true;
    }
    if (addr == 0x04000004u) {  // DISPSTAT
        *value = static_cast<uint16_t>(g_ds_io.dispstat & 0xFFFFu);
        return true;
    }
    if (addr == 0x04000180u) {  // IPCSYNC: a changing remote nibble
        ++g_ds_io.remote;
        *value = static_cast<uint16_t>((g_ds_io.remote & 0x0Fu)
                                      | (g_ds_io.local_send & 0x0Fu));
        return true;
    }
    return false;
}

bool ds_io_write16(uint32_t addr, uint16_t value) {
    if (addr == 0x04000180u) {  // IPCSYNC: keep the local send nibble
        g_ds_io.local_send = static_cast<uint32_t>(value >> 8) & 0x0Fu;
        return true;
    }
    return false;
}

bool ds_io_read32(uint32_t addr, uint32_t* value) {
    if (addr == 0x04000210u) {  // IE
        *value = g_ds_io.ie;
        return true;
    }
    if (addr == 0x04000214u) {  // IF
        *value = g_ds_io.irq_pending;
        return true;
    }
    if (addr == 0x04000004u) {  // DISPSTAT
        *value = g_ds_io.dispstat;
        return true;
    }
    return false;
}

bool irq_pending() {
    return g_irq_delivery && (g_ds_io.ime & 1u) &&
           ((g_ds_io.ie & g_ds_io.irq_pending) != 0u);
}

bool ds_io_write32(uint32_t addr, uint32_t value) {
    if (addr == 0x04000208u) {  // IME
        g_ds_io.ime = value & 1u;
        return true;
    }
    if (addr == 0x04000210u) {  // IE
        g_ds_io.ie = value;
        return true;
    }
    if (addr == 0x04000214u) {  // IF: writing ones acknowledges
        g_ds_io.irq_pending &= ~value;
        return true;
    }
    if (addr == 0x04000004u) {  // DISPSTAT
        g_ds_io.dispstat = value;
        return true;
    }
    return false;
}

void fixture(uint8_t* mem) {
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

struct RefBus final : armv4t::Bus {
    std::vector<uint8_t>* mem = nullptr;

    uint8_t* at(uint32_t addr) {
        return mem->data() + ((addr - kMainBase) & (kMainSize - 1u));
    }
    uint8_t read8(uint32_t addr) override { return *at(addr); }
    uint16_t read16(uint32_t addr) override {
        uint16_t io;
        if (ds_io_read16(addr, &io)) return io;
        uint16_t v;
        std::memcpy(&v, at(addr), 2);
        return v;
    }
    uint32_t read32(uint32_t addr) override {
        uint32_t io;
        if (ds_io_read32(addr, &io)) return io;
        uint32_t v;
        std::memcpy(&v, at(addr), 4);
        return v;
    }
    void write8(uint32_t addr, uint8_t v) override { *at(addr) = v; }
    void write16(uint32_t addr, uint16_t v) override {
        if (ds_io_write16(addr, v)) return;
        std::memcpy(at(addr), &v, 2);
    }
    void write32(uint32_t addr, uint32_t v) override {
        if (ds_io_write32(addr, v)) return;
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
    return mem_read32(addr);
}
uint16_t bus_read_u16_slow(uint32_t addr) {
    uint16_t io;
    if (ds_io_read16(addr, &io)) return io;
    uint16_t v;
    std::memcpy(&v, mem_at(g_mem.data(), addr), 2);
    return v;
}
uint8_t bus_read_u8_slow(uint32_t addr) {
    return *mem_at(g_mem.data(), addr);
}
void bus_write_u32_slow(uint32_t addr, uint32_t v) {
    if (ds_io_write32(addr, v)) return;
    mem_write32(addr, v);
}
void bus_write_u16_slow(uint32_t addr, uint16_t v) {
    if (ds_io_write16(addr, v)) return;
    std::memcpy(mem_at(g_mem.data(), addr), &v, 2);
}
void bus_write_u8_slow(uint32_t addr, uint8_t v) {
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
bool runtime_should_yield_slow(void) { return false; }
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

// This is the only generated-entry path. It always resolves through the
// emitted table; there is no per-function switch in the harness.
static void call_generated_at(uint32_t pc) {
    if (g_inject_dispatch_miss) {
        runtime_dispatch_miss(pc);
        return;
    }
    const unsigned thumb = pc & 1u;
    const uint32_t addr = pc & ~1u;
    if (g_stop != 0u && addr == g_stop) {
        ++g_stats.sentinel_dispatches;
        return;
    }
    const NdsDispatchEntry* entry = lookup_dispatch(addr, thumb);
    if (!entry) {
        ++g_stats.dispatch_misses;
        std::fprintf(stderr, "dispatch miss: pc=0x%08X thumb=%u", pc, thumb);
        nl_err();
        return;
    }
    ++g_stats.table_entries;
    if (irq_pending()) {
        ++g_irq_deliveries;
        armv4t::PackedCpuStateView view(g_cpu);
        armv4t::Interpreter::enter_irq(view, addr);
        call_generated_at(g_cpu.R[15]);
        return;
    }
    g_cpu.R[15] = addr;
    entry->fn();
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
    g_insn_count[0] = 0;
    g_insn_count[1] = 0;
    g_runtime_cycles = 0;
    g_return_stack.clear();
    g_stats = {};
    init_generated_bus();
    fixture(g_mem.data());

    call_generated_at(g_start);

    GenResult out{};
    for (int i = 0; i < 16; ++i) out.r[i] = g_cpu.R[i];
    out.cpsr = g_cpu.cpsr;
    out.mem_hash = fnv1a(g_mem.data(), g_mem.size());
    out.insn_count = static_cast<unsigned>(g_insn_count[0]);
    out.completed = g_stats.sentinel_dispatches > 0 &&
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
    out.mem_hash = fnv1a(g_mem.data(), g_mem.size());
    out.insn_count = static_cast<unsigned>(g_insn_count[0]);
    out.completed = g_stats.sentinel_dispatches > 0 &&
                    g_stats.bad_entries == 0 && g_stats.dispatch_misses == 0;
    return out;
}

RefResult run_reference() {
    std::vector<uint8_t> mem(kMainSize);
    fixture(mem.data());
    RefBus bus;
    bus.mem = &mem;

    armv4t::CPUState cpu{};
    cpu.R[0] = kList;
    cpu.R[1] = 3;
    cpu.R[13] = kStack;
    cpu.R[14] = kSentinel;
    cpu.R[15] = g_start;
    cpu.cpsr.mode = 0x10;
    cpu.thumb = false;

    unsigned steps = 0;
    while ((cpu.R[15] & ~1u) != (kSentinel & ~1u) &&
           !(g_stop != 0u && (cpu.R[15] & ~1u) == g_stop) &&
           steps < kReferenceStepLimit) {
        if (irq_pending() &&
            lookup_dispatch(cpu.R[15] & ~1u, 0) != nullptr) {
            ++g_irq_deliveries;
            armv4t::Interpreter::enter_irq(cpu, cpu.R[15] & ~1u);
            continue;
        }
        const uint32_t word = bus.read32(cpu.R[15]);
        const auto instr = armv4t::ArmDecoder::decode(word, cpu.R[15]);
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
    out.mem_hash = fnv1a(mem.data(), mem.size());
    out.steps = steps;
    out.completed = (cpu.R[15] & ~1u) == (kSentinel & ~1u) ||
                    (g_stop != 0u && (cpu.R[15] & ~1u) == g_stop);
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
    out.mem_hash = fnv1a(g_mem.data(), g_mem.size());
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
    out.mem_hash = fnv1a(mem.data(), mem.size());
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
    out.mem_hash = fnv1a(mem.data(), mem.size());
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
        std::fprintf(stderr, "usage: %s ARM9.bin [--check-switch|--check-function] [--start ADDR] [--stop ADDR] [--inject-dispatch-miss]", argv[0]);
        nl_err();
        return 2;
    }
    g_arm9_image = argv[1];
    // The reset-path wrapper passes options through only where it knows
    // them, so the IRQ fixture is enabled by environment.
    if (std::getenv("CTR050_IRQ") != nullptr) g_irq_delivery = true;
    for (int i = 2; i < argc; ++i) {
        if (std::strcmp(argv[i], "--check-switch") == 0) {
            return run_switch_checks();
        }
        if (std::strcmp(argv[i], "--check-function") == 0) {
            return run_const_checks();
        }
        if (std::strcmp(argv[i], "--inject-dispatch-miss") == 0) {
            g_inject_dispatch_miss = true;
            continue;
        }
        if (std::strcmp(argv[i], "--irq") == 0) {
            g_irq_delivery = true;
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
        std::fprintf(stderr, "unknown option: %s", argv[i]);
        nl_err();
        return 2;
    }

    const auto gen = run_generated();
    const auto ref = run_reference();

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

    bool regs = gen.cpsr == ref.cpsr;
    for (int i = 0; i < 16; ++i)
        if (gen.r[i] != ref.r[i]) regs = false;
    const bool mem = gen.mem_hash == ref.mem_hash;
    const bool dispatch = g_stats.bad_entries == 0 &&
                          g_stats.dispatch_misses == 0;
    const bool completion = gen.completed && ref.completed;
    const bool insns = gen.insn_count == ref.steps;
    std::printf("irq: deliveries=%u", g_irq_deliveries);
    nl_out();
    std::printf("compare: registers=%s cpsr=%s memory=%s dispatch=%s completion=%s insns=%s (%u/%u)",
                regs ? "PASS" : "FAIL", gen.cpsr == ref.cpsr ? "PASS" : "FAIL",
                mem ? "PASS" : "FAIL", dispatch ? "PASS" : "FAIL",
                completion ? "PASS" : "FAIL", insns ? "PASS" : "FAIL",
                gen.insn_count, ref.steps);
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
    return (regs && mem && dispatch && completion && insns) ? 0 : 1;
}
