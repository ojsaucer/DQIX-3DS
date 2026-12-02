import json
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "ctr016"))

import collect_arm9_symbols as collector  # noqa: E402


def sym(name: str, addr: int, size: int, mode: str = "arm", suffix: str = "") -> str:
    return f"{name} kind:function({mode},size=0x{size:x}) addr:0x{addr:08x}{suffix}"


BASE = [
    sym("func_0208d994", 0x0208D994, 0x54),
    sym("func_0208d9e8", 0x0208D9E8, 0x18),
    sym("func_0208da00", 0x0208DA00, 0x18, suffix=" local"),
]


class CollectionTests(unittest.TestCase):
    def collect(self, lines, **kwargs):
        kwargs.setdefault("min_selected", 0)
        kwargs.setdefault("max_selected", None)
        kwargs.setdefault("require_exclusions", False)
        return collector.collect_symbols("\n".join(lines) + "\n", **kwargs)

    def test_selects_known_seeds_and_preserves_schema(self):
        result = self.collect(BASE)
        self.assertEqual([f.addr for f in result.functions], [
            0x0208D994, 0x0208D9E8, 0x0208DA00
        ])
        manifest = result.manifest()
        self.assertEqual(manifest["source"], collector.SOURCE)
        self.assertEqual(manifest["arm9_sha1"], collector.ARM9_SHA1)
        self.assertEqual(manifest["load_address"], 0x02000000)
        self.assertEqual(manifest["size"], 0x000F4618)
        self.assertEqual(manifest["functions"], [
            {"name": "func_0208d994", "addr": 0x0208D994, "size": 0x54, "mode": "arm"},
            {"name": "func_0208d9e8", "addr": 0x0208D9E8, "size": 0x18, "mode": "arm"},
            {"name": "func_0208da00", "addr": 0x0208DA00, "size": 0x18, "mode": "arm"},
        ])
        self.assertTrue(all(isinstance(f["addr"], int) for f in manifest["functions"]))
        self.assertTrue(all(isinstance(f["size"], int) for f in manifest["functions"]))

    def test_rejects_thumb_zero_and_out_of_range(self):
        result = self.collect([
            *BASE,
            sym("thumb_func", 0x0208D800, 0x4, mode="thumb"),
            sym("zero_func", 0x0208D804, 0),
            sym("past_end", collector.LOAD_ADDRESS + collector.ARM9_SIZE - 4, 8),
        ])
        reasons = {r.name: r.reason for r in result.rejections}
        self.assertEqual(reasons["thumb_func"], "thumb function")
        self.assertEqual(reasons["zero_func"], "zero-size function")
        self.assertEqual(reasons["past_end"], "outside ARM9 image")

    def test_rejects_data_and_malformed_rows(self):
        result = self.collect([
            *BASE,
            "BuildInfo kind:data(any) addr:0x0208d000",
            "Bad kind:function(arm,size=wat) addr:0x0208d004",
        ])
        reasons = {r.name: r.reason for r in result.rejections}
        self.assertEqual(reasons["BuildInfo"], "data symbol")
        self.assertEqual(reasons["Bad"], "malformed function")

    def test_excludes_known_data_in_code_extents(self):
        result = self.collect([
            *BASE,
            sym("func_0208ca00", 0x0208CA00, 0x108),
            sym("func_0208cfcc", 0x0208CFCC, 0x374),
            sym("func_0208e0c4", 0x0208E0C4, 0x1FC),
        ])
        selected = [f.addr for f in result.functions]
        self.assertEqual(selected, [0x0208D994, 0x0208D9E8, 0x0208DA00])
        self.assertEqual(
            [(extent.name, extent.addr) for extent in result.unsupported],
            [
                ("func_0208ca00", 0x0208CA00),
                ("func_0208cfcc", 0x0208CFCC),
                ("func_0208e0c4", 0x0208E0C4),
            ],
        )
        self.assertEqual(len(result.manifest()["unsupported"]), 3)

    def test_unsupported_extent_table_is_explicit_and_complete(self):
        self.assertEqual(len(collector.UNSUPPORTED_EXTENTS), 20)
        for addr, reason in collector.UNSUPPORTED_EXTENTS.items():
            self.assertTrue(0x0208C000 <= addr < 0x0208E800)
            self.assertIn("no branch target", reason)
            self.assertIn("PC-relative load", reason)

    def test_missing_known_exclusion_fails_loudly(self):
        with self.assertRaisesRegex(
            collector.CollectionError, "known unsupported extents were not found"
        ):
            self.collect(BASE, require_exclusions=True)

    def test_rejects_overlap_with_recorded_reason(self):
        result = self.collect([
            *BASE,
            sym("overlapping", 0x0208D9F0, 0x10),
        ])
        overlap = [r for r in result.rejections if r.name == "overlapping"]
        self.assertEqual(len(overlap), 1)
        self.assertIn("overlap with func_0208d9e8", overlap[0].reason)
        self.assertNotIn(0x0208D9F0, [f.addr for f in result.functions])

    def test_delink_text_range_is_enforced(self):
        result = self.collect([
            *BASE,
            sym("outside_text", 0x0208D700, 0x10),
        ], delinks_text="    .text start:0x0208d994 end:0x0208da18\n")
        reasons = {r.name: r.reason for r in result.rejections}
        self.assertEqual(reasons["outside_text"], "outside delink .text range")
        self.assertEqual(len(result.functions), 3)

    def test_missing_known_seed_fails_loudly(self):
        with self.assertRaises(collector.CollectionError):
            self.collect(BASE[1:])

    def test_target_count_is_enforced(self):
        with self.assertRaises(collector.CollectionError):
            self.collect(BASE, min_selected=32, max_selected=64)

    def test_manifest_regeneration_is_deterministic(self):
        first = collector.manifest_json(self.collect(BASE))
        second = collector.manifest_json(self.collect(BASE))
        self.assertEqual(first, second)
        self.assertTrue(first.endswith("\n"))
        parsed = json.loads(first)
        addrs = [f["addr"] for f in parsed["functions"]]
        self.assertEqual(addrs, sorted(addrs))

    def test_checked_in_manifest_matches_expected_shape(self):
        path = ROOT / "tools" / "ctr016" / "arm9_wide_seeds.json"
        manifest = json.loads(path.read_text(encoding="utf-8"))
        self.assertEqual(manifest["source"], collector.SOURCE)
        self.assertEqual(manifest["load_address"], 0x02000000)
        self.assertEqual(manifest["size"], 0x000F4618)
        self.assertEqual(len(manifest["functions"]), 27)
        self.assertEqual(manifest["functions"][0]["addr"], 0x0208CF98)
        self.assertEqual(manifest["functions"][-1]["addr"], 0x0208E7D0)
        self.assertEqual(
            [(f["addr"], f["size"]) for f in manifest["functions"]
             if f["addr"] in (0x0208D994, 0x0208D9E8)],
            [(0x0208D994, 0x54), (0x0208D9E8, 0x18)],
        )
        self.assertEqual(len(manifest["unsupported"]), 20)
        unsupported = {entry["addr"] for entry in manifest["unsupported"]}
        self.assertEqual(unsupported, set(collector.UNSUPPORTED_EXTENTS))
        self.assertFalse(
            unsupported & {entry["addr"] for entry in manifest["functions"]}
        )
        for left, right in zip(manifest["functions"], manifest["functions"][1:]):
            self.assertLessEqual(left["addr"] + left["size"], right["addr"])


if __name__ == "__main__":
    unittest.main()
