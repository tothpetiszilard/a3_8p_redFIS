import os
import unittest

from dis_configurator.model import (
    Diag,
    Label,
    Page,
    Project,
    Row,
    Value,
    default_project,
)
from dis_configurator.generate import render

FIRMWARE_DIR = os.path.normpath(os.path.join(
    os.path.dirname(os.path.abspath(__file__)),
    "..", "..", "..", "esp32", "components", "dis",
))
FIRMWARE_HEADER = os.path.join(FIRMWARE_DIR, "dis_generated.h")
FIRMWARE_BENCH_HEADER = os.path.join(FIRMWARE_DIR, "dis_generated_bench.h")


class TestBundledHeaders(unittest.TestCase):
    def test_normal_header_matches_default_project(self):
        with open(FIRMWARE_HEADER, "r", encoding="utf-8") as handle:
            bundled = handle.read()
        self.assertEqual(bundled, render(default_project()))

    def test_bench_header_matches_bench_default_project(self):
        with open(FIRMWARE_BENCH_HEADER, "r", encoding="utf-8") as handle:
            bundled = handle.read()
        self.assertEqual(bundled, render(default_project(bench_mode=True)))


class TestRenderStructure(unittest.TestCase):
    def test_guard_and_tables(self):
        header = render(default_project())
        self.assertIn("#ifndef DIS_GENERATED_H_", header)
        self.assertIn("#define DIS_GENERATED_H_", header)
        self.assertIn("#endif //DIS_GENERATED_H_", header)
        self.assertIn("static const DisRowType disRows0[] =", header)
        self.assertIn("static const DisPageType disPages[] =", header)

    def test_target_in_banner(self):
        project = default_project()
        project.target = "esp32 (my target note)"
        header = render(project)
        self.assertIn(" * Target: esp32 (my target note)", header)

    def test_banner_names_the_config_files(self):
        header = render(default_project())
        self.assertIn("export project.json -o dis_generated.h", header)
        bench = render(default_project(bench_mode=True))
        self.assertIn("export project_bench.json -o dis_generated_bench.h", bench)

    def test_empty_target_falls_back_to_config_target(self):
        project = default_project(bench_mode=True)
        project.target = ""
        header = render(project)
        self.assertIn(" * Target: esp32 (CONFIG_BENCH_TEST_MODE=y)", header)

    def test_deterministic(self):
        self.assertEqual(render(default_project()), render(default_project()))

    def test_row_count(self):
        header = render(default_project())
        self.assertIn(".rowCount = 3u,", header)

    def test_named_channels(self):
        header = render(default_project(bench_mode=True))
        self.assertIn(".ch = DASHDIAG_CH_VEHICLESPEED,", header)
        self.assertIn(".ch = DASHDIAG_CH_OILPRESSURE,", header)
        self.assertIn(".ch = DASHDIAG_CH_FUELLEVEL1,", header)

    def test_numeric_channel_fallback(self):
        project = default_project()
        project.pages[0].rows[0].diag.ch = "5"
        header = render(project)
        self.assertIn(".ch = 5u,", header)

    def test_src_mapping(self):
        project = default_project()
        project.pages[0].rows[0].diag.src = "enginediag"
        project.pages[0].rows[0].diag.ch = "ENGINEDIAG_CH_IATTEMP7"
        header = render(project)
        self.assertIn(".src = DIS_DIAG_SRC_ENGINEDIAG,", header)
        self.assertIn(".ch = ENGINEDIAG_CH_IATTEMP7,", header)

    def test_multiple_pages_get_separate_row_arrays(self):
        project = default_project()
        project.pages.append(Page(name="Trip", enabler=None, rows=[default_project().pages[0].rows[0]]))
        header = render(project)
        self.assertIn("static const DisRowType disRows0[] =", header)
        self.assertIn("static const DisRowType disRows1[] =", header)
        self.assertIn(".rows = disRows0,", header)
        self.assertIn(".rows = disRows1,", header)


class TestEnablers(unittest.TestCase):
    def test_null_enabler_emits_null(self):
        header = render(default_project())
        self.assertIn(".enable = NULL,", header)
        self.assertNotIn("extern bool", header)

    def test_builtin_enabler_no_extern(self):
        project = default_project()
        project.pages[0].enabler = "DisEnabler_NavReady"
        header = render(project)
        self.assertIn(".enable = DisEnabler_NavReady,", header)
        self.assertNotIn("extern bool", header)

    def test_always_enabler_emits_null(self):
        project = default_project()
        project.pages[0].enabler = "DisEnabler_Always"
        header = render(project)
        self.assertIn(".enable = NULL,", header)

    def test_custom_enabler_emits_extern(self):
        project = default_project()
        project.pages[0].enabler = "DisEnabler_TripComputer"
        header = render(project)
        self.assertIn("extern bool DisEnabler_TripComputer(void);", header)
        self.assertIn(".enable = DisEnabler_TripComputer,", header)

    def test_custom_enablers_deduplicated_and_sorted(self):
        project = default_project()
        project.pages[0].enabler = "DisEnabler_Zebra"
        project.pages.append(Page(name="B", enabler="DisEnabler_Apple", rows=[project.pages[0].rows[0]]))
        project.pages.append(Page(name="C", enabler="DisEnabler_Zebra", rows=[project.pages[0].rows[0]]))
        header = render(project)
        self.assertEqual(
            1, header.count("extern bool DisEnabler_Zebra(void);")
        )
        self.assertIn("extern bool DisEnabler_Apple(void);", header)
        self.assertLess(
            header.index("extern bool DisEnabler_Apple"),
            header.index("extern bool DisEnabler_Zebra"),
        )


class TestEscaping(unittest.TestCase):
    def test_quote_and_backslash(self):
        project = default_project()
        project.pages[0].rows[0].label.text = 'a"b\\c'
        header = render(project)
        self.assertIn(r'.string = "a\"b\\c",', header)

    def test_newline_and_tab(self):
        project = default_project()
        project.pages[0].rows[0].label.text = "a\nb\tc"
        header = render(project)
        self.assertIn(r'.string = "a\nb\tc",', header)

    def test_page_name_escaped(self):
        project = default_project()
        project.pages[0].name = 'say "hi"'
        header = render(project)
        self.assertIn('.name = "say \\"hi\\"",', header)


class TestRenderRejectsInvalid(unittest.TestCase):
    def test_invalid_project_raises(self):
        project = default_project()
        project.pages[0].rows[0].diag.timeout = -5
        with self.assertRaises(ValueError):
            render(project)

    def test_oversized_label_text_raises(self):
        project = default_project()
        project.pages[0].rows[0].label.text = "x" * 14
        with self.assertRaises(ValueError):
            render(project)

    def test_oversized_format_raises(self):
        project = default_project()
        project.pages[0].rows[0].value.format = "x" * 14
        with self.assertRaises(ValueError):
            render(project)

    def test_oversized_len_raises(self):
        project = default_project()
        project.pages[0].rows[0].value.len = 15
        with self.assertRaises(ValueError):
            render(project)

    def test_len_boundary_accepted(self):
        project = default_project()
        project.pages[0].rows[0].label.len = 14
        self.assertIn(".len = 14u,", render(project))

    def test_error_names_the_offending_row(self):
        project = default_project()
        project.pages[0].rows[0].label.text = "x" * 14
        with self.assertRaises(ValueError) as ctx:
            render(project)
        self.assertIn("pages[0].rows[0].label", str(ctx.exception))


if __name__ == "__main__":
    unittest.main()