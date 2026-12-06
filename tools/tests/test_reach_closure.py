import contextlib
import io
import json
import struct
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "ctr016"))

import reach_closure  # noqa: E402

BASE = 0x02000000
# `pop {pc}` is not a terminator for the shared decoder, so bodies end with
# the register return form it does recognise.
BX_LR = 0xE12FFF1E


CONDITIONS = {"eq": 0, "ne": 1, "mi": 11}


def branch(addr: int, target: int, link: bool = False,
           cond: str = "al") -> int:
    offset = ((target - addr - 8) >> 2) & 0x00FFFFFF
    return ((CONDITIONS.get(cond, 14) << 28)
            | (0x0B000000 if link else 0x0A000000) | offset)


def mov(value: int, register: int = 0) -> int:
    return 0xE3A00000 | (register << 12) | (value & 0xFF)


def cmp(value: int, register: int = 0) -> int:
    return 0xE3500000 | (register << 16) | (value & 0xFF)


def ldr_literal(addr: int, register: int, pool: int) -> int:
    offset = pool - (addr + 8)
    return 0xE59F0000 | (register << 12) | (offset & 0xFFF)


def bx(register: int) -> int:
    return 0xE12FFF10 | register


def blx(register: int) -> int:
    return 0xE12FFF30 | register


def image(instructions, size: int = 0x100) -> bytes:
    data = bytearray(size)
    for addr, word in instructions:
        offset = addr - BASE
        data[offset:offset + 4] = struct.pack("<I", word)
    return bytes(data)


def manifest(data: bytes, entry: int = BASE, depth: int = 12,
             names=None, constructors=None, clamp=None,
             regions=(), roots=()) -> dict:
    # A synthetic image is too small to hold the real initializer table at
    # 0x020EEB18, so the helper opts out unless a test asks for a table.
    return reach_closure.build_manifest(
        data, BASE, entry, depth, names, constructor_table=constructors,
        clamp_extents=clamp, regions=regions, roots=roots,
    )


def addresses(result: dict) -> list[int]:
    return [function["addr"] for function in result["functions"]]


def symbol(name: str, addr: int, size: int, mode: str = "arm",
           suffix: str = "") -> str:
    return (
        f"{name} kind:function({mode},size=0x{size:x}) "
        f"addr:0x{addr:08x}{suffix}"
    )


def run(argv) -> tuple[int, str, str]:
    stdout = io.StringIO()
    stderr = io.StringIO()
    with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
        code = reach_closure.main(argv)
    return code, stdout.getvalue(), stderr.getvalue()


class WalkTests(unittest.TestCase):
    def test_direct_call_chain_is_followed(self) -> None:
        data = image([
            (BASE + 0x00, branch(BASE + 0x00, BASE + 0x10, link=True)),
            (BASE + 0x04, BX_LR),
            (BASE + 0x10, BX_LR),
        ])
        result = manifest(data)
        self.assertEqual(addresses(result), [BASE, BASE + 0x10])
        self.assertEqual([item["size"] for item in result["functions"]], [8, 4])
        self.assertEqual(result["counts"], {
            "functions": 2, "instructions": 3, "max_depth": 1,
        })

    def test_literal_pool_tail_transfer_is_followed(self) -> None:
        # The crt0 shape: `ldr r1, [pc, #...]`, `bx r1`, then the pool word.
        data = image([
            (BASE + 0x00, ldr_literal(BASE + 0x00, 1, BASE + 0x10)),
            (BASE + 0x04, bx(1)),
            (BASE + 0x10, BASE + 0x30),
            (BASE + 0x30, BX_LR),
        ])
        result = manifest(data)
        self.assertEqual(addresses(result), [BASE, BASE + 0x30])
        self.assertEqual(result["indirect"], 0)
        # The pool word is not part of the calling body's extent.
        self.assertEqual(result["functions"][0]["size"], 8)

    def test_depth_bound_stops_the_walk(self) -> None:
        # Only calls (BL) start a new body here: a plain B is decoded inside
        # the calling body, exactly as the shared scan does.
        data = image([
            (BASE + 0x00, branch(BASE + 0x00, BASE + 0x10, link=True)),
            (BASE + 0x04, BX_LR),
            (BASE + 0x10, branch(BASE + 0x10, BASE + 0x20, link=True)),
            (BASE + 0x14, BX_LR),
            (BASE + 0x20, BX_LR),
        ])
        self.assertEqual(addresses(manifest(data, depth=0)), [BASE])
        self.assertEqual(addresses(manifest(data, depth=1)), [BASE, BASE + 0x10])
        self.assertEqual(
            addresses(manifest(data, depth=2)), [BASE, BASE + 0x10, BASE + 0x20]
        )

    def test_self_loop_terminates(self) -> None:
        data = image([(BASE + 0x00, branch(BASE + 0x00, BASE + 0x00))])
        result = manifest(data, depth=0)
        self.assertEqual(addresses(result), [BASE])
        self.assertEqual(result["counts"]["functions"], 1)

    def test_out_of_image_literal_is_not_followed(self) -> None:
        data = image([
            (BASE + 0x00, ldr_literal(BASE + 0x00, 1, BASE + 0x10)),
            (BASE + 0x04, bx(1)),
            (BASE + 0x10, 0x03000000),
        ])
        result = manifest(data)
        self.assertEqual(addresses(result), [BASE])
        self.assertEqual(result["indirect"], 1)

    def test_unaligned_literal_is_not_a_body(self) -> None:
        data = image([
            (BASE + 0x00, ldr_literal(BASE + 0x00, 1, BASE + 0x10)),
            (BASE + 0x04, bx(1)),
            (BASE + 0x10, BASE + 0x03),
            (BASE + 0x20, BX_LR),
        ])
        result = manifest(data)
        self.assertEqual(addresses(result), [BASE])
        self.assertEqual(result["misaligned"], 1)
        for row in result["functions"]:
            self.assertGreater(row["size"], 0)
            self.assertEqual(row["size"] % 4, 0)

    def test_each_literal_indirect_call_is_followed(self) -> None:
        # Two `ldr rN, [pc]` plus `blx rN` sites in one body: the tool keeps
        # one literal edge per body, so the first target would be hidden if
        # only the last terminal were followed.
        data = image([
            (BASE + 0x00, ldr_literal(BASE + 0x00, 1, BASE + 0x28)),
            (BASE + 0x04, blx(1)),
            (BASE + 0x08, ldr_literal(BASE + 0x08, 2, BASE + 0x2C)),
            (BASE + 0x0C, blx(2)),
            (BASE + 0x10, BX_LR),
            (BASE + 0x28, BASE + 0x40),
            (BASE + 0x2C, BASE + 0x50),
            (BASE + 0x40, BX_LR),
            (BASE + 0x50, BX_LR),
        ])
        result = manifest(data)
        self.assertEqual(addresses(result), [BASE, BASE + 0x40, BASE + 0x50])
        # BLX returns, so the two call sites stay inside one body.
        self.assertEqual(result["functions"][0]["size"], 0x14)

    def test_body_is_clamped_at_the_next_symbol_start(self) -> None:
        # `_fadd`: a conditional branch to a cold path outside the function.
        # The decomp's start map ends the body at its own symbol instead.
        data = image([
            (BASE + 0x00, 0xE3A00000),
            (BASE + 0x04, 0xE3A01001),
            (BASE + 0x08, 0xE3A02002),
            (BASE + 0x0C, BX_LR),
        ])
        result = manifest(data, clamp={BASE: BASE + 0x08,
                                      BASE + 0x08: BASE + 0x0C})
        self.assertEqual(result["functions"][0]["size"], 8)
        self.assertEqual(result["symbol_clamp"], 2)
        # Without the symbol map the body decodes through the start.
        self.assertEqual(manifest(data)["functions"][0]["size"], 0x10)

    def test_symbol_clamp_keeps_code_after_a_return(self) -> None:
        # A multi-block body has returns interspersed (`_fadd` returns at
        # 0x0200BA48 and 0x0200BBB8); the extent is the furthest decode,
        # not the first contiguous run.
        data = image([
            (BASE + 0x00, mov(0)),
            (BASE + 0x04, branch(BASE + 0x04, BASE + 0x0C, link=False,
                                 cond="ne")),
            (BASE + 0x08, BX_LR),
            (BASE + 0x0C, mov(1)),
            (BASE + 0x10, BX_LR),
        ])
        result = manifest(data, clamp={BASE: BASE + 0x14})
        self.assertEqual(result["functions"][0]["size"], 0x14)

    def test_symbol_clamp_drops_a_cold_path_past_the_end(self) -> None:
        # `_fadd`'s `bmi 0x0200CAB0` at 0x0200B9C4 is outside its 0x21C B
        # symbol; the branch target must not inflate the extent.
        data = image([
            (BASE + 0x00, cmp(1)),
            (BASE + 0x04, branch(BASE + 0x04, BASE + 0x40, link=False,
                                 cond="ne")),
            (BASE + 0x08, BX_LR),
            (BASE + 0x40, BX_LR),
        ])
        result = manifest(data, clamp={BASE: BASE + 0x0C})
        self.assertEqual(result["functions"][0]["size"], 0x0C)

    def test_transfer_into_a_known_region_is_reported(self) -> None:
        # `bx ip` at 0x020DC1F4 in the real image takes `0x01FF8F00`, which
        # is in the ITCM program at 0x01FF8000, not in the ARM9 image. The
        # transfer is reported and stays out of the body set.
        data = image([
            (BASE + 0x00, ldr_literal(BASE + 0x00, 12, BASE + 0x20)),
            (BASE + 0x04, bx(12)),
            (BASE + 0x20, 0x01FF8F00),
        ])
        result = manifest(data, regions=(("itcm", 0x01FF8000, 0x1740),))
        self.assertEqual([f["addr"] for f in result["functions"]], [BASE])
        self.assertEqual(result["indirect"], 1)
        self.assertEqual(result["transfers"], [{"from": BASE,
                                                "at": BASE + 0x04,
                                                "to": 0x01FF8F00,
                                                "region": "itcm"}])
        # Without the region the transfer is only counted, not named.
        plain = manifest(data)
        self.assertEqual(plain["transfers"], [])
        self.assertEqual(plain["indirect"], 1)

    def test_pointer_argument_adds_the_callee(self) -> None:
        # `__cxa_vec_ctor(array, count, size, ctor, dtor)` takes the
        # constructor in r3, so an in-image literal passed as an argument is
        # a call target that no branch names.
        data = image([
            (BASE + 0x00, ldr_literal(BASE + 0x00, 3, BASE + 0x20)),
            (BASE + 0x04, branch(BASE + 0x04, BASE + 0x10, link=True)),
            (BASE + 0x08, BX_LR),
            (BASE + 0x10, BX_LR),
            (BASE + 0x20, BASE + 0x24),
            (BASE + 0x24, BX_LR),
        ])
        clamp = {BASE: BASE + 0x08, BASE + 0x10: BASE + 0x14,
                 BASE + 0x24: BASE + 0x28}
        result = manifest(data, clamp=clamp)
        self.assertEqual([f["addr"] for f in result["functions"]],
                         [BASE, BASE + 0x10, BASE + 0x24])
        self.assertEqual(result["pointers"], 1)
        # Without the symbol map an in-image word in r0-r3 can be data.
        plain = manifest(data, clamp={BASE: BASE + 0x08,
                                      BASE + 0x10: BASE + 0x14})
        self.assertEqual(plain["pointers"], 0)

    def test_register_indirect_without_literal_is_not_invented(self) -> None:
        data = image([
            (BASE + 0x00, branch(BASE + 0x00, BASE + 0x10, link=True)),
            (BASE + 0x04, bx(3)),
            (BASE + 0x08, BX_LR),
            (BASE + 0x10, BX_LR),
        ])
        result = manifest(data)
        self.assertEqual(addresses(result), [BASE, BASE + 0x10])
        self.assertEqual(result["indirect"], 1)

    def test_shared_callee_appears_once(self) -> None:
        data = image([
            (BASE + 0x00, branch(BASE + 0x00, BASE + 0x10, link=True)),
            (BASE + 0x04, branch(BASE + 0x04, BASE + 0x20, link=True)),
            (BASE + 0x08, BX_LR),
            (BASE + 0x10, branch(BASE + 0x10, BASE + 0x20, link=True)),
            (BASE + 0x14, BX_LR),
            (BASE + 0x20, BX_LR),
        ])
        result = manifest(data)
        self.assertEqual(addresses(result), [BASE, BASE + 0x10, BASE + 0x20])


class ConstructorTableTests(unittest.TestCase):
    """The zero-terminated initializer table is part of the reset path.

    The reset path calls each non-zero word of the table at 0x020EEB18 and
    stops at the first zero, so those targets are closure roots beside the
    entry point.
    """

    TABLE = BASE + 0x80

    def base_image(self) -> bytes:
        return image([
            (BASE + 0x00, BX_LR),
            (BASE + 0x20, BX_LR),
            (BASE + 0x40, BX_LR),
            (BASE + 0x80, BASE + 0x20),
            (BASE + 0x84, BASE + 0x40),
            (BASE + 0x88, 0),
        ])

    def test_table_targets_are_roots(self) -> None:
        result = manifest(self.base_image(), constructors=self.TABLE)
        self.assertEqual(addresses(result), [BASE, BASE + 0x20, BASE + 0x40])
        self.assertEqual(result["constructor_table"],
                         {"address": self.TABLE, "entries": 2})

    def test_without_the_table_only_the_entry_is_walked(self) -> None:
        result = manifest(self.base_image())
        self.assertEqual(addresses(result), [BASE])
        self.assertIsNone(result["constructor_table"])

    def test_table_target_calls_are_followed(self) -> None:
        data = image([
            (BASE + 0x00, BX_LR),
            (BASE + 0x20, branch(BASE + 0x20, BASE + 0x40, link=True)),
            (BASE + 0x24, BX_LR),
            (BASE + 0x40, BX_LR),
            (BASE + 0x80, BASE + 0x20),
            (BASE + 0x84, 0),
        ])
        result = manifest(data, constructors=self.TABLE)
        self.assertEqual(addresses(result), [BASE, BASE + 0x20, BASE + 0x40])
        self.assertEqual(result["counts"]["max_depth"], 1)

    def test_a_body_is_clamped_at_the_next_table_target(self) -> None:
        # Without the table, the body at BASE decodes through the word at
        # BASE+0x20 because only `bx lr` ends it; the table makes
        # BASE+0x20 a function start, so the body stops there.
        data = image([
            (BASE + 0x00, 0xE1A00000),
            (BASE + 0x04, 0xE1A00000),
            (BASE + 0x08, 0xE1A00000),
            (BASE + 0x0C, 0xE1A00000),
            (BASE + 0x10, 0xE1A00000),
            (BASE + 0x14, 0xE1A00000),
            (BASE + 0x18, 0xE1A00000),
            (BASE + 0x1C, 0xE1A00000),
            (BASE + 0x20, BX_LR),
            (BASE + 0x80, BASE + 0x20),
            (BASE + 0x84, 0),
        ])
        alone = manifest(data)
        self.assertEqual(addresses(alone), [BASE])
        self.assertEqual(alone["functions"][0]["size"], 0x24)
        with_table = manifest(data, constructors=self.TABLE)
        self.assertEqual(addresses(with_table), [BASE, BASE + 0x20])
        self.assertEqual([row["size"] for row in with_table["functions"]],
                         [0x20, 4])

    def test_empty_table_adds_nothing(self) -> None:
        data = image([(BASE + 0x00, BX_LR), (BASE + 0x80, 0)])
        result = manifest(data, constructors=self.TABLE)
        self.assertEqual(addresses(result), [BASE])
        self.assertEqual(result["constructor_table"]["entries"], 0)

    def test_table_outside_the_image_is_refused(self) -> None:
        with self.assertRaises(reach_closure.ClosureError) as caught:
            manifest(self.base_image(), constructors=BASE + 0x1000)
        self.assertIn("outside the image", str(caught.exception))

    def test_unaligned_table_address_is_refused(self) -> None:
        with self.assertRaises(reach_closure.ClosureError):
            manifest(self.base_image(), constructors=self.TABLE + 2)

    def test_table_without_a_terminator_is_refused(self) -> None:
        # Every word points at the entry, so the loop never meets a zero.
        # Fill every word the scan can read, up to the image's last word.
        words = [(BASE + 0x80 + 4 * index, BASE) for index in range(0x20)]
        data = image([(BASE + 0x00, BX_LR)] + words, size=0x100)
        with self.assertRaises(reach_closure.ClosureError) as caught:
            manifest(data, constructors=self.TABLE)
        self.assertIn("no zero terminator", str(caught.exception))

    def test_table_entry_outside_the_image_is_refused(self) -> None:
        data = image([
            (BASE + 0x00, BX_LR),
            (BASE + 0x80, 0x03000000),
            (BASE + 0x84, 0),
        ])
        with self.assertRaises(reach_closure.ClosureError) as caught:
            manifest(data, constructors=self.TABLE)
        self.assertIn("outside the image", str(caught.exception))

    def test_unaligned_table_entry_is_refused(self) -> None:
        data = image([
            (BASE + 0x00, BX_LR),
            (BASE + 0x80, BASE + 0x02),
            (BASE + 0x84, 0),
        ])
        with self.assertRaises(reach_closure.ClosureError) as caught:
            manifest(data, constructors=self.TABLE)
        self.assertIn("not 4-byte aligned", str(caught.exception))


class ManifestTests(unittest.TestCase):
    def test_schema_and_invariants(self) -> None:
        data = image([
            (BASE + 0x00, branch(BASE + 0x00, BASE + 0x20, link=True)),
            (BASE + 0x04, BX_LR),
            (BASE + 0x20, BX_LR),
        ])
        result = manifest(data)
        self.assertEqual(
            set(result),
            {"image_sha1", "load_address", "size", "entry", "depth_limit",
             "names", "functions", "counts", "indirect", "misaligned",
             "constructor_table", "symbol_clamp", "pointers",
             "transfers", "roots"},
        )
        self.assertEqual(len(result["image_sha1"]), 40)
        self.assertEqual(result["names"], "addresses")
        starts = [function["addr"] for function in result["functions"]]
        self.assertEqual(starts, sorted(starts))
        for function in result["functions"]:
            self.assertEqual(set(function), {"addr", "size", "name"})
            self.assertGreater(function["size"], 0)
            self.assertEqual(function["size"] % 4, 0)
            self.assertTrue(function["name"].startswith("func_"))
        for previous, current in zip(result["functions"],
                                    result["functions"][1:]):
            self.assertLessEqual(
                previous["addr"] + previous["size"], current["addr"]
            )
        self.assertEqual(
            result["counts"]["functions"], len(result["functions"])
        )

    def test_roots_seed_bodies_beside_the_entry(self) -> None:
        # The ITCM's shape: six ARM9 sites enter it and none is its base,
        # so the roots are its real seeds and the entry alone is 1 function.
        data = image([(BASE + 0x00, BX_LR), (BASE + 0x20, BX_LR)],
                     size=0x40)
        result = manifest(data, roots=(BASE + 0x20,))
        self.assertEqual(addresses(result), [BASE, BASE + 0x20])
        self.assertEqual(result["roots"], [BASE + 0x20])
        self.assertEqual(result["counts"]["max_depth"], 0)
        # Without the root only the entry is walked.
        alone = manifest(data)
        self.assertEqual(addresses(alone), [BASE])
        self.assertEqual(alone["roots"], [])

    def test_a_root_outside_the_image_is_refused(self) -> None:
        data = image([(BASE + 0x00, BX_LR)])
        with self.assertRaises(reach_closure.ClosureError) as caught:
            manifest(data, roots=(BASE + 0x1000,))
        self.assertIn("outside the image", str(caught.exception))

    def test_an_unaligned_root_is_refused(self) -> None:
        data = image([(BASE + 0x00, BX_LR)])
        with self.assertRaises(reach_closure.ClosureError) as caught:
            manifest(data, roots=(BASE + 2,))
        self.assertIn("4-byte aligned", str(caught.exception))

    def test_symbol_map_names_bodies(self) -> None:
        data = image([
            (BASE + 0x00, branch(BASE + 0x00, BASE + 0x10, link=True)),
            (BASE + 0x04, BX_LR),
            (BASE + 0x10, BX_LR),
        ])
        names = reach_closure.parse_names("\n".join([
            symbol("Entry", BASE + 0x00, 8),
            symbol("func_02000010", BASE + 0x10, 4),
        ]))
        result = manifest(data, names=names)
        self.assertEqual(result["names"], "symbol map")
        self.assertEqual(
            [function["name"] for function in result["functions"]],
            ["Entry", "func_02000010"],
        )

    def test_thumb_and_data_rows_name_nothing(self) -> None:
        data = image([
            (BASE + 0x00, branch(BASE + 0x00, BASE + 0x10, link=True)),
            (BASE + 0x04, BX_LR),
            (BASE + 0x10, BX_LR),
        ])
        names = reach_closure.parse_names("\n".join([
            symbol("ThumbFn", BASE + 0x10, 4, mode="thumb"),
            f"data_02000010 kind:data(4) addr:0x02000010",
        ]))
        self.assertEqual(names, {})
        result = manifest(data, names=names)
        self.assertEqual(result["names"], "addresses")
        self.assertEqual(
            [function["name"] for function in result["functions"]],
            [f"func_{BASE:08x}", f"func_{BASE + 0x10:08x}"],
        )

    def test_non_identifier_symbol_falls_back_to_address(self) -> None:
        self.assertEqual(reach_closure.sanitized_name("Lighting.Manager", 0x10),
                         "Lighting_Manager")
        self.assertEqual(reach_closure.sanitized_name("bad-name", 0x20),
                         "func_00000020")


class HarnessTests(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)

    def write(self, name: str, data: bytes) -> Path:
        path = Path(self.tmp.name) / name
        path.write_bytes(data)
        return path

    def chain(self) -> bytes:
        return image([
            (BASE + 0x00, branch(BASE + 0x00, BASE + 0x10, link=True)),
            (BASE + 0x04, BX_LR),
            (BASE + 0x10, BX_LR),
        ])

    def test_stdout_mode_prints_json(self) -> None:
        path = self.write("arm9.bin", self.chain())
        code, stdout, stderr = run([
            "--arm9", str(path), "--entry", hex(BASE), "--no-constructors",
        ])
        self.assertEqual(code, 0, stderr)
        result = json.loads(stdout)
        self.assertEqual(result["counts"]["functions"], 2)
        self.assertEqual(result["entry"], BASE)

    def test_out_mode_writes_json_outside_repository(self) -> None:
        path = self.write("arm9.bin", self.chain())
        out = Path(self.tmp.name) / "reach.json"
        code, stdout, stderr = run([
            "--arm9", str(path), "--entry", hex(BASE), "--out", str(out),
            "--no-constructors",
        ])
        self.assertEqual(code, 0, stderr)
        result = json.loads(out.read_text(encoding="utf-8"))
        self.assertEqual(result["counts"]["functions"], 2)
        # Windows reports the drive in a different case than the temp dir
        # (C:/WINDOWS vs C:/Windows), so compare case-insensitively.
        self.assertIn(str(out).lower(), stdout.lower())

    def test_short_image_is_refused(self) -> None:
        path = self.write("short.bin", b"\x00" * 8)
        code, _, stderr = run(["--arm9", str(path)])
        self.assertEqual(code, 2)
        self.assertIn("shorter than 16 bytes", stderr)

    def test_unaligned_entry_is_refused(self) -> None:
        path = self.write("arm9.bin", self.chain())
        code, _, stderr = run([
            "--arm9", str(path), "--entry", hex(BASE + 2),
            "--no-constructors",
        ])
        self.assertEqual(code, 2)
        self.assertIn("4-byte aligned", stderr)

    def test_entry_outside_image_is_refused(self) -> None:
        path = self.write("arm9.bin", self.chain())
        code, _, stderr = run([
            "--arm9", str(path), "--entry", hex(BASE + 0x1000),
            "--no-constructors",
        ])
        self.assertEqual(code, 2)
        self.assertIn("outside the image", stderr)

    def test_expect_sha1_mismatch_is_refused(self) -> None:
        path = self.write("arm9.bin", self.chain())
        code, _, stderr = run([
            "--arm9", str(path), "--entry", hex(BASE),
            "--expect-sha1", "0" * 40, "--no-constructors",
        ])
        self.assertEqual(code, 2)
        self.assertIn("does not match --expect-sha1", stderr)

    def test_expect_sha1_match_is_accepted(self) -> None:
        data = self.chain()
        path = self.write("arm9.bin", data)
        digest = reach_closure.sha1_hex(data)
        code, stdout, stderr = run([
            "--arm9", str(path), "--entry", hex(BASE),
            "--expect-sha1", digest.upper(), "--no-constructors",
        ])
        self.assertEqual(code, 0, stderr)
        self.assertEqual(json.loads(stdout)["image_sha1"], digest)

    def test_cli_follows_the_table_by_default(self) -> None:
        data = image([
            (BASE + 0x00, BX_LR),
            (BASE + 0x20, BX_LR),
            (BASE + 0x80, BASE + 0x20),
            (BASE + 0x84, 0),
        ])
        path = self.write("arm9.bin", data)
        code, stdout, stderr = run([
            "--arm9", str(path), "--entry", hex(BASE),
            "--constructor-table", hex(BASE + 0x80),
        ])
        self.assertEqual(code, 0, stderr)
        result = json.loads(stdout)
        self.assertEqual(result["counts"]["functions"], 2)
        self.assertEqual(result["constructor_table"],
                         {"address": BASE + 0x80, "entries": 1})

    def test_cli_roots_reproduce_the_itcm_shape(self) -> None:
        # The ITCM is entered from six ARM9 sites and none is its base, so
        # the CLI must be able to seed them instead of starting at its own
        # byte (which is 1 function, not the 8-of-38 bank).
        data = image([
            (BASE + 0x00, BX_LR),
            (BASE + 0x20, BX_LR),
            (BASE + 0x40, BX_LR),
        ])
        path = self.write("arm9.bin", data)
        code, stdout, stderr = run([
            "--arm9", str(path), "--entry", hex(BASE),
            "--no-constructors",
            "--roots", f"{BASE + 0x40:#x},{BASE + 0x20:#x}",
        ])
        self.assertEqual(code, 0, stderr)
        result = json.loads(stdout)
        self.assertEqual(addresses(result), [BASE, BASE + 0x20, BASE + 0x40])
        self.assertEqual(result["roots"], [BASE + 0x20, BASE + 0x40])
        self.assertEqual(result["counts"]["max_depth"], 0)

    def test_cli_root_outside_the_image_is_refused(self) -> None:
        path = self.write("arm9.bin", self.chain())
        code, _, stderr = run([
            "--arm9", str(path), "--entry", hex(BASE),
            "--no-constructors", "--roots", hex(BASE + 0x1000),
        ])
        self.assertEqual(code, 2)
        self.assertIn("outside the image", stderr)

    def test_missing_image_is_refused(self) -> None:
        code, _, stderr = run(["--arm9", str(Path(self.tmp.name) / "none.bin")])
        self.assertEqual(code, 2)
        self.assertIn("cannot read image", stderr)

    def test_out_inside_repository_is_refused(self) -> None:
        path = self.write("arm9.bin", self.chain())
        out = ROOT / "reach-closure-test-output.json"
        existed = out.exists()
        try:
            code, _, stderr = run([
                "--arm9", str(path), "--entry", hex(BASE),
                "--out", str(out), "--no-constructors",
            ])
            self.assertEqual(code, 2)
            self.assertIn("refusing to write", stderr)
            self.assertFalse(out.exists())
        finally:
            if not existed and out.exists():
                out.unlink()


if __name__ == "__main__":
    unittest.main()
