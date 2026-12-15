import re
import shutil
import subprocess
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
PUBLIC_HEADER = ROOT / "include" / "av2heif.h"
FRAME_OUTPUT_HEADER = ROOT / "src" / "decoder" / "frame_output.h"
VIEWER_HTML = ROOT / "docs" / "index.html"
VIEWER_JS = ROOT / "docs" / "viewer.js"


def enum_members(source: str, enum_name: str) -> list[str]:
    match = re.search(
        rf"typedef enum \{{(?P<body>.*?)\}} {re.escape(enum_name)};",
        source,
        re.DOTALL,
    )
    if match is None:
        raise AssertionError(f"missing {enum_name} declaration")
    return [
        member.split("=", 1)[0].strip()
        for member in match.group("body").split(",")
        if member.strip()
    ]


def string_array(source: str, name: str) -> list[str]:
    match = re.search(
        rf"const {re.escape(name)} = \[(?P<body>.*?)\];",
        source,
        re.DOTALL,
    )
    if match is None:
        raise AssertionError(f"missing {name} array")
    return re.findall(r'"([^"]*)"', match.group("body"))


class WasmViewerTests(unittest.TestCase):
    def setUp(self) -> None:
        self.public_header = PUBLIC_HEADER.read_text(encoding="ascii")
        self.frame_output_header = FRAME_OUTPUT_HEADER.read_text(encoding="ascii")
        self.html = VIEWER_HTML.read_text(encoding="utf-8")
        self.javascript = VIEWER_JS.read_text(encoding="ascii")

    def test_diagnostic_names_follow_decoder_enums(self) -> None:
        status_labels = {
            "AV2H_OK": "OK",
            "AV2H_INVALID_ARGUMENT": "invalid argument",
            "AV2H_TRUNCATED": "truncated input",
            "AV2H_INVALID_DATA": "invalid data",
            "AV2H_OVERFLOW": "integer overflow",
            "AV2H_LIMIT_EXCEEDED": "limit exceeded",
            "AV2H_OUT_OF_MEMORY": "out of memory",
            "AV2H_UNSUPPORTED": "unsupported feature",
        }
        stage_labels = {
            "AV2H_FRAME_DECODE_STAGE_NONE": "none",
            "AV2H_FRAME_DECODE_STAGE_INITIALIZE": "initialization",
            "AV2H_FRAME_DECODE_STAGE_LUMA_PARSE": "luma parsing",
            "AV2H_FRAME_DECODE_STAGE_LUMA_RECONSTRUCT": "luma reconstruction",
            "AV2H_FRAME_DECODE_STAGE_LUMA_DEBLOCK": "luma deblock",
            "AV2H_FRAME_DECODE_STAGE_LUMA_COMMIT": "luma commit",
            "AV2H_FRAME_DECODE_STAGE_CHROMA_PARSE": "chroma parsing",
            "AV2H_FRAME_DECODE_STAGE_CHROMA_CROSS_TRANSFORM": "chroma cross-transform",
            "AV2H_FRAME_DECODE_STAGE_CHROMA_RECONSTRUCT": "chroma reconstruction",
            "AV2H_FRAME_DECODE_STAGE_CHROMA_DEBLOCK": "chroma deblock",
            "AV2H_FRAME_DECODE_STAGE_CHROMA_COMMIT": "chroma commit",
            "AV2H_FRAME_DECODE_STAGE_COMPLETENESS": "completeness check",
            "AV2H_FRAME_DECODE_STAGE_FILTER": "filtering",
            "AV2H_FRAME_DECODE_STAGE_OUTPUT": "output",
        }

        status_members = enum_members(self.public_header, "Av2hStatus")
        stage_members = enum_members(
            self.frame_output_header, "Av2hFrameDecodeStage"
        )
        self.assertEqual(
            string_array(self.javascript, "statusNames"),
            [status_labels[member] for member in status_members],
        )
        self.assertEqual(
            string_array(self.javascript, "decodeStageNames"),
            [stage_labels[member] for member in stage_members],
        )

    def test_drop_and_cache_regression_guards(self) -> None:
        self.assertIn('id="drop-target"', self.html)
        for event_name in ("dragenter", "dragover", "dragleave", "drop"):
            self.assertIn(
                f'window.addEventListener("{event_name}"', self.javascript
            )
        self.assertRegex(
            self.javascript,
            r'fetch\("decoder\.wasm\?v=[^"]+", \{ cache: "no-cache" \}\)',
        )
        self.assertRegex(
            self.html,
            r'<script type="module" src="viewer\.js\?v=[^"]+">',
        )

    def test_local_file_uses_single_image_mode(self) -> None:
        self.assertIn('class="local-only">Local OBU</span>', self.html)
        self.assertIn('classList.toggle("local-mode", localMode)', self.javascript)
        self.assertIn('elements.comparison.hidden = localMode', self.javascript)
        self.assertIn('if (!localSource) copyCanvas(', self.javascript)

    def test_wasm_module_enforces_pointer_bounds_reset_and_unique_obus(self) -> None:
        node = shutil.which("node")
        if node is None:
            self.skipTest("node runtime is not available")
        script = r"""
const assert = require("node:assert/strict");
const fs = require("node:fs");
(async () => {
    const wasmBytes = fs.readFileSync("docs/decoder.wasm");
    const fixture = fs.readFileSync("tests/fixtures/i444-tiny.obu");
    const { instance } = await WebAssembly.instantiate(wasmBytes, {});
    const e = instance.exports;
    assert.equal(e.av2h_decode(0, 16), 1);
    assert.equal(e.av2h_decode(16, 16), 1);
    assert.equal(e.av2h_decode(0xfffffff0, 32), 1);
    assert.equal(e.av2h_decode(e.memory.buffer.byteLength, 16), 1);

    e.av2h_reset();
    const ptr = e.av2h_alloc(fixture.length);
    assert.notEqual(ptr, 0);
    new Uint8Array(e.memory.buffer, ptr, fixture.length).set(fixture);
    e.av2h_reset();
    assert.equal(e.av2h_decode(ptr, fixture.length), 0);
    const afterInput = Buffer.from(
        new Uint8Array(e.memory.buffer, ptr, fixture.length)
    );
    assert.equal(Buffer.compare(afterInput, fixture), 0);

    e.av2h_reset();
    const dupPtr = e.av2h_alloc(fixture.length * 2);
    new Uint8Array(e.memory.buffer, dupPtr, fixture.length).set(fixture);
    new Uint8Array(
        e.memory.buffer, dupPtr + fixture.length, fixture.length
    ).set(fixture);
    assert.equal(e.av2h_decode(dupPtr, fixture.length * 2), 3);
})().catch((err) => { console.error(err); process.exit(1); });
"""
        subprocess.run([node, "-e", script], cwd=ROOT, check=True)

    def test_wasm_matches_avm_on_flycatcher_regressions(self) -> None:
        node = shutil.which("node")
        if node is None:
            self.skipTest("node runtime is not available")
        script = r"""
const assert = require("node:assert/strict");
const { createHash } = require("node:crypto");
const fs = require("node:fs");
const path = require("node:path");
const directory = "tests/fixtures";
const hash = (bytes) => createHash("sha256").update(bytes).digest("hex");
(async () => {
    const fixtures = ["parity-signs", "directional-edges"].flatMap(name =>
        JSON.parse(fs.readFileSync(
            path.join(directory, `scarlet-flycatcher-${name}.json`), "utf8"
        )).fixtures
    );
    const { instance } = await WebAssembly.instantiate(fs.readFileSync("docs/decoder.wasm"), {});
    const e = instance.exports;
    for (const fixture of fixtures) {
        const encoded = fs.readFileSync(path.join(directory, fixture.file));
        assert.equal(hash(encoded), fixture.encoded_sha256, fixture.file);
        e.av2h_reset();
        const input = e.av2h_alloc(encoded.length);
        assert.notEqual(input, 0, fixture.file);
        new Uint8Array(e.memory.buffer, input, encoded.length).set(encoded);
        assert.equal(e.av2h_decode(input, encoded.length), 0, fixture.file);
        const result = new DataView(e.memory.buffer, e.av2h_result_pointer(), 48);
        const decoded = new Uint8Array(e.memory.buffer, result.getUint32(0, true),
                                       result.getUint32(4, true));
        assert.equal(hash(decoded), fixture.decoded_sha256, fixture.file);
    }
})().catch(err => { console.error(err); process.exit(1); });
"""
        subprocess.run([node, "-e", script], cwd=ROOT, check=True)


if __name__ == "__main__":
    unittest.main()