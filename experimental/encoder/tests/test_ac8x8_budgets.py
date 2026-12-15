#!/usr/bin/env python3

import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path


ENCODER = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ENCODER / "tools"))

from ac8x8_hardbudget_model import build_driver


class Ac8x8BudgetTests(unittest.TestCase):
    def test_equal_size_qtrial(self) -> None:
        report = json.loads((ENCODER / "metrics/ac8x8-equalsize-qtrial.json").read_text())
        self.assertEqual(report["schema"], "av2-ac8x8-equalsize-qtrial-v1")
        policy = report["policy"]
        self.assertEqual(policy["maximum_ac_trials"], 16)
        self.assertIn("lower quality", policy["quality_semantics"])
        self.assertEqual(policy["fallback"], "locked DC-only stream at the requested qindex")
        summary = report["summary"]
        self.assertEqual(summary["case_count"], 30)
        self.assertEqual(summary["ac_subset_cases"], 9)
        self.assertTrue(summary["all_cases_at_or_below_budget"])
        self.assertTrue(summary["all_selected_validator_exact"])
        self.assertTrue(summary["all_selected_deterministic"])
        self.assertEqual(summary["prepared_sse_regressions"], 0)
        self.assertGreater(summary["validator_rejected_trial_count"], 0)
        for case in report["cases"]:
            qindices = [trial["qindex"] for trial in case["trials"]]
            self.assertEqual(qindices, sorted(set(qindices)))
            self.assertGreaterEqual(qindices[0], case["requested_qindex"])
            self.assertEqual(qindices[-1], 255)
            self.assertLessEqual(len(qindices), policy["maximum_ac_trials"])
            self.assertLessEqual(
                case["selection"]["obu_bytes"], case["byte_budget"])
            self.assertTrue(case["fallback"]["locked_baseline_exact"])

        self.assertTrue(summary["byte_gate_pass"])
        self.assertTrue(summary["prepared_gate_pass"])
        self.assertFalse(summary["gain_gate_pass"])
        self.assertFalse(summary["minimum_wins_pass"])
        self.assertFalse(summary["success"])

    def test_hardbudget_frontier(self) -> None:
        report = json.loads((ENCODER / "metrics/ac8x8-hardbudget.json").read_text())
        summary = report["summary"]
        self.assertEqual(report["schema"], "av2-ac8x8-hardbudget-model-v1")
        self.assertEqual(summary["baseline_bytes"], 786)
        self.assertEqual(summary["candidate_bytes"], 786)
        self.assertEqual(summary["maximum_reachable_wins_at_8_percent_gain"], 7)
        self.assertEqual(summary["minimum_aggregate_bytes_for_reachable_frontier"], 1048)
        self.assertEqual(summary["cases_without_any_winning_candidate"],
                         ["target-horizontal-lines-2-i400-q180",
                          "target-vertical-lines-2-i400-q180"])
        self.assertEqual(summary["status"], "blocked")

    def test_hosted_driver_is_deterministic(self) -> None:
        driver = build_driver()
        with tempfile.TemporaryDirectory(dir=ENCODER / "build") as tmp:
            raw = Path(tmp) / "checker.i400"
            raw.write_bytes(bytes(32 if (x + y) & 1 else 224
                                  for y in range(8) for x in range(8)))
            command = [driver, raw, "8", "8", "100"]
            first = subprocess.check_output(command, text=True, timeout=30)
            second = subprocess.check_output(command, text=True, timeout=30)
        self.assertEqual(first, second)
        states = [json.loads(line) for line in first.splitlines()]
        self.assertGreaterEqual(len(states), 2)
        self.assertLess(states[-1]["sse"], states[0]["sse"])


if __name__ == "__main__":
    unittest.main()
