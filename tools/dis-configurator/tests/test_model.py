import unittest

from dis_configurator.model import (
    BENCH_TARGET,
    DASHDIAG_CHANNELS,
    ENGINEDIAG_CHANNELS,
    NORMAL_TARGET,
    Page,
    Project,
    default_project,
    validate,
)


class TestDefaultProject(unittest.TestCase):
    def test_default_valid(self):
        project = default_project()
        self.assertEqual([], validate(project))

    def test_default_roundtrip(self):
        project = default_project()
        restored = Project.from_json(project.to_json())
        self.assertEqual(project.to_dict(), restored.to_dict())

    def test_default_has_one_page_three_rows(self):
        project = default_project()
        self.assertEqual(1, len(project.pages))
        self.assertEqual(3, len(project.pages[0].rows))
        self.assertIsNone(project.pages[0].enabler)

    def test_default_normal_is_enginediag(self):
        project = default_project()
        self.assertFalse(project.bench_mode)
        self.assertEqual(NORMAL_TARGET, project.target)
        self.assertTrue(
            all(row.diag.src == "enginediag" for row in project.pages[0].rows)
        )

    def test_default_bench_is_dashdiag(self):
        project = default_project(bench_mode=True)
        self.assertTrue(project.bench_mode)
        self.assertEqual(BENCH_TARGET, project.target)
        self.assertEqual([], validate(project))
        self.assertTrue(
            all(row.diag.src == "dashdiag" for row in project.pages[0].rows)
        )

    def test_bench_mode_roundtrip(self):
        project = default_project(bench_mode=True)
        restored = Project.from_json(project.to_json())
        self.assertTrue(restored.bench_mode)
        self.assertEqual(project.to_dict(), restored.to_dict())


class TestBenchModeValidation(unittest.TestCase):
    """Dis_Init() inits exactly one diag source, so a project may only use
    the source of its configuration (no mixed enginediag/dashdiag pages)."""

    def test_enginediag_row_in_bench_mode(self):
        project = default_project(bench_mode=True)
        project.pages[0].rows[0].diag.src = "enginediag"
        project.pages[0].rows[0].diag.ch = "ENGINEDIAG_CH_IATTEMP7"
        errors = validate(project)
        self.assertTrue(any("EngineDiag_Init" in e for e in errors))

    def test_dashdiag_row_in_normal_mode(self):
        project = default_project()
        project.pages[0].rows[0].diag.src = "dashdiag"
        project.pages[0].rows[0].diag.ch = "DASHDIAG_CH_VEHICLESPEED"
        errors = validate(project)
        self.assertTrue(any("DashDiag_Init" in e for e in errors))

    def test_mixed_project_rejected(self):
        project = default_project()
        bench_row = default_project(bench_mode=True).pages[0].rows[0]
        project.pages[0].rows.append(bench_row)
        errors = validate(project)
        self.assertTrue(any("'dashdiag'" in e for e in errors))

    def test_matching_source_accepted(self):
        project = default_project(bench_mode=True)
        project.pages[0].rows[0].diag.src = "dashdiag"
        project.pages[0].rows[0].diag.ch = "DASHDIAG_CH_VEHICLESPEED"
        self.assertEqual([], validate(project))


class TestValidation(unittest.TestCase):
    def test_no_pages(self):
        project = Project(pages=[])
        errors = validate(project)
        self.assertTrue(any("pages" in e for e in errors))

    def test_page_without_rows(self):
        project = Project(pages=[Page(name="Empty", enabler=None, rows=[])])
        errors = validate(project)
        self.assertTrue(any("rows" in e for e in errors))

    def test_bad_enabler_name(self):
        project = default_project()
        project.pages[0].enabler = "my enabler!"
        errors = validate(project)
        self.assertTrue(any("enabler" in e for e in errors))

    def test_unknown_channel(self):
        project = default_project()
        project.pages[0].rows[0].diag.ch = "DASHDIAG_CH_NOPE"
        errors = validate(project)
        self.assertTrue(any("diag.ch" in e for e in errors))

    def test_numeric_channel_accepted(self):
        project = default_project()
        project.pages[0].rows[0].diag.ch = "3"
        self.assertEqual([], validate(project))

    def test_numeric_channel_bounds(self):
        project = default_project()
        project.pages[0].rows[0].diag.ch = "0"
        project.pages[0].rows[1].diag.ch = "255"
        self.assertEqual([], validate(project))

    def test_numeric_channel_negative_rejected(self):
        project = default_project()
        project.pages[0].rows[0].diag.ch = "-1"
        errors = validate(project)
        self.assertTrue(any("diag.ch" in e for e in errors))

    def test_numeric_channel_too_large_rejected(self):
        project = default_project()
        project.pages[0].rows[0].diag.ch = "300"
        errors = validate(project)
        self.assertTrue(any("diag.ch" in e for e in errors))

    def test_channel_wrong_source(self):
        project = default_project()
        project.pages[0].rows[0].diag.src = "enginediag"
        project.pages[0].rows[0].diag.ch = "DASHDIAG_CH_VEHICLESPEED"
        errors = validate(project)
        self.assertTrue(any("diag.ch" in e for e in errors))

    def test_out_of_range_positions(self):
        project = default_project()
        project.pages[0].rows[0].label.posX = 300
        project.pages[0].rows[0].value.posY = -1
        errors = validate(project)
        self.assertEqual(2, len(errors))

    def test_timeout_range(self):
        project = default_project()
        project.pages[0].rows[0].diag.timeout = 70000
        errors = validate(project)
        self.assertTrue(any("timeout" in e for e in errors))

    def test_bad_font_and_mode(self):
        project = default_project()
        project.pages[0].rows[0].label.font = "XL"
        project.pages[0].rows[0].value.mode = "OVERWRITE"
        errors = validate(project)
        self.assertEqual(2, len(errors))

    def test_empty_label_text(self):
        project = default_project()
        project.pages[0].rows[0].label.text = ""
        errors = validate(project)
        self.assertTrue(any("label.text" in e for e in errors))

    def test_label_text_13_chars_accepted(self):
        project = default_project()
        project.pages[0].rows[0].label.text = "x" * 13
        self.assertEqual([], validate(project))

    def test_label_text_14_chars_rejected(self):
        project = default_project()
        project.pages[0].rows[0].label.text = "x" * 14
        errors = validate(project)
        self.assertTrue(any("label.text" in e for e in errors))

    def test_label_text_utf8_rejected(self):
        project = default_project()
        project.pages[0].rows[0].label.text = "á" * 8
        errors = validate(project)
        self.assertTrue(any("label.text" in e for e in errors))

    def test_format_13_chars_accepted(self):
        project = default_project()
        project.pages[0].rows[0].value.format = "x" * 13
        self.assertEqual([], validate(project))

    def test_format_14_chars_rejected(self):
        project = default_project()
        project.pages[0].rows[0].value.format = "x" * 14
        errors = validate(project)
        self.assertTrue(any("value.format" in e for e in errors))

    def test_too_many_rows(self):
        project = default_project()
        row = project.pages[0].rows[0]
        project.pages[0].rows = [row] * 300
        errors = validate(project)
        self.assertTrue(any("255" in e for e in errors))


class TestChannelTables(unittest.TestCase):
    def test_engine_channels_count(self):
        self.assertEqual(15, len(ENGINEDIAG_CHANNELS))

    def test_dash_channels_count(self):
        self.assertEqual(6, len(DASHDIAG_CHANNELS))


if __name__ == "__main__":
    unittest.main()