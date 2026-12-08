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
