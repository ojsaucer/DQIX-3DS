import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))

import dqixitem  # noqa: E402

FIRST_ID = 0x55F0


def name_table(names: list[tuple[bytes, bytes]],
                shared: tuple[int, bytes] | None = None) -> bytes:
    """Build one synthetic itemname table.

    Each record holds a singular name and the plural that follows it in the
    text pool; ``shared`` puts one record's plural at the front of the pool,
    so its plural offset lies below its singular offset.
    """

    # The first record is empty so the text offsets start at zero, as the
    # real table's do; the shared plural sits between the records.
    first, rest = names[0], names[1:]
    text = first[0] + b"\x00" + first[1] + b"\x00"
    starts = [(0, len(first[0]) + 1)]
    shared_at = None
    if shared is not None:
        shared_at = len(text)
        text += shared[1] + b"\x00"
    for singular, plural in rest:
        at = len(text)
        text += singular + b"\x00" + plural + b"\x00"
        starts.append((at, at + len(singular) + 1))
    body = b""
    for index, (singular_at, plural_at) in enumerate(starts):
        if shared is not None and index == shared[0]:
            plural_at = shared_at
        body += singular_at.to_bytes(4, "little")
        body += plural_at.to_bytes(4, "little")
        body += (0x41041).to_bytes(4, "little")
        body += (FIRST_ID + index).to_bytes(4, "little")
    head = len(names).to_bytes(2, "little") + b"\x00" * 2
    return head + body + text


def item_table(ids: list[int]) -> bytes:
    """Build one synthetic category itemdt table."""

    head = bytearray(0x20)
    head[0:4] = (0x80000000 | len(ids)).to_bytes(4, "little")
    body = b""
    for item_id in ids:
        word0 = 0xFC | (0xFC << 16)
        word1 = (0x0007 << 16) | item_id
        body += word0.to_bytes(4, "little") + word1.to_bytes(4, "little")
        body += (0xFFFC).to_bytes(4, "little") + b"\x00" * 20
    return bytes(head) + body


def save_with_bag(values: list[int]) -> bytes:
    """Build a synthetic save image with the given bag slots."""

    image = bytearray(0x8000)
    for slot in range(dqixitem.BAG_SLOTS):
        at = dqixitem.BAG_OFFSET + 2 * slot
        image[at:at + 2] = (0xFFFF).to_bytes(2, "little")
    for slot, value in enumerate(values):
        at = dqixitem.BAG_OFFSET + 2 * slot
        image[at:at + 2] = value.to_bytes(2, "little")
    return bytes(image)


class NameTests(unittest.TestCase):
    def test_reads_names_by_the_record_id(self) -> None:
        table = dqixitem.parse_names(name_table([
            (b"Item A", b"Item As"),
            (b"Item B", b"Item Bs"),
        ]))
        self.assertEqual(table.count, 2)
        self.assertEqual(table.name(0x55F0), b"Item A")
        self.assertEqual(table.name(0x55F1), b"Item B")
        self.assertEqual(table.name_plural(0x55F0), b"Item As")
        self.assertIsNone(table.name(0x55F2))

    def test_shared_plural_lies_below_its_singular(self) -> None:
        raw = name_table([(b"", b""), (b"Item C", b"Item Cs")],
                         shared=(1, b"Swords"))
        table = dqixitem.parse_names(raw)
        self.assertEqual(table.shared, 1)
        self.assertEqual(table.name(0x55F1), b"Item C")
        self.assertEqual(table.name_plural(0x55F1), b"Swords")

    def test_offsets_are_relative_to_the_smallest(self) -> None:
        raw = bytearray(name_table([
            (b"Item D", b"Item Ds"),
            (b"Item E", b"Item Es"),
        ]))
        for index in range(2):
            for field in (0, 1):
                at = 4 + 16 * index + 4 * field
                value = int.from_bytes(raw[at:at + 4], "little") + 5
                raw[at:at + 4] = value.to_bytes(4, "little")
        table = dqixitem.parse_names(bytes(raw))
        self.assertEqual(table.name(0x55F0), b"Item D")
        self.assertEqual(table.name(0x55F1), b"Item E")

    def test_rejects_empty_table(self) -> None:
        with self.assertRaisesRegex(dqixitem.ItemError, "implausible item"):
            dqixitem.parse_names(b"\x00\x00" + b"\x00" * 32)

    def test_rejects_table_past_the_file(self) -> None:
        with self.assertRaisesRegex(dqixitem.ItemError, "record table ends"):
            dqixitem.parse_names(b"\x10\x00" + b"\x00" * 8)

    def test_rejects_unterminated_name(self) -> None:
        raw = bytearray(name_table([(b"Item G", b"Item Gs")]))
        raw[-1] = 0x41
        with self.assertRaisesRegex(dqixitem.ItemError, "NUL-terminated"):
            dqixitem.parse_names(bytes(raw))

    def test_rejects_repeated_id(self) -> None:
        raw = bytearray(name_table([
            (b"Item G", b"Item Gs"),
            (b"Item F", b"Item Fs"),
        ]))
        raw[4 + 16 + 12:4 + 16 + 16] = FIRST_ID.to_bytes(4, "little")
        with self.assertRaisesRegex(dqixitem.ItemError, "is repeated"):
            dqixitem.parse_names(bytes(raw))


class ItemTests(unittest.TestCase):
    def test_reads_ids_and_prices(self) -> None:
        table = dqixitem.parse_items(item_table([0x55F0, 0x55F1]))
        self.assertEqual(table.count, 2)
        self.assertEqual(table.ids(), [0x55F0, 0x55F1])
        self.assertEqual(table.records[0].selling, 7)
        self.assertEqual(table.records[0].asking_code, 0xFFFC)

    def test_rejects_short_head(self) -> None:
        with self.assertRaisesRegex(dqixitem.ItemError, "shorter than its head"):
            dqixitem.parse_items(b"\x00" * 8)

    def test_rejects_records_past_the_file(self) -> None:
        with self.assertRaisesRegex(dqixitem.ItemError, "records end past"):
            dqixitem.parse_items(
                (0x80000000 | 4).to_bytes(4, "little") + b"\x00" * 28)

    def test_rejects_missing_id(self) -> None:
        raw = bytearray(item_table([0x55F0]))
        raw[0x24:0x28] = (0).to_bytes(4, "little")
        with self.assertRaisesRegex(dqixitem.ItemError, "holds no item id"):
            dqixitem.parse_items(bytes(raw))

    def test_rejects_repeated_id(self) -> None:
        raw = bytearray(item_table([0x55F0, 0x55F1]))
        raw[0x20 + 32 + 4:0x20 + 32 + 8] = (0x55F0).to_bytes(4, "little")
        with self.assertRaisesRegex(dqixitem.ItemError, "is repeated"):
            dqixitem.parse_items(bytes(raw))


class BagTests(unittest.TestCase):
    def test_reads_bag_ids_directly(self) -> None:
        bag = dqixitem.parse_bag(save_with_bag([0x55F0, 0xFFFF, 0x4A6A]))
        self.assertEqual(bag.ids[:3], [0x55F0, None, 0x4A6A])
        self.assertEqual(len(bag.ids), dqixitem.BAG_SLOTS)
        self.assertEqual(bag.live, 2)

    def test_rejects_short_save(self) -> None:
        with self.assertRaisesRegex(dqixitem.ItemError, "shorter than the bag"):
            dqixitem.parse_bag(b"\x00" * 16)


if __name__ == "__main__":
    unittest.main()
