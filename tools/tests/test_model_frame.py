"""Unit cases for the frame-capture helpers in `tools/azahar/model_frame.py`.

The capture itself needs Azahar and a staged model, so it runs on this host
only. These cases cover the pure parts: which half of the composite is the top
screen, and how much of it differs from the view's clear colour. Both decide
whether a run counts as "a frame was drawn", so they are checked without a GPU.
"""

import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "azahar"))

import model_frame  # noqa: E402

BG = model_frame.BG


def rows_for(colours, width):
    """RGB rows, three bytes a pixel, from one colour per pixel."""
    out = []
    for start in range(0, len(colours), width):
        row = bytearray()
        for colour in colours[start:start + width]:
            row.extend(colour)
        out.append(row)
    return out


class TopScreen(unittest.TestCase):
    def test_upper_half_is_the_top_screen(self):
        # Azahar composites both screens into one surface; the top is first.
        top = rows_for([BG] * 4, 2)
        bottom = rows_for([(0, 0, 0)] * 4, 2)
        width, height, color, rows = model_frame.top_screen(
            2, 4, 2, top + bottom)
        self.assertEqual((width, height), (2, 2))
        self.assertEqual(rows, top)


NOTE = (
    "build=abc-dirty shapes=2 shapes_drawn=2 materials=2 "
    "textures_uploaded=2 draws=2 selector=-1 distance=2.200 skipped=0\n"
    "draw mesh=0 shape=polygon0 material=0 verts=98 indices=174 "
    "vertex_digest=0xB4AE539566532792 texture=z028b_02 32x64 format=3 "
    "palette=1 texel_digest=0x6DAD3A9A36733095\n"
    "draw mesh=1 shape=polygon1 material=1 verts=70 indices=108 "
    "vertex_digest=0x98E2076AA2DB570F texture=z028b_00 128x128 format=3 "
    "palette=0 texel_digest=0x22D94EF3A4A7DA9C\n"
)


class NoteCheck(unittest.TestCase):
    def _expect(self, body):
        import json
        import tempfile
        handle = tempfile.NamedTemporaryFile("w", suffix=".json", delete=False)
        handle.write(json.dumps(body))
        handle.close()
        self.addCleanup(lambda: Path(handle.name).unlink())
        return Path(handle.name)

    def _draws(self):
        return [
            {"mesh": 0, "shape": "polygon0", "verts": 98, "indices": 174,
             "vertex_digest": "0xB4AE539566532792", "texture": "z028b_02",
             "width": 32, "height": 64, "format": 3, "palette": 1,
             "texel_digest": "0x6DAD3A9A36733095"},
            {"mesh": 1, "shape": "polygon1", "verts": 70, "indices": 108,
             "vertex_digest": "0x98E2076AA2DB570F", "texture": "z028b_00",
             "width": 128, "height": 128, "format": 3, "palette": 0,
             "texel_digest": "0x22D94EF3A4A7DA9C"},
        ]

    def test_matching_note_reports_nothing(self):
        path = self._expect({"draws": self._draws()})
        self.assertEqual(model_frame.compare_note(NOTE, path), [])

    def test_a_wrong_palette_is_reported(self):
        draws = self._draws()
        draws[0]["palette"] = 0
        path = self._expect({"draws": draws})
        problems = model_frame.compare_note(NOTE, path)
        self.assertTrue(any("mesh 0 palette" in p for p in problems), problems)

    def test_a_missing_mesh_is_reported(self):
        draws = self._draws()
        draws.append(dict(draws[1], mesh=2))
        path = self._expect({"draws": draws})
        problems = model_frame.compare_note(NOTE, path)
        self.assertIn("mesh 2 was not drawn", problems)

    def test_parse_note_reads_the_draw_lines(self):
        drew = model_frame.parse_note(NOTE)
        self.assertEqual(sorted(drew), [0, 1])
        self.assertEqual(drew[1]["texture"], "z028b_00")


class FractionOff(unittest.TestCase):
    def test_all_clear_colour_is_zero(self):
        rows = rows_for([BG] * 6, 3)
        self.assertEqual(model_frame.fraction_off(3, rows, BG), 0.0)

    def test_one_drawn_pixel_of_four(self):
        rows = rows_for([BG, BG, BG, (255, 0, 0)], 2)
        self.assertAlmostEqual(model_frame.fraction_off(2, rows, BG), 0.25)

    def test_empty_rows_do_not_divide_by_zero(self):
        self.assertEqual(model_frame.fraction_off(0, [], BG), 0.0)


if __name__ == "__main__":
    unittest.main()
