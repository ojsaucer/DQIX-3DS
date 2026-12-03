import hashlib
import json
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "ctr016"))

import check_tail_exclusions as tail  # noqa: E402

LOAD = 0x02000000
REASON = (
    "post-return literal pool 0x02000008-0x0200000B "
    "(1 PC-relative load target; no branch target)"
)
BRANCH_REASON = (
    "post-branch literal pool 0x02000008-0x0200000B "
    "(1 PC-relative load target; no branch target)"
)


def put32(image: bytearray, address: int, word: int) -> None:
    image[address - LOAD : address - LOAD + 4] = word.to_bytes(4, "little")


def make_image(words: list[int], size: int = 0x10) -> bytes:
    image = bytearray(size)
    for index, word in enumerate(words):
        put32(image, LOAD + index * 4, word)
    return bytes(image)


def make_manifest(
    reason: str = REASON,
    addr: int = LOAD,
    size: int = 0x0C,
    image: bytes | None = None,
) -> dict:
    if image is None:
        image = make_image([0xE59F0000, 0xE12FFF1E], size)
    return {
        "load_address": LOAD,
        "arm9_sha1": hashlib.sha1(image).hexdigest(),
        "unsupported": [
            {"name": "func_test", "addr": addr, "size": size, "reason": reason}
        ],
    }


class TailAuditTests(unittest.TestCase):
    def run_manifest(self, manifest: dict, image: bytes) -> tail.AuditResult:
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            manifest_path = root / "seeds.json"
            image_path = root / "arm9.bin"
            manifest_path.write_text(json.dumps(manifest), encoding="utf-8")
            image_path.write_bytes(image)
            return tail.audit(manifest_path, image_path)

    def test_valid_post_return_pool(self):
        image = make_image([0xE59F0000, 0xE12FFF1E], 0x0C)
        result = self.run_manifest(make_manifest(image=image), image)
        self.assertEqual(result.extents, 1)
        self.assertEqual(result.passed, 1)
        self.assertEqual(result.failures, ())

    def test_valid_post_branch_pool(self):
        # ldr r1,[pc,#0] reads the tail word 0x02000100; bx r1 leaves the
        # function, so the pool is unreachable.
        image = make_image([0xE59F1000, 0xE12FFF11, 0x02000100, 0xE1A00000], 0x10)
        manifest = make_manifest(reason=BRANCH_REASON, size=0x10, image=image)
        result = self.run_manifest(manifest, image)
        self.assertEqual(result.passed, 1)
        self.assertEqual(result.failures, ())

    def test_rejects_post_branch_target_inside_function(self):
        image = make_image([0xE59F1000, 0xE12FFF11, 0x02000004, 0xE1A00000], 0x10)
        manifest = make_manifest(reason=BRANCH_REASON, size=0x10, image=image)
        result = self.run_manifest(manifest, image)
        self.assertEqual(result.passed, 0)
        self.assertIn("lies inside the function", result.failures[0])

    def test_rejects_post_branch_without_branch(self):
        image = make_image([0xE59F1000, 0xE1A00000, 0x02000100, 0xE1A00000], 0x10)
        manifest = make_manifest(reason=BRANCH_REASON, size=0x10, image=image)
        result = self.run_manifest(manifest, image)
        self.assertEqual(result.passed, 0)
        self.assertIn("is not a BX register branch", result.failures[0])

    def test_rejects_post_branch_unloaded_register(self):
        image = make_image([0xE59F0000, 0xE12FFF11, 0x02000100, 0xE1A00000], 0x10)
        manifest = make_manifest(reason=BRANCH_REASON, size=0x10, image=image)
        result = self.run_manifest(manifest, image)
        self.assertEqual(result.passed, 0)
        self.assertIn("which no PC-relative load", result.failures[0])

    def test_rejects_missing_literal_load(self):
        image = make_image([0xE1A00000, 0xE12FFF1E], 0x0C)
        result = self.run_manifest(make_manifest(image=image), image)
        self.assertEqual(result.passed, 0)
        self.assertIn("no PC-relative literal load", result.failures[0])

    def test_rejects_missing_return(self):
        image = make_image([0xE59F0000, 0xE1A00000], 0x0C)
        result = self.run_manifest(make_manifest(image=image), image)
        self.assertEqual(result.passed, 0)
        self.assertIn("is not a return", result.failures[0])

    def test_rejects_direct_branch_into_tail(self):
        image = make_image(
            [0xE59F0000, 0xEA000000, 0xE12FFF1E],
            0x10,
        )
        manifest = make_manifest(
            reason=(
                "post-return literal pool 0x0200000C-0x0200000F "
                "(1 PC-relative load target; no branch target)"
            ),
            size=0x10,
            image=image,
        )
        result = self.run_manifest(manifest, image)
        self.assertEqual(result.passed, 0)
        self.assertIn("targets tail", result.failures[0])

    def test_rejects_external_branch_into_tail(self):
        image = bytearray(0x30)
        put32(image, LOAD, 0xE59F0000)
        put32(image, LOAD + 4, 0xE12FFF1E)
        # At 0x02000020: B 0x02000008.
        put32(image, LOAD + 0x20, 0xEAFFFFF8)
        manifest = make_manifest(image=bytes(image))
        result = self.run_manifest(manifest, bytes(image))
        self.assertEqual(result.passed, 0)
        self.assertIn("external branch", result.failures[0])

    def test_rejects_unresolved_register_branch(self):
        image = make_image(
            [0xE59F0000, 0xE12FFF10, 0xE12FFF1E],
            0x10,
        )
        manifest = make_manifest(
            reason=(
                "post-return literal pool 0x0200000C-0x0200000F "
                "(1 PC-relative load target; no branch target)"
            ),
            size=0x10,
            image=image,
        )
        result = self.run_manifest(manifest, image)
        self.assertEqual(result.passed, 0)
        self.assertIn("unresolved register branch", result.failures[0])

    def test_rejects_tail_outside_function(self):
        image = make_image([0xE59F0000, 0xE12FFF1E], 0x0C)
        manifest = make_manifest(
            reason=(
                "post-return literal pool 0x02000020-0x02000023 "
                "(1 PC-relative load target; no branch target)"
            ),
            image=image,
        )
        result = self.run_manifest(manifest, image)
        self.assertEqual(result.passed, 0)
        self.assertIn("outside the function", result.failures[0])

    def test_rejects_wrong_literal_count(self):
        image = make_image([0xE59F0000, 0xE12FFF1E], 0x0C)
        manifest = make_manifest(
            reason=(
                "post-return literal pool 0x02000008-0x0200000B "
                "(2 PC-relative load targets; no branch target)"
            ),
            image=image,
        )
        result = self.run_manifest(manifest, image)
        self.assertEqual(result.passed, 0)
        self.assertIn("reason says 2", result.failures[0])

    def test_rejects_malformed_reason(self):
        image = make_image([0xE59F0000, 0xE12FFF1E], 0x0C)
        manifest = make_manifest(reason="post-return data", image=image)
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            manifest_path = root / "seeds.json"
            image_path = root / "arm9.bin"
            manifest_path.write_text(json.dumps(manifest), encoding="utf-8")
            image_path.write_bytes(image)
            with self.assertRaisesRegex(tail.TailAuditError, "not an auditable"):
                tail.audit(manifest_path, image_path)

    def test_rejects_wrong_arm9_hash(self):
        image = make_image([0xE59F0000, 0xE12FFF1E], 0x0C)
        manifest = make_manifest(image=image)
        manifest["arm9_sha1"] = "0" * 40
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            manifest_path = root / "seeds.json"
            image_path = root / "arm9.bin"
            manifest_path.write_text(json.dumps(manifest), encoding="utf-8")
            image_path.write_bytes(image)
            with self.assertRaisesRegex(tail.TailAuditError, "SHA-1"):
                tail.audit(manifest_path, image_path)


if __name__ == "__main__":
    unittest.main()
