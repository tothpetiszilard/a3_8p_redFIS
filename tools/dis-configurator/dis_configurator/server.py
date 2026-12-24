"""Local web GUI: stdlib HTTP server serving the graphical editor.

    python3 -m dis_configurator.cli serve --port 8224

Endpoints:
    GET  /              editor page
    GET  /api/default   stock project JSON
    POST /api/validate  {"project": ...} -> {"errors": [...]}
    POST /api/export    {"project": ...} -> {"header": "..."} or {"errors": [...]}
"""

from __future__ import annotations

import json
import os
import socketserver
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

from dis_configurator.model import Project, default_project, validate
from dis_configurator.generate import render

WEB_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "web")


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
        if self.path == "/api/default":
            self._send_json(200, default_project().to_dict())
            return
        if self.path == "/" or self.path == "/index.html":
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
    server = make_server(host, port)
    print(f"DIS configurator GUI: http://{host}:{port}/")
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()