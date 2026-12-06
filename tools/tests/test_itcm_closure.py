"""The ITCM at 0x01FF8000 is an inter-image program.

The ITCM image is not reachable from its own first byte: the ARM9 reset-path
closure enters it at six distinct symbol starts, and a walk seeded with only
one of them stays at one function. The other 30 of the ITCM bank's 38
functions are reached through `VRAMStagingManager` objects whose vtables are
installed at runtime. Seeded from the six ARM9 entries alone the static ITCM
closure is 8 functions / 70 instructions; with the ITCM's own first function
(`0x01FF8000`, the copy stub) as the entry too, the CLI's
`--entry 0x01FF8000 --roots ...` / `walk(..., roots=...)`, it is 9 / 94.
These figures are pinned from the real USA dump; skip the tests when the
extracted images are not present.
"""

import json
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
sys.path.insert(0, str(ROOT / "tools" / "ctr016"))

import dqixboot  # noqa: E402
import reach_closure  # noqa: E402

ARM9_IMAGE = ROOT / "build" / "tmp" / "extract-usa" / "arm9" / "arm9.bin"
ARM9_SYMBOLS = (ROOT / "references" / "dqix-decomp" / "config" / "usa"
                / "arm9" / "symbols.txt")
ITCM_IMAGE = (ROOT / "build" / "tmp" / "extract-usa" / "arm9"
              / "itcm.bin")
ITCM_SYMBOLS = (ROOT / "references" / "dqix-decomp" / "config" / "usa"
                / "arm9" / "itcm" / "symbols.txt")
ITCM_BANK = ROOT / "tools" / "ctr016" / "itcm_reset_seeds.json"
ARM9_BASE = 0x02000000
ARM9_ENTRY = 0x02000800
ARM9_CONSTRUCTORS = 0x020EEB18
ITCM_BASE = 0x01FF8000
ITCM_SIZE = 5_952


def missing() -> list[Path]:
    return [path for path in (ARM9_IMAGE, ARM9_SYMBOLS, ITCM_IMAGE,
                              ITCM_SYMBOLS, ITCM_BANK) if not path.is_file()]


def arm9_transfers() -> set[int]:
    """The ITCM addresses the ARM9 reset-path closure transfers into.

    A `b`/`bl` target and a `bx`/`ldr`-resolved value inside the ITCM span
    are separate images' addresses: the ARM9 never decodes them, so they are
    the ITCM's roots, not its bodies.
    """

    image = ARM9_IMAGE.read_bytes()
    text = ARM9_SYMBOLS.read_text(encoding="utf-8")
    constructors = tuple(reach_closure.parse_constructor_table(
        image, ARM9_BASE, ARM9_CONSTRUCTORS))
    closure = reach_closure.walk(image, ARM9_BASE, ARM9_ENTRY, 12,
                                 constructors,
                                 reach_closure.parse_extents(text), True)
    low, high = ITCM_BASE, ITCM_BASE + ITCM_SIZE
    found: set[int] = set()

    def itcm(addr: int | None) -> bool:
        return addr is not None and low <= addr < high

    for start in closure["bodies"]:
        body = dqixboot.scan_body(image, ARM9_BASE, start, 8192)
        for terminal in body["terminals"]:
            if itcm(terminal.get("value")):
                found.add(terminal["value"])
        registers: dict[int, int] = {}
        for addr in body["addrs"]:
            word = int.from_bytes(image[addr - ARM9_BASE:addr - ARM9_BASE + 4],
                                  "little")
            insn = dqixboot.decode(word, addr, image, ARM9_BASE)
            if insn["literal"] is not None:
                registers[insn["rd"]] = insn["literal"][1]
                continue
            if insn["kind"] in ("b", "bl", "bcc") and itcm(insn["target"]):
                found.add(insn["target"])
            if insn["kind"] == "blx" and itcm(registers.get(insn["reg"])):
                found.add(registers[insn["reg"]])
    return found


def itcm_closure(roots: set[int]) -> dict:
    image = ITCM_IMAGE.read_bytes()
    text = ITCM_SYMBOLS.read_text(encoding="utf-8")
    ordered = tuple(sorted(roots))
    return reach_closure.walk(image, ITCM_BASE, ITCM_BASE, 12, (),
                             reach_closure.parse_extents(text), True,
                             roots=ordered)


@unittest.skipUnless(not missing(), "extracted images are not present")
class ItcmClosureTests(unittest.TestCase):
    def test_the_arm9_enters_the_itcm_at_six_symbol_starts(self):
        roots = arm9_transfers()
        self.assertEqual(roots, {0x01FF85B8, 0x01FF860C, 0x01FF8810,
                                 0x01FF8F00, 0x01FF96FC, 0x01FF9718})
        starts = set(reach_closure.parse_extents(
            ITCM_SYMBOLS.read_text(encoding="utf-8")))
        self.assertTrue(roots <= starts)

    def test_the_seeded_closure_covers_nine_of_the_thirty_eight(self):
        result = itcm_closure(arm9_transfers())
        self.assertEqual((len(result["bodies"]), result["insns"]), (9, 94))
        self.assertEqual(max(body["depth"] for body in
                             result["bodies"].values()), 1)
        self.assertEqual(result["pointers"], 0)
        bank = json.loads(ITCM_BANK.read_text(encoding="utf-8"))["functions"]
        self.assertEqual(len(bank), 38)
        inside = [function for function in bank
                  if function["addr"] in result["bodies"]]
        self.assertEqual(len(inside), 9)

    def test_one_entry_is_not_a_closure(self):
        # The ITCM's first byte is a function (`func_01ff8000`, 104 B), but a
        # walk from it stops at its `bx` and stays at one body.
        image = ITCM_IMAGE.read_bytes()
        extent = reach_closure.parse_extents(
            ITCM_SYMBOLS.read_text(encoding="utf-8"))
        result = reach_closure.walk(image, ITCM_BASE, ITCM_BASE, 12, (),
                                    extent, True)
        self.assertEqual(len(result["bodies"]), 1)
        self.assertEqual(result["insns"], 24)
        self.assertEqual(result["indirect"], 1)


if __name__ == "__main__":
    unittest.main()
