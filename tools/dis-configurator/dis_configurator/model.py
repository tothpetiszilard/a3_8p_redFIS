"""Data model of a DIS page configuration project.

The project is a plain JSON document consumed and produced by the CLI and the
web GUI::

    {
      "schema": 1,
      "target": "esp32 (CONFIG_BENCH_TEST_MODE=y at generation time)",
      "pages": [
        {
          "name": "Status",
          "enabler": null,
          "rows": [
            {
              "label": {"text": "Speed:", "posX": 1, "posY": 11,
                        "font": "S", "mode": "ADD", "len": 5},
              "value": {"posX": 24, "posY": 11, "font": "L", "mode": "ADD",
                        "len": 4, "format": "%- 3d C"},
              "diag": {"src": "dashdiag", "ch": "DASHDIAG_CH_VEHICLESPEED",
                       "timeout": 2000}
            }
          ]
        }
      ]
    }

An enabler is the name of a ``bool (void)`` function deciding page
availability at runtime: ``null`` (or ``DisEnabler_Always``) means the page is
always reachable, any other identifier references a built-in or application
provided enabler function.
"""

from __future__ import annotations

import re
from dataclasses import dataclass
from typing import List, Optional

SCHEMA = 1

IDENT_RE = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")

ENGINEDIAG_CHANNELS = (
    "ENGINEDIAG_CH_COOLANTTEMP1",
    "ENGINEDIAG_CH_DURMI1",
    "ENGINEDIAG_CH_QMI1",
    "ENGINEDIAG_CH_ENGINESPEED1",
    "ENGINEDIAG_CH_IATTEMP7",
    "ENGINEDIAG_CH_FUELTEMP",
    "ENGINEDIAG_CH_COOLANTTEMP7",
    "ENGINEDIAG_CH_OILTEMP",
    "ENGINEDIAG_CH_ENGINETEMP62",
    "ENGINEDIAG_CH_COOLERTEMP62",
    "ENGINEDIAG_CH_AMBITEMP62",
    "ENGINEDIAG_CH_IATTEMP62",
    "ENGINEDIAG_CH_EGTEMP67",
    "ENGINEDIAG_CH_EGTEMP74",
    "ENGINEDIAG_CH_LAMBDA74",
)

DASHDIAG_CHANNELS = (
    "DASHDIAG_CH_VEHICLESPEED",
    "DASHDIAG_CH_ENGINESPEED",
    "DASHDIAG_CH_OILPRESSURE",
    "DASHDIAG_CH_COOLANTTEMP",
    "DASHDIAG_CH_FUELLEVEL1",
    "DASHDIAG_CH_FUELLEVEL2",
)

DIAG_CHANNELS = {"enginediag": ENGINEDIAG_CHANNELS, "dashdiag": DASHDIAG_CHANNELS}

BUILTIN_ENABLERS = ("DisEnabler_Always", "DisEnabler_NavReady")

FONTS = ("S", "L")
MODES = ("ADD", "CLEAN")
DIAG_SRCS = ("enginediag", "dashdiag")


class DisConfigError(ValueError):
    """Raised when a project document fails validation."""


def _channels_for(src: str) -> List[str]:
    return list(DIAG_CHANNELS.get(src, ()))


@dataclass
class Label:
    text: str = "Label:"
    posX: int = 1
    posY: int = 0
    font: str = "S"
    mode: str = "ADD"
    len: Optional[int] = None

    def to_dict(self) -> dict:
        out = {
            "text": self.text,
            "posX": self.posX,
            "posY": self.posY,
            "font": self.font,
            "mode": self.mode,
        }
        if self.len is not None:
            out["len"] = self.len
        return out

    @staticmethod
    def from_dict(data: dict) -> "Label":
        return Label(
            text=str(data.get("text", "Label:")),
            posX=int(data.get("posX", 1)),
            posY=int(data.get("posY", 0)),
            font=str(data.get("font", "S")),
            mode=str(data.get("mode", "ADD")),
            len=data.get("len"),
        )


@dataclass
class Value:
    posX: int = 24
    posY: int = 0
    font: str = "L"
    mode: str = "ADD"
    len: int = 4
    format: str = ""

    def to_dict(self) -> dict:
        return {
            "posX": self.posX,
            "posY": self.posY,
            "font": self.font,
            "mode": self.mode,
            "len": self.len,
            "format": self.format,
        }

    @staticmethod
    def from_dict(data: dict) -> "Value":
        return Value(
            posX=int(data.get("posX", 24)),
            posY=int(data.get("posY", 0)),
            font=str(data.get("font", "L")),
            mode=str(data.get("mode", "ADD")),
            len=int(data.get("len", 4)),
            format=str(data.get("format", "")),
        )


@dataclass
class Diag:
    src: str = "enginediag"
    ch: str = "0"
    timeout: int = 1000

    def to_dict(self) -> dict:
        return {"src": self.src, "ch": self.ch, "timeout": self.timeout}

    @staticmethod
    def from_dict(data: dict) -> "Diag":
        ch = data.get("ch", 0)
        if not isinstance(ch, str):
            ch = str(ch)
        return Diag(
            src=str(data.get("src", "enginediag")),
            ch=ch,
            timeout=int(data.get("timeout", 1000)),
        )


@dataclass
class Row:
    label: Label
    value: Value
    diag: Diag

    def to_dict(self) -> dict:
        return {
            "label": self.label.to_dict(),
            "value": self.value.to_dict(),
            "diag": self.diag.to_dict(),
        }

    @staticmethod
    def from_dict(data: dict) -> "Row":
        return Row(
            label=Label.from_dict(data.get("label", {})),
            value=Value.from_dict(data.get("value", {})),
            diag=Diag.from_dict(data.get("diag", {})),
        )


@dataclass
class Page:
    name: str = "Page"
    enabler: Optional[str] = None
    rows: List[Row] = None  # type: ignore

    def to_dict(self) -> dict:
        return {
            "name": self.name,
            "enabler": self.enabler,
            "rows": [row.to_dict() for row in self.rows],
        }

    @staticmethod
    def from_dict(data: dict) -> "Page":
        rows = [Row.from_dict(row) for row in data.get("rows", [])]
        return Page(
            name=str(data.get("name", "Page")),
            enabler=data.get("enabler"),
            rows=rows,
        )


@dataclass
class Project:
    pages: List[Page] = None  # type: ignore
    target: str = "esp32"

    def to_dict(self) -> dict:
        return {
            "schema": SCHEMA,
            "target": self.target,
            "pages": [page.to_dict() for page in self.pages],
        }

    @staticmethod
    def from_dict(data: dict) -> "Project":
        pages = [Page.from_dict(page) for page in data.get("pages", [])]
        return Project(pages=pages, target=str(data.get("target", "esp32")))

    @staticmethod
    def from_json(text: str) -> "Project":
        import json

        return Project.from_dict(json.loads(text))

    def to_json(self) -> str:
        import json

        return json.dumps(self.to_dict(), indent=2)


def _check_uint(errors: List[str], where: str, value: object, lo: int, hi: int) -> None:
    if isinstance(value, bool) or not isinstance(value, int):
        errors.append(f"{where}: expected an integer, got {value!r}")
        return
    if value < lo or value > hi:
        errors.append(f"{where}: {value} out of range [{lo}..{hi}]")


def _check_enum(errors: List[str], where: str, value: str, allowed) -> None:
    if value not in allowed:
        errors.append(f"{where}: {value!r} not one of {list(allowed)}")


def validate(project: Project) -> List[str]:
    """Return a list of human readable problems (empty when valid)."""
    errors: List[str] = []

    if not project.pages:
        errors.append("pages: at least one page is required")
        return errors

    for pi, page in enumerate(project.pages):
        prefix = f"pages[{pi}]"
        if page.enabler is not None:
            if not isinstance(page.enabler, str) or not IDENT_RE.match(page.enabler):
                errors.append(f"{prefix}.enabler: {page.enabler!r} is not a valid identifier")

        if not page.rows:
            errors.append(f"{prefix}.rows: page {page.name!r} has no rows")
            continue

        if len(page.rows) > 255:
            errors.append(f"{prefix}.rows: {len(page.rows)} rows exceed 255")

        for ri, row in enumerate(page.rows):
            rprefix = f"{prefix}.rows[{ri}]"
            label, value, diag = row.label, row.value, row.diag

            _check_uint(errors, f"{rprefix}.label.posX", label.posX, 0, 255)
            _check_uint(errors, f"{rprefix}.label.posY", label.posY, 0, 255)
            _check_enum(errors, f"{rprefix}.label.font", label.font, FONTS)
            _check_enum(errors, f"{rprefix}.label.mode", label.mode, MODES)
            if label.len is not None:
                _check_uint(errors, f"{rprefix}.label.len", label.len, 0, 255)
            if not label.text:
                errors.append(f"{rprefix}.label.text: empty label text")

            _check_uint(errors, f"{rprefix}.value.posX", value.posX, 0, 255)
            _check_uint(errors, f"{rprefix}.value.posY", value.posY, 0, 255)
            _check_enum(errors, f"{rprefix}.value.font", value.font, FONTS)
            _check_enum(errors, f"{rprefix}.value.mode", value.mode, MODES)
            _check_uint(errors, f"{rprefix}.value.len", value.len, 0, 255)

            _check_enum(errors, f"{rprefix}.diag.src", diag.src, DIAG_SRCS)
            if diag.src in DIAG_SRCS:
                channels = _channels_for(diag.src)
                if diag.ch not in channels:
                    try:
                        int(diag.ch)
                    except ValueError:
                        errors.append(
                            f"{rprefix}.diag.ch: {diag.ch!r} is neither a known channel "
                            f"nor an integer"
                        )
            _check_uint(errors, f"{rprefix}.diag.timeout", diag.timeout, 0, 65535)

    return errors


def validate_or_raise(project: Project) -> None:
    errors = validate(project)
    if errors:
        raise DisConfigError("; ".join(errors))


def default_project() -> Project:
    """The stock project shipped with the firmware (bench status page)."""
    rows = [
        Row(
            label=Label(text="Speed:", posY=11),
            value=Value(posY=11, format="%- 3d C"),
            diag=Diag(src="dashdiag", ch="DASHDIAG_CH_VEHICLESPEED", timeout=2000),
        ),
        Row(
            label=Label(text="Oil:", posY=21),
            value=Value(posY=21, format="%- 3d C"),
            diag=Diag(src="dashdiag", ch="DASHDIAG_CH_OILPRESSURE", timeout=10000),
        ),
        Row(
            label=Label(text="EGT:", posY=31),
            value=Value(posY=31, format="%- 3d C"),
            diag=Diag(src="dashdiag", ch="DASHDIAG_CH_FUELLEVEL1", timeout=6000),
        ),
    ]
    return Project(
        pages=[Page(name="Status", enabler=None, rows=rows)],
        target="esp32 (CONFIG_BENCH_TEST_MODE=y at generation time)",
    )