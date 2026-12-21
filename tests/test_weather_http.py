#!/usr/bin/env python3
"""Run the weather transport regression against the installed ArduinoJson library."""

from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]
JSON_HEADERS = ROOT / ".pio/libdeps/app-weather/ArduinoJson/src"


class TestWeatherHttp(unittest.TestCase):
    def test_forecast_search_and_http_error_handling(self):
        compiler = shutil.which("c++")
        if not compiler or not JSON_HEADERS.is_dir():
            self.skipTest("C++ compiler and app-weather PlatformIO dependencies are required")
        with tempfile.TemporaryDirectory(prefix="cardputer-weather-test-") as directory:
            binary = Path(directory) / "weather-http-test"
            subprocess.run(
                [
                    compiler,
                    "-std=c++11",
                    "-Itests/fakes/weather_http",
                    "-Iapps/weather/src",
                    f"-I{JSON_HEADERS}",
                    "tests/test_weather_http.cpp",
                    "apps/weather/src/WeatherParser.cpp",
                    "apps/weather/src/WeatherModel.cpp",
                    "-o",
                    str(binary),
                ],
                cwd=ROOT,
                check=True,
            )
            subprocess.run([str(binary)], cwd=ROOT, check=True)


if __name__ == "__main__":
    unittest.main()
