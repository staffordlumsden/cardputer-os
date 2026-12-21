#!/usr/bin/env python3
"""Static contracts for Radar display sizing and partial animation redraws."""

from pathlib import Path
import unittest


REPO_ROOT = Path(__file__).resolve().parents[1]


class TestRadarContract(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.source = (REPO_ROOT / "apps/radar/src/main.cpp").read_text(
            encoding="utf-8"
        )

    def test_internal_text_never_drops_below_console_scale(self):
        self.assertIn("constexpr float kInternalTextScale = 2.5f", self.source)
        internal = self.source.split("void drawInternal()", 1)[1].split(
            "void drawHeader", 1
        )[0]
        self.assertIn("d.setTextSize(kInternalTextScale)", internal)
        self.assertNotIn("d.setTextSize(1)", internal)
        self.assertNotIn("d.setTextSize(2)", internal)

    def test_fast_path_only_redraws_bounded_radar_plot(self):
        self.assertIn("constexpr int kRadarPlotWidth = 165", self.source)
        self.assertIn("constexpr int kRadarPlotHeight = 165", self.source)
        animation = self.source.split("void radarAnimationRenderer", 1)[1].split(
            "void renderNow", 1
        )[0]
        self.assertIn("drawRadarPlot(d, *target, true)", animation)
        self.assertNotIn("drawInternal", animation)
        self.assertNotIn("drawRadarExternal", animation)
        self.assertNotIn("fillScreen", animation)

    def test_animation_loop_does_not_call_full_renderer(self):
        loop = self.source.split("void loop()", 1)[1]
        animation_branch = loop.split("kRenderIntervalMs", 1)[1]
        self.assertIn("renderRadarAnimation()", animation_branch)
        self.assertNotIn("renderNow()", animation_branch)


if __name__ == "__main__":
    unittest.main(verbosity=2)
