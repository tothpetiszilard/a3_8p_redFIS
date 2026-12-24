# DIS Page Configurator

PC-side tool that generates the compile-time page configuration
(`esp32/components/dis/dis_generated.h` / `dis_generated_bench.h`) of the
ESP32 `dis` component.

The firmware side is fully declarative: the `dis` core walks a generated page
table, each page has a variable number of rows (constant label + decoded diag
value) and an optional *enabler* function deciding whether the page is
reachable at runtime. Special pages are simply pages whose enabler returns
false in some operating conditions (e.g. a trip computer that only appears
once the engine is warm, or a page gated on the RNS-E connection).

There are **two parallel configurations**, selected by the firmware Kconfig
option `CONFIG_BENCH_TEST_MODE` (which `Dis_Init()` turns into
`DashDiag_Init()` or `EngineDiag_Init()`):

| Config | Project JSON | Generated header | Diag source |
|---|---|---|---|
| normal | `project.json` | `dis_generated.h` | `enginediag` (Engine ECU via KWP) |
| bench | `project_bench.json` | `dis_generated_bench.h` | `dashdiag` (dashboard channels) |

`dis_cfg.h` includes the matching header through the macro:

```c
#if (1 == CONFIG_BENCH_TEST_MODE)
#include "dis_generated_bench.h"
#else
#include "dis_generated.h"
#endif
```

## Usage

```sh
cd tools/dis-configurator

# graphical configurator (opens the editor in a browser)
python3 -m dis_configurator.cli serve
# -> http://127.0.0.1:8224/

# render the headers from the project files
python3 -m dis_configurator.cli export project.json \
    -o ../../esp32/components/dis/dis_generated.h
python3 -m dis_configurator.cli export project_bench.json \
    -o ../../esp32/components/dis/dis_generated_bench.h

# verify the shipped headers are up to date
python3 -m dis_configurator.cli export project.json \
    -o ../../esp32/components/dis/dis_generated.h --check
python3 -m dis_configurator.cli export project_bench.json \
    -o ../../esp32/components/dis/dis_generated_bench.h --check

# validate a project file
python3 -m dis_configurator.cli validate project.json

# print the stock project JSON of one configuration
python3 -m dis_configurator.cli default [--config normal|bench]

# print the firmware Kconfig state the server reads at startup
python3 -m dis_configurator.cli target [--sdkconfig path]

# summarize the firmware nav fonts (descriptor/blob addresses, glyph counts)
python3 -m dis_configurator.cli fonts [--bin path/to/firmwareDump.bin]
```

The GUI edits the project in the browser; the authoritative generator is the
Python package (`dis_configurator/generate.py`), so CLI and GUI always produce
byte-identical headers. The header carries a **Config** selector
(Normal / Bench): each configuration has its own project state (persisted
separately in `localStorage`), its own JSON file name (`project.json` /
`project_bench.json`) and its own header name (`dis_generated.h` /
`dis_generated_bench.h`) for Save/Load JSON and Export.

## Target and bench mode

`Dis_Init()` inits exactly one diagnostic source at compile time:

```c
#if (1 == CONFIG_BENCH_TEST_MODE)
    DashDiag_Init();      // bench: dashdiag channels only
#else
    EngineDiag_Init();    // normal: engine ECU channels only
#endif
```

so a project must not mix the two sources — a `dashdiag` row in a normal
build (or an `enginediag` row in a bench build) reads from a source whose
`..._Init()` never runs. Validation enforces this from the project's
`benchMode` flag, and the GUI restricts the diag source dropdown to the
selected configuration's source.

The **target** is read from the firmware Kconfig state at server startup
(`esp32/sdkconfig`, or `DIS_SDKCONFIG`): the GUI shows it next to the config
selector (marking which configuration is active in the firmware), and the
generated banner records it. `python3 -m dis_configurator.cli target` prints
the same state on the command line.

## Project document

```json
{
  "schema": 2,
  "target": "esp32 (CONFIG_BENCH_TEST_MODE=y)",
  "benchMode": true,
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

- `benchMode`: which configuration the project belongs to (`false` -> normal /
  `project.json` / `dis_generated.h` / enginediag rows; `true` -> bench /
  `project_bench.json` / `dis_generated_bench.h` / dashdiag rows). It also
  decides which diag sources validate and which header the export names.
- `target`: the firmware target note of the generated banner; the server and
  the GUI derive it from the Kconfig state (schema 1 files without
  `benchMode` load as normal).
- `enabler`: `null` or `DisEnabler_Always` -> always reachable;
  `DisEnabler_NavReady` -> built-in enabler gated on the NavApp connection
  (Kconfig `DIS_ENABLER_NAV_READY`); any other identifier references an
  application-provided `bool (void)` function (the generated header declares
  it `extern`).
- `diag.src`: `enginediag` (Engine ECU via KWP) or `dashdiag` (dashboard
  channels, bench mode) -- only the source of the project's configuration is
  valid.
- `diag.ch`: channel enum name of the selected source, or a raw number.
- `label.len` defaults to the text length; `value.format` is the placeholder
  template of the value cell (the decoder overwrites it at runtime).

## Font viewer

The configurator server also serves a font browser for the cluster's
nav-protocol fonts (`/fonts.html`, linked from the editor header, or directly
`http://127.0.0.1:8224/fonts.html`):

- Every font reachable through the nav protocol `0x57` text-draw command is
  listed in the selector dropdown: **L** (selector 0, font 4), **S**
  (selector 1, font 3), **sp** (selector 2, drawing tiles) and **ascii**
  (selector 3, fixed-pitch ASCII + Latin-1).
- Pick a codepoint (text box, hex box, or the codepoint chips), zoom and pixel
  color; the glyph is blitted 1:1 from the raw firmware bitmap (1bpp,
  LSB-first, row-major) exactly like the cluster blitter.
- Data comes from `/api/fonts.json`, which extracts the four font descriptors
  (table at `0x7AF2C`, stride `0x28`) from the firmware image with
  `dis_configurator/fonts.py`; the image path is the `DIS_FIRMWARE_BIN` env
  var, `--bin`, or the known Ghidra copy of `swVer0980_S.bin`.
- `python3 -m dis_configurator.cli fonts` prints the same extraction summary
  on the command line.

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

The suite covers the model, validation (including the bench-mode diag source
rules), the Kconfig reader, the C generator (including escaping, enabler
emission and channel mapping), the CLI (including the `fonts --bin` image
selection), the font extractor (including synthetic firmware images) and the
HTTP endpoints of the GUI server (including the font viewer endpoints), plus
consistency tests pinning the shipped headers to `render(default_project())`
and `render(default_project(bench_mode=True))`.