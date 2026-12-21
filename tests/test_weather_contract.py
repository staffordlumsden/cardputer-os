#!/usr/bin/env python3
"""Static contract tests for the Cardputer ADV Weather app."""

from pathlib import Path
import unittest


REPO_ROOT = Path(__file__).resolve().parents[1]


class TestWeatherContract(unittest.TestCase):
    def test_weather_is_standalone_sd_app(self):
        manifest = (REPO_ROOT / "apps/weather/manifest.json").read_text(encoding="utf-8")
        platformio = (REPO_ROOT / "platformio.ini").read_text(encoding="utf-8")
        main = (REPO_ROOT / "apps/weather/src/main.cpp").read_text(encoding="utf-8")
        self.assertIn('"id": "weather"', manifest)
        self.assertIn("[env:app-weather]", platformio)
        self.assertIn("AppLifecycle::commitCooperativeRecovery()", main)
        self.assertNotIn("FileServerManager", main)

    def test_weather_uses_bounded_https_and_keyboard_search(self):
        client = (REPO_ROOT / "apps/weather/src/WeatherClient.cpp").read_text(
            encoding="utf-8"
        )
        main = (REPO_ROOT / "apps/weather/src/main.cpp").read_text(encoding="utf-8")
        self.assertIn("client.setInsecure()", client)
        self.assertIn('http.addHeader("User-Agent", "ADV-Console-Weather/0.1.2")', client)
        self.assertIn("kMaxResponse", client)
        model = (REPO_ROOT / "apps/weather/src/WeatherModel.cpp").read_text(encoding="utf-8")
        self.assertIn("api.met.no/weatherapi/locationforecast", model)
        self.assertIn("nominatim.openstreetmap.org", model)
        self.assertIn("handleSearchKey", main)
        self.assertIn("gSearchQuery", main)

    def test_weather_uses_orange_phosphor_vector_icons(self):
        main = (REPO_ROOT / "apps/weather/src/main.cpp").read_text(encoding="utf-8")
        self.assertIn("namespace ext_colour", main)
        self.assertIn("drawSun", main)
        self.assertIn("drawCloud", main)
        self.assertIn("drawWeatherIcon", main)
        self.assertIn("drawMoon", main)
        self.assertIn("ext_colour::Peak", main)
        self.assertNotIn("rgb565_tft", main)

    def test_weather_has_no_prefilled_personal_locations(self):
        model = (REPO_ROOT / "apps/weather/src/WeatherModel.cpp").read_text(
            encoding="utf-8"
        )
        self.assertNotIn('"Rockdale 2216"', model)
        self.assertNotIn('"Camperdown 2050"', model)
        self.assertNotIn('"Tauranga"', model)
        self.assertNotIn("defaultPlace(", model.split("bool addDefaultPlaces")[1])


if __name__ == "__main__":
    unittest.main(verbosity=2)
