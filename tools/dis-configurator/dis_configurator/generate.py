"""Emitter turning a validated Project into the dis_generated.h page table."""

from __future__ import annotations

from typing import List

from dis_configurator.model import (
    BUILTIN_ENABLERS,
    CONTENT_STRING_MAX,
    DIAG_CHANNELS,
    Project,
    config_files,
    target_for,
    validate,
)

SRC_NAMES = {
    "enginediag": "DIS_DIAG_SRC_ENGINEDIAG",
    "dashdiag": "DIS_DIAG_SRC_DASHDIAG",
}

FONT_NAMES = {"S": "DASHAPP_FONT_S", "L": "DASHAPP_FONT_L"}
MODE_NAMES = {"ADD": "DASHAPP_ADD", "CLEAN": "DASHAPP_CLEAN"}

BANNER = """\
/* ============================================================================
 * DIS page configuration -- GENERATED, do not edit by hand.
 * Regenerate with the PC-side configurator:
 *   python3 -m dis_configurator.cli serve
 * or from a project file:
 *   python3 -m dis_configurator.cli export {project} -o {header}
 *
 * Target: {target}
 * ========================================================================= */"""


def c_string(text: str) -> str:
    out: List[str] = []
    for ch in text:
        if ch == "\\":
            out.append("\\\\")
        elif ch == '"':
            out.append('\\"')
        elif ch == "\n":
            out.append("\\n")
        elif ch == "\r":
            out.append("\\r")
        elif ch == "\t":
            out.append("\\t")
        else:
            out.append(ch)
    return '"' + "".join(out) + '"'


def _uint(value: int) -> str:
    return f"{value}u"


def _content_fields(mode: str, posX: int, posY: int, text: str, length: int, font: str) -> List[str]:
    return [
        f".mode = {MODE_NAMES[mode]},",
        f".posX = {_uint(posX)},",
        f".posY = {_uint(posY)},",
        f".string = {c_string(text)},",
        f".len = {_uint(length)},",
        f".ft = {FONT_NAMES[font]},",
    ]


def _content_string(text: str, length: int, where: str) -> str:
    """DashApp_ContentType.string is a 14-byte C array: the serialized text
    (including the terminating NUL) and the configured .len must both fit into
    that payload before rendering, otherwise the generated initializer cannot
    initialize the array."""
    if len(text.encode("utf-8")) + 1 > CONTENT_STRING_MAX:
        raise ValueError(
            f"{where}: {text!r} is {len(text.encode('utf-8'))} characters, more than "
            f"the {CONTENT_STRING_MAX - 1} that fit into the {CONTENT_STRING_MAX}-byte "
            f"string[] (terminating NUL included)"
        )
    if length > CONTENT_STRING_MAX:
        raise ValueError(
            f"{where}: len {length} exceeds the {CONTENT_STRING_MAX}-byte string[] payload"
        )
    return text


def _emit_row(row, where: str, indent: str) -> List[str]:
    label, value, diag = row.label, row.value, row.diag
    label_len = label.len if label.len is not None else len(label.text)
    label_text = _content_string(label.text, label_len, f"{where}.label")
    value_text = _content_string(value.format, value.len, f"{where}.value")

    lines = [indent + "{"]
    lines.append(indent + "    .label =")
    lines.append(indent + "    {")
    for field in _content_fields(label.mode, label.posX, label.posY, label_text, label_len, label.font):
        lines.append(indent + "        " + field)
    lines.append(indent + "    },")
    lines.append(indent + "    .value =")
    lines.append(indent + "    {")
    for field in _content_fields(value.mode, value.posX, value.posY, value_text, value.len, value.font):
        lines.append(indent + "        " + field)
    lines.append(indent + "    },")
    lines.append(indent + "    .diag =")
    lines.append(indent + "    {")
    lines.append(indent + "        .src = " + SRC_NAMES[diag.src] + ",")
    if diag.ch in DIAG_CHANNELS.get(diag.src, ()):
        lines.append(indent + "        .ch = " + diag.ch + ",")
    else:
        lines.append(indent + "        .ch = " + _uint(int(diag.ch)) + ",")
    lines.append(indent + "        .timeout = " + _uint(diag.timeout) + ",")
    lines.append(indent + "    },")
    lines.append(indent + "},")
    return lines


def _custom_enablers(project: Project) -> List[str]:
    names = set()
    for page in project.pages:
        if page.enabler is not None and page.enabler not in BUILTIN_ENABLERS:
            names.add(page.enabler)
    return sorted(names)


def render(project: Project) -> str:
    errors = validate(project)
    if errors:
        raise ValueError("invalid project: " + "; ".join(errors))

    project_file, header = config_files(project.bench_mode)
    target = project.target or target_for(project.bench_mode)

    lines: List[str] = []
    lines += BANNER.format(project=project_file, header=header, target=target).split("\n")
    lines.append("")
    lines.append("#ifndef DIS_GENERATED_H_")
    lines.append("#define DIS_GENERATED_H_")
    lines.append("")

    custom = _custom_enablers(project)
    if custom:
        lines.append("/* Custom enabler functions referenced by the page table below */")
        for name in custom:
            lines.append(f"extern bool {name}(void);")
        lines.append("")

    for pi, page in enumerate(project.pages):
        lines.append(f"static const DisRowType disRows{pi}[] =")
        lines.append("{")
        for ri, row in enumerate(page.rows):
            lines += _emit_row(row, f"pages[{pi}].rows[{ri}]", "    ")
        lines.append("};")
        lines.append("")

    lines.append("static const DisPageType disPages[] =")
    lines.append("{")
    for pi, page in enumerate(project.pages):
        lines.append("    {")
        lines.append(f"        .name = {c_string(page.name)},")
        enable = page.enabler
        lines.append(
            "        .enable = " + ("NULL" if (enable is None or enable == "DisEnabler_Always") else enable) + ","
        )
        lines.append(f"        .rowCount = {_uint(len(page.rows))},")
        lines.append(f"        .rows = disRows{pi},")
        lines.append("    },")
    lines.append("};")
    lines.append("")
    lines.append("#endif //DIS_GENERATED_H_")
    lines.append("")

    return "\n".join(lines)