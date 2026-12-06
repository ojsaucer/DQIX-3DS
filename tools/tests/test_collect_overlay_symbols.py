import contextlib
import hashlib
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "ctr016"))

import collect_overlay_symbols  # noqa: E402
import gen_wide_bank  # noqa: E402

LOAD = 0x02151860
SIZE = 0x60


def arm(name: str, addr: int, size: int) -> str:
    return f"{name} kind:function(arm,size=0x{size:X}) addr:0x{addr:08X}\n"


class OverlaySelectionTests(unittest.TestCase):
    def test_valid_rows_are_sorted_and_manifest_loads(self) -> None:
        text = (arm("second", LOAD + 0x20, 0x20)
                + arm("first", LOAD, 0x20)
                + "data_word kind:data(word) addr:0x%08X\n" % (LOAD + 0x40))
        selection = collect_overlay_symbols.collect(text, LOAD, SIZE)
        self.assertEqual([item.name for item in selection.functions],
                         ["first", "second"])
        self.assertEqual(selection.skipped, 0)
        payload = json.loads(collect_overlay_symbols.manifest_json(
            selection.functions, source="synthetic overlay",
            load_address=LOAD, size=SIZE, image_sha1="a" * 40,
            image_sha256="b" * 64))
        self.assertEqual(payload["load_address"], LOAD)
        self.assertEqual(payload["size"], SIZE)
        self.assertEqual(payload["arm9_sha1"], "a" * 40)
        self.assertEqual(payload["skipped_functions"], 0)
        self.assertEqual(len(payload["functions"]), 2)
        # The emitted manifest must be the shape gen_wide_bank validates.
        normalized = gen_wide_bank.validate_manifest(payload, entry=LOAD)
        self.assertEqual([row["name"] for row in normalized["functions"]],
                         ["first", "second"])
        self.assertEqual(normalized["load_address"], LOAD)

    def test_rows_past_the_image_end_are_skipped(self) -> None:
        # An overlay's `.bss` symbols lie past `ram_size`; they hold no file
        # bytes, so they are counted, never banked.
        text = arm("first", LOAD, 0x20) + arm("bss_row", LOAD + SIZE, 0x20)
        selection = collect_overlay_symbols.collect(text, LOAD, SIZE)
        self.assertEqual([item.name for item in selection.functions], ["first"])
        self.assertEqual(selection.skipped, 1)

    def test_straddling_row_is_refused(self) -> None:
        text = arm("straddle", LOAD + SIZE - 0x10, 0x20)
        with self.assertRaisesRegex(collect_overlay_symbols.CollectError,
                                    "straddles the end"):
            collect_overlay_symbols.collect(text, LOAD, SIZE)

    def test_thumb_rows_keep_their_mode(self) -> None:
        # Overlay 31 mixes thumb code; the mode is carried, never relabelled.
        text = (f"thumb_fn kind:function(thumb,size=0x1E) "
                f"addr:0x{LOAD + 2:08X}\n" + arm("arm_fn", LOAD + 0x20, 0x20))
        selection = collect_overlay_symbols.collect(text, LOAD, SIZE)
        self.assertEqual([(item.name, item.mode) for item in selection.functions],
                         [("thumb_fn", "thumb"), ("arm_fn", "arm")])
        payload = json.loads(collect_overlay_symbols.manifest_json(
            selection.functions, source="synthetic overlay",
            load_address=LOAD, size=SIZE, image_sha1="a" * 40,
            image_sha256="b" * 64))
        self.assertEqual(payload["functions"][0]["mode"], "thumb")
        normalized = gen_wide_bank.validate_manifest(payload, entry=LOAD + 0x20)
        self.assertEqual(normalized["functions"][0]["mode"], "thumb")

    def test_thumb_row_with_an_odd_address_is_refused(self) -> None:
        text = (f"odd_fn kind:function(thumb,size=0x20) "
                f"addr:0x{LOAD + 1:08X}\n")
        with self.assertRaisesRegex(collect_overlay_symbols.CollectError,
                                    "2-byte-aligned thumb extent"):
            collect_overlay_symbols.collect(text, LOAD, SIZE)

    def test_overlap_is_refused_naming_both(self) -> None:
        text = arm("first", LOAD, 0x20) + arm("second", LOAD + 0x10, 0x20)
        with self.assertRaisesRegex(collect_overlay_symbols.CollectError,
                                    "first and second overlap"):
            collect_overlay_symbols.collect(text, LOAD, SIZE)

    def test_empty_selection_is_refused(self) -> None:
        with self.assertRaisesRegex(collect_overlay_symbols.CollectError,
                                    "no functions selected"):
            collect_overlay_symbols.collect("", LOAD, SIZE)

    def test_misaligned_size_is_refused(self) -> None:
        text = arm("odd", LOAD, 0x22)
        with self.assertRaisesRegex(collect_overlay_symbols.CollectError,
                                    "4-byte-aligned arm extent"):
            collect_overlay_symbols.collect(text, LOAD, SIZE)

    def test_runtime_load_requires_alignment(self) -> None:
        text = arm("first", LOAD, 0x20)
        with self.assertRaisesRegex(collect_overlay_symbols.CollectError,
                                    "load address must be 4-byte aligned"):
            collect_overlay_symbols.collect(text, LOAD + 2, SIZE)

    def test_output_inside_references_is_refused(self) -> None:
        target = collect_overlay_symbols.REFERENCES / "overlay-seeds-test.json"
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            symbols = root / "symbols.txt"
            image = root / "ov000.bin"
            symbols.write_text(arm("first", LOAD, 0x20), encoding="utf-8")
            image.write_bytes(b"\x00" * SIZE)
            with contextlib.redirect_stdout(io.StringIO()), \
                    contextlib.redirect_stderr(io.StringIO()):
                status = collect_overlay_symbols.main([
                    "--symbols", str(symbols), "--image", str(image),
                    "--load-address", hex(LOAD), "--output", str(target),
                ])
        self.assertEqual(status, 2)
        self.assertFalse(target.exists())

    def test_cli_writes_a_manifest_bound_to_the_image(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            symbols = root / "symbols.txt"
            image = root / "ov000.bin"
            out = root / "seeds.json"
            symbols.write_text(
                arm("first", LOAD, 0x20) + arm("second", LOAD + 0x20, 0x20)
                + arm("bss_row", LOAD + SIZE, 0x20),
                encoding="utf-8")
            image.write_bytes(b"\x00" * SIZE)
            with contextlib.redirect_stdout(io.StringIO()):
                status = collect_overlay_symbols.main([
                    "--symbols", str(symbols), "--image", str(image),
                    "--load-address", hex(LOAD), "--output", str(out),
                ])
            self.assertEqual(status, 0)
            payload = json.loads(out.read_text(encoding="utf-8"))
            self.assertEqual(payload["arm9_sha1"],
                             hashlib.sha1(image.read_bytes()).hexdigest())
            self.assertEqual(payload["image_sha256"],
                             hashlib.sha256(image.read_bytes()).hexdigest())
            self.assertEqual(payload["skipped_functions"], 1)


    def test_thumb_function_is_accepted_and_rendered(self) -> None:
        payload = {
            "arm9_sha1": "a" * 40,
            "load_address": LOAD,
            "size": SIZE,
            "functions": [
                {"name": "thumb_fn", "addr": LOAD + 2, "size": 0x1E,
                 "mode": "thumb"},
            ],
        }
        manifest = gen_wide_bank.validate_manifest(payload, entry=LOAD + 2)
        self.assertEqual(manifest["functions"][0]["mode"], "thumb")
        rendered = gen_wide_bank.render_config(manifest, LOAD + 2)
        self.assertIn('mode = "thumb"', rendered)

    def test_non_c_symbol_is_mapped_and_recorded(self) -> None:
        # Overlay 33's init symbol is not a C identifier; it is mapped to a
        # stable name and the original is kept in the manifest and config.
        payload = {
            "arm9_sha1": "a" * 40,
            "load_address": LOAD,
            "size": SIZE,
            "functions": [
                {"name": "__sinit_Ov33BackgroundLoader.cpp", "addr": LOAD,
                 "size": 0x20, "mode": "arm"},
            ],
        }
        manifest = gen_wide_bank.validate_manifest(payload, entry=LOAD)
        row = manifest["functions"][0]
        self.assertEqual(row["name"], "__sinit_Ov33BackgroundLoader_cpp")
        self.assertEqual(row["original_name"],
                         "__sinit_Ov33BackgroundLoader.cpp")
        rendered = gen_wide_bank.render_config(manifest, LOAD)
        self.assertIn(
            'note = "decomp symbol __sinit_Ov33BackgroundLoader.cpp"',
            rendered)

    def test_two_symbols_may_not_share_one_c_name(self) -> None:
        payload = {
            "arm9_sha1": "a" * 40,
            "load_address": LOAD,
            "size": SIZE,
            "functions": [
                {"name": "a.b", "addr": LOAD, "size": 0x20, "mode": "arm"},
                {"name": "a_b", "addr": LOAD + 0x20, "size": 0x20,
                 "mode": "arm"},
            ],
        }
        with self.assertRaisesRegex(gen_wide_bank.ManifestError,
                                    "both map to the C identifier"):
            gen_wide_bank.validate_manifest(payload, entry=LOAD)


BX_LR = 0xE12FFF1E
NOP = 0xE1A00000


def ldr_pc(offset_words: int) -> int:
    """`ldr r0, [pc, #4*offset_words]`."""
    return 0xE59F0000 | (offset_words & 0xFFF)


def branch(offset_words: int) -> int:
    return 0xEA000000 | (offset_words & 0xFFFFFF)


def pool_image(*, branch_into_pool: bool = False,
               loads: bool = True) -> bytes:
    """One 0x30-byte ARM extent: code, a return, then a 4-word pool.

    The pool words are SHA-1 constants, which decode as `bpl`/`bgt`/`svc`/
    `bgt` — overlay 31's exact trap: the last control transfer by decode is
    a pool word, so the real return at 0x1C owns the tail only when the
    tail is derived from what the code loads.
    """

    image = bytearray(0x30)

    def put(offset: int, word: int) -> None:
        image[offset:offset + 4] = word.to_bytes(4, "little")

    if loads:
        # 0x20/0x24/0x28/0x2C: pc+8 + 0x18 from 0x00/0x04/0x08/0x0C.
        put(0x00, ldr_pc(0x18))
        put(0x04, ldr_pc(0x18))
        put(0x08, ldr_pc(0x18))
        put(0x0C, ldr_pc(0x18))
    put(0x10, branch(3) if branch_into_pool else NOP)
    put(0x14, NOP)
    put(0x18, NOP)
    put(0x1C, BX_LR)
    put(0x20, 0x5A827999)
    put(0x24, 0x6ED9EBA1)
    put(0x28, 0x8F1BBCDC)
    put(0x2C, 0xCA62C1D6)
    return bytes(image)


def single(text: str, image: bytes) -> tuple[collect_overlay_symbols.Selection,
                                            tuple]:
    selection = collect_overlay_symbols.collect(text, LOAD, len(image))
    tails = collect_overlay_symbols.derive_tails(
        selection.functions, image, LOAD)
    return selection, tails


class OverlayTailTests(unittest.TestCase):
    """Data in code is derived from the overlay image, never hand-recorded."""

    def test_pool_after_a_return_is_a_declared_tail(self) -> None:
        image = pool_image()
        selection, tails = single(arm("first", LOAD, 0x30), image)
        self.assertEqual(len(tails), 1)
        tail = tails[0]
        self.assertEqual((tail.name, tail.addr, tail.size), ("first", LOAD, 0x30))
        self.assertEqual(
            tail.reason,
            f"post-return literal pool 0x{LOAD + 0x20:08X}-0x{LOAD + 0x2F:08X} "
            "(4 PC-relative load targets; no branch target)")
        self.assertIsNotNone(gen_wide_bank.TAIL_RE.fullmatch(tail.reason))
        functions, kept, omitted = collect_overlay_symbols.bankable(
            collect_overlay_symbols.Selection(
                selection.functions, selection.skipped, tails))
        self.assertEqual((len(functions), len(kept), omitted), (1, 1, 0))
        payload = json.loads(collect_overlay_symbols.manifest_json(
            functions, source="synthetic overlay", load_address=LOAD,
            size=len(image), image_sha1="a" * 40, image_sha256="b" * 64,
            tails=kept))
        self.assertEqual(payload["unsupported"], [tail.manifest()])
        manifest = gen_wide_bank.validate_manifest(payload, entry=LOAD)
        self.assertEqual(manifest["functions"][0]["code_size"], 0x20)

    def test_branch_into_the_pool_refuses_the_overlay(self) -> None:
        image = pool_image(branch_into_pool=True)
        selection = collect_overlay_symbols.collect(
            arm("first", LOAD, 0x30), LOAD, len(image))
        with self.assertRaisesRegex(collect_overlay_symbols.CollectError,
                                    "a data-in-code pool is code here"):
            collect_overlay_symbols.derive_tails(selection.functions, image, LOAD)

    def test_an_unreferenced_pool_has_no_tail(self) -> None:
        # No load reaches the constants, so they are assumed data and no
        # tail is claimed; the extent is left exactly as it was before.
        image = pool_image(loads=False)
        _, tails = single(arm("first", LOAD, 0x30), image)
        self.assertEqual(tails, ())

    def test_a_non_c_name_tail_carries_the_mapped_name(self) -> None:
        image = pool_image()
        selection, tails = single("__sinit_Ov33BackgroundLoader.cpp "
                                 f"kind:function(arm,size=0x30) addr:0x{LOAD:08X}\n",
                                 image)
        self.assertEqual(tails[0].name, "__sinit_Ov33BackgroundLoader_cpp")
        self.assertEqual(tails[0].original,
                         "__sinit_Ov33BackgroundLoader.cpp")
        functions, kept, _ = collect_overlay_symbols.bankable(
            collect_overlay_symbols.Selection(
                selection.functions, selection.skipped, tails))
        payload = json.loads(collect_overlay_symbols.manifest_json(
            functions, source="synthetic overlay", load_address=LOAD,
            size=len(image), image_sha1="a" * 40, image_sha256="b" * 64,
            tails=kept))
        gen_wide_bank.validate_manifest(payload, entry=LOAD)


if __name__ == "__main__":
    unittest.main()
