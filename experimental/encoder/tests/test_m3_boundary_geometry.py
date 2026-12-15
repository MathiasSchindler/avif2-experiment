import sys
from pathlib import Path
from unittest import TestCase

sys.path.insert(0, str(Path(__file__).parents[1] / "tools"))

from m3_chroma_boundary_model import (  # noqa: E402
    admitted_pair_count,
    partition_leaves,
    transform_geometry,
)
from m3_multisuperblock_model import model as multisuperblock_model


class M3MultiSuperblockModelTests(TestCase):
    def test_row_major_roots_context_epochs_and_exact_cover(self) -> None:
        for width, height in (
            (65, 1), (1, 65), (65, 65), (127, 64), (64, 127),
            (127, 127), (128, 128), (129, 129), (896, 424),
            (598, 896), (896, 896),
        ):
            with self.subTest(width=width, height=height):
                result = multisuperblock_model(width, height)
                roots = result["superblock_order"]
                self.assertEqual(len(roots), ((width + 63) // 64) * ((height + 63) // 64))
                self.assertEqual(roots, sorted(roots, key=lambda root: (root["row"], root["column"])))
                self.assertTrue(result["transform_exact_cover"])
                self.assertEqual(result["transform_count"],
                                 ((width + 7) // 8) * ((height + 7) // 8))
                self.assertEqual(result["left_context_span"], 16)
                self.assertEqual(result["cdf_epoch_count"], 1)
                for root in roots:
                    self.assertEqual(root["left_context_epoch"], root["row"] // 16)


class M3ChromaBoundaryModelTests(TestCase):
    def test_full_admission_count(self) -> None:
        self.assertEqual(admitted_pair_count(), 2073600)

    def test_half_grid_leaf_shapes(self) -> None:
        expected = {
            (8, 9): {(2, 4)},
            (17, 16): {(4, 4), (2, 4)},
            (24, 24): {(4, 4), (2, 4), (4, 2), (2, 2)},
            (64, 65): {(4, 4), (4, 2)},
        }
        for dimensions, shapes in expected.items():
            leaves = partition_leaves(*dimensions)
            self.assertEqual({(leaf.width, leaf.height) for leaf in leaves},
                             shapes)
            self.assertEqual(
                len(leaves),
                ((dimensions[0] + 15) // 16) *
                ((dimensions[1] + 15) // 16))

    def test_rectangular_transform_contexts(self) -> None:
        leaves = partition_leaves(24, 24)
        self.assertEqual(
            {transform_geometry(leaf, 0) for leaf in leaves},
            {(8, 8, 1, 2), (4, 8, 1, 1),
             (8, 4, 1, 1), (4, 4, 0, 0)})
        self.assertEqual(
            {transform_geometry(leaf, 2) for leaf in leaves},
            {(16, 16, 2, 4), (8, 16, 2, 3),
             (16, 8, 2, 3), (8, 8, 1, 2)})
