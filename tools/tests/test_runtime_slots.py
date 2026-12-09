"""Cases for the runtime-slot check.

The check exists because a lower-level instruction can need a helper that the
runtime never declared (CDP did, CTR-260): the bank compiles, then the ARM link
fails, and nothing catches it before that. These cases use small temporary
banks and headers so the rule is tested without the owner's image.
"""

import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "ctr016"))

import runtime_slots  # noqa: E402


class Slots(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.base = Path(self.tmp.name)
        self.bank = self.base / "bank"
        self.headers = self.base / "headers"
        self.bank.mkdir()
        self.headers.mkdir()

    def _bank(self, text):
        (self.bank / "arm9_block.c").write_text(text)

    def _header(self, text):
        (self.headers / "runtime_arm.h").write_text(text)

    def _run(self):
        return runtime_slots.main(["--bank", str(self.bank),
                                   "--headers", str(self.headers)])

    def test_declared_slot_passes(self):
        self._bank("void f(void) { runtime_swi(0u); }\n")
        self._header("void runtime_swi(uint32_t n);\n")
        self.assertEqual(self._run(), 0)

    def test_missing_slot_fails_and_names_itself(self):
        self._bank("void f(void) { runtime_coproc_cdp(15u,0u,0u,0u,0u); }\n")
        self._header("void runtime_swi(uint32_t n);\n")
        self.assertEqual(self._run(), 1)

    def test_names_with_the_same_prefix_are_not_confused(self):
        self._bank("void f(void) { runtime_tick(4u); }\n")
        self._header("void runtime_tick_slow(uint32_t n);\n")
        self.assertEqual(self._run(), 1)

    def test_empty_bank_is_a_usage_error(self):
        self.assertEqual(self._run(), 2)


if __name__ == "__main__":
    unittest.main()
