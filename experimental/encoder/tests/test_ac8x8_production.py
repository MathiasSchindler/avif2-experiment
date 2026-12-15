#!/usr/bin/env python3

import hashlib
import os
import shutil
import subprocess
import sys
import unittest
from pathlib import Path


ENCODER = Path(__file__).resolve().parents[1]
ROOT = ENCODER.parents[1]
sys.path.insert(0, str(ENCODER / "tools"))

from blocky_m1_diagnostic import crop_planar_source
from blockiness_m0 import split_planes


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

    @staticmethod
    def center_crop(image: str, height: int) -> bytes:
        full = (ROOT / "images/prepared/le896" / image /
                f"source-896x{height}-gray8.i400").read_bytes()
        top = (height - 128) // 2
        return b"".join(full[y * 896 + 384:y * 896 + 512] for y in range(top, top + 128))

    def encode(self, name: str, source: bytes, width: int, height: int,
               qindex: int | None, search: str | None, *, fmt: str = "i400",
               replay: bool = False) -> tuple[bytes, bytes, str]:
        raw = self.work / f"{name}.{fmt}"
        obu = self.work / f"{name}.obu"
        avm = self.work / f"{name}.avm.{fmt}"
        project = self.work / f"{name}.project.{fmt}"
        raw.write_bytes(source)
        command = [str(self.encoder), str(raw), "--width", str(width),
                   "--height", str(height), "--output", str(obu)]
        if qindex is not None:
            command.extend(["--qindex", str(qindex)])
        if search is not None:
            command.extend(["--search", search])
        completed = subprocess.run(
            command, check=True, text=True, capture_output=True, timeout=30)
        subprocess.run([
            self.avmdec, "--codec=av2", "--rawvideo", "--limit=1",
            "--output-bit-depth=8", "-o", avm, obu,
        ], check=True, capture_output=True, timeout=30)
        subprocess.run([self.project, obu, "-o", project],
                       check=True, capture_output=True, timeout=30)
        stream = obu.read_bytes()
        decoded = avm.read_bytes()
        self.assertEqual(len(decoded), len(source))
        self.assertEqual(decoded, project.read_bytes())
        inputs = split_planes(source, fmt, width, height)
        outputs = split_planes(decoded, fmt, width, height)
        for plane, src, rec in zip("yuv"[:len(inputs)], inputs, outputs, strict=True):
            error = sum((a - b) ** 2 for a, b in zip(src, rec, strict=True))
            self.assertRegex(completed.stderr, rf"\bsse_{plane}={error}\b")
        if replay:
            repeat = self.work / f"{name}.core.obu"
            local = self.work / f"{name}.local.{fmt}"
            subprocess.run([ENCODER / "build/ac8x8-color-gate-driver", raw,
                            str(width), str(height), str(100 if qindex is None else qindex),
                            repeat, local, fmt], check=True, capture_output=True, timeout=30)
            self.assertEqual(repeat.read_bytes(), stream)
            self.assertEqual(local.read_bytes(), decoded)
        return stream, decoded, completed.stderr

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
        default = self.encode("default", source, 64, 64, 100, None)[0]
        self.assertEqual(rd, default)
        self.assertNotEqual(rd, bounded)
        self.assertNotEqual(off, default)

    def test_trellis_joint_edits_and_eob_on_partial_superblock(self) -> None:
        source = bytes(40 + 7 * (((3 * x - 2 * y) // 2) % 24)
                       for y in range(17) for x in range(65))
        stream, decoded, metrics = self.encode("trellis", source, 65, 17, 91, "rd", replay=True)
        for tool in ("blocks", "joint", "eob"):
            self.assertRegex(metrics, rf"tree_trellis_{tool}=[1-9]")
        self.assertLess(len(stream), 190)
        self.assertLess(sum((a - b) ** 2 for a, b in zip(source, decoded)), 637073)

    def test_rejected_trellis_retains_original_adaptive_stream(self) -> None:
        source = self.center_crop("chinnathurai-church", 896)
        stream, _, metrics = self.encode("trellis-off", source, 128, 128, 80, "rd")
        self.assertRegex(metrics, r"tree_trellis_trials=[1-9]")
        self.assertIn("tree_trellis_blocks=0", metrics)
        self.assertIn("tree_trials64=72 ", metrics)
        self.assertIn("tree_changed64=0 ", metrics)
        self.assertEqual(hashlib.sha256(stream).hexdigest(),
                         "c1ae0feff7fe0744a23792e03ae9285f7a0ec813636b33dde917082ac8945ee6")

    def test_upper_tree_improves_rejected_trellis_crop_at_equal_bytes(self) -> None:
        source = self.center_crop("chinnathurai-church", 896)
        stream, decoded, stats = self.encode("upper", source, 128, 128, 100, "rd", replay=True)
        self.assertIn("tree_trellis_blocks=0 ", stats)
        self.assertRegex(stats, r"tree_changed64=[1-9]")
        self.assertLessEqual(len(stream), 887)
        self.assertLess(sum((a - b) ** 2 for a, b in zip(source, decoded)), 7100067)

    def test_both_half_root_orientations(self) -> None:
        for w, h, q, budget, ceiling in ((64, 32, 40, 273, 1277001), (32, 64, 60, 257, 600935)):
            with self.subTest(width=w, height=h):
                source = bytes(60 + 18 * ((a if (b if a < 48 else a) // 8 % 2 else b) % 8)
                               for y in range(h) for x in range(w)
                               for a, b in [(x, y) if w == 64 else (y, x)])
                stream, decoded, stats = self.encode("half", source, w, h, q, "rd", replay=True)
                self.assertIn("tree_roots64=0 ", stats)
                self.assertIn("tree_halves64=1 ", stats)
                self.assertIn("tree_trials64=3 ", stats)
                self.assertIn("tree_changed64=1 ", stats)
                self.assertLess(len(stream), budget)
                self.assertLess(sum((a - b) ** 2 for a, b in zip(source, decoded)), ceiling)

    def test_large_color_vertical_roots_and_partial_halves(self) -> None:
        directory = ROOT / "images/prepared/le896/chinnathurai-church"
        for fmt, budget, ceiling in (("i420", 866, 4093811), ("i444", 939, 4289187)):
            with self.subTest(fmt=fmt):
                full = (directory / f"source-896x896-yuv{fmt[1:]}p8.{fmt}").read_bytes()
                source = crop_planar_source(full, fmt, 896, 896, 368, 400, 160, 96)
                stream, decoded, stats = self.encode(
                    "color-upper", source, 160, 96, 100, "rd", fmt=fmt, replay=True)
                self.assertIn("tree_roots64=2 ", stats)
                self.assertIn("tree_halves64=2 ", stats)
                self.assertIn("tree_trials64=42 ", stats)
                for field in ("vertical64", "changed64", "changed32", "uneven"):
                    self.assertRegex(stats, rf"tree_{field}=[1-9]")
                self.assertLess(len(stream), budget)
                self.assertLess(sum((a - b) ** 2 for a, b in zip(source[:160*96], decoded)), ceiling)

    def test_chroma_dc_fallback_rounding(self) -> None:
        for width, height in ((192, 128), (128, 128), (113, 83), (96, 96), (65, 17)):
            with self.subTest(fmt="i444", width=width, height=height):
                y = bytes(40 + 7 * (((3 * x - 2 * row) // 2 + 6) % 24)
                          for row in range(height) for x in range(width))
                source = y + bytes([47]) * len(y) + bytes([208]) * len(y)
                _, decoded, _ = self.encode(
                    "dc16", source, width, height, 60, "rd", fmt="i444", replay=True)
                self.assertEqual(decoded[len(y):], source[len(y):])

        y = bytes(40 + 7 * ((x + 2 * row + 3) % 24)
                  for row in range(83) for x in range(113))
        u = bytes(40 + 7 * (x % 24) for x in range(57)) * 42
        v = bytes(255 - value for value in u)
        for search in ("off", "rd"):
            with self.subTest(fmt="i420", search=search):
                _, decoded, _ = self.encode(
                    "dc-rect", y + u + v, 113, 83, 210, search, fmt="i420", replay=search == "rd")
                actual_v = decoded[-len(v):]
                self.assertEqual(actual_v[32 * 57 + 56::57], bytes([149] * 8 + [180] * 2))

    def test_smooth_uses_coded_edge_on_cropped_last_row(self) -> None:
        directory = ROOT / "images/prepared/le896/pastel-chalks"
        for fmt, suffix in (("i400", "gray8"), ("i420", "yuv420p8")):
            with self.subTest(fmt=fmt):
                source = (directory / f"source-896x598-{suffix}.{fmt}").read_bytes()
                _, _, stats = self.encode("smooth-bottom", source, 896, 598, 100, "intra", fmt=fmt)
                self.assertRegex(stats, r"(?:luma|intra)_mode=5\b")

    def test_partial_i420_qdelta_uses_8x8_chroma(self) -> None:
        for width, height in ((9, 9), (9, 15), (15, 15)):
            with self.subTest(width=width, height=height):
                u = bytes((x * 17 + row * 9 + 21) % 256
                          for row in range((height + 1) // 2) for x in range((width + 1) // 2))
                source = bytes([128]) * (width * height) + u + bytes(255 - value for value in u)
                _, _, stats = self.encode(
                    "partial-delta", source, width, height, 210, "plane-qdelta", fmt="i420")
                self.assertRegex(stats, r"qdelta_u=-?[1-9]")

    def test_large_tree_competes_with_the_seam_shortlist(self) -> None:
        for fmt, side, budget, ceiling in (("i420", 48, 256, 253474),
                                           ("i444", 96, 256, 285272)):
            with self.subTest(fmt=fmt):
                y = bytes(60 + 18 * ((x if (row if x < 48 else x) // 8 % 2 else row) % 8)
                          for row in range(96) for x in range(96))
                stream, decoded, stats = self.encode(
                    "tree32", y + bytes([128]) * (2 * side * side), 96, 96, 140, "rd",
                    fmt=fmt, replay=True)
                # Nine parents in the original pass, seven in the upper-tree alternative.
                self.assertIn("tree_parents32=16 ", stats)
                self.assertIn("tree_trials32=64 ", stats)
                self.assertRegex(stats, r"tree_changed32=[1-9]")
                self.assertRegex(stats, r"tree_three32=[1-9]")
                self.assertLess(len(stream), budget)
                self.assertLess(sum((a - b) ** 2 for a, b in zip(y, decoded)), ceiling)

    def test_color_trellis_rebuilds_cfl_and_improves_each_plane(self) -> None:
        directory = ROOT / "images/prepared/le1440/baya-weaver"
        for fmt, budget, ceilings in (
            ("i420", 1921, (5119596, 93991, 23130)),
            ("i444", 2089, (5149330, 756335, 102269)),
        ):
            with self.subTest(fmt=fmt):
                image = (directory / f"source-1440x960-yuv{fmt[1:]}p8.{fmt}").read_bytes()
                source = crop_planar_source(image, fmt, 1440, 960, 620, 400, 192, 128)
                stream, decoded, stats = self.encode(
                    "trellis-color", source, 192, 128, 100, "rd", fmt=fmt, replay=True)
                for field in ("cfl_blocks", "tree_trellis_joint", "tree_trellis_eob", "tree_trellis_uv"):
                    self.assertRegex(stats, rf"{field}=[1-9]")
                self.assertLess(len(stream), budget)
                for src, rec, ceiling in zip(split_planes(source, fmt, 192, 128),
                                             split_planes(decoded, fmt, 192, 128),
                                             ceilings, strict=True):
                    self.assertLess(sum((a - b) ** 2 for a, b in zip(src, rec)), ceiling)

    def test_color_trellis_odd_edges_keep_chroma(self) -> None:
        y = bytes(40 + 7 * (((3 * i - 2 * j) // 2) % 24)
                  for j in range(83) for i in range(113))
        for fmt, w, h, budget, u_error, v_error in (
            ("i420", 57, 42, 1833, 5296284, 5296716),
            ("i444", 113, 83, 1597, 21863161, 21860071),
        ):
            with self.subTest(fmt=fmt):
                u = bytes(40 + 7 * ((7 * i + 3 * j + i * j // 50) % 24)
                          for j in range(h) for i in range(w))
                source = y + u + bytes(255 - value for value in u)
                stream, decoded, stats = self.encode(
                    "trellis-odd", source, 113, 83, 60, "rd", fmt=fmt, replay=True)
                self.assertRegex(stats, r"tree_trellis_joint=[1-9]")
                self.assertIn("tree_trellis_uv=0", stats)
                self.assertLess(len(stream), budget)
                errors = [sum((a - b) ** 2 for a, b in zip(src, rec))
                          for src, rec in zip(split_planes(source, fmt, 113, 83),
                                              split_planes(decoded, fmt, 113, 83), strict=True)]
                self.assertLess(errors[0], 5496672)
                self.assertEqual(errors[1:], [u_error, v_error])

    def test_recursive_search_beats_adst_on_prepared_crop(self) -> None:
        source = self.center_crop("chinnathurai-church", 896)
        stream, decoded, metrics = self.encode("tree", source, 128, 128, 80, "rd")
        self.assertIn("tree_selected=1", metrics)
        self.assertLess(len(stream), 1159)
        self.assertLess(sum((a - b) ** 2 for a, b in zip(source, decoded)), 7317983)

    def test_adst_retained_on_prepared_crop(self) -> None:
        source = self.center_crop("hong-kong-harbour-night", 424)
        stream, decoded, metrics = self.encode("adst", source, 128, 128, 80, "rd")
        self.assertRegex(metrics, r"adst_blocks=[1-9]")
        self.assertLessEqual(len(stream), 1576)
        self.assertLessEqual(sum((a - b) ** 2 for a, b in zip(source, decoded)), 6425340)

    def test_outward_mrl_beats_previous_adst_on_prepared_crop(self) -> None:
        source = self.center_crop("finland-warbirds", 504)
        stream, decoded, metrics = self.encode("mrl", source, 128, 128, 80, "rd")
        self.assertRegex(metrics, r"tree_outward=[1-9]")
        for line in (1, 2, 3):
            self.assertRegex(metrics, rf"tree_mrl{line}=[1-9]")
        self.assertLess(len(stream), 849)
        self.assertLess(sum((a - b) ** 2 for a, b in zip(source, decoded)), 1475035)

    def test_extended_references_on_odd_superblock_edges(self) -> None:
        source = bytes(40 + 7 * ((x + 2 * y) % 24)
                       for y in range(83) for x in range(113))
        _, _, metrics = self.encode("odd", source, 113, 83, 60, "rd", replay=True)
        self.assertRegex(metrics, r"tree_outward=[1-9]")
        self.assertRegex(metrics, r"tree_mrl[123]=[1-9]")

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
        stream, decoded, metrics = self.encode("large-tx", source, 96, 96, 85, "rd", replay=True)
        self.assertRegex(metrics, r"tree_tx_ac16=[1-9]")
        self.assertLess(len(stream), 206)
        self.assertLess(sum((a - b) ** 2 for a, b in zip(source, decoded)), 5024)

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
                stream, decoded, metrics = self.encode(tool, bytes(source), 96, 96, q, "rd", replay=True)
                self.assertRegex(metrics, rf"tree_tx_{tool}=[1-9]")
                self.assertLess(len(stream), budget)
                self.assertLess(sum((a - b) ** 2 for a, b in zip(source, decoded)), ceiling)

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
                planes = (y, u, bytes(255 - sample for sample in u))
                stream, decoded, metrics = self.encode(
                    "joint", b"".join(planes), w, 128, 60, None, fmt=fmt, replay=True)
                if fmt == "i420":
                    self.assertRegex(metrics, r"tree_trellis_trials=[1-9]")
                    self.assertIn("tree_trellis_blocks=0", metrics)
                    self.assertIn("tree_trellis_uv=0", metrics)
                    self.assertEqual(hashlib.sha256(stream).hexdigest(),
                                     "f5e3612ae0f22386b35f40d2cfaa225f133cc5c77ec24e89098170168e082cf9")
                for tool in ("blended", "uv_directional", "uv_paeth"):
                    self.assertRegex(metrics, rf"tree_{tool}=[1-9]")
                self.assertLess(len(stream), budget)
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
                source = y + u + bytes(255 - sample for sample in u)
                _, _, metrics = self.encode(
                    "correlated", source, 128, 128, None, None, fmt=fmt, replay=True)
                self.assertRegex(metrics, r"cfl_blocks=[1-9]")

    def test_multisuperblock_color_parity(self) -> None:
        width = 72
        height = 64
        y = self.pixels(width, height, "lines")
        for format_name, chroma_size in (("i420", width * height // 4),
                                         ("i444", width * height)):
            with self.subTest(format=format_name):
                source = y + bytes([96]) * chroma_size + bytes([160]) * chroma_size
                self.encode("color", source, width, height, 100, "bounded", fmt=format_name)

    def test_chroma_bounded_search_is_production_reachable(self) -> None:
        _, _, metrics = self.encode(
            "staged-8x8", bytes([128]) * (8 * 8 * 3), 8, 8, None, "bounded", fmt="i444")
        self.assertIn("sse_u=", metrics)


if __name__ == "__main__":
    unittest.main()
