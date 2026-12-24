import io
import json
import os
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout

from dis_configurator.cli import main
from dis_configurator.model import Project, default_project, validate


class TestExport(unittest.TestCase):
    def test_export_writes_header(self):
        with tempfile.TemporaryDirectory() as tmp:
            project_path = os.path.join(tmp, "project.json")
            output_path = os.path.join(tmp, "dis_generated.h")
            with open(project_path, "w", encoding="utf-8") as handle:
                handle.write(default_project().to_json())
            with redirect_stdout(io.StringIO()) as out:
                code = main(["export", project_path, "-o", output_path])
            self.assertEqual(0, code)
            self.assertIn("wrote", out.getvalue())
            with open(output_path, "r", encoding="utf-8") as handle:
                header = handle.read()
            self.assertIn("static const DisPageType disPages[] =", header)

    def test_export_check_same(self):
        with tempfile.TemporaryDirectory() as tmp:
            project_path = os.path.join(tmp, "project.json")
            output_path = os.path.join(tmp, "dis_generated.h")
            with open(project_path, "w", encoding="utf-8") as handle:
                handle.write(default_project().to_json())
            with redirect_stdout(io.StringIO()):
                main(["export", project_path, "-o", output_path])
            with redirect_stdout(io.StringIO()):
                code = main(["export", project_path, "-o", output_path, "--check"])
            self.assertEqual(0, code)

    def test_export_check_differs(self):
        with tempfile.TemporaryDirectory() as tmp:
            project_path = os.path.join(tmp, "project.json")
            output_path = os.path.join(tmp, "dis_generated.h")
            with open(project_path, "w", encoding="utf-8") as handle:
                handle.write(default_project().to_json())
            with open(output_path, "w", encoding="utf-8") as handle:
                handle.write("/* stale */\n")
            stderr = io.StringIO()
            with redirect_stderr(stderr):
                code = main(["export", project_path, "-o", output_path, "--check"])
            self.assertEqual(1, code)
            self.assertIn("differs", stderr.getvalue())

    def test_export_invalid_project(self):
        with tempfile.TemporaryDirectory() as tmp:
            project_path = os.path.join(tmp, "project.json")
            output_path = os.path.join(tmp, "dis_generated.h")
            project = default_project()
            project.pages[0].rows[0].diag.timeout = 99999
            with open(project_path, "w", encoding="utf-8") as handle:
                handle.write(project.to_json())
            stderr = io.StringIO()
            with redirect_stderr(stderr):
                code = main(["export", project_path, "-o", output_path])
            self.assertEqual(1, code)
            self.assertIn("timeout", stderr.getvalue())


class TestValidate(unittest.TestCase):
    def test_validate_ok(self):
        with tempfile.TemporaryDirectory() as tmp:
            project_path = os.path.join(tmp, "project.json")
            with open(project_path, "w", encoding="utf-8") as handle:
                handle.write(default_project().to_json())
            stdout = io.StringIO()
            with redirect_stdout(stdout):
                code = main(["validate", project_path])
            self.assertEqual(0, code)
            self.assertEqual("ok\n", stdout.getvalue())

    def test_validate_errors(self):
        with tempfile.TemporaryDirectory() as tmp:
            project_path = os.path.join(tmp, "project.json")
            project = default_project()
            project.pages[0].enabler = "not an identifier"
            with open(project_path, "w", encoding="utf-8") as handle:
                handle.write(project.to_json())
            stderr = io.StringIO()
            with redirect_stderr(stderr):
                code = main(["validate", project_path])
            self.assertEqual(1, code)
            self.assertIn("enabler", stderr.getvalue())


class TestDefault(unittest.TestCase):
    def test_default_prints_valid_json(self):
        stdout = io.StringIO()
        with redirect_stdout(stdout):
            code = main(["default"])
        self.assertEqual(0, code)
        document = json.loads(stdout.getvalue())
        project = Project.from_dict(document)
        self.assertEqual([], validate(project))
        self.assertFalse(project.bench_mode)

    def test_default_bench_config(self):
        stdout = io.StringIO()
        with redirect_stdout(stdout):
            code = main(["default", "--config", "bench"])
        self.assertEqual(0, code)
        document = json.loads(stdout.getvalue())
        project = Project.from_dict(document)
        self.assertEqual([], validate(project))
        self.assertTrue(project.bench_mode)


if __name__ == "__main__":
    unittest.main()