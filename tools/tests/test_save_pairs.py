"""Regression for the semantic offsets decoded from OA-014's save pairs.

The three pairs are owner-supplied game data in the git-ignored `testdata/`
tree, so a host without them sees this module skip rather than pass. Offsets
are relative to the data block (slot `+0x0088`), as in
`docs/re/SAVE_FORMAT.md`.

The pairs were taken from one baseline (`016 - Arrival in Coffinwell`) with
exactly one change each: a shop purchase (gold), one item moved into the bag,
and a level-up battle.
"""
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))

import dqixsave  # noqa: E402

PAIRS = ROOT / "testdata" / "save-pairs"
PAIR_NAMES = ("gold", "item", "level")

DATA_START = dqixsave.DATA_BLOCK[0]
DATA_SIZE = dqixsave.DATA_BLOCK[1]

CHARACTER_RECORD = 0x23C
CHARACTER_COUNT = 13
LEVEL = 0x02
EXPERIENCE = 0x1C
VOCATION = 0x50

GOLD = 0x2C30
ITEM_ENTRY = 0x1D14
BAG = 0x1D68
FIRST_FREE = 0x1D70
EMPTY = 0xFFFF

GOLD_DELTA = 40
LEVEL_DELTA = 1
EXPERIENCE_DELTA = 1050


def pair(name):
    """The baseline and the changed image of one pair."""
    directory = PAIRS / name
    return directory / "1.sav", directory / "2.sav"


def missing_pairs():
    absent = []
    for name in PAIR_NAMES:
        for path in pair(name):
            if not path.is_file():
                absent.append(path)
    return absent


def data_block(path):
    """The data block of the slot that carries the marker."""
    raw = path.read_bytes()
    for index in range(2):
        start = index * dqixsave.SLOT_SIZE
        marker = raw[start:start + len(dqixsave.MARKER)]
        if marker == dqixsave.MARKER:
            return raw[start + DATA_START:start + DATA_START + DATA_SIZE]
    raise AssertionError(f"{path}: no slot carries the marker")


def u16(block, offset):
    return int.from_bytes(block[offset:offset + 2], "little")


def u24(block, offset):
    return int.from_bytes(block[offset:offset + 3], "little")


def u32(block, offset):
    return int.from_bytes(block[offset:offset + 4], "little")


def level_offset(block):
    """The level byte and experience word of the record above level 1."""
    found = []
    for index in range(CHARACTER_COUNT):
        base = index * CHARACTER_RECORD
        vocation = u32(block, base + VOCATION)
        if vocation >= CHARACTER_COUNT:
            continue
        if block[base + LEVEL + vocation] > 1:
            found.append((base + LEVEL + vocation,
                          base + EXPERIENCE + 4 * vocation))
    if len(found) != 1:
        raise AssertionError(
            f"expected one record above level 1, found {len(found)}")
    return found[0]


@unittest.skipUnless(not missing_pairs(),
                     "controlled save pairs are not present")
class SavePairTests(unittest.TestCase):
    def test_all_six_images_verify_and_carry_the_marker(self):
        for name in PAIR_NAMES:
            for path in pair(name):
                image = dqixsave.parse(path.read_bytes(), str(path))
                self.assertEqual(image.size, dqixsave.IMAGE_SIZE)
                self.assertEqual(image.active, (0,), path)
                slot = image.slots[0]
                self.assertTrue(slot.marker, path)
                self.assertTrue(slot.header_crc, path)
                self.assertTrue(slot.data_crc, path)
                self.assertTrue(image.crc_ok, path)

    def test_the_three_baselines_are_one_image(self):
        first = pair("gold")[0].read_bytes()
        self.assertEqual(pair("item")[0].read_bytes(), first)
        self.assertEqual(pair("level")[0].read_bytes(), first)

    def test_level_pair_moves_one_level_and_experience_word(self):
        before = data_block(pair("level")[0])
        after = data_block(pair("level")[1])
        level, experience = level_offset(before)
        self.assertEqual(after[level] - before[level], LEVEL_DELTA)
        self.assertEqual(u32(after, experience) - u32(before, experience),
                         EXPERIENCE_DELTA)

    def test_only_the_level_pair_moves_level_and_experience(self):
        before = data_block(pair("level")[0])
        level, experience = level_offset(before)
        for name in ("gold", "item"):
            after = data_block(pair(name)[1])
            self.assertEqual(after[level], before[level], name)
            self.assertEqual(u32(after, experience),
                             u32(before, experience), name)

    def test_gold_pair_spends_exactly_40(self):
        before = data_block(pair("gold")[0])
        after = data_block(pair("gold")[1])
        self.assertEqual(u24(after, GOLD), u24(before, GOLD) - GOLD_DELTA)

    def test_only_the_gold_pair_moves_gold(self):
        before = data_block(pair("gold")[0])
        for name in ("item", "level"):
            after = data_block(pair(name)[1])
            self.assertEqual(u24(after, GOLD), u24(before, GOLD), name)

    def test_item_pair_moves_one_entry_into_the_bag(self):
        before = data_block(pair("item")[0])
        after = data_block(pair("item")[1])
        held = u16(before, ITEM_ENTRY)
        self.assertNotEqual(held, EMPTY)
        self.assertEqual(u16(after, ITEM_ENTRY), EMPTY)
        self.assertEqual(u16(before, FIRST_FREE), EMPTY)
        self.assertEqual(u16(after, FIRST_FREE), held)
        self.assertGreaterEqual(FIRST_FREE, BAG)

    def test_gold_pair_writes_its_bought_item_into_the_same_slot(self):
        before = data_block(pair("gold")[0])
        after = data_block(pair("gold")[1])
        self.assertEqual(u16(before, FIRST_FREE), EMPTY)
        self.assertNotEqual(u16(after, FIRST_FREE), EMPTY)
        self.assertNotEqual(u16(after, FIRST_FREE),
                            u16(before, ITEM_ENTRY))


if __name__ == "__main__":
    unittest.main()
