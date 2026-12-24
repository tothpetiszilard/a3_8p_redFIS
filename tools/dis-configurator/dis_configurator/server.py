"""Local web GUI: stdlib HTTP server serving the graphical editor.

    python3 -m dis_configurator.cli serve --port 8224

Endpoints:
    GET  /                editor page
    GET  /fonts.html      cluster font viewer page
    GET  /api/fonts.json  every nav-protocol font extracted from the firmware
    GET  /api/target      firmware Kconfig state (target, bench mode, options)
    GET  /api/default     stock project JSON (?config=normal|bench)
    POST /api/validate    {"project": ...} -> {"errors": [...]}
    POST /api/export      {"project": ...} -> {"header": "..."} or {"errors": [...]}

The firmware Kconfig state (esp32/sdkconfig) is read once at startup: it is
the target note of the generated headers and decides which configuration is
active in the firmware (CONFIG_BENCH_TEST_MODE).
"""

from __future__ import annotations

import json
import os
import socketserver
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse

from dis_configurator.model import Project, default_project, validate
from dis_configurator.generate import render
from dis_configurator.kconfig import FirmwareConfig, firmware_config

WEB_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "web")

_fonts_cache = None
_fonts_error = None

_config_cache = None


def firmware_cfg() -> FirmwareConfig:
    """Read and cache the firmware Kconfig state (one shot per process)."""
    global _config_cache
    if _config_cache is None:
        _config_cache = firmware_config()
    return _config_cache


def target_payload() -> dict:
    cfg = firmware_cfg()
    return {
        "target": cfg.target,
        "benchMode": cfg.bench_mode,
        "sdkconfig": cfg.sdkconfig,
        "options": cfg.interesting(),
    }


def fonts_payload() -> dict:
    """Extract and cache the firmware font tables (one shot per process)."""
    global _fonts_cache, _fonts_error
    if _fonts_cache is None and _fonts_error is None:
        try:
            from dis_configurator.fonts import fonts_json

            _fonts_cache = fonts_json()
        except OSError as exc:
            _fonts_error = str(exc)
    return _fonts_cache


class ConfiguratorServer(ThreadingHTTPServer):
    """ThreadingHTTPServer without the getfqdn() lookup in server_bind().

    The reverse DNS lookup of the bind address can stall for tens of seconds
    on some resolvers; the GUI only ever serves 127.0.0.1."""

    def server_bind(self) -> None:
        socketserver.TCPServer.server_bind(self)
        self.server_name = self.server_address[0]
        self.server_port = self.server_address[1]


class Handler(BaseHTTPRequestHandler):
    project_file: str = ""

    def log_message(self, fmt: str, *args) -> None:
        pass

    def _send(self, status: int, body: bytes, content_type: str) -> None:
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def _send_json(self, status: int, payload: object) -> None:
        self._send(status, json.dumps(payload).encode("utf-8"), "application/json")

    def do_GET(self) -> None:
        url = urlparse(self.path)
        if url.path == "/api/target":
            self._send_json(200, target_payload())
            return
        if url.path == "/api/default":
            query = parse_qs(url.query)
            config = (query.get("config") or [""])[0]
            if config == "bench":
                bench_mode = True
            elif config == "normal":
                bench_mode = False
            else:
                bench_mode = firmware_cfg().bench_mode
            self._send_json(200, default_project(bench_mode=bench_mode).to_dict())
            return
        if url.path == "/api/fonts.json":
            payload = fonts_payload()
            if payload is None:
                self._send_json(500, {"errors": [_fonts_error or "font extraction failed"]})
                return
            self._send_json(200, payload)
            return
        if url.path in ("/fonts.html", "/fonts"):
            with open(os.path.join(WEB_DIR, "fontviewer.html"), "rb") as handle:
                self._send(200, handle.read(), "text/html; charset=utf-8")
            return
        if url.path == "/" or url.path == "/index.html":
            with open(os.path.join(WEB_DIR, "index.html"), "rb") as handle:
                self._send(200, handle.read(), "text/html; charset=utf-8")
            return
        self._send(404, b"not found", "text/plain")

    def do_POST(self) -> None:
        if self.path not in ("/api/validate", "/api/export"):
            self._send_json(404, {"errors": ["unknown endpoint"]})
            return
        length = int(self.headers.get("Content-Length", "0"))
        raw = self.rfile.read(length) if length else b"{}"
        try:
            document = json.loads(raw.decode("utf-8"))
            project = Project.from_dict(document.get("project", document))
        except (ValueError, AttributeError, TypeError) as exc:
            self._send_json(400, {"errors": [f"bad project JSON: {exc}"]})
            return

        errors = validate(project)
        if self.path == "/api/validate":
            self._send_json(200, {"errors": errors})
            return

        if errors:
            self._send_json(200, {"errors": errors})
            return
        try:
            header = render(project)
        except ValueError as exc:
            self._send_json(500, {"errors": [str(exc)]})
            return
        self._send_json(200, {"header": header})


def make_server(host: str = "127.0.0.1", port: int = 8224) -> ConfiguratorServer:
    return ConfiguratorServer(("" if host in ("0.0.0.0", "") else host, port), Handler)


def serve(host: str = "127.0.0.1", port: int = 8224) -> None:
    cfg = firmware_cfg()
    server = make_server(host, port)
    print(f"DIS configurator GUI: http://{host}:{port}/")
    if cfg.sdkconfig:
        print(f"Target: {cfg.target}  ({cfg.sdkconfig})")
    else:
        print("Target: esp32  (sdkconfig not found, set DIS_SDKCONFIG)")
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()