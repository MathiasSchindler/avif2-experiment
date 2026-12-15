#!/usr/bin/env python3

import json
import sys
import unittest
from pathlib import Path


ENCODER = Path(__file__).resolve().parents[1]
METRICS = ENCODER / "metrics"
sys.path.insert(0, str(ENCODER / "tools"))

from ac8x8_color_gate import FORMATS, SPECS, fixture_cases


class QualityReportTests(unittest.TestCase):
    def test_frozen_baseline_is_complete_and_validator_exact(self) -> None:
        baseline = json.loads((METRICS / "encoder-quality-baseline.json").read_text())
        self.assertEqual(baseline["schema"], "av2-encoder-quality-baseline-v1")
        self.assertEqual(baseline["configuration"]["qindices"], [60, 100, 180])
        self.assertEqual(
            baseline["counts"],
            {
                "prepared_sources": 4,
                "full_format_images": 12,
                "targeted_format_images": 18,
                "full_cases": 36,
                "targeted_cases": 54,
                "total_cases": 90,
            },
        )
        self.assertTrue(baseline["summary"]["all_deterministic"])
        self.assertTrue(baseline["summary"]["all_validator_exact"])
        self.assertEqual(len(baseline["cases"]), baseline["counts"]["total_cases"])
        self.assertEqual(len({case["id"] for case in baseline["cases"]}), 90)
        self.assertEqual(
            {case["pixel_format"] for case in baseline["cases"]},
            {"i400", "i420", "i444"},
        )
        for case in baseline["cases"]:
            self.assertTrue(case["deterministic_rerun"])
            self.assertTrue(case["avm_project_exact"])
            self.assertGreater(case["obu_bytes"], 0)
            self.assertEqual(len(case["obu_sha256"]), 64)
            self.assertEqual(len(case["decoded_sha256"]), 64)
            self.assertGreater(case["workspace_bytes"], 0)
            self.assertEqual(
                [plane["plane"] for plane in case["planes"]],
                ["y"] if case["pixel_format"] == "i400" else ["y", "u", "v"],
            )

    def test_fixture_matrix_is_deterministic_and_focused(self) -> None:
        first, corpus = fixture_cases()
        second, _ = fixture_cases()
        self.assertEqual([item["source_sha256"] for item in first],
                         [item["source_sha256"] for item in second])
        self.assertEqual(len(first), len(FORMATS) * len(SPECS))
        self.assertEqual({item["pixel_format"] for item in first}, set(FORMATS))
        self.assertEqual({(item["width"], item["height"]) for item in first},
                         {(9, 15), (16, 16), (64, 64), (72, 64)})
        self.assertEqual({item["qindex"] for item in first}, {60, 100, 180})
        self.assertEqual(
            {item["chroma"] for item in first if item["pixel_format"] != "i400"},
            {"neutral", "non-neutral"})
        self.assertEqual(len(corpus["prepared_lock_sha256"]), 64)
        self.assertEqual(len(corpus["prepared_plane_sha256"]), 64)

    def read_gate(self, name: str) -> dict:
        report = json.loads((METRICS / f"{name}-gate.json").read_text())
        self.assertEqual(report["schema"], f"av2-encoder-{name}-gate-v1")
        self.assertEqual(report["status"], "pass")
        self.assertTrue(report["gates"]["local_avm_project_exact"])
        self.assertFalse([key for key, passed in report["gates"].items() if not passed])
        return report

    def test_ac8x8_color(self) -> None:
        report = self.read_gate("ac8x8-color")
        self.assertEqual(report["configuration"]["case_count"], 12)
        self.assertTrue({"legacy_hashes", "error_capacity_atomic", "uv_unchanged",
                         "cli_reachability_all_formats", "api_reachability_all_formats"}
                        <= report["gates"].keys())
        self.assertEqual(report["summary"]["bounded_successes"], 12)
        self.assertEqual(report["summary"]["bounded_failures"], 0)
        self.assertEqual(report["api_surface"], {"i400": True, "i420": True, "i444": True})
        for item in report["cases"]:
            self.assertTrue(item["default_off_legacy_exact"])
            self.assertEqual(len(item["source_sha256"]), 64)

    def test_chroma_ac(self) -> None:
        report = self.read_gate("chroma-ac")
        self.assertEqual(report["summary"]["bounded_successes"], 12)
        self.assertGreaterEqual(report["summary"]["chroma_wins"], 4)
        self.assertGreater(report["summary"]["chroma_sse_gain"], 0)
        self.assertEqual(report["configuration"]["transform_sizes"],
                         ["4x4", "4x8", "8x4", "8x8", "8x16", "16x8", "16x16"])

    def test_full_directional(self) -> None:
        summary = self.read_gate("full-directional")["summary"]
        self.assertEqual(summary["successful_cases"], 28)
        self.assertGreaterEqual(summary["strict_wins"], 8)
        self.assertGreaterEqual(summary["prepared_wins"], 4)
        self.assertGreater(summary["total_sse_gain"], 0)


if __name__ == "__main__":
    unittest.main()
