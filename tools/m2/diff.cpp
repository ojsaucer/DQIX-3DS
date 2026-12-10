// M2 scripted differential harness: run a sequence of generated-bank calls
// through the bridge and through the reference IR interpreter, compare the
// state at every step, and print one deterministic digest.
//
// This is host evidence only. It does not boot the game, model interrupts or
// timing, or prove anything about target execution.
//
// The script is the only input that selects the calls. tools/m2/diff_script.py
// validates and normalizes it; this harness reads the normalized plan (setup
// writes `m8|m16|m32 addr value`, then steps `s entry r0 r1 r2 r3 r13 r14
// limit`) and rejects anything else, so a malformed plan cannot be compared
// by accident.
//
// Every step runs twice on identical memory and registers: once through
// src/core/generated_runtime.c on the generated bank, once through the
// reference IR interpreter. A step is `executed` when both reach the stop
// marker, `fault-parity` when both stop at the same instruction outside the
// 4 MiB window, `bounded` when both hit the instruction budget, `skipped`
// when the guest leaves the generated bank (printed with its target), and
// `FAIL` otherwise. A dispatch miss is always a FAIL, and a skip never
// counts as a comparison.
//
// The generated bank is not part of the repository. Build with
// scripts/check_m2_diff.sh --bank DIR --arm9 PATH --script PATH.
#include "runtime_arm.h"

#include "arm_decode.h"
#include "thumb_decode.h"
#include "interpreter.h"

#include "dqix3ds/cp15.h"
#include "dqix3ds/cp15_guest.h"
#include "dqix3ds/cpu_abi.h"
#include "dqix3ds/generated_runtime.h"
#include "dqix3ds/guest_cpu.h"
#include "dqix3ds/memory.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <vector>
#include "dqix3ds/ds_mmio.h"
#include "dqix3ds/guest_bios.h"
#include "dqix3ds/guest_irq.h"
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

namespace {

constexpr uint32_t kMainBase = 0x02000000u;
constexpr uint32_t kMainSize = 0x00400000u;  // DS main RAM: 4 MiB
constexpr uint32_t kList = 0x02100000u;
constexpr uint32_t kRecords = 0x02100100u;
constexpr uint32_t kSentinel = 0xDEADBEEFu;
constexpr unsigned kMaxSteps = 4096u;

const char *g_arm9_image = nullptr;

uint8_t g_ram[kMainSize];
// CTR-380: the replaced firmware's stores go to the running engine's
// memory, so the reference gets the same event and the differential
// stays a comparison instead of a one-sided change.
// CTR-384: the service wrote the ARM7 mask word into a buffer of its own
// (`g_service_ram`), so the guest read a copy beside its own memory and waited
// forever. The service now uses the running engine's memory path: the harness
// bus for the bank, `RefBus` for the reference. One memory, two readers.
static void (*g_service_store32)(uint32_t addr, uint32_t value) = nullptr;
static uint32_t (*g_service_load32)(uint32_t addr) = nullptr;

// CTR-380: forward declaration; the body sits beside the Arm7Bus watches.
void watch_write(const char *cpu, uint32_t addr, uint32_t value, uint32_t pc);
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

uint32_t fnv1a(uint32_t hash, uint32_t value) {
    hash ^= value;
    return hash * 16777619u;
}

struct PlanWrite {
    unsigned width;
    uint32_t addr;
    uint32_t value;
};

struct PlanStep {
    uint32_t entry;
    uint32_t r[16];  // r0..r14 (CTR-366), indexed by register number
    unsigned limit;
};

struct Plan {
    std::vector<PlanWrite> writes;
    std::vector<PlanStep> steps;
};

bool parse_u32(const std::string &text, uint32_t *out) {
    if (text.empty() || text[0] != '0' || (text.size() > 2 && text[1] != 'x')) {
        return false;
    }
    char *end = nullptr;
    const unsigned long value = std::strtoul(text.c_str() + 2, &end, 16);
    if (!end || *end != '\0' || value > 0xFFFFFFFFul) {
        return false;
    }
    *out = static_cast<uint32_t>(value);
    return true;
}

bool load_plan(const char *path, Plan *plan, std::string *error) {
    std::ifstream in(path);
    if (!in) {
        *error = std::string("cannot open plan: ") + path;
        return false;
    }
    std::string line;
    unsigned number = 0;
    while (std::getline(in, line)) {
        ++number;
        std::istringstream fields(line);
        std::string kind;
        fields >> kind;
        if (kind.empty()) {
            continue;
        }
        if (kind == "m8" || kind == "m16" || kind == "m32") {
            PlanWrite write{};
            write.width = kind == "m8" ? 1u : kind == "m16" ? 2u : 4u;
            std::string addr;
            std::string value;
            fields >> addr >> value;
            if (!parse_u32(addr, &write.addr) || !parse_u32(value, &write.value)) {
                *error = "plan line " + std::to_string(number) +
                         ": malformed setup write";
                return false;
            }
            plan->writes.push_back(write);
            continue;
        }
        if (kind == "s") {
            PlanStep step{};
            std::string entry;
            fields >> entry;
            if (!parse_u32(entry, &step.entry)) {
                *error = "plan line " + std::to_string(number) +
                         ": malformed step entry";
                return false;
            }
            for (unsigned i = 0; i < 15; ++i) {
                std::string reg;
                fields >> reg;
                if (!parse_u32(reg, &step.r[i])) {
                    *error = "plan line " + std::to_string(number) +
                             ": malformed step register";
                    return false;
                }
            }
            std::string limit;
            fields >> limit;
            char *end = nullptr;
            const unsigned long value =
                std::strtoul(limit.c_str(), &end, 10);
            if (limit.empty() || !end || *end != '\0' || value == 0) {
                *error = "plan line " + std::to_string(number) +
                         ": malformed step limit";
                return false;
            }
            step.limit = static_cast<unsigned>(value);
            plan->steps.push_back(step);
            continue;
        }
        *error = "plan line " + std::to_string(number) +
                 ": unknown record " + kind;
        return false;
    }
    if (plan->steps.empty() || plan->steps.size() > kMaxSteps) {
        *error = "plan has an implausible step count";
        return false;
    }
    return true;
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

// The image supplies the guest code both sides read; the synthetic two-word
// list at kList is the only data a step needs for the recorded start.
void base_memory(uint8_t *mem) {
    std::memset(mem, 0, kMainSize);
    const auto &image = arm9_image();
    std::memcpy(mem, image.data(), image.size());
    put32(mem, kList, kRecords);
    put16(mem, kList + 4, 4);
}

void apply_writes(uint8_t *mem, const std::vector<PlanWrite> &writes) {
    for (const PlanWrite &write : writes) {
        switch (write.width) {
            case 1: {
                const uint8_t value = static_cast<uint8_t>(write.value);
                std::memcpy(mem_at(mem, write.addr), &value, 1);
                break;
            }
            case 2: {
                const uint16_t value = static_cast<uint16_t>(write.value);
                std::memcpy(mem_at(mem, write.addr), &value, 2);
                break;
            }
            default: {
                const uint32_t value = write.value;
                std::memcpy(mem_at(mem, write.addr), &value, 4);
                break;
            }
        }
    }
}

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

uint32_t memory_hash(const uint8_t *mem) {
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < kMainSize; ++i) {
        hash = fnv1a(hash, mem[i]);
    }
    return hash;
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
uint32_t g_runtime_deep_trace = 1;
unsigned long long g_runtime_cycles = 0;
unsigned long long g_nds_fast_limit = 0;

// CTR-379: the per-instruction IRQ boundary. The emitted bank already polls
// runtime_should_yield() at the top of every instruction, and that poll reaches
// runtime_should_yield_slow() whenever the cycle deadline has passed. With the
// deadline at 0 the poll is out of line on every instruction, which is where an
// interrupt is raised and taken. Nothing here runs unless --irq-test arms it.
bool g_irq_test_armed = false;
unsigned g_irq_raise_at = 0;   // instruction index at which IF is raised
bool g_irq_raised = false;
bool g_irq_ready = false;      // eligible at the previous boundary
bool g_irq_in_handler = false;
bool g_irq_unwound = false;    // the bank returned to hand control back
uint32_t g_irq_prev_pc = 0;    // boundary PC where eligibility was seen
uint32_t g_irq_return_pc = 0;  // LR_irq: where the handler returns to
unsigned g_irq_deliveries = 0;
unsigned long long g_irq_index = 0;
uint32_t g_irq_pc = 0;
uint32_t g_irq_cpsr_before = 0;
uint32_t g_irq_sp_before = 0;
uint32_t g_irq_sp_after = 0;
uint32_t g_irq_handler = 0;
const char *g_irq_enter_name = "not-attempted";
bool g_irq_table_mode = false;  // CTR-381: real path, table at DTCM+0
unsigned long long g_irq_install_pc = 0;
uint32_t g_irq_table_bit = 0;
uint32_t g_irq_table_handler = 0;
uint32_t g_irq_table_words[8] = {};
bool g_irq_ack_after_handler = true;
uint32_t g_irq_cpsr_after = 0;
uint32_t g_irq_resume_pc = 0;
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
// CTR-370: the ITCM shard is optional. A bank directory without one (the
// reset-fixed generation) must still link, so these are weak and a NULL
// address means the harness registers one bank only.
extern const NdsDispatchEntry g_dispatch_arm9_itcm[] __attribute__((weak));
extern const unsigned g_dispatch_arm9_itcm_len __attribute__((weak));

}  // extern "C"

DQ_CPU_ABI_ASSERT(ArmCpuState);

namespace {

FaultInfo g_fault;
int g_walk_probe_flag = 0;
// CTR-367: set only by `--bench`, around the timed loops.
bool g_hash_off = false;

// CTR-373: `g_fault` keeps the first fault of a run, because fault parity
// compares the state at that first instruction. The walk also needs the fault
// that actually ended the run, so the last one is recorded separately.
uint32_t g_fault_last_pc = 0;
uint32_t g_fault_last_addr = 0;

void capture_fault(bool dispatch, uint32_t pc, uint32_t addr) {
    g_fault_last_pc = pc;
    g_fault_last_addr = addr;
    if (dispatch && g_walk_probe_flag != 0 && !g_fault.valid) {
        std::printf("jump: kind=unresolved pc=0x%08X lr=0x%08X chain_addr=0x%08X "
                    "sp=0x%08X\n",
                    pc, g_cpu.R[14], addr, g_cpu.R[13]);
    }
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
    g_fault.mem_hash = 2166136261u;
    for (size_t i = 0; i < kMainSize; ++i) {
        g_fault.mem_hash = fnv1a(g_fault.mem_hash, g_ram[i]);
    }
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
    "ctr016-scripted",
    &bank_lookup,
    nullptr,
    g_dispatch_arm9_block_len,
};

// CTR-370: the guest's own ITCM code (the image's itcm.bin copied to
// 0x00000000 and reached through its 0x01FF8000 mirror) is a second bank, the
// same pairing the console build registers.
bool itcm_lookup(void *context, uint32_t addr, unsigned thumb,
                 void (**out_fn)(void)) {
    (void)context;
    if (&g_dispatch_arm9_itcm_len == nullptr) {
        return false;
    }
    for (unsigned i = 0; i < g_dispatch_arm9_itcm_len; ++i) {
        const NdsDispatchEntry &entry = g_dispatch_arm9_itcm[i];
        if (entry.addr != addr || entry.thumb != thumb) {
            continue;
        }
        if (entry.validation != nullptr) {
            return false;
        }
        *out_fn = entry.fn;
        return true;
    }
    return false;
}

dq_generated_bank g_itcm_bank = {
    "ctr016-itcm",
    &itcm_lookup,
    nullptr,
    1,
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
    if (&g_dispatch_arm9_itcm_len != nullptr && g_dispatch_arm9_itcm_len != 0u) {
        g_itcm_bank.count = g_dispatch_arm9_itcm_len;
        if (dq_runtime_register_bank_ex(&g_rt, &g_itcm_bank, nullptr) !=
            DQ_BANK_ACCEPTED) {
            std::fprintf(stderr, "itcm bank registration refused\n");
            return false;
        }
    }
    return true;
}

}  // namespace

namespace {

// CTR-362: the DS I/O page, 0x04000000..0x04000FFF, as a shadow register file.
// The guest is 4 MiB of main RAM plus hardware registers; a store to a register
// is not a bus error, it is a hardware effect. Reads return the shadow, writes
// update it, and every access is logged. Only the registers whose answer needs a
// service decision stop the run: the ARM7 IPC block, which must be answered by
// the other CPU and not by a shadow byte.
// CTR-364: DMA channels 0..3. A write to a channel's control half-word with the
// enable bit set performs the transfer the control word describes: source and
// destination control bits choose increment, decrement or fixed, bit 10 chooses
// 32-bit units, and CNT_L holds the unit count (0 means the maximum).
struct DmaChannel {
    uint32_t sad;
    uint32_t dad;
    uint32_t cnt_l;
    uint32_t cnt_h;
    bool busy;
    bool done;
};
DmaChannel g_dma[4];

uint8_t g_io[0x1000];
unsigned g_io_reads = 0;
unsigned g_io_writes = 0;
unsigned g_io_stop = 0;
uint32_t g_io_stop_addr = 0;

constexpr uint32_t kIoBase = 0x04000000u;
constexpr uint32_t kIoEnd = 0x04001000u;

bool io_page(uint32_t addr) { return addr >= kIoBase && addr < kIoEnd; }

// CTR-375: the ARM7 IPC block, matched to the oracle instead of to memory.
// melonDS 1.1 `NDS::ARM9IOWrite16` at 0x04000180 and `NDS::ARM7IOWrite16` at
// the same address do the same thing on both sides: bits 8-11 of the written
// value are the sending CPU's four bits, and bits 0-3 hold the other CPU's
// four bits and are read-only. GBATEK v3.06 says the same: "0-3 R Data input
// from remote CPU; 8-11 R/W Data output to remote CPU". So the two sources
// agree, and the CTR-374 model, which put the output in 0-3, was wrong.
// The FIFO control register also follows melonDS: bit 0 send-empty, bit 1
// send-full, bit 8 receive-empty, bit 9 receive-full, bit 15 enable, bit 14
// error, bit 10 receive IRQ enable, bit 2 send IRQ enable, bit 3 clear send.
constexpr uint32_t kIpcSyncAddr = 0x04000180u;
constexpr uint32_t kIpcCntAddr = 0x04000184u;
constexpr uint32_t kIpcSendAddr = 0x04000188u;
constexpr uint32_t kIpcRecvAddr = 0x04100000u;
constexpr size_t kIpcFifoWords = 16u;

struct IpcState {
    std::deque<uint32_t> to_arm7;  // sent by the ARM9
    std::deque<uint32_t> to_arm9;  // sent by the ARM7
    uint8_t sync_sent[2] = {0, 0};    // own four bits, the register's 8-11
    uint16_t sync_flags[2] = {0, 0};  // bit 14: IRQ enable from the other CPU
    uint16_t cnt[2] = {0, 0};         // IPCFIFOCNT, one per CPU
    unsigned sent = 0;
    unsigned received = 0;
    // CTR-375: the ARM7 high-level service. No SDK FIFO command contract has
    // been established, so it answers the boot sync and stops on the first
    // request id instead of inventing a reply.
    bool service_sync = false;     // the ARM7's boot handshake is running
    uint8_t service_nibble = 0;    // the value the ARM7 holds right now
    bool service_stopped = false;
    bool service_mask_done = false;  // the firmware's mask write
    uint32_t service_id = 0;
    unsigned service_words = 0;
};

IpcState g_ipc_gen;
IpcState g_ipc_ref;

// CTR-377: the guest-cycle timeline, separate from presentation. One executed
// instruction is one guest cycle in this harness (no waitstates yet), and the
// frame length is the DS bus clock's: 33,513,982 Hz / 59.8261 Hz = 560,186.
// A frame being presented never moves this clock; only executed instructions
// do, and the walk line reports the model so the number is never implied.
constexpr uint64_t kGuestCyclesPerFrame = 560186u;

// CTR-378: one implementation of the interrupt registers. The harness I/O page
// is mapped to the production dq_ds_io, so IME/IE/IF and the IPC service have a
// single owner (src/core/ds_mmio.c + guest_irq.c + ipc.c) instead of a copy
// beside them. `width` is in bytes, as dq_ds_io_read/write document.
dq_ds_io g_ds_gen;
dq_ds_io g_ds_ref;

struct GuestTimeline {
    uint64_t cycles = 0;
    uint64_t vblanks = 0;
    unsigned deliveries = 0;
};

GuestTimeline g_timeline;

constexpr uint32_t kImeAddr = 0x04000208u;
constexpr uint32_t kIeAddr = 0x04000210u;
constexpr uint32_t kIfAddr = 0x04000214u;
constexpr uint32_t kIrqHandlerPtr = 0x027E3FDCu;  // dq_guest_irq.h
constexpr uint32_t kIrqHandlerLegacy = 0x027E3FFCu;  // no writer found

// The harness maps only the interrupt block to dq_ds_io for now; every other
// register still goes to its shadow, so the binding cannot change behaviour it
// does not own. Width is in bytes.
bool irq_addr(uint32_t addr, unsigned width) {
    return (width == 4u &&
            (addr == kImeAddr || addr == kIeAddr || addr == kIfAddr)) ||
           (width == 2u &&
            (addr == kImeAddr || addr == kIeAddr || addr == kIfAddr));
}

// VBlank on guest time. Returns how many events fired.
uint64_t timeline_advance(dq_ds_io &irq, uint64_t insns) {
    g_timeline.cycles += insns;
    const uint64_t fired = g_timeline.cycles / kGuestCyclesPerFrame;
    if (fired == 0u) {
        return 0u;
    }
    g_timeline.cycles -= fired * kGuestCyclesPerFrame;
    g_timeline.vblanks += fired;
    dq_guest_irq_raise(&irq.irq, DQ_GUEST_IF_VBLANK);
    return fired;
}

bool ipc_addr(uint32_t addr) {
    return (addr >= kIpcSyncAddr && addr < kIpcSyncAddr + 4u) ||
           (addr >= kIpcCntAddr && addr < kIpcCntAddr + 4u) ||
           addr == kIpcSendAddr || addr == kIpcRecvAddr;
}

uint16_t ipc_cnt_value(const IpcState &ipc, bool is_arm9) {
    const unsigned me = is_arm9 ? 0u : 1u;
    const std::deque<uint32_t> &tx = is_arm9 ? ipc.to_arm7 : ipc.to_arm9;
    const std::deque<uint32_t> &rx = is_arm9 ? ipc.to_arm9 : ipc.to_arm7;
    uint16_t value = ipc.cnt[me];
    if (tx.empty()) {
        value |= 0x0001u;  // send FIFO empty
    } else if (tx.size() >= kIpcFifoWords) {
        value |= 0x0002u;  // send FIFO full
    }
    if (rx.empty()) {
        value |= 0x0100u;  // receive FIFO empty
    } else if (rx.size() >= kIpcFifoWords) {
        value |= 0x0200u;  // receive FIFO full
    }
    return value;
}

// CTR-376: the ARM7 boot handshake, from the oracle trace and not from a
// guess. The ARM7 boot firmware at 0x037FE9E0 writes IPCSYNC 0x0800, then
// 0x0700, then steps its own four bits down 0x0600, 0x0500 ... 0x0000, one
// step for each value the ARM9 echoes back. The ARM9 sees 7, 6, 5, 4, 3, 2, 1,
// 0 and its poll counts the changes. See docs/workbench/M2_WALK.md.
void ipc_service_boot(IpcState &ipc, uint32_t pc) {
    if (ipc.service_sync) {
        return;
    }
    ipc.service_sync = true;
    ipc.service_nibble = 7;
    ipc.sync_sent[1] = ipc.service_nibble;
    std::printf("ipc: service arm7-sync out=0x7 sequence=0x0700..0x0000 "
                "evidence=0x037FE9E0 pc=0x%08X\n",
                pc);
}

// One step per ARM9 echo: the firmware waits for the ARM9 to copy the value
// back before it writes the next one.
void ipc_service_sync_step(IpcState &ipc, uint8_t echoed, uint32_t pc) {
    if (!ipc.service_sync || ipc.service_nibble == 0) {
        return;
    }
    if (echoed != ipc.service_nibble) {
        return;
    }
    --ipc.service_nibble;
    ipc.sync_sent[1] = ipc.service_nibble;
    std::printf("ipc: service arm7-sync out=0x%X after the echo pc=0x%08X\n",
                (unsigned)ipc.service_nibble, pc);
    if (ipc.service_nibble == 0u && !ipc.service_mask_done) {
        // CTR-380: the oracle trace shows the boot firmware doing exactly two
        // stores to the ARM7 interrupt mask at the end of this handshake:
        //   arm7 w32 addr=0x027FFF8C val=0x00000000 pc=0x037FE96C  (clear)
        //   arm7 w32 addr=0x027FFF8C val=0x00001000 pc=0x037FEA6C  (bit 12)
        // The ARM9 then copies that value into its own word at 0x020CAE5C.
        // This is the replaced firmware's own write, replayed at the same point
        // in the same handshake, not a flag the test sets.
        ipc.service_mask_done = true;
        const uint32_t kArm7MaskWord = 0x027FFF8Cu;
        const uint32_t mask = 0x00001000u;  // interrupt source 12
        if (g_service_store32 != nullptr) {
            g_service_store32(kArm7MaskWord, mask);
        }
        // CTR-384: the firmware does not write the word once. The oracle trace
        // shows the same PC (0x037FEA6C) writing 0x00001000 and then
        // 0x00003000 in its enable loop, and the ARM9's card step waits for
        // bit 13 (0x2000), which only the second value carries. Both stores
        // come from the trace; neither value is chosen here.
        const uint32_t mask2 = 0x00003000u;
        if (g_service_store32 != nullptr) {
            g_service_store32(kArm7MaskWord, mask2);
        }
        const uint32_t readback =
            g_service_load32 != nullptr ? g_service_load32(kArm7MaskWord) : 0u;
        watch_write("firmware", kArm7MaskWord, mask, pc);
        std::printf("ipc: service arm7-mask word=0x%08X val=0x%08X "
                    "readback=0x%08X source=12 after the handshake\n",
                    kArm7MaskWord, mask, readback);
    }
}

// A request id with no established contract stops the service. It is never
// answered, and the id is reported so the contract can be written from it.
void ipc_service_request(IpcState &ipc, uint32_t word, uint32_t pc) {
    ++ipc.service_words;
    if (ipc.service_stopped) {
        return;
    }
    ipc.service_stopped = true;
    ipc.service_id = word;
    std::printf("ipc: service stop id=0x%08X word=0x%08X pc=0x%08X "
                "reason=no-contract\n",
                word, word, pc);
}

// CTR-374: the ARM7 IPC block is modelled now (ipc_read/ipc_write), so no
// register in the page is refused any more. The stop path stays for the day a
// register needs an answer the model cannot give.
bool io_needs_service(uint32_t) { return false; }

uint32_t ipc_read(IpcState &ipc, uint32_t addr, unsigned width, bool is_arm9,
                  uint32_t pc) {
    const unsigned me = is_arm9 ? 0u : 1u;
    if (addr == kIpcRecvAddr) {
        if ((ipc.cnt[me] & 0x8000u) == 0u) {
            return 0u;  // FIFO disabled reads 0, as melonDS does
        }
        std::deque<uint32_t> &rx = is_arm9 ? ipc.to_arm9 : ipc.to_arm7;
        if (rx.empty()) {
            ipc.cnt[me] |= 0x4000u;  // error: receive with an empty queue
            return 0u;
        }
        const uint32_t word = rx.front();
        rx.pop_front();
        ++ipc.received;
        std::printf("ipc: recv %s word=0x%08X pc=0x%08X left=%zu\n",
                    is_arm9 ? "arm9" : "arm7", word, pc, rx.size());
        return width == 32u ? word : (width == 16u ? (word & 0xFFFFu)
                                                  : (word & 0xFFu));
    }
    if (addr >= kIpcSyncAddr && addr < kIpcSyncAddr + 4u) {
        const uint16_t value =
            (uint16_t)((ipc.sync_sent[1u - me] & 0x0Fu) |
                       ((uint16_t)(ipc.sync_sent[me] & 0x0Fu) << 8) |
                       ipc.sync_flags[me]);
        if (width == 8u) {
            return (addr & 1u) != 0u ? ((value >> 8) & 0xFFu) : (value & 0xFFu);
        }
        return value;
    }
    if (addr >= kIpcCntAddr && addr < kIpcCntAddr + 4u) {
        const uint16_t value = ipc_cnt_value(ipc, is_arm9);
        if (width == 8u) {
            return (addr & 1u) != 0u ? ((value >> 8) & 0xFFu) : (value & 0xFFu);
        }
        return value;
    }
    return 0u;
}

void ipc_write(IpcState &ipc, uint32_t addr, unsigned width, uint32_t value,
               bool is_arm9, uint32_t pc) {
    const unsigned me = is_arm9 ? 0u : 1u;
    if (addr == kIpcSendAddr) {
        if ((ipc.cnt[me] & 0x8000u) == 0u) {
            std::printf("ipc: send %s refused word=0x%08X pc=0x%08X fifo-off\n",
                        is_arm9 ? "arm9" : "arm7", value, pc);
            return;
        }
        std::deque<uint32_t> &tx = is_arm9 ? ipc.to_arm7 : ipc.to_arm9;
        if (tx.size() >= kIpcFifoWords) {
            ipc.cnt[me] |= 0x4000u;  // error: send into a full queue
            std::printf("ipc: send %s dropped word=0x%08X pc=0x%08X fifo-full\n",
                        is_arm9 ? "arm9" : "arm7", value, pc);
            return;
        }
        tx.push_back(value);
        ++ipc.sent;
        std::printf("ipc: send %s word=0x%08X pc=0x%08X queued=%zu\n",
                    is_arm9 ? "arm9" : "arm7", value, pc, tx.size());
        if (is_arm9) {
            ipc_service_request(ipc, value, pc);
        }
        return;
    }
    if (addr >= kIpcSyncAddr && addr < kIpcSyncAddr + 4u) {
        // Bits 0-3 are the other CPU's data and cannot be written.
        if (width == 8u && (addr & 1u) == 0u) {
            return;
        }
        const uint8_t data = width == 8u ? (uint8_t)(value & 0x0Fu)
                                         : (uint8_t)((value >> 8) & 0x0Fu);
        const uint16_t irq = width == 8u ? (uint16_t)((value & 0x40u) ? 0x4000u : 0u)
                                        : (uint16_t)(value & 0x4000u);
        ipc.sync_sent[me] = data;
        ipc.sync_flags[me] = irq;
        std::printf("ipc: sync %s out=0x%X reg=0x%04X pc=0x%08X\n",
                    is_arm9 ? "arm9" : "arm7", data,
                    (unsigned)(((unsigned)data << 8) | (irq ? 0x4000u : 0u)), pc);
        if (is_arm9) {
            ipc_service_sync_step(ipc, data, pc);
        }
        return;
    }
    if (addr >= kIpcCntAddr && addr < kIpcCntAddr + 4u) {
        const uint16_t written =
            width == 8u && (addr & 1u) != 0u ? (uint16_t)((value & 0xFFu) << 8)
                                            : (uint16_t)(value & 0xFFFFu);
        if ((written & 0x0008u) != 0u) {
            (is_arm9 ? ipc.to_arm7 : ipc.to_arm9).clear();
        }
        if ((written & 0x4000u) != 0u) {
            ipc.cnt[me] &= (uint16_t)~0x4000u;  // write 1 clears the error bit
        }
        ipc.cnt[me] =
            (uint16_t)((written & 0x8404u) | (ipc.cnt[me] & 0x4000u));
        std::printf("ipc: cnt %s write=0x%04X stored=0x%04X pc=0x%08X\n",
                    is_arm9 ? "arm9" : "arm7", (unsigned)written,
                    (unsigned)ipc.cnt[me], pc);
        if (is_arm9 && (written & 0x8000u) != 0u) {
            ipc_service_boot(ipc, pc);
        }
        return;
    }
}

// Physical access for a DMA transfer: the I/O shadow, then main RAM.
bool io_backed(uint32_t addr) {
    return io_page(addr) || (addr >= kMainBase && addr - kMainBase < kMainSize);
}

uint8_t io_read_byte(uint32_t addr) {
    if (io_page(addr)) {
        return g_io[addr - kIoBase];
    }
    return g_ram[addr - kMainBase];
}

void io_write_byte(uint32_t addr, uint8_t value) {
    if (io_page(addr)) {
        g_io[addr - kIoBase] = value;
    } else {
        g_ram[addr - kMainBase] = value;
    }
}

// CTR-364: run one DMA channel and log exactly what moved.
void io_dma_start(unsigned ch) {
    DmaChannel &c = g_dma[ch];
    const unsigned width = (c.cnt_h & (1u << 10)) != 0 ? 32u : 16u;
    const unsigned unit_bytes = width / 8u;
    unsigned units = c.cnt_l & 0x1FFFu;
    if (units == 0) {
        units = width == 32u ? 0x10000u : 0x4000u;
    }
    const int src_step = (c.cnt_h >> 7) & 3u;
    const int dst_step = (c.cnt_h >> 5) & 3u;
    c.busy = true;
    unsigned copied = 0;
    uint32_t sad = c.sad;
    uint32_t dad = c.dad;
    for (unsigned i = 0; i < units; ++i) {
        bool ok = true;
        for (unsigned b = 0; b < unit_bytes; ++b) {
            if (!io_backed(sad + b) || !io_backed(dad + b)) {
                ok = false;
            }
        }
        if (!ok) {
            break;
        }
        for (unsigned b = 0; b < unit_bytes; ++b) {
            io_write_byte(dad + b, io_read_byte(sad + b));
        }
        ++copied;
        sad += src_step == 1 ? -unit_bytes : (src_step == 0 ? unit_bytes : 0);
        dad += dst_step == 1 ? -unit_bytes : (dst_step == 0 ? unit_bytes : 0);
    }
    c.busy = false;
    c.done = true;
    std::printf("dma: ch=%u sad=0x%08X dad=0x%08X units=%u width=%u "
                "src_step=%d dst_step=%d copied_units=%u copied_bytes=%u\n",
                ch, c.sad, c.dad, units, width, src_step, dst_step, copied,
                copied * unit_bytes);
}

void io_dma_write(uint32_t addr, uint32_t value, unsigned width_bits) {
    for (unsigned ch = 0; ch < 4; ++ch) {
        const uint32_t base = 0x040000B0u + ch * 12u;
        if (addr < base || addr + width_bits / 8u > base + 12u) {
            continue;
        }
        const uint32_t off = addr - base;
        if (off == 0 && width_bits == 32) {
            g_dma[ch].sad = value;
        } else if (off == 4 && width_bits == 32) {
            g_dma[ch].dad = value;
        } else if (off == 8 && width_bits == 32) {
            g_dma[ch].cnt_l = value & 0xFFFFu;
            g_dma[ch].cnt_h = value >> 16;
            if ((g_dma[ch].cnt_h & (1u << 15)) != 0) {
                io_dma_start(ch);
            }
        } else if (off == 0) {
            g_dma[ch].sad = value;
        } else if (off == 4) {
            g_dma[ch].dad = value;
        } else if (off == 2) {
            g_dma[ch].cnt_l = value;
        } else if (off == 6) {
            g_dma[ch].cnt_h = value;
            if ((value & (1u << 15)) != 0) {
                io_dma_start(ch);
            }
        }
        return;
    }
}

void io_log(char kind, uint32_t addr, uint32_t value, unsigned width) {
    if (kind == 'w') {
        ++g_io_writes;
    } else {
        ++g_io_reads;
    }
    std::printf("io: %s%u addr=0x%08X value=0x%0*X pc=0x%08X\n",
                kind == 'w' ? "write" : "read", width, addr, width / 4,
                value, g_cpu.R[15]);
}

// CTR-367: the guest ARM946E-S CP15 file (include/dqix3ds/cp15_guest.h), one
// copy per engine. The bridge had no resolver, so its first `mrc p15` recorded
// DQ_RUNTIME_FAULT_UNIMPLEMENTED, while the reference bus's default answer is 0
// and the run continued: two different machines from the first coprocessor
// access. Both sides now ask the same documented model, each with its own state.
dq_guest_cp15 g_cp15_bridge;
dq_guest_cp15 g_cp15_ref;
bool g_cp15_installed = false;

void reset_cp15() {
    dq_guest_cp15_init(&g_cp15_bridge);
    dq_guest_cp15_init(&g_cp15_ref);
    if (!g_cp15_installed) {
        g_cp15_installed = dq_guest_cp15_install(&g_cp15_bridge);
        if (!g_cp15_installed) {
            std::fprintf(stderr, "cp15: guest model not installed\n");
        }
    }
}

// A refused CP15 encoding stops the reference the same way the bridge stops: no
// value is invented, and the run is named instead of silently continuing.
struct Cp15Refused {
    const char *detail;
};

// CTR-370: the ARM946E-S TCMs, one pair per engine. The physical sizes come
// from the TCM size register c0,c0,2 (instruction 32 KiB, data 16 KiB) and are
// fixed in hardware; the c9,c1 region registers give the base. The guest writes
// c9,c1,1 = 0x20 (ITCM base 0) and c9,c1,0 = 0x027E000A (DTCM base
// 0x027E0000), so the region size field is clamped to the physical size instead
// of being trusted as an area code. The ARM9 ITCM is also mirrored at
// 0x01FF8000..0x01FFFFFF, which is where the repository's itcm.bin is linked.
constexpr uint32_t kItcmBytes = 32u * 1024u;
constexpr uint32_t kDtcmBytes = 16u * 1024u;
constexpr uint32_t kItcmMirrorBase = 0x01FF8000u;

// Four bytes of padding so a word access that starts on the last byte stays in
// allocated memory.
uint8_t g_itcm_gen[kItcmBytes + 4u];
uint8_t g_dtcm_gen[kDtcmBytes + 4u];
uint8_t g_itcm_ref[kItcmBytes + 4u];
uint8_t g_dtcm_ref[kDtcmBytes + 4u];
// CTR-370: the loader puts itcm.bin in ITCM before the guest runs. The guest's
// own copy (0x01FF8000 -> 0x00000000) is a no-op on hardware because the mirror
// is the same memory, so without this preload the reference would execute zeros
// where the generated ITCM bank executes the copied code.
std::vector<uint8_t> g_itcm_image;

void load_itcm_image(const char *path) {
    if (path == nullptr || *path == '\0') {
        return;
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        std::fprintf(stderr, "itcm image: cannot read %s\n", path);
        return;
    }
    g_itcm_image.assign(std::istreambuf_iterator<char>(in),
                        std::istreambuf_iterator<char>());
    if (g_itcm_image.size() > kItcmBytes) {
        g_itcm_image.resize(kItcmBytes);
    }
    std::printf("itcm image: %zu bytes from %s\n", g_itcm_image.size(), path);
}

void preload_itcm(uint8_t *itcm) {
    if (!g_itcm_image.empty()) {
        std::memcpy(itcm, g_itcm_image.data(), g_itcm_image.size());
    }
}

unsigned g_tcm_logged = 0;
unsigned g_tcm_reads = 0;
unsigned g_tcm_writes = 0;
unsigned g_tcm_dtcm_reads = 0;
unsigned g_tcm_dtcm_writes = 0;
unsigned g_tcm_itcm_reads = 0;
unsigned g_tcm_itcm_writes = 0;

struct TcmHit {
    uint8_t *bytes;
    const char *window;
};

TcmHit tcm_lookup(const dq_guest_cp15 &cp15, uint8_t *dtcm, uint8_t *itcm,
                  uint32_t addr, unsigned width) {
    const uint32_t bytes = width / 8u;
    if (dq_guest_cp15_itcm_enabled(&cp15)) {
        const uint32_t base = cp15.tcm_region[1] & 0xFFFFF000u;
        const uint32_t off = addr - base;
        if (off < kItcmBytes && bytes <= kItcmBytes - off) {
            return {itcm + off, "itcm"};
        }
    }
    // CTR-370: the 0x01FF8000 alias is a fixed window, checked whether or not the
    // c1 enable bit is set, because the loader's copy source lives there and the
    // guest reads it while it re-programs the TCM.
    const uint32_t mirror = addr - kItcmMirrorBase;
    if (mirror < kItcmBytes && bytes <= kItcmBytes - mirror) {
        return {itcm + mirror, "itcm-mirror"};
    }
    if (dq_guest_cp15_dtcm_enabled(&cp15)) {
        const uint32_t base = cp15.tcm_region[0] & 0xFFFFF000u;
        const uint32_t off = addr - base;
        if (off < kDtcmBytes && bytes <= kDtcmBytes - off) {
            return {dtcm + off, "dtcm"};
        }
    }
    return {nullptr, nullptr};
}

void tcm_note(char kind, const TcmHit &hit, uint32_t addr, uint32_t value,
              unsigned width);

// CTR-370: the other DS memory the ARM9 init touches: 2 KiB palette RAM,
// 656 KiB VRAM, 2 KiB OAM, and the 4 MiB main-RAM mirror that runs from
// 0x02400000 to 0x02FFFFFF (GBATEK memory map). Each engine gets its own copy,
// zeroed per run, so a reference read never sees a generated write.
constexpr uint32_t kPalBase = 0x05000000u;
constexpr uint32_t kPalBytes = 0x800u;
constexpr uint32_t kVramBase = 0x06000000u;
constexpr uint32_t kVramBytes = 0xA0000u;
constexpr uint32_t kOamBase = 0x07000000u;
constexpr uint32_t kOamBytes = 0x800u;
// CTR-371: the ARM9 has a second 4 KiB I/O page at 0x04001000 that the ARM7 also
// sees. The guest reads it, so it is a window, not a bus fault.
constexpr uint32_t kIo2Base = 0x04001000u;
constexpr uint32_t kIo2Bytes = 0x1000u;
constexpr uint32_t kRamMirrorBase = 0x02400000u;
constexpr uint32_t kRamMirrorEnd = 0x03000000u;
constexpr uint32_t kMainMask = 0x003FFFFFu;

uint8_t g_pal_gen[kPalBytes + 4u];
uint8_t g_vram_gen[kVramBytes + 4u];
uint8_t g_oam_gen[kOamBytes + 4u];
uint8_t g_pal_ref[kPalBytes + 4u];
uint8_t g_vram_ref[kVramBytes + 4u];
uint8_t g_oam_ref[kOamBytes + 4u];
uint8_t g_io2_gen[kIo2Bytes + 4u];
uint8_t g_io2_ref[kIo2Bytes + 4u];
unsigned g_hw_reads[5] = {0, 0, 0, 0, 0};
unsigned g_hw_writes[5] = {0, 0, 0, 0, 0};
const char *const kHwNames[5] = {"ram-mirror", "palette", "vram", "oam", "io2"};

struct HwHit {
    uint8_t *bytes;
    unsigned window;
};

HwHit hw_lookup(uint8_t *pal, uint8_t *vram, uint8_t *oam, uint8_t *io2,
                uint32_t addr, unsigned width) {
    const struct {
        uint32_t base;
        uint32_t bytes;
        uint8_t *data;
        unsigned index;
    } windows[] = {
        {kPalBase, kPalBytes, pal, 1},
        {kVramBase, kVramBytes, vram, 2},
        {kOamBase, kOamBytes, oam, 3},
        {kIo2Base, kIo2Bytes, io2, 4},
    };
    for (const auto &w : windows) {
        const uint32_t off = addr - w.base;
        if (off < w.bytes && width / 8u <= w.bytes - off) {
            return {w.data + off, w.index};
        }
    }
    return {nullptr, 0};
}

void hw_note(char kind, const HwHit &hit, uint32_t addr, uint32_t value,
             unsigned width) {
    if (kind == 'w') {
        ++g_hw_writes[hit.window];
    } else {
        ++g_hw_reads[hit.window];
    }
    if (g_tcm_logged < 24u) {
        ++g_tcm_logged;
        std::printf("mem: %s%u %s addr=0x%08X value=0x%0*X pc=0x%08X\n",
                    kind == 'w' ? "write" : "read", width, kHwNames[hit.window],
                    addr, width / 4, value, g_cpu.R[15]);
    }
}

// CTR-385: the slot-1 ROM window. The guest reads a cartridge header at
// 0x08000000; the window is a read-only view of the owner's image, so a probe
// returns the true byte. Nothing derived from it is written to a tracked file.
constexpr uint32_t kRomBase = 0x08000000u;
static std::vector<uint8_t> g_rom;
static unsigned g_rom_logged = 0;

static void rom_load(const char *path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        std::fprintf(stderr, "rom: cannot open %s\n", path);
        return;
    }
    g_rom.assign(std::istreambuf_iterator<char>(file),
                 std::istreambuf_iterator<char>());
    std::printf("rom: image=%s bytes=%zu window=0x%08X..0x%08X (read-only)\n",
                path, g_rom.size(), kRomBase,
                kRomBase + (g_rom.empty() ? 0u : (uint32_t)g_rom.size() - 1u));
}

static bool rom_read(uint32_t addr, unsigned width, uint32_t *value) {
    if (g_rom.empty() || addr < kRomBase) {
        return false;
    }
    const size_t offset = (size_t)(addr - kRomBase);
    const size_t bytes = (size_t)(width / 8u);
    if (bytes == 0u || offset + bytes > g_rom.size()) {
        return false;
    }
    uint32_t v = 0u;
    for (size_t i = 0; i < bytes; ++i) {
        v |= (uint32_t)g_rom[offset + i] << (8u * i);
    }
    *value = v;
    if (g_rom_logged < 8u) {
        ++g_rom_logged;
        std::printf("rom: read%u addr=0x%08X value=0x%0*X pc=0x%08X\n", width,
                    addr, (int)(width / 4), v, g_cpu.R[15]);
    }
    return true;
}

// Generated-engine memory outside the 4 MiB bus: TCM, palette/VRAM/OAM and the
// main-RAM mirror. Returns true when the access was served here.
bool aux_read_gen(uint32_t addr, unsigned width, uint32_t *value) {
    if (rom_read(addr, width, value)) {
        return true;
    }
    if (irq_addr(addr, width / 8u)) {
        uint32_t v = 0;
        if (dq_ds_io_read(&g_ds_gen, addr, width / 8u, &v)) {
            *value = v;
            return true;
        }
    }
    if (ipc_addr(addr)) {
        *value = ipc_read(g_ipc_gen, addr, width, true, g_cpu.R[15]);
        return true;
    }
    const TcmHit t =
        tcm_lookup(g_cp15_bridge, g_dtcm_gen, g_itcm_gen, addr, width);
    if (t.bytes != nullptr) {
        uint32_t v = 0;
        std::memcpy(&v, t.bytes, width / 8u);
        tcm_note('r', t, addr, v, width);
        *value = v;
        return true;
    }
    const HwHit h =
        hw_lookup(g_pal_gen, g_vram_gen, g_oam_gen, g_io2_gen, addr, width);
    if (h.bytes != nullptr) {
        uint32_t v = 0;
        std::memcpy(&v, h.bytes, width / 8u);
        hw_note('r', h, addr, v, width);
        *value = v;
        return true;
    }
    if (addr >= kRamMirrorBase && addr < kRamMirrorEnd &&
        width / 8u <= (kRamMirrorEnd - addr)) {
        uint32_t v = 0;
        std::memcpy(&v, g_ram + (addr & kMainMask), width / 8u);
        hw_note('r', HwHit{nullptr, 0}, addr, v, width);
        *value = v;
        return true;
    }
    return false;
}

bool aux_write_gen(uint32_t addr, unsigned width, uint32_t value) {
    watch_write("arm9", addr, value, dq_runtime_active_cpu()
                                              ? dq_runtime_active_cpu()->r[15]
                                              : 0u);
    if (irq_addr(addr, width / 8u)) {
        if (dq_ds_io_write(&g_ds_gen, addr, width / 8u, value)) {
            return true;
        }
    }
    if (ipc_addr(addr)) {
        ipc_write(g_ipc_gen, addr, width, value, true, g_cpu.R[15]);
        return true;
    }
    const TcmHit t =
        tcm_lookup(g_cp15_bridge, g_dtcm_gen, g_itcm_gen, addr, width);
    if (t.bytes != nullptr) {
        std::memcpy(t.bytes, &value, width / 8u);
        tcm_note('w', t, addr, value, width);
        return true;
    }
    const HwHit h =
        hw_lookup(g_pal_gen, g_vram_gen, g_oam_gen, g_io2_gen, addr, width);
    if (h.bytes != nullptr) {
        std::memcpy(h.bytes, &value, width / 8u);
        hw_note('w', h, addr, value, width);
        return true;
    }
    if (addr >= kRamMirrorBase && addr < kRamMirrorEnd &&
        width / 8u <= (kRamMirrorEnd - addr)) {
        std::memcpy(g_ram + (addr & kMainMask), &value, width / 8u);
        hw_note('w', HwHit{nullptr, 0}, addr, value, width);
        return true;
    }
    return false;
}

void tcm_note(char kind, const TcmHit &hit, uint32_t addr, uint32_t value,
              unsigned width) {
    const bool itcm = std::strcmp(hit.window, "dtcm") != 0;
    if (kind == 'w') {
        ++g_tcm_writes;
        (itcm ? g_tcm_itcm_writes : g_tcm_dtcm_writes) += 1;
    } else {
        ++g_tcm_reads;
        (itcm ? g_tcm_itcm_reads : g_tcm_dtcm_reads) += 1;
    }
    if (g_tcm_logged < 16u) {
        ++g_tcm_logged;
        std::printf("tcm: %s%u %s addr=0x%08X value=0x%0*X pc=0x%08X\n",
                    kind == 'w' ? "write" : "read", width, hit.window, addr,
                    width / 4, value, g_cpu.R[15]);
    }
}

}  // namespace

extern "C" {

uint32_t bus_read_u32_slow(uint32_t addr) {
    uint32_t value = 0;
    if (aux_read_gen(addr, 32, &value)) {
        return value;
    }
    if (io_page(addr)) {
        std::memcpy(&value, &g_io[addr - kIoBase], 4);
        io_log('r', addr, value, 32);
        return value;
    }
    if (!dq_bus_read32(&g_bus, addr, &value)) {
        capture_fault(false, g_cpu.R[15], addr);
        dq_runtime_bus_fault(&g_rt, addr, 32, false);
    }
    return value;
}

uint16_t bus_read_u16_slow(uint32_t addr) {
    uint16_t value = 0;
    uint32_t wide = 0;
    if (aux_read_gen(addr, 16, &wide)) {
        return (uint16_t)wide;
    }
    if (io_page(addr)) {
        std::memcpy(&value, &g_io[addr - kIoBase], 2);
        io_log('r', addr, value, 16);
        return value;
    }
    if (!dq_bus_read16(&g_bus, addr, &value)) {
        capture_fault(false, g_cpu.R[15], addr);
        dq_runtime_bus_fault(&g_rt, addr, 16, false);
    }
    return value;
}

uint8_t bus_read_u8_slow(uint32_t addr) {
    uint8_t value = 0;
    uint32_t wide = 0;
    if (aux_read_gen(addr, 8, &wide)) {
        return (uint8_t)wide;
    }
    if (io_page(addr)) {
        value = g_io[addr - kIoBase];
        io_log('r', addr, value, 8);
        return value;
    }
    if (!dq_bus_read8(&g_bus, addr, &value)) {
        capture_fault(false, g_cpu.R[15], addr);
        dq_runtime_bus_fault(&g_rt, addr, 8, false);
    }
    return value;
}

void bus_write_u32_slow(uint32_t addr, uint32_t value) {
    if (aux_write_gen(addr, 32, value)) {
        return;
    }
    if (io_page(addr)) {
        std::memcpy(&g_io[addr - kIoBase], &value, 4);
        io_log('w', addr, value, 32);
        io_dma_write(addr, value, 32);
        if (io_needs_service(addr)) {
            g_io_stop = g_io_stop ? g_io_stop : 1;
            g_io_stop_addr = addr;
            capture_fault(false, g_cpu.R[15], addr);
            dq_runtime_bus_fault(&g_rt, addr, 32, true);
        }
        return;
    }
    if (!dq_bus_write32(&g_bus, addr, value)) {
        capture_fault(false, g_cpu.R[15], addr);
        dq_runtime_bus_fault(&g_rt, addr, 32, true);
    }
}

void bus_write_u16_slow(uint32_t addr, uint16_t value) {
    if (aux_write_gen(addr, 16, value)) {
        return;
    }
    if (io_page(addr)) {
        std::memcpy(&g_io[addr - kIoBase], &value, 2);
        io_log('w', addr, value, 16);
        io_dma_write(addr, value, 16);
        if (io_needs_service(addr)) {
            g_io_stop = g_io_stop ? g_io_stop : 1;
            g_io_stop_addr = addr;
            capture_fault(false, g_cpu.R[15], addr);
            dq_runtime_bus_fault(&g_rt, addr, 16, true);
        }
        return;
    }
    if (!dq_bus_write16(&g_bus, addr, value)) {
        capture_fault(false, g_cpu.R[15], addr);
        dq_runtime_bus_fault(&g_rt, addr, 16, true);
    }
}

void bus_write_u8_slow(uint32_t addr, uint8_t value) {
    if (aux_write_gen(addr, 8, value)) {
        return;
    }
    if (io_page(addr)) {
        g_io[addr - kIoBase] = value;
        io_log('w', addr, value, 8);
        io_dma_write(addr, value, 8);
        if (io_needs_service(addr)) {
            g_io_stop = g_io_stop ? g_io_stop : 1;
            g_io_stop_addr = addr;
            capture_fault(false, g_cpu.R[15], addr);
            dq_runtime_bus_fault(&g_rt, addr, 8, true);
        }
        return;
    }
    if (!dq_bus_write8(&g_bus, addr, value)) {
        capture_fault(false, g_cpu.R[15], addr);
        dq_runtime_bus_fault(&g_rt, addr, 8, true);
    }
}

static bool is_stop_pc(uint32_t pc) {
    return (pc & ~1u) == (kSentinel & ~1u);
}

// CTR-360: run-to-return mode. When the guest branches to the caller's LR the
// function has returned, so the run stops there instead of at the budget. This
// is the address the earlier scripted runs never reached: every step stopped
// after one instruction at the entry address.
static bool g_walk_active = false;
// CTR-364: the last four dispatch requests, with the instruction that made them,
// so a stop names the branch instead of only its target.
static uint32_t g_trace_from[4] = {0, 0, 0, 0};
static uint32_t g_trace_to[4] = {0, 0, 0, 0};
static unsigned g_trace_n = 0;

// CTR-365: name the jump. Every runtime entry point logs the guest PC, the LR
// (the instruction that will return), the target, the link slot and the top four
// stack words, so a stop at a bad PC says which instruction produced it.
static void log_jump(const char *kind, uint32_t target, const NdsLinkSlot *slot) {
    if (!g_walk_active) {
        return;
    }
    const uint32_t sp = g_cpu.R[13];
    uint32_t stack[4] = {0, 0, 0, 0};
    for (unsigned i = 0; i < 4; ++i) {
        (void)dq_bus_read32(&g_bus, sp + i * 4u, &stack[i]);
    }
    std::printf("jump: kind=%s pc=0x%08X lr=0x%08X target=0x%08X slot=%p "
                "key=0x%08X fn=%p sp=0x%08X stack=[0x%08X 0x%08X 0x%08X "
                "0x%08X]\n",
                kind, g_cpu.R[15], g_cpu.R[14], target,
                (const void *)slot, slot ? slot->key : 0u,
                slot ? (void *)slot->fn : nullptr, sp, stack[0], stack[1],
                stack[2], stack[3]);
}

static void trace_dispatch(uint32_t pc) {
    g_trace_from[g_trace_n & 3u] = g_cpu.R[15];
    g_trace_to[g_trace_n & 3u] = pc;
    ++g_trace_n;
}
static uint32_t g_walk_return_pc = 0;
static bool g_walk_returned = false;
static uint32_t g_walk_return_target = 0;

// CTR-361: the walk reports throughput as well as its stop point, so a change to
// the harness can be shown as a number on the same fixture. The counter is the
// number of times the runtime asked the host to dispatch a guest PC.
static unsigned long long g_walk_dispatches = 0;

static bool walk_take(uint32_t pc) {
    ++g_walk_dispatches;
    if (g_walk_active && (pc & ~1u) == (g_walk_return_pc & ~1u)) {
        g_walk_returned = true;
        g_walk_return_target = pc & ~1u;
        dq_runtime_request_stop(&g_rt);
        return true;
    }
    return false;
}

// CTR-383: resolve against the registered bank set, not one bank. The runtime
// already searches every bank in `dq_runtime_dispatch`; the fault check did not,
// so a call into the ITCM bank was captured as unresolved while the entry the
// bank holds was right there. Order is the runtime's: the active bank first,
// then registration order. A real miss names the address and the banks.
static void resolve_print_miss(uint32_t addr) {
    char list[256];
    list[0] = '\0';
    size_t used = 0;
    for (unsigned i = 0; i < g_rt.bank_count; ++i) {
        const dq_generated_bank *bank = g_rt.banks[i];
        if (bank == nullptr || bank->id == nullptr) {
            continue;
        }
        const int wrote = std::snprintf(list + used, sizeof list - used, "%s%s",
                                        used ? "," : "", bank->id);
        if (wrote <= 0) {
            break;
        }
        used += (size_t)wrote;
        if (used >= sizeof list) {
            break;
        }
    }
    std::printf("resolve: miss 0x%08X banks=%s\n", addr,
                used ? list : "none");
}

static bool resolve_any(uint32_t pc, void (**out_fn)(void)) {
    const uint32_t addr = pc & ~1u;
    const unsigned thumb = pc & 1u;
    void (*fn)(void) = nullptr;
    if (g_rt.bank != nullptr && g_rt.bank->lookup != nullptr &&
        g_rt.bank->lookup(g_rt.bank->context, addr, thumb, &fn) && fn != nullptr) {
        *out_fn = fn;
        return true;
    }
    for (unsigned i = 0; i < g_rt.bank_count; ++i) {
        const dq_generated_bank *bank = g_rt.banks[i];
        if (bank == nullptr || bank == g_rt.bank || bank->lookup == nullptr) {
            continue;
        }
        if (bank->lookup(bank->context, addr, thumb, &fn) && fn != nullptr) {
            *out_fn = fn;
            return true;
        }
    }
    return false;
}

static void capture_if_unresolved(uint32_t pc) {
    void (*fn)(void) = nullptr;
    if (!resolve_any(pc, &fn)) {
        if (g_walk_active) {
            resolve_print_miss(pc & ~1u);
        }
        capture_fault(true, g_cpu.R[15], pc & ~1u);
    }
}

void runtime_dispatch(uint32_t pc) {
    log_jump("dispatch", pc, nullptr);
    trace_dispatch(pc);
    if (is_stop_pc(pc)) {
        dq_runtime_request_stop(&g_rt);
        return;
    }
    if (walk_take(pc)) {
        return;
    }
    capture_if_unresolved(pc);
    dq_runtime_dispatch(&g_rt, pc, true);
}

void runtime_dispatch_with_exchange(uint32_t pc) {
    log_jump("dispatch-x", pc, nullptr);
    trace_dispatch(pc);
    if (is_stop_pc(pc)) {
        dq_runtime_request_stop(&g_rt);
        return;
    }
    if (walk_take(pc)) {
        return;
    }
    capture_if_unresolved(pc);
    dq_runtime_dispatch(&g_rt, pc, true);
}

void runtime_dispatch_bad_entry(uint32_t pc) {
    log_jump("bad-entry", pc, nullptr);
    capture_fault(true, pc, pc & ~1u);
    dq_runtime_dispatch_fault(&g_rt, pc);
}

void runtime_dispatch_miss(uint32_t pc) {
    log_jump("miss", pc, nullptr);
    capture_fault(true, pc, pc & ~1u);
    dq_runtime_dispatch_fault(&g_rt, pc);
}

// CTR-383: the bank's BIOS service reads and writes the memory the generated
// code sees, so the harness supplies its own path (TCM, I/O, main RAM) instead
// of the plain bus that has no TCM windows. The guest stack lives in DTCM, so a
// CpuSet from the stack is a TCM read, not a bus read.
static unsigned g_bank_swi_count[256];
static unsigned g_ref_swi_count[256];

static uint32_t m2_bios_read(void *context, uint32_t address, unsigned width) {
    (void)context;
    if (width == 4u) {
        return bus_read_u32_slow(address);
    }
    if (width == 2u) {
        return bus_read_u16_slow(address);
    }
    return bus_read_u8_slow(address);
}

static void m2_bios_write(void *context, uint32_t address, unsigned width,
                          uint32_t value) {
    (void)context;
    if (width == 4u) {
        bus_write_u32_slow(address, value);
    } else if (width == 2u) {
        bus_write_u16_slow(address, (uint16_t)value);
    } else {
        bus_write_u8_slow(address, (uint8_t)value);
    }
}

extern "C" int dq_m2_swi_service(uint32_t number) {
    dq_guest_cpu *cpu = dq_runtime_active_cpu();
    if (cpu == nullptr) {
        return 0;
    }
    dq_bios_mem mem;
    mem.context = nullptr;
    mem.read = m2_bios_read;
    mem.write = m2_bios_write;
    if (!dq_bios_swi(number, cpu->r, &mem)) {
        return 0;
    }
    if (number < 256u) {
        ++g_bank_swi_count[number];
    }
    return 1;
}

void runtime_link_call(NdsLinkSlot *slot) {
    if (!slot) {
        return;
    }
    log_jump("call", slot->target_pc, slot);
    capture_if_unresolved(slot->target_pc);
    dq_runtime_dispatch(&g_rt, slot->target_pc, true);
}

void runtime_link_branch(NdsLinkSlot *slot) {
    if (!slot) {
        return;
    }
    log_jump("branch", slot->target_pc, slot);
    capture_if_unresolved(slot->target_pc);
    dq_runtime_dispatch(&g_rt, slot->target_pc, true);
}

void runtime_link_fallthrough(NdsLinkSlot *slot) {
    if (!slot) {
        return;
    }
    log_jump("fallthrough", slot->target_pc, slot);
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

// CTR-379: raise, take and return from an interrupt at an instruction boundary.
// The rule is exact and it is one instruction long: eligibility is read at one
// boundary, the instruction there runs and commits, and the interrupt is taken
// at the next boundary, so LR_irq is that boundary's PC and the handler returns
// to an instruction that has not executed yet. The bank has already written
// R[15] and every register the previous instruction produced, and it keeps no
// live local across instructions, so returning here commits the whole state.
static bool irq_boundary(void) {
    if (!g_irq_test_armed) {
        return false;
    }
    dq_guest_cpu *cpu = dq_runtime_active_cpu();
    if (cpu == nullptr) {
        return false;
    }
    if (g_irq_table_mode) {
        // The game installs its IRQ entry here; from that instruction on, a
        // pending, unmasked source is deliverable on the real path.
        uint32_t installed = 0u;
        std::memcpy(&installed, g_ram + (kIrqHandlerPtr & kMainMask), 4);
        if (installed != 0u && g_irq_handler == 0u) {
            g_irq_handler = installed;
            g_irq_install_pc = g_insn_count[0];
            std::printf("irq: install handler=0x%08X insns=%llu\n", installed,
                        (unsigned long long)g_insn_count[0]);
        }
    }
    if (!g_irq_raised && g_insn_count[0] >= g_irq_raise_at) {
        g_irq_raised = true;
        // Between two instructions: the previous one has committed and the next
        // one has not started.
        dq_guest_irq_raise(&g_ds_gen.irq, DQ_GUEST_IF_VBLANK);
    }
    if (g_irq_cpsr_before == 0u) {
        // The synthetic guest's own setup: interrupts unmasked and the IRQ bank
        // stack in place, because entry refuses an unset stack by name. The
        // value is the crt0's own operands through the production helper.
        cpu->cpsr &= ~DQ_CPSR_I_BIT;
        const dq_cpu_bank ib = dq_cpu_bank_for_mode(DQ_CPU_MODE_IRQ);
        if (cpu->banked_sp[ib] == 0u) {
            cpu->banked_sp[ib] = dq_guest_irq_stack_from_constants(0x027C0000u);
        }
    }
    const uint32_t pc = cpu->r[15];

    if (g_irq_in_handler) {
        if (pc != g_irq_return_pc) {
            return false;
        }
        if (g_irq_table_mode) {
            std::printf("irq: table bit=0x%08X sel=0x%08X handler=0x%08X "
                        "word=0x%08X entries=", g_irq_table_bit, g_irq_table_bit,
                        g_irq_table_handler, g_irq_handler);
            for (unsigned i = 0; i < 8u; ++i) {
                std::printf("%s0x%08X", i ? "," : "", g_irq_table_words[i]);
            }
            std::printf("\n");
        }
        // The handler's `bx lr` put PC back on the interrupted instruction. The
        // production leave restores CPSR from SPSR_irq, which is what the
        // guest's own `subs pc, lr, #4` would do.
        g_irq_in_handler = false;
        g_irq_sp_after = cpu->banked_sp[dq_cpu_bank_for_mode(DQ_CPU_MODE_IRQ)];
        if (dq_guest_irq_leave(cpu) != DQ_GUEST_IRQ_LEFT) {
            return false;
        }
        g_irq_cpsr_after = cpu->cpsr;
        g_irq_resume_pc = cpu->r[15];
        // The handler is the bank's own `bx lr`, so it does not write IF. In a
        // real guest the handler acknowledges the source; here the harness does
        // that one write after the handler returns, or the same VBlank would be
        // delivered again at the next boundary.
        if (g_irq_ack_after_handler) {
            dq_ds_io_write(&g_ds_gen, kIfAddr, 4, DQ_GUEST_IF_VBLANK);
        }
        g_irq_unwound = true;
        return true;
    }

    if (g_irq_ready) {
        g_irq_ready = false;
        const dq_guest_irq_entry_result entered =
            dq_guest_irq_enter(&g_ds_gen.irq, cpu, g_irq_prev_pc, g_irq_handler);
        g_irq_enter_name = dq_guest_irq_entry_name(entered);
        if (entered != DQ_GUEST_IRQ_ENTERED) {
            return false;
        }
        g_irq_in_handler = true;
        g_irq_return_pc = cpu->banked_lr[dq_cpu_bank_for_mode(DQ_CPU_MODE_IRQ)];
        g_irq_index = g_insn_count[0];
        g_irq_pc = g_irq_prev_pc;
        g_irq_cpsr_before = cpu->banked_spsr[dq_cpu_bank_for_mode(DQ_CPU_MODE_IRQ)];
        g_irq_sp_before = cpu->banked_sp[dq_cpu_bank_for_mode(DQ_CPU_MODE_IRQ)];
        ++g_irq_deliveries;
        g_irq_unwound = true;
        return true;
    }

    const bool eligible = dq_guest_irq_pending(&g_ds_gen.irq) != 0u &&
                          (cpu->cpsr & DQ_CPSR_I_BIT) == 0u;
    if (eligible && g_irq_table_mode) {
        // CTR-381: the ITCM dispatcher at 0x01FF8000 does not read a handler
        // word. It acknowledges the lowest set IF bit and takes the address
        // from a table at DTCM+0 (0x027E0000) indexed by that bit, so delivery
        // reads the same table.
        const uint32_t pending = dq_guest_irq_pending(&g_ds_gen.irq);
        const uint32_t bit = pending & (0u - pending);
        unsigned index = 0;
        while (index < 31u && (bit >> index) != 1u) {
            ++index;
        }
        for (unsigned i = 0; i < 8u; ++i) {
            std::memcpy(&g_irq_table_words[i],
                        g_ram + ((0x027E0000u + i * 4u) & (kMainSize - 1u)), 4);
        }
        std::memcpy(&g_irq_table_handler,
                    g_ram + ((0x027E0000u + index * 4u) & (kMainSize - 1u)), 4);
        g_irq_table_bit = bit;
        if (g_irq_table_handler != 0u) {
            g_irq_handler = g_irq_table_handler;
        }
    }
    g_irq_ready = eligible;
    g_irq_prev_pc = pc;
    return false;
}

unsigned long long g_poll_count = 0;

bool runtime_should_yield_slow(void) {
    ++g_poll_count;
    g_rt.insns = static_cast<uint32_t>(g_insn_count[0]);
    if (irq_boundary()) {
        return true;  // unwind; the harness re-enters at the new PC
    }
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

Snapshot snapshot_of(const dq_guest_cpu *cpu, const uint8_t *mem,
                     const char *failure, const FaultInfo &fault) {
    Snapshot out{};
    for (int i = 0; i < 16; ++i) {
        out.r[i] = cpu->r[i];
    }
    out.cpsr = cpu->cpsr;
    // CTR-367: the 4 MiB FNV hash is evidence, not guest work. `--bench` turns it
    // off inside the timed loop and hashes once afterwards, so the reported rate
    // is the guest's instructions and not the harness reading 4 MiB.
    out.mem_hash = g_hash_off ? 0u : memory_hash(mem);
    out.insns = static_cast<unsigned>(g_insn_count[0]);
    out.failure = failure;
    out.completed = failure == nullptr;
    out.fault = fault;
    return out;
}

}  // namespace

namespace {

// Thrown by the reference bus when an access leaves the 4 MiB window: the
// instruction is abandoned instead of reading wrapped bytes.
struct OutOfWindow {
    uint32_t addr;
};

// CTR-374: the ARM7 side, run as a research probe only. The image is the SDK
// runtime at 0x02380000, so the ARM7 sees the same main RAM as the ARM9 plus
// its own 64 KiB at 0x03800000, and the IPC registers from the other side.
// Nothing here is a timing-accurate dual-CPU run: the probe runs after the
// ARM9 step and is reported as a probe.
struct Arm7WindowFault {
    uint32_t addr;
};

// CTR-380: one address watch, so a question about a word is answered by the
// run that touches it instead of by inspection. Masked to 4 MiB, so the ARM9
// mirror 0x027FFF8C and the RAM address 0x023FFF8C are the same watch.
uint32_t g_watch_word = 0xFFFFFFFFu;
unsigned g_watch_hits = 0;

void watch_write(const char *cpu, uint32_t addr, uint32_t value, uint32_t pc) {
    if (g_watch_word == 0xFFFFFFFFu) {
        return;
    }
    if ((addr & (kMainSize - 1u)) != (g_watch_word & (kMainSize - 1u))) {
        return;
    }
    ++g_watch_hits;
    if (g_watch_hits <= 32u) {
        std::printf("watch: %s w addr=0x%08X val=0x%08X pc=0x%08X\n", cpu,
                    addr, value, pc);
    }
}

struct Arm7Bus final : armv4t::Bus {
    std::vector<uint8_t> wram = std::vector<uint8_t>(0x10000u, 0u);
    uint8_t io7[0x1000] = {};
    uint32_t pc = 0;

    uint8_t *at(uint32_t addr) {
        if (addr >= kMainBase && addr - kMainBase < kMainSize) {
            return g_ram + (addr - kMainBase);
        }
        if (addr >= 0x03800000u && addr < 0x03810000u) {
            return wram.data() + (addr - 0x03800000u);
        }
        if (addr >= 0x04000000u && addr < 0x04001000u) {
            return io7 + (addr - 0x04000000u);
        }
        throw Arm7WindowFault{addr};
    }
    uint8_t read8(uint32_t addr) override {
        if (ipc_addr(addr)) return (uint8_t)ipc_read(g_ipc_gen, addr, 8, false, pc);
        return *at(addr);
    }
    uint16_t read16(uint32_t addr) override {
        if (ipc_addr(addr)) return (uint16_t)ipc_read(g_ipc_gen, addr, 16, false, pc);
        uint16_t v;
        std::memcpy(&v, at(addr), 2);
        return v;
    }
    uint32_t read32(uint32_t addr) override {
        if (ipc_addr(addr)) return ipc_read(g_ipc_gen, addr, 32, false, pc);
        uint32_t v;
        std::memcpy(&v, at(addr), 4);
        return v;
    }
    void write8(uint32_t addr, uint8_t v) override {
        if (ipc_addr(addr)) { ipc_write(g_ipc_gen, addr, 8, v, false, pc); return; }
        *at(addr) = v;
    }
    void write16(uint32_t addr, uint16_t v) override {
        if (ipc_addr(addr)) { ipc_write(g_ipc_gen, addr, 16, v, false, pc); return; }
        watch_write("arm7", addr, v, pc);
        std::memcpy(at(addr), &v, 2);
    }
    void write32(uint32_t addr, uint32_t v) override {
        if (ipc_addr(addr)) { ipc_write(g_ipc_gen, addr, 32, v, false, pc); return; }
        watch_write("arm7", addr, v, pc);
        std::memcpy(at(addr), &v, 4);
    }
};

armv4t::CPUState g_arm7_cpu{};
bool g_arm7_loaded = false;

bool arm7_load_image(const char *path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return false;
    }
    std::vector<uint8_t> image((std::istreambuf_iterator<char>(in)),
                               std::istreambuf_iterator<char>());
    constexpr uint32_t kArm7Load = 0x02380000u;
    if (image.empty() || image.size() > kMainSize - (kArm7Load - kMainBase)) {
        return false;
    }
    std::memcpy(g_ram + (kArm7Load - kMainBase), image.data(), image.size());
    std::printf("arm7: image=%s bytes=%zu load=0x%08X\n", path, image.size(),
                kArm7Load);
    g_arm7_loaded = true;
    return true;
}

// Bounded run of the ARM7 image from its entry, for research only.
void arm7_probe(unsigned limit) {
    g_arm7_cpu = armv4t::CPUState{};
    g_arm7_cpu.R[13] = 0x0380FF00u;
    g_arm7_cpu.R[15] = 0x02380000u;
    g_arm7_cpu.cpsr.mode = 0x13;  // SVC, the mode a CRT0 expects
    Arm7Bus bus;
    unsigned steps = 0;
    const char *stop = "instruction limit";
    const unsigned sent_before = g_ipc_gen.sent;
    const unsigned recv_before = g_ipc_gen.received;
    uint32_t recent[8] = {};
    unsigned recent_n = 0;
    while (steps < limit) {
        const uint32_t pc_now = g_arm7_cpu.R[15];
        recent[recent_n % 8u] = pc_now;
        ++recent_n;
        bus.pc = pc_now;
        try {
            const uint32_t word = bus.read32(pc_now);
            const auto instr = armv4t::ArmDecoder::decode(word, pc_now);
            uint32_t cycles = 0;
            const auto res = armv4t::Interpreter::step(g_arm7_cpu, bus, instr, &cycles);
            if (res != armv4t::Interpreter::Result::Normal &&
                res != armv4t::Interpreter::Result::Branched) {
                stop = "interpreter stopped";
                ++steps;
                break;
            }
        } catch (const Arm7WindowFault &faulted) {
            std::printf("arm7: fault addr=0x%08X pc=0x%08X\n", faulted.addr,
                        pc_now);
            std::printf("arm7: recent_pc");
            for (unsigned k = 0; k < 8u && k < recent_n; ++k) {
                const unsigned slot = (recent_n - 1u - k) % 8u;
                std::printf(" 0x%08X", recent[slot]);
            }
            std::printf("\n");
            stop = "address outside the ARM7 map";
            break;
        }
        ++steps;
    }
    std::printf("arm7: entry=0x02380000 insns=%u/%u stop=%s r15=0x%08X "
                "sp=0x%08X sent=%u recv=%u\n",
                steps, limit, stop, g_arm7_cpu.R[15], g_arm7_cpu.R[13],
                g_ipc_gen.sent - sent_before,
                g_ipc_gen.received - recv_before);
}

struct RefBus final : armv4t::Bus {
    std::vector<uint8_t> *mem = nullptr;
    // CTR-362: the same I/O shadow the bridge uses, so the two sides model the
    // same bus. Without it the reference throws on the first register store and
    // the comparison is between two different machines.
    uint8_t io[0x1000] = {};
    // CTR-371: the second I/O page, 0x04001000..0x04001FFF.
    uint8_t io2[0x1000] = {};

    const std::vector<uint8_t> *rom = nullptr;

    bool rom_bytes(uint32_t addr, unsigned bytes, uint32_t *value) const {
        if (rom == nullptr || rom->empty() || addr < kRomBase) {
            return false;
        }
        const size_t offset = (size_t)(addr - kRomBase);
        if (offset + bytes > rom->size()) {
            return false;
        }
        uint32_t v = 0u;
        for (unsigned i = 0; i < bytes; ++i) {
            v |= (uint32_t)(*rom)[offset + i] << (8u * i);
        }
        *value = v;
        return true;
    }

    uint8_t *at(uint32_t addr) {
        // CTR-370: the same TCM windows the bridge serves, from this engine's
        // own CP15 state and bytes, so both sides are the same machine.
        const TcmHit hit =
            tcm_lookup(g_cp15_ref, g_dtcm_ref, g_itcm_ref, addr, 1);
        if (hit.bytes != nullptr) {
            return hit.bytes;
        }
        const HwHit hw =
            hw_lookup(g_pal_ref, g_vram_ref, g_oam_ref, g_io2_ref, addr, 1);
        if (hw.bytes != nullptr) {
            return hw.bytes;
        }
        if (addr >= kRamMirrorBase && addr < kRamMirrorEnd) {
            return mem->data() + (addr & kMainMask);
        }
        if (addr >= 0x04000000u && addr < 0x04001000u) {
            return io + (addr - 0x04000000u);
        }
        if (addr >= kIo2Base && addr < kIo2Base + kIo2Bytes) {
            return io2 + (addr - kIo2Base);
        }
        if (addr < kMainBase || addr - kMainBase >= kMainSize) {
            throw OutOfWindow{addr};
        }
        return mem->data() + (addr - kMainBase);
    }
    uint8_t read8(uint32_t addr) override {
        uint32_t rom_value = 0u;
        if (rom_bytes(addr, 1, &rom_value)) {
            return (uint8_t)rom_value;
        }
        if (ipc_addr(addr)) {
            return (uint8_t)ipc_read(g_ipc_ref, addr, 8, true, cpu_pc);
        }
        return *at(addr);
    }

    // CTR-374: the reference engine has the same IPC registers and queues, so a
    // send, a receive and the FIFO flags have one meaning on both sides.
    uint32_t cpu_pc = 0;

    // CTR-367: the same guest CP15 model the bridge uses, with its own state, so
    // an MRC gets the same answer on both sides.
    uint32_t coproc_read(uint32_t cp, uint32_t op1, uint32_t crn, uint32_t crm,
                         uint32_t op2) override {
        dq_cp15_access access{};
        access.kind = DQ_CP15_READ;
        access.cp = cp;
        access.op1 = op1;
        access.crn = crn;
        access.crm = crm;
        access.op2 = op2;
        uint32_t value = 0;
        const char *detail = nullptr;
        if (dq_guest_cp15_access(&g_cp15_ref, &access, &value, &detail) !=
            DQ_CP15_OK) {
            throw Cp15Refused{detail};
        }
        return value;
    }

    void coproc_write(uint32_t cp, uint32_t op1, uint32_t crn, uint32_t crm,
                      uint32_t op2, uint32_t value) override {
        dq_cp15_access access{};
        access.kind = DQ_CP15_WRITE;
        access.cp = cp;
        access.op1 = op1;
        access.crn = crn;
        access.crm = crm;
        access.op2 = op2;
        const char *detail = nullptr;
        if (dq_guest_cp15_access(&g_cp15_ref, &access, &value, &detail) !=
            DQ_CP15_OK) {
            throw Cp15Refused{detail};
        }
    }
    uint16_t read16(uint32_t addr) override {
        uint32_t rom_value = 0u;
        if (rom_bytes(addr, 2, &rom_value)) {
            return (uint16_t)rom_value;
        }
        if (irq_addr(addr, 2)) {
            uint32_t v = 0;
            if (dq_ds_io_read(&g_ds_ref, addr, 2, &v)) {
                return (uint16_t)v;
            }
        }
        if (ipc_addr(addr)) {
            return (uint16_t)ipc_read(g_ipc_ref, addr, 16, true, cpu_pc);
        }
        uint16_t v;
        std::memcpy(&v, at(addr), 2);
        return v;
    }
    uint32_t read32(uint32_t addr) override {
        uint32_t rom_value = 0u;
        if (rom_bytes(addr, 4, &rom_value)) {
            return (uint32_t)rom_value;
        }
        if (irq_addr(addr, 4)) {
            uint32_t v = 0;
            if (dq_ds_io_read(&g_ds_ref, addr, 4, &v)) {
                return v;
            }
        }
        if (ipc_addr(addr)) {
            return ipc_read(g_ipc_ref, addr, 32, true, cpu_pc);
        }
        uint32_t v;
        std::memcpy(&v, at(addr), 4);
        return v;
    }
    void write8(uint32_t addr, uint8_t v) override {
        if (ipc_addr(addr)) {
            ipc_write(g_ipc_ref, addr, 8, v, true, cpu_pc);
            return;
        }
        *at(addr) = v;
    }
    void write16(uint32_t addr, uint16_t v) override {
        if (irq_addr(addr, 2)) {
            if (dq_ds_io_write(&g_ds_ref, addr, 2, v)) {
                return;
            }
        }
        if (ipc_addr(addr)) {
            ipc_write(g_ipc_ref, addr, 16, v, true, cpu_pc);
            return;
        }
        std::memcpy(at(addr), &v, 2);
    }
    void write32(uint32_t addr, uint32_t v) override {
        if (irq_addr(addr, 4)) {
            if (dq_ds_io_write(&g_ds_ref, addr, 4, v)) {
                return;
            }
        }
        if (ipc_addr(addr)) {
            ipc_write(g_ipc_ref, addr, 32, v, true, cpu_pc);
            return;
        }
        std::memcpy(at(addr), &v, 4);
    }
};

// CTR-361 measured change: the base image is identical for every step of a run,
// so it is built once and copied in, instead of re-decoding the ARM9 image and
// re-filling 4 MiB of sentinel bytes per step. Same bytes, less time.
std::vector<uint8_t> g_base_cache;
bool g_base_ready = false;

void prepare_bridge(const Plan &plan, const PlanStep &step) {
    g_fault = FaultInfo{};
    reset_cp15();
    // CTR-370: the TCMs start zeroed in every run. This is a model choice: the
    // TRM leaves TCM contents undefined at reset, and a run needs a fixed state.
    std::memset(g_itcm_gen, 0, sizeof g_itcm_gen);
    std::memset(g_dtcm_gen, 0, sizeof g_dtcm_gen);
    std::memset(g_itcm_ref, 0, sizeof g_itcm_ref);
    std::memset(g_dtcm_ref, 0, sizeof g_dtcm_ref);
    preload_itcm(g_itcm_gen);
    preload_itcm(g_itcm_ref);
    g_service_store32 = [](uint32_t addr, uint32_t value) {
        bus_write_u32_slow(addr, value);
    };
    g_service_load32 = [](uint32_t addr) { return bus_read_u32_slow(addr); };
    g_tcm_logged = 0;
    g_tcm_reads = 0;
    g_tcm_writes = 0;
    g_tcm_dtcm_reads = 0;
    g_tcm_dtcm_writes = 0;
    g_tcm_itcm_reads = 0;
    g_tcm_itcm_writes = 0;
    std::memset(g_pal_gen, 0, sizeof g_pal_gen);
    std::memset(g_vram_gen, 0, sizeof g_vram_gen);
    std::memset(g_oam_gen, 0, sizeof g_oam_gen);
    std::memset(g_pal_ref, 0, sizeof g_pal_ref);
    std::memset(g_vram_ref, 0, sizeof g_vram_ref);
    std::memset(g_oam_ref, 0, sizeof g_oam_ref);
    std::memset(g_io2_gen, 0, sizeof g_io2_gen);
    std::memset(g_io2_ref, 0, sizeof g_io2_ref);
    for (unsigned i = 0; i < 5; ++i) {
        g_hw_reads[i] = 0;
        g_hw_writes[i] = 0;
    }
    if (!g_base_ready) {
        base_memory(g_ram);
        g_base_cache.assign(g_ram, g_ram + sizeof g_ram);
        g_base_ready = true;
    }
    std::memcpy(g_ram, g_base_cache.data(), sizeof g_ram);
    apply_writes(g_ram, plan.writes);
    if (!dq_bus_init(&g_bus, g_ram, sizeof g_ram, kMainBase)) {
        std::fprintf(stderr, "cannot initialize 4 MiB guest bus\n");
        std::exit(2);
    }
    std::memset(&g_cpu, 0, sizeof g_cpu);
    for (unsigned i = 0; i < 15; ++i) {
        g_cpu.R[i] = step.r[i];
    }
    g_cpu.R[15] = step.entry;
    g_cpu.cpsr = 0x10u;  // User mode, ARM
    g_insn_count[0] = 0;
    g_insn_count[1] = 0;
    g_runtime_cycles = 0;
}

Snapshot run_bridge(const Plan &plan, const PlanStep &step) {
    prepare_bridge(plan, step);
    if (!bind_runtime()) {
        std::fprintf(stderr, "runtime bind failed\n");
        std::exit(2);
    }
    dq_runtime_set_instruction_budget(&g_rt, step.limit);
    (void)dq_runtime_enter(&g_rt, step.entry);
    // CTR-379/381: a block returns for three reasons -- an IRQ boundary (the
    // runtime re-enters at the handler), a slice yield, or the emitted block
    // ending at a point the bank calls "the caller". Only a stop request, a
    // fault, the sentinel PC or a genuine return-to-caller ends the run; every
    // other return keeps dispatching at the PC the block left behind. A target
    // with no block then becomes a dispatch miss, which the report turns into
    // `emit: missing-target`.
    g_irq_unwound = false;
    uint32_t last_pc = 0u;
    for (;;) {
        if (g_rt.stop_requested || g_rt.fault != DQ_RUNTIME_FAULT_NONE) {
            break;
        }
        dq_guest_cpu *cpu = dq_runtime_active_cpu();
        if (cpu == nullptr) {
            break;
        }
        const uint32_t pc = cpu->r[15];
        if ((pc & ~1u) == (kSentinel & ~1u)) {
            break;
        }
        if (g_walk_active && pc == g_walk_return_pc) {
            break;
        }
        if (g_rt.insn_budget != 0u && g_rt.insns >= g_rt.insn_budget) {
            break;
        }
        if (pc == last_pc) {
            std::printf("redispatch: stalled at 0x%08X insns=%llu\n", pc,
                        (unsigned long long)g_insn_count[0]);
            break;
        }
        last_pc = pc;
        // CTR-381: dq_runtime_enter dispatches with exchange semantics, so it
        // takes the mode from bit 0 of the address. Pass the guest's own mode
        // with the 1 that this model uses for Thumb; an even address would
        // clear the guest's T bit and switch a Thumb run into ARM code.
        (void)dq_runtime_enter(&g_rt, pc | ((cpu->cpsr & DQ_CPSR_T_BIT) ? 1u : 0u));
    }

    const char *failure = nullptr;
    if (g_rt.misses != 0) {
        failure = "dispatch miss";
        // CTR-381: a target the bank lacks is a request for the next emit pass,
        // not a verdict. The mode is the CPU's own T bit at the miss, and the
        // count is where the run stopped, so the line is reproducible.
        dq_guest_cpu *miss_cpu = dq_runtime_active_cpu();
        const uint32_t target = g_rt.fault_pc != 0u
                                    ? g_rt.fault_pc
                                    : (miss_cpu ? miss_cpu->r[15] : 0u);
        const bool thumb = miss_cpu && (miss_cpu->cpsr & DQ_CPSR_T_BIT) != 0u;
        std::printf("emit: missing-target 0x%08X mode=%s insns=%llu\n", target,
                    thumb ? "thumb" : "arm",
                    (unsigned long long)g_insn_count[0]);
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
        failure = g_rt.insns >= step.limit ? "instruction limit"
                                           : "no stop request";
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

// CTR-370: `limit_override` runs the reference for exactly that many
// instructions. It is used when the guest leaves the generated bank: without a
// fallback the bridge cannot continue, so the reference is stopped at the same
// instruction count and the two states are compared there. That keeps the
// entry step a real comparison instead of a recorded skip.
// CTR-382: the BIOS service the generated runtime calls (src/core/guest_bios.c),
// wired into the reference too. Both engines then run one service instead of
// the reference following a BIOS vector into memory it does not have.
static char g_ref_swi_msg[80];
static RefBus *g_ref_service_bus = nullptr;

static uint32_t ref_bios_read(void *context, uint32_t address, unsigned width) {
    RefBus *bus = static_cast<RefBus *>(context);
    if (width == 4u) {
        return bus->read32(address);
    }
    if (width == 2u) {
        return bus->read16(address);
    }
    return bus->read8(address);
}

static void ref_bios_write(void *context, uint32_t address, unsigned width,
                           uint32_t value) {
    RefBus *bus = static_cast<RefBus *>(context);
    if (width == 4u) {
        bus->write32(address, value);
    } else if (width == 2u) {
        bus->write16(address, (uint16_t)value);
    } else {
        bus->write8(address, (uint8_t)value);
    }
}

Snapshot run_reference(const Plan &plan, const PlanStep &step,
                       unsigned limit_override = 0) {
    // CTR-370: the reference starts from the same aux memory as the bridge, from
    // its own arrays, so a step never inherits the previous step's writes.
    std::memset(g_itcm_ref, 0, sizeof g_itcm_ref);
    std::memset(g_dtcm_ref, 0, sizeof g_dtcm_ref);
    std::memset(g_pal_ref, 0, sizeof g_pal_ref);
    std::memset(g_vram_ref, 0, sizeof g_vram_ref);
    std::memset(g_oam_ref, 0, sizeof g_oam_ref);
    std::memset(g_io2_ref, 0, sizeof g_io2_ref);
    preload_itcm(g_itcm_ref);
    dq_guest_cp15_init(&g_cp15_ref);
    std::vector<uint8_t> mem(kMainSize);
    base_memory(mem.data());
    apply_writes(mem.data(), plan.writes);
    RefBus bus;
    bus.mem = &mem;
    g_ref_service_bus = &bus;
    g_service_store32 = [](uint32_t addr, uint32_t value) {
        g_ref_service_bus->write32(addr, value);
    };
    g_service_load32 = [](uint32_t addr) { return g_ref_service_bus->read32(addr); };
    g_ipc_ref = IpcState{};  // CTR-374: one machine state per run, as in prepare_bridge
    dq_ds_io_init(&g_ds_ref);
    bus.rom = &g_rom;
    bus.cpu_pc = step.entry;

    armv4t::CPUState cpu{};
    for (unsigned i = 0; i < 15; ++i) {
        cpu.R[i] = step.r[i];
    }
            cpu.R[15] = step.entry;
    cpu.cpsr.mode = 0x10;
    // CTR-382: the mode is the entry's own, as the runtime takes it from bit 0.
    cpu.R[15] = step.entry & ~1u;
    cpu.thumb = (step.entry & 1u) != 0u;
    std::memset(g_ref_swi_count, 0, sizeof g_ref_swi_count);

    const unsigned limit = limit_override != 0 ? limit_override : step.limit;
    unsigned steps = 0;
    const char *failure = nullptr;
    FaultInfo fault;
    while ((cpu.R[15] & ~1u) != (kSentinel & ~1u)) {
        if (steps >= limit) {
            failure = "instruction limit";
            break;
        }
        const armv4t::CPUState pre = cpu;
        try {
            // CTR-382: a BIOS SWI is a service, not a jump into a BIOS image we
            // do not carry. The number is named when no service exists, so the
            // run stops on the truth instead of wandering out of the window.
            uint32_t swi_number = 0xFFFFFFFFu;
            const uint32_t swi_pc = cpu.R[15] & ~1u;
            if (cpu.thumb) {
                const uint32_t half = bus.read16(swi_pc);
                if ((half & 0xFF00u) == 0xDF00u) {
                    swi_number = half & 0xFFu;
                }
            } else {
                const uint32_t word = bus.read32(swi_pc);
                if ((word & 0x0F000000u) == 0x0F000000u) {
                    swi_number = word & 0xFFFFFFu;
                }
            }
            if (swi_number != 0xFFFFFFFFu) {
                dq_bios_mem bios{};
                bios.context = &bus;
                bios.read = ref_bios_read;
                bios.write = ref_bios_write;
                if (dq_bios_swi(swi_number, cpu.R, &bios)) {
                    if (swi_number < 256u) {
                        ++g_ref_swi_count[swi_number];
                    }
                    cpu.R[15] = swi_pc + (cpu.thumb ? 2u : 4u);
                    ++steps;
                    continue;
                }
                std::snprintf(g_ref_swi_msg, sizeof g_ref_swi_msg,
                              "reference swi 0x%02X has no service",
                              (unsigned)swi_number);
                failure = g_ref_swi_msg;
            } else {
                // CTR-383: decode by the guest's own mode. The reference used
                // the ARM decoder for every fetch, so the first Thumb block on
                // the path was read as four bytes of ARM and branched away.
                const uint32_t fetch_pc = cpu.R[15];
                const auto instr =
                    cpu.thumb
                        ? armv4t::ThumbDecoder::decode(
                              (uint16_t)bus.read16(fetch_pc), fetch_pc)
                        : armv4t::ArmDecoder::decode(bus.read32(fetch_pc), fetch_pc);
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
            fault.valid = true;
            fault.addr = faulted.addr;
        } catch (const Cp15Refused &refused) {
            failure = "cp15 refused (reference)";
            (void)refused;
        }
        if (failure) {
            fault.pc = pre.R[15];
            for (int i = 0; i < 16; ++i) {
                fault.r[i] = pre.R[i];
            }
            fault.cpsr = ref_cpsr(pre);
            fault.mem_hash = 2166136261u;
            if (!g_hash_off) {
                for (size_t i = 0; i < kMainSize; ++i) {
                    fault.mem_hash = fnv1a(fault.mem_hash, mem[i]);
                }
            }
            fault.valid = true;
            break;
        }
        ++steps;
    }

    // CTR-382: name every service the path took, so a passing step still says
    // which BIOS boundary it crossed.
    for (int i = 0; i < 256; ++i) {
        if (g_ref_swi_count[i] != 0u) {
            std::printf("ref: swi 0x%02X handled x%u\n", i, g_ref_swi_count[i]);
        }
    }

    Snapshot out{};
    for (int i = 0; i < 16; ++i) {
        out.r[i] = cpu.R[i];
    }
    out.cpsr = ref_cpsr(cpu);
    out.mem_hash = 2166136261u;
    if (!g_hash_off) {
        for (size_t i = 0; i < kMainSize; ++i) {
            out.mem_hash = fnv1a(out.mem_hash, mem[i]);
        }
    }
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

bool state_equal(const Snapshot &gen, const Snapshot &ref, int *first_bad) {
    bool regs = true;
    for (int i = 0; i < 16; ++i) {
        if (gen.r[i] != ref.r[i]) {
            regs = false;
            if (*first_bad < 0) {
                *first_bad = i;
            }
        }
    }
    return regs && gen.cpsr == ref.cpsr && gen.mem_hash == ref.mem_hash;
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

Verdict evaluate(const Snapshot &gen, const Snapshot &ref, char *note,
                 size_t note_size) {
    int first_bad = -1;
    const bool equal = state_equal(gen, ref, &first_bad);
    if (gen.completed && ref.completed) {
        return {Outcome::Executed, equal, nullptr};
    }
    if (gen.fault.valid && gen.fault.dispatch) {
        // The guest left the generated bank: a bounded bank's limit, not a
        // divergence in the code that was compared. CTR-370 bounds the
        // reference to the same instruction count, so the state at the edge is
        // compared and the skip only passes when the two agree.
        const bool bounded_ref =
            ref.failure != nullptr &&
            std::strcmp(ref.failure, "instruction limit") == 0 &&
            ref.insns == gen.insns;
        if (bounded_ref) {
            // CTR-373: the first fault is not always the stop. When the run ended
            // on a bus fault registered later (the ARM7 IPC block, for example),
            // name that address instead of calling it a bank edge.
            if (gen.failure != nullptr &&
                std::strcmp(gen.failure, "bus fault") == 0) {
                std::snprintf(note, note_size,
                              "bridge bus fault at 0x%08X (pc=0x%08X); both "
                              "stopped at %u instructions",
                              g_fault_last_addr, g_fault_last_pc, gen.insns);
            } else {
                std::snprintf(note, note_size,
                              "guest left the generated bank at 0x%08X; both "
                              "stopped at %u instructions",
                              gen.r[15], gen.insns);
            }
            return {Outcome::Skipped, equal, note};
        }
        if (ref.fault.valid) {
            // The reference stopped on its own fault at the same address, as
            // the vram-walk fixture does: compare the fault states.
            const bool same = fault_state_equal(gen.fault, ref.fault);
            std::snprintf(note, note_size,
                          "guest left the generated bank at 0x%08X; both "
                          "stopped there (insns %u/%u)",
                          gen.r[15], gen.insns, ref.insns);
            return {Outcome::Skipped, same, note};
        }
        std::snprintf(note, note_size,
                      "guest left the generated bank at 0x%08X; reference ran "
                      "%u instructions",
                      gen.r[15], ref.insns);
        return {Outcome::Skipped, false, note};
    }
    if (gen.fault.valid && ref.fault.valid) {
        const bool state = fault_state_equal(gen.fault, ref.fault);
        const unsigned delta = gen.insns > ref.insns ? gen.insns - ref.insns
                                                    : ref.insns - gen.insns;
        const bool pass = state && delta == 1;
        std::snprintf(note, note_size,
                       "both stopped at 0x%08X (insn delta %u)", gen.fault.pc,
                       delta);
        return {Outcome::FaultParity, pass, note};
    }
    if (gen.failure && ref.failure &&
        std::strcmp(gen.failure, "instruction limit") == 0 &&
        std::strcmp(ref.failure, "instruction limit") == 0) {
        return {Outcome::Bounded, equal, "both hit the instruction budget"};
    }
    std::snprintf(note, note_size,
                  "bridge=%s, reference=%s",
                  gen.failure ? gen.failure : "completed",
                  ref.failure ? ref.failure : "completed");
    return {Outcome::Failed, false, note};
}

const char *outcome_name(Outcome outcome) {
    switch (outcome) {
        case Outcome::Executed:
            return "executed";
        case Outcome::FaultParity:
            return "fault-parity";
        case Outcome::Bounded:
            return "bounded";
        case Outcome::Skipped:
            return "skipped";
        case Outcome::Failed:
            return "FAIL";
    }
    return "FAIL";
}

Verdict run_step(const char *label, const Plan &plan, const PlanStep &step,
                 uint32_t *digest) {
    const Snapshot gen = run_bridge(plan, step);
    Snapshot ref = run_reference(plan, step);
    // Only when the reference did not stop at the same fault address: a genuine
    // fault parity must stay a fault comparison, not become a limit run.
    if (gen.fault.valid && gen.fault.dispatch &&
        ref.fault.pc != gen.fault.pc && ref.insns != gen.insns) {
        ref = run_reference(plan, step, gen.insns);
    }
    char note[192] = {};
    const Verdict verdict = evaluate(gen, ref, note, sizeof note);

    int first_bad = -1;
    const bool equal = state_equal(gen, ref, &first_bad);
    *digest = fnv1a(*digest, step.entry);
    *digest = fnv1a(*digest, static_cast<uint32_t>(verdict.outcome));
    *digest = fnv1a(*digest, static_cast<uint32_t>(verdict.pass));
    *digest = fnv1a(*digest, gen.insns);
    *digest = fnv1a(*digest, ref.insns);
    for (int i = 0; i < 16; ++i) {
        *digest = fnv1a(*digest, gen.r[i]);
        *digest = fnv1a(*digest, ref.r[i]);
    }
    *digest = fnv1a(*digest, gen.cpsr);
    *digest = fnv1a(*digest, ref.cpsr);
    *digest = fnv1a(*digest, gen.mem_hash);
    *digest = fnv1a(*digest, ref.mem_hash);

    bool regs = true;
    for (int i = 0; i < 16; ++i) {
        if (gen.r[i] != ref.r[i]) {
            regs = false;
        }
    }
    (void)equal;
    if (verdict.outcome == Outcome::FaultParity) {
        // Post-fault registers are not meaningful: the generated body keeps
        // running to its next yield point. Print the fault-point comparison.
        bool fault_regs = true;
        for (int i = 0; i < 16; ++i) {
            if (gen.fault.r[i] != ref.fault.r[i]) {
                fault_regs = false;
            }
        }
        std::printf("%s: r0=0x%08X ref_r0=0x%08X fault_regs=%s fault_cpsr=%s "
                    "fault_memory=%s completion=%s insns=%u/%u",
                    label, gen.r[0], ref.r[0], fault_regs ? "PASS" : "FAIL",
                    gen.fault.cpsr == ref.fault.cpsr ? "PASS" : "FAIL",
                    gen.fault.mem_hash == ref.fault.mem_hash ? "PASS" : "FAIL",
                    gen.completed == ref.completed ? "PASS" : "FAIL",
                    gen.insns, ref.insns);
    } else {
        std::printf("%s: r0=0x%08X ref_r0=0x%08X regs=%s cpsr=%s memory=%s "
                    "completion=%s insns=%u/%u",
                    label, gen.r[0], ref.r[0], regs ? "PASS" : "FAIL",
                    gen.cpsr == ref.cpsr ? "PASS" : "FAIL",
                    gen.mem_hash == ref.mem_hash ? "PASS" : "FAIL",
                    gen.completed == ref.completed ? "PASS" : "FAIL",
                    gen.insns, ref.insns);
    }
    if (verdict.outcome == Outcome::FaultParity) {
        *digest = fnv1a(*digest, gen.fault.pc);
        *digest = fnv1a(*digest, gen.fault.cpsr);
        *digest = fnv1a(*digest, gen.fault.mem_hash);
        std::printf(" fault_pc=0x%08X fault_state=%s", gen.fault.pc,
                    fault_state_equal(gen.fault, ref.fault) ? "PASS" : "FAIL");
    }
    std::printf(" [%s", outcome_name(verdict.outcome));
    if (gen.failure) {
        std::printf(" bridge=%s", gen.failure);
    }
    if (ref.failure) {
        std::printf(" reference=%s", ref.failure);
    }
    if (first_bad >= 0) {
        std::printf(" first_register_diff=r%d gen=0x%08X ref=0x%08X", first_bad,
                    gen.r[first_bad], ref.r[first_bad]);
    }
    // CTR-370: name each side's stop address, so a bus fault and a window fault
    // at the same instruction are visible instead of guessed.
    if (gen.fault.valid) {
        std::printf(" gen_stop_pc=0x%08X gen_stop_addr=0x%08X", gen.fault.pc,
                    gen.fault.addr);
    }
    if (ref.fault.valid) {
        std::printf(" ref_stop_pc=0x%08X ref_stop_addr=0x%08X", ref.fault.pc,
                    ref.fault.addr);
    }
    std::printf("]");
    if (note[0]) {
        std::printf(" %s", note);
    }
    std::printf(" %s\n", verdict.pass ? "PASS" : "FAIL");
    return verdict;
}

// CTR-360: run one step to the first real stop and print why it stopped. This
// is diagnostic only: it runs the bridge, not the reference interpreter, so it
// says where and how far the guest got, not whether a comparison passed.
int run_walk(const Plan &plan, const PlanStep &step, size_t index) {
    g_walk_active = true;
    g_walk_probe_flag = 1;
    g_walk_returned = false;
    g_walk_return_target = 0;
    // CTR-367: the caller's return address is LR (r14). This read r5, which no
    // script defines, so a jump to 0 was reported as a return to the caller.
    g_walk_return_pc = step.r[14];
    g_walk_dispatches = 0;
    g_fault_last_pc = 0;
    g_fault_last_addr = 0;
    g_ipc_gen = IpcState{};
    dq_ds_io_init(&g_ds_gen);
    g_timeline = GuestTimeline{};
    const auto t0 = std::chrono::steady_clock::now();
    const Snapshot gen = run_bridge(plan, step);
    const auto t1 = std::chrono::steady_clock::now();
    g_walk_active = false;
    g_walk_probe_flag = 0;
    const double ns =
        std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count();

    const char *reason = "unknown";
    if (g_walk_returned) {
        reason = "return-to-caller";
    } else if (gen.failure == nullptr) {
        reason = "stop-request";
    } else if (std::strcmp(gen.failure, "unimplemented operation") == 0) {
        reason = "undefined-or-unimplemented";
    } else if (std::strcmp(gen.failure, "dispatch miss") == 0) {
        reason = "left-generated-bank";
    } else {
        reason = gen.failure;
    }
    uint32_t first = 0u;
    if (step.entry >= kMainBase && step.entry - kMainBase + 4u <= kMainSize) {
        (void)dq_bus_read32(&g_bus, step.entry, &first);
    }
    std::printf(
        "walk[%zu] entry=0x%08X insn0=0x%08X reason=%s insns=%u pc=0x%08X "
        "lr=0x%08X r0=0x%08X sp=0x%08X fault_pc=0x%08X fault_addr=0x%08X "
        "last_fault_pc=0x%08X last_fault_addr=0x%08X return_target=0x%08X "
        "service_sync=%u service_words=%u service_stop=0x%08X "
        "rt_fault_pc=0x%08X rt_addr=0x%08X rt_width=%u rt_write=%u\n",
        index, step.entry, first, reason, gen.insns, gen.r[15], gen.r[14],
        gen.r[0], gen.r[13], gen.fault.pc, gen.fault.addr, g_fault_last_pc,
        g_fault_last_addr, g_walk_return_target, g_ipc_gen.service_sync ? 1u : 0u,
        g_ipc_gen.service_words, g_ipc_gen.service_id, g_rt.fault_pc,
        g_rt.fault_addr, g_rt.fault_width, g_rt.fault_write ? 1u : 0u);
    // CTR-377: guest time moves only with executed instructions, never with a
    // presented frame. The report names the IRQ state so a masked wait is not
    // read as a fault, and an unmasked wait is not read as delivered.
    {
        const uint64_t fired = timeline_advance(g_ds_gen, gen.insns);
        const uint32_t pending =
            g_ds_gen.irq.iflags & g_ds_gen.irq.ie & g_ds_gen.irq.ime;
        uint32_t handler = 0u;
        uint32_t handler_legacy = 0u;
        // Both words are in the ARM9's mirror of main RAM, so mask them the
        // same way the mirror bus does instead of subtracting the base.
        std::memcpy(&handler, g_ram + (kIrqHandlerPtr & kMainMask), 4);
        std::memcpy(&handler_legacy, g_ram + (kIrqHandlerLegacy & kMainMask), 4);
        // CTR-379: the game's own IRQ install writes its entry pointer with
        // `str r2,[r0,#0xFDC]` from base 0x027E3000, i.e. 0x027E3FDC. Read that
        // word as well, so the report cannot be right by accident.
        constexpr uint32_t kIrqEntryWord = 0x027E3FDCu;
        uint32_t entry_word = 0u;
        std::memcpy(&entry_word, g_ram + (kIrqEntryWord & kMainMask), 4);
        const bool masked = (gen.cpsr & 0x80u) != 0u;  // CPSR.I
        const char *irq_state = pending == 0u ? "none"
                                : masked       ? "masked-cpsr-i"
                                : handler == 0u ? "no-handler"
                                                : "deliverable";
        std::printf("walk[%zu] timeline cycles=%llu vblanks=%llu fired=%llu "
                    "ime=%u ie=0x%08X if=0x%08X pending=0x%08X handler=0x%08X "
                    "cpsr=0x%08X irq=%s deliveries=%u frame=%llu "
                    "entry_3fdc=0x%08X handler_3ffc=0x%08X\n",
                    index, (unsigned long long)g_timeline.cycles,
                    (unsigned long long)g_timeline.vblanks,
                    (unsigned long long)fired, g_ds_gen.irq.ime, g_ds_gen.irq.ie,
                    g_ds_gen.irq.iflags, pending, handler, gen.cpsr, irq_state,
                    g_timeline.deliveries,
                    (unsigned long long)kGuestCyclesPerFrame, entry_word,
                    handler_legacy);
    }
    std::printf("walk[%zu] io_reads=%u io_writes=%u io_service_stop=0x%08X "
                "trace_n=%u\n",
                index, g_io_reads, g_io_writes, g_io_stop_addr, g_trace_n);
    std::printf("walk[%zu] tcm itcm=%s base=0x%08X bytes=%u r=%u w=%u "
                "dtcm=%s base=0x%08X bytes=%u r=%u w=%u total_r=%u total_w=%u\n",
                index, dq_guest_cp15_itcm_enabled(&g_cp15_bridge) ? "on" : "off",
                g_cp15_bridge.tcm_region[1] & 0xFFFFF000u,
                dq_guest_cp15_itcm_enabled(&g_cp15_bridge) ? kItcmBytes : 0u,
                g_tcm_itcm_reads, g_tcm_itcm_writes,
                dq_guest_cp15_dtcm_enabled(&g_cp15_bridge) ? "on" : "off",
                g_cp15_bridge.tcm_region[0] & 0xFFFFF000u,
                dq_guest_cp15_dtcm_enabled(&g_cp15_bridge) ? kDtcmBytes : 0u,
                g_tcm_dtcm_reads, g_tcm_dtcm_writes, g_tcm_reads, g_tcm_writes);
    std::printf("walk[%zu] mem ram-mirror r=%u w=%u palette r=%u w=%u "
                "vram r=%u w=%u oam r=%u w=%u io2 r=%u w=%u\n",
                index, g_hw_reads[0], g_hw_writes[0], g_hw_reads[1],
                g_hw_writes[1], g_hw_reads[2], g_hw_writes[2], g_hw_reads[3],
                g_hw_writes[3], g_hw_reads[4], g_hw_writes[4]);
    for (unsigned t = 0; t < 4 && t < g_trace_n; ++t) {
        const unsigned slot = (g_trace_n - 1u - t) & 3u;
        std::printf("walk[%zu] trace[%u] from=0x%08X to=0x%08X\n", index, t,
                    g_trace_from[slot], g_trace_to[slot]);
    }
    const double secs = ns / 1e9;
    std::printf("walk[%zu] elapsed_ns=%.0f insn_per_s=%.0f dispatches=%llu "
                "dispatch_per_s=%.0f\n",
                index, ns, secs > 0.0 ? gen.insns / secs : 0.0,
                g_walk_dispatches,
                secs > 0.0 ? (double)g_walk_dispatches / secs : 0.0);
    return 0;
}

// CTR-363: throughput of the same fixture, with the per-step setup measured on
// its own so the guest number is not the cost of building a 4 MiB image. The
// reference side has no such split: its per-run memory hash is part of its
// number and is reported as is.
static double bench_ns(const std::chrono::steady_clock::duration &d) {
    return static_cast<double>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(d).count());
}

static double bench_median(std::vector<double> v) {
    if (v.empty()) {
        return 0.0;
    }
    const size_t mid = v.size() / 2;
    std::nth_element(v.begin(), v.begin() + mid, v.end());
    return v[mid];
}

// Nearest-rank percentile, so the spread comes from samples, not an average.
static double bench_pct(std::vector<double> v, double q) {
    if (v.empty()) {
        return 0.0;
    }
    std::sort(v.begin(), v.end());
    size_t k = static_cast<size_t>(q * static_cast<double>(v.size() - 1) + 0.5);
    if (k >= v.size()) {
        k = v.size() - 1;
    }
    return v[k];
}

// CTR-378: the old bench divided two loop totals and printed the difference as
// guest time. When the guest section is small that difference is noise; it went
// negative at 5,000 reps. Samples are now per rep, the median is the figure of
// record, and the rate is reported only when the difference clears three times
// the p10-p90 spread it came from.
int run_bench(const Plan &plan, const PlanStep &step, unsigned reps) {
    prepare_bridge(plan, step);
    if (!bind_runtime()) {
        return 2;
    }
    (void)run_bridge(plan, step);  // warm the pages and the dispatch table
    // The snapshot hash is evidence about memory, not guest work; keep it out
    // of the timed section and take one hash afterwards (CTR-367).
    g_hash_off = true;

    std::vector<double> setup_v, run_v, ref_v;
    setup_v.reserve(reps);
    run_v.reserve(reps);
    ref_v.reserve(reps);

    // Each sample times `inner` consecutive runs, so one sample is long enough
    // for the OS jitter of the image rebuild to stop being the signal.
    const unsigned inner = reps >= 20u ? reps / 5u : 1u;
    Snapshot gen{};
    Snapshot ref{};
    for (unsigned i = 0; i + inner <= reps; i += inner) {
        const auto a = std::chrono::steady_clock::now();
        for (unsigned k = 0; k < inner; ++k) {
            prepare_bridge(plan, step);
            (void)bind_runtime();
        }
        const auto b = std::chrono::steady_clock::now();
        setup_v.push_back(bench_ns(b - a) / inner);

        const auto c = std::chrono::steady_clock::now();
        for (unsigned k = 0; k < inner; ++k) {
            gen = run_bridge(plan, step);
        }
        const auto d = std::chrono::steady_clock::now();
        run_v.push_back(bench_ns(d - c) / inner);

        const auto e = std::chrono::steady_clock::now();
        for (unsigned k = 0; k < inner; ++k) {
            ref = run_reference(plan, step);
        }
        const auto f = std::chrono::steady_clock::now();
        ref_v.push_back(bench_ns(f - e) / inner);
    }
    g_hash_off = false;
    const Snapshot evidence = run_bridge(plan, step);

    const double setup_ns = bench_median(setup_v);
    const double total_ns = bench_median(run_v);
    const double ref_ns = bench_median(ref_v);
    const double setup_spread = bench_pct(setup_v, 0.9) - bench_pct(setup_v, 0.1);
    const double run_spread = bench_pct(run_v, 0.9) - bench_pct(run_v, 0.1);
    const double noise_ns = std::max(setup_spread, run_spread);
    const double guest_ns = total_ns - setup_ns;
    const bool measured = guest_ns > 3.0 * noise_ns && noise_ns > 0.0;
    const double rate = measured ? gen.insns / (guest_ns / 1e9) : 0.0;

    std::printf("bench entry=0x%08X reps=%u inner=%u insns=%u/%u samples=%zu "
                "setup_ns=%.0f total_ns=%.0f guest_ns=%.0f "
                "setup_spread_ns=%.0f run_spread_ns=%.0f noise_ns=%.0f "
                "bank_insn_per_s=%.0f bank_insn_per_s_reported=%s "
                "reference_ns=%.0f reference_insn_per_s=%.0f "
                "reference_insn_per_s_reported=host-only result=observed\n",
                step.entry, reps, inner, gen.insns, ref.insns, run_v.size(), setup_ns,
                total_ns, guest_ns, setup_spread, run_spread, noise_ns, rate,
                measured ? "yes" : "no", ref_ns,
                ref_ns > 0.0 ? ref.insns / (ref_ns / 1e9) : 0.0);
    std::printf("bench hashed=off (timed) mem_hash=0x%08X (one run, untimed)\n",
                evidence.mem_hash);
    return 0;
}

}  // namespace

// CTR-379: one synthetic IRQ through the generated bank. The guest is the
// copy loop from the frozen fixture; the harness plays the role of the guest's
// init code and writes the handler word, IME and IE through the production
// registers. The handler is the bank's own `bx lr` at 0x0200096C. This is
// synthetic: no console ran it and no game init code wrote those registers.
int run_irq_test(const Plan &plan, const PlanStep &step, uint32_t handler,
                 unsigned raise_at) {
    // This test owns the run instead of calling run_bridge, because run_bridge
    // calls prepare_bridge itself and that clears RAM and the I/O registers.
    // The handler word, IME and IE must be in place before the first poll.
    prepare_bridge(plan, step);
    if (!bind_runtime()) {
        return 2;
    }
    std::memcpy(g_ram + ((kIrqHandlerPtr - kMainBase) & (kMainSize - 1u)),
                &handler, sizeof handler);
    dq_ds_io_write(&g_ds_gen, kImeAddr, 2, 1u);
    dq_ds_io_write(&g_ds_gen, kIeAddr, 4, DQ_GUEST_IF_VBLANK);
    g_irq_handler = handler;
    g_irq_cpsr_before = 0;
    g_irq_sp_before = 0;
    g_irq_raise_at = raise_at;
    g_irq_test_armed = true;
    dq_runtime_set_instruction_budget(&g_rt, step.limit);
    (void)dq_runtime_enter(&g_rt, step.entry);
    while (g_irq_unwound) {
        g_irq_unwound = false;
        dq_guest_cpu *at = dq_runtime_active_cpu();
        if (at == nullptr) {
            break;
        }
        (void)dq_runtime_enter(&g_rt, at->r[15]);
    }
    g_irq_test_armed = false;

    dq_guest_cpu *cpu = dq_runtime_active_cpu();
    const dq_cpu_bank irq = dq_cpu_bank_for_mode(DQ_CPU_MODE_IRQ);
    if (cpu == nullptr) {
        std::printf("irq-test: result=FAIL no-active-cpu\n");
        return 1;
    }
    int failures = 0;
    auto check = [&failures](const char *what, bool ok, unsigned long long got,
                             unsigned long long want) {
        std::printf("irq-test: %s=%s got=0x%08llX want=0x%08llX\n", what,
                    ok ? "PASS" : "FAIL", got, want);
        if (!ok) {
            ++failures;
        }
    };
    std::printf("irq-test: polls=%llu raised=%d enter=%s\n", g_poll_count,
                (int)g_irq_raised, g_irq_enter_name);
    { unsigned a=0,b=0,c=0; dq_ds_io_read(&g_ds_gen, kImeAddr, 2, &a);
      dq_ds_io_read(&g_ds_gen, kIeAddr, 4, &b); dq_ds_io_read(&g_ds_gen, kIfAddr, 4, &c);
      std::printf("irq-test: regs ime=%u ie=0x%08X if=0x%08X pending=0x%08X\n",
                  a, b, c, dq_guest_irq_pending(&g_ds_gen.irq)); }
    check("deliveries", g_irq_deliveries == 1u, g_irq_deliveries, 1u);
    std::printf("irq-test: index=%llu pc=0x%08X handler=0x%08X insns=%llu "
                "cpsr_before=0x%08X\n",
                g_irq_index, g_irq_pc, g_irq_handler, g_insn_count[0],
                g_irq_cpsr_before);
    check("lr", cpu->banked_lr[irq] == g_irq_pc + 4u, cpu->banked_lr[irq],
          g_irq_pc + 4u);
    check("spsr", cpu->banked_spsr[irq] == g_irq_cpsr_before,
          cpu->banked_spsr[irq], g_irq_cpsr_before);
    check("sp", g_irq_sp_after == g_irq_sp_before, g_irq_sp_after,
          g_irq_sp_before);
    check("cpsr", g_irq_cpsr_after == g_irq_cpsr_before, g_irq_cpsr_after,
          g_irq_cpsr_before);
    check("resume", g_irq_resume_pc == g_irq_pc + 4u, g_irq_resume_pc,
          g_irq_pc + 4u);
    std::printf("irq-test: result=%s failures=%d (synthetic, not hardware)\n",
                failures == 0 ? "PASS" : "FAIL", failures);
    return failures == 0 ? 0 : 1;
}

int main(int argc, char **argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s ARM9.bin PLAN [--selfcheck]\n",
                     argv[0]);
        return 2;
    }
    g_arm9_image = argv[1];
    bool walk = false;
    bool selfcheck = false;
    const char *itcm_path = nullptr;
    const char *arm7_path = nullptr;
    unsigned arm7_steps = 200000u;
    for (int i = 3; i < argc; ++i) {
        if (std::strcmp(argv[i], "--selfcheck") == 0) {
            selfcheck = true;
        } else if (std::strcmp(argv[i], "--walk") == 0) {
            walk = true;
        } else if (std::strcmp(argv[i], "--itcm") == 0 && i + 1 < argc) {
            itcm_path = argv[++i];
        } else if (std::strcmp(argv[i], "--arm7") == 0 && i + 1 < argc) {
            arm7_path = argv[++i];
        } else if (std::strcmp(argv[i], "--arm7-steps") == 0 && i + 1 < argc) {
            arm7_steps = (unsigned)std::strtoul(argv[++i], nullptr, 0);
        } else if (std::strcmp(argv[i], "--rom") == 0 && i + 1 < argc) {
            rom_load(argv[++i]);
        }
    }
    for (int i = 3; i < argc; ++i) {
        if (std::strcmp(argv[i], "--watch") == 0 && i + 1 < argc) {
            g_watch_word = static_cast<uint32_t>(
                std::strtoul(argv[i + 1], nullptr, 0));
        }
    }
    // CTR-384: one memory, tested both ways. The service writes the word the
    // guest load reads, and a guest write is what the service reads back. This
    // run fails if the two ever become separate buffers again.
    if (std::strcmp(argv[2], "--mask-test") == 0) {
        Plan mask_plan;
        PlanStep mask_step;
        prepare_bridge(mask_plan, mask_step);
        int mask_fails = 0;
        g_service_store32(0x027FFF8Cu, 0x00001000u);
        const uint32_t guest_view = bus_read_u32_slow(0x027FFF8Cu);
        std::printf("mask-test: service->guest store=0x00001000 read=0x%08X %s\n",
                    guest_view,
                    guest_view == 0x00001000u ? "PASS" : "FAIL");
        mask_fails += guest_view == 0x00001000u ? 0 : 1;
        bus_write_u32_slow(0x027FFF8Cu, 0x00002000u);
        const uint32_t service_view = g_service_load32(0x027FFF8Cu);
        std::printf("mask-test: guest->service store=0x00002000 read=0x%08X %s\n",
                    service_view,
                    service_view == 0x00002000u ? "PASS" : "FAIL");
        mask_fails += service_view == 0x00002000u ? 0 : 1;
        std::printf("mask-test: result=%s failures=%d\n",
                    mask_fails == 0 ? "PASS" : "FAIL", mask_fails);
        return mask_fails == 0 ? 0 : 1;
    }

    load_itcm_image(itcm_path);
    if (arm7_path != nullptr && !arm7_load_image(arm7_path)) {
        std::fprintf(stderr, "error: cannot load ARM7 image %s\n", arm7_path);
        return 2;
    }

    Plan plan;
    std::string error;
    if (!load_plan(argv[2], &plan, &error)) {
        std::fprintf(stderr, "error: %s\n", error.c_str());
        return 2;
    }

    unsigned executed = 0;
    unsigned fault_parity = 0;
    unsigned bounded = 0;
    unsigned skipped = 0;
    unsigned failed = 0;
    unsigned mismatched = 0;
    uint32_t digest = 2166136261u;

    {
        unsigned reps = 0;
        uint32_t irq_handler = 0;
        unsigned irq_raise = 0;
        for (int i = 3; i < argc; ++i) {
            if (std::strcmp(argv[i], "--bench") == 0 && i + 1 < argc) {
                reps = static_cast<unsigned>(std::strtoul(argv[i + 1], nullptr, 10));
            }
            if (std::strcmp(argv[i], "--irq-real") == 0) {
                // The real path is armed without a handler: the game installs
                // its own entry and the DTCM+0 table selects it.
                g_irq_table_mode = true;
                g_irq_test_armed = true;
            }
            if (std::strcmp(argv[i], "--irq-test") == 0 && i + 1 < argc) {
                irq_handler = static_cast<uint32_t>(
                    std::strtoul(argv[i + 1], nullptr, 0));
            }
            if (std::strcmp(argv[i], "--watch") == 0 && i + 1 < argc) {
                g_watch_word = static_cast<uint32_t>(
                    std::strtoul(argv[i + 1], nullptr, 0));
            }
            if (std::strcmp(argv[i], "--irq-raise") == 0 && i + 1 < argc) {
                irq_raise = static_cast<unsigned>(
                    std::strtoul(argv[i + 1], nullptr, 10));
            }
        }
        if (irq_handler != 0u) {
            return run_irq_test(plan, plan.steps.front(), irq_handler, irq_raise);
        }
        if (reps != 0) {
            return run_bench(plan, plan.steps.front(), reps);
        }
    }

    if (walk) {
        int rc = 0;
        for (size_t i = 0; i < plan.steps.size(); ++i) {
            rc |= run_walk(plan, plan.steps[i], i);
        }
        return rc;
    }

    if (selfcheck) {
        // Negative control: the same first step with a perturbed reference
        // register seed must be rejected, or the comparator is vacuous.
        PlanStep perturbed = plan.steps.front();
        // CTR-366: perturb the entry, not a register seed. A fixture that
        // overwrites r0 in its first instruction would make a register control
        // vacuous, which is what happened on the VRAM fixture.
        perturbed.entry += 4u;
        perturbed.r[2] += 4u;   // a pointer-like seed most fixtures consume
        perturbed.r[13] -= 8u;  // and a stack slot that must show in the hash
        Plan probe = plan;
        probe.steps.assign(1, perturbed);
        const Snapshot gen = run_bridge(plan, plan.steps.front());
        const Snapshot ref = run_reference(probe, perturbed);
        char note[192] = {};
        const bool detected = !evaluate(gen, ref, note, sizeof note).pass;
        std::printf("selfcheck: perturbed reference detected=%s\n",
                    detected ? "YES" : "NO");
        if (!detected) {
            std::fprintf(stderr,
                         "comparator accepted a perturbed reference; the "
                         "scripted result would be meaningless\n");
            return 2;
        }
        return 0;
    }

    for (size_t i = 0; i < plan.steps.size(); ++i) {
        char label[64];
        std::snprintf(label, sizeof label, "step[%zu]/0x%08X", i,
                      plan.steps[i].entry);
        const Verdict verdict = run_step(label, plan, plan.steps[i], &digest);
        switch (verdict.outcome) {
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
        if (!verdict.pass) {
            ++mismatched;
        }
    }

    // CTR-374: the ARM7 probe answers the question the ARM9 run leaves open. It
    // runs after the ARM9 step and is reported as a probe, never as a dual-CPU
    // timing result.
    if (g_arm7_loaded) {
        arm7_probe(arm7_steps);
    }

    std::printf(
        "diff: steps=%zu executed=%u faultparity=%u bounded=%u skipped=%u "
        "failed=%u mismatched=%u digest=0x%08X result=%s\n",
        plan.steps.size(), executed, fault_parity, bounded, skipped, failed,
        mismatched, digest, mismatched == 0 ? "PASS" : "FAIL");
    return mismatched == 0 ? 0 : 1;
}
