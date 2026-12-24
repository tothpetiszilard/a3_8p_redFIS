import os
import tempfile
import unittest

from dis_configurator.kconfig import (
    FirmwareConfig,
    find_sdkconfig,
    firmware_config,
    parse_sdkconfig,
)


class TestParseSdkconfig(unittest.TestCase):
    def test_set_and_unset_lines(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "sdkconfig")
            with open(path, "w", encoding="utf-8") as handle:
                handle.write(
                    "# CONFIG_DIS_NAV_WRAP is not set\n"
                    "CONFIG_BENCH_TEST_MODE=y\n"
                    'CONFIG_VWTP_DASH_TX_ID="VWTP_DASH_TX_ID_ALTERNATIVE"\n'
                )
            values = parse_sdkconfig(path)
        self.assertFalse(values["CONFIG_DIS_NAV_WRAP"])
        self.assertTrue(values["CONFIG_BENCH_TEST_MODE"])
        self.assertEqual('"VWTP_DASH_TX_ID_ALTERNATIVE"', values["CONFIG_VWTP_DASH_TX_ID"])

    def test_bench_mode_and_target(self):
        bench = FirmwareConfig(
            sdkconfig="x", values={"CONFIG_BENCH_TEST_MODE": True}
        )
        self.assertTrue(bench.bench_mode)
        self.assertEqual("esp32 (CONFIG_BENCH_TEST_MODE=y)", bench.target)
        normal = FirmwareConfig(sdkconfig="x", values={})
        self.assertFalse(normal.bench_mode)
        self.assertEqual("esp32", normal.target)

    def test_interesting_filters_options(self):
        cfg = FirmwareConfig(
            sdkconfig="x",
            values={
                "CONFIG_BENCH_TEST_MODE": True,
                "CONFIG_DIS_NAV_ROUTING": True,
                "CONFIG_SOMETHING_ELSE": 1,
            },
        )
        self.assertEqual(
            {"CONFIG_BENCH_TEST_MODE": True, "CONFIG_DIS_NAV_ROUTING": True},
            cfg.interesting(),
        )

    def test_find_sdkconfig_discovers_esp32(self):
        path = find_sdkconfig()
        self.assertTrue(path is None or path.endswith(os.path.join("esp32", "sdkconfig")))

    def test_firmware_config_missing_file(self):
        missing = os.path.join(tempfile.gettempdir(), "nope", "sdkconfig")
        cfg = firmware_config(explicit=missing)
        self.assertEqual(missing, cfg.sdkconfig)
        self.assertFalse(cfg.bench_mode)
        self.assertEqual("esp32", cfg.target)


if __name__ == "__main__":
    unittest.main()