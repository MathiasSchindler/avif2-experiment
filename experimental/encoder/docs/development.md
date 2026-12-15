# Encoder development guide

Start with the [user guide](../README.md) for an example encode. Use the
[feature checklist](plan.md) to choose work and the [results](results.md)
to find the corresponding baselines. Run commands from the repository
root. Unqualified source and data paths in the documentation refer to
`experimental/encoder/`; Markdown links resolve from their own file.

## Contract

This experiment is a new encoder, not an extension of the decoder.

- **Isolation:** keep the production build inside `experimental/encoder/`.
  Do not include, link or generate encoder code from decoder or AVM sources.
  Validate streams with separately built executables. Hosted test programs
  are not part of the production binary.
- **License:** new work is CC0-1.0 under the repository license. Implement from
  the [AV2 specification](../../../docs/spec/av2-v1.0.0/index.html) and
  independently recorded observations; do not copy
  third-party codec implementation code or tables unless their provenance is
  compatible with CC0 and recorded in [provenance](PROVENANCE.md).
- **Language:** production code is freestanding C11. It has no libc, hosted
  runtime dependencies, threads or floating point. Keep the core free of
  hidden allocation and mutable global state. Scalar integer kernels are
  the portability reference.
- **First target:** static, dependency-free, nolibc Linux x86-64 executable.
  Linux process entry, file I/O, mapping and exit use raw
  syscalls. The codec core contains no OS knowledge.
- **Input:** the CLI loads 8-bit planar, PNG and BMP data. The core reads
  checked plane descriptors, not filenames or image containers.
- **Output:** exactly one deterministic AV2 still-picture `.obu` stream. No
  AVIF, BMFF, IVF, metadata container, preview, sidecar, or stdout diagnostic is
  mixed into the output.
- **Scope:** one independently decodable closed-loop-key still image. Animation,
  inter prediction, multiple frames, and container muxing are out of scope.

## Build and checks

Run `make -C experimental/encoder` from the repository root. The default
target is `all`. Append a target for other tasks:

| Target | Purpose |
| --- | --- |
| `all` | Build the freestanding encoder. |
| `test-unit` | Run native, shell and Python checks without requiring validators. |
| `test` | Run the suite with both external validators. |
| `blocky-quality-gate` | Measure the current 38 real-image cases. |
| `audit` | Check dependency isolation and the static executable. |
| `audit-dependencies` | Check dependency isolation alone. |
| `check-generated` | Verify generated tables, fixtures and model evidence. |
| `check-validators` | Verify that both validator paths are executable. |
| `clean` | Remove local build products, not frozen metrics. |

`test-unit` runs the local suite with `ENCODER_TEST_UNIT_ONLY=1`. It
does not establish full decoder parity. `test` checks that the external
validators are executable before running the suite. Some tests also
require specific binary hashes, prepared images or reference build files.
See [provenance](PROVENANCE.md) and the [tool guide](tools.md).

```sh
make -C experimental/encoder test-unit
make -C experimental/encoder test \
  AVMDEC="$PWD/build/reference/avm-current/avmdec" \
  PROJECT_DECODER="$PWD/build/host-cmake/av2heif-decoder"
```

Both test targets run `check-generated` once for table and vector freshness.
The Python suites check model behavior and coverage separately. In particular:

- [Quality reports](../tests/test_quality_reports.py) check historical evidence;
  [production gates](../tests/test_production_gates.py) rerun the Smooth/Paeth
  and plane-qdelta tools with both validators in temporary directories.
- [AC budgets](../tests/test_ac8x8_budgets.py) cover both historical budget
  experiments. [AC production](../tests/test_ac8x8_production.py) checks the
  current CLI, decoder parity and selected hosted-core replays.
- [M2 matrices](../tests/test_m2_matrices.py) cover transcripts and complete
  streams. [Boundary geometry](../tests/test_m3_boundary_geometry.py) covers
  superblock traversal and chroma grids. The native chroma test also checks
  shared and independent quantizer-delta headers.

## Quality gate

The [real-image gate](../tools/blocky_quality_gate.py) uses the prepared
corpus and a separate hosted core driver. For example, with a host-debug
project decoder instead of the Makefile's host-cmake default:

```sh
make -C experimental/encoder blocky-quality-gate \
  AVMDEC="$PWD/build/reference/avm-current/avmdec" \
  PROJECT_DECODER="$PWD/build/host-debug/av2heif-decoder"
```

This command **writes the tracked report and winning streams**.
The [quality report](../metrics/astra-p1-tree64-gate.json) compares default CLI
output with a separate core encode and checks the actual local pixels
against both decoders. It reuses unchanged streams from the
[32×32 baseline](../metrics/astra-p1-tree32-gate.json) and earlier gates.
When a better partition replaces the only photographic example of an
earlier transform, the gate verifies the previous OBU and decoded hashes
separately. `superseded_transform_witnesses` identifies those older tools.
The eight-qindex Baya budget is aggregate, **not**
a per-image byte cap. The 17 q100 comparisons also enforce individual
M1 byte and per-plane SSE ceilings.

For the separate [M4 aggregate comparison](results.md#m4-aggregate-ac-comparison)
use [m4_quality_gate.py](../tools/m4_quality_gate.py). It selects from the
existing `off`, `intra` and `rd` paths at unchanged qindex across 90 inputs.

The transaction, oracle and parity checks are part of `test`. Historical
milestone reports remain in [metrics](../metrics/), not separate Make targets.
For a focused rerun, build the encoder and invoke the corresponding
[tool](../tools/) directly, for example
`python3 experimental/encoder/tools/chroma_ac_gate.py --help`.
Check output paths first: some tools default to writing frozen report paths.

## Common admission rule

Start each stage with the previous complete stream as the incumbent. Keep
the earlier decision on ties. Shortlists may reduce work, but only an actual
encode establishes the rate, including headers, partition syntax and range
termination. Check active-crop SSE on each plane; report SSIM and signed
boundary error separately. Reject an unproven tool rather than substituting
its estimated gain for a measured one.

For each new choice retain a positive fixture and an off/fallback fixture.
Repeat the encode, compare CLI and core OBU bytes, then require the local
reconstruction, pinned AVM output and project output to agree byte for byte.
Exercise odd dimensions, superblock boundaries, all applicable formats and
qindex contexts. Record selected versus merely tried tools, exact bytes,
time and workspace. Require a strict real-image gain under a declared byte
budget before default admission. Keep the existing [38-case gate](../metrics/astra-p1-tree64-gate.json)
as a regression comparator, not a claim about every legal combination.

Use the [reference recipes](../../../images/recipes/) and
[census tooling](../../../tools/census/) to prioritize individual cases
within a group. Measure actual usage and paired tool-on/off results at
comparable bytes. Do not infer frequency or benefit from an enable flag.

Record exact source and binary revisions, hashes, build flags, inputs,
geometry, strides, commands and decoded plane hashes in the report or
[experiment log](log.md). Report complete bytes and bits per pixel, per-plane
error, peak workspace and executable size. For performance comparisons,
use the same machine and workload, record repetitions and warm-ups, and
distinguish paired wall times from sums of parallel job timings.

Run the static audits and focused hosted sanitizer checks. For malformed
inputs, exercise short spans, overflow, aliasing, invalid sizes and output
exhaustion. For stream tests, distinguish invalid framing or padding from
entropy changes that legitimately produce a different image.

## CLI reference

The input suffix is matched case-insensitively. Recognized suffixes are
`.i400`, `.i420`, `.i444`, `.png`, and `.bmp`; PNG and BMP can also be
recognized from their signatures when their suffix is not descriptive. The default output is the
sibling path formed by replacing that suffix with `.obu`; for example,
`scene.v1-896x598.i400` writes `scene.v1-896x598.obu`. A content-recognized
image with no recognized suffix has `.obu` appended instead. `-o PATH` and
`--output PATH` override it. `--qindex 1..255` is accepted in the ordinary
form and defaults to 100, exactly like the legacy I400 form. Options may
appear before or after the single input.

Raw planar bytes do not identify their dimensions. With no explicit
`--width W --height H`, geometry is accepted only from:

* exactly one `WIDTHxHEIGHT` token in the basename before the raw suffix; or
* a sibling `manifest.json` whose single top-level `"dimensions": [W, H]`
  applies to an output record whose `"filename"` exactly matches the input
  basename.

If both sources exist, they must agree. Missing, repeated, malformed, or
conflicting metadata is rejected rather than guessed. `--stride S` is
available for explicit or discovered I400 input; otherwise the I400 stride is
the width. The older
`--i400-8 INPUT --width W --height H [--stride S] [--qindex Q] OUTPUT`,
`--constant-128-8x8`, and `--experimental-m4-ac` forms remain supported.

The encoder refuses an output path that names the input, including an
existing hard-link or symlink alias. Existing non-input outputs are replaced
using an exclusive sibling temporary file and atomic rename, so a failed
encode/write preserves the previous output and cleans its temporary file.
Exit statuses are 0 success, 2 command usage, 3 invalid/ambiguous input
metadata or format, 4 input I/O/size failure, 5 recognized but unsupported
input, 6 encoder failure, and 7 output I/O failure.

## Search modes

Quality search defaults to `--search rd`. This is one deterministic,
quality-first search, not a speed preset. `--search bounded` explicitly
selects the previous baseline. It applies scalar DCT_DCT AC
search to luma and chroma transforms in I400, I420, and I444 through 1440
pixels per axis. The production transform set is 4x4, 4x8, 8x4, 8x8, 8x16,
16x8, and 16x16; each chroma transform searches eight low-frequency
positions in the bounded comparator. `--search off` selects DC-only coding.

`--search directional` enables the production predictor-SSE shortlist followed
by deterministic exact DC/vertical/horizontal complete-stream trials for I400,
I420, and I444. `--search directional-exact` bypasses only the prefilter and is
the validator/oracle path. `--search directional-full` adds the reconstruction-
safe 90°..180° classic angular surface: V through D113/D135/D157 to H, including
all legal deltas in that range, with four-tap luma IDIF, linear chroma
interpolation, normative edge filtering, wide-angle mapping, and MRLS=0.
`--search directional-full-exact` exercises all 56 classic joint directional
tokens as a syntax/kernel oracle. The default I400 RD path below has its
own transform-order search, including outward angles.

`--search intra` extends the cardinal surface with luma
Smooth, Smooth-V, Smooth-H, and Paeth throughout the complete 1..1440
production dimension range, including the legacy 8x8 and small-I420 syntax
classes. Complete-stream trials track reconstructed reference availability at
4x4 granularity so optional Smooth endpoints match decoder traversal exactly.

Full-directional color syntax supports all eight base modes and inherited luma
deltas; the exact oracle covers them, while `directional-full` keeps
chroma at DC. Its syntax emits the complete joint mode-set/index/offset
grammar, FSC=0, MRLS=0, and CfL=0.

`--search plane-qdelta` is available for I420 and I444. It trials tied U/V
DC+AC frame deltas `{0,-16,-8,8,16}`, then at most one independently best
U/V pair. Candidates preserve Y exactly, may add at most two bytes relative
to zero delta, and use stable chroma-SSE/rate/magnitude ordering. I400 rejects
this color-only search explicitly.

### Default rate-distortion search

`--search rd` starts with the [block-local search](spec-notes/blocky-m1-rd-transaction.md).
It uses live
block-local writer/CDF/context transactions to combine DC, vertical,
horizontal, Smooth-family, and Paeth luma prediction with skip, DC-only, and
bounded DCT_DCT AC residuals. Color keeps the selected Y decisions while
running nine complete-stream U/V qdelta trials.

For images larger than 64 pixels on either axis, with both axes above 8,
the main path additionally trials a wider residual search against the
complete incumbent. It retains the original output on ties. Eligible
fixed-tree candidates can use deblocking, explicit chroma-from-luma (CfL),
and, for grayscale, primary CDEF and merged Wiener restoration. I400 also
trials 16x16 skip/DC against four 8x8 transforms, with an additional
ADST_ADST pass when the prior broad and mixed-tree passes did not win.
The earlier one-axis I400 pass remains an incumbent. A recursive pass
for all three formats compares both prediction split axes at eligible
16x16 parents and can subdivide either child into independent 8x8 leaves.
It also considers larger seam-based splits and independent UV rectangles.
Prediction splits differ from transform subdivisions: each child can
choose its own mode. Deblocking follows the actual transform boundaries.
I400 retains the intermediate 90 to 180 degree search, then ranks all
56 classic tokens on four reference lines for leaves with both edges.
The best additional predictor competes with the seven ordinary modes.
A joint pass for all three formats also considers blending each nonzero
line with the adjacent line. On 16-aligned color images, directional UV
and Paeth compete with DC and explicit CfL using mode-derived transforms.
UV Smooth and outward 16x16 UV remain excluded. See
[Astra](results.md#joint-prediction-and-secondary-reference-lines)
for eligibility, exclusions and timings.

I400 then reuses prediction decisions for [transform refinement](results.md#priority-3-transform-refinement).
Each 8x8 transform can independently combine DCT, ADST and flip-ADST.
Paeth can also use a one-axis transform. Full identity uses forward skip
coding. Eligible full leaves can trial a native 8x16, 16x8 or 16x16 DCT
with up to 24 diagonal coefficients.

The [ordinary trellis](results.md#priority-4-ordinary-coefficient-trellis)
then refines up to 12 levels on eligible full 8x8 DCT_DCT luma transforms
in I400 and on admitted joint I420/I444 trees. On aligned color pictures
it rebuilds CfL and can spend tile savings on a wider UV search. It keeps
the earlier complete stream unless size and every plane's SSE do not
increase and one strictly improves. This does not enable TCQ or parity hiding.
`--search partition-rd` remains available for the small partition probes.
Tiny color inputs with an axis of
8 pixels or less use the bounded syntax path. `--search off` remains DC-only.

After the [32×32 candidate](results.md#p1-follow-up-32x32-competition),
the [upper pass](results.md#p1-completion-upper-tree-competition) compares
full roots and halves and refines their descendants. It also runs on a
standalone 64×64, 64×32 or 32×64 picture. Rejection preserves the prior
output. `tree_parents32` and `tree_trials32` include both passes.
`tree_trials64` equals `18 * tree_roots64 + 3 * tree_halves64`; the
halves count excludes those already priced within a full root.
`tree_changed32`, `tree_three32`, `tree_changed64` and `tree_vertical64`
describe admitted decisions, not the number of trials.

### Reading the counters

`rd_horizontal_splits` and `rd_vertical_splits` count emitted prediction
splits. `rd_partition_selected` still reports the unsplit 16x16 transform.
`tree_selected` signals an emitted adaptive tree, while `tree_angular`
counts blocks using the angular refinement. `tree_outward` and `tree_mrl1`
through `tree_mrl3` count its outward and nonzero-line choices.
`tree_blended`, `tree_uv_directional` and `tree_uv_paeth` count emitted
blends, chroma directions and chroma Paeth blocks. `tree_tx_hybrid`,
`tree_tx_flip` and `tree_tx_ac16` count emitted mixed DCT/ADST, flipped
and 16x16 AC transforms. `tree_tx_rect` counts non-DCT 8x8 choices on
rectangular leaves; `tree_tx_8x16` and `tree_tx_16x8` count native rectangles.
`tree_tx_wide16` counts 16x16 blocks using more than the initial scan band.
`tree_tx_mixed` counts leaves with different signaled indices.
`tree_tx_vert`, `tree_tx_horiz` and `tree_tx_identity` count one-axis
and full identity transforms. `tree_trellis_trials` counts level trials.
`tree_trellis_blocks` counts changed transforms in the emitted stream;
`tree_trellis_joint` and `tree_trellis_eob` count those changing multiple
levels and the EOB respectively. `tree_trellis_uv` counts emitted wider
chroma search winners, separately from the Y edits. Other `tree_*`
fields describe the recursive candidate even when the incumbent won.
`rd_broad_selected`, `adst_blocks`, `deblock_mask`,
`cdef_strength`, `restoration_units`, and `cfl_blocks` describe emitted tools
where applicable. `rd_candidate_*` counts are trial diagnostics, not proof
of emission. See [quality milestones](results.md#blockiness-and-quality) for the bounded tool surfaces.

## Workspace and input APIs

For the default RD path, pair `enc_ac8x8_query_workspace()` with
`enc_ac8x8_i400_q_workspace()` for I400, or use
`enc_ac8x8_query_yuv8_workspace()` and `enc_ac8x8_yuv8_q_workspace()`
for typed planar images. See [ac8x8.h](../include/encoder/ac8x8.h).
Allocate the requested size and alignment, provide separate output and
reconstruction spans, and keep the input immutable through the call.
Luma and chroma both support AC. The [DC APIs](../include/encoder/m3.h)
below serve as comparators.

The input module provides codec-independent 8-bit I400, I420, and I444
views and exact-size loaders. Each plane has a typed byte span plus
width/height/stride; I420 chroma uses ceil-divided geometry, so odd luma sizes
retain their final chroma row and column. Plane sizes and offsets are checked,
the packed file may contain neither truncation nor trailing bytes, overlapping
caller-provided planes are rejected, and close releases the platform mapping
and clears every borrowed pointer.

The scalable C entry point is `enc_m3_dc_i400_q_workspace()`.
`enc_m3_query_workspace()` returns overflow-checked padded geometry, block and
pixel counts, alignment, and the exact caller-owned workspace size. Short or
misaligned workspaces, reconstruction spans, and stream spans fail without
modifying caller outputs. The older `enc_m3_dc_i400[_q]()` wrappers remain source-compatible with their
64×64 bounded internal arena; larger encoding uses the workspace entry point.
The Linux CLI obtains
workspace, stream, and reconstruction storage from anonymous page mappings;
allocation stays outside the freestanding codec core.

`enc_m3_query_chroma_workspace()` and `enc_m3_dc_yuv8_q_workspace()`
cover 8-bit DC-only I420 and I444 at qindex 1 through 255 for widths and
heights from 1 through 1440. See [chroma geometry and inverse rounding](spec-notes/m3-chroma-8x8.md).

I420 active U/V dimensions are `ceil(width/2) × ceil(height/2)`.
General coded luma axes are `8*ceil(axis/8)`; I420 coded chroma axes are half
those values and I444 coded chroma axes are equal to them. Separate chroma
partition traversal uses that 8-pixel-aligned MI boundary, producing 16×16,
16×8, 8×16, and 8×8 luma-reference leaves. The 8×8 chroma node is
normatively unsignaled. Rectangular transforms use the 32/128 EOB CDF classes,
the max-axis skip context, rectangular inverse scaling, and exact width/height
neighbor spans. All selected prepared-image dimensions, including 896×424,
896×504, 896×598, and 598×896, are admitted.

## Standalone BMP and PNG input module

`include/encoder/image_input.h` exposes a caller-owned, memory-to-memory input
module used by the encoder CLI.
`enc_image_query()` reports exact output and scratch sizes, and
`enc_image_decode()` produces full-resolution planar 8-bit I400 or I444.

BMP support covers Windows DIB size 40 or larger, BI_RGB, top-down or
bottom-up rows, grayscale or color 8-bit indexed input, and 24-bit BGR input,
including four-byte row padding. PNG support validates the
signature, chunks, CRCs, ordering, zlib Adler-32, and accepts non-interlaced
8-bit grayscale, RGB, RGBA, and palette images, all five filters, split IDAT,
and stored/fixed/dynamic DEFLATE. Other depths, interlace, grayscale-alpha,
BMP compression/bitfields, preset dictionaries, and unknown critical PNG
chunks are explicitly unsupported.

Alpha is ignored: RGBA uses RGB and palette transparency does not alter RGB.
The deterministic full-range conversion is
`Y=(54R+183G+19B+128)/256`, `U=128+(-29R-99G+128B)/256`, and
`V=128+(128R-116G-12B)/256`, using C11 truncation toward zero and clipping.
Generated tests cover the supported variants plus truncation, CRC, filter,
DEFLATE, capacity, header, overflow, and unsupported-feature failures. A
prepared 896×896 RGB PNG is decoded when the corpus is present.

## Reference modes and vectors

### M1: constant 8×8 still

```sh
experimental/encoder/build/av2-encoder-experiment \
  --constant-128-8x8 output.obu
```

It generates one deterministic 8×8, 8-bit, I400 Closed Loop Key still whose
64 decoded samples are all 128. Sequence/frame fields, OBU headers and
canonical LEB128 lengths are written from named syntax. Every tile decision is
sent through the forward range writer using CDFs materialized from the
normative AV2 v1.0.0 attachment values listed in `PROVENANCE.md`; no fixture or
complete golden stream is embedded in production code.

The result is 21 bytes with SHA-256
`4c13e82fce9975d573b92b8ca2da25e1fed90308ac6857ec4d2d92dba0268b11`.
Pinned `avmdec` and `build/host-cmake/av2heif-decoder` both accept it and emit
the same 64-byte I400 plane, SHA-256
`1df1b7ce1fd8fcbe20cde61646875e54fe38d8945ea7911afd59e025cc520a68`.

The retained [AVM 8×8 fixture](monochrome-fixtures.md) is a different valid 19-byte stream
(`3fd4a46a30554e31d4fd1da790782ac44008973a809a28d1b52549df191861bc`)
with the same decoded hash. Exact AVM byte reproduction is not required.
The independent Python entropy model now uses normative `EC_PROB_SHIFT=7`,
distinguishes official cumulative from writer-side inverse CDFs, and decodes
the generated `8d80` transcript as `delta_q_abs=1`. Its tests and both compiled
decoder gates pass.

### M2: entropy writer

The M2 validation matrix is frozen in `fixtures/m2-transcript-matrix.json`
and `fixtures/m2-full-streams/manifest.json`. Independent C and Python range
decoder models both check C-writer transcripts for every 2-through-16-symbol
alphabet at update counts 0/15/16/31/32; the native suite additionally covers
all 125 CDF parameter combinations, bypass/tell/finish, split buffers,
carry/`0xff` stress, and capacity failures. Raw range transcripts are not
valid image streams. Separately, six generated complete M1/M3/M4 streams cover
coefficient-free, base/BR/remainder, multi-block adaptation, and AC/sign
syntax; these must decode byte-identically in the recorded AVM reference
`avmdec` (see [provenance](PROVENANCE.md)) and the project decoder.

### M3: DC-only comparator

The active M3 subset accepts arbitrary-pixel raw 8-bit I400 images with each
axis in 1 through 1440:

```sh
experimental/encoder/build/av2-encoder-experiment \
  --i400-8 input.i400 --width 8 --height 8 \
  --stride 8 --qindex 100 --search off output.obu
```

Active samples are edge-extended to complete 8×8 transform blocks for DC
selection, while reported SSE and returned reconstruction are cropped to the
declared frame. AV2's four-pixel boundary grid implies legal rectangle-only prediction leaves.
The scalable path visits 64×64 superblocks row-major and traverses each root
depth first. It reconstructs each leaf's 8×8
transforms in local raster order, persists adaptive CDFs across the tile, and
updates coefficient contexts after every transform. Local dequantization,
inverse-DC reconstruction, clipping, and the compact cropped reconstruction
exactly match both validators.

The color M3 workspace API additionally supports odd and even multileaf I420 and I444
through multiple 64×64 superblocks. Luma and chroma trees are searched and
written in decoder order, with reconstructed-neighbor DC prediction, separate
U/V coefficient and sign contexts, normative U-to-V coupling, tile-persistent
adaptive CDFs and above state, and superblock-row left-state resets. The
validator matrix covers flat and generated non-flat 64×64, 128×64, and
128×128 frames at every q-context boundary.

### M4: original AC experiment

The bounded M4 experiment is an explicit 8×8 DC-plus-vertical-AC mode:

```sh
experimental/encoder/build/av2-encoder-experiment \
  --experimental-m4-ac input.i400 output.obu
```

It searches signed DC and `(1,0)` DCT_DCT levels at qindex 50, emits EOB=2
with normative transform/base/sign syntax, and reconstructs locally. Because
this bounded syntax does not yet emit BR/remainder symbols, both searches are
restricted to the fully encodable nonzero magnitude range 1 through 4. Every
64-byte input therefore produces a valid, possibly lossy stream; no output is
created for input-size or encoder failures. The
canonical rows `128 128 128 129 129 129 130 130` select levels `+3,-2`,
reconstruct exactly, and match both decoders.

For those canonical rows the command emits 21 bytes with SHA-256
`9d84278811a478aaece5b87bf9340e47d1dfd20badc6af0765776840f8d98c15`.
Local C, the recorded `avmdec` and the project decoder reconstruct the exact source,
SHA-256
`fa5e2dc3cd94a1e52711093de4db4bc9d7d1124d86c2c4389534521761edbf93`
(SSE 0, infinite PSNR). This is the first completed AC-stream submilestone,
not full M4.

## Stop/restart boundaries

Record a small golden set, its manifest hashes, gate commands and results
in the [experiment log](log.md). A boundary is restartable when:

- production and tests build from a clean `experimental/encoder/build/`;
- the last passing milestone can be selected with one documented command;
- generated files are either reproducible or listed with exact hashes;
- unfinished code is unreachable behind a default-off feature flag;
- the previous milestone's golden `.obu` hashes still reproduce; and
- the next unimplemented syntax/tool is named with its required oracle.

If a gate fails, revert the active feature to default-off, retain the smallest
reproducer under `fixtures/`, and record `BLOCKED` with expected/actual hashes
and commands. Restart from the last passing milestone, not from an unverified
bitstream. Changes to CDF initialization, range flush, syntax order, transform
rounding, or filtering require rerunning all earlier golden hashes because they
cross subsystem boundaries.

## Explicit non-goals

No decoder refactor, shared codec library, repository build integration,
container output, network access, runtime CPU dispatcher,
assembly-only algorithm, hidden heap, external metric library, or unpinned
oracle is part of this experiment. Promotion outside this directory requires a
separate reviewed project after the experimental gates pass.
