/* CTR-284: Thumb decode in the interpreter, exercised through the ARM7 core. */
#include "harness.h"

#include <string.h>

#include "dqix3ds/arm7.h"

/* CTR-290: 0x02380000 is main RAM; the ARM7 private 64 KiB is 0x03800000. */
static uint8_t g_main_ram[0x400000];
static void attach_main(dq_arm7 *a7) {
    CHECK(dq_arm7_attach_main_ram(a7, g_main_ram, sizeof g_main_ram));
}
#include "dqix3ds/guest_thumb.h"

static void enter_thumb(dq_arm7 *a7, uint32_t pc) {
    a7->cpu.cpsr |= DQ_CPSR_T_BIT;
    a7->cpu.r[15] = pc;
    a7->cpu.r[13] = pc + 0x200u;
}

static void put_half(dq_arm7 *a7, uint32_t addr, uint16_t insn) {
    CHECK(dq_bus_write16(&a7->bus, addr, insn));
}

TEST_CASE(test_thumb_alu_and_flags) {
    static dq_arm7 a7;
    CHECK(dq_arm7_init(&a7, NULL, 0u, DQ_ARM7_ENTRY));
    attach_main(&a7);
enter_thumb(&a7, DQ_ARM7_RAM_ALIAS);
    put_half(&a7, DQ_ARM7_RAM_ALIAS + 0x0u, 0x2009u); /* mov r0,#9 */
    put_half(&a7, DQ_ARM7_RAM_ALIAS + 0x2u, 0x2104u); /* mov r1,#4 */
    put_half(&a7, DQ_ARM7_RAM_ALIAS + 0x4u, 0x1840u); /* add r0,r0,r1 */
    put_half(&a7, DQ_ARM7_RAM_ALIAS + 0x6u, 0x0040u); /* lsl r0,r0,#1 */
    put_half(&a7, DQ_ARM7_RAM_ALIAS + 0x8u, 0x2800u); /* cmp r0,#0 */
    for (unsigned i = 0u; i < 5u; ++i) {
        CHECK(dq_interp_step(&a7.interp) == DQ_INTERP_OK);
    }
    CHECK(a7.cpu.r[0] == 26u);
    CHECK((a7.cpu.cpsr & DQ_CPSR_Z_BIT) == 0u); /* 26 is not zero */
    CHECK((a7.cpu.cpsr & DQ_CPSR_T_BIT) != 0u);
    CHECK(a7.cpu.r[15] == DQ_ARM7_RAM_ALIAS + 0xAu);
}

TEST_CASE(test_thumb_memory_push_pop) {
    static dq_arm7 a7;
    CHECK(dq_arm7_init(&a7, NULL, 0u, DQ_ARM7_ENTRY));
    attach_main(&a7);
enter_thumb(&a7, DQ_ARM7_RAM_ALIAS);
    put_half(&a7, DQ_ARM7_RAM_ALIAS + 0x0u, 0x201Au); /* mov r0,#26 */
    put_half(&a7, DQ_ARM7_RAM_ALIAS + 0x2u, 0x6008u); /* str r0,[r1] */
    put_half(&a7, DQ_ARM7_RAM_ALIAS + 0x4u, 0x680Bu); /* ldr r3,[r1] */
    put_half(&a7, DQ_ARM7_RAM_ALIAS + 0x6u, 0xB408u); /* push {r3} */
    put_half(&a7, DQ_ARM7_RAM_ALIAS + 0x8u, 0xBC10u); /* pop {r4} */
    put_half(&a7, DQ_ARM7_RAM_ALIAS + 0xAu, 0x2C1Au); /* cmp r4,#26 */
    a7.cpu.r[1] = DQ_ARM7_RAM_ALIAS + 0x100u;
    for (unsigned i = 0u; i < 6u; ++i) {
        CHECK(dq_interp_step(&a7.interp) == DQ_INTERP_OK);
    }
    uint32_t stored = 0u;
    CHECK(dq_bus_read32(&a7.bus, DQ_ARM7_RAM_ALIAS + 0x100u, &stored));
    CHECK(stored == 26u);
    CHECK(a7.cpu.r[3] == 26u);
    CHECK(a7.cpu.r[4] == 26u);
    CHECK((a7.cpu.cpsr & DQ_CPSR_Z_BIT) != 0u);
    CHECK(a7.cpu.r[13] == DQ_ARM7_RAM_ALIAS + 0x200u); /* SP restored */
}

TEST_CASE(test_thumb_branches_and_bl) {
    static dq_arm7 a7;
    CHECK(dq_arm7_init(&a7, NULL, 0u, DQ_ARM7_ENTRY));
    attach_main(&a7);
enter_thumb(&a7, DQ_ARM7_RAM_ALIAS);
    put_half(&a7, DQ_ARM7_RAM_ALIAS + 0x0u, 0x2031u); /* mov r0,#0x31 */
    put_half(&a7, DQ_ARM7_RAM_ALIAS + 0x2u, 0x3332u); /* add r3,#0x32 */
    put_half(&a7, DQ_ARM7_RAM_ALIAS + 0x4u, 0xD001u); /* beq +2 (not taken) */
    put_half(&a7, DQ_ARM7_RAM_ALIAS + 0x6u, 0x2501u); /* mov r5,#1 */
    put_half(&a7, DQ_ARM7_RAM_ALIAS + 0x8u, 0xE000u); /* b +0 -> 0xC */
    put_half(&a7, DQ_ARM7_RAM_ALIAS + 0xAu, 0x2502u); /* mov r5,#2 (skipped) */
    put_half(&a7, DQ_ARM7_RAM_ALIAS + 0xCu, 0xE7FEu); /* b . */
    for (unsigned i = 0u; i < 5u; ++i) {
        CHECK(dq_interp_step(&a7.interp) == DQ_INTERP_OK);
    }
    CHECK(a7.cpu.r[5] == 1u);
    CHECK(a7.cpu.r[15] == DQ_ARM7_RAM_ALIAS + 0xCu);

    /* BL: high half at 0xE, low half at 0x10, target 0x10 (offset 0). */
    static dq_arm7 b7;
    CHECK(dq_arm7_init(&b7, NULL, 0u, DQ_ARM7_ENTRY));
    attach_main(&b7);
enter_thumb(&b7, DQ_ARM7_RAM_ALIAS);
    put_half(&b7, DQ_ARM7_RAM_ALIAS + 0x0u, 0xF000u);
    put_half(&b7, DQ_ARM7_RAM_ALIAS + 0x2u, 0xF800u); /* BL to 0x4 */
    put_half(&b7, DQ_ARM7_RAM_ALIAS + 0x4u, 0x2207u); /* mov r2,#7 */
    CHECK(dq_interp_step(&b7.interp) == DQ_INTERP_OK);
    CHECK(dq_interp_step(&b7.interp) == DQ_INTERP_OK);
    CHECK(b7.cpu.r[15] == DQ_ARM7_RAM_ALIAS + 0x4u);
    CHECK((b7.cpu.r[14] & 1u) != 0u);
    CHECK(dq_interp_step(&b7.interp) == DQ_INTERP_OK);
    CHECK(b7.cpu.r[2] == 7u);
}

TEST_CASE(test_thumb_bx_and_swi_refusal) {
    static dq_arm7 a7;
    CHECK(dq_arm7_init(&a7, NULL, 0u, DQ_ARM7_ENTRY));
    attach_main(&a7);
enter_thumb(&a7, DQ_ARM7_RAM_ALIAS);
    /* mov r2,#9 ; bx r2 with bit 0 set: back to ARM state at 0x8. */
    put_half(&a7, DQ_ARM7_RAM_ALIAS + 0x0u, 0x4710u); /* bx r2 */
    a7.cpu.r[2] = DQ_ARM7_RAM_ALIAS + 0x8u; /* bit 0 clear: back to ARM */
    CHECK(dq_interp_step(&a7.interp) == DQ_INTERP_OK);
    CHECK((a7.cpu.cpsr & DQ_CPSR_T_BIT) == 0u);
    CHECK(a7.cpu.r[15] == DQ_ARM7_RAM_ALIAS + 0x8u);

    /* SWI is refused by name and carries its number. */
    static dq_arm7 s7;
    CHECK(dq_arm7_init(&s7, NULL, 0u, DQ_ARM7_ENTRY));
    attach_main(&s7);
enter_thumb(&s7, DQ_ARM7_RAM_ALIAS);
    put_half(&s7, DQ_ARM7_RAM_ALIAS + 0x0u, 0xDF42u);
    CHECK(dq_interp_step(&s7.interp) == DQ_INTERP_FAULT_UNIMPLEMENTED);
    CHECK(s7.interp.fault_addr == 0x42u);
    CHECK(strcmp(s7.interp.detail, "swi") == 0);
    CHECK(s7.cpu.r[15] == DQ_ARM7_RAM_ALIAS); /* nothing moved */
}

void test_thumb_all(void) {
    test_thumb_alu_and_flags();
    test_thumb_memory_push_pop();
    test_thumb_branches_and_bl();
    test_thumb_bx_and_swi_refusal();
}
