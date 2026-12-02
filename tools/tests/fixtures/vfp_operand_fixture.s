.syntax unified
.arm
.text
.global vfp_operand_fixture
.type vfp_operand_fixture, %function
vfp_operand_fixture:
    vadd.f32 q0, q0, q0
    vadd.f32 d16, d16, d16
    vadd.f32 d15, d15, d15
    vadd.f32 s0, s0, s0
    bx lr
