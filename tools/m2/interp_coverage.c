/* Interpreter class coverage on synthetic instruction words (M2-136).
 *
 * The interpreter states its subset in prose (guest_interp.h). Nothing counted
 * which classes a fixture actually exercises, so a regression could drop a
 * class and no test would fail. This tool is that count.
 *
 *   build/host/interp_coverage
 *
 * It never opens a file: there is no ROM path, no image and no command-line
 * argument, so it cannot print an address from game bytes. Every fixture is a synthetic
 * instruction word written into a 4 KiB guest window, plus the register/state
 * setup the word needs (a mapped load base, an LR for `bx lr`, a Thumb CPSR or
 * an unaligned address). The class labels are the header's own names:
 *
 *   - covered: each fixture declares a class from `dq_interp_class_name()` and
 *     asserts the interpreter executed it (DQ_INTERP_OK or the STOP for the
 *     `bx lr` that reaches the stop PC) with the expected register, memory or
 *     PC effect;
 *   - refused: each fixture declares a class from
 *     `dq_interp_unsupported_name()` and asserts the interpreter refused it
 *     with exactly that name, executed nothing and left the CPU and memory
 *     unchanged. With no CP15 resolver registered the coprocessor fixture must
 *     still refuse as "coprocessor", so the class cannot drift.
 *
 * `uncovered_classes=0` means every class the header claims (covered or
 * refused) has at least one fixture. A class added to the header without one
 * fails the report, which is the intended regression alarm.
 *
 * With no argument the tool reads no file at all, so a ROM path cannot reach
 * it and `image=none` stays true. `--arm9 PATH [--itcm PATH] [--max-steps N]`
 * adds a *measured* census of the real reset prefix: the image is loaded and
 * run through the interpreter exactly as `reset_walk` does it (same
 * test-configured CP15 resolver, same verified ITCM bank), and the tool then
 * reports which refusal class the prefix actually reached, with the executed
 * count and the fault PC. It prints no string and no instruction word from
 * the image.
 *
 * The census is deliberately a **single run**. The prefix stops at its first
 * refusal, so one run can only ever name one class. A per-class tally that
 * claimed more would need each refused instruction to be *executed* as if it
 * were supported, which is a change to `src/core/guest_interp.c` - and a
 * re-entry at `fault_pc + 4` would instead step over the instruction without
 * its register or memory effects, so every later address and count would
 * describe a machine that never existed. Neither is done: the census reports
 * the one class that was measured and says so.
 *
 * Status: host-only evidence. This is not hardware, not a DS timing model and
 * not execution of game code.
 */
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dqix3ds/cp15.h"
#include "dqix3ds/cp15_guest.h"
#include "dqix3ds/game_runtime.h"
#include "dqix3ds/guest_interp.h"
#include "dqix3ds/itcm_bank.h"
#include "dqix3ds/memory.h"
#include "dqix3ds/sha1.h"

#define BASE 0x02000000u
#define RAM_BYTES 0x1000u
#define DATA_ADDR (BASE + 0x100u)
#define STOP_PC (BASE + 0x800u)

#define ARM_CPSR 0x13u
#define THUMB_CPSR 0x33u

/* What a covered fixture asserts beyond "the interpreter says ok". */
#define EXPECT_EXECUTED 1u
#define EXPECT_R0 2u
#define EXPECT_R1 4u
#define EXPECT_LR 8u
#define EXPECT_PC 16u
#define EXPECT_MEM 32u
#define EXPECT_STOP 64u
/* The `bx lr` executes and lands on the stop PC; the *run* then ends there
 * with DQ_INTERP_STOP and without executing another instruction. */
#define EXPECT_STOP_RUN 128u

typedef enum fix_kind {
    FIX_COVERED = 0,
    FIX_REFUSED
} fix_kind;

typedef struct fix {
    fix_kind kind;
    const char *cls;  /* a class name from guest_interp.h */
    const char *what; /* what the fixture is, for the report */
    uint32_t insn;
    uint32_t cpsr;
    uint32_t pc;
    uint32_t r0, r1, lr;
    uint32_t preset_addr; /* 0: no memory preset */
    uint32_t preset_value;
    unsigned expect;      /* covered only */
    uint32_t expect_r0, expect_r1, expect_lr, expect_pc, expect_mem;
} fix;

static const fix k_fixtures[] = {
    /* --- covered: data-processing ------------------------------------- */
    {FIX_COVERED, "data-processing", "MOV r0,#5", 0xE3A00005u, ARM_CPSR, BASE,
     0u, 0u, 0u, 0u, 0u, EXPECT_EXECUTED | EXPECT_R0, 5u, 0u, 0u, 0u, 0u},
    {FIX_COVERED, "data-processing", "ADD r1,r0,#3", 0xE2801003u, ARM_CPSR,
     BASE, 5u, 0u, 0u, 0u, 0u, EXPECT_EXECUTED | EXPECT_R1, 0u, 8u, 0u, 0u, 0u},
    {FIX_COVERED, "data-processing", "SUB r1,r0,#8", 0xE2401008u, ARM_CPSR,
     BASE, 3u, 0u, 0u, 0u, 0u, EXPECT_EXECUTED | EXPECT_R1, 0u, 0xFFFFFFFBu,
     0u, 0u, 0u},
    {FIX_COVERED, "data-processing", "CMP r0,#5", 0xE3500005u, ARM_CPSR, BASE,
     5u, 0u, 0u, 0u, 0u, EXPECT_EXECUTED, 0u, 0u, 0u, 0u, 0u},
    {FIX_COVERED, "data-processing", "MOV r1,r0,LSL r1", 0xE1A01110u, ARM_CPSR,
     BASE, 1u, 2u, 0u, 0u, 0u, EXPECT_EXECUTED | EXPECT_R1, 0u, 4u, 0u, 0u, 0u},
    /* A PC destination is a branch (CTR-149): the switch jump reads the
     * PC as the address + 8, and `MOV pc,r0` branches to r0. */
    {FIX_COVERED, "data-processing", "ADD pc,pc,r0,LSL #2 (switch jump)",
     0xE08FF100u, ARM_CPSR, BASE, 1u, 0u, 0u, 0u, 0u,
     EXPECT_EXECUTED | EXPECT_PC, 0u, 0u, 0u, BASE + 12u, 0u},
    {FIX_COVERED, "data-processing", "MOV pc,r0 (branch)", 0xE1A0F000u,
     ARM_CPSR, BASE, DATA_ADDR, 0u, 0u, 0u, 0u, EXPECT_EXECUTED | EXPECT_PC,
     0u, 0u, 0u, DATA_ADDR, 0u},
    /* --- covered: branch ---------------------------------------------- */
    {FIX_COVERED, "branch", "B +8", 0xEA000000u, ARM_CPSR, BASE, 0u, 0u, 0u,
     0u, 0u, EXPECT_EXECUTED | EXPECT_PC, 0u, 0u, 0u, BASE + 8u, 0u},
    {FIX_COVERED, "branch", "BL +8", 0xEB000000u, ARM_CPSR, BASE, 0u, 0u, 0u,
     0u, 0u, EXPECT_EXECUTED | EXPECT_LR | EXPECT_PC, 0u, 0u, BASE + 4u, BASE + 8u,
     0u},
    {FIX_COVERED, "branch", "BX lr to the stop PC", 0xE12FFF1Eu, ARM_CPSR, BASE,
     0u, 0u, STOP_PC, 0u, 0u, EXPECT_EXECUTED | EXPECT_PC | EXPECT_STOP_RUN,
     0u, 0u, 0u, STOP_PC, 0u},
    /* --- covered: load-store ------------------------------------------ */
    {FIX_COVERED, "load-store", "LDR r0,[r1]", 0xE5910000u, ARM_CPSR, BASE, 0u,
     DATA_ADDR, 0u, DATA_ADDR, 0x12345678u, EXPECT_EXECUTED | EXPECT_R0,
     0x12345678u, 0u, 0u, 0u, 0u},
    {FIX_COVERED, "load-store", "STR r0,[r1]", 0xE5810000u, ARM_CPSR, BASE,
     0x0C0FFEE0u, DATA_ADDR, 0u, DATA_ADDR, 0u, EXPECT_EXECUTED | EXPECT_MEM,
     0u, 0u, 0u, 0u, 0x0C0FFEE0u},
    {FIX_COVERED, "load-store", "LDRB r0,[r1]", 0xE5D10000u, ARM_CPSR, BASE, 0u,
     DATA_ADDR, 0u, DATA_ADDR, 0x000000ABu, EXPECT_EXECUTED | EXPECT_R0, 0xABu,
     0u, 0u, 0u, 0u},
    {FIX_COVERED, "load-store", "STRB r0,[r1]", 0xE5C10000u, ARM_CPSR, BASE,
     0x0Fu, DATA_ADDR, 0u, DATA_ADDR, 0u, EXPECT_EXECUTED | EXPECT_MEM, 0u, 0u,
     0u, 0u, 0x0Fu},
    {FIX_COVERED, "load-store", "LDR r0,[pc,#8] (literal)", 0xE59F0008u,
     ARM_CPSR, BASE, 0u, 0u, 0u, BASE + 0x10u, 0xCAFEBABEu,
     EXPECT_EXECUTED | EXPECT_R0, 0xCAFEBABEu, 0u, 0u, 0u, 0u},
    {FIX_COVERED, "load-store", "LDR r0,[r1],#4", 0xE4910004u, ARM_CPSR, BASE,
     0u, DATA_ADDR, 0u, DATA_ADDR, 0x12345678u,
     EXPECT_EXECUTED | EXPECT_R0 | EXPECT_R1 | EXPECT_MEM, 0x12345678u,
     DATA_ADDR + 4u, 0u, 0u, 0x12345678u},
    /* --- covered: extra load-store ------------------------------------ */
    {FIX_COVERED, "load-store", "LDRH r0,[r1]", 0xE1D100B0u, ARM_CPSR,
     BASE, 0u, DATA_ADDR, 0u, DATA_ADDR, 0x00001234u, EXPECT_EXECUTED | EXPECT_R0,
     0x1234u, 0u, 0u, 0u, 0u},
    {FIX_COVERED, "load-store", "STRH r0,[r1]", 0xE1C100B0u, ARM_CPSR, BASE,
     0xBEEFu, DATA_ADDR, 0u, DATA_ADDR, 0u, EXPECT_EXECUTED | EXPECT_MEM, 0u, 0u,
     0u, 0u, 0x0000BEEFu},
    {FIX_COVERED, "load-store", "LDRSB r0,[r1]", 0xE1D100D0u, ARM_CPSR,
     BASE, 0u, DATA_ADDR, 0u, DATA_ADDR, 0x000000FFu, EXPECT_EXECUTED | EXPECT_R0,
     0xFFFFFFFFu, 0u, 0u, 0u, 0u},
    {FIX_COVERED, "load-store", "LDRSH r0,[r1]", 0xE1D100F0u, ARM_CPSR,
     BASE, 0u, DATA_ADDR, 0u, DATA_ADDR, 0x00008001u, EXPECT_EXECUTED | EXPECT_R0,
     0xFFFF8001u, 0u, 0u, 0u, 0u},
    /* Post-indexed (CTR-147): the transfer is at the base and the base is
     * written back afterwards, here `base + 2`; the `MEM` expectation is the
     * halfword the store leaves at the base. */
    {FIX_COVERED, "load-store", "LDRH r0,[r1],#2", 0xE0D100B2u, ARM_CPSR,
     BASE, 0u, DATA_ADDR, 0u, DATA_ADDR, 0x00001234u,
     EXPECT_EXECUTED | EXPECT_R0 | EXPECT_R1, 0x1234u, DATA_ADDR + 2u, 0u, 0u, 0u},
    {FIX_COVERED, "load-store", "LDRSB r0,[r1],#-1", 0xE05100D1u, ARM_CPSR,
     BASE, 0u, DATA_ADDR, 0u, DATA_ADDR, 0x00000085u,
     EXPECT_EXECUTED | EXPECT_R0 | EXPECT_R1, 0xFFFFFF85u, DATA_ADDR - 1u, 0u,
     0u, 0u},
    /* A register offset (r0 = 0 here): the base stays put, the loaded
     * value comes from `base + r0`. */
    {FIX_COVERED, "load-store", "LDRH r0,[r1,r0]", 0xE19100B0u, ARM_CPSR,
     BASE, 0u, DATA_ADDR, 0u, DATA_ADDR, 0x00001234u,
     EXPECT_EXECUTED | EXPECT_R0, 0x1234u, 0u, 0u, 0u, 0u},
    /* --- covered: word/byte register offset (shifted, writeback) ------- */
    {FIX_COVERED, "load-store", "LDR r0,[r1,r0,LSL #2]", 0xE7910100u,
     ARM_CPSR, BASE, 1u, DATA_ADDR - 4u, 0u, DATA_ADDR, 0x12345678u,
     EXPECT_EXECUTED | EXPECT_R0, 0x12345678u, 0u, 0u, 0u, 0u},
    {FIX_COVERED, "load-store", "LDR r0,[r1,r0,LSL #2]!", 0xE7B10100u,
     ARM_CPSR, BASE, 1u, DATA_ADDR - 4u, 0u, DATA_ADDR, 0xCAFEBABEu,
     EXPECT_EXECUTED | EXPECT_R0 | EXPECT_R1, 0xCAFEBABEu, DATA_ADDR, 0u, 0u,
     0u},
    {FIX_COVERED, "load-store", "LDR r1,[r0],r1 (post-indexed)", 0xE6901001u,
     ARM_CPSR, BASE, DATA_ADDR, 4u, 0u, DATA_ADDR, 0x0BADC0DEu,
     EXPECT_EXECUTED | EXPECT_R0 | EXPECT_R1, DATA_ADDR + 4u, 0x0BADC0DEu, 0u,
     0u, 0u},
    /* Register offset with writeback: the base becomes the offset address. */
    {FIX_COVERED, "load-store", "LDRH r0,[r1,r0]!", 0xE1B100B0u, ARM_CPSR,
     BASE, 2u, DATA_ADDR, 0u, DATA_ADDR + 2u, 0x00001234u,
     EXPECT_EXECUTED | EXPECT_R0 | EXPECT_R1, 0x1234u, DATA_ADDR + 2u, 0u, 0u, 0u},

    /* --- refused: one fixture per class the header excludes ------------- */
    {FIX_REFUSED, "multiply", "UMULL r0,r0,r1,r2 (one half)",
     0xE0800192u, ARM_CPSR, BASE, 0u,
     0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u},
    {FIX_REFUSED, "block-transfer", "LDMIA r0,{} (empty list)",
     0xE8900000u, ARM_CPSR,
     BASE, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u},
    {FIX_REFUSED, "psr", "MSR CPSR_<fields>,r0 with mask 0",
     0xE120F000u, ARM_CPSR, BASE, 0u, 0u, 0u,
     0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u},
    {FIX_REFUSED, "swap", "SWP r0,r2,[r1]", 0xE1010092u, ARM_CPSR, BASE, 0u,
     0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u},
    {FIX_REFUSED, "coprocessor", "MRC p15,0,r0,c1,c0,0", 0xEE110F10u, ARM_CPSR,
     BASE, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u},
    {FIX_REFUSED, "undefined", "cond 1111", 0xF0000000u, ARM_CPSR, BASE, 0u, 0u,
     0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u},
    {FIX_REFUSED, "thumb-mode", "MOV r0,#5 in Thumb state", 0xE3A00005u,
     THUMB_CPSR,
     BASE, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u},
    {FIX_REFUSED, "media", "media instruction", 0xE6000010u, ARM_CPSR, BASE, 0u,
     0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u},
    {FIX_REFUSED, "register-shift", "MOV r0,r0,LSL r15", 0xE1A00F10u,
     ARM_CPSR, BASE, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u},
    {FIX_REFUSED, "load-store-register-offset", "LDR r0,[r1,r0,ASR #1]",
     0xE79100C0u,
     ARM_CPSR, BASE, DATA_ADDR, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u},
    {FIX_REFUSED, "load-store-post-index", "LDRH r0,[r1],r1 (base as offset)",
     0xE09100B1u, ARM_CPSR, BASE, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u},
    {FIX_REFUSED, "load-store-unprivileged", "LDRT r0,[r1],#4", 0xE4B10004u,
     ARM_CPSR, BASE, 0u, DATA_ADDR, 0u, DATA_ADDR, 0x12345678u, 0u, 0u, 0u, 0u,
     0u, 0u},
    {FIX_REFUSED, "load-store-writeback", "STRH r1,[r1]! (base as data)",
     0xE1E110B2u, ARM_CPSR, BASE, DATA_ADDR, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
     0u, 0u},
    {FIX_REFUSED, "swi", "SWI 0x0B (a BIOS service, not coprocessor traffic)",
     0xEF00000Bu, ARM_CPSR, BASE, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u},
    {FIX_REFUSED, "extra-load-store", "extra load/store register form",
     0xE1800090u, ARM_CPSR, BASE, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u},
    {FIX_REFUSED, "extra-load-store-register-offset",
     "LDRH r0,[r0,r0]! (writeback into the base)", 0xE1B000B0u, ARM_CPSR, BASE,
     0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u},
    {FIX_REFUSED, "unaligned", "LDRH at an odd address", 0xE1D000B2u, ARM_CPSR,
     BASE, DATA_ADDR + 1u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u},
    {FIX_REFUSED, "data-processing-opcode", "CMP r0,#5 without S", 0xE3400005u,
     ARM_CPSR, BASE, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u},
    /* A PC destination's untakeable forms (CTR-149). */
    {FIX_REFUSED, "pc", "ADDS pc,pc,r0,LSL #2 (S with the PC)",
     0xE09FF100u, ARM_CPSR, BASE, 1u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u},
    {FIX_REFUSED, "thumb-mode", "MOV pc,r0 with bit 0 set", 0xE1A0F000u,
     ARM_CPSR, BASE, BASE + 1u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u},
    {FIX_REFUSED, "pc", "MOV pc,r0 with bit 1 set", 0xE1A0F000u,
     ARM_CPSR, BASE, BASE + 2u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u},
    {FIX_REFUSED, "register-shift", "ADD pc,pc,r0,LSL r1", 0xE08FF110u,
     ARM_CPSR, BASE, 0u, 1u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u},
    {FIX_REFUSED, "pc", "MOV r0,#5 with an unaligned PC", 0xE3A00005u, ARM_CPSR,
     BASE + 2u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u},
};

static uint8_t s_ram[RAM_BYTES];
static dq_bus s_bus;
static dq_guest_cpu s_cpu;
static dq_interp s_interp;

static const char *s_covered[DQ_INTERP_CLASS_COUNT];
static const char *s_refused[DQ_INTERP_UNSUPPORTED_COUNT];
static unsigned s_covered_fixtures[DQ_INTERP_CLASS_COUNT];
static unsigned s_covered_failed[DQ_INTERP_CLASS_COUNT];
static unsigned s_refused_fixtures[DQ_INTERP_UNSUPPORTED_COUNT];
static unsigned s_refused_failed[DQ_INTERP_UNSUPPORTED_COUNT];

static void load_names(void) {
    for (unsigned i = 0; i < (unsigned)DQ_INTERP_CLASS_COUNT; i++) {
        s_covered[i] = dq_interp_class_name((dq_interp_class)i);
    }
    for (unsigned i = 0; i < (unsigned)DQ_INTERP_UNSUPPORTED_COUNT; i++) {
        s_refused[i] = dq_interp_unsupported_name((dq_interp_unsupported)i);
    }
}

static int covered_index(const char *cls) {
    for (unsigned i = 0; i < (unsigned)DQ_INTERP_CLASS_COUNT; i++) {
        if (strcmp(s_covered[i], cls) == 0) {
            return (int)i;
        }
    }
    return -1;
}

static int refused_index(const char *cls) {
    for (unsigned i = 0; i < (unsigned)DQ_INTERP_UNSUPPORTED_COUNT; i++) {
        if (strcmp(s_refused[i], cls) == 0) {
            return (int)i;
        }
    }
    return -1;
}

static void setup(const fix *f) {
    memset(s_ram, 0, sizeof s_ram);
    dq_bus_init(&s_bus, s_ram, sizeof s_ram, BASE);
    dq_cpu_init(&s_cpu);
    if (f->preset_addr != 0u) {
        dq_bus_write32(&s_bus, f->preset_addr, f->preset_value);
    }
    dq_bus_write32(&s_bus, f->pc, f->insn);
    s_cpu.r[0] = f->r0;
    s_cpu.r[1] = f->r1;
    s_cpu.r[14] = f->lr;
    s_cpu.r[15] = f->pc;
    s_cpu.cpsr = f->cpsr;
    dq_interp_init(&s_interp, &s_cpu, &s_bus);
    s_interp.stop_pc = STOP_PC;
}

/* One covered fixture: the interpreter must execute it with the declared
 * effect. Returns false and names the mismatch on stderr. */
static bool run_covered(const fix *f) {
    setup(f);
    const dq_interp_result result = dq_interp_step(&s_interp);
    const dq_interp_result expected =
        (f->expect & EXPECT_STOP) != 0u ? DQ_INTERP_STOP : DQ_INTERP_OK;
    bool ok = result == expected;
    if (ok && (f->expect & EXPECT_STOP_RUN) != 0u) {
        const uint32_t executed = s_interp.executed;
        ok = dq_interp_run(&s_interp, 4u) == DQ_INTERP_STOP &&
             s_interp.executed == executed;
    }
    if ((f->expect & EXPECT_EXECUTED) != 0u) {
        ok = ok && s_interp.executed == 1u;
    }
    if ((f->expect & EXPECT_R0) != 0u) {
        ok = ok && s_cpu.r[0] == f->expect_r0;
    }
    if ((f->expect & EXPECT_R1) != 0u) {
        ok = ok && s_cpu.r[1] == f->expect_r1;
    }
    if ((f->expect & EXPECT_LR) != 0u) {
        ok = ok && s_cpu.r[14] == f->expect_lr;
    }
    if ((f->expect & EXPECT_PC) != 0u) {
        ok = ok && s_cpu.r[15] == f->expect_pc;
    }
    if ((f->expect & EXPECT_MEM) != 0u) {
        uint32_t value = 0u;
        ok = ok && dq_bus_read32(&s_bus, DATA_ADDR, &value) &&
             value == f->expect_mem;
    }
    if (!ok) {
        fprintf(stderr,
                "failed covered fixture \"%s\" (%s): result=%s detail=%s "
                "executed=%u r0=0x%08X r1=0x%08X lr=0x%08X pc=0x%08X\n",
                f->what, f->cls, dq_interp_result_name(result),
                s_interp.detail ? s_interp.detail : "(none)",
                (unsigned)s_interp.executed, (unsigned)s_cpu.r[0],
                (unsigned)s_cpu.r[1], (unsigned)s_cpu.r[14],
                (unsigned)s_cpu.r[15]);
    }
    return ok;
}

/* One refused fixture: the interpreter must refuse it with exactly the class
 * name, execute nothing, and leave the CPU and memory untouched. */
static bool run_refused(const fix *f) {
    setup(f);
    const dq_interp_result result = dq_interp_step(&s_interp);
    bool ok = result == DQ_INTERP_FAULT_UNIMPLEMENTED;
    ok = ok && s_interp.detail != NULL && strcmp(s_interp.detail, f->cls) == 0;
    ok = ok && s_interp.executed == 0u;
    ok = ok && s_interp.fault_pc == f->pc;
    ok = ok && s_cpu.r[0] == f->r0 && s_cpu.r[1] == f->r1 &&
         s_cpu.r[14] == f->lr && s_cpu.r[15] == f->pc;
    if (f->preset_addr != 0u) {
        uint32_t value = 0u;
        ok = ok && dq_bus_read32(&s_bus, f->preset_addr, &value) &&
             value == f->preset_value;
    }
    if (!ok) {
        fprintf(stderr,
                "failed refused fixture \"%s\" (expected %s): result=%s "
                "detail=%s executed=%u fault_pc=0x%08X\n",
                f->what, f->cls, dq_interp_result_name(result),
                s_interp.detail ? s_interp.detail : "(none)",
                (unsigned)s_interp.executed, (unsigned)s_interp.fault_pc);
    }
    return ok;
}

/* --- the CP15 write fixture --------------------------------------- */
/* CTR-129 adds a registered write handler to the port; this covers it the
 * way the read path is covered. The handler below is a caller *test
 * configuration* labelled as such, never a 3DS value, and it records the
 * write without touching the bus. */
typedef struct writer_record {
    bool called;
    dq_cp15_access access;
    uint32_t value;
} writer_record;

static writer_record s_write;

static dq_cp15_result record_test_write(void *context,
                                        const dq_cp15_access *access,
                                        uint32_t value, const char **detail) {
    writer_record *record = context;
    record->called = true;
    record->access = *access;
    record->value = value;
    if (detail != NULL) {
        *detail = NULL;
    }
    return DQ_CP15_OK;
}

/* `mcr p15,0,r0,c6,c0,0`: the DTCM configuration write the reset walk
 * stops on at 0x02000AD4 (CTR-126). */
#define CP15_WRITE_INSN 0xEE060F10u
#define CP15_WRITE_CRN 6u

/* The same write twice: once with the test-configured recorder registered
 * and once with none. The first half must execute and record, the second must
 * refuse exactly as today, and the 4 KiB bus must be byte-unchanged in both
 * halves - so the handler is proven to record only. */
/* --- the budget verdict -------------------------------------------- */
/* CTR-131 gives each caller a step bound; this proves the verdict carries
 * the count it reached and that a stopping bank never reports it. Both the
 * bound and the count are caller state, never hardware behaviour. */
static void plain_cpu(void) {
    memset(s_ram, 0, sizeof s_ram);
    dq_bus_init(&s_bus, s_ram, sizeof s_ram, BASE);
    dq_cpu_init(&s_cpu);
    dq_interp_init(&s_interp, &s_cpu, &s_bus);
}

static bool run_budget_verdict(void) {
    bool ok = true;
    /* A one-instruction loop never reaches stop_pc: the run ends on its
     * budget, and the verdict carries the steps it reached. */
    plain_cpu();
    s_interp.stop_pc = STOP_PC;
    dq_bus_write32(&s_bus, BASE, 0xEAFFFFFEu); /* B -2 */
    s_cpu.r[15] = BASE;
    dq_interp_result result = dq_interp_run(&s_interp, 5u);
    ok = ok && result == DQ_INTERP_BUDGET;
    ok = ok && s_interp.run_executed == 5u;
    ok = ok && s_interp.executed == 5u;
    printf("budget fixture=budget ran=5 run_executed=%u name=%s result=%s\n",
           (unsigned)s_interp.run_executed, dq_interp_result_name(result),
           ok ? "PASS" : "FAIL");
    /* A bank that stops returns STOP, never the budget, even with the
     * largest caller budget. */
    plain_cpu();
    s_interp.stop_pc = BASE + 12u;
    dq_bus_write32(&s_bus, BASE, 0xE3A00001u);     /* MOV r0,#1 */
    dq_bus_write32(&s_bus, BASE + 4u, 0xE2800001u); /* ADD r0,r0,#1 */
    dq_bus_write32(&s_bus, BASE + 8u, 0xE12FFF1Eu); /* BX lr */
    s_cpu.r[14] = BASE + 12u;
    s_cpu.r[15] = BASE;
    result = dq_interp_run(&s_interp, 0xFFFFFFFFu);
    ok = ok && result == DQ_INTERP_STOP;
    ok = ok && s_interp.run_executed == 3u;
    ok = ok && s_cpu.r[0] == 2u;
    printf("budget fixture=stop budget=UINT32_MAX run_executed=%u result=%s\n",
           (unsigned)s_interp.run_executed, ok ? "PASS" : "FAIL");
    return ok;
}

static bool run_cp15_write(void) {
    const fix write = {FIX_COVERED, "coprocessor", "mcr p15,0,r0,c6,c0,0",
                       CP15_WRITE_INSN, ARM_CPSR, BASE, 0u, 0u, 0u, 0u, 0u,
                       EXPECT_EXECUTED, 0u, 0u, 0u, 0u, 0u};
    static uint8_t before[RAM_BYTES];
    const dq_cp15_writer writer = {"test-configured", record_test_write,
                                     &s_write};
    bool pass = true;

    memset(&s_write, 0, sizeof s_write);
    setup(&write);
    memcpy(before, s_ram, sizeof s_ram);
    if (!dq_cp15_register_writer(&writer)) {
        fprintf(stderr, "error: the test writer was not registered\n");
        return false;
    }
    const dq_interp_result result = dq_interp_step(&s_interp);
    const bool recorded = result == DQ_INTERP_OK && s_interp.executed == 1u &&
                          s_write.called && s_write.value == write.r0 &&
                          s_write.access.kind == DQ_CP15_WRITE &&
                          s_write.access.cp == 15u &&
                          s_write.access.crn == CP15_WRITE_CRN &&
                          s_write.access.reg == 0u &&
                          memcmp(before, s_ram, sizeof s_ram) == 0;
    printf("cp15-write fixture=test-configured result=%s recorded=0x%08X "
           "crn=%u bus=%s\n",
           recorded ? "PASS" : "FAIL", (unsigned)s_write.value,
           (unsigned)s_write.access.crn,
           memcmp(before, s_ram, sizeof s_ram) == 0 ? "unchanged" : "changed");
    pass = pass && recorded;
    dq_cp15_unregister_writer();

    memset(&s_write, 0, sizeof s_write);
    setup(&write);
    memcpy(before, s_ram, sizeof s_ram);
    const dq_interp_result refused = dq_interp_step(&s_interp);
    const bool refuses = refused == DQ_INTERP_FAULT_UNIMPLEMENTED &&
                         s_interp.detail != NULL &&
                         strcmp(s_interp.detail, "coprocessor") == 0 &&
                         s_interp.executed == 0u &&
                         s_interp.fault_pc == write.pc &&
                         !s_write.called &&
                         memcmp(before, s_ram, sizeof s_ram) == 0;
    printf("cp15-write unregistered=refused class=%s executed=%u bus=%s\n",
           s_interp.detail != NULL ? s_interp.detail : "(none)",
           (unsigned)s_interp.executed,
           memcmp(before, s_ram, sizeof s_ram) == 0 ? "unchanged" : "changed");
    return pass && refuses;
}

/* --- the real-image census (measured, single run) ------------------ */
/* Mirrors `tools/m2/reset_walk.c` exactly: the same entry, the same
 * test-configured CP15 resolver (CRn 1/CRm 0/op2 0 answers the test value,
 * CRn 7 is the documented no-op, everything else refuses by name), and the
 * same verified ITCM bank. Nothing here is a 3DS value. */
#define CENSUS_ENTRY_PC 0x02000800u
#define CENSUS_BUDGET 1048576u
#define CENSUS_CONTROL_VALUE 0x00054078u
#define CENSUS_EXPECTED_SHA1 "c7bd3a50bb95fcd0f4b8469d509718c549ffabc1"

static dq_cp15_result census_resolver(void *context,
                                      const dq_cp15_access *access,
                                      uint32_t *value, const char **detail) {
    (void)context;
    if (access->cp != 15u) {
        *detail = dq_cp15_refused_name();
        return DQ_CP15_REFUSED;
    }
    if (access->crn == 7u) {
        if (access->kind == DQ_CP15_READ) {
            *value = 0u;
        }
        return DQ_CP15_OK;
    }
    if (access->crn == 1u && access->crm == 0u && access->op2 == 0u) {
        if (access->kind == DQ_CP15_READ) {
            *value = CENSUS_CONTROL_VALUE;
        }
        return DQ_CP15_OK;
    }
    *detail = "cp15-config";
    return DQ_CP15_REFUSED;
}

static dq_cp15_result census_recorder(void *context,
                                      const dq_cp15_access *access,
                                      uint32_t value, const char **detail) {
    (void)context;
    (void)value;
    if (access->cp != 15u) {
        *detail = dq_cp15_refused_name();
        return DQ_CP15_REFUSED;
    }
    return DQ_CP15_OK;
}

static const dq_cp15_resolver k_census_resolver = {"test-configured",
                                                  census_resolver, NULL};
static const dq_cp15_writer k_census_writer = {"test-recorder",
                                               census_recorder, NULL};

static void hex20(const uint8_t digest[20], char out[41]) {
    static const char digits[] = "0123456789abcdef";
    for (unsigned i = 0; i < 20u; i++) {
        out[i * 2u] = digits[digest[i] >> 4];
        out[i * 2u + 1u] = digits[digest[i] & 0x0Fu];
    }
    out[40] = '\0';
}

/* Reads exactly one file into `buffer`, refusing anything that does not fit or
 * that has bytes left over, so a truncated or padded image is named rather
 * than silently half-loaded. */
static bool read_exact(const char *path, uint8_t *buffer, size_t capacity,
                       size_t *size_out) {
    FILE *file = fopen(path, "rb");
    if (!file) {
        printf("census: refused=open path=%s\n", path);
        return false;
    }
    const size_t size = fread(buffer, 1, capacity, file);
    const int failed = ferror(file);
    const int extra = fgetc(file);
    fclose(file);
    if (failed || extra != EOF || size == 0u) {
        printf("census: refused=size path=%s bytes=%zu\n", path, size);
        return false;
    }
    *size_out = size;
    return true;
}

static const char *census_fault_name(dq_runtime_fault fault) {
    switch (fault) {
    case DQ_RUNTIME_FAULT_NONE: return "none";
    case DQ_RUNTIME_FAULT_BUS: return "bus";
    case DQ_RUNTIME_FAULT_DISPATCH: return "dispatch";
    case DQ_RUNTIME_FAULT_UNIMPLEMENTED: return "unimplemented";
    case DQ_RUNTIME_FAULT_RETURN_STACK: return "return-stack";
    case DQ_RUNTIME_FAULT_STOP: return "stop";
    }
    return "unknown";
}

/* Runs the prefix once and reports the refusal class it actually reached. A
 * class is counted only when the run ended on DQ_RUNTIME_FAULT_UNIMPLEMENTED
 * and the interpreter named a class this header owns; anything else is
 * reported as no class, never rounded to one. */
static bool run_census(const char *arm9, const char *itcm, uint32_t budget) {
    static uint8_t image[DQ_GAME_RAM_SIZE];
    static uint8_t bank[DQ_ITCM_BANK_CODE_SIZE];
    size_t size = 0u;

    if (!dq_game_runtime_init()) {
        printf("census: refused=runtime-init\n");
        return false;
    }
    if (!read_exact(arm9, image, sizeof image, &size)) {
        return false;
    }
    uint8_t digest[20];
    char sha[41];
    dq_sha1(image, size, digest);
    hex20(digest, sha);
    if (strcmp(sha, CENSUS_EXPECTED_SHA1) != 0) {
        printf("census: refused=image-identity image=%s expected=%s\n", sha,
               CENSUS_EXPECTED_SHA1);
        return false;
    }
    if (!dq_game_runtime_load_image(image, size)) {
        printf("census: refused=image-load bytes=%zu\n", size);
        return false;
    }

    bool itcm_placed = false;
    if (itcm != NULL) {
        size_t bank_size = 0u;
        if (!read_exact(itcm, bank, sizeof bank, &bank_size)) {
            return false;
        }
        if (bank_size != DQ_ITCM_BANK_CODE_SIZE) {
            printf("census: refused=itcm-size bytes=%zu expected=%u\n",
                   bank_size, (unsigned)DQ_ITCM_BANK_CODE_SIZE);
            return false;
        }
        const dq_itcm_bank_status status = dq_itcm_bank_place_verified(
            dq_game_runtime_bus(), bank, bank_size);
        if (status != DQ_ITCM_BANK_OK) {
            printf("census: refused=itcm-%s\n",
                   dq_itcm_bank_status_name(status));
            return false;
        }
        itcm_placed = true;
    }

    /* The runtime installs the guest ARM946E-S model at init, and the census
     * needs the raw refusal path to classify opcodes. Take the registry back
     * before registering this tool's own resolver. */
    dq_guest_cp15_uninstall();
    if (!dq_cp15_register(&k_census_resolver)) {
        printf("census: refused=resolver-register\n");
        return false;
    }
    if (!dq_cp15_register_writer(&k_census_writer)) {
        printf("census: refused=writer-register\n");
        return false;
    }

    (void)dq_game_runtime_enter_interpreted(CENSUS_ENTRY_PC, budget);
    dq_interp *interp = dq_game_runtime_interp();
    dq_runtime *runtime = dq_game_runtime_state();
    if (!interp || !runtime) {
        printf("census: refused=no-runtime\n");
        return false;
    }

    unsigned counts[DQ_INTERP_UNSUPPORTED_COUNT];
    for (unsigned i = 0; i < (unsigned)DQ_INTERP_UNSUPPORTED_COUNT; i++) {
        counts[i] = 0u;
    }
    int reached = -1;
    if (runtime->fault == DQ_RUNTIME_FAULT_UNIMPLEMENTED &&
        interp->detail != NULL) {
        reached = refused_index(interp->detail);
        if (reached >= 0) {
            counts[reached] = 1u;
        }
    }

    printf("census: image=%s itcm=%s budget=%u executed=%u fault_pc=0x%08X "
           "end=%s\n",
           sha, itcm_placed ? "placed" : "none", (unsigned)budget,
           (unsigned)interp->executed, (unsigned)runtime->fault_pc,
           census_fault_name(runtime->fault));
    if (runtime->fault == DQ_RUNTIME_FAULT_UNIMPLEMENTED && reached < 0) {
        /* A refusal the header does not name: reported as itself, never
         * rounded into a class it is not. */
        printf("census: unnamed-refusal detail=%s\n",
               interp->detail != NULL ? interp->detail : "(none)");
    }

    /* A missing ITCM bank lets the prefix run into the zeroed BSS that the
     * bank would have filled, so an `undefined` there is an artifact of the
     * missing slice, not an instruction the game contains. It is flagged,
     * never reported as the class to implement next. */
    const bool artifact =
        !itcm_placed && reached >= 0 &&
        strcmp(s_refused[reached], "undefined") == 0;
    if (!itcm_placed) {
        printf("census: warning=no-itcm-bank-so-the-prefix-can-run-into-zeroed-"
               "memory\n");
    }

    for (unsigned i = 0; i < (unsigned)DQ_INTERP_UNSUPPORTED_COUNT; i++) {
        printf("census: class %s refusals=%u\n", s_refused[i], counts[i]);
    }
    if (reached >= 0) {
        printf("census: summary class=%s refusals=%u measured=single-run%s\n",
               s_refused[reached], counts[reached],
               artifact ? " artifact=missing-itcm" : "");
    } else {
        printf("census: summary class=none refusals=0 measured=single-run "
               "note=the-run-ended-on-%s-not-a-refusal\n",
               census_fault_name(runtime->fault));
    }
    /* The limit is part of the result: one run, one class, nothing stepped
     * over. A reader must not take these counts as a per-class tally. */
    printf("census: limit=stops-at-the-first-refusal nothing-allowed "
           "nothing-stepped-over\n");
    const bool pass = !artifact;
    printf("census: result=%s\n", pass ? "PASS" : "FAIL");
    return pass;
}

static bool parse_budget(const char *text, uint32_t *out) {
    if (text == NULL || *text == '\0') {
        return false;
    }
    for (const char *p = text; *p != '\0'; ++p) {
        if (*p < '0' || *p > '9') {
            return false;
        }
    }
    errno = 0;
    const unsigned long value = strtoul(text, NULL, 10);
    if (errno != 0 || value == 0ul || value > 0xFFFFFFFFul) {
        return false;
    }
    *out = (uint32_t)value;
    return true;
}

int main(int argc, char **argv) {
    const char *arm9 = NULL;
    const char *itcm = NULL;
    uint32_t budget = CENSUS_BUDGET;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--arm9") == 0 && i + 1 < argc) {
            arm9 = argv[++i];
        } else if (strcmp(argv[i], "--itcm") == 0 && i + 1 < argc) {
            itcm = argv[++i];
        } else if (strcmp(argv[i], "--max-steps") == 0 && i + 1 < argc) {
            if (!parse_budget(argv[++i], &budget)) {
                fprintf(stderr, "usage: --max-steps needs a positive integer\n");
                return 2;
            }
        } else {
            fprintf(stderr,
                    "usage: interp_coverage [--arm9 PATH [--itcm PATH] "
                    "[--max-steps N]]\n");
            return 2;
        }
    }
    if (itcm != NULL && arm9 == NULL) {
        fprintf(stderr, "usage: --itcm needs --arm9\n");
        return 2;
    }
    load_names();
    /* Nothing registers a CP15 resolver in this run, so the coprocessor class
     * must still refuse as "coprocessor" - the class cannot drift. */
    const bool resolver_absent = dq_cp15_resolver_get() == NULL;
    if (!resolver_absent) {
        fprintf(stderr, "error: a CP15 resolver is registered in this run\n");
        return 1;
    }

    unsigned unknown = 0u;
    bool pass = true;
    const unsigned count = (unsigned)(sizeof k_fixtures / sizeof k_fixtures[0]);
    for (unsigned i = 0; i < count; i++) {
        const fix *f = &k_fixtures[i];
        if (f->kind == FIX_COVERED) {
            const int index = covered_index(f->cls);
            if (index < 0) {
                fprintf(stderr, "error: fixture \"%s\" names an unknown "
                        "covered class \"%s\"\n", f->what, f->cls);
                unknown++;
                continue;
            }
            s_covered_fixtures[index]++;
            if (!run_covered(f)) {
                s_covered_failed[index]++;
                pass = false;
            }
        } else {
            const int index = refused_index(f->cls);
            if (index < 0) {
                fprintf(stderr, "error: fixture \"%s\" names an unknown "
                        "refused class \"%s\"\n", f->what, f->cls);
                unknown++;
                continue;
            }
            s_refused_fixtures[index]++;
            if (!run_refused(f)) {
                s_refused_failed[index]++;
                pass = false;
            }
        }
    }

    unsigned uncovered = 0u;
    for (unsigned i = 0; i < (unsigned)DQ_INTERP_CLASS_COUNT; i++) {
        if (s_covered_fixtures[i] == 0u) {
            fprintf(stderr, "error: no fixture covers class \"%s\"\n",
                    s_covered[i]);
            uncovered++;
            pass = false;
        }
    }
    for (unsigned i = 0; i < (unsigned)DQ_INTERP_UNSUPPORTED_COUNT; i++) {
        if (s_refused_fixtures[i] == 0u) {
            fprintf(stderr, "error: no fixture refuses class \"%s\"\n",
                    s_refused[i]);
            uncovered++;
            pass = false;
        }
    }

    printf("interp-coverage: image=none covered=%u refused=%u fixtures=%u\n",
           (unsigned)DQ_INTERP_CLASS_COUNT,
           (unsigned)DQ_INTERP_UNSUPPORTED_COUNT, count);
    for (unsigned i = 0; i < (unsigned)DQ_INTERP_CLASS_COUNT; i++) {
        printf("covered %s fixtures=%u failed=%u\n", s_covered[i],
               s_covered_fixtures[i], s_covered_failed[i]);
    }
    for (unsigned i = 0; i < (unsigned)DQ_INTERP_UNSUPPORTED_COUNT; i++) {
        printf("refused %s fixtures=%u failed=%u\n", s_refused[i],
               s_refused_fixtures[i], s_refused_failed[i]);
    }
    if (!run_cp15_write()) {
        pass = false;
    }
    if (!run_budget_verdict()) {
        pass = false;
    }

    printf("resolver=%s\n", resolver_absent ? "none" : "registered");
    printf("uncovered_classes=%u\n", uncovered);
    printf("unknown_fixtures=%u\n", unknown);
    printf("result=%s\n", pass ? "PASS" : "FAIL");

    /* The real-image census runs after the synthetic block, so the synthetic
     * output above stays byte-identical and `resolver=none` still describes
     * it. With no `--arm9` nothing below prints and no file is opened. */
    if (arm9 != NULL) {
        if (!run_census(arm9, itcm, budget)) {
            pass = false;
        }
    }
    return pass ? 0 : 1;
}
