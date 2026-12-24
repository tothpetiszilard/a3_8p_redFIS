import os
import unittest

from dis_configurator.fonts import FIRMWARE_BASE, extract_fonts, fonts_json, summary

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


if __name__ == "__main__":
    unittest.main()