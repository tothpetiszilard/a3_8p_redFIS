import io
import os
import struct
import tempfile
import unittest
from contextlib import redirect_stdout
from typing import List

from dis_configurator.cli import main
from dis_configurator.fonts import (
    DESCRIPTOR_STRIDE,
    DESCRIPTOR_TABLE,
    FIRMWARE_BASE,
    extract_fonts,
    fonts_json,
    summary,
)

FIRMWARE = FIRMWARE_BASE


@unittest.skipUnless(os.path.exists(FIRMWARE), "firmware image not available")
class TestFontsExtraction(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.fonts = {font.name: font for font in extract_fonts()}

    def test_all_four_nav_fonts(self):
        self.assertEqual({"L", "S", "sp", "ascii"}, set(self.fonts))

    def test_selector_mapping(self):
        by_selector = {font.selector: font for font in extract_fonts()}
        self.assertEqual("L", by_selector[0].name)
        self.assertEqual("S", by_selector[1].name)
        self.assertEqual("sp", by_selector[2].name)
        self.assertEqual("ascii", by_selector[3].name)

    def test_descriptor_addresses(self):
        self.assertEqual(0x7AFCC, self.fonts["L"].descriptor)
        self.assertEqual(0x7AFA4, self.fonts["S"].descriptor)
        self.assertEqual(0x7AF7C, self.fonts["sp"].descriptor)
        self.assertEqual(0x7B01C, self.fonts["ascii"].descriptor)

    def test_glyph_counts(self):
        self.assertEqual(256, len(self.fonts["L"].glyphs))
        self.assertEqual(256, len(self.fonts["S"].glyphs))
        self.assertEqual(118, len(self.fonts["sp"].glyphs))
        self.assertEqual(190, len(self.fonts["ascii"].glyphs))

    def test_digit_metrics(self):
        # '0' in font S: 8x14 at (0,0), advance 10, bitmap starts 3c7ee7...
        zero = self.fonts["S"].glyphs[0x30]
        self.assertEqual((8, 14, 0, 0, 10), (zero.w, zero.h, zero.x_off, zero.y_off, zero.advance))
        self.assertTrue(zero.hex.startswith("3c7ee7c3"))

    def test_matches_embedded_font_s(self):
        """Cross-check against the FONT_S table embedded in the editor page."""
        with open(
            os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "dis_configurator", "web", "index.html"),
            "r",
            encoding="utf-8",
        ) as handle:
            src = handle.read()
        start = src.index("const FONT_S = {")
        end = src.index("};", start)
        embedded = {}
        for line in src[start:end].splitlines():
            line = line.strip()
            if not line.endswith(","):
                continue
            code, rest = line[:-1].split(": [", 1)
            nums = rest.rstrip("]").replace('"', "").split(",")
            if len(nums) != 6:
                continue
            embedded[int(code)] = (int(nums[0]), int(nums[1]), int(nums[2]), int(nums[3]), int(nums[4]), nums[5])
        font = self.fonts["S"]
        common = set(embedded) & set(font.glyphs)
        self.assertTrue(common)
        for code in common:
            glyph = font.glyphs[code]
            self.assertEqual(
                embedded[code],
                (glyph.w, glyph.h, glyph.x_off, glyph.y_off, glyph.advance, glyph.hex),
                f"FONT_S[{code}] differs from the extraction",
            )

    def test_fonts_json_payload(self):
        payload = fonts_json()
        self.assertEqual(4, len(payload["fonts"]))
        first = payload["fonts"][0]
        self.assertEqual("L", first["name"])
        self.assertIn("48", first["glyphs"])  # '0'
        self.assertEqual(10, first["glyphs"]["48"]["w"])

    def test_summary_mentions_every_font(self):
        text = summary()
        for name in ("L", "S", "sp", "ascii"):
            self.assertIn(name, text)


def _build_firmware(path: str, font_ids: List[int], codes: List[int], seed: int) -> None:
    """Write a minimal firmware image carrying the synthetic fonts.

    The image is laid out exactly like the real firmware: the descriptor
    table at ``DESCRIPTOR_TABLE`` (stride 0x28, indexed by internal font id)
    describes each font with its own offset table and bitmap blob, each
    holding one 8x2 glyph per codepoint. The bitmaps differ only in which
    row is set to ``0xFF`` (row ``seed``), so two images built with different
    seeds extract the same codepoints but different bitmaps.
    """
    descriptor_table = DESCRIPTOR_TABLE
    table_len = (max(font_ids) + 1) * 512
    off_tbl = descriptor_table + table_len
    data_ptr = off_tbl + table_len
    blob = bytearray()
    for code in codes:
        bitmap = bytes(0xFF if row == seed else 0x00 for row in range(2))
        blob += struct.pack("<5B", 8, 2, 0, 0, 8) + bitmap
    raw = bytearray(data_ptr + len(font_ids) * 512 + len(blob))
    for index, font_id in enumerate(font_ids):
        base = descriptor_table + font_id * DESCRIPTOR_STRIDE
        font_off_tbl = off_tbl + index * 512
        font_data_ptr = data_ptr + index * len(blob)
        raw[base + 16 : base + 40] = struct.pack(
            "<6I", font_off_tbl, 0, 0, 0, font_data_ptr, 0
        )
        offsets = bytearray(b"\xFF\xFF" * 256)
        for slot, code in enumerate(codes):
            offsets[code * 2 : code * 2 + 2] = struct.pack("<H", slot * 7)
        raw[font_off_tbl : font_off_tbl + 512] = offsets
        raw[font_data_ptr : font_data_ptr + len(blob)] = blob
    with open(path, "wb") as handle:
        handle.write(raw)


class TestFontsBinSelection(unittest.TestCase):
    def test_explicit_firmware_selects_the_requested_image(self):
        codes = [0x30, 0x31, 0x32]
        font_ids = [4, 3, 2, 6]
        with tempfile.TemporaryDirectory() as tmp:
            image_a = os.path.join(tmp, "a.bin")
            image_b = os.path.join(tmp, "b.bin")
            _build_firmware(image_a, font_ids, codes, seed=0)
            _build_firmware(image_b, font_ids, codes, seed=1)

            self.assertEqual(len(codes), len(extract_fonts(image_a)[3].glyphs))
            self.assertEqual(len(codes), len(extract_fonts(image_b)[3].glyphs))
            self.assertNotEqual(
                extract_fonts(image_a)[3].glyphs[0x30].hex,
                extract_fonts(image_b)[3].glyphs[0x30].hex,
            )

            json_a = fonts_json(image_a)
            json_b = fonts_json(image_b)
            self.assertEqual(4, len(json_a["fonts"]))
            for font_a, font_b in zip(json_a["fonts"], json_b["fonts"]):
                self.assertEqual(sorted(codes), [int(c) for c in font_a["glyphs"]])
                self.assertNotEqual(
                    font_a["glyphs"]["48"]["hex"], font_b["glyphs"]["48"]["hex"]
                )

            summary_a = summary(image_a)
            summary_b = summary(image_b)
            self.assertEqual(4, len(summary_a.splitlines()))
            self.assertEqual(4, len(summary_b.splitlines()))
            for line in summary_a.splitlines() + summary_b.splitlines():
                self.assertIn("selector", line)

            with redirect_stdout(io.StringIO()) as out:
                code = main(["fonts", "--bin", image_b])
            self.assertEqual(0, code)
            self.assertEqual(summary_b + "\n", out.getvalue())

            with redirect_stdout(io.StringIO()) as out:
                code = main(["fonts", "--bin", image_a])
            self.assertEqual(0, code)
            self.assertEqual(summary_a + "\n", out.getvalue())


if __name__ == "__main__":
    unittest.main()