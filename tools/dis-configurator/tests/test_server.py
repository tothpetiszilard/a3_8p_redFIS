import json
import threading
import unittest
import urllib.error
import urllib.request

from dis_configurator.model import default_project
from dis_configurator.server import Handler, make_server


class TestServer(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.server = make_server("127.0.0.1", 0)
        cls.port = cls.server.server_address[1]
        cls.thread = threading.Thread(target=cls.server.serve_forever, daemon=True)
        cls.thread.start()

    @classmethod
    def tearDownClass(cls):
        cls.server.shutdown()
        cls.thread.join(timeout=2)

    def base(self, path):
        return f"http://127.0.0.1:{self.port}{path}"

    def post(self, path, payload):
        request = urllib.request.Request(
            self.base(path),
            data=json.dumps(payload).encode("utf-8"),
            headers={"Content-Type": "application/json"},
        )
        try:
            with urllib.request.urlopen(request, timeout=5) as response:
                return response.status, json.loads(response.read().decode("utf-8"))
        except urllib.error.HTTPError as exc:
            body = json.loads(exc.read().decode("utf-8"))
            exc.close()
            return exc.code, body

    def test_get_editor(self):
        with urllib.request.urlopen(self.base("/"), timeout=5) as response:
            body = response.read().decode("utf-8")
        self.assertEqual(200, response.status)
        self.assertIn("DIS Page Configurator", body)

    def test_get_unknown_path(self):
        try:
            urllib.request.urlopen(self.base("/nope"), timeout=5)
            self.fail("expected 404")
        except urllib.error.HTTPError as exc:
            self.assertEqual(404, exc.code)
            exc.close()

    def test_api_default(self):
        with urllib.request.urlopen(self.base("/api/default"), timeout=5) as response:
            document = json.loads(response.read().decode("utf-8"))
        self.assertEqual(default_project().to_dict(), document)

    def test_api_validate_ok(self):
        status, body = self.post("/api/validate", {"project": default_project().to_dict()})
        self.assertEqual(200, status)
        self.assertEqual([], body["errors"])

    def test_api_validate_bad(self):
        project = default_project().to_dict()
        project["pages"][0]["rows"][0]["diag"]["timeout"] = 99999
        status, body = self.post("/api/validate", {"project": project})
        self.assertEqual(200, status)
        self.assertTrue(any("timeout" in e for e in body["errors"]))

    def test_api_validate_garbage(self):
        status, body = self.post("/api/validate", {"project": {"pages": "nope"}})
        self.assertEqual(400, status)
        self.assertTrue(body["errors"])

    def test_api_export(self):
        status, body = self.post("/api/export", {"project": default_project().to_dict()})
        self.assertEqual(200, status)
        self.assertIn("header", body)
        self.assertIn("static const DisPageType disPages[] =", body["header"])

    def test_api_export_invalid(self):
        project = default_project().to_dict()
        project["pages"][0]["rows"][0]["diag"]["src"] = "telepathy"
        status, body = self.post("/api/export", {"project": project})
        self.assertEqual(200, status)
        self.assertTrue(any("src" in e for e in body["errors"]))


if __name__ == "__main__":
    unittest.main()