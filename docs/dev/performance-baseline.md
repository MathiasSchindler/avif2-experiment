# Native decoder performance baseline

Measured on 2026-11-03 at `b7cd879aab6291efa9d194e330e8c44ca72c49d2`.
This is a local performance investigation, not a new capability or release gate.
That investigation did not change production decoder code or default build
flags. The later A3 and A4 sections record integrated implementations against
their own matched baselines.

## Conclusions

1. **Start with GDF for ordinary lossy photographs.** It accounts for roughly
   44-67% of sampled execution in the representative 8-bit photographs.
   A portable C locality/reuse prototype improved whole-decode speed by
   1.34-1.62x on the three matched Baya formats.
2. **There is not one bottleneck for every stream.** Lossless photographs and
   coefficient-heavy 10-bit fixtures move the cost toward range decoding,
   coefficient scanning, and inverse transforms.
3. **Test `-O3` as a separate build decision.** With no source changes or
   architecture-specific flags, its median per-case speedup was 1.15x across
   the 88 photographic cases. It is not equally beneficial everywhere.
4. **Do not globally enable the scan-table prototype.** It helped the
   coefficient-heavy 10-bit I444 case by 1.16x, but slowed several photographs
   by 2-4%. Its applicability needs refinement.
5. **Do not start by rewriting allocation or parsing for large photographs.**
   Their profiles are dominated by pixel kernels. Setup does matter for tiny
   images, and process startup overwhelms their actual decode time.

## Method and coverage

- Apple M4 Max, ARM64, 16 logical CPUs, 64 GiB RAM; macOS 27.2 (26B123).
- Homebrew Clang 22.1.8. The baseline uses the normal freestanding core flags:
  `-O2 -ffreestanding -fno-builtin -fno-stack-protector -fno-unwind-tables
  -fno-asynchronous-unwind-tables -ffunction-sections -fdata-sections -nostdinc`,
  strict C11 warnings, and the repository include paths. Debug information was
  added with `-g`; diagnostics remained disabled.
- Single-threaded, hosted native execution. No sanitizer instrumentation,
  explicit SIMD, `-march=native`, LTO, or AVM code was added.
- The harness includes the existing POSIX frontend with its `main` renamed and
  calls its actual [raw OBU decode pipeline](../../src/platform/posix/decoder.c#L106).
  Input is read once before timing. Parsing, workspace/output allocation,
  workspace initialization, reconstruction, filtering, final planar copying,
  and workspace/output release are included in every iteration.
- One untimed warm decode writes verification output. Every output is checked
  against its recorded SHA-256; locked encoded inputs and manifests are checked
  too. Output pixels are also consumed during timed iterations.
- Adaptive power-of-two batches run for at least 30 ms, followed by five
  measured batches per case. Reported times are medians, in milliseconds per
  image. MPix/s counts **visible luma pixels**, not total YUV samples.
  Each sample is a batch total divided by its iteration count; reported
  min/max values are batch-average ranges, not individual-image tail latency.
- Cases run serially in a deterministic shuffled order. Median within-case
  `max/min - 1` was 1.43%; the largest was 14.89%. Median wall/process-CPU time
  ratio was 1.00008. This is a normally scheduled machine, not an isolated
  laboratory or a cold-cache/disk benchmark.

All **179 cases** decoded with the expected output:

| Corpus | Cases |
|---|---:|
| Pinned photographic 8-bit references | 88 |
| Pinned AVM-default 8-bit references | 28 |
| Synthetic 10-bit references | 46 |
| Spatial/profile feature fixtures | 16 |
| Retained current-oracle Baya regression | 1 |

Pinned photographic/default references use AVM
`966a7d7cd6fcf60360caf5dc413b2aeeb65e144d`.
The separate retained current-oracle fixture is measured as its own case,
not treated as the same encoded stream.

The [complete baseline CSV](performance-baseline.csv) records every case,
format, dimensions, encoded size, median/range, throughput, and leaf counts.
QP denotes an encoder setting/recipe label where available, **not necessarily
the bitstream's base qindex**.

### Coverage limitations

The 8-bit photographs cover 896- and 1440-long-edge preparations, up to
1440x1440. Photographic I400/I444 cases use the 896 preparation.
The 10-bit corpus is synthetic: 16x16, 17x15, 65x63, and 96x80.
There are no large photographic 10-bit measurements here; do not infer their
throughput by comparing these tiny fixtures with 8-bit photographs.
No 12-bit, video/inter-frame, cross-platform, peak-RSS, or energy claims are made.
The public container/query/binding API and preview generation are not part of
the core OBU timing.

## Baseline timings

These are ranges of **case medians**, not measurement error bars.

| Format | Corpus used in this row | Cases | Decode range, ms | Median MPix/s |
|---|---|---:|---:|---:|
| 8-bit I400 | Photographic | 14 | 36.729-140.873 | 6.75 |
| 8-bit I420 | Photographic | 60 | 44.755-419.593 | 6.14 |
| 8-bit I444 | Photographic | 14 | 66.452-229.509 | 4.08 |
| 10-bit I420 | Synthetic | 25 | 0.026-1.263 | 8.33 |
| 10-bit I444 | Synthetic | 21 | 0.049-2.840 | 3.70 |

The other 45 cases are in the complete CSV. Selected examples:

| Case | Visible size | Decode, ms |
|---|---:|---:|
| Baya, I400, QP152 | 896x598 | 74.966 |
| Baya, I420, QP152 | 896x598 | 87.785 |
| Baya, I444, QP152 | 896x598 | 114.169 |
| Baya, I420, QP96 | 1440x960 | 207.045 |
| Pitti ceiling, I420, QP152 | 1440x1440 | 419.593 |
| PC-Wiener restoration fixture | 896x598 | 113.636 |
| Nonuniform multi-tile-group fixture | 320x320 | 20.863 |
| High-detail 10-bit I420, QP128 | 96x80 | 1.263 |
| High-detail 10-bit I444, QP128 | 96x80 | 2.840 |
| Filtered boundary 10-bit I420, QP128 | 65x63 | 0.587 |

### What the comparisons establish

- Across 14 matched source/size/QP triplets, median I400/I420 time ratio is
  **0.837**, and I444/I420 is **1.370**. Monochrome does not remove most of the
  work because the dominant GDF processing is on luma. I444 increases chroma
  filtering/reconstruction cost; it does not double every stage.
- Baya 896 I420 QP96 is 27,884 encoded bytes and takes 87.693 ms; QP152 is
  5,454 bytes and takes 87.785 ms. Fewer compressed bytes alone do not predict
  faster decoding when pixel filtering dominates.
- Pastel-chalks 896 I420 QP0 takes 76.276 ms versus 86.909 ms at QP255.
  The QP0 profile is entropy-heavy and has no sampled GDF/CDEF work. This is
  why a higher-quality/larger stream is not automatically slower.
- Across 28 matched default-versus-photographic recipe pairs, the median time
  ratio is 0.997, with individual ratios 0.863-1.096. There is no systematic
  large default-recipe penalty in this retained corpus. This does not isolate
  the cost of any one encoder tool.

## Where execution time goes

Twelve sustained baseline runs were sampled for five seconds each with
`/usr/bin/sample PID 5 1 -file OUTPUT`, totaling **51,018 main-thread samples**.
The following are approximate **self/top-of-stack** shares, not overlapping
inclusive call-tree percentages. Small functions below the profiler's
five-sample listing threshold are omitted. Optimized inlining and incomplete
unwind information limit attribution; use these as priorities, not exact
instruction-level accounting.

| Stream | GDF | CDEF block | 1D inverse transform | Coeff. scan | Range functions |
|---|---:|---:|---:|---:|---:|
| Baya 1440 I420 QP96 | 54.5% | 15.1% | 12.3% | 0.9% | 3.9% |
| Baya 896 I400 QP152 | 67.3% | 14.2% | 9.3% | 0.2% | 0.7% |
| Baya 896 I444 QP152 | 43.8% | 29.4% | 13.3% | 0.2% | 0.7% |
| Pitti 1440 I420 QP152 | 47.6% | 14.6% | 13.6% | 2.1% | 4.8% |
| Pastel 896 I420 QP0 | not listed | not listed | 0.3% | 8.2% | 41.7% |
| Pastel 896 I420 QP255 | 58.7% | 20.9% | 13.3% | not listed | not listed |
| High-detail 10-bit I420 | not listed | not listed | 15.4% | 11.2% | 34.9% |
| High-detail 10-bit I444 | not listed | not listed | 29.4% | 18.7% | 31.2% |
| Boundary 10-bit I420 | 74.4% | not listed | 12.4% | 0.2% | 1.3% |
| PC-Wiener fixture | 41.0% | 14.6% | 14.7% | 0.1% | 0.8% |
| Nonuniform tile groups | 49.2% | 15.4% | 15.7% | 0.7% | 3.4% |
| Tiny 10-bit I420 QP148 | not listed | not listed | 23.7% | 4.0% | 12.2% |

Additional profile-specific observations:

- PC-Wiener filtering and classification consume another 10.3% and 5.5% of
  their fixture's samples. It matters when enabled, but is not the first
  optimization for the ordinary photographic corpus.
- Tiny 10-bit I420 spends 8.5% in CDF initialization and 6.5% in memory fill;
  setup is meaningful there.
- Lossless Pastel spends 9.3% in memory fill/copy combined. Corresponding
  shares in the sampled lossy photographs are approximately 0.5-1.5%.
- Neither compressed-file I/O nor PNG encoding is present in these profiles.
  They cannot explain the measured core-kernel hotspots.

## Isolated experiments

Each variant decoded all 179 cases with the same expected output hashes:
**716 successful image/hash checks including the baseline**.
The GDF variant also passed the existing
[filter unit suite](../../tests/filter_unit.c), including U16, stripe sources,
control maps, and alias validation. The scan prototype passed 73,548 direct
old/new comparisons, including rectangular, non-table, and out-of-range scans.
These are experimental checks, not a substitute for the full release gates.

Ten selected cases were then repeated in three deterministic shuffled,
interleaved passes across all four binaries, with three measured batches per
pass: **nine measurements per case/variant**. Each batch targets at least
15 ms, or one complete decode for slower images.
The [experiment CSV](performance-experiments.csv) records medians, ranges,
and speedups. These repeated timings deliberately replace the earlier
unpaired matrix numbers when discussing individual improvements.

| Case | Baseline, ms | GDF locality/reuse, ms | GDF speedup | Scan-table speedup | O3-core speedup |
|---|---:|---:|---:|---:|---:|
| Baya I400 | 75.891 | 46.992 | 1.62x | 0.96x | 1.16x |
| Baya I420 | 88.635 | 59.419 | 1.49x | 0.97x | 1.15x |
| Baya I444 | 116.065 | 86.425 | 1.34x | 0.98x | 1.14x |
| Pitti I420 | 422.596 | 311.888 | 1.35x | 0.98x | 1.15x |
| Lossless Pastel I420 | 77.241 | 77.171 | 1.00x | 1.06x | 1.02x |
| High-detail 10-bit I420 | 1.291 | 1.339 | 0.96x | 1.07x | 1.04x |
| High-detail 10-bit I444 | 2.805 | 2.902 | 0.97x | 1.16x | 1.08x |
| Filtered boundary 10-bit I420 | 0.582 | 0.309 | 1.89x | 1.02x | 1.23x |
| Tiny 10-bit I420 | 0.031 | 0.030 | 1.00x | 1.04x | 1.12x |
| PC-Wiener fixture | 113.529 | 88.211 | 1.29x | 0.96x | 1.13x |

Speedup is baseline time divided by variant time; **below 1.0 is a regression**.
The variants were tested independently; their speedups must not be multiplied
to predict a combined result.

### GDF: the strongest measured portable opportunity

This section records the original isolated prototype; see
[A4's integrated results](#a4-filter-staging-and-gdf-implementation) below for
the completed parity, resource, and non-GDF control checks.

In [the GDF block kernel](../../src/decoder/internal/gdf_kernel.inc), one 4x4 output block
repeatedly resolves the same nearby samples, tile bounds, and stripe-specific
choice between CDEF and deblocked input.

The prototype:

1. Materializes the exact 16x16 source neighborhood once, using the existing
   boundary/stripe resolver.
2. Uses that local array for gradients and symmetric kernel taps.
3. Retains the 16 class-region directional gradient sums rather than
   recomputing them for each output pixel.

At source level this reduces boundary-resolved sample queries from 1,024 to
256 per block and directional 4x4 sum evaluations from 80 to 16. There are no
intrinsics, new global mutable state, allocations, or changed rounding rules.
The separate U8/U16 scaling remains intact.

Tradeoffs and unresolved work:

- Clang's static stack-usage report grows from 528 to 800 bytes for the U8
  block kernel and from 544 to 1,040 bytes for U16. This is per-function stack,
  not a measurement of total thread peak stack.
- The high-detail 10-bit cases, which had no listed GDF samples, nevertheless
  regress by about 3.5-3.7% in interleaved runs. The cause is **not established**;
  do not call the prototype universally beneficial or blame code layout
  without further evidence.
- Before integration, resolve those regressions and run the complete
  diagnostics-on/off, malformed-input, stack/resource, and filter parity gates.
  Tile boundaries, odd visible crops, stripe source selection, and aliases
  must retain their current behavior.

### Coefficient scanning: selective, not universal

[The diagonal scan helper](../../src/decoder/coeff_context.c#L14) walks from
diagonal zero for each requested scan index. Coefficient parsing invokes it
repeatedly, which becomes expensive for dense blocks.

A prototype substitutes immutable tables for the 16 combinations of
4/8/16/32 coefficient widths and heights, retaining the original fallback.
The position values occupy 7,200 bytes, plus a small offset table and dispatch.
The 10-bit high-detail I444 improvement is real in the interleaved run, but
the generic dispatch/table tradeoff is unfavorable for several photographic
and restoration cases.

Next investigate a scan iterator or per-transform selected scan pointer,
retaining cheap paths for early indices, column scans, and linear scans.
Do not repeatedly rediscover geometry in the innermost coefficient loop.
Preserve unsupported/out-of-range helper behavior rather than removing
validation to manufacture a speedup.

### Compiler settings

The O3 experiment changes only the core optimization level; its frontend
stays at O2. In the full matrix, median per-case speedups are 1.15x for the
photographic suite and 1.11x for the synthetic 10-bit suite.
The Mach-O `__TEXT` segment grows from 770,048 to 835,584 bytes
(65,536 bytes, approximately 8.5%; segment sizes include alignment).
This is a speed/size decision to validate separately, not a reason to enable
unsafe arithmetic flags or replace the size-oriented freestanding targets.

## Further opportunities identified at the baseline

The following are **hotspot-backed proposals, not measured speedup claims**:
the A3 and A4 implementation results below supersede their corresponding
baseline priorities.

| Priority | Work | Evidence and approach | Portability / risk |
|---|---|---|---|
| 1 | Finish GDF locality/reuse | Measured large wins above; resolve unaffected-path regressions and stack tradeoff first | Portable C; medium integration risk |
| 2 | Evaluate O3 for the hosted speed-oriented build | Measured benefit with no decoder source changes; retain explicit size-oriented configurations | Compiler optimization, not ISA-specific source; low-medium risk |
| 3 | Specialize CDEF's interior kernel | 14-29% of photographic samples; hoist direction offsets and damping/strength adjustment, skip zero-strength tap families, separate interior from boundary handling | Portable C; medium risk around tiles, clipping, and in-place semantics |
| 4 | Improve dense/sparse inverse transforms | `recon_transform_1d` is 9-16% on sampled photographs and up to 29% on high-detail 10-bit; select fixed kernel/size once, improve matrix access, then consider exact sparse/DC kernels | Portable C first; high arithmetic/rounding risk |
| 5 | Optimize range normalization/refill for entropy-heavy streams | Range functions are 31-42% on the dense/lossless cases; replace repeated log2 shifting and per-bit span rescans with bounded log2 and a byte/word refill path | Portable fallback plus optional compiler builtins; high truncation/state risk |
| 6 | Refine scan reuse | 8-19% scan shares in dense/lossless cases; measured selective wins, but generic lookup regresses photographs | Portable; medium risk and modest read-only data cost |
| 7 | Reduce setup/reset work for tiny images or dense lossless blocks | CDF initialization and memory fill are visible there, not a dominant large-photo cost | Portable; preserve all initialized-state and ownership guarantees |
| Later | SIMD and parallel filtering | GDF/CDEF/transform kernels remain natural candidates after eliminating redundant work; no SIMD or multithread speedup measured here | ISA-specific implementation or portable scheduling with halo/dependency care |

Supporting code facts:

- [CDEF's constraint helper](../../src/decoder/cdef.c#L252) derives the
  damping adjustment from strength; its tap path also checks boundaries for
  every neighbor. Hoisting must preserve zero-strength and min/max rules.
- [The inverse transform](../../src/decoder/inverse_transform.c#L688) uses
  dense size-by-size integer matrix products. Whole-block all-zero bypasses
  already exist: simply proposing another zero-block shortcut would duplicate
  existing work. Sparse/DC improvements must account for secondary transforms
  and exact intermediate rounding/clamping.
- [Range decoding](../../src/decoder/range.c#L20) obtains input one bit at a
  time, locating the source span afresh. Baseline ARM64 disassembly confirms
  that normalization also retains a repeated shift/branch log2 loop; it was
  not automatically converted to a count-leading-zeros instruction.
  Refilling must preserve tell/available-bit accounting, span boundaries,
  truncation, and fail-closed error behavior. Do not remove CDF checks.

For scale, if GDF is 55% of a decode and its kernel becomes twice as fast,
Amdahl's law predicts only about **1.38x overall**, not 2x.
After a GDF improvement, reprofile: CDEF and inverse transforms become larger
fractions of the remaining time.

## CLI startup and output are separate costs

Seven fresh subprocesses per case/output mode, warm filesystem cache, normal
buffered writes, no `fsync`. Times include parent-side launch/wait overhead,
input reading, decoding, and output writing. Raw outputs were hash-checked;
PNG outputs were checked for dimensions and repeatability.

| Case | In-process decode, ms | Raw CLI median, ms | PNG CLI median, ms |
|---|---:|---:|---:|
| Odd I400, 17x15 | 0.073 | 5.786 | 5.606 |
| Baya I420, 896x598 | 87.785 | 91.878 | 99.733 |
| Baya I444, 896x598 | 114.169 | 123.914 | not measured |
| Pitti I420, 1440x1440 | 419.593 | 417.633 | not measured |
| High-detail 10-bit I420, 96x80 | 1.263 | 9.768 | unsupported |
| High-detail 10-bit I444, 96x80 | 2.840 | 9.503 | unsupported |

Tiny images are overwhelmingly process-bound when run one file per CLI
invocation. A batch or long-lived host can avoid that startup cost, without
claiming a faster entropy decoder. PNG adds conversion/encoding work that is
not part of OBU decoding. Do not subtract timings from separate runs to infer
an exact fixed overhead: the small negative Pitti difference demonstrates
normal between-run variability.

## Reproduction

The accompanying local evidence bundle contains the harnesses, experimental
sources/generator, complete JSON samples, profiles, and this run's environment
metadata. Extract it to a scratch directory and run commands from the
repository root at the recorded revision. It is research tooling, not a new
production frontend or a supported benchmark API.

For the baseline, with `EVIDENCE` set to the extracted directory:

```sh
flags='-std=c11 -Wall -Wextra -Wpedantic -Werror -pipe -O2 -g -ffreestanding -fno-builtin -fno-stack-protector -fno-unwind-tables -fno-asynchronous-unwind-tables -ffunction-sections -fdata-sections -nostdinc -Iinclude -Isrc -Isrc/shared'
make -j4 NATIVE_BUILD_DIR=build/performance-o2 FREESTANDING_CFLAGS="$flags" decoder
clang -std=c11 -Wall -Wextra -Wpedantic -Werror -O2 -g \
  -Iinclude -Isrc "$EVIDENCE/perf_decode.c" \
  build/performance-o2/libav2heif-core.a -o build/performance-o2/perf-decode
python3 "$EVIDENCE/perf_matrix.py"
python3 "$EVIDENCE/perf_profiles.py"
python3 "$EVIDENCE/perf_cli.py"
```

For the isolated variants, the bundle also provides
`sh "$EVIDENCE/perf_build_variants.sh"` (forces recompilation), followed by:

```sh
for variant in gdf scan o3; do
  python3 "$EVIDENCE/perf_matrix.py" \
    "build/performance-$variant/perf-decode" "performance-$variant"
done
python3 "$EVIDENCE/perf_paired.py"
```

Use fresh build directories when changing flags; the object rules do not
track every flag change. Do not run `make clean` between building and measuring:
it removes these performance build directories while preserving AVM oracles.
All experiments and timings should remain serial to avoid CPU contention.

## A3 entropy-loop implementation

A3 implements the normalization/refill priority above, compared against A2
(`369db20`). The historical baseline and prototype measurements above are
unchanged; these are new matched measurements, not comparisons between runs
made at different revisions or with different optimization flags.

The implementation adds bounded byte-chunk input extraction, contiguous range
refills, batched bypass input with exact scalar exhaustion behavior, fused CDF
validation/search, and a checked binary-CDF path. CDF checks remain enabled in
production. Range normalization uses the shared floor-log2 helper's guarded
compiler builtin, with defined zero handling and the existing portable C
fallback. ARM64 disassembly confirms a leading-zero instruction replaces the
original repeated shift loop. The first byte-chunk/CDF-fusion version alone
showed no measurable whole-image gain; the results below include the subsequent
normalization and common-case refinements.

### Matched method

- Same Apple M4 Max and Clang 22.1.8, normal freestanding `-O2` core flags,
  diagnostics disabled. No LTO, explicit SIMD, architecture-specific flags,
  threading, or changes to the default optimization level.
- The harness calls the actual shared raw-OBU CLI decode service. Input loading
  is outside timing; parsing, allocation, initialization, entropy decoding,
  reconstruction, filters, planar copying, and release are inside it. No CLI
  subprocess startup or output-file writing is timed.
- One warm decode, calibration for at least 30 ms, and seven measured batches
  per process. Nine paired rounds alternate before/after and after/before,
  using the same deterministically shuffled case order within each pair.
  Measurements run serially without concurrent builds or tests.
- Times below are medians of the nine per-process batch medians. Speedup is
  the median of the nine paired before/after ratios, so it need not equal the
  ratio of the two displayed medians. Intervals are approximate 95% percentile
  bootstrap intervals from 5,000 resamples of the paired ratios, not latency
  bounds or cross-machine guarantees.
- Both binaries produce the recorded pixel SHA-256 for each measured case
  before timing. Complete subsequent regression checks preserve all 179 raw
  hashes, 176 admitted canonical public-API hashes, and 14 CLI contracts in
  both diagnostic configurations, alongside sanitizer suites and fuzzing.

### Whole-decode results

| Case | Before, ms | After, ms | Paired speedup | Approx. 95% interval |
|---|---:|---:|---:|---:|
| Pastel, 896 I420 QP0 (lossless) | 75.643 | 65.267 | 1.156x | 1.146-1.164x |
| Pastel, 896 I420 QP48 | 76.234 | 66.193 | 1.149x | 1.140-1.151x |
| High-detail 10-bit I420, 96x80 QP128 | 1.293 | 1.139 | 1.136x | 1.092-1.171x |
| High-detail 10-bit I444, 96x80 QP128 | 2.808 | 2.553 | 1.100x | 1.074-1.108x |
| Baya, 896 I420 QP152 | 86.816 | 83.883 | 1.035x | 1.031-1.055x |
| Baya, 896 I444 QP152 | 114.323 | 108.665 | 1.051x | 1.050-1.059x |
| Pastel, 896 I420 QP255 | 86.217 | 82.823 | 1.043x | 1.038-1.044x |
| Baya, 1440 I420 QP96 | 207.399 | 196.799 | 1.055x | 1.048-1.059x |

These establish a measurable whole-image benefit on the lossless/high-bitrate
and coefficient-heavy cases, without a measured regression in the selected
filter-heavy controls. They do not measure the individual contribution of each
source change, establish the speed of the portable fallback on other compilers,
or imply the same gain across the whole corpus. GDF/CDEF/transform work remains
unchanged and is still important for ordinary lossy photographs.

## A4 filter-staging and GDF implementation

A4 implements the GDF locality/reuse priority, constant-time disjoint-plane
overlap rejection, and active-stage routing, compared against A3 (`8b3dd19`).
The historical prototype numbers above remain unchanged; these measurements
use the final implementation, including compatibility snapshots for accepted
U8 aliases.

The shared typed GDF kernel resolves each block's exact 16x16 neighborhood
once and retains 16 directional class-region sums. This reduces sample
resolver calls from 1,024 to 256 and directional sum evaluations from 80 to 16
per 4x4 block, preserving boundary/stripe selection and integer arithmetic.
The coordinator bypasses redundant inactive-stage copies while preserving
immutable pre-CDEF sources. Checked standalone filter behavior, U16 overlap
rejection, workspace capacities, admission, and final coded-plane ownership
are unchanged. Reserved stage buffers are not compacted.

### Matched method

- Same Apple M4 Max, Clang 22.1.8, diagnostics-disabled freestanding `-O2`
  core, shared raw-OBU decode service, and timing boundary as A3 above.
  No LTO, explicit SIMD, architecture-specific flags, threading, or default
  compiler-setting changes.
- One warm decode, calibration for at least 30 ms, and seven measured batches
  per process. Nine deterministically shuffled paired rounds alternate
  before/after order. Builds, tests, and measurements run without contention.
- Times are medians of process batch medians; speedups are medians of paired
  ratios, not necessarily ratios of displayed times. Approximate 95%
  percentile bootstrap intervals use 5,000 paired resamples.
- Pixel hashes match before timing. Complete regression gates preserve all
  179 raw hashes, 176 canonical public query/decode hashes through native and
  full-LTO frontends, and 14 CLI contracts in both diagnostic configurations.
  Both complete sanitizer/fuzz suites and the 4,096-byte production frame
  ceiling pass; the native maximum remains 3,760 bytes.

### Whole-decode results

| Case | Before, ms | After, ms | Paired speedup | Approx. 95% interval |
|---|---:|---:|---:|---:|
| Pastel, 896 I420 QP0 (lossless) | 66.2430 | 65.5680 | 1.009x | 1.007-1.012x |
| Pastel, 896 I420 QP48 | 69.0360 | 64.8640 | 1.030x | 1.020-1.049x |
| High-detail 10-bit I420, 96x80 QP128 | 1.2038 | 1.1491 | 1.021x | 1.013-1.060x |
| High-detail 10-bit I444, 96x80 QP128 | 2.6093 | 2.6370 | 1.001x | 0.980-1.014x |
| Baya, 896 I420 QP152 | 85.0250 | 52.3270 | 1.611x | 1.600-1.621x |
| Baya, 896 I444 QP152 | 111.1100 | 76.9620 | 1.413x | 1.410-1.439x |
| Pastel, 896 I420 QP255 | 83.0220 | 51.1530 | 1.622x | 1.617-1.632x |
| Baya, 1440 I420 QP96 | 199.8610 | 129.2830 | 1.568x | 1.532-1.585x |
| Baya, 896 I400 QP152 | 74.4780 | 42.3280 | 1.765x | 1.732-1.768x |
| PC-Wiener fixture | 109.4280 | 80.3470 | 1.359x | 1.351-1.366x |
| Filtered boundary 10-bit I420 QP128 | 0.5913 | 0.2857 | 2.063x | 2.052-2.073x |

### Additional non-GDF controls

The original isolated prototype regressed the high-detail controls by roughly
3.5-3.7%, without an established cause. The integrated version was therefore
checked in **21 additional paired rounds** using the same method:

| Case | Before, ms | After, ms | Paired speedup | Approx. 95% interval |
|---|---:|---:|---:|---:|
| Pastel, 896 I420 QP0 (lossless) | 69.0140 | 69.0620 | 1.000x | 0.998-1.002x |
| Pastel, 896 I420 QP48 | 69.9390 | 68.2730 | 1.023x | 1.021-1.025x |
| High-detail 10-bit I420, 96x80 QP128 | 1.2370 | 1.2180 | 1.017x | 1.006-1.023x |
| High-detail 10-bit I444, 96x80 QP128 | 2.7335 | 2.6993 | 1.009x | 1.005-1.024x |

The prototype's non-GDF regression does not reproduce here: lossless remains
flat, while the other controls show small gains. Absolute times differ
between runs, so compare only paired ratios within each experiment. These
results establish whole-decode gains for the selected filter-heavy cases,
not the isolated contribution of each change, a universal corpus speedup,
or performance guarantees on other machines or compilers.

## A5 parallel execution

A5 extends the existing injected `Av2hExecution` interface to independent
filter ranges and tile waves. These measurements compare A4 (`cdbf571`)
against A5, without changing optimization flags, admission, or pixel output.

### Matched method

- Same Apple M4 Max and Clang 22.1.8, diagnostics-disabled freestanding
  `-O2` core, without LTO, explicit SIMD, or architecture-specific flags.
  The shared raw-OBU CLI service includes parsing, caller allocations,
  initialization, reconstruction, filters, output copying, and release.
  Input loading, process startup, and file writing are outside timing.
- A persistent test pthread executor supplies widths 2, 4, and 8. Pool
  creation/destruction is outside timing; dispatch/barriers and optional
  tile arena allocations are inside. This measures the execution interface,
  not a new platform backend or an end-user CLI threading switch.
- One warm decode, calibration for at least 30 ms, seven measured batches
  per process, and nine deterministically shuffled paired rounds. Variant
  order reverses on alternating rounds; builds/tests do not run concurrently.
  Times are medians of batch medians. Speedups are medians of paired
  A5-serial/parallel ratios, not necessarily ratios of displayed medians.
- All 179 recorded pixel hashes and real 2/4/8-thread corpus comparisons pass
  before timing. Native/full-LTO canonical hashes, container sizes, exact
  rejections, and CLI contracts match in both diagnostic configurations.

### Whole-decode scaling

| Case | A5 serial, ms | 2 threads, ms | 4 threads, ms | 8 threads, ms | Paired speedup, 2 / 4 / 8 |
|---|---:|---:|---:|---:|---:|
| Baya, 896 I420 QP152 | 54.421 | 37.141 | 29.416 | 25.671 | 1.463 / 1.852 / 2.120x |
| Baya, 896 I444 QP152 | 80.361 | 54.492 | 43.113 | 37.542 | 1.474 / 1.860 / 2.146x |
| PC-Wiener fixture | 82.946 | 57.604 | 46.294 | 40.803 | 1.440 / 1.795 / 2.038x |
| Two uniform tiles, 320x320 | 5.632 | 3.452 | 3.575 | 3.592 | 1.632 / 1.570 / 1.566x |
| Four tiles/filter boundaries, 320x320 | 13.570 | 8.120 | 5.513 | 4.228 | 1.672 / 2.450 / 3.212x |

Approximate 95% percentile bootstrap intervals (5,000 paired resamples) for
the eight-thread speedups are respectively **2.095-2.123x**,
**2.132-2.153x**, **2.022-2.049x**, **1.544-1.595x**, and
**3.187-3.221x**. The two-tile case's two-thread interval is
**1.609-1.673x**. It has only two independent tiles and little filter work;
additional workers do not create more tile parallelism. The four-tile case
also benefits from parallel filter ranges.

### Serial overhead and small-image controls

| Case | A4 serial, ms | A5 serial, ms | Paired A4/A5 ratio |
|---|---:|---:|---:|
| Baya, 896 I420 QP152 | 54.154 | 54.421 | 0.996x |
| Baya, 896 I444 QP152 | 80.119 | 80.361 | 0.997x |
| PC-Wiener fixture | 82.677 | 82.946 | 0.996x |
| Two uniform tiles, 320x320 | 5.540 | 5.632 | 0.986x |
| Four tiles/filter boundaries, 320x320 | 13.460 | 13.570 | 0.997x |
| Pastel, 896 I420 QP0 | 69.252 | 69.852 | 0.991x |
| High-detail 10-bit I420, 96x80 QP128 | 1.218 | 1.220 | 0.993x |
| High-detail 10-bit I444, 96x80 QP128 | 2.715 | 2.708 | 1.006x |
| Filtered boundary 10-bit I420, 65x63 | 0.297 | 0.298 | 0.997x |

Most serial-control intervals include parity; the two-tile interval is
**0.969-0.998x**, so this run does measure a small serial regression there.
Do not describe A5 as having zero serial overhead.

Lossless single-tile Pastel remains about 70 ms at every width, since it has
little independent filter work. The small high-detail I420 case slows by
roughly 3-4% with an injected pool (1.263-1.267 ms), while the small I444 and
filtered-boundary cases are essentially flat. Scheduling is not free, and
these data do not establish a universal corpus or cross-platform speedup.
Deblocking stays serial; conservative tile fallbacks and existing platform
backend limitations are documented in the
[A5 architecture results](../improve-architecture.md#a5-implementation-and-verification-complete).

## AArch64 8-bit GDF

On 16 December 2026, samples of the current prepared-image corpus on an
Apple M4 Max showed GDF and Wiener restoration as recurring hot spots. The
[NEON GDF path](../../src/arch/aarch64/gdf_neon.h) accumulates the spatial
taps for a 2x2 pixel group together. It uses the same source neighborhood,
clipping, signed rounding, and correction lookup as the scalar path.
AArch64 wide-sample GDF and non-AArch64 builds keep their previous paths.

The comparison uses the same `-O2` hosted build flags and Homebrew Clang
23.1.7 on macOS 27.3. It times CPU time inside the CLI decode pipeline with
the input already in memory, excluding startup and output writes. The two
builds ran serially in three shuffled, interleaved passes over all 84
QP 152 references from AVM `b400d743d006`.

| Format | Cases | Before, ms | NEON, ms | Median paired time reduction |
|---|---:|---:|---:|---:|
| I400 | 28 | 99.86 | 93.01 | 12.4% |
| I420 | 28 | 120.27 | 111.54 | 8.8% |
| I444 | 28 | 186.07 | 174.86 | 5.7% |
| All | 84 | 119.61 | 109.66 | 8.4% |

The millisecond columns are medians of per-case medians; the last column is
the median of the per-case percentage reductions. All 84 case medians
improved (1.0-13.5%). The 1440x1440 Pitti ceiling I444 case went from
464.31 ms to 438.74 ms. This is a local ARM64 result, not a cross-platform
or `avmdec` throughput comparison.

Exact AVM parity passed for the 84 current and 116 pinned 8-bit references
and 46 retained 10-bit references. The sanitizer filter unit also
compares the byte path against the wide scalar path in the 8-bit domain,
including edge blocks and row padding.

## Nonseparable Wiener row setup

The [nonseparable Wiener kernels](../../src/decoder/internal/restoration_kernel.inc)
now select CDEF or deblocked input rows once per output row. Luma and
full-resolution chroma use direct indexing where the taps fit inside the
picture; edge columns and subsampled luma taps keep their original coordinate
clamping and resampling. The change uses portable C for both sample widths.

On the same M4 Max and 84-case corpus, the previous NEON GDF build and the
Wiener build ran in shuffled, interleaved CLI pairs: one warmup pass and
three measured passes. Unlike the preceding GDF measurements, these
wall-clock times include process startup, input reads, and raw output writes.

| Format | Cases | Before, ms | Row setup, ms | Median paired time reduction |
|---|---:|---:|---:|---:|
| I400 | 28 | 99.60 | 79.31 | 16.9% |
| I420 | 28 | 117.81 | 101.46 | 15.6% |
| I444 | 28 | 182.68 | 119.66 | 39.9% |
| All | 84 | 116.29 | 90.73 | 17.7% |

All 84 case medians improved (10.8-46.9%); the 1440x1440 Pitti ceiling I444
case went from 445.77 ms to 294.26 ms. All 200 checked 8-bit photographic
and 46 retained 10-bit AVM references remained exact. The sanitizer filter
suite covers stripe transitions, picture edges, and untouched row padding
with nonzero luma and chroma taps.

## macOS worker-pool experiment

The current hosted decoder (`2ab4132`) ran on the M4 Max through the existing
execution interface with serial execution or a reused 2- or 4-worker pthread
test pool. The calling thread counts as one worker. Each width ran one
untimed AVM pixel comparison and six interleaved measurements per image.
Times exclude file I/O and pool creation/destruction but include workspace
allocation, decode, and output release. CPU time includes all threads in the
process.

| Format | Cases | Serial, ms | 2 workers, ms | 4 workers, ms | Paired wall-time reduction, 2 / 4 workers |
|---|---:|---:|---:|---:|---:|
| I400 | 28 | 72.76 | 49.49 | 33.71 | 36.8% / 54.6% |
| I420 | 28 | 94.75 | 67.22 | 49.90 | 34.8% / 51.5% |
| I444 | 28 | 112.01 | 79.17 | 56.92 | 31.7% / 45.3% |
| All | 84 | 82.03 | 55.30 | 40.03 | 34.0% / 50.3% |

Both widths improved every photographic case (0.38-2.07 megapixels), with
median paired total CPU changes of +0.1% and +0.5%, respectively. Pitti
ceiling I444 went from 282.81 ms to 212.37 ms and 177.84 ms. Pool setup
plus join took a median 0.043 ms at either width, measured separately.
All 84 cases and eight additional controls matched AVM at each width.

The controls do not support an area-only cutoff. The 16x16 and 17x15
controls never dispatched, the 96x80 high-detail I444 case was essentially
flat, and a 160x106 restoration case improved with two workers but did not
use a third or fourth. At 320x320, the uniform two-tile still gained from
two workers but not four; the nonuniform four-tile still went from 7.73 ms
to 4.99 ms and 3.19 ms. The 896x598 lossless Pastel remained near 71 ms at
all widths. An initial macOS policy could use four workers for lossy photos
in the measured size range, keep tiny/filter-light frames serial, and
consider independent tiles or active filter work for smaller images. This
experiment does not change CLI behavior or establish a universal cutoff.

### Hosted macOS CLI

The hosted CLI now uses [joined macOS dispatch](../../src/platform/macos/cli_execution.c)
with four work lanes for GDF/restoration pictures from 375,000 pixels and
two or four lanes for tiled pictures from 65,536 pixels. The tile threshold
is an initial policy, not a measured crossover. Tiny and filter-light
single-tile images stay serial. Diagnostics and `AV2H_DISABLE_THREADS=1`
also select serial execution; the public API and no-libc builds are unchanged.

The actual CLI ran the same 84 cases on the M4 Max, comparing its default
against `AV2H_DISABLE_THREADS=1` with one warmup and three interleaved
measured passes. These wall-clock times include startup and raw file I/O.

| Format | Serial, ms | Automatic, ms | Median paired latency reduction |
|---|---:|---:|---:|
| I400 | 78.20 | 39.50 | 47.9% |
| I420 | 98.36 | 54.81 | 47.6% |
| I444 | 119.11 | 61.81 | 42.8% |
| All | 87.40 | 44.84 | 46.2% |

All 84 case medians improved (21.8-59.0%). Pitti ceiling I444 went from
289.21 ms to 183.99 ms. The default CLI matched all 84 locked AVM outputs.

### Follow-up: worker scaling and portable kernel reuse

On the same Mac, the CLI now uses six workers for filter-heavy images from
600,000 pixels and eight from 1,000,000 pixels. In the worker-only sweep, the
median paired latency reduction relative to four workers was 7.3% on 15
medium photos and 18.0% on 39 larger photos. One medium case took 2.4% longer;
all 39 larger cases improved.

Portable C changes reuse downsampled luma across nearby 4:2:0 Wiener taps
and share GDF source-row selection and overlapping gradients across blocks.
Serial decoding also advances a coefficient scan cursor instead of looking
up each position from the start, and uses fixed 4/8-point and sparse 16/32-point
inverse DCT kernels. The serial scan/DCT changes alone reduced summed median
wall time by 4.0% on a 13-case probe with workers disabled.
An entropy probability-offset table did not improve the lossless control
and was not retained.

Aligned single-row GDF mode-2 tiles can now reconstruct concurrently.
An eight-tile 768x512 control went from 14.94 ms serial to 9.69 ms with
eight workers and serial filtering. The dedicated sanitizer fixture verifies
actual parallel tile participation and identical GDF flags and output.
Tiled restoration still uses serial reconstruction.

On all 84 current photos, comparing the combined changes with the previous
four-worker CLI gave the following end-to-end timings (one warmup and three
interleaved measured passes, including file I/O):

| Format | Previous, ms | Updated, ms | Median paired latency reduction |
|---|---:|---:|---:|
| I400 | 39.74 | 28.77 | 20.1% |
| I420 | 56.68 | 38.75 | 25.3% |
| I444 | 62.78 | 47.63 | 16.8% |
| All | 45.62 | 36.23 | 20.7% |

All 84 case medians improved; Pitti ceiling I444 went from 186.02 ms to
145.69 ms. The output of all 200 checked 8-bit and 46 retained 10-bit
references matched AVM exactly.
