import hashlib
import json
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
DOCS = ROOT / "docs"
REFERENCE = DOCS / "reference"


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as source:
        for chunk in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


class ReferenceGalleryTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.manifest = json.loads(
            (REFERENCE / "manifest.json").read_text(encoding="utf-8")
        )

    def test_gallery_page_uses_shared_wasm_decoder(self) -> None:
        html = (DOCS / "gallery.html").read_text(encoding="utf-8")
        stylesheet = (DOCS / "gallery.css").read_text(encoding="utf-8")
        javascript = (DOCS / "gallery.js").read_text(encoding="utf-8")
        self.assertIn('src="gallery.js?', html)
        self.assertIn('fetch("decoder.wasm?', javascript)
        self.assertIn('fetch("reference/manifest.json"', javascript)
        self.assertIn("IntersectionObserver", javascript)
        self.assertIn("detailZoom", javascript)
        self.assertIn("[hidden] { display: none !important; }", stylesheet)

    def test_manifest_covers_published_corpus(self) -> None:
        manifest = self.manifest
        self.assertEqual(manifest["schema"], "av2h-reference-gallery-v1")
        self.assertEqual(manifest["source_count"], 14)
        self.assertEqual(manifest["variant_count"], 130)
        self.assertEqual(len(manifest["sources"]), 14)
        self.assertEqual(
            sum(len(source["variants"]) for source in manifest["sources"]),
            manifest["variant_count"],
        )
        self.assertEqual(
            len({source["id"] for source in manifest["sources"]}), 14
        )

    def test_streams_and_reviewed_metadata_are_exact(self) -> None:
        variant_ids = set()
        for source in self.manifest["sources"]:
            metadata_path = REFERENCE / source["metadata"]
            metadata = json.loads(metadata_path.read_text(encoding="utf-8"))
            self.assertEqual(metadata["id"], source["id"])
            self.assertEqual(metadata["creator"], source["creator"])
            self.assertEqual(metadata["license"]["spdx"], source["license"]["spdx"])
            self.assertTrue((REFERENCE / source["license"]["local_file"]).is_file())
            for variant in source["variants"]:
                self.assertNotIn(variant["id"], variant_ids)
                variant_ids.add(variant["id"])
                stream = REFERENCE / variant["file"]
                self.assertEqual(stream.stat().st_size, variant["bytes"])
                self.assertEqual(sha256(stream), variant["sha256"])
                self.assertGreater(variant["decoded_bytes"], 0)
                self.assertEqual(len(variant["decoded_sha256"]), 64)
        self.assertEqual(len(variant_ids), self.manifest["variant_count"])
        self.assertEqual(len(list((REFERENCE / "streams").glob("*.obu"))), len(variant_ids))

    def test_gallery_variants_keep_reference_profiles(self) -> None:
        lock_path = ROOT / "images" / "recipes" / "reference-lock.json"
        lock = json.loads(lock_path.read_text(encoding="utf-8"))
        expected = {
            entry["case_id"]: (
                entry["source_id"], entry["preparation_id"], entry["pixel_format"],
                entry["qp"], entry["dimensions"],
            )
            for entry in lock["references"]
        }
        actual = {
            variant["id"]: (
                source["id"], variant["preparation"], variant["pixel_format"],
                variant["qp"], [variant["width"], variant["height"]],
            )
            for source in self.manifest["sources"]
            for variant in source["variants"]
            if not variant.get("preview")
        }
        self.assertEqual(actual, expected)

    def test_previews_cover_all_sources_at_three_sizes(self) -> None:
        for source in self.manifest["sources"]:
            with self.subTest(source=source["id"]):
                previews = [v for v in source["variants"] if v.get("preview")]
                self.assertCountEqual([v["preparation"] for v in previews], ["le320", "le896", "le1440"])
                baseline = {
                    v["preparation"]: v for v in source["variants"]
                    if v["qp"] == 152 and v["pixel_format"] == "i420"
                }
                for preview in previews:
                    preparation = preview["preparation"]
                    width, height = preview["width"], preview["height"]
                    self.assertEqual((preview["pixel_format"], preview["qp"]), ("i420", 170))
                    self.assertEqual(max(width, height), int(preparation.removeprefix("le")))
                    self.assertEqual((width % 2, height % 2), (0, 0))
                    self.assertEqual(preview["decoded_bytes"], width * height * 3 // 2)
                    if preparation == "le320":
                        parent = baseline["le896"]
                        self.assertLessEqual(
                            abs(width * parent["height"] - height * parent["width"]),
                            896,
                        )
                    else:
                        parent = baseline[preparation]
                        self.assertEqual((width, height), (parent["width"], parent["height"]))
                        self.assertLess(preview["bytes"], parent["bytes"])


if __name__ == "__main__":
    unittest.main()