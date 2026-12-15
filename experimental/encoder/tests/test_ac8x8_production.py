#!/usr/bin/env python3

import hashlib
import os
import re
import shutil
import subprocess
import unittest
from pathlib import Path


ENCODER = Path(__file__).resolve().parents[1]
ROOT = ENCODER.parents[1]


class Ac8x8ProductionTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.encoder = ENCODER / "build/av2-encoder-experiment"
        cls.avmdec = Path(os.environ.get("AVMDEC", ROOT / "build/reference/avm-current/avmdec"))
        cls.project = Path(os.environ.get(
            "PROJECT_DECODER", ROOT / "build/host-cmake/av2heif-decoder"))
        if not all(path.is_file() for path in
                   (cls.encoder, cls.avmdec, cls.project)):
            raise unittest.SkipTest("production encoder validators unavailable")
        cls.work = ENCODER / "build/ac8x8-production-test"
        shutil.rmtree(cls.work, ignore_errors=True)
        cls.work.mkdir(parents=True)

    @classmethod
    def tearDownClass(cls) -> None:
        shutil.rmtree(cls.work, ignore_errors=True)

    @staticmethod
    def pixels(width: int, height: int, kind: str) -> bytes:
        values = []
        for y in range(height):
            for x in range(width):
                if kind == "checker":
                    value = 32 if (x + y) & 1 else 224
                elif kind == "diagonal":
                    value = 40 if x < y else 216
                elif kind == "lines":
                    value = 64 if (x // 2) & 1 else 192
                else:
                    value = (x * 37 + y * 73 + x * y * 3 + 19) & 255
                values.append(value)
        return bytes(values)

    def encode(self, name: str, source: bytes, width: int, height: int,
               qindex: int, search: str) -> tuple[bytes, bytes, str]:
        raw = self.work / f"{name}.i400"
        obu = self.work / f"{name}.obu"
        avm = self.work / f"{name}.avm.i400"
        project = self.work / f"{name}.project.i400"
        raw.write_bytes(source)
        command = [
            str(self.encoder), str(raw), "--width", str(width),
            "--height", str(height), "--qindex", str(qindex),
            "--search", search, "--output", str(obu),
        ]
        completed = subprocess.run(
            command, check=True, text=True, capture_output=True)
        subprocess.run([
            str(self.avmdec), "--codec=av2", "--rawvideo", "--limit=1",
            "--output-bit-depth=8", "-o", str(avm), str(obu),
        ], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        subprocess.run(
            [str(self.project), str(obu), "-o", str(project)],
            check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        decoded = avm.read_bytes()
        self.assertEqual(decoded, project.read_bytes())
        match = re.search(r"sse_y=(\d+)", completed.stderr)
        self.assertIsNotNone(match)
        self.assertEqual(
            int(match.group(1)),
            sum((a - b) ** 2 for a, b in zip(source, decoded)))
        return obu.read_bytes(), decoded, completed.stderr

    def test_complete_stream_parity_and_determinism(self) -> None:
        cases = (
            ("q0-checker", 8, 8, 50, "checker"),
            ("q1-diagonal", 8, 8, 100, "diagonal"),
            ("q2-detail", 8, 8, 150, "detail"),
            ("q3-lines", 8, 8, 210, "lines"),
            ("crop", 9, 15, 100, "detail"),
            ("multileaf", 16, 16, 100, "checker"),
            ("superblocks", 72, 64, 100, "lines"),
        )
        for name, width, height, qindex, kind in cases:
            with self.subTest(name=name):
                source = self.pixels(width, height, kind)
                first = self.encode(
                    name, source, width, height, qindex, "bounded")
                second = self.encode(
                    name + "-repeat", source, width, height, qindex,
                    "bounded")
                self.assertEqual(first, second)

    def test_default_is_rd_and_off_is_legacy_compatible(self) -> None:
        source = (ENCODER / "fixtures/blocky-m1-corpus-frontier/source.i400").read_bytes()
        bounded = self.encode(
            "bounded-explicit", source, 64, 64, 100, "bounded")[0]
        off = self.encode(
            "off-explicit", source, 64, 64, 100, "off")[0]
        rd = self.encode("rd-explicit", source, 64, 64, 100, "rd")[0]
        raw = self.work / "off-default.i400"
        obu = self.work / "off-default.obu"
        raw.write_bytes(source)
        subprocess.run([
            str(self.encoder), str(raw), "--width", "64", "--height", "64",
            "--qindex", "100", "--output", str(obu),
        ], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        self.assertEqual(rd, obu.read_bytes())
        self.assertNotEqual(rd, bounded)
        self.assertNotEqual(off, obu.read_bytes())

    def test_trellis_joint_edits_and_eob_on_partial_superblock(self) -> None:
        source = bytes(40 + 7 * (((3 * x - 2 * y) // 2) % 24)
                       for y in range(17) for x in range(65))
        stream, decoded, metrics = self.encode("trellis", source, 65, 17, 91, "rd")
        for tool in ("blocks", "joint", "eob"):
            self.assertRegex(metrics, rf"tree_trellis_{tool}=[1-9]")
        self.assertLess(len(stream), 190)
        self.assertLess(sum((a - b) ** 2 for a, b in zip(source, decoded)), 637073)
        repeat, local = self.work / "repeat.obu", self.work / "local.raw"
        subprocess.run([ENCODER / "build/ac8x8-color-gate-driver", self.work / "trellis.i400",
                        "65", "17", "91", repeat, local, "i400"],
                       check=True, capture_output=True, timeout=30)
        self.assertEqual(repeat.read_bytes(), stream)
        self.assertEqual(local.read_bytes(), decoded)

    def test_rejected_trellis_retains_original_adaptive_stream(self) -> None:
        full = (ROOT / "images/prepared/le896/chinnathurai-church/"
                "source-896x896-gray8.i400").read_bytes()
        source = b"".join(full[y * 896 + 384:y * 896 + 512] for y in range(384, 512))
        stream, _, metrics = self.encode("trellis-off", source, 128, 128, 100, "rd")
        self.assertRegex(metrics, r"tree_trellis_trials=[1-9]")
        self.assertIn("tree_trellis_blocks=0", metrics)
        self.assertEqual(hashlib.sha256(stream).hexdigest(),
                         "6fa778ad3174ebfd3c891cd234b45cdb7fe434d8eb46fc1c53842832cfc261cc")

    def test_recursive_search_beats_adst_on_prepared_crop(self) -> None:
        full = (ROOT / "images/prepared/le896/chinnathurai-church/"
                "source-896x896-gray8.i400").read_bytes()
        source = b"".join(full[y * 896 + 384:y * 896 + 512] for y in range(384, 512))
        stream, decoded, metrics = self.encode("tree", source, 128, 128, 80, "rd")
        self.assertIn("tree_selected=1", metrics)
        self.assertLess(len(stream), 1159)
        self.assertLess(sum((a - b) ** 2 for a, b in zip(source, decoded)), 7317983)

    def test_adst_retained_on_prepared_crop(self) -> None:
        full = (ROOT / "images/prepared/le896/hong-kong-harbour-night/"
                "source-896x424-gray8.i400").read_bytes()
        source = b"".join(full[y * 896 + 384:y * 896 + 512] for y in range(148, 276))
        stream, decoded, metrics = self.encode("adst", source, 128, 128, 80, "rd")
        self.assertRegex(metrics, r"adst_blocks=[1-9]")
        self.assertLessEqual(len(stream), 1576)
        self.assertLessEqual(sum((a - b) ** 2 for a, b in zip(source, decoded)), 6425340)

    def test_outward_mrl_beats_previous_adst_on_prepared_crop(self) -> None:
        full = (ROOT / "images/prepared/le896/finland-warbirds/"
                "source-896x504-gray8.i400").read_bytes()
        source = b"".join(full[y * 896 + 384:y * 896 + 512] for y in range(188, 316))
        stream, decoded, metrics = self.encode("mrl", source, 128, 128, 80, "rd")
        self.assertRegex(metrics, r"tree_outward=[1-9]")
        for line in (1, 2, 3):
            self.assertRegex(metrics, rf"tree_mrl{line}=[1-9]")
        self.assertLess(len(stream), 849)
        self.assertLess(sum((a - b) ** 2 for a, b in zip(source, decoded)), 1475035)

    def test_extended_references_on_odd_superblock_edges(self) -> None:
        source = bytes(40 + 7 * ((x + 2 * y) % 24)
                       for y in range(83) for x in range(113))
        stream, decoded, metrics = self.encode("odd", source, 113, 83, 60, "rd")
        self.assertRegex(metrics, r"tree_outward=[1-9]")
        self.assertRegex(metrics, r"tree_mrl[123]=[1-9]")
        repeat, local = self.work / "repeat.obu", self.work / "local.raw"
        subprocess.run([ENCODER / "build/ac8x8-color-gate-driver", self.work / "odd.i400",
                        "113", "83", "60", repeat, local, "i400"],
                       check=True, capture_output=True, timeout=30)
        self.assertEqual(repeat.read_bytes(), stream)
        self.assertEqual(local.read_bytes(), decoded)

    def test_hybrid_and_flipped_transforms_on_odd_rectangular_leaves(self) -> None:
        source = bytes(40 + 7 * ((3 * x - 2 * y) % 24)
                       for y in range(83) for x in range(113))
        stream, decoded, metrics = self.encode("mixed-tx", source, 113, 83, 60, "rd")
        for tool in ("hybrid", "flip", "rect"):
            self.assertRegex(metrics, rf"tree_tx_{tool}=[1-9]")
        self.assertLess(len(stream), 930)
        self.assertLess(sum((a - b) ** 2 for a, b in zip(source, decoded)), 7166806)

    def test_unsplit_16x16_ac_beats_four_dct_blocks(self) -> None:
        band = (112, 113, 114, 116, 118, 120, 123, 126, 130, 133, 136, 138, 140, 142, 143, 144)
        source = bytes(band[x % 16] if (x // 16 + y // 16) % 2 == 0 else 256 - band[x % 16]
                       for y in range(96) for x in range(96))
        stream, decoded, metrics = self.encode("large-tx", source, 96, 96, 85, "rd")
        self.assertRegex(metrics, r"tree_tx_ac16=[1-9]")
        self.assertLess(len(stream), 206)
        self.assertLess(sum((a - b) ** 2 for a, b in zip(source, decoded)), 5024)
        repeat, local = self.work / "repeat.obu", self.work / "local.raw"
        subprocess.run([ENCODER / "build/ac8x8-color-gate-driver", self.work / "large-tx.i400",
                        "96", "96", "85", repeat, local, "i400"],
                       check=True, capture_output=True, timeout=30)
        self.assertEqual(repeat.read_bytes(), stream)
        self.assertEqual(local.read_bytes(), decoded)

    def test_native_rectangles_and_wider_dct16_band(self) -> None:
        band = (106, 119, 137, 150, 150, 137, 119, 106)
        source = bytes(band[x % 8] if (x // 16 + y // 16) % 2 == 0 else 256 - band[x % 8]
                       for y in range(96) for x in range(96))
        for q, budget, ceiling, tools in ((60, 355, 144, ("8x16", "16x8")),
                                          (145, 155, 52224, ("wide16",))):
            with self.subTest(qindex=q):
                stream, decoded, metrics = self.encode("native", source, 96, 96, q, "rd")
                for tool in tools:
                    self.assertRegex(metrics, rf"tree_tx_{tool}=[1-9]")
                self.assertLess(len(stream), budget)
                self.assertLessEqual(sum((a - b) ** 2 for a, b in zip(source, decoded)), ceiling)

    def test_identity_and_paeth_axis_scans(self) -> None:
        for tool, q, budget, ceiling in (("vert", 50, 559, 1803704), ("horiz", 50, 512, 1822984),
                                         ("identity", 35, 582, 570395)):
            with self.subTest(tool=tool):
                source = bytearray()
                for y in range(96):
                    for x in range(96):
                        i, j = (y, x) if tool == "horiz" else (x, y)
                        if tool == "identity":
                            value = 75 if i % 8 == j % 8 == 0 else 0
                        else:
                            bx, by = i // 8, j // 8
                            amplitude = 18 * (1 + (bx * 7 + by * 3) % 4)
                            value = amplitude * (1 if (bx + by) % 2 else -1) if i % 8 == 1 else 0
                        source.append(128 + value)
                stream, decoded, metrics = self.encode(tool, bytes(source), 96, 96, q, "rd")
                self.assertRegex(metrics, rf"tree_tx_{tool}=[1-9]")
                self.assertLess(len(stream), budget)
                self.assertLess(sum((a - b) ** 2 for a, b in zip(source, decoded)), ceiling)
                repeat, local = self.work / "repeat.obu", self.work / "local.raw"
                subprocess.run([ENCODER / "build/ac8x8-color-gate-driver", self.work / f"{tool}.i400",
                                "96", "96", str(q), repeat, local, "i400"],
                               check=True, capture_output=True, timeout=30)
                self.assertEqual(repeat.read_bytes(), stream)
                self.assertEqual(local.read_bytes(), decoded)

    def test_angular_after_smooth_uses_neighbor_edge_filter(self) -> None:
        source = bytes(40 + 7 * (((4 * x - 2 * y) // 4) % 24)
                       for y in range(96) for x in range(96))
        stream, decoded, metrics = self.encode("angular", source, 96, 96, 100, "rd")
        self.assertRegex(metrics, r"tree_angular=[1-9]")
        self.assertRegex(metrics, r"rd_mode_smooth(?:_v|_h)?=[1-9]")
        self.assertLess(len(stream), 606)
        self.assertLess(sum((a - b) ** 2 for a, b in zip(source, decoded)), 3914952)

    def test_blended_lines_with_recursive_partitions_at_odd_edges(self) -> None:
        source = bytes(40 + 7 * (((3 * x - 2 * y) // 2) % 24)
                       for y in range(83) for x in range(113))
        stream, decoded, metrics = self.encode("blend", source, 113, 83, 60, "rd")
        self.assertIn("tree_selected=1", metrics)
        self.assertRegex(metrics, r"tree_blended=[1-9]")
        self.assertRegex(metrics, r"tree_tx_mixed=[1-9]")
        self.assertLess(len(stream), 1079)
        self.assertLess(sum((a - b) ** 2 for a, b in zip(source, decoded)), 5326117)

    def test_mixed_uv_implicit_transforms_and_blended_luma(self) -> None:
        for fmt, w, scale, budget, ceiling in (
                ("i420", 192, 2, 4108, (16559806, 13824873, 13818797)),
                ("i444", 128, 1, 2628, (12312528, 16800528, 16462998))):
            with self.subTest(fmt=fmt):
                y = bytes(40 + 7 * (((3 * i - 2 * j) // 2 if scale == 2 else i + 2 * j) % 24)
                          for j in range(128) for i in range(w))
                u = bytes(40 + 7 * ((7 * i + 3 * j + i * j // 50 if scale == 2 else i) % 24)
                          for j in range(128 // scale) for i in range(w // scale))
                source = self.work / f"joint.{fmt}"
                planes = (y, u, bytes(255 - sample for sample in u))
                source.write_bytes(b"".join(planes))
                obu, repeat = self.work / "joint.obu", self.work / "repeat.obu"
                local, avm = self.work / "local.raw", self.work / "avm.raw"
                project = self.work / f"project.{fmt}"
                cli = subprocess.run([self.encoder, source, "--width", str(w), "--height", "128",
                                      "--qindex", "60", "-o", obu],
                                     check=True, capture_output=True, text=True, timeout=30)
                for tool in ("blended", "uv_directional", "uv_paeth"):
                    self.assertRegex(cli.stderr, rf"tree_{tool}=[1-9]")
                for command in (
                    [ENCODER / "build/ac8x8-color-gate-driver", source, str(w), "128",
                     "60", repeat, local, fmt],
                    [self.avmdec, "--codec=av2", "--rawvideo", "--limit=1",
                     "--output-bit-depth=8", "-o", avm, obu],
                    [self.project, obu, "-o", project],
                ):
                    subprocess.run(command, capture_output=True, check=True, timeout=30)
                self.assertLess(obu.stat().st_size, budget)
                self.assertEqual(obu.read_bytes(), repeat.read_bytes())
                decoded = local.read_bytes()
                self.assertEqual(decoded, avm.read_bytes())
                self.assertEqual(decoded, project.read_bytes())
                self.assertEqual(len(decoded), source.stat().st_size)
                for plane, error in zip(planes, ceiling):
                    self.assertLess(sum((a - b) ** 2 for a, b in zip(plane, decoded)), error)
                    decoded = decoded[len(plane):]

    def test_cfl_opposite_signs_match_both_decoders(self) -> None:
        y = bytes(64 + (2 * x + 2 * row) % 128
                  for row in range(128) for x in range(128))
        for fmt, scale in (("i420", 2), ("i444", 1)):
            with self.subTest(fmt=fmt):
                u = bytes(sum(y[(row + dy) * 128 + x + dx]
                              for dy in range(scale) for dx in range(scale)) // scale**2
                          for row in range(0, 128, scale) for x in range(0, 128, scale))
                source = self.work / f"correlated.{fmt}"
                source.write_bytes(y + u + bytes(255 - sample for sample in u))
                obu = self.work / "correlated.obu"
                local = self.work / "local.raw"
                avm = self.work / "avm.raw"
                project = self.work / f"project.{fmt}"
                run = subprocess.run(
                    [self.encoder, source, "--width", "128", "--height", "128", "-o", obu],
                    capture_output=True, text=True, check=True, timeout=30)
                self.assertRegex(run.stderr, r"cfl_blocks=[1-9]")
                repeat = self.work / "repeat.obu"
                for command in (
                    [ENCODER / "build/ac8x8-color-gate-driver", source, "128", "128",
                     "100", repeat, local, fmt],
                    [self.avmdec, "--codec=av2", "--rawvideo", "--limit=1",
                     "--output-bit-depth=8", "-o", avm, obu],
                    [self.project, obu, "-o", project],
                ):
                    subprocess.run(command, capture_output=True, check=True, timeout=30)
                self.assertEqual(obu.read_bytes(), repeat.read_bytes())
                self.assertEqual(local.read_bytes(), avm.read_bytes())
                self.assertEqual(local.read_bytes(), project.read_bytes())

    def test_multisuperblock_color_parity(self) -> None:
        width = 72
        height = 64
        y = self.pixels(width, height, "lines")
        for format_name, chroma_size in (("i420", width * height // 4),
                                         ("i444", width * height)):
            with self.subTest(format=format_name):
                raw = self.work / f"color.{format_name}"
                obu = self.work / f"color-{format_name}.obu"
                avm = self.work / f"color-{format_name}.avm.{format_name}"
                project = self.work / f"color-{format_name}.project.{format_name}"
                raw.write_bytes(y + bytes([96]) * chroma_size +
                                bytes([160]) * chroma_size)
                subprocess.run([
                    str(self.encoder), str(raw), "--width", str(width),
                    "--height", str(height), "--qindex", "100",
                    "--search", "bounded", "--output", str(obu),
                ], check=True, stdout=subprocess.DEVNULL,
                   stderr=subprocess.DEVNULL)
                subprocess.run([
                    str(self.avmdec), "--codec=av2", "--rawvideo",
                    "--limit=1", "--output-bit-depth=8", "-o", str(avm),
                    str(obu),
                ], check=True, stdout=subprocess.DEVNULL,
                   stderr=subprocess.DEVNULL)
                subprocess.run(
                    [str(self.project), str(obu), "-o", str(project)],
                    check=True, stdout=subprocess.DEVNULL,
                    stderr=subprocess.DEVNULL)
                self.assertEqual(avm.read_bytes(), project.read_bytes())

    def test_chroma_bounded_search_is_production_reachable(self) -> None:
        source = self.work / "staged-8x8.i444"
        source.write_bytes(bytes([128]) * (8 * 8 * 3))
        completed = subprocess.run([
            str(self.encoder), str(source), "--width", "8", "--height", "8",
            "--search", "bounded", "--output", str(self.work / "staged.obu"),
        ], text=True, capture_output=True)
        self.assertEqual(completed.returncode, 0)
        self.assertTrue((self.work / "staged.obu").is_file())
        self.assertIn("sse_u=", completed.stderr)


if __name__ == "__main__":
    unittest.main()
