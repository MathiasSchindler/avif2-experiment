# Image corpus

This directory contains the provenance and working layout for the project's
photographic corpus. The initial source layer was acquired and reviewed on
2026-08-12: 14 Wikimedia Commons JPEG originals totaling 164,162,233 bytes
(156.56 MiB).

The downloaded originals are deliberately ignored by Git. Their
`source.json` records, license texts, attribution, and recipes are tracked.
A fresh clone therefore has a complete provenance catalog but does not fetch
large media during configuration, build, or test.

## Layout

- `sources/commons/<source-id>/source.json` is the reviewed source of truth.
  A locally acquired original sits beside that record under its exact Commons
  filename.
- `sources/owned/pixel8/` is reserved for project-owned DNG records and private
  source files. DNG bytes are ignored by Git.
- `licenses/` contains exact copies of the three Creative Commons legal-code
  editions selected for this batch.
- `recipes/` contains the versioned preparation, encoding, and suite
  contracts plus the tracked prepared-output and reference locks.
- `prepared/` contains generated RGB masters, planar encoder inputs, and
  per-preparation manifests. It is ignored by Git and can be regenerated.
- `reference/` contains pinned-AVM encoded OBUs, decoded planes, and case
  manifests. Its bulk files remain ignored. `reports/` is reserved for later
  analysis.
- `old/` preserves the previous layout during migration and must not be used as
  a provenance source for new releases.
- [plan.md](plan.md) defines the full preparation, AVM reference, validation, and
  migration contracts.

## Integrity

Each Commons source record pins the reviewed description revision and media
revision, original URL and filename, dimensions, MIME type, byte size,
Commons SHA-1, and locally verified SHA-256. Verify the tracked catalog and any
locally present originals offline with:

```sh
python3 tools/verify_image_sources.py
```

Require every downloaded original to be present with:

```sh
python3 tools/verify_image_sources.py --require-media
```

Regenerate the human-readable attribution file after changing a source record:

```sh
python3 tools/generate_image_attribution.py
```

No normal build or test target downloads these files. Network acquisition must
remain an explicit operation that checks Commons metadata drift before
accepting bytes.

## Prepared inputs

The initial 8-bit preparation profile produces two variants per Commons source:

- `le896`: exact 896-pixel long edge;
- `le1440`: exact 1440-pixel long edge.

Both values are multiples of 64, above 800 and below 1500. The short edge is
rounded to the nearest even integer so I420 geometry remains conventional.
No image is upscaled. Every prepared image uses less than 50% of its source's
pixel area. Measured linearly, two 1440 variants cannot stay below 50%:
`finland-warbirds` is 56.25% and `scarlet-flycatcher` is 50.56%. All other
variants, including every `le896` variant, are below 50% linearly.

| Source ID | `le896` | `le1440` |
| --- | ---: | ---: |
| `baya-weaver` | 896x598 | 1440x960 |
| `chinnathurai-church` | 896x896 | 1440x1440 |
| `elbrus-milky-way` | 598x896 | 960x1440 |
| `emerald-swift` | 896x448 | 1440x720 |
| `finland-warbirds` | 896x504 | 1440x810 |
| `freiburg-minster-columns` | 598x896 | 960x1440 |
| `hong-kong-harbour-night` | 896x424 | 1440x680 |
| `jinan-grand-theater` | 896x672 | 1440x1080 |
| `pastel-chalks` | 896x598 | 1440x960 |
| `pitti-ceiling` | 896x896 | 1440x1440 |
| `rome-ponte-blue-hour` | 896x598 | 1440x960 |
| `scarlet-flycatcher` | 896x598 | 1440x960 |
| `succisa-flower-bud` | 896x896 | 1440x1440 |
| `toco-toucan` | 896x598 | 1440x960 |

Each preparation directory contains:

- an oriented, resized, metadata-stripped 8-bit sRGB `master.png` without
  alpha;
- full-range BT.709 `gray8` I400, `yuv420p8` I420, and `yuv444p8` I444 raw
  planes;
- `manifest.json`, which records the source hash, dimensions, scale, tool
  versions, normalized commands, and output hashes.

Generate all 28 preparations and refresh `recipes/prepared-lock.json` with:

```sh
python3 tools/prepare_image_corpus.py
```

Selective generation is available with `--source SOURCE_ID` and/or repeated
`--long-edge 896` or `--long-edge 1440` options. Selective generation does not
rewrite the complete lock.

Verify the lock and any locally present outputs using only the Python standard
library:

```sh
python3 tools/verify_prepared_images.py
python3 tools/verify_prepared_images.py --require-files
```

The current files were generated with ImageMagick 7.1.2-18 Q16 and FFmpeg
8.0.1-3ubuntu2. Selective regeneration has been byte-stable in this Linux
environment. Cross-platform byte identity has not yet been established, so
these outputs are the current locked preparation set rather than proof that
arbitrary ImageMagick/FFmpeg builds reproduce it exactly.

## AVM references

The three generated reference suites and the planned `spatial-still-8bit` suite
are tied to AVM revision
`966a7d7cd6fcf60360caf5dc413b2aeeb65e144d`. The original
`photographic-8bit` suite contains 88 one-frame cases:

- I420 at QP 96 and 152 for all 28 prepared images (56 cases);
- I400 and I444 at QP 152 for all 14 `le896` preparations (28 cases);
- I420 at QP 0, 48, 208, and 255 for `pastel-chalks/le896` (4 cases).

QP 96 provides the higher-quality baseline requested around 90. QP 152 is the
main compressed reference around 140-160 and also anchors format comparisons.
The Pastel spectrum exercises the lossless endpoint, an intermediate point,
strong compression, and the maximum QP without multiplying every image by six
settings.

Each case lives under
`reference/avm-<revision>/photographic-8bit/<case-id>/` and contains
`encoded.obu`, a normative `decoded.i400`, `decoded.i420`, or `decoded.i444`,
plus a byte-identical `decoded.yuv` alias, an 8-bit RGB `decoded.png` preview,
and `manifest.json`. The extension-specific planar file remains normative;
`.yuv` is a convenience alias because that extension does not identify a pixel
layout. Both supplemental files are generated and locked for every case.

Generate the complete matrix and refresh `recipes/reference-lock.json` with:

```sh
python3 tools/generate_image_references.py --threads 24 --jobs 8
```

Every `avmenc` invocation receives all 24 detected logical cores and row
multithreading. Eight independent still-image cases run concurrently because a
single encode does not saturate this host. Filters `--source`, `--preparation`,
`--pixel-format`, and `--qp` are available for probes; a filtered run does not
rewrite the complete lock. `--resume` reuses existing case manifests during a
full interrupted run.

Verify the legacy suite's tracked lock alone, or require and hash every ignored
local file:

```sh
python3 tools/verify_image_references.py
python3 tools/verify_image_references.py --require-files
```

The separate `target-baseline-8bit` suite contains one `le896` I420 case at QP
152 for each of the 14 photographs. It uses the high-effort target profile
proven by `pastel-chalks`: `cpu-used=1`, 16 encoder threads, Intra-DIP,
IntraBC, TCQ, trellis quantization, full restoration search, and perceptual
delta-Q mode 2. Parity hiding, quantization matrices, variance AQ, and extended
segmentation are explicitly disabled. AQ, delta-Q, and quantization matrices
remain competing profile choices rather than being stacked.

Each target case lives under
`reference/avm-<revision>/target-baseline-8bit/<case-id>/` and contains
`encoded.obu`, the pinned-AVM `decoded.i420`, and `manifest.json`. It does not
duplicate the `.yuv` alias or PNG preview from the broad legacy suite. Generate
or resume the target matrix and refresh its independent lock with:

```sh
python3 tools/generate_image_references.py --suite target-baseline-8bit --resume
```

The target suite defaults to two concurrent cases and 16 threads per encoder;
these values can still be overridden for an explicit experiment. Verify its
tracked lock alone, or require every local payload, with:

```sh
python3 tools/verify_image_references.py --suite target-baseline-8bit
python3 tools/verify_image_references.py --suite target-baseline-8bit --require-files
```

The generated suites have separate lock files, so generating or filtering one
suite cannot overwrite another suite's lock. `--suite` is also accepted together
with the existing source, preparation, pixel-format, and QP filters; filtered
runs do not rewrite a complete lock.

The `avm-default-8bit` suite retains 28 I420 QP 152 cases: every `le896` and
`le1440` photograph encoded at `cpu-used=9`, 16 threads, and row
multithreading, without coding-tool profile arguments. The commands explicitly
record normative AV2 profile 0; omitting `--profile=0` was separately verified
to produce a byte-identical stream. Each case contains `encoded.obu`, the
pinned-AVM `decoded.i420`, and `manifest.json`, and is locked by
`recipes/avm-default-reference-lock.json`.

These references were imported from the 20 August 2026 compatibility run after
all 28 project-decoder outputs matched pinned AVM byte for byte. The manifests
bind the exact native arm64 AVM tool hashes used by that run. Regenerate the
suite from the recipe with:

```sh
python3 tools/generate_image_references.py --suite avm-default-8bit --resume
```

The third `spatial-still-8bit` photographic suite is defined in
`recipes/encodings.json` but has not been generated. Decoder profile admission
is complete and independently locked by `../tests/spatial-still-profile.json`;
it does not fabricate the planned photographic lock. The planned 88-case matrix
matches `photographic-8bit`, allowing direct comparisons at the same sources,
preparations, pixel formats, and QPs. It uses `cpu-used=0` and explicitly opens
the still-applicable prediction, transform, coefficient, quantization,
segmentation, and reconstruction tools in the `spatial-still-8bit` decoder
contract. Film grain remains disabled, while the decoder profile permits tiled
pictures even though the best-compression reference recipe leaves AVM at its
single-tile default.

The recipe has `reference_status: planned`, `decoder_admission_status: admitted`,
and intentionally has no
`spatial-still-reference-lock.json` yet. Lock and parity validation report the
suite as defined but ungenerated. When a complete generation is deliberately
started later, use:

```sh
python3 tools/generate_image_references.py --suite spatial-still-8bit --resume
```

After all 88 cases have completed and the generated lock has been reviewed,
change `reference_status` to `generated`. Do not commit a partial or fabricated
lock.

The permanent repository gates cover all generated suites and acknowledge
planned suites without requiring a nonexistent lock. Lock validation does not
require ignored payloads; native and WebAssembly parity do:

```sh
make test-reference-locks
make test-reference-images
make test-reference-images-wasm
```

The equivalent direct native command accepts an alternate decoder and job
count:

```sh
python3 tools/verify_image_references.py --all-suites --require-files \
  --decoder build/host-sanitized/av2heif-decoder --jobs 8
```

The lock pins the AVM source revision plus SHA-256 identities of `avmenc` and
`avmdec`. Each manifest records normalized commands, the exact prepared input,
the parsed OBU ledger, and all output hashes. The current payload is
370,284,159 bytes (354 MiB on disk). Regenerating the representative Pitti case
was byte-identical for its OBU, decoded files, PNG, and manifest on this Linux
host. This is measured local reproducibility, not yet a cross-platform claim.

### Current prepared-image corpus

The `current-prepared-8bit` research suite pins upstream AVM `main` at
`b400d743d006a907a6bbbb6a49b0d0cde5c873c9` (resolved 16 December 2026) in
[`recipes/encodings-current.json`](recipes/encodings-current.json). It
adds 84 raw AV2 still streams: I400, I420, and I444 at QP 152 for each of the
28 preparations, using the encoder's default still-picture coding tools at
`cpu-used=9` rather than the legacy limited-tool recipe.
The original OBU bytes are kept, along with AVM-decoded planes and a manifest
per case. The [suite lock](recipes/current-prepared-reference-lock.json)
records their hashes and the exact encoder and decoder binary hashes.

On Unix, build the exact revision and generate or verify the local files:

```sh
sh scripts/setup-avm.sh --corpus
make decoder
python3 tools/generate_image_references.py \
  --recipe images/recipes/encodings-current.json --resume
python3 tools/verify_image_references.py \
  --recipe images/recipes/encodings-current.json --require-files \
  --decoder build/native/av2heif-decoder
node tools/validate_image_references_wasm.js docs/decoder.wasm \
  current-prepared-8bit images/recipes/encodings-current.json
```

The media are ignored by Git and written under
`reference/avm-b400d743d006a907a6bbbb6a49b0d0cde5c873c9/current-prepared-8bit/`.
The separate pin does not replace the AVM v1.0.0 baseline or claim AVIF2
conformance. It can be refreshed when newer encodes give better coverage.

To compare the two revisions on the same host, build v1.0.0 with
`make reference-avm` if needed and run the benchmark when other workloads
are idle:

```sh
python3 tools/compare_avm_encoders.py --output build/avm-encoder-benchmark.json
```

The benchmark uses three `le896` I420 photos, four QPs, and two profiles:
the legacy limited flags and no coding-tool overrides. Both versions use
`cpu-used=9`, four threads, and row multithreading off. Timing excludes
decoder self-checks and metric calculation; all reconstructions use the same
new AVM decoder. FFmpeg must provide `psnr`, `ssim`, and `xpsnr`. The JSON
records encode time, bytes, decoded quality, and the change in rate at
matched quality over each pair of curves' shared range. These are objective
metrics, not a visual preference test. If the run is interrupted, pass
`--resume` with the same report path, sources, builds, and CPU affinity.

On 14 December 2026, AVM `43229663` beat v1.0.0 on wall time in all 24
matched input/profile/QP pairs on a Ryzen 9 7900. Each image's two versions
were run on the same reserved physical core. The speedup is the median of
12 paired ratios per profile; the rate changes are geometric means of the
three per-image rate ratios at matched quality.

| Profile | Median speedup | Rate at matched PSNR | Rate at matched SSIM | Rate at matched XPSNR |
| --- | ---: | ---: | ---: | ---: |
| Limited | 2.39x | -7.9% | -10.0% | -6.7% |
| Default tools | 2.04x | -9.5% | -11.4% | -9.1% |

Within the new build, default tools took 1.22-1.60x as long as limited
tools (per-image median) and used 1.2-2.9% fewer bytes at matched PSNR.
These results cover the three sampled photographs at `cpu-used=9`, not
the high-effort profiles or other workloads. The project Linux no-libc
decoder also matched the new AVM output exactly on all 84 corpus streams.

Two [Scarlet Flycatcher regression cases](../tests/fixtures/scarlet-flycatcher-directional-edges.json)
were re-encoded with the current corpus pin at QP 138 and QP 151 (SSIM).
The streams and `avmdec` outputs were byte-identical to the earlier
`43229663` results. Both exercise directional prediction at the bottom of
the coded plane, where filtering can carry a difference into the visible crop.

For the Scarlet Flycatcher QP spectrum, the current corpus build encodes all
256 8-bit I420 QPs and compares speed 4 with and without quantization
matrices at six shared QPs. Run it with independent per-image workers:

```sh
python3 tools/run_avm_qp_spectrum.py --jobs 12
```

The local [spectrum directory](../experimental/spectrum/flycatcher/) holds
the raw OBUs, decoded previews, and a checkpointed `spectrum.json`.
`--resume` checks the saved inputs and outputs, then runs the remaining
cases. The final CSV reports bytes, bits per pixel, PSNR, SSIM, and XPSNR
against the prepared I420 input rather than the RGB master.

On this photo, speed 4 without quantization matrices used 0.2% fewer bytes
than speed 9 at matched XPSNR across the six checkpoints. Enabling matrices
at speed 4 increased matched-XPSNR size by 3.5% versus speed 9. These are
single-image results; use the decoded previews to assess texture retention.

### Moving AVM oracle

`prepared/` contains ImageMagick/FFmpeg-generated masters and raw encoder
inputs, not AV2 OBUs. AVM encodes those inputs into the streams in `reference/`.
An AVM encoder update may change encoded bytes and decoded pixels at the same
QP without any change to the prepared input.

The v1.0.0 references and locks remain the baseline. Build or refresh an
independent oracle from upstream `main` explicitly:

```sh
make reference-avm-current JOBS=4
make check-avm-current
```

The first command uses `vendor/avm-current` and `build/reference/avm-current`;
it never updates `vendor/avm`. It requires the same Git/CMake/Ninja toolchain as
the pinned setup. The check is offline and is deliberately not part of
`make test`: upstream changes and ignored media must not make the baseline
gate depend on the network.

Each check creates a new directory under `build/oracle-current/` containing
`report.json`, fresh OBUs, and decoded planes. It records the current source
revision, encoder/decoder binary hashes, project-decoder hash, input hashes,
commands, return codes, and stderr. This is run provenance, not another
committed AVM pin. The default checks all generated photographic suites and
the tracked 10-bit synthetic reference manifest; planned suites are excluded.
The report is checkpointed after each case; `complete: false` identifies an
interrupted batch. Full photographic re-encoding can be expensive, so use the
filters below for an initial smoke check.

The two independent questions are:

1. **Existing streams:** does current AVM still produce the v1.0.0 golden
   decoded bytes?
2. **Fresh encodes:** replay the recorded encoder settings on the same
   hash-verified input, then compare this project's decoder sample-for-sample
   against current AVM on the new stream.

Changed fresh encoded bytes or changed lossy reconstruction relative to the old
encode are reported as encoder drift, not decoder failure. Encoded-byte
comparison excludes Content Interpretation OBUs, matching the original
normalization; the actual fresh OBUs passed to both decoders are unmodified.
Compiler, host, or thread-dependent encoder differences are not proof that an
upstream source change caused the drift. Decode disagreement, command failure,
wrong output size, and input hash changes fail the check. Unsupported new
syntax remains a visible failure; it is not automatically admitted.

Missing local media fails by default. Allow it explicitly, with skipped and
partially checked cases retained in the report:

```sh
make check-avm-current ORACLE_ARGS='--allow-missing'
```

A run with errors or no fully checked cases returns nonzero. An existing output
directory is never overwritten. Useful filtered runs include:

```sh
# Check old streams without re-encoding.
make check-avm-current ORACLE_ARGS='--mode decode --allow-missing'

# Re-encode four representative 8-bit cases from the prepared Baya Weaver input.
make check-avm-current \
  ORACLE_ARGS='--suite photographic-8bit --source baya-weaver --preparation le896'

# Check both 10-bit chroma formats, including lossless and odd dimensions.
make check-avm-current ORACLE_ARGS='--suite 10bit'
```

`--suite`, `--source`, `--preparation`, and `--pixel-format` are repeatable.
`--mode encode` runs only the fresh-encode checks; `--mode both` is the default.
`--output-dir` chooses a new destination directory. On Windows use
`scripts/setup-avm.ps1 -Current`, then invoke `tools/check_avm_current.py`
with `--decoder` pointing to the project decoder. For ARM64 also pass
`--avm-build build/reference/avm-arm64-current`.

The initial 2 November 2026 run used upstream
`edaf3ebc7ce3666290003f70a66efe5a508982a1`. All 162 available existing
photographic and 10-bit streams retained their golden decode hashes; 14
target-baseline photographic references were absent. All 46 freshly encoded
10-bit cases matched the project decoder, although 45 encoded hashes and 39
reconstruction hashes differed from their baselines. All four fresh Baya Weaver
`le896` photographic encodes changed; three decoded exactly and I420 QP 152
was rejected by the project decoder with an integer-overflow status. That
compatibility failure is retained by the report, not waived or promoted into
the golden corpus. These measurements do not establish parity for the complete
fresh photographic matrix.

The Baya Weaver rejection was subsequently traced to missing 8-bit luma DC
prediction admission for 4x64 blocks, not arithmetic overflow. Both 4x64 and
64x4 now use the existing DC/IBP implementation. Sixteen AVM-output-bound unit
cases cover both shapes, each edge-availability combination, and IBP off/on,
including padded output strides and write guards. The fresh stream is retained
as [`baya-weaver-current-i420-qp152.obu`](../tests/fixtures/baya-weaver-current-i420-qp152.obu)
with [provenance and attribution](../tests/fixtures/baya-weaver-current-i420-qp152.json).
Public HEIF decoding and `make test-c` lock its exact AVM output; no moving
oracle or ignored prepared inputs are needed to run that regression. The
follow-up fresh four-case Baya run passed all four cases. The v1.0.0 golden
corpus is unchanged.

Frame decode stages now propagate `AV2H_UNSUPPORTED` unchanged instead of
relabeling it as overflow, invalid data/arguments, or out of memory. Original
stage/cause diagnostics remain available, and a negative entropy fixture checks
unsupported status propagation and unchanged caller output.

### Browser gallery

The [published gallery manifest](../docs/reference/manifest.json) keeps the
original 88 variants and marks streams from the newer encoder with
`refresh_cpu_used`.
Unmarked streams retain the baseline `avm_revision`; marked streams use the
revision and binary hashes in `refresh_encoder`. The refresh uses
`--good`, fixed QP, two encoder threads, row multithreading and AVM's
default still-picture coding tools. Candidates are compared with the
published reconstructions against the same locked prepared input.
A replacement must not increase size or materially regress PSNR, SSIM
or XPSNR, and must preserve dimensions, chroma format and base quantizer
and match AVM pixel-for-pixel in the project decoders.

The gallery also offers opt-in **QP 170 previews** for all 14 images:
8-bit I420 at 320, 896, and 1440 pixels on the long edge. They favor small
downloads over fine detail; the default remains 896-pixel I420 at QP 152.
The larger previews reuse the locked I420 inputs, and the 320-pixel
thumbnails are downscaled from the 896-pixel I420 inputs using full-range
Lanczos resampling with the short edge rounded to the nearest even pixel.
All use `--good --cpu-used=9` with the same encoder as the refresh. Two
streams record encoder tool overrides in `encoder_overrides` for decoder
compatibility. The detail view shows the size savings against QP 152
where the dimensions and chroma match.

To stage the original gallery bundle from the local reference corpus:

```sh
mkdir -p build/gallery-baseline
python3 tools/publish_reference_gallery.py --output build/gallery-baseline/reference
```

This verifies and copies all 88 encoded OBUs, the 14 reviewed `source.json`
records, and their three legal-code files, then writes the aggregate manifest
consumed by `docs/gallery.html`. `make reference-gallery` instead writes that
original bundle into `docs/reference/`, overwriting the refresh and previews;
use the staged command for comparisons. Decoded planes and PNG previews
are not published because the gallery renders the streams through
`docs/decoder.wasm`.

To stage the full high-effort refresh from current AVM, generate the
[gallery recipe](recipes/encodings-gallery.json) separately from the
established decoder reference suites:

```sh
make reference-avm-current
python3 tools/generate_image_references.py \
  --recipe images/recipes/encodings-gallery.json --jobs 7 --resume
python3 tools/verify_image_references.py \
  --recipe images/recipes/encodings-gallery.json --require-files \
  --decoder build/native/av2heif-decoder
python3 tools/publish_reference_gallery.py \
  --lock images/recipes/gallery-high-effort-reference-lock.json \
  --output build/viewer-refresh/reference
```

The high-effort recipe has 12 shared views (both sizes, QP 96 and 152,
I400/I420/I444) for each of the 14 sources, plus four Pastel Chalks spectrum
variants. It uses `--good --cpu-used=0` with default still-picture coding tools.
The gallery derives its available presets from the published manifest. Keep
the existing gallery in place until the complete new bundle and Wasm pixel
parity have passed.

## Licensing

The repository root CC0 dedication does not apply to these photographs or to
their derivatives, including the Baya Weaver regression fixture under
`tests/fixtures/`. The selected licenses for this batch are:

- Creative Commons Attribution 4.0 International (`CC-BY-4.0`): 2 sources;
- Creative Commons Attribution-ShareAlike 4.0 International
  (`CC-BY-SA-4.0`): 11 sources;
- Creative Commons Attribution-ShareAlike 2.0 Generic (`CC-BY-SA-2.0`):
  1 source.

These names matter. The 2.0 aircraft license is the unported **Generic**
license, not a jurisdiction-specific 2.0 port. The 4.0 licenses are
**International** editions. See `licenses/README.md` for canonical URLs and
hashes of the local copies, and `ATTRIBUTION.md` for per-work credit.

Prepared images, raw planes, encoded files, previews, and decoded references
are modifications or reproductions of the source works. Distributions must
include the applicable credit, source and license links, local legal code, and
a description of changes. ShareAlike derivatives must use the applicable same
or compatible license as required by that license edition.

Commons JPEGs remain 8-bit sources. Converting them to a 10-bit pixel format
can test 10-bit storage and decoding, but does not create genuine 10-bit source
precision.