import contextlib
import io
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FIXTURES = Path(__file__).resolve().parent / "fixtures"
sys.path.insert(0, str(ROOT / "tools"))

import elfattr_audit  # noqa: E402


V7_ARCHIVE_ATTRIBUTES = """\
File: C:/devkitPro/devkitARM/lib/gcc/arm-none-eabi/16.1.0/libgcc.a(_sync_dmb.o)
Attribute Section: aeabi
File Attributes
  Tag_CPU_name: "7-A"
  Tag_CPU_arch: v7
  Tag_ARM_ISA_use: Yes
  Tag_THUMB_ISA_use: Thumb-2
  Tag_ABI_VFP_args: VFP registers
  Tag_DIV_use: Not allowed

File: C:/devkitPro/devkitARM/lib/gcc/arm-none-eabi/16.1.0/libgcc.a(_udivsi3.o)
Attribute Section: aeabi
File Attributes
  Tag_CPU_name: "4T"
  Tag_CPU_arch: v4T
  Tag_ARM_ISA_use: Yes
  Tag_THUMB_ISA_use: Thumb-1
"""


class AttributeParserTests(unittest.TestCase):
    def test_archive_members_are_split(self):
        members = elfattr_audit.parse_readelf_attributes(V7_ARCHIVE_ATTRIBUTES)
        self.assertEqual(len(members), 2)
        self.assertIn("_sync_dmb.o", members[0].name)
        self.assertEqual(members[0].arch, "v7")
        self.assertEqual(members[1].arch, "v4T")

    def test_single_file_without_file_heading(self):
        members = elfattr_audit.parse_readelf_attributes(
            "Attribute Section: aeabi\nFile Attributes\n"
            "  Tag_CPU_arch: v6K\n  Tag_FP_arch: VFPv2\n"
        )
        self.assertEqual(len(members), 1)
        self.assertEqual(members[0].name, "")
        self.assertEqual(members[0].arch, "v6K")

    def test_header_and_attributes_section(self):
        header = elfattr_audit.parse_readelf_header(
            "ELF Header:\n  Class: ELF32\n  Data: 2's complement, little endian\n"
            "  Type: EXEC (Executable file)\n  Machine: ARM\n"
        )
        self.assertEqual(header["class"], "ELF32")
        self.assertIn("EXEC", header["type"])
        sections = elfattr_audit.parse_readelf_sections(
            "  [ 4] .ARM.attributes ARM_ATTRIBUTES 00000000 000034 000034 00  0 0 1\n"
        )
        self.assertEqual(len(sections), 1)
        self.assertEqual(sections[0]["offset"], "0x000034")
        self.assertEqual(sections[0]["size_bytes"], "52")


class PolicyTests(unittest.TestCase):
    def test_v7_merge_is_warning_not_failure(self):
        member = elfattr_audit.parse_readelf_attributes(V7_ARCHIVE_ATTRIBUTES)[0]
        unsafe, warnings, known = elfattr_audit.evaluate_member(member, [])
        self.assertTrue(known)
        self.assertEqual(unsafe, [])
        self.assertTrue(any("known devkitARM/libgcc merge" in w for w in warnings))

    def test_actual_neon_attribute_fails(self):
        member = elfattr_audit.MemberAttributes(
            "neon.o",
            {"Tag_CPU_arch": "v7", "Tag_AdvSIMD_use": "NEON"},
        )
        unsafe, _, _ = elfattr_audit.evaluate_member(member, [])
        self.assertTrue(any("Advanced SIMD" in reason for reason in unsafe))

    def test_application_profile_is_accepted(self):
        member = elfattr_audit.MemberAttributes(
            "app.o", {"Tag_CPU_arch": "v6K", "Tag_CPU_arch_profile": "Application"}
        )
        unsafe, _, _ = elfattr_audit.evaluate_member(member, [])
        self.assertEqual(unsafe, [])

    def test_unsafe_vfp_version_fails(self):
        for fp_arch in ("VFPv3-D16", "VFPv9"):
            member = elfattr_audit.MemberAttributes(
                "fp.o", {"Tag_CPU_arch": "v6K", "Tag_FP_arch": fp_arch}
            )
            unsafe, _, _ = elfattr_audit.evaluate_member(member, [])
            self.assertTrue(any("Tag_FP_arch" in reason for reason in unsafe))

    def test_wrong_vfp_abi_fails(self):
        member = elfattr_audit.MemberAttributes(
            "abi.o", {"Tag_CPU_arch": "v6K", "Tag_ABI_VFP_args": "Base"}
        )
        unsafe, _, _ = elfattr_audit.evaluate_member(member, [])
        self.assertTrue(any("Tag_ABI_VFP_args" in reason for reason in unsafe))

    def test_allowed_divide_fails(self):
        member = elfattr_audit.MemberAttributes(
            "div.o", {"Tag_CPU_arch": "v6K", "Tag_DIV_use": "Allowed"}
        )
        unsafe, _, _ = elfattr_audit.evaluate_member(member, [])
        self.assertTrue(any("Tag_DIV_use" in reason for reason in unsafe))

    def test_forbidden_mnemonics_are_found(self):
        disassembly = """\
   0:\te92d4ff0 \tpush\t{r4, r5, r6, r7, r8, r9, sl, fp, lr}
   4:\te3000123 \tmovw\tr0, #3
   8:\tbf08       \tit\t eq
"""
        findings = elfattr_audit.scan_forbidden(disassembly)
        self.assertEqual([f["mnemonic"] for f in findings], ["movw", "it"])

    def test_clrex_is_armv6k_and_not_flagged(self):
        disassembly = "   0:\tf57ff01f \tclrex\n"
        self.assertEqual(elfattr_audit.scan_forbidden(disassembly), [])

    def test_thumb2_wide_forms_are_found(self):
        disassembly = """\
   0:\tf8d1 0000 \tldr.w\tr0, [r1]
   4:\tb530       \tpush.w\t{r4, r5, lr}
"""
        findings = elfattr_audit.scan_forbidden(disassembly)
        self.assertEqual([f["mnemonic"] for f in findings], ["ldr.w", "push.w"])
        no_raw = "   0:\tldr.w r0, [r1]\n   4:\taddcc r0, r1, r2\n"
        self.assertEqual(
            [f["mnemonic"] for f in elfattr_audit.scan_forbidden(no_raw)],
            ["ldr.w"],
        )

    def test_addw_pldw_and_neon_datatype_forms_are_found(self):
        disassembly = """\
   0:\tf241 0001 \taddw\tr0, r1, #1
   4:\tf2c1 0001 \tsubw\tr0, r1, #1
   8:\tf3d1 0f00 \tpldw\t[r1]
   c:\tf3b1 0c00 \tvdup.32\tq0, r0
  10:\tf3b1 0c00 \tvzip.8\tq0, q0
"""
        findings = elfattr_audit.scan_forbidden(disassembly)
        self.assertEqual(
            [f["mnemonic"] for f in findings],
            ["addw", "subw", "pldw", "vdup.32", "vzip.8"],
        )

    def test_missing_file_returns_2(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            with contextlib.redirect_stderr(io.StringIO()):
                result = elfattr_audit.main([str(root / "missing.elf")])
            self.assertEqual(result, 2)
            not_elf = root / "not.elf"
            not_elf.write_text("not an ELF\n")
            with contextlib.redirect_stderr(io.StringIO()):
                result = elfattr_audit.main([str(not_elf)])
            self.assertEqual(result, 2)

    def test_armv6k_allowlist_and_unknown_mnemonic(self):
        allowed = """\
   0:\te0800001 \tadd\tr0, r0, r1
   4:\te0900001 \tadds\tr0, r0, r1
   8:\t00800001 \taddeq\tr0, r0, r1
   c:\te8900003 \tldmia\tr0, {r0, r1}
  10:\te92d4010 \tpush\t{r4, lr}
  14:\te8bd8010 \tpop\t{r4, pc}
  18:\te1a00000 \tnop
  1c:\tee300a00 \tvadd.f32\ts0, s0, s0
  20:\teeb00ac0 \tvcvt.f32.s32\ts0, s0
  24:\tf57ff01f \tclrex
  28:\te7f000f0 \tudf\t#0
"""
        self.assertEqual(elfattr_audit.scan_forbidden(allowed), [])
        unknown = "   0:\tdeadbeef \tvfoo.f32\tq0, q1"
        self.assertEqual(
            [f["mnemonic"] for f in elfattr_audit.scan_forbidden(unknown)],
            ["vfoo.f32"],
        )
        undecoded = "   0:\tffff \t.inst\t0xffff"
        self.assertEqual(
            [f["mnemonic"] for f in elfattr_audit.scan_forbidden(undecoded)],
            [".inst"],
        )

    def test_vfp_q_and_high_d_registers_are_rejected(self):
        disassembly = """\
   0:\teeb00a40 \tvmov.f32\tq0, r0
   4:\tee300a00 \tvadd.f32\td16, d16, d16
   8:\ted9f0b10 \tvldr\td31, [pc, #-16]
   c:\ted2d0b20 \tvpush\t{d16-d31}
  10:\tee300a00 \tvadd.f32\td15, d15, d15
  14:\tee300a00 \tvadd.f32\td0, d0, d0\t@ d16 is only a comment
  18:\teafffffe \tbeq\td30 <__divmodbitint4+0xd30>
"""
        findings = elfattr_audit.scan_forbidden(disassembly)
        self.assertEqual(
            [f["mnemonic"] for f in findings],
            ["vmov.f32", "vadd.f32", "vldr", "vpush"],
        )

    def test_real_objdump_vfp_operand_fixture(self):
        compiled = (FIXTURES / "vfp_operand_fixture.bin").read_bytes()
        self.assertEqual(compiled[:4], b"\x7fELF")
        self.assertEqual(compiled[4:6], b"\x01\x01")  # ELF32, little-endian
        self.assertEqual(compiled[16:20], b"\x01\x00\x28\x00")  # ET_REL, EM_ARM
        disassembly = (FIXTURES / "vfp_operand_fixture.objdump.txt").read_text(
            encoding="utf-8"
        )
        self.assertIn("f2000d40", disassembly)
        self.assertIn("f2400da0", disassembly)
        findings = elfattr_audit.scan_forbidden(disassembly)
        self.assertEqual(
            [f["mnemonic"] for f in findings], ["vadd.f32", "vadd.f32"]
        )
        self.assertIn("q0, q0, q0", findings[0]["line"])
        self.assertIn("d16, d16, d16", findings[1]["line"])
        self.assertNotIn("d15", findings[0]["line"] + findings[1]["line"])
        self.assertNotIn("s0", findings[0]["line"] + findings[1]["line"])

    def test_vfp_is_not_flagged_as_neon(self):
        disassembly = """\
   0:\tee300a00 \tvadd.f32\ts0, s0, s0
   4:\tee200a00 \tvmul.f32\ts0, s0, s0
   8:\teeb00ac0 \tvcvt.f32.s32\ts0, s0
"""
        self.assertEqual(elfattr_audit.scan_forbidden(disassembly), [])

    def test_neon_vector_form_is_found(self):
        disassembly = "   0:\tf2200244 \tvadd.i32\tq0, q0, q0\n"
        findings = elfattr_audit.scan_forbidden(disassembly)
        self.assertEqual(findings[0]["mnemonic"], "vadd.i32")

    def test_format_reports_known_merge(self):
        member = elfattr_audit.parse_readelf_attributes(V7_ARCHIVE_ATTRIBUTES)[0]
        unsafe, warnings, known = elfattr_audit.evaluate_member(member, [])
        result = elfattr_audit.Audit(
            path="fixture.elf",
            readelf="readelf",
            objdump="objdump",
            header={"type": "EXEC", "machine": "ARM", "class": "ELF32"},
            attributes_sections=[],
            members=[{"name": member.name, "arch": member.arch,
                      "fp_arch": member.fp_arch, "thumb_isa": member.thumb_isa,
                      "abi_vfp_args": member.abi_vfp_args}],
            findings=[],
            unsafe=unsafe,
            warnings=warnings,
            known_merge=known,
        )
        text = elfattr_audit.format_text(result)
        self.assertIn("verdict: PASS", text)
        self.assertIn("known v7 merge accepted", text)


if __name__ == "__main__":
    unittest.main()
