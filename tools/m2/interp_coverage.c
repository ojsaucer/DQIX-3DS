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
 * Status: host-only evidence. This is not hardware, not a DS timing model and
 * not execution of game code.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "dqix3ds/cp15.h"
#include "dqix3ds/guest_interp.h"
#include "dqix3ds/memory.h"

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
    {FIX_REFUSED, "load-store-writeback", "STR r0,[r0,#4]!", 0xE5A00004u,
     ARM_CPSR, BASE, DATA_ADDR, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u},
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

int main(void) {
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
    return pass ? 0 : 1;
}
