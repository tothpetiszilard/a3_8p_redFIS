# DIS Page Configurator

PC-side tool that generates the compile-time page configuration
(`esp32/components/dis/dis_generated.h`) of the ESP32 `dis` component.

The firmware side is fully declarative: the `dis` core walks a generated page
table, each page has a variable number of rows (constant label + decoded diag
value) and an optional *enabler* function deciding whether the page is
reachable at runtime. Special pages are simply pages whose enabler returns
false in some operating conditions (e.g. a trip computer that only appears
once the engine is warm, or a page gated on the RNS-E connection).

## Usage

```sh
cd tools/dis-configurator

# graphical configurator (opens the editor in a browser)
python3 -m dis_configurator.cli serve
# -> http://127.0.0.1:8224/

# render the header from a project file
python3 -m dis_configurator.cli export project.json -o ../../esp32/components/dis/dis_generated.h

# verify the shipped header is up to date
python3 -m dis_configurator.cli export project.json \
    -o ../../esp32/components/dis/dis_generated.h --check

# validate a project file
python3 -m dis_configurator.cli validate project.json

# print the stock project JSON
python3 -m dis_configurator.cli default
```

The GUI edits the project in the browser; the authoritative generator is the
Python package (`dis_configurator/generate.py`), so CLI and GUI always produce
byte-identical headers. `project.json` round-trips through the GUI (Save/Load
JSON) and through `localStorage`.

## Project document

```json
{
  "schema": 1,
  "target": "esp32 (CONFIG_BENCH_TEST_MODE=y at generation time)",
  "pages": [
    {
      "name": "Status",
      "enabler": null,
      "rows": [
        {
          "label": {"text": "Speed:", "posX": 1, "posY": 11, "font": "S", "mode": "ADD"},
          "value": {"posX": 24, "posY": 11, "font": "L", "mode": "ADD", "len": 4, "format": "%- 3d C"},
          "diag": {"src": "dashdiag", "ch": "DASHDIAG_CH_VEHICLESPEED", "timeout": 2000}
        }
      ]
    }
  ]
}
```

- `enabler`: `null` or `DisEnabler_Always` -> always reachable;
  `DisEnabler_NavReady` -> built-in enabler gated on the NavApp connection
  (Kconfig `DIS_ENABLER_NAV_READY`); any other identifier references a
  application-provided `bool (void)` function (the generated header declares
  it `extern`).
- `diag.src`: `enginediag` (Engine ECU via KWP) or `dashdiag` (dashboard
  channels, bench mode).
- `diag.ch`: channel enum name of the selected source, or a raw number.
- `label.len` defaults to the text length; `value.format` is the placeholder
  template of the value cell (the decoder overwrites it at runtime).

## Value X from the label width

The editor computes a row's value X from its label text, using the real
bitmap-font metrics (calibrated against the cluster photo
`tools/cluster_benchMode.png`). The nav area is 64x48 nav units; the firmware
scales text 2x, so one nav unit is half a display pixel:

```
label width in nav units = ceil(sum of label glyph advances in font S / 2)
value posX = labelX + ceil(label width) + 4   (clamped to 31)
```

Label glyph widths come from the embedded font S bitmaps (the same ROM tables
the cluster uses). `Speed:` at X=1 is 28 nav units wide -> `1 + 28 + 4 = 33`,
clamped to 31; `Oil:` (12 nav units) -> 17; `EGT:` (16 nav units) -> 21.

Note the stock firmware and the photo use a **fixed posX=24 for every value
column** rather than a per-label formula, so the formula only reproduces the
photo for the shorter labels — the preview therefore draws the value at the
row's stored `posX` (the `value X` field), not at the formula output. Editing
the label text (or the label X) recomputes the value X live; the `from label`
button next to the value X field recomputes it manually.

## Browser preview

The editor draws a live preview of the nav area on a canvas:

- Grid: 64x48 nav units (light lines every cell, brighter lines every 2 cells
  = every display pixel).
- Scale: `CELL = 10` screen pixels per nav unit, `PX = CELL / 2` per display
  pixel; the canvas is 640x480.
- Fonts: the firmware ROM tables of font S (labels) and font L (values) are
  embedded as hex bitmaps (`FONT_S` / `FONT_L`, codepoints 0x01..0x7A, glyphs
  blitted 1:1 at their ROM width/height), with the VAG charset lowercased via
  the same `a..p -> 0x01..0x10` mapping the firmware uses.
- Position: `x_display = areaX + posX * 2`, `y_display = areaY + posY * 2`
  (2x scaling, matching the firmware's 128x96 nav render).
- Values: instead of the raw `format` string, each row shows an example value
  for its diag channel (`PREVIEW_SAMPLE`, e.g. `128` for `VEHICLESPEED`,
  `4.0` for `OILPRESSURE`), truncated to the row's `len` like the firmware
  string buffer. Unknown/custom channels fall back to the channel name or
  number. The per-row `preview` field overrides the sample text; it is cleared
  when the diag source/channel changes.
- The value is drawn at the row's stored `posX` (the `value X` field), so all
  rows share the same column like the real cluster, instead of following the
  label-length formula.

The firmware rendering model behind the preview (nav protocol commands, font
descriptor/glyph layout, ROM addresses, LSB-first bitmaps, VAG charset
mapping, photo calibration) is documented in `firmware_rendering.md`.

## Tests

```sh
cd tools/dis-configurator
python3 -m unittest discover -s tests -t .
```

The suite covers the model, validation, the C generator (including escaping,
enabler emission and channel mapping), the CLI and the HTTP endpoints of the
GUI server, plus a consistency test pinning the shipped
`dis_generated.h` to `render(default_project())`.