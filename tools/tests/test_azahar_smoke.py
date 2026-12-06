import struct
import sys
import unittest
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "azahar"))

import smoke  # noqa: E402


def _chunk(kind, body):
    return (struct.pack(">I", len(body)) + kind + body
            + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF))


def _png(rows, channels, color, kind, palette=None):
    """Assemble a PNG whose scanlines all use one PNG filter type.

    The predicter below is written independently of `smoke.png_decode` on
    purpose: the decoder must reconstruct the original rows from filtered
    bytes, not agree with a mirror of itself.
    """
    out = bytearray()
    prev = bytearray(len(rows[0]))
    for cur in rows:
        out.append(kind)
        for i, value in enumerate(cur):
            left = cur[i - channels] if i >= channels else 0
            up = prev[i]
            upleft = prev[i - channels] if i >= channels else 0
            if kind == 0:
                pred = 0
            elif kind == 1:
                pred = left
            elif kind == 2:
                pred = up
            elif kind == 3:
                pred = (left + up) >> 1
            else:
                pa, pb, pc = (abs(up - upleft), abs(left - upleft),
                              abs(left + up - 2 * upleft))
                pred = left if (pa <= pb and pa <= pc) else (up if pb <= pc else upleft)
            out.append((value - pred) & 0xFF)
        prev = cur
    header = struct.pack(">IIBBBBB", len(rows[0]) // channels, len(rows), 8, color, 0, 0, 0)
    chunks = b""
    if palette is not None:
        chunks = _chunk(b"PLTE", palette)
    return (b"\x89PNG\r\n\x1a\n" + _chunk(b"IHDR", header) + chunks
            + _chunk(b"IDAT", zlib.compress(bytes(out))) + _chunk(b"IEND", b""))


def _rows(width, channels, height=3):
    return [bytearray(((x * 37 + y * 91) & 0xFF) for x in range(width * channels))
            for y in range(height)]


class PngCodecTests(unittest.TestCase):
    """The screenshot fallback decodes Azahar's PNG with the standard library."""

    def test_every_filter_for_rgb_and_rgba(self):
        for channels, color in ((3, 2), (4, 6)):
            rows = _rows(4, channels)
            for kind in range(5):
                with self.subTest(channels=channels, filter=kind):
                    width, height, got_color, got = smoke.png_decode(
                        _png([bytearray(row) for row in rows], channels, color, kind))
                    self.assertEqual((width, height, got_color), (4, 3, color))
                    self.assertEqual(got, rows)

    def test_palette_png_expands_to_rgb(self):
        # Azahar's screenshot() emits colour type 3 (indexed + PLTE); a decoder
        # that only handles RGB fails on every real capture.
        palette = bytes([255, 0, 0, 0, 255, 0, 0, 0, 255, 9, 9, 9])
        indices = [bytearray([0, 1, 2, 3]), bytearray([3, 2, 1, 0])]
        expected = [bytearray([255, 0, 0, 0, 255, 0, 0, 0, 255, 9, 9, 9]),
                    bytearray([9, 9, 9, 0, 0, 255, 0, 255, 0, 255, 0, 0])]
        for kind in range(5):
            with self.subTest(filter=kind):
                width, height, color, rows = smoke.png_decode(
                    _png([bytearray(row) for row in indices], 1, 3, kind, palette))
                self.assertEqual((width, height, color), (4, 2, 2))
                self.assertEqual(rows, expected)

    def test_indexed_png_without_palette_is_refused(self):
        with self.assertRaises(ValueError):
            smoke.png_decode(_png(_rows(2, 1), 1, 3, 0))

    def test_encode_decode_round_trip(self):
        rows = _rows(5, 3)
        width, height, color, got = smoke.png_decode(smoke.png_encode(5, 3, 2, rows))
        self.assertEqual((width, height, color), (5, 3, 2))
        self.assertEqual(got, rows)

    def test_rejects_unsupported_and_corrupt_input(self):
        def header_only(depth, color, interlace):
            header = struct.pack(">IIBBBBB", 2, 1, depth, color, 0, 0, interlace)
            return (b"\x89PNG\r\n\x1a\n" + _chunk(b"IHDR", header)
                    + _chunk(b"IDAT", zlib.compress(b"\x00" * 8)) + _chunk(b"IEND", b""))

        with self.assertRaises(ValueError):
            smoke.png_decode(b"not a png at all")
        for depth, color, interlace in ((16, 2, 0), (8, 3, 0), (8, 2, 1)):
            with self.subTest(depth=depth, color=color, interlace=interlace):
                with self.assertRaises(ValueError):
                    smoke.png_decode(header_only(depth, color, interlace))
        # filter type 9 does not exist; the decoder must refuse rather than
        # silently treat unknown bytes as unfiltered.
        with self.assertRaises(ValueError):
            smoke.png_decode(_png(_rows(2, 3), 3, 2, 9))


class TouchGeometryTests(unittest.TestCase):
    """CTR-061: the calibration maths and the crosshair read-out."""

    def test_ds_touch_matches_the_input_map_corners(self):
        # Pinned by tests/test_assets.c: raw 5 -> 0, 314 -> 255, 234 -> 191,
        # 160 -> 128, and anything outside the usable inset saturates — which
        # is every raw point the scenario injects at a panel edge.
        self.assertEqual(smoke.ds_touch(5, 5), (0, 0))
        self.assertEqual(smoke.ds_touch(314, 234), (255, 191))
        self.assertEqual(smoke.ds_touch(160, 120), (128, 96))
        self.assertEqual(smoke.ds_touch(0, 0), (0, 0))
        self.assertEqual(smoke.ds_touch(319, 239), (255, 191))
        self.assertEqual(smoke.ds_touch(0, 300), (0, 191))

    def test_locate_overlay_finds_border_and_crosshair(self):
        width, height = 60, 30
        rows = [bytearray(b"\x10\x10\x10" * width) for _ in range(height)]
        for x in range(width):
            for y in (0, height - 1):
                rows[y][x * 3:x * 3 + 3] = b"\xf0\xf0\xf0"
        for y in range(height):
            rows[y][:3] = b"\xf0\xf0\xf0"
            rows[y][-3:] = b"\xf0\xf0\xf0"
        # main.c's draw_crosshair: a 9 px arm each way through (17, 9).
        for x in range(13, 22):
            rows[9][x * 3:x * 3 + 3] = b"\xff\x40\x40"
        for y in range(5, 14):
            rows[y][17 * 3:17 * 3 + 3] = b"\xff\x40\x40"

        image, drawn = smoke.locate_overlay(width, height, 2, rows)
        self.assertEqual(image, (0, 0, width - 1, height - 1))
        self.assertEqual(drawn, (13, 5, 21, 13))

    def test_crosshair_box_clips_at_the_ds_corners(self):
        # A 320x240 native image pasted 1:1 at x=40 of the 400 px composite.
        box = (40, 0, 359, 239)
        # Centre: both arms whole, (160,120) +-4.
        self.assertEqual(smoke.crosshair_box(box, 128, 96),
                         (196.0, 116.0, 204.0, 124.0))
        # DS (0,0): only the lower-right half of each arm survives the clip,
        # so the drawn bounds start at the image corner.
        self.assertEqual(smoke.crosshair_box(box, 0, 0), (40.0, 0.0, 48.0, 8.0))
        # DS (255,191) is native (318,238), so the arms end at 319/239.
        self.assertEqual(smoke.crosshair_box(box, 255, 191),
                         (354.0, 234.0, 359.0, 239.0))


class ScreenshotFallbackTests(unittest.TestCase):
    """`grab_frame` prefers raw pixels and falls back to PNG capture."""

    def setUp(self):
        self.rows = [bytearray((x * 11 + y * 7) & 0xFF for x in range(3 * 4))
                     for y in range(2)]
        self.png = _png([bytearray(row) for row in self.rows], 3, 2, 0)

    def test_raw_path_is_used_when_available(self):
        rows_in = self.rows

        class Raw:
            def screenshot_raw(self):
                return 4, 2, b"".join(bytes(row) for row in rows_in)

            def screenshot(self):
                raise AssertionError("the PNG fallback must not run")

        width, height, color, rows = smoke.grab_frame(Raw())
        self.assertEqual((width, height, color), (4, 2, 2))
        self.assertEqual(rows, self.rows)

    def test_png_fallback_when_raw_capture_fails(self):
        png_in = self.png

        class NoRaw:
            def screenshot_raw(self):
                raise RuntimeError("Unsupported")

            def screenshot(self):
                return png_in

        width, height, color, rows = smoke.grab_frame(NoRaw())
        self.assertEqual((width, height, color), (4, 2, 2))
        self.assertEqual(rows, self.rows)

    def test_crop_bottom_takes_the_lower_half(self):
        rows = [bytearray([0]), bytearray([1]), bytearray([2]), bytearray([3])]
        width, height, color, cropped = smoke.crop_bottom(1, 4, 0, rows)
        self.assertEqual((width, height, color), (1, 2, 0))
        self.assertEqual(cropped, rows[2:])


if __name__ == "__main__":
    unittest.main()
