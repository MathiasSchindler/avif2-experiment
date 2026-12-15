# Encoder tools and validation

Run examples from the repository root. Script names refer to
[tools/](../tools/). Build the encoder first; `make -C experimental/encoder test-unit`
also builds the hosted test drivers. Some tools write tracked evidence by
default. Check `--help` and select a scratch output for exploratory runs.
See the [development guide](development.md#build-and-checks) for the full
test suite and [current quality gate](development.md#quality-gate).

## Decoder comparison

`encoder_oracle.py` decodes one experimental raw OBU with the pinned AVM
reference decoder and, by default, this project's decoder. It validates and
normalizes one packed planar frame, hashes both normalized outputs, compares
them byte-for-byte, and appends JSON Lines command logs and metrics.

```sh
python3 experimental/encoder/tools/encoder_oracle.py \
  experimental/encoder/fixtures/avm-v1.0.0-monochrome/constant-128-8x8.obu \
  --width 8 --height 8 --format gray8 \
  --project-decoder build/host-debug/av2heif-decoder
```

Supported canonical formats are `gray8`, `yuv420p8`, `yuv444p8`,
`yuv420p10le`, and `yuv444p10le`. Decoder, work, log, and metrics paths are
configurable; use `--help` for all options. Missing tools, decoder failures,
unexpected output sizes or sample depths, and mismatches return nonzero.
`--reference-only` intentionally omits the project comparison. The 10-bit
formats are for checking reference streams, not inputs to the 8-bit encoder.

Run the unit and existing-fixture smoke test with:

```sh
python3 -m unittest experimental/encoder/tests/test_encoder_oracle.py
```

## Syntax, entropy and generated tables

`m1_syntax.py` is the executable AV2 v1.0.0 raw-bit model for the 8×8
constant-I400 M1 stream. It covers UVLC, ns, LEB128/OBU framing, exact
Sequence Header and CLK frame-header fields, forced partition traversal, and
symbol-decoder initialization/termination. Its focused tests are:

```sh
python3 -m unittest experimental/encoder/tests/test_m1_syntax.py
```

`m1_entropy.py` independently hash-checks the normative v1.0.0 entropy
attachments and decodes the `8d80` prefix. Its probability reduction uses the
normative `EC_PROB_SHIFT=7`, validates `Prob_Inc`, and models both normative
CDF adaptation and the C writer's explicitly inverse-CDF API. Tests round-trip
the native writer's fixed and adaptive golden vectors. The separate AVM
fixture uses a lossless configuration with no delta-Q symbol.

`m2_transcript_matrix.py` runs the native C range writer through four compact
syntax transcripts plus an exhaustive 2-through-16 alphabet matrix at initial
update counts 0/15/16/31/32. It independently decodes them in Python, checks
final adaptive CDF states and per-operation bit positions, and verifies
exact-capacity success plus one-byte-short exhaustion:

```sh
python3 experimental/encoder/tools/m2_transcript_matrix.py
```

The independent decoder in `range_writer_test.c` checks the same exhaustive
alphabet/update-boundary transcript family directly against the writer and
also covers every symbol, all 125 CDF parameter combinations, literals of 0
through 32 bits, split-buffer decoding, carry/`0xff` stress, deterministic
finish, and exact/short/zero capacities. Raw transcripts are intentionally
validated only by these range-decoder models; they are not image bitstreams.

`m2_full_stream_matrix.py` regenerates the tracked M1/M3/M4 streams and checks
them against their manifest. `--write` is the explicit fixture-maintenance
mode and additionally requires the hash-pinned AVM decoder and the
project decoder:

```sh
python3 experimental/encoder/tools/m2_full_stream_matrix.py
python3 experimental/encoder/tools/m2_full_stream_matrix.py --write
```

`syntax_reference.py` independently decodes the freestanding raw and
range-coded helper vectors: UVLC/SVLC, signed literals, ns, subexp with
reference recentering, trailing bits, arithmetic ns, signed literals, and
general coefficient BR/remainder paths. The test exhausts small domains and
all output capacities of compact boundary transcripts:

```sh
python3 -m unittest experimental/encoder/tests/test_syntax_helpers.py
```

`generate_cdf_subset.py` verifies and extracts the exact AV2 v1.0.0 normative
CDF subset for partition, prediction, filter, transform and coefficient syntax. It emits the
tracked `src/normative_cdfs.inc`; production builds never read the
attachments. Reproduce or verify it with:

```sh
python3 experimental/encoder/tools/generate_cdf_subset.py
python3 experimental/encoder/tools/generate_cdf_subset.py --check
```

## Transform and reconstruction models

`m3_dc_model.py` is the executable 4x4/8x8 grayscale DC forward model. It
implements qindex lookup/dequantization, the normative local inverse,
prediction/clipping, canonical coefficient search, DC-only symbol transcripts,
selected CDF rows, lossless WHT/IDTX checks, and constant/ramp vectors:

```sh
python3 experimental/encoder/tools/m3_dc_model.py --vectors
python3 experimental/encoder/tools/m3_dc_model.py --transcript -21 8 255
```

`m3_q_sweep.py` runs the locked generated/prepared-crop qindex ladder, requires
exact local/AVM/project reconstruction parity, and writes aggregate JSON whose
SSE cannot increase as qindex decreases:

```sh
python3 experimental/encoder/tools/m3_q_sweep.py
```

`m3_multileaf_cdf_model.py` freezes every adaptive transform-partition and
DC-coefficient CDF transition for representative 17..64 non-flat I400 frames.
It models decoder-style coefficient neighbor state after every 8x8 transform,
all four frame base-q CDF banks, all-zero transforms, and the second-transform
divergence inside a 16x16 prediction leaf. The tracked probe report also locks
pinned AVM bitstream/output hashes:

```sh
python3 experimental/encoder/tools/m3_multileaf_cdf_model.py --vectors
python3 -m unittest \
  experimental/encoder/tests/test_m3_multileaf_cdf_model.py
```

`m3_edge_coeff_model.py` isolates the 17x17 8x16, 16x8, and 8x8 boundary
leaves across qindex 1, 90, 91, 100, 141, 191, and 255. It freezes exact
coefficient CDF transitions and reconstruction updates. Its probe matrix
requires local reconstruction, pinned AVM, and the project decoder to agree on
all 14 cases and records that the corrected production path is enabled:

```sh
python3 experimental/encoder/tools/m3_edge_coeff_model.py --vectors
python3 experimental/encoder/tools/m3_edge_coeff_model.py \
  --probe experimental/encoder/build/m3-edge-coeff-probes
python3 -m unittest \
  experimental/encoder/tests/test_m3_edge_coeff_model.py
```

`m3_large_partition_model.py` independently composes the verified
rectangle-only partition tree with leaf-local 8x8 transform visitation,
reconstructed-neighbor prediction, coefficient/DC-sign contexts, source edge
extension, inverse DC reconstruction, coded-canvas crop, and decoder-visible
sample commits. Frozen odd/rectangular/square vectors expose the historical
32x32 global-raster level-order mismatch:

```sh
python3 experimental/encoder/tools/m3_large_partition_model.py \
  --width 32 --height 32 --reconstruction
python3 -m unittest \
  experimental/encoder/tests/test_m3_large_partition_model.py
```

`m3_multisuperblock_model.py` extends the frozen transform order across
row-major 64x64 roots and records boundary-rounded coverage plus left-context
row epochs:

```sh
python3 experimental/encoder/tools/m3_multisuperblock_model.py \
  --width 896 --height 424
```

`m4_ac_model.py` extends the executable model to an 8x8 DCT_DCT block with
DC plus scan-position-1 AC, including the normative scan, inverse transform,
canonical forward search, and EOB/base/BR/sign transcript:

```sh
python3 experimental/encoder/tools/m4_ac_model.py --transcript
```

`obu_inspect.py` independently parses canonical ULEB128 length prefixes and
AV2 OBU headers. Add `--bits` to include each payload as MSB-first bit groups:

```sh
python3 experimental/encoder/tools/obu_inspect.py --bits input.obu
```

## M3 benchmark

`m3_boundary_partition_transcript.py` reproduces the private 8x8 boundary
context mismatch, models every partition/mode/transform/flat-coefficient CDF
and range transition, and probes pinned AVM plus the project decoder across
the 24/32/40/48/56/64 flat and non-flat classes.

`m3_benchmark.py` orchestrates the locked gray-image M3 suite, both decoders,
integer distortion metrics, optional reconstruction parity, timing, and JSONL
reporting. See the [benchmark guide](m3-benchmark.md).

`m3_prepared_corpus.py` derives and checks the complete 28-preparation image
inventory from `images/recipes/prepared-lock.json`. It deterministically picks
the smallest full I400 preparation for each of the 14 sources and runs each
image twice. All selected dimensions (896x424 through 896x896, with either
axis at most 896) must encode; any `expected_blocked`, `blocked`, or `error`
status fails the gate. Both OBU hashes must match and local, pinned-AVM, and
project reconstruction hashes, SSE/PSNR, and timings are mandatory. This does
not claim arbitrary dimensions or chroma support.
