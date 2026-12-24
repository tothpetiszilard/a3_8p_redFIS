"""Firmware Kconfig state (``sdkconfig``) read by the configurator.

The ``dis`` core picks its diagnostic source at compile time::

    #if (1 == CONFIG_BENCH_TEST_MODE)
    DashDiag_Init();
    #else
    EngineDiag_Init();
    #endif

so a project's diag sources are only valid for the matching firmware
configuration: bench mode allows ``dashdiag`` rows only (``EngineDiag_Init()``
is never called), normal mode allows ``enginediag`` rows only. The GUI shows
the target from here and the server serves it through ``/api/target``.

``sdkconfig`` is located via the ``DIS_SDKCONFIG`` env var or by walking up
from the package directory looking for ``esp32/sdkconfig``.
"""

from __future__ import annotations

import os
import re
from dataclasses import dataclass, field
from typing import Dict, Optional

from dis_configurator.model import BENCH_TARGET, NORMAL_TARGET

PACKAGE_DIR = os.path.dirname(os.path.abspath(__file__))

CONFIG_SET_RE = re.compile(r"^(CONFIG_[A-Z0-9_]+)=(.+)$")
CONFIG_UNSET_RE = re.compile(r"^#\s+(CONFIG_[A-Z0-9_]+)\s+is not set\s*$")

# options worth surfacing in the GUI / `cli target`
INTERESTING = (
    "CONFIG_BENCH_TEST_MODE",
    "CONFIG_DIS_NAV_ROUTING",
    "CONFIG_DIS_NAV_WRAP",
    "CONFIG_DIS_STALKBUTTON_RESET_EXIT_ENTER",
    "CONFIG_DIS_ENABLER_NAV_READY",
    "CONFIG_VWTP_NAV_ROUTING",
)


@dataclass
class FirmwareConfig:
    """Parsed firmware Kconfig state (the configurator's 'target')."""

    sdkconfig: str
    values: Dict[str, object] = field(default_factory=dict)

    @property
    def bench_mode(self) -> bool:
        return self.values.get("CONFIG_BENCH_TEST_MODE", False) is True

    @property
    def target(self) -> str:
        return BENCH_TARGET if self.bench_mode else NORMAL_TARGET

    def interesting(self) -> Dict[str, object]:
        return {key: self.values[key] for key in INTERESTING if key in self.values}


def find_sdkconfig(explicit: Optional[str] = None) -> Optional[str]:
    """Return the sdkconfig path (explicit, env var, or discovered)."""
    if explicit:
        return explicit
    env = os.environ.get("DIS_SDKCONFIG")
    if env:
        return env
    directory = PACKAGE_DIR
    for _ in range(6):
        candidate = os.path.join(directory, "esp32", "sdkconfig")
        if os.path.isfile(candidate):
            return candidate
        parent = os.path.dirname(directory)
        if parent == directory:
            break
        directory = parent
    return None


def parse_sdkconfig(path: str) -> Dict[str, object]:
    """Parse ``CONFIG_FOO=y`` / ``# CONFIG_FOO is not set`` lines."""
    values: Dict[str, object] = {}
    with open(path, "r", encoding="utf-8", errors="replace") as handle:
        for line in handle:
            line = line.strip()
            match = CONFIG_SET_RE.match(line)
            if match:
                key, value = match.groups()
                values[key] = value == "y" if value in ("y", "n") else value
                continue
            match = CONFIG_UNSET_RE.match(line)
            if match:
                values[match.group(1)] = False
    return values


def firmware_config(explicit: Optional[str] = None) -> FirmwareConfig:
    """Read the firmware Kconfig state (missing sdkconfig -> normal target)."""
    path = find_sdkconfig(explicit)
    if path is None or not os.path.isfile(path):
        return FirmwareConfig(sdkconfig=path or "", values={})
    return FirmwareConfig(sdkconfig=path, values=parse_sdkconfig(path))