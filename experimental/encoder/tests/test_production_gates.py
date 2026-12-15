import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path


ENCODER = Path(__file__).resolve().parents[1]


@unittest.skipIf(os.environ.get("ENCODER_TEST_UNIT_ONLY") == "1",
                 "live gates require both validators")
class ProductionGateTests(unittest.TestCase):
    def run_gate(self, tool: str) -> dict:
        with tempfile.TemporaryDirectory(dir=ENCODER / "build", prefix=tool) as tmp:
            output = Path(tmp) / "report.json"
            completed = subprocess.run([
                sys.executable, ENCODER / "tools" / f"{tool}.py",
                "--output", output, "--work-dir", Path(tmp) / "work",
            ], capture_output=True, text=True, timeout=180)
            self.assertEqual(completed.returncode, 0, completed.stderr)
            return json.loads(output.read_text())

    def test_smooth_paeth_production(self) -> None:
        data = self.run_gate("smooth_paeth_production")
        self.assertEqual(data["cases"], 224)
        self.assertTrue(data["gate"]["passed"])
        self.assertGreater(data["incremental_wins"], 0)

    def test_smooth_paeth_full_dimension(self) -> None:
        data = self.run_gate("smooth_paeth_full_gate")
        self.assertEqual(data["configuration"]["dimensions"], [1440, 1440])
        self.assertEqual(data["summary"]["successful_cases"], 4)
        self.assertTrue(all(data["gates"].values()))
        self.assertGreater(data["summary"]["strict_wins"], 0)

    def test_plane_qdelta(self) -> None:
        data = self.run_gate("plane_qdelta_gate")
        self.assertEqual(data["summary"]["successful_cases"], 5)
        self.assertTrue(all(data["gates"].values()))
        self.assertEqual(data["summary"]["strict_wins"], 4)


if __name__ == "__main__":
    unittest.main()
