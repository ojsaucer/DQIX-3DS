"""Cross-image closure: `--load` joins a second image to the ARM9 walk.

These tests use synthetic ARM bodies only. The real-image run is a command, not
a fixture: `build/tmp/extract-usa/arm9/arm9.bin` plus an overlay binary is the
owner's extracted data and never a tracked fixture.
"""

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
OTHER = 0x02100000
# `pop {pc}` is not a terminator for the shared decoder, so bodies end with
# the register return form it does recognise.
BX_LR = 0xE12FFF1E


def branch(addr: int, target: int, link: bool = False) -> int:
    offset = ((target - addr - 8) >> 2) & 0x00FFFFFF
    return 0xEA000000 | (0x01000000 if link else 0) | offset


def image_at(base: int, instructions, size: int = 0x100) -> bytes:
    data = bytearray(size)
    for addr, word in instructions:
        offset = addr - base
        data[offset:offset + 4] = struct.pack("<I", word)
    return bytes(data)


def overlay(name: str, base: int, data: bytes) -> dict:
    return {"name": name, "load_address": base, "image": data}


def multi(main: bytes, overlays, entry: int = BASE, depth: int = 12) -> dict:
    return reach_closure.build_manifest(
        main, BASE, entry, depth, None, constructor_table=None,
        regions=(), roots=(), extra_images=tuple(overlays),
    )


def addresses(result: dict) -> list[int]:
    return [function["addr"] for function in result["functions"]]


class CrossImageTests(unittest.TestCase):
    def test_cross_image_call_is_followed(self) -> None:
        main = image_at(BASE, [
            (BASE + 0x00, branch(BASE + 0x00, OTHER)),
            (BASE + 0x04, BX_LR),
        ])
        extra = image_at(OTHER, [(OTHER + 0x00, BX_LR)])
        result = multi(main, [overlay("ov030", OTHER, extra)])

        self.assertEqual(addresses(result), [BASE, OTHER])
        self.assertEqual(result["cross_image_edges"], [{
            "from": BASE,
            "from_image": "arm9",
            "to": OTHER,
            "to_image": "ov030",
        }])
        self.assertEqual([item["name"] for item in result["loaded_images"]],
                         ["arm9", "ov030"])
        self.assertEqual(result["unloaded_targets"]["count"], 0)
        self.assertEqual(result["unloaded_targets"]["targets"], [])

    def test_unloaded_target_is_named_not_guessed(self) -> None:
        main = image_at(BASE, [
            (BASE + 0x00, branch(BASE + 0x00, OTHER)),
            (BASE + 0x04, BX_LR),
        ])
        # No image is loaded at OTHER, so the only honest answer is its
        # address and the edge that pointed at it.
        result = reach_closure.build_manifest(
            main, BASE, BASE, 12, None, constructor_table=None,
            regions=(), roots=(),
        )
        self.assertEqual(addresses(result), [BASE])
        self.assertNotIn("loaded_images", result)
        self.assertNotIn("cross_image_edges", result)
        self.assertNotIn("unloaded_targets", result)

        loaded = multi(main, [overlay("ov030", OTHER, image_at(
            OTHER, [(OTHER + 0x00, BX_LR)]))])
        self.assertEqual(loaded["unloaded_targets"]["count"], 0)

        # Load the overlay somewhere else: the target now has no bytes.
        elsewhere = multi(main, [overlay("ov031", OTHER + 0x2000,
                                        image_at(OTHER, [(OTHER, BX_LR)]))])
        self.assertEqual(addresses(elsewhere), [BASE])
        self.assertEqual(elsewhere["unloaded_targets"]["count"], 1)
        self.assertEqual(elsewhere["unloaded_targets"]["targets"], [{
            "addr": OTHER,
            "from": BASE,
            "depth": 1,
        }])
        self.assertEqual(elsewhere["cross_image_edges"], [])

    def test_overlapping_load_is_refused(self) -> None:
        main = image_at(BASE, [(BASE + 0x00, BX_LR)])
        with self.assertRaises(reach_closure.ClosureError) as caught:
            multi(main, [overlay("ov030", BASE + 0x80,
                                 image_at(BASE + 0x80,
                                          [(BASE + 0x80, BX_LR)]))])
        self.assertIn("overlaps", str(caught.exception))

    def test_overlapping_loads_are_refused(self) -> None:
        main = image_at(BASE, [(BASE + 0x00, BX_LR)])
        first = overlay("ov030", OTHER, image_at(OTHER, [(OTHER, BX_LR)]))
        second = overlay("ov031", OTHER + 0x40,
                         image_at(OTHER + 0x40, [(OTHER + 0x40, BX_LR)]))
        with self.assertRaises(reach_closure.ClosureError) as caught:
            multi(main, [first, second])
        self.assertIn("ov031", str(caught.exception))

    def test_unaligned_load_is_refused(self) -> None:
        main = image_at(BASE, [(BASE + 0x00, BX_LR)])
        with self.assertRaises(reach_closure.ClosureError) as caught:
            multi(main, [overlay("ov030", OTHER + 2,
                                 image_at(OTHER + 2, [(OTHER + 2, BX_LR)]))])
        self.assertIn("4-byte aligned", str(caught.exception))

    def test_duplicate_image_name_is_refused(self) -> None:
        main = image_at(BASE, [(BASE + 0x00, BX_LR)])
        first = overlay("ov030", OTHER, image_at(OTHER, [(OTHER, BX_LR)]))
        second = overlay("ov030", OTHER + 0x200,
                         image_at(OTHER + 0x200,
                                  [(OTHER + 0x200, BX_LR)]))
        with self.assertRaises(reach_closure.ClosureError) as caught:
            multi(main, [first, second])
        self.assertIn("used twice", str(caught.exception))

    def test_too_many_images_are_refused(self) -> None:
        main = image_at(BASE, [(BASE + 0x00, BX_LR)])
        extras = [overlay(f"ov{index:03d}", OTHER + index * 0x100,
                          image_at(OTHER + index * 0x100,
                                   [(OTHER + index * 0x100, BX_LR)]))
                  for index in range(reach_closure.MAX_LOADED_IMAGES + 1)]
        with self.assertRaises(reach_closure.ClosureError) as caught:
            multi(main, extras)
        self.assertIn("at most", str(caught.exception))


class CliTests(unittest.TestCase):
    def test_load_flag_reports_cross_image_edges(self) -> None:
        main = image_at(BASE, [
            (BASE + 0x00, branch(BASE + 0x00, OTHER)),
            (BASE + 0x04, BX_LR),
        ])
        extra = image_at(OTHER, [(OTHER + 0x00, BX_LR)])
        with tempfile.TemporaryDirectory() as directory:
            tree = Path(directory)
            main_path = tree / "arm9.bin"
            main_path.write_bytes(main)
            overlay_path = tree / "ov030.bin"
            overlay_path.write_bytes(extra)
            out_path = tree / "reach.json"
            stdout = io.StringIO()
            stderr = io.StringIO()
            with contextlib.redirect_stdout(stdout), \
                    contextlib.redirect_stderr(stderr):
                code = reach_closure.main([
                    "--arm9", str(main_path),
                    "--entry", f"{BASE:#x}",
                    "--load", f"{OTHER:#x}:{overlay_path}",
                    "--no-constructors",
                    "--out", str(out_path),
                ])
            self.assertEqual(code, 0, stderr.getvalue())
            manifest = json.loads(out_path.read_text(encoding="utf-8"))
            self.assertEqual(manifest["counts"]["functions"], 2)
            self.assertEqual(len(manifest["cross_image_edges"]), 1)
            self.assertEqual(manifest["loaded_images"][1]["name"], "ov030")
            self.assertIn("cross-image edges 1", stdout.getvalue())


if __name__ == "__main__":
    unittest.main()
