"""Batch seeding rules that no single batch may break.

Two of them are about the manifest the emitter reads: an overlap is refused, and
an escape whose target a new batch has just banked is dropped (the emitter
rejects the manifest as an inter-function branch otherwise).
"""

import json
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "ctr016"))

import seed_batch  # noqa: E402


class OverlapTest(unittest.TestCase):
    def test_a_contained_extent_counts_as_an_overlap(self):
        existing = [{"addr": 0x02001000, "size": 0x40}]
        self.assertIsNotNone(seed_batch.overlaps(existing, 0x02001010, 0x10))

    def test_the_same_address_is_not_an_overlap_with_itself(self):
        existing = [{"addr": 0x02001000, "size": 0x40}]
        self.assertIsNone(seed_batch.overlaps(existing, 0x02001000, 0x40))

    def test_a_touching_extent_is_not_an_overlap(self):
        existing = [{"addr": 0x02001000, "size": 0x40}]
        self.assertIsNone(seed_batch.overlaps(existing, 0x02001040, 0x8))


class BranchGuardTest(unittest.TestCase):
    """A batch is only written when the emitter would accept it."""

    BASE = 0x02000000

    def _manifest(self):
        return {"load_address": self.BASE, "size": 0x1000, "functions": [],
                "escapes": []}

    def _image(self, words):
        return b"".join(w.to_bytes(4, "little") for w in words)

    def test_a_branch_out_of_the_batch_drops_that_candidate(self):
        # B #0x800: leaves the 8-byte candidate and touches nothing banked.
        image = self._image([0xEA0001FE, 0xE12FFF1E])
        chosen = [{"name": "leaky", "addr": self.BASE, "size": 8,
                   "mode": "arm", "depth": 0}]
        self.assertEqual(seed_batch.keep_branch_safe(image, self._manifest(),
                                                     chosen), [])

    def test_a_self_contained_candidate_is_kept(self):
        image = self._image([0xE1A00000, 0xE12FFF1E])
        chosen = [{"name": "ok", "addr": self.BASE, "size": 8,
                   "mode": "arm", "depth": 0}]
        kept = seed_batch.keep_branch_safe(image, self._manifest(), chosen)
        self.assertEqual([item["name"] for item in kept], ["ok"])


class EscapePruneTest(unittest.TestCase):
    def _apply(self, manifest, batch):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "seeds.json"
            path.write_text(json.dumps(manifest))
            seed_batch.apply_batch(path, batch, "test", 0x02000000, 1, True)
            return json.loads(path.read_text())

    def test_an_escape_into_a_banked_extent_is_dropped(self):
        manifest = {
            "functions": [],
            "escapes": [
                {"name": "a", "target": 0x0200CAB0},
                {"name": "b", "target": 0x0200FFF0},
            ],
        }
        batch = [{"name": "f", "addr": 0x0200CAB0, "size": 0x40, "mode": "arm",
                  "depth": 0}]
        out = self._apply(manifest, batch)
        self.assertEqual([e["name"] for e in out["escapes"]], ["b"])

    def test_an_escape_outside_every_banked_extent_is_kept(self):
        manifest = {"functions": [], "escapes": [{"name": "a",
                                                  "target": 0x0200CAB0}]}
        out = self._apply(manifest, [])
        self.assertEqual([e["name"] for e in out["escapes"]], ["a"])


if __name__ == "__main__":
    unittest.main()
