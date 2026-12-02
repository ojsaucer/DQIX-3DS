# Primary Arm references (CTR-027)

Updated 2026-12-02. Scope: the Arm architecture, ABI and VFP claims in
[HARDWARE_CONSTRAINTS.md](../../HARDWARE_CONSTRAINTS.md). This note records no
3DS clock, cache-size or performance measurement.

## Sources

| ID | Document | Revision / date | URL |
|---|---|---|---|
| A1 | *ARM11 MPCore Processor Technical Reference Manual* | r2p0, ARM DDI 0360F, 2008 | <https://developer.arm.com/documentation/ddi0360/f> |
| A2 | *VFP11 Vector Floating-point Coprocessor Technical Reference Manual* | r1p5, ARM DDI 0274H, 2007 | <https://developer.arm.com/documentation/ddi0274/h> |
| A3 | *Procedure Call Standard for the Arm Architecture* (AAPCS32) | Release 2026Q3, 3 November 2026 | <https://github.com/ARM-software/abi-aa/releases/tag/2026Q3> |
| A4 | *ARM Architecture Reference Manual, ARMv7-A and ARMv7-R edition* | ARM DDI 0406C, Appendix L (HTML C.d), 2011 | <https://developer.arm.com/documentation/ddi0406/c/Appendices/ARMv6-Differences> |

The AAPCS32 PDF is at
<https://github.com/ARM-software/abi-aa/releases/download/2026Q3/aapcs32.pdf>.
The Arm Developer HTML for A1/A2 is the current revision of each manual; the
document numbers and revision identifiers above come from those manuals.

## Claim mapping

| Claim used by this project | Primary source |
|---|---|
| ARM11 MPCore implements ARMv6K; the macrocell has one to four MP11 CPUs, ARM and Thumb instruction sets, L1 instruction/data caches, and VFP coprocessor support | A1 §1.1 *About the processor*; §1.6 *Configurable options*, Tables 1.3-1.4 |
| ARMv6K adds byte/halfword/doubleword load-store exclusive, Clear Exclusive (`CLREX`), `WFI`, `WFE`/`SEV`, and true no-op/yield | A1 §1.2 *Extensions to ARMv6* |
| ARMv6K is a variant of ARMv6; ARMv6T2 is the variant that adds Thumb-2 | A4 Appendix L, introduction and §L.4 *Instruction set support* |
| ARMv6K supports the ARM instruction set and a 16-bit Thumb subset (not Thumb-2) | A4 Appendix L, introduction and §L.4 |
| VFP11 implements VFPv2; VFPv2 has 32 single-precision registers usable as 16 double-precision registers | A1 §18.1 *About the programmers model*; A2 §1.1 *About the VFP11 coprocessor*, §2.1 *About the register file* |
| Hard-float AAPCS passes VFP arguments in s0-s15/d0-d7; s16-s31/d8-d15 are callee-saved; core argument registers remain r0-r3 | A3 §6.1.2.1 *VFP register usage conventions*; §7.1.2.3 *Parameter passing* |
| VFP results use consecutive VFP registers starting at s0/d0; variadic functions use the base standard | A3 §6.5 *Parameter Passing*; §7.1.2.2 *Result return*; §7.1.2.3 |
| The compiled target must not contain NEON/Advanced SIMD or Thumb-2; ARMv6K is the selected profile and `scripts/check_arm.sh` enforces the project allowlist | A4 Appendix L; A1 §1.1 (the MPCore feature list has ARMv6 SIMD DSP instructions, not an Advanced SIMD/NEON block). The scanner is the project gate, not an architecture claim. |

The Arm manuals describe the core and VFP implementations. They do **not**
establish the 3DS integration values below.

## Claims without a public primary source

These remain platform inputs. They are marked as assumptions in
`HARDWARE_CONSTRAINTS.md` and must not be cited as Arm architecture facts.

| Claim | Status |
|---|---|
| Old 3DS CPU clock is 268 MHz | 3DS SoC integration value; no public primary Arm or Nintendo source located. The Arm TRM specifies no clock rate. |
| New 3DS high-speed mode includes an L2 cache | 3DS platform feature and libctru API (`osSetSpeedupEnable`); no public primary source located. A1 Chapter 8 describes the MPCore **external L2 interface**, not an integrated L2 cache. |
| Actual 3DS core count and usable-core policy | 3DS integration/OS policy; A1 only says the macrocell is configurable for one to four MP11 CPUs. |
| 128 MiB Old / 256 MiB New FCRAM | Nintendo platform integration; no public primary source located. |
| `svcGetSystemTick` frequency and its relationship to CPU clock mode | 3DS OS interface, not an Arm architecture interface; no public primary 3DS OS manual located. The probe must measure ticks/ms rather than rely on this relationship. |

No standalone public *ARMv6K Architecture Reference Manual* was located. A1 is
the primary implementation manual for the ARM11 MPCore, and A4 Appendix L is
the primary Arm architecture description of how ARMv6K differs from ARMv7. The
pair is sufficient for the ARMv6K/Thumb-2/VFP claims above, but not for a
claim that every ARMv6K implementation has the same caches, clock or core
count.
