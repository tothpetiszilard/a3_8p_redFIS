"""Cluster nav-protocol font tables, extracted from the firmware image.

The cluster firmware (`swVer0980_S.bin`) keeps four proportional bitmap fonts
in bank 0, described by the font descriptor table at ``0x7AF2C`` (stride
0x28). The nav protocol (``0x57`` text draw, ``FUN_0002a668``) selects one of
them through the ``(param & 0x0F) >> 2`` selector bits, mapped by the ROM
table at ``0x62F2A`` to the internal font IDs ``[4, 3, 2, 6]``:

    selector 0 -> font 4 "L"      large VAG FIS charset  (0x00..0xFF)
    selector 1 -> font 3 "S"      small VAG FIS charset  (0x00..0xFF)
    selector 2 -> font 2 "sp"     special / drawing tiles (0x00..0x75)
    selector 3 -> font 6 "ascii"  fixed-pitch ASCII/Latin-1 (0x20..0xFF)

Each descriptor (40 bytes) carries, among other fields:

    +16  u32  off_tbl    per-glyph offset table, 256 x u16 (0xFFFF = absent)
    +32  u32  data_ptr   glyph bitmap blob

The glyph offsets are relative to the **bitmap blob** (not the offset table):
``addr = data_ptr + off_tbl[ch]``. A glyph is a 5-byte header
``{w, h, x_off, y_off, advance}`` followed by ``((w + 7) // 8) * h`` bytes of
1bpp bitmap, row-major, **LSB-first** (bit x of row y is
``(byte[y * stride + x // 8] >> (x % 8)) & 1``).

``extract_fonts()`` reads the tables straight from the raw firmware image;
the font viewer GUI and ``dis_configurator.cli fonts`` both consume it.
"""

from __future__ import annotations

import os
import struct
from dataclasses import dataclass
from typing import Dict, List, Optional, Tuple

FIRMWARE_BASE = "dump.bin"
DESCRIPTOR_TABLE = 0x7AF2C
DESCRIPTOR_STRIDE = 0x28

# nav protocol selector -> (short name, description, internal font id)
NAV_FONTS: List[Tuple[int, str, str, int]] = [
    (0, "L", "Large VAG FIS charset (values)", 4),
    (1, "S", "Small VAG FIS charset (labels)", 3),
    (2, "sp", "Special / drawing tiles", 2),
    (3, "ascii", "Fixed-pitch ASCII + Latin-1", 6),
]

# selector -> short name, for lookup by name
FONT_NAMES = {name: sel for sel, name, _, _ in NAV_FONTS}


@dataclass
class Glyph:
    w: int
    h: int
    x_off: int
    y_off: int
    advance: int
    hex: str

    def to_dict(self) -> dict:
        return {
            "w": self.w,
            "h": self.h,
            "xo": self.x_off,
            "yo": self.y_off,
            "adv": self.advance,
            "hex": self.hex,
        }


@dataclass
class Font:
    selector: int
    name: str
    description: str
    font_id: int
    descriptor: int
    off_tbl: int
    data_ptr: int
    glyphs: Dict[int, Glyph]

    def to_dict(self) -> dict:
        return {
            "selector": self.selector,
            "name": self.name,
            "description": self.description,
            "fontId": self.font_id,
            "descriptor": self.descriptor,
            "glyphs": {str(code): glyph.to_dict() for code, glyph in self.glyphs.items()},
        }


def find_firmware(explicit: Optional[str] = None) -> str:
    """Return the firmware image path (explicit, env var, or default)."""
    return explicit or os.environ.get("DIS_FIRMWARE_BIN") or FIRMWARE_BASE


def _read_descriptor(raw: bytes, font_id: int) -> Tuple[int, int, int]:
    base = DESCRIPTOR_TABLE + font_id * DESCRIPTOR_STRIDE
    if base + DESCRIPTOR_STRIDE > len(raw):
        raise ValueError(f"font descriptor {font_id} at {base:#x} is out of range")
    off_tbl, _w14, _w18, _page_tbl, data_ptr, _w24 = struct.unpack("<6I", raw[base + 16 : base + 40])
    return base, off_tbl, data_ptr


def extract_fonts(firmware: Optional[str] = None) -> List[Font]:
    """Extract every nav-protocol font from the firmware image."""
    path = find_firmware(firmware)
    with open(path, "rb") as handle:
        raw = handle.read()

    fonts: List[Font] = []
    for selector, name, description, font_id in NAV_FONTS:
        base, off_tbl, data_ptr = _read_descriptor(raw, font_id)
        offsets = struct.unpack("<256H", raw[off_tbl : off_tbl + 512])
        glyphs: Dict[int, Glyph] = {}
        for code in range(256):
            offset = offsets[code]
            if offset == 0xFFFF:
                continue
            start = data_ptr + offset
            header = raw[start : start + 5]
            if len(header) < 5:
                continue
            w, h, x_off, y_off, advance = struct.unpack("<5B", header)
            row_bytes = (w + 7) // 8
            bitmap = raw[start + 5 : start + 5 + row_bytes * h]
            glyphs[code] = Glyph(w, h, x_off, y_off, advance, bitmap.hex())
        fonts.append(
            Font(selector, name, description, font_id, base, off_tbl, data_ptr, glyphs)
        )
    return fonts


def font_by_selector(fonts: List[Font], selector: int) -> Font:
    for font in fonts:
        if font.selector == selector:
            return font
    raise KeyError(f"font selector {selector} not found")


def fonts_json(firmware: Optional[str] = None) -> dict:
    """The viewer payload: {fonts: [{selector, name, description, glyphs}]}.

    ``glyphs`` maps the decimal codepoint string to
    ``{w, h, xo, yo, adv, hex}`` (hex = 1bpp LSB-first row-major bitmap).
    """
    fonts = extract_fonts(firmware)
    return {"fonts": [font.to_dict() for font in fonts]}


def summary(firmware: Optional[str] = None) -> str:
    """Human-readable one-line summary of every extracted font."""
    lines = []
    for font in extract_fonts(firmware):
        codes = sorted(font.glyphs)
        lines.append(
            f"selector {font.selector} -> font {font.font_id} {font.name!r}: "
            f"{len(codes)} glyphs (0x{codes[0]:02x}..0x{codes[-1]:02x}), "
            f"descriptor {font.descriptor:#x}, blob {font.data_ptr:#x}"
        )
    return "\n".join(lines)