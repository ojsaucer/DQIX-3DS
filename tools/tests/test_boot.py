"""Synthetic tests for the ARM9 entry/reset-path tool.

All fixtures are hand-built instruction words in a temporary directory; no
extracted game data is used or committed. A handful of cases reuse instruction
encodings observed at the real entry so the decoder stays anchored to ground
truth.
"""
from __future__ import annotations

import contextlib
import io
import json
import struct
import sys
import tempfile
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1]
ROOT = TOOLS.parent
sys.path.insert(0, str(TOOLS))
sys.path.insert(0, str(ROOT / "tools" / "ctr016"))

import dqixboot  # noqa: E402
import reach_closure  # noqa: E402

BASE = 0x02000000

# Encodings taken from the real USA entry (0x02000800 onward).
MOV_IP_4000000 = 0xE3A0C301
STR_IP_IP_208 = 0xE58CC208
LDRH_R0_IP_6 = 0xE1DC00B6
MOV_SP_R0 = 0xE1A0D000
PUSH_REGS = 0xE92D4FF8
POP_R4_PC = 0xE8BD8010
BX_LR = 0xE12FFF1E
BX_R1 = 0xE12FFF11
SVC_123456 = 0xEF123456
MCR_C7_C10_4 = 0xEE070F9A
CMP_R0_0 = 0xE3500000


def branch(addr: int, target: int, link: bool = False, cond: int = 0xE) -> int:
    offset = (target - (addr + 8)) >> 2
    return (cond << 28) | (0b101 << 25) | ((1 if link else 0) << 24) | (offset & 0xFFFFFF)


def build(words: dict[int, int], size: int | None = None) -> bytes:
    end = max(words) + 4
    total = size if size is not None else end - BASE
    buf = bytearray(total)
    for addr, word in words.items():
        struct.pack_into("<I", buf, addr - BASE, word)
    return bytes(buf)


def rom(entry: int = 0x02000800, load: int = BASE, size: int = 0x1000) -> bytes:
    buf = bytearray(0x1400)
    buf[0:8] = b"DQ9TEST\x00"
    buf[0x0C:0x10] = b"YDQE"
    buf[0x12] = 0x02
    struct.pack_into("<IIII", buf, 0x20, 0x200, entry, load, size)
    struct.pack_into("<IIII", buf, 0x30, 0x1200, 0x02380000, 0x02380000, 0x10)
    struct.pack_into("<I", buf, 0x6C, 0x1400)
    struct.pack_into("<I", buf, 0x70, 0x200)
    return bytes(buf)


class BootToolTest(unittest.TestCase):
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self._tmp.name)

    def tearDown(self) -> None:
        self._tmp.cleanup()

    def image(self, name: str, data: bytes) -> str:
        path = self.dir / name
        path.write_bytes(data)
        return str(path)

    def run_cli(self, argv: list[str]) -> tuple[int, str, str]:
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = dqixboot.main(argv)
        return code, out.getvalue(), err.getvalue()

    def run_json(self, argv: list[str]) -> dict:
        code, out, err = self.run_cli(argv + ["--json"])
        self.assertEqual(code, 0, err)
        return json.loads(out)

    # --- decoding ---------------------------------------------------------
    def test_observed_entry_encodings(self) -> None:
        cases = {
            MOV_IP_4000000: "mov\tip, #0x4000000",
            STR_IP_IP_208: "str\tip, [ip, #0x208]",
            LDRH_R0_IP_6: "ldrh\tr0, [ip, #0x6]",
            MOV_SP_R0: "mov\tsp, r0",
            PUSH_REGS: "push\t{r3, r4, r5, r6, r7, r8, r9, sl, fp, lr}",
            POP_R4_PC: "pop\t{r4, pc}",
            BX_LR: "bx\tlr",
            SVC_123456: "svc\t#0x123456",
            MCR_C7_C10_4: "mcr\t15, 0, r0, cr7, cr10, {4}",
            CMP_R0_0: "cmp\tr0, #0x0",
        }
        for word, expected in cases.items():
            with self.subTest(word=f"{word:08x}"):
                insn = dqixboot.decode(word, 0x02000800, b"\x00" * 16, BASE)
                self.assertEqual(insn["text"], expected)
                self.assertFalse(insn["undecoded"])

    def test_branch_kinds_and_targets(self) -> None:
        addr = 0x02000800
        cases = {
            branch(addr, 0x02000AB0): ("b", 0x02000AB0, "b\t0x02000ab0"),
            branch(addr, 0x02000AB0, link=True): ("bl", 0x02000AB0, "bl\t0x02000ab0"),
            branch(addr, 0x02000808, cond=0x1): ("bcc", 0x02000808, "bne\t0x02000808"),
        }
        for word, (kind, target, text) in cases.items():
            with self.subTest(text=text):
                insn = dqixboot.decode(word, addr, b"\x00" * 16, BASE)
                self.assertEqual(insn["kind"], kind)
                self.assertEqual(insn["target"], target)
                self.assertEqual(insn["text"], text)

    def test_literal_load_reports_pool_and_value(self) -> None:
        # Same encoding as the real 0x02000820 load: PC (addr + 8) + 0x108.
        img = build({0x02000820: 0xE59F0108, 0x02000930: 0x027E0000}, size=0x940)
        insn = dqixboot.decode(0xE59F0108, 0x02000820, img, BASE)
        self.assertEqual(insn["literal"], (0x02000930, 0x027E0000))
        self.assertEqual(insn["rd"], 0)
        self.assertIn("0x02000930", insn["text"])

    def test_sp_write_flag(self) -> None:
        image = self.image("sp.bin", build({0x02000800: MOV_SP_R0, 0x02000804: BX_LR}))
        data = self.run_json(["--arm9", image, "--entry", "0x02000800", "--size", "1"])
        self.assertEqual([item["addr"] for item in data["sp_writes"]], [0x02000800])

    # --- entry resolution -------------------------------------------------
    def test_entry_from_rom_header(self) -> None:
        image = self.image("arm9.bin", build({0x02000800: BX_LR}, size=0x1000))
        rom_path = self.image("game.nds", rom())
        data = self.run_json(["--rom", rom_path, "--arm9", image])
        self.assertEqual(data["image"]["entry"], 0x02000800)
        self.assertEqual(data["image"]["base"], BASE)
        self.assertEqual(data["header"]["game_code"], "YDQE")
        self.assertTrue(data["header"]["size_matches_image"])

    def test_entry_outside_image(self) -> None:
        image = self.image("small.bin", build({0x02000000: BX_LR}, size=0x100))
        code, _, err = self.run_cli(["--arm9", image, "--entry", "0x02000800"])
        self.assertEqual(code, 2)
        self.assertIn("outside the image window", err)

    def test_unaligned_entry_rejected(self) -> None:
        image = self.image("a.bin", build({0x02000800: BX_LR}))
        code, _, err = self.run_cli(["--arm9", image, "--entry", "0x02000802"])
        self.assertEqual(code, 2)
        self.assertIn("word-aligned", err)

    def test_rom_without_image_rejected(self) -> None:
        rom_path = self.image("game.nds", rom())
        code, _, err = self.run_cli(["--rom", rom_path])
        self.assertEqual(code, 2)
        self.assertIn("--arm9", err)

    def test_missing_image_rejected(self) -> None:
        code, _, err = self.run_cli(["--arm9", str(self.dir / "nope.bin")])
        self.assertEqual(code, 2)
        self.assertIn("cannot read image", err)

    def test_bad_watch_range_rejected(self) -> None:
        image = self.image("a.bin", build({0x02000800: BX_LR}))
        code, _, err = self.run_cli(
            ["--arm9", image, "--entry", "0x02000800", "--watch", "0x100:0x50"]
        )
        self.assertEqual(code, 2)
        self.assertIn("LO > HI", err)

    # --- tracing ----------------------------------------------------------
    def test_depth_limit_stops_call_chain(self) -> None:
        words = {
            0x02000800: branch(0x02000800, 0x02000810, link=True),
            0x02000804: BX_LR,
            0x02000810: branch(0x02000810, 0x02000820, link=True),
            0x02000814: BX_LR,
            0x02000820: BX_LR,
        }
        image = self.image("chain.bin", build(words))
        for depth, expected in ((0, [0x02000800]), (1, [0x02000800, 0x02000810]),
                                (2, [0x02000800, 0x02000810, 0x02000820])):
            with self.subTest(depth=depth):
                data = self.run_json(["--arm9", image, "--entry", "0x02000800",
                                      "--trace-depth", str(depth)])
                self.assertEqual([t["addr"] for t in data["trace"]], expected)

    def test_self_branch_is_a_loop_terminal(self) -> None:
        words = {0x02000800: branch(0x02000800, 0x02000800)}
        image = self.image("loop.bin", build(words))
        data = self.run_json(["--arm9", image, "--entry", "0x02000800"])
        reasons = [t for t in data["trace"][0]["terminals"] if t["reason"] == "loop"]
        self.assertEqual(len(reasons), 1)

    def test_indirect_reports_pool_address(self) -> None:
        words = {0x02000800: 0xE59F1000, 0x02000804: BX_R1, 0x02000808: 0x02000900,
                 0x02000900: BX_LR}
        image = self.image("ind.bin", build(words))
        data = self.run_json(["--arm9", image, "--entry", "0x02000800"])
        body = data["trace"][0]
        self.assertEqual(body["stop"], "indirect")
        self.assertEqual(body["indirect"]["pool"], 0x02000808)
        self.assertEqual(body["indirect"]["value"], 0x02000900)
        self.assertNotIn(0x02000900, [t["addr"] for t in data["trace"]])

    def test_follow_literals_reaches_indirect_target(self) -> None:
        words = {0x02000800: 0xE59F1000, 0x02000804: BX_R1, 0x02000808: 0x02000900,
                 0x02000900: BX_LR}
        image = self.image("lit.bin", build(words))
        data = self.run_json(["--arm9", image, "--entry", "0x02000800",
                              "--trace-depth", "1", "--follow-literals"])
        self.assertIn(0x02000900, [t["addr"] for t in data["trace"]])
        self.assertEqual(data["reachable"]["literal_edges"][0]["pool"], 0x02000808)

    def test_watch_reports_direct_hit_path(self) -> None:
        words = {0x02000800: branch(0x02000800, 0x02000810, link=True), 0x02000804: BX_LR,
                 0x02000810: BX_LR}
        image = self.image("w.bin", build(words))
        data = self.run_json(["--arm9", image, "--entry", "0x02000800",
                              "--trace-depth", "1", "--watch", "0x02000810:0x02000820"])
        watch = data["watches"][0]
        self.assertTrue(watch["reachable"])
        self.assertEqual(watch["direct_hits"][0]["path"], [0x02000800, 0x02000810])

    def test_watch_reports_literal_hit_outside_image(self) -> None:
        words = {0x02000800: 0xE59F0000, 0x02000804: BX_LR, 0x02000808: 0x02100000}
        image = self.image("lh.bin", build(words))
        data = self.run_json(["--arm9", image, "--entry", "0x02000800",
                              "--watch", "0x02100000:0x02100010"])
        watch = data["watches"][0]
        self.assertFalse(watch["reachable"])
        self.assertEqual(watch["literal_hits"][0]["value"], 0x02100000)

    def test_watch_miss_is_reported_false(self) -> None:
        image = self.image("m.bin", build({0x02000800: BX_LR}))
        data = self.run_json(["--arm9", image, "--entry", "0x02000800",
                              "--watch", "0x0208CF98:0x0208E824"])
        self.assertFalse(data["watches"][0]["reachable"])

    def test_json_shape(self) -> None:
        image = self.image("j.bin", build({0x02000800: BX_LR}))
        data = self.run_json(["--arm9", image, "--entry", "0x02000800"])
        for key in ("image", "header", "instructions", "sp_writes", "trace",
                    "reachable", "watches"):
            self.assertIn(key, data)
        self.assertEqual(data["instructions"][0]["text"], "bx\tlr")
        self.assertIsNone(data["header"])


class ExploreRootsTest(unittest.TestCase):
    """`roots` seeds the same bodies as `reach_closure.walk`'s `roots`.

    The closure tool took the option first (the ITCM is entered from six ARM9
    sites); the boot tool must seed exactly the same depth-0 bodies, or the
    CTR-066 parity claim only covers the no-roots case.
    """

    def image(self) -> bytes:
        # The entry calls BASE+0x20; BASE+0x40 is only a root.
        return build({
            BASE + 0x00: branch(BASE + 0x00, BASE + 0x20, link=True),
            BASE + 0x04: BX_LR,
            BASE + 0x20: BX_LR,
            BASE + 0x40: BX_LR,
        }, size=0x60)

    def test_roots_match_the_closure_walk(self) -> None:
        data = self.image()
        roots = (BASE + 0x40,)
        for depth in (0, 1, 2):
            explored = dqixboot.explore(data, BASE, BASE, depth, [], True,
                                        roots=roots)
            walked = reach_closure.walk(data, BASE, BASE, depth, (), None,
                                        False, roots=roots)
            self.assertEqual(sorted(explored["bodies"]),
                             sorted(walked["bodies"]))
            self.assertEqual(explored["insns"], walked["insns"])
            # Without a root the two still agree on the entry chain alone.
            plain = dqixboot.explore(data, BASE, BASE, depth, [], True)
            walked_plain = reach_closure.walk(data, BASE, BASE, depth, (),
                                              None, False)
            self.assertEqual(sorted(plain["bodies"]),
                             sorted(walked_plain["bodies"]))
            self.assertEqual(plain["insns"], walked_plain["insns"])

    def test_a_root_is_seeded_at_depth_zero(self) -> None:
        data = self.image()
        result = dqixboot.explore(data, BASE, BASE, 0, [],
                                  roots=(BASE + 0x40,))
        self.assertEqual(sorted(result["bodies"]), [BASE, BASE + 0x40])
        self.assertEqual(result["bodies"][BASE + 0x40]["depth"], 0)
        self.assertEqual(result["bodies"][BASE + 0x40]["path"], [BASE + 0x40])
        # Without the root the entry's call target is outside depth 0 and the
        # root body is not walked at all.
        plain = dqixboot.explore(data, BASE, BASE, 0, [])
        self.assertEqual(sorted(plain["bodies"]), [BASE])

    def test_root_outside_the_image_is_refused(self) -> None:
        data = self.image()
        with self.assertRaises(dqixboot.BootError) as caught:
            dqixboot.explore(data, BASE, BASE, 2, [], roots=(BASE + 0x1000,))
        self.assertIn("outside the image", str(caught.exception))

    def test_unaligned_root_is_refused(self) -> None:
        data = self.image()
        with self.assertRaises(dqixboot.BootError) as caught:
            dqixboot.explore(data, BASE, BASE, 2, [], roots=(BASE + 2,))
        self.assertIn("4-byte aligned", str(caught.exception))


class CliRootsTest(unittest.TestCase):
    """`--roots` on the CLI seeds exactly `reach_closure`'s roots.

    The closure tool took the option first (the ITCM is entered from six
    ARM9 sites), so without it the same closure could not be reproduced
    through the boot tool. These tests pin the CLI to the walker.
    """

    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self._tmp.name)

    def tearDown(self) -> None:
        self._tmp.cleanup()

    def image(self) -> str:
        # The entry calls BASE+0x20; BASE+0x40 is only a root.
        data = build({
            BASE + 0x00: branch(BASE + 0x00, BASE + 0x20, link=True),
            BASE + 0x04: BX_LR,
            BASE + 0x20: BX_LR,
            BASE + 0x40: BX_LR,
        }, size=0x60)
        path = self.dir / "roots.bin"
        path.write_bytes(data)
        return str(path)

    def run_cli(self, argv: list[str]) -> tuple[int, str, str]:
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = dqixboot.main(argv)
        return code, out.getvalue(), err.getvalue()

    def test_cli_roots_seed_a_depth_zero_body(self) -> None:
        root = BASE + 0x40
        code, out, err = self.run_cli([
            "--arm9", self.image(), "--entry", f"0x{BASE:08x}",
            "--trace-depth", "0", "--roots", f"0x{root:08x}", "--json"])
        self.assertEqual(code, 0, err)
        data = json.loads(out)
        self.assertEqual(data["reachable"]["roots"], [f"0x{root:08x}"])
        self.assertEqual([item["addr"] for item in data["trace"]],
                         [BASE, root])

    def test_cli_without_roots_is_unchanged(self) -> None:
        path = self.image()
        code, out, err = self.run_cli([
            "--arm9", path, "--entry", f"0x{BASE:08x}",
            "--trace-depth", "0", "--json"])
        self.assertEqual(code, 0, err)
        payload = json.loads(out)
        self.assertNotIn("roots", payload["reachable"])
        self.assertEqual([item["addr"] for item in payload["trace"]], [BASE])
        plain = dqixboot.explore(Path(path).read_bytes(), BASE, BASE, 0, [])
        self.assertEqual(sorted(plain["bodies"]), [BASE])

    def test_unaligned_root_is_rejected(self) -> None:
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            with self.assertRaises(SystemExit) as caught:
                dqixboot.main(["--arm9", self.image(), "--entry",
                               f"0x{BASE:08x}", "--roots",
                               f"0x{BASE + 2:08x}"])
        self.assertEqual(caught.exception.code, 2)
        self.assertIn("4-byte aligned", err.getvalue())

    def test_root_outside_the_image_is_rejected(self) -> None:
        code, _, err = self.run_cli([
            "--arm9", self.image(), "--entry", f"0x{BASE:08x}",
            "--roots", f"0x{BASE + 0x1000:08x}"])
        self.assertEqual(code, 2)
        self.assertIn("outside the image", err)

    def test_cli_roots_match_the_closure_walk(self) -> None:
        path = self.image()
        roots = (BASE + 0x40,)
        code, out, err = self.run_cli([
            "--arm9", path, "--entry", f"0x{BASE:08x}",
            "--trace-depth", "2", "--follow-literals",
            "--roots", f"0x{BASE + 0x40:08x}", "--json"])
        self.assertEqual(code, 0, err)
        payload = json.loads(out)
        walked = reach_closure.walk(Path(path).read_bytes(), BASE, BASE, 2,
                                    (), None, False, roots=roots)
        self.assertEqual(sorted(item["addr"] for item in payload["trace"]),
                         sorted(walked["bodies"]))
        self.assertEqual(payload["reachable"]["instructions"],
                         walked["insns"])


if __name__ == "__main__":
    unittest.main()
