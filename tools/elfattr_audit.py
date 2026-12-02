#!/usr/bin/env python3
"""Audit ARM ELF/archive attributes without treating the known v7 merge as fatal.

The project targets ARMv6K + VFPv2. devkitARM's libgcc multilib contains a
v7-tagged member (``_sync_dmb.o``); when linked, the merged ``.ARM.attributes``
can report v7/Thumb-2 even though the executable contains no ARMv7-only
instructions. This tool reports that as a warning. It exits nonzero only when
it finds genuinely unsafe attributes or instructions.

The attribute parser is deliberately text based so it can be unit-tested with
synthetic ``readelf -A`` output. The instruction scan is a default-deny
ARMv6K/VFPv2 allowlist over ``objdump -d``; any unrecognised mnemonic fails,
and Thumb-2 wide (``.w``) forms are rejected explicitly. It is a gate, not a
disassembler.

    python tools/elfattr_audit.py dist/dqix3ds.elf
    python tools/elfattr_audit.py dist/dqix3ds.elf --json
    python tools/elfattr_audit.py /path/to/libgcc.a --json
"""
from __future__ import annotations

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
from dataclasses import dataclass, field
from pathlib import Path


# ARMv6K is the target. v7 is accepted only as the known merged-attribute
# warning; v8/v8.x and architecture profiles other than A are unsafe.
_SAFE_ARCH = {"v4T", "v5T", "v5TE", "v5TEJ", "v6", "v6K", "v6KZ"}
_KNOWN_MERGE_ARCH = {"v7"}
_SAFE_FP = {"VFPv2", "VFPv2-D16"}
_KNOWN_MERGE_THUMB = {"Thumb-2"}

# Default-deny ARMv6K + VFPv2 allowlist. A mnemonic outside this set is
# unsafe; this deliberately rejects all Thumb-2/NEON and unknown extensions.
_ARM_V6K = frozenset({
    "adc", "add", "adr", "and", "asr", "b", "bic", "bkpt", "bl",
    "blx", "bx", "bxj", "cdp", "cdp2", "clrex", "clz", "cmn", "cmp",
    "cps", "cpsid", "cpsie", "eor", "ldc", "ldc2", "ldcl", "ldm",
    "ldmda", "ldmdb", "ldmea", "ldmfd", "ldmia", "ldmib", "ldr", "ldrb",
    "ldrbt", "ldrd", "ldrex", "ldrexb", "ldrexh", "ldrh", "ldrsb",
    "ldrsh", "ldrt", "lsl", "lsr", "mcr", "mcr2", "mcrr", "mcrr2",
    "mla", "mov", "mrc", "mrc2", "mrrc", "mrrc2", "mrs", "msr",
    "mul", "mvn", "nop", "orr", "pld", "pop", "push", "qadd",
    "qadd16", "qadd8", "qdadd", "qdsub", "qsub", "qsub16", "qsub8",
    "rev", "rev16", "revsh", "rfe", "ror", "rrx", "rsb", "rsc",
    "sadd16", "sadd8", "sasx", "sbc", "sel", "setend", "sev",
    "shadd16", "shadd8", "shasx", "shsax", "shsub16", "shsub8",
    "smlabb", "smlabt", "smlad", "smladx", "smlal", "smlalbb",
    "smlalbt", "smlald", "smlaldx", "smlaltb", "smlaltt", "smlatb",
    "smlatt", "smlawb", "smlawt", "smlsd", "smlsdx", "smlsld",
    "smlsldx", "smmla", "smmls", "smmul", "smmulr", "smulbb",
    "smulbt", "smultb", "smultt", "smulwb", "smulwt", "smuad",
    "smuadx", "smull", "smusd", "smusdx", "srs", "ssat", "ssat16",
    "ssax", "ssub16", "ssub8", "stc", "stc2", "stcl", "stm", "stmda",
    "stmdb", "stmea", "stmfd", "stmia", "stmib", "str", "strb",
    "strbt", "strd", "strex", "strexb", "strexh", "strh", "strt",
    "sub", "svc", "swi", "swp", "swpb", "sxtab", "sxtab16",
    "sxtah", "sxtb", "sxtb16", "sxth", "teq", "tst", "udf", "uadd16",
    "uadd8", "uasx", "uhadd16", "uhadd8", "uhsub16", "uhsub8",
    "umlal", "umull", "uqadd16", "uqadd8", "uqsub16", "uqsub8",
    "usad8", "usada8", "usat", "usat16", "usax", "usub16", "usub8",
    "uxtab", "uxtab16", "uxtah", "uxtb", "uxtb16", "uxth", "wfe",
    "wfi", "yield",
})
_VFP_V2 = frozenset({
    "fldmdbx", "fldmiax", "fldmx", "fstmdbx", "fstmiax", "fstmx",
    "vabs", "vadd", "vcmp", "vcmpe", "vcvt", "vcvtr", "vdiv",
    "vldm", "vldmdb", "vldmia", "vldr", "vmla", "vmls", "vmov",
    "vmrs", "vmsr", "vmul", "vneg", "vnmla", "vnmls", "vnmul",
    "vpop", "vpush", "vsqrt", "vsub", "vstm", "vstmdb", "vstmia",
    "vstr",
})
_CONDITION_CODES = (
    "eq", "ne", "cs", "hs", "cc", "lo", "mi", "pl", "vs", "vc",
    "hi", "ls", "ge", "lt", "gt", "le", "al",
)
_DATA_DIRECTIVES = frozenset({
    ".word", ".byte", ".short", ".long", ".ascii", ".asciz",
    ".string", ".fill", ".space", ".zero",
})
_UNSAFE_VFP_REGISTER = re.compile(
    r"\b(?:q(?:[0-9]|1[0-5])|d(?:1[6-9]|2[0-9]|3[01]))\b",
    re.IGNORECASE,
)


def _strip_condition(mnemonic: str) -> str | None:
    for condition in _CONDITION_CODES:
        if mnemonic.endswith(condition) and len(mnemonic) > len(condition):
            return mnemonic[:-len(condition)]
    return None


def _arm_v6k_mnemonic(mnemonic: str) -> bool:
    """Accept ARM/Thumb-1 base forms plus optional condition/S suffixes."""
    if mnemonic in _ARM_V6K:
        return True
    if mnemonic.endswith("s") and mnemonic[:-1] in _ARM_V6K:
        return True
    stem = _strip_condition(mnemonic)
    if stem is None:
        return False
    if stem in _ARM_V6K:
        return True
    return stem.endswith("s") and stem[:-1] in _ARM_V6K


def _vfp_v2_mnemonic(mnemonic: str) -> bool:
    """Accept VFPv2 base forms and f32/f64 conversions, never NEON."""
    head, dot, tail = mnemonic.partition(".")
    if head not in _VFP_V2:
        stem = _strip_condition(head)
        if stem is None or stem not in _VFP_V2:
            return False
    if not dot:
        return True
    return any(part in {"f32", "f64"} for part in tail.split("."))


@dataclass
class MemberAttributes:
    name: str
    attrs: dict[str, str] = field(default_factory=dict)

    @property
    def arch(self) -> str | None:
        return self.attrs.get("Tag_CPU_arch")

    @property
    def fp_arch(self) -> str | None:
        return self.attrs.get("Tag_FP_arch")

    @property
    def thumb_isa(self) -> str | None:
        return self.attrs.get("Tag_THUMB_ISA_use")

    @property
    def abi_vfp_args(self) -> str | None:
        return self.attrs.get("Tag_ABI_VFP_args")

    @property
    def advsimd(self) -> str | None:
        return (self.attrs.get("Tag_AdvSIMD_use")
                or self.attrs.get("Tag_Advanced_SIMD_arch"))


def _clean_value(value: str) -> str:
    return value.strip().strip('"').strip()


def parse_readelf_attributes(text: str) -> list[MemberAttributes]:
    """Parse ``readelf -A`` output for an ELF or every archive member."""
    members: list[MemberAttributes] = []
    current: MemberAttributes | None = None
    for raw in text.splitlines():
        line = raw.rstrip()
        file_match = re.match(r"^File:\s*(.+?)\s*$", line)
        if file_match:
            current = MemberAttributes(file_match.group(1))
            members.append(current)
            continue
        if current is None:
            current = MemberAttributes("")
            members.append(current)
        tag_match = re.match(r"^\s*Tag_([A-Za-z0-9_]+):\s*(.*?)\s*$", line)
        if not tag_match:
            continue
        current.attrs["Tag_" + tag_match.group(1)] = _clean_value(tag_match.group(2))
    if not members:
        members.append(MemberAttributes(""))
    return members


def parse_readelf_header(text: str) -> dict[str, str]:
    """Parse the first ELF header (and every archive member heading)."""
    header: dict[str, str] = {}
    for line in text.splitlines():
        for key, pattern in (
            ("class", r"Class:\s*(\S+)"),
            ("data", r"Data:\s*(.+?)\s*$"),
            ("type", r"Type:\s*(.+?)\s*$"),
            ("machine", r"Machine:\s*(.+?)\s*$"),
        ):
            match = re.search(pattern, line)
            if match and key not in header:
                header[key] = match.group(1).strip()
    return header


def parse_readelf_sections(text: str) -> list[dict[str, str]]:
    """Return `.ARM.attributes` section offsets/sizes when readelf shows them."""
    sections: list[dict[str, str]] = []
    pattern = re.compile(
        r"^\s*\[\s*\d+\]\s+(\S+)\s+(\S+)\s+"
        r"([0-9a-fA-F]+)\s+([0-9a-fA-F]+)\s+([0-9a-fA-F]+)"
    )
    for line in text.splitlines():
        match = pattern.match(line)
        if not match:
            continue
        name, kind, address, offset, size = match.groups()
        if name == ".ARM.attributes":
            sections.append({
                "name": name,
                "type": kind,
                "address": "0x" + address,
                "offset": "0x" + offset,
                "size": "0x" + size,
                "size_bytes": str(int(size, 16)),
            })
    return sections


def _looks_like_instruction_bytes(field: str) -> bool:
    parts = field.split()
    return bool(parts) and all(
        re.fullmatch(r"[0-9a-fA-F]{4}|[0-9a-fA-F]{8}", part) is not None
        for part in parts
    )


def _strip_comment(text: str) -> str:
    return text.split("@", 1)[0].split(";", 1)[0].strip()


def _objdump_parts(raw: str) -> tuple[str, str] | None:
    """Return (mnemonic, operands) from objdump lines with or without bytes."""
    line = raw.strip()
    match = re.match(r"^[0-9a-fA-F]+:\s*(.*)$", line)
    if not match:
        return None
    fields = [part for part in match.group(1).split("\t") if part.strip()]
    if not fields:
        return None
    if _looks_like_instruction_bytes(fields[0]):
        if len(fields) < 2:
            return None
        token = fields[1].strip().split()[0]
        operands = " ".join(fields[2:])
    else:
        first = fields[0].strip()
        token = first.split()[0]
        if token.startswith(".") or token[0].isalpha():
            operands = " ".join([first[len(token):].strip(), *fields[1:]]).strip()
        else:
            token_match = re.match(
                r"^(?:[0-9a-fA-F]{4,8}\s+){1,2}([A-Za-z][A-Za-z0-9_.]*)\s*(.*)$",
                first,
            )
            if not token_match:
                return None
            token, operands = token_match.groups()
            operands = " ".join([operands, *fields[1:]]).strip()
    return token.lower(), _strip_comment(operands)


def _unsafe_vfp_register(operands: str) -> bool:
    # Symbol names can look like d16-d31; only operands outside <...> count.
    operands = re.sub(r"<[^>]*>", "", operands)
    return bool(_UNSAFE_VFP_REGISTER.search(operands))


def scan_forbidden(disassembly: str) -> list[dict[str, str]]:
    """Find instructions outside the ARMv6K/VFPv2 allowlist."""
    findings: list[dict[str, str]] = []
    for raw in disassembly.splitlines():
        parts = _objdump_parts(raw)
        if not parts:
            continue
        mnemonic, operands = parts
        if mnemonic in _DATA_DIRECTIVES:
            continue
        # `.w` is Thumb-2 wide even when the base mnemonic has an ARMv6K
        # narrow form; reject it before allowlist normalization.
        if mnemonic.endswith(".w"):
            findings.append({"mnemonic": mnemonic, "line": raw.strip()})
            continue
        if mnemonic.endswith(".n"):
            mnemonic = mnemonic[:-2]
        is_vfp = _vfp_v2_mnemonic(mnemonic)
        if not (_arm_v6k_mnemonic(mnemonic) or is_vfp):
            findings.append({"mnemonic": mnemonic, "line": raw.strip()})
            continue
        if is_vfp and _unsafe_vfp_register(operands):
            findings.append({"mnemonic": mnemonic, "line": raw.strip()})
    return findings


def evaluate_member(member: MemberAttributes,
                    findings: list[dict[str, str]] | None = None
                    ) -> tuple[list[str], list[str], bool]:
    """Return (unsafe_reasons, warnings, known_v7_merge) for one member."""
    findings = findings or []
    unsafe: list[str] = []
    warnings: list[str] = []
    known_merge = False

    arch = member.arch
    if arch in _KNOWN_MERGE_ARCH:
        known_merge = True
        warnings.append(
            f"{arch} attribute is the known devkitARM/libgcc merge; "
            "instruction scan decides safety"
        )
    elif arch and arch not in _SAFE_ARCH:
        unsafe.append(f"unsafe Tag_CPU_arch: {arch}")

    profile = member.attrs.get("Tag_CPU_arch_profile")
    if profile and profile not in {"A", "Application"}:
        unsafe.append(f"unsafe Tag_CPU_arch_profile: {profile}")

    fp_arch = member.fp_arch
    if fp_arch and fp_arch not in _SAFE_FP:
        # Unknown FP architectures are fail-closed, not warnings.
        unsafe.append(f"unsafe Tag_FP_arch: {fp_arch}")

    if member.thumb_isa in _KNOWN_MERGE_THUMB:
        warnings.append("Thumb-2 attribute is the known merged warning")
    elif member.thumb_isa and member.thumb_isa not in {"Thumb-1", "No"}:
        unsafe.append(f"unsafe Tag_THUMB_ISA_use: {member.thumb_isa}")

    advsimd = member.advsimd
    if advsimd and advsimd.lower() not in {"none", "no", "0"}:
        unsafe.append(f"unsafe Advanced SIMD/NEON attribute: {advsimd}")

    abi_vfp = member.abi_vfp_args
    if abi_vfp and abi_vfp.lower() not in {"vfp registers", "vfp"}:
        unsafe.append(f"unsafe Tag_ABI_VFP_args: {abi_vfp}")

    div_use = member.attrs.get("Tag_DIV_use")
    if div_use and div_use.lower() not in {"no", "none", "not allowed"}:
        unsafe.append(f"unsafe Tag_DIV_use: {div_use}")

    for finding in findings:
        unsafe.append(
            f"unsafe instruction {finding['mnemonic']}: {finding['line']}"
        )
    return unsafe, warnings, known_merge


def find_tool(name: str, explicit: str | None = None) -> str | None:
    """Locate readelf/objdump without requiring a particular shell PATH."""
    if explicit:
        return explicit
    env_name = {"arm-none-eabi-readelf": "ARM_READELF",
                "arm-none-eabi-objdump": "ARM_OBJDUMP"}[name]
    for key in (env_name, name.upper().replace("-", "_")):
        value = os.environ.get(key)
        if value:
            return value
    devkitarm = os.environ.get("DEVKITARM")
    devkitpro = os.environ.get("DEVKITPRO")
    candidates: list[Path] = []
    if devkitarm:
        candidates.append(Path(devkitarm) / "bin" / name)
    if devkitpro:
        candidates.extend([
            Path(devkitpro) / "devkitARM" / "bin" / name,
            Path(devkitpro) / "tools" / "bin" / name,
        ])
    candidates.extend([
        Path("C:/devkitPro/devkitARM/bin") / name,
        Path("/opt/devkitpro/devkitARM/bin") / name,
    ])
    for candidate in candidates:
        for suffix in ("", ".exe"):
            probe = candidate if not suffix else candidate.with_name(candidate.name + suffix)
            if probe.is_file():
                return str(probe)
    return shutil.which(name)


def _run(command: list[str]) -> tuple[int, str]:
    proc = subprocess.run(command, capture_output=True, text=True,
                          encoding="utf-8", errors="replace", check=False)
    return proc.returncode, proc.stdout + proc.stderr


@dataclass
class Audit:
    path: str
    readelf: str
    objdump: str
    header: dict[str, str]
    attributes_sections: list[dict[str, str]]
    members: list[dict]
    findings: list[dict[str, str]]
    unsafe: list[str]
    warnings: list[str]
    known_merge: bool

    @property
    def verdict(self) -> str:
        return "fail" if self.unsafe else "pass"

    def as_dict(self) -> dict:
        return {
            "path": self.path,
            "readelf": self.readelf,
            "objdump": self.objdump,
            "header": self.header,
            "attributes_sections": self.attributes_sections,
            "members": self.members,
            "instructions": {
                "checked": True,
                "findings": self.findings,
                "count": len(self.findings),
            },
            "known_v7_merge": self.known_merge,
            "unsafe": self.unsafe,
            "warnings": self.warnings,
            "verdict": self.verdict,
        }


def audit(path: str | Path, *, readelf: str | None = None,
          objdump: str | None = None) -> Audit:
    target = Path(path)
    if not target.is_file():
        raise FileNotFoundError(f"ELF/archive not found: {target}")
    readelf_tool = find_tool("arm-none-eabi-readelf", readelf)
    objdump_tool = find_tool("arm-none-eabi-objdump", objdump)
    if not readelf_tool:
        raise RuntimeError("arm-none-eabi-readelf not found; pass --readelf")
    if not objdump_tool:
        raise RuntimeError("arm-none-eabi-objdump not found; pass --objdump")

    attr_rc, attr_text = _run([readelf_tool, "-A", str(target)])
    hdr_rc, hdr_text = _run([readelf_tool, "-h", str(target)])
    sec_rc, sec_text = _run([readelf_tool, "-S", str(target)])
    dis_rc, dis_text = _run([objdump_tool, "-d", str(target)])
    for rc, _text, label in (
        (attr_rc, attr_text, "readelf -A"),
        (hdr_rc, hdr_text, "readelf -h"),
        (sec_rc, sec_text, "readelf -S"),
        (dis_rc, dis_text, "objdump -d"),
    ):
        if rc != 0:
            raise RuntimeError(f"{label} failed for {target} (exit {rc})")

    header = parse_readelf_header(hdr_text)
    if header.get("class") != "ELF32":
        raise RuntimeError(f"not an ELF32 file: {target}")
    if "ARM" not in header.get("machine", "").upper():
        raise RuntimeError(f"not an ARM ELF: {target}")
    elf_type = header.get("type", "").split()
    if not elf_type or elf_type[0] not in {"EXEC", "REL", "DYN"}:
        raise RuntimeError(f"unsupported ELF type: {target}")

    members = parse_readelf_attributes(attr_text)
    findings = scan_forbidden(dis_text)
    member_reports = []
    unsafe: list[str] = []
    warnings: list[str] = []
    known_merge = False
    for member in members:
        # Findings are archive-wide; attach them once below, not to every
        # member (libgcc.a has ~1,700 members).
        member_unsafe, member_warnings, member_merge = evaluate_member(member, [])
        if member_merge:
            known_merge = True
        if member_unsafe:
            unsafe.extend(f"{member.name or '<file>'}: {reason}" for reason in member_unsafe)
        if member_warnings:
            warnings.extend(f"{member.name or '<file>'}: {warning}" for warning in member_warnings)
        member_reports.append({
            "name": member.name,
            "attributes": member.attrs,
            "arch": member.arch,
            "fp_arch": member.fp_arch,
            "thumb_isa": member.thumb_isa,
            "abi_vfp_args": member.abi_vfp_args,
            "unsafe": member_unsafe,
            "warnings": member_warnings,
        })
    if not members or not any(member.attrs for member in members):
        warnings.append("no .ARM.attributes tags found")
    if findings:
        unsafe.extend(
            f"instruction {finding['mnemonic']}: {finding['line']}"
            for finding in findings
        )

    return Audit(
        path=str(target),
        readelf=readelf_tool,
        objdump=objdump_tool,
        header=header,
        attributes_sections=parse_readelf_sections(sec_text),
        members=member_reports,
        findings=findings,
        unsafe=unsafe,
        warnings=warnings,
        known_merge=known_merge,
    )


def format_text(result: Audit) -> str:
    lines = [
        f"ELF/archive: {result.path}",
        f"type: {result.header.get('type', 'unknown')}  "
        f"machine: {result.header.get('machine', 'unknown')}  "
        f"class: {result.header.get('class', 'unknown')}",
    ]
    if result.attributes_sections:
        for section in result.attributes_sections:
            lines.append(
                f"attributes section: {section['name']} offset {section['offset']} "
                f"size {section['size']} ({section['size_bytes']} bytes)"
            )
    else:
        lines.append("attributes section: not reported by readelf -S")
    for member in result.members:
        name = member["name"] or "<file>"
        lines.append(f"member: {name}")
        lines.append(f"  Tag_CPU_arch: {member['arch'] or 'absent'}")
        lines.append(f"  Tag_FP_arch: {member['fp_arch'] or 'absent'}")
        lines.append(f"  Tag_THUMB_ISA_use: {member['thumb_isa'] or 'absent'}")
        lines.append(f"  Tag_ABI_VFP_args: {member['abi_vfp_args'] or 'absent'}")
    lines.append(
        f"instruction scan: {len(result.findings)} finding(s)"
    )
    for finding in result.findings:
        lines.append(f"  {finding['mnemonic']}: {finding['line']}")
    for warning in result.warnings:
        lines.append(f"warning: {warning}")
    for reason in result.unsafe:
        lines.append(f"UNSAFE: {reason}")
    lines.append(
        f"verdict: {result.verdict.upper()}"
        + (" (known v7 merge accepted)" if result.known_merge and not result.unsafe else "")
    )
    return "\n".join(lines)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("path", help="ELF32 ARM file or archive")
    parser.add_argument("--json", action="store_true", help="machine-readable report")
    parser.add_argument("--readelf", help="path to arm-none-eabi-readelf")
    parser.add_argument("--objdump", help="path to arm-none-eabi-objdump")
    args = parser.parse_args(argv)
    try:
        result = audit(args.path, readelf=args.readelf, objdump=args.objdump)
    except FileNotFoundError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2
    except RuntimeError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2
    if args.json:
        print(json.dumps(result.as_dict(), indent=2, sort_keys=True))
    else:
        print(format_text(result))
    return 1 if result.unsafe else 0


if __name__ == "__main__":
    raise SystemExit(main())
