"""Run portable C++ logic tests and validate the actual partition CSV; never flash hardware."""
import configparser
import csv
import os
from pathlib import Path
import shutil
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]


class PartitionTests(unittest.TestCase):
    def setUp(self):
        with (ROOT / "partitions.csv").open(encoding="utf-8-sig") as handle:
            self.rows = [list(map(str.strip, r)) for r in csv.reader(
                line for line in handle if line.strip() and not line.lstrip().startswith("#"))]
        self.by_name = {r[0]: r for r in self.rows}

    def test_boot_metadata_and_two_equal_app_slots(self):
        self.assertEqual(len(self.rows), 4)
        self.assertEqual(self.by_name["nvs"][1:5], ["data", "nvs", "0x9000", "0x5000"])
        self.assertEqual(self.by_name["otadata"][1:5], ["data", "ota", "0xe000", "0x2000"])
        for index, address in enumerate((0x10000, 0x190000)):
            row = self.by_name[f"ota_{index}"]
            self.assertEqual(row[1:3], ["app", f"ota_{index}"])
            self.assertEqual(int(row[3], 0), address)
            self.assertEqual(int(row[4], 0), 0x180000)

    def test_alignment_overlap_flash_bounds_and_reserved_space(self):
        previous_end = 0x9000
        for name, kind, _, offset, size, *_ in self.rows:
            start, length = int(offset, 0), int(size, 0)
            self.assertGreater(length, 0, name)
            self.assertEqual(start % (0x10000 if kind == "app" else 0x1000), 0, name)
            self.assertEqual(length % 0x1000, 0, name)
            self.assertGreaterEqual(start, previous_end, name)
            previous_end = start + length
            self.assertLessEqual(previous_end, 0x400000, name)
        self.assertEqual(0x400000 - previous_end, 0xF0000)

    def test_platformio_uses_this_layout_and_app_limit(self):
        config = configparser.ConfigParser()
        config.read(ROOT / "platformio.ini", encoding="utf-8")
        env = config["env:airm2m_core_esp32c3"]
        self.assertEqual(env["board_build.partitions"], "partitions.csv")
        self.assertEqual(env["board_build.flash_mode"], "dio")
        self.assertEqual(int(env["board_upload.maximum_size"]), 0x180000)


def run_cpp_tests():
    compiler = shutil.which(os.environ.get("CXX", "g++"))
    if not compiler:
        raise RuntimeError("C++ compiler not found. Install g++ or set CXX to its executable path.")
    dependencies = ROOT / ".pio" / "libdeps" / "airm2m_core_esp32c3"
    json_headers = list(dependencies.glob("*/src/ArduinoJson.h"))
    if len(json_headers) != 1:
        raise RuntimeError("ArduinoJson missing. Run: pio pkg install -e airm2m_core_esp32c3")
    output = ROOT / ".pio" / "native-tests"
    output.mkdir(parents=True, exist_ok=True)
    common = [
        compiler, "-std=c++11", "-Wall", "-Wextra", "-Werror", "-pedantic",
        "-I", str(ROOT / "lib" / "device_config"), "-I", str(json_headers[0].parent),
        "-I", str(ROOT / "lib" / "device_info"),
        str(ROOT / "lib" / "device_config" / "device_config.cpp"),
    ]
    for name, extra in [("config_tests", []), ("device_info_tests", [
            str(ROOT / "lib" / "device_info" / "device_info.cpp")])]:
        binary = output / (name + (".exe" if os.name == "nt" else ""))
        subprocess.run(common + extra + [str(ROOT / "tests" / (name + ".cpp")),
                                        "-o", str(binary)], check=True)
        subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    try:
        run_cpp_tests()
    except (RuntimeError, subprocess.CalledProcessError) as error:
        print(f"TEST ERROR: {error}", file=sys.stderr)
        sys.exit(1)
    suite = unittest.defaultTestLoader.loadTestsFromTestCase(PartitionTests)
    suite.addTests(unittest.defaultTestLoader.discover(str(ROOT / "tests"), pattern="test_*.py"))
    result = unittest.TextTestRunner(verbosity=2).run(suite)
    sys.exit(0 if result.wasSuccessful() else 1)
