"""Command line interface of the DIS page configurator.

    python3 -m dis_configurator.cli export project.json -o dis_generated.h
    python3 -m dis_configurator.cli validate project.json
    python3 -m dis_configurator.cli default [--config normal|bench]
    python3 -m dis_configurator.cli target
    python3 -m dis_configurator.cli fonts [--bin path/to/firmwareDump.bin]
    python3 -m dis_configurator.cli serve [--port 8224]
"""

from __future__ import annotations

import argparse
import json
import sys
from typing import List, Optional

from dis_configurator.model import Project, default_project
from dis_configurator.generate import render
from dis_configurator.model import DisConfigError, validate


def _load_project(path: str) -> Project:
    with open(path, "r", encoding="utf-8") as handle:
        return Project.from_json(handle.read())


def cmd_export(args: argparse.Namespace) -> int:
    project = _load_project(args.project)
    errors = validate(project)
    if errors:
        for error in errors:
            print(f"error: {error}", file=sys.stderr)
        return 1
    header = render(project)
    if args.check:
        try:
            with open(args.output, "r", encoding="utf-8") as handle:
                current = handle.read()
        except OSError:
            current = None
        if current != header:
            print(f"{args.output}: differs from the generated header", file=sys.stderr)
            return 1
        print(f"{args.output}: up to date")
        return 0
    with open(args.output, "w", encoding="utf-8") as handle:
        handle.write(header)
    print(f"wrote {args.output}")
    return 0


def cmd_validate(args: argparse.Namespace) -> int:
    project = _load_project(args.project)
    errors = validate(project)
    if errors:
        for error in errors:
            print(f"error: {error}", file=sys.stderr)
        return 1
    print("ok")
    return 0


def cmd_default(args: argparse.Namespace) -> int:
    print(default_project(bench_mode=(args.config == "bench")).to_json())
    return 0


def cmd_target(args: argparse.Namespace) -> int:
    from dis_configurator.kconfig import firmware_config

    cfg = firmware_config(args.sdkconfig)
    if not cfg.sdkconfig:
        print(
            "error: sdkconfig not found (set DIS_SDKCONFIG or pass --sdkconfig)",
            file=sys.stderr,
        )
        return 1
    print(f"sdkconfig: {cfg.sdkconfig}")
    print(f"target: {cfg.target}")
    for key, value in cfg.interesting().items():
        print(f"  {key} = {value!r}")
    return 0


def cmd_serve(args: argparse.Namespace) -> int:
    from dis_configurator.server import serve

    serve(host=args.host, port=args.port)
    return 0


def cmd_fonts(args: argparse.Namespace) -> int:
    from dis_configurator.fonts import summary

    try:
        print(summary(args.bin))
    except OSError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1
    return 0


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(prog="dis_configurator", description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)

    export = sub.add_parser("export", help="render dis_generated.h from a project file")
    export.add_argument("project", help="path to the project JSON file")
    export.add_argument("-o", "--output", default="dis_generated.h", help="output header path")
    export.add_argument("--check", action="store_true", help="fail when the output differs")
    export.set_defaults(func=cmd_export)

    validate_parser = sub.add_parser("validate", help="validate a project file")
    validate_parser.add_argument("project", help="path to the project JSON file")
    validate_parser.set_defaults(func=cmd_validate)

    default_parser = sub.add_parser("default", help="print the stock project JSON")
    default_parser.add_argument(
        "--config",
        choices=["normal", "bench"],
        default="normal",
        help="which configuration's stock project to print",
    )
    default_parser.set_defaults(func=cmd_default)

    target_parser = sub.add_parser("target", help="print the firmware Kconfig state")
    target_parser.add_argument(
        "--sdkconfig",
        default=None,
        help="sdkconfig path (default: DIS_SDKCONFIG or the discovered esp32/sdkconfig)",
    )
    target_parser.set_defaults(func=cmd_target)

    fonts_parser = sub.add_parser("fonts", help="summarize the firmware nav fonts")
    fonts_parser.add_argument("--bin", default=None, help="firmware image path (default: env DIS_FIRMWARE_BIN or the known Ghidra copy)")
    fonts_parser.set_defaults(func=cmd_fonts)

    serve_parser = sub.add_parser("serve", help="run the graphical configurator GUI")
    serve_parser.add_argument("--host", default="127.0.0.1")
    serve_parser.add_argument("--port", type=int, default=8224)
    serve_parser.set_defaults(func=cmd_serve)

    return parser


def main(argv: Optional[List[str]] = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())