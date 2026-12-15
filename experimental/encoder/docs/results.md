# Encoder measurements and admission history

These results describe the encoder at the time of each experiment. They
are not a second work queue. See the [checklist](plan.md) for status,
the [development guide](development.md#quality-gate) for commands and
the [log](log.md) for detailed decisions. Paths such as `metrics/` are
relative to the encoder directory.

The latest [38-case report](../metrics/astra-p1-tree64-gate.json) covers 24
Baya Weaver operating points and 14 prepared grayscale photographs.
Jump to [M4](#m4-aggregate-ac-comparison), [upper trees](#p1-completion-upper-tree-competition),
[partitions](#priority-1-prediction-partitions),
[prediction](#priority-2-directional-prediction-mrls-and-chroma-modes),
[transforms](#priority-3-transform-refinement) or
[color trellis](#color-trellis-and-chroma-recovery).

## Bring-up and early comparisons

The complete multi-leaf transform/coefficient CDF transition model is frozen
in `tests/m3_multileaf_cdf_vectors.json` and documented in
`spec-notes/m3-multileaf-cdf-state.md`. The production matrix transcript in
`tests/m3_production_matrix.json` freezes all 2,304 17..64 dimension pairs;
local reconstruction, pinned `avmdec`, and the project decoder agree exactly.
The one-superblock transcript remains frozen. The 14 historically selected complete
prepared planes are 896×424 (1), 896×448 (1), 896×504 (1), 896×598 (5),
598×896 (2), 896×672 (1), and 896×896 (3); every one has deterministic OBU
and exact local/pinned-AVM/project reconstruction parity. The explicit
`le1440` gate additionally passes all 14 prepared sources, including three
1440×1440 images and both axis orientations, with deterministic OBU and exact
three-way reconstruction parity. This is a 1440-per-axis production bound,
not arbitrary-size support. An exhaustive
257-case check (all 256 constant 8×8 sample values plus one four-quadrant
16×16 grid) was deterministic and byte-exact between local reconstruction,
pinned `avmdec`, and the project decoder. Representative results are flat-128:
19 bytes, infinite PSNR; four-quadrant 16×16: 30 bytes, infinite PSNR.

The [original DC-only comparator](../metrics/encoder-quality-baseline.json)
locks qindices 60, 100, and 180 over four full
prepared sources in I400/I420/I444 plus six 64x64 edge/texture patterns in all
three formats. Every candidate is compared with the same
`(source_case, pixel_format, qindex)` record. Bytes are complete OBU bytes;
distortion is validator-decoded active-plane SSE, with PSNR derived per plane.
Runtime is informative and must be measured with the same two-run procedure;
stream, decoded-plane, input, encoder, and validator hashes are normative.

The frame-level U/V search was admitted explicitly as
`--search plane-qdelta`. Production trials shared deltas `{0,-16,-8,8,16}`
and at most one independently best pair, with tied DC/AC deltas per plane,
zero-delta fallback, exact complete-stream rate, Y invariance, and a two-byte
per-case cap. `metrics/plane-qdelta-gate.json` records four strict generated
wins across I420/I444, 62,976 aggregate chroma-SSE reduction, 262 fewer bytes,
and exact local/pinned-AVM/project parity. The older 24-point full-prepared 5%
target remains an aspirational combined-quality target rather than the
admission threshold for this explicit search mode.

### 8x8 AC production admission result

The I400/I420/I444 baseline is available as `--search bounded`.
Every luma transform searches eight low-frequency positions, with at most
8 nonzeros and magnitude 63. Candidate streams and reconstructions are staged
in caller workspace and committed atomically; `--search off` preserves the
frozen DC-only path.

The earlier equal-byte gate remains useful rate evidence: AC substantially
increases stream size at fixed qindex. Production promotion prioritizes visual
quality and keeps that tradeoff explicit in reported bytes and runtime. On the
real 1440x960 Baya Weaver I400 preparation at qindex 100, luma SSE falls 56%
and PSNR rises 3.56 dB, while output grows from 6,083 to 15,234 bytes and encode
time grows from 1.73 to 28.58 seconds. Future coefficient selection should
recover rate efficiency without weakening decoder parity or the selectable
DC-only compatibility stream.

## M4 aggregate AC comparison

The [fixed-qindex gate](../tools/m4_quality_gate.py) measures `off`, `intra`
and `rd` on every input of the [original 90-case corpus](../metrics/encoder-quality-baseline.json).
It removes candidates that increase any individual plane's SSE and uses
multiple-choice knapsack to minimize summed sample SSE under **278,134
complete OBU bytes**. Ties prefer fewer bytes, then the earlier candidate.
This is a corpus comparison, not a change to the single-image default
or a target-size API. In particular the 29-byte DC texture files are
not individual caps.

The [report](../metrics/m4-quality-gate.json) records 39 DC, 24 intra and
27 RD selections. Thirty streams saved 3,594 bytes, 21 spent 3,562 more
and 39 stayed the same size. All 90 selected CLI streams matched a second
hosted core encode; local pixels matched both decoders. The 27 checkerboard
and two-pixel line cases reduced Y SSE from 537,919,488 to 231,779,396.
Eighteen improved with emitted AC (required: 8% reduction and nine wins).

| Plane | M3 pooled PSNR | M4 pooled PSNR |
| --- | ---: | ---: |
| Y | 22.162728 dB | 22.435123 dB |
| U | 28.565049 dB | 28.596324 dB |
| V | 28.593321 dB | 28.611406 dB |

Compute each value from the total active samples and total decoded SSE
for that plane, not an average of per-image decibels. Run from the root:

```sh
make -C experimental/encoder all build/ac8x8-color-gate-driver
python3 experimental/encoder/tools/m4_quality_gate.py \
  --avmdec build/reference/avm-current/avmdec \
  --project-decoder build/host-debug/av2heif-decoder
```

## Blockiness and quality

Here B0–B7 refer to the blockiness experiments, historically called M0–M7.
They are distinct from the original bring-up milestones.

The following figures are the [pre-Astra baseline](../metrics/blocky-quality-gate.json).

- All 38 cases passed: eight Baya qindices in three formats and 14 full
  prepared grayscale images. The aggregate Baya operating points moved from
  343,903 to 337,552 bytes and Y/U/V SSE from
  `[2178677218,241138019,146168169]` to `[2131446109,219622435,145187343]`.
  This is an aggregate byte ceiling, not a claim that every qindex matches
  the original number of bytes.
- At q100 each of the 17 full images also meets its own M1 byte and per-plane
  SSE ceilings. Twelve save bytes **and** reduce Y SSE. Totals are 283,714
  versus 302,294 bytes and 1,208,844,857 versus 1,290,977,235 Y SSE.
- At Baya I400 q100 the 8x8 boundary gradient SSE falls from 19,764,432
  to 14,930,268. SSIM falls slightly (0.93460 to 0.93316); this is a
  boundary-metric win, not an improvement in every perceptual metric.
- Use `--search bounded` for the frozen comparator. Candidate counts alone
  are not evidence that a tool was emitted.

### B0: diagnosing blockiness

The [M0 tool](../tools/blockiness_m0.py) froze 33 Baya Weaver
1440x960 cases in `metrics/blockiness-m0.json`: bounded qindices 60, 80, 100,
120, 150, 165, 180, and 220 plus q100 `off`, `intra`, and `directional`
anchors for I400, I420, and I444. Every stream is deterministic, encoder-local
SSE matches decoded source SSE, and pinned AVM/project reconstruction is byte
exact. All 33 `.obu` files and 36 luma PGM crops are retained under
`metrics/blockiness-m0/`; the report freezes input, stream, decoded-plane, and
tool hashes.

The dominant diagnosis is **residual capacity**. Moving bounded search from
q100 to q60 increases aggregate stream size by 61.63% but improves aggregate
luma SSE by only 3.93%; the lower-quantization 8x8 boundary/interior
gradient-error ratio is 1.068, below the frozen 1.15 boundary blocker. This
means the current eight-position/eight-nonzero/magnitude-63 residual search is
saturating: spending substantially more rate through qindex alone does not
remove proportionate error, while persistent boundary-specific excess is not
yet demonstrated.

M0 also exposed and fixed a full-size I400 Smooth local-oracle defect. The
emitted square/two-way transform partitions keep extended transform edges
available, but the oracle had capped every Smooth transform to in-block edges.
A locked 32x32 Smooth regression now proves encoder-local, pinned-AVM, and
project reconstruction equality.

### B1: combined block-local search

The [M1 gate](../tools/blocky_m1_gate.py) passed all 27 production
cases: nine targeted cases, the 1440x1440 Smooth ceiling, Baya Weaver
I400/I420/I444, and all 14 selected full prepared images. Every selected
stream is deterministic, encoder-local SSE matches decoded source SSE, and
pinned AVM/project reconstruction is byte exact. The 15 comparable full real
images move from 274,261 to 268,055 bytes and aggregate per-plane SSE from
`[1,080,593,021, 13,183,144, 1,824,526]` to
`[1,049,089,614, 13,183,144, 1,824,526]`.

There are six strict full-image Pareto wins. Baya Weaver I420 and I444 each
save 1,126 bytes and 1,224,282 Y SSE. Chinnathurai Church, Jinan Grand
Theater, Pitti Ceiling, and Succisa Flower Bud provide four additional full
prepared-corpus wins. Emitted winners cover DC, both directional modes, all
Smooth modes, Paeth, skip, DC-only, and AC; their frozen mode counts are
`[11388,3910,3730,4010,2442,2909,1155]` and residual counts are
`[16309,2575,10660]` in the documented stable order. Six color cases execute
all nine qdelta trials, for 54 total, with Y reconstruction preserved.

The locked Scarlet Flycatcher crop remains supporting evidence only: its
800-byte/967,184-SSE RD stream beats bounded at 806 bytes/1,653,563 SSE, but a
crop alone does not satisfy M1.6. Admission instead rests on the complete
Baya/full-prepared gate above. The full run took 2:44:46 wall time, used at
most 34,669,792 caller-owned workspace bytes, and is frozen in
`metrics/blocky-m1-gate.json` (SHA-256
`8228d19e8512853aa80aa9f02085247a20baed0ae2a1f07dad7885eaf2c90fb0`).

### B2: broader DCT_DCT residual search

Status: **verified on the [M2.5 gate](../metrics/blocky-m2-gate.json)**.

The bounded AC search started with eight low-frequency positions, at
most eight nonzero coefficients, and coefficient magnitude 63. The
[RD implementation](../src/ac8x8.c) expanded those limits:
RD luma search uses the 8-position/8-nonzero baseline as candidate, then a
broad 16-position/12-nonzero extension plus deterministic zero/+1/-1 refinement
(policy bit 8, wired into RD leaf evaluation). Broad luma level limit is 127;
explicit bounded path keeps the original 63 limit and 8-position/8-nonzero
behavior. Chroma AC search stayed at 8 positions/63 limit until the
[selective P4 extension](#color-trellis-and-chroma-recovery).

The earlier le896 spot check exercised the M1 transaction path, not M2.
The live wide pass keeps all eight baseline positions, adds the eight
strongest remaining positions, refines levels, and prices rate with
`floor(3*q/2)` in place of `q` locally. It only replaces the M1 stream on
non-increasing complete bytes and non-regressing plane SSE. The frozen
unfiltered M2 gate selected it on nine full images, with 338,363 aggregate
Baya bytes and 2,133,761,908 Y SSE. All 24 bounded Baya hashes reproduce.

### B3: bounded deblocking

Status: **fixed-grid subset verified** in the [M3 report](../metrics/blocky-m3-gate.json).
The production kernel in [deblock.c](../src/deblock.c) is separate from the
non-normative scaffold. Both dimensions must exceed 64 and be divisible by
8 for Y or 16 for UV. Color filtering requires zero qdelta. Try off first,
then vertical/horizontal/both with shared luma deltas 0, -2, 2, 3.
Chroma tests both passes at delta zero. Require strictly lower plane SSE
and non-increasing signed gradient error. Five full images selected filtering.

### B4: limited partition and transform search

Status: **bounded I400 subset admitted**. Full 16x16 leaves now trial skip
and DC against four 8x8 transforms. Full-transform skip uses context zero;
coefficient signs still use neighboring state. The pre-Astra gate included
mixed-tree wins on Hong Kong Harbour, Pastel Chalks and Toco Toucan.
[Astra P1](#priority-1-prediction-partitions) adds recursive prediction splits down to
8x8, selected extended and uneven shapes, independent chroma rectangles
and geometry-aware deblocking. In the recursive candidate only I400 images
up to 128x128 also trial unsplit 16x16 transforms. The original I400
transform pass remains available on larger images.

#### Earlier blocked result before the skip-context correction

`--search partition-rd` reuses the M1 live transaction and keeps the admitted
fixed four-8x8 tree first with stable tie wins. Explicit caller-owned shape
state trials a capped 16x16 no-transform-split DCT_DCT alternative at bounded
I400 positions. Native rollback tests cover repeated split/large trials, and
the parity suite covers flat/smooth, directional edge, checker/fine texture,
odd boundaries, and multiple superblocks. Both 8x8 and 16x16 candidates win
during locked synthetic search.

The initial trial failed admission. Exact decoding exposed context/order
failures when an emitted 16x16 winner was followed by later leaves, and color
transform-tree changes require a matching chroma derivation. The final safety
guard therefore emitted the admitted `rd` stream when a 16x16 candidate was selected;
I420/I444 kept the fixed tree. On Baya Weaver q100, all final streams matched
`rd` exactly: I400 15,356 bytes / Y SSE 52,513,443; I420 19,500 bytes /
`[54,185,612,1,395,987,274,340]`; I444 21,599 bytes /
`[54,185,612,11,787,157,1,550,186]`. Candidate trials were 116,160 /
518,400 / 518,400, with I400 selecting eight 16x16 candidates before the
safety fallback and color selecting none. Exact hashes, SSIM, 8x8 boundary
metrics, runtime, workspace, and dual-decoder parity are frozen in
`metrics/blocky-m4-partition-gate.json`.

### B5: CfL and chroma mode search

Status: **explicit CfL verified** for aligned 16x16 luma leaves with both
dimensions above 64 and zero plane deltas. Search signed alpha -8 through
8 independently for U and V against unfiltered reconstructed Y. The trial
must not increase either plane's error or tile bytes. Five Baya points
selected CfL with identical decoded Y. The [joint P2 pass](#joint-prediction-and-secondary-reference-lines)
also admits directional and Paeth UV with mode-derived transforms. This
pass can change Y independently of CfL. Smooth-family and outward 16x16
UV remain disabled after paired validator probes.

### B6: CDEF and restoration

Status: **bounded I400 subset verified**. The wide, aligned candidate tries
primary strengths 4, 8 and 12 at damping 4 with secondary strength zero.
After CDEF the merged initial non-separable Wiener filter competes with off
in 64x64 units. Replay emits the selected unit flags and compares complete
stream costs. Finland and Chinnathurai selected restoration; Baya used CDEF
alone. Color CDEF, custom Wiener taps and pixel-classified filters remain open.

### B7: additional transforms and advanced coefficient tools

Status: **bounded primary transform search verified on I400**.
[Astra P3](#independent-transforms-and-native-rectangles)
adds independent 8x8 indices, hybrids, flipped and one-axis kernels, full
identity with FSC, and native 8x16, 16x8 and 16x16 DCT AC. Outside FSC,
EOB=1 remains DCT_DCT. Secondary transform search, TCQ and parity hiding
remain open.

## Priority 1: prediction partitions

**Status: bounded scope complete.** The first [one-level I400 report](../metrics/astra-p1-gate.json)
records 38 exact cases. Only [four new streams](../metrics/astra-p1-gate/)
needed storage. Other cases refer to their byte-identical predecessors.

| Image | qindex | Bytes before / after | Y SSE before / after | Horizontal / vertical splits |
| --- | ---: | ---: | ---: | ---: |
| Baya Weaver (1440) | 120 | 10,244 / 10,225 | 61,921,292 / 61,877,250 | 8 / 4 |
| Emerald Swift (896) | 100 | 18,883 / 18,832 | 189,374,178 / 189,362,457 | 18 / 8 |
| Jinan Grand Theater (896) | 100 | 28,158 / 28,092 | 219,292,311 / 217,155,673 | 70 / 135 |
| Succisa Flower Bud (896) | 100 | 10,730 / 10,713 | 33,368,551 / 33,358,461 | 10 / 17 |

The four winners reduced total size by 153 bytes and Y SSE by 2,202,491.
All four improved luma SSIM. Summed encode times across the 38 points rose
from 576 to 622 seconds in separate parallel runs. These are not controlled
timings. The caller workspace did not grow.

**Starting point.** One prediction leaf can already use four 8x8 transforms
or one 16x16 skip/DC transform. Both still share a single prediction mode.
Two 16x8 leaves or two 8x16 leaves can choose *different* modes. The existing
[rectangle traversal](spec-notes/m3-large-partitions.md) provides the
child syntax, transform order and neighbor context rules.

1. **One level, grayscale (implemented).** After the wide, transform-size
   and ADST passes fail to replace the incumbent, shortlist one axis at
   each fully visible 16x16 parent. Compare the lower of horizontal and
   vertical squared gradient energies in the whole parent with the sum of
   the minima for each half. Exclude gradients crossing 8x8 boundaries.
   Keep the parent without an estimated gain; prefer horizontal on an axis
   tie. Never change boundary-implied partitions.
2. **Exact subtree competition.** A separate recursive pass considers nine
   configurations per eligible 16x16 parent: keep, or either binary axis
   with neither, either or both children divided into 8x8 leaves. Visit
   all full parents reached on pictures up to 128x128. On larger inputs
   the gradient test selects parents, **not** the axis. Start each trial
   from identical entropy, neighbor and pixel state. Include split syntax
   in the terminated-prefix rate. Minimize RD cost subject to the parent's
   byte and SSE ceilings, then replay the selected tile and check bytes and SSE.
3. **Depth and shapes.** Source seam energy proposes one alternative per
   larger node: 32x32 orientation or three-way splits, plus I400 64x64
   orientation and uneven A/B bands on 64x32 or 32x64 (8/16/32/8 or
   8/32/16/8). These proposals compete as a complete stream, not via
   exhaustive enumeration of larger trees. Stop a branch once committed
   child SSE exceeds the unsplit ceiling. Reuse transform work only at
   the same location with identical predictor samples within one parent.
4. **Color and filters.** I420 and I444 can split UV independently of Y.
   Write Y then UV per superblock and look up luma modes by location.
   Deblocking uses actual transform boundaries and sizes on both sides.
   CfL, CDEF and restoration remain separate incumbent alternatives, not
   combined with the recursive pass. Color splits won on constructed bands;
   the full-image color streams stayed unchanged.
5. **Admission.** The [recursive gate](../metrics/astra-tree-gate.json)
   improved three of 38 streams over the one-level pass: Baya q120,
   Hong Kong Harbour q100 and Succisa q100. Total savings: 207 bytes and
   2,236,775 Y SSE. The other 35 streams were identical. On the 96x96 q60
   [oracle](../tests/m1_candidate_oracle_test.c), the original shortlist
   missed seven binary choices in 36 parents. Pruning stopped 80 of 324
   trials. Cached/pruned and uncached/unpruned searches gave identical
   decisions, pixels, 664 tile bytes and 1,512,799 SSE (0.243 vs 0.444 CPU s).

## Priority 2: directional prediction, MRLS and chroma modes

**Status: bounded joint search verified.** The initial
I400 increment runs when the recursive, wide,
16x16 transform and ADST alternatives have not won. It ranks 29 angles
(90 through 180 degrees) on the first 8x8 transform of leaves with both
reference edges. It trials the best non-cardinal winner alongside the seven
ordinary predictors with actual residuals and syntax. A Smooth-family
neighbor changes the directional edge filter. Its mode comes from the
start of the neighboring edge, unlike the far-end mode for joint syntax.

The [interior-angle gate](../metrics/astra-angular-gate.json) retained all recursive
winners and added two angular wins. Each of these five changes improved both
luma SSIM and boundary error; the other 33 streams match the one-level report.

| Image | qindex | Winning pass | Bytes before / after | Y SSE before / after |
| --- | ---: | --- | ---: | ---: |
| Baya Weaver | 120 | Recursive | 10,225 / 10,175 | 61,877,250 / 60,641,486 |
| Hong Kong Harbour | 100 | Recursive | 19,522 / 19,420 | 104,796,958 / 104,143,769 |
| Succisa Flower Bud | 100 | Recursive | 10,713 / 10,658 | 33,358,461 / 33,010,639 |
| Jinan Grand Theater | 100 | Angular | 28,092 / 26,835 | 217,155,673 / 202,244,647 |
| Pitti Ceiling | 100 | Angular | 49,001 / 47,886 | 245,569,037 / 240,702,062 |

Across all 38 cases: 566,561 to 563,982 bytes and 3,193,219,125 to
3,171,204,349 Y SSE. U/V SSE and peak caller workspace (34,691,392 bytes)
were unchanged. Summed CLI times in separate parallel runs were 622 s
(one level), 1,117 s (recursive before caching) and 936 s (cached plus
angular). These are not elapsed suite times. Serial q100 CLI comparisons
in old/new/new/old order averaged 12.12 vs 18.40 s on Hong Kong Harbour
and 30.26 vs 41.87 s on Jinan, with all output hashes checked.

### Outward angles and reference lines

The final I400 pass keeps the entire previous stream as its incumbent,
including any transform, filter or tree winner. It ranks 56 joint modes
on each of lines 0, 1, 2 and 3 for leaves with both edges available.
Only the best extra predictor enters exact skip/DC/AC trials alongside
the ordinary seven. This is a shortlist, not exhaustive residual search
over 224 predictors. The pass uses fixed 8x8 transforms, not the recursive
tree. See [reference derivation](spec-notes/directional-intra-model.md).

Eligible extended candidates also trial deblocking. Replacing a previously
deblocked stream must not increase boundary SSE. On Baya q120 omitting
this step reduced bytes and pixel error but worsened SSIM and boundary
error. With deblocking, SSIM rose from 0.926091 to 0.927368 and boundary
SSE fell from 17,622,850 to 17,276,434 against the incumbent.

The [MRLS gate](../metrics/astra-mrl-gate.json) checks against the locked
interior-angle report. All eight changes improved bytes, Y SSE, SSIM and
boundary SSE. The other 30 streams were identical, including every color
case. Of 4,403 emitted angular refinement blocks, 2,622 used outward angles;
1,043, 750 and 1,228 used lines 1, 2 and 3 respectively. These counts overlap.

| Image | qindex | Bytes before / after | Y SSE before / after |
| --- | ---: | ---: | ---: |
| Baya Weaver | 60 | 24,953 / 24,355 | 48,672,565 / 45,963,904 |
| Baya Weaver | 80 | 19,963 / 19,287 | 49,003,202 / 46,101,314 |
| Baya Weaver | 120 | 10,175 / 9,557 | 60,641,486 / 59,070,441 |
| Jinan Grand Theater | 100 | 26,835 / 24,286 | 202,244,647 / 176,116,550 |
| Pastel Chalks | 100 | 12,172 / 9,961 | 10,148,863 / 9,456,598 |
| Pitti Ceiling | 100 | 47,886 / 46,814 | 240,702,062 / 234,964,494 |
| Succisa Flower Bud | 100 | 10,658 / 10,487 | 33,010,639 / 32,864,253 |
| Toco Toucan | 100 | 13,048 / 12,630 | 23,178,143 / 22,593,750 |

Across 38 cases, bytes fell from 563,982 to 555,669 and Y SSE from
3,171,204,349 to 3,130,734,046. Peak caller workspace stayed at 34,691,392
bytes. The summed parallel case times fell from 936 to 527 seconds.
For serial q100 CLI runs in old/new/new/old order, checking each stream
against its report, Hong Kong Harbour averaged 18.41 vs 10.25 s (1.80x)
and Jinan 42.00 vs 22.19 s (1.89x). These include the new search. The
[experiment log](log.md) separates the speed-only result.

### Joint prediction and secondary reference lines

The final RD candidate ranks the same 56 luma tokens on four lines and
also evaluates blending lines 1, 2 and 3 with the adjacent line. It uses
the primary angle on both lines and averages with rounding. This is up to
392 predictor scores per eligible leaf, not 392 exact residual searches.
The earlier complete stream is retained on ties or regressions. I400
reuses the recursive pass's split map. Color can combine larger luma
partitions and directional prediction with a separate fixed UV grid.
The previous independent UV split pass remains a competing stream.

On 16-aligned I420 and I444 images, full 8x8 and 16x16 UV leaves can
choose DC, explicit CfL, directional prediction or Paeth. Non-DC spatial
modes require both edges. I420 considers all eight directional bases;
I444 uses V, H, D113, D135 and D157 with effective angles in 90..180.
Matching luma bases pass their angle delta to UV, not the reference-line
offset. UV uses the mode-derived DCT/ADST combination. Partial layouts
retain DC chroma in the joint candidate. The [model notes](spec-notes/directional-intra-model.md)
explain why **UV Smooth-family modes and outward 16x16 UV are not admitted**.
Full unrestricted AV2 mode coverage is not claimed.

The [P2 gate](../metrics/astra-p2-gate.json) compares against the
[single-line gate](../metrics/astra-mrl-gate.json). All 38 CLI/core
streams and local/AVM/project reconstructions matched. The seven changes
reduced bytes and SSE on every active plane; 31 streams were identical.
All seven improved boundary error. Luma SSIM improved on the six color
points and fell by 0.000099 on Pastel Chalks.

| Input | qindex | Bytes before / after | Y SSE saved | U SSE saved | V SSE saved |
| --- | ---: | ---: | ---: | ---: | ---: |
| Baya I420 | 60 | 33,019 / 32,528 | 2,952,601 | 396,867 | 9,084 |
| Baya I420 | 80 | 26,494 / 25,698 | 3,299,291 | 416,215 | 10,845 |
| Baya I420 | 120 | 12,607 / 11,933 | 2,581,400 | 102,291 | 43,732 |
| Baya I444 | 60 | 36,151 / 35,538 | 2,904,510 | 668,842 | 92,504 |
| Baya I444 | 80 | 28,996 / 28,631 | 3,326,789 | 581,910 | 43,148 |
| Baya I444 | 120 | 14,752 / 14,136 | 2,794,467 | 485,019 | 67,086 |
| Pastel Chalks I400 | 100 | 9,961 / 9,868 | 46,626 | - | - |

Total bytes declined from 555,669 to 552,021. The winners contain 993
blended blocks, 3,917 directional UV blocks and 358 Paeth UV blocks.
Peak caller workspace remained 34,691,392 bytes.

Serial wall times below are two-run means in old/new/new/old order,
checking every output hash. They include all new prediction searches.
The summed case times of separate parallel gates were 527.01 and 448.58 s;
these are not elapsed suite times.

| Input | qindex | Before | After | Speedup |
| --- | ---: | ---: | ---: | ---: |
| Hong Kong Harbour I400 | 100 | 10.31 s | 8.77 s | 1.18x |
| Jinan Grand Theater I400 | 100 | 22.14 s | 17.41 s | 1.27x |
| Pastel Chalks I400 | 100 | 8.65 s | 6.92 s | 1.25x |
| Baya I420 | 80 | 14.43 s | 12.80 s | 1.13x |
| Baya I444 | 80 | 16.50 s | 14.53 s | 1.14x |

## Priority 3: transform refinement

**Status: bounded I400 scope complete.** The first [transform gate](../metrics/astra-p3-gate.json)
uses the [joint prediction report](../metrics/astra-p2-gate.json) as its
incumbent. The default retains the complete earlier stream and adds:

1. **Adaptive tree.** Reuse the joint pass's split map, luma modes and
   reference-line choices. Rebuild each predictor from the current
   reconstruction. Try skip, DC and AC with DCT first. If AC wins,
   compete the other legal two-dimensional 8x8 indices. The selected
   index is shared within a prediction leaf; each transform still infers
   DCT_DCT for EOB=1. Both square and rectangular prediction leaves can
   use these types. This first pass still subdivides rectangles into 8x8 transforms.
2. **Fixed tree.** If the adaptive trial did not emit a hybrid or flipped
   transform, reuse the fixed extended-angle predictions. On full 16x16
   leaves with an ordinary predictor and an AC incumbent, also trial
   one DCT_DCT with the first eight diagonal scan positions (DC plus
   seven AC positions). Use 16x16 entropy contexts and deblocking edges.
3. **Admission.** A replacement must reduce the terminated prefix by at
   least one byte without increasing leaf SSE. This is stricter than
   minimizing local RD alone, which overspent on the first full-picture
   trials. Check selection against replay and apply the previous complete
   OBU and per-plane error ceilings. Rejected trials do not change output.

All 38 CLI/core encodes and local/AVM/project pixels matched. Two I400
points improved, and the other 36 streams were byte-identical:

| Input | Bytes before / after | Y SSE before / after | SSIM change | Boundary SSE saved |
| --- | ---: | ---: | ---: | ---: |
| Jinan Grand Theater q100 | 24,286 / 24,278 | 176,116,550 / 166,003,244 | +0.004332 | 3,017,227 |
| Baya Weaver q60 | 24,355 / 24,339 | 45,963,904 / 45,946,088 | -0.000075 | 49,976 |

Jinan emitted 107 DCT/ADST hybrids, 86 flipped transforms and 203
ADST_ADST transforms. Of those, 107 were on rectangular prediction
leaves. Baya emitted 73 hybrids, 40 flipped and 111 ADST_ADST. Neither
photograph selected low-band 16x16 AC. On the 96x96 q85 cosine-band
[regression](../tests/test_ac8x8_production.py), all 36 leaves did;
bytes fell from 206 to 142 and Y SSE from 5,024 to 3,808.

Serial elapsed seconds, two-run means in old/new/new/old order with every
OBU checked against its report:

| Input | qindex | P2 | P3 | Speedup |
| --- | ---: | ---: | ---: | ---: |
| Hong Kong Harbour I400 | 100 | 8.79 | 7.42 | 1.19x |
| Jinan Grand Theater I400 | 100 | 17.37 | 13.64 | 1.27x |
| Pastel Chalks I400 | 100 | 6.90 | 5.79 | 1.19x |
| Baya I420 | 80 | 12.81 | 9.79 | 1.31x |
| Baya I444 | 80 | 14.55 | 10.82 | 1.34x |

Peak caller workspace stayed at 34,691,392 bytes. The static CLI grew
from 307,160 to 393,448 bytes. The [log](log.md) records the compiler
and kernel comparisons.

### Independent transforms and native rectangles

The [final P3 gate](../metrics/astra-p3-flex-gate.json) uses the first P3
report as its baseline. One additional I400 candidate reuses the adaptive
prediction tree. It retains the previous complete stream on ties or if
either bytes or active-pixel SSE increases.

- **Independent 8x8 choices.** Starting with DCT, visit up to four
  transforms per prediction leaf in reconstruction order. Change one
  index at a time, rebuilding later predictors and pricing the entire leaf
  from the same entropy state. Keep only strict prefix byte savings at
  no higher leaf SSE. This is a bounded greedy search, not a Cartesian
  product of all transform choices.
- **Native rectangles and more AC.** A fully visible 8x16, 16x8 or 16x16
  leaf with an ordinary predictor and an AC incumbent can use one DCT
  instead of two or four 8x8 transforms. Search the first 24 diagonal
  positions, up from eight on 16x16. Signal the actual transform size,
  including the 128-coefficient EOB alphabet on rectangles. Deblocking
  uses independent horizontal and vertical spans.
- **One-axis and identity.** Paeth indices 4, 5 and 6 use vertical DCT,
  horizontal DCT and horizontal ADST respectively, with identity on
  the other axis. They use row/column scans and class-specific contexts.
  The encoder can trial Paeth jointly with an axis even if Paeth lost
  the DCT competition. For full identity, signal FSC on a leaf without
  extra reference lines and code its 8x8 transforms in forward order.
  Ordinary EOB=1 transforms still infer DCT_DCT; FSC does not.

On the 38-case gate only Jinan q100 changed. It used **244 mixed-index
leaves** and four 16x16 blocks with coefficients beyond the previous band.
Bytes fell from 24,278 to 24,196; Y SSE from 166,003,244 to 165,522,570;
boundary SSE from 41,069,485 to 41,064,942. SSIM rose from 0.726310 to
0.727768. The other 37 streams were byte-identical. No natural-image
win for native rectangles, identity or one-axis selection is claimed.

The [production regressions](../tests/test_ac8x8_production.py) cover
these additional emitted cases against the earlier CLI:

| Fixture | qindex | Bytes before / after | Y SSE before / after | Emitted |
| --- | ---: | ---: | ---: | --- |
| Odd 113x83 diagonal | 60 | 1,079 / 1,048 | 5,326,117 / 5,190,954 | 24 mixed leaves |
| Alternating bands | 60 | 355 / 352 | 144 / 144 | One 8x16 and five 16x8 |
| Alternating bands | 145 | 155 / 118 | 52,224 / 4,608 | 36 wider-band 16x16 |
| Vertical lines | 50 | 559 / 384 | 1,803,704 / 31,944 | 144 vertical |
| Horizontal lines | 50 | 512 / 392 | 1,822,984 / 31,944 | 144 horizontal |
| Sparse impulses | 35 | 582 / 405 | 570,395 / 144 | 144 identity |

Serial CLI measurements in old/new/new/old order, two-run means with
each output hash verified:

| Input | qindex | First P3 | Final P3 |
| --- | ---: | ---: | ---: |
| Hong Kong Harbour I400 | 100 | 7.44 s | 7.95 s |
| Jinan Grand Theater I400 | 100 | 13.66 s | 14.21 s |
| Pastel Chalks I400 | 100 | 5.78 s | 5.90 s |
| Baya I420 | 80 | 9.78 s | 9.85 s |
| Baya I444 | 80 | 10.81 s | 10.87 s |

The static CLI grew from 393,448 to 409,112 bytes. Peak caller workspace
stayed at 34,691,392 bytes; the bounded stack journal grew to accommodate
identity sign updates. Larger transforms, exhaustive combinations and
extending these luma trials to color are not part of this admission.

## Priority 4: ordinary coefficient trellis

**Status: bounded luma scope verified in all three formats.** This is encoder-side search over
ordinary AV2 coefficient levels, not trellis-coded quantization. TCQ and
parity hiding remain off. The [P4 gate](../metrics/astra-p4-gate.json)
uses the [final P3 stream](../metrics/astra-p3-flex-gate.json) for each
input as its byte and per-plane SSE ceiling.

For I400 pictures with both axes at least 16 and one above 64, retain the
admitted prediction modes, partition map, transform indices, signed levels
and per-leaf rate trace in idle caller storage. If the bounded AC stream
survived all RD passes, reconstruct its missing trace first. Revisit only
fully visible 8x8 DCT_DCT transforms. Copy other decisions unchanged,
reconstructing subsequent predictors from the new pixels. The existing
deblocking, CDEF and restoration rules still apply to eligible frames.

- Visit up to 12 positions in reverse scan order, including existing
  nonzeros, missing DC and, when savings permit, the strongest omitted AC.
  Compare retention, zero, sign-preserving adjacent levels and the new
  forward estimate, removing duplicates. Limit magnitude to 127.
- Keep four paths per step, or all five first-step choices for two-position
  searches. Unvisited levels retain the seed values. Every path has a
  complete end-of-block (EOB), rate and clipped reconstruction. Restore
  the live adaptive probability rows after each trial. Replaying the leaf
  header and preceding transforms gives the actual skip and sign contexts.
- Price the normalized range interval in sixteenths of a bit. At each
  leaf, compare its current prefix with the incumbent trace, reserving
  1/128 of the original prefix. Spend at most half the remaining savings
  per transform, capped at 24 bits. Do not count provisional savings from
  that same leaf. Final selection requires a replay match and a strict
  gain in complete bytes or SSE without increasing either.

The [native oracle](../tests/m1_candidate_oracle_test.c) enumerated 8,444
legal level pairs across 512 cases, four quantizer contexts and DC/Paeth
prediction. It measured full inverse reconstruction and rates from a real
writer advanced through the tested transform. All 512 bounded results
matched the exhaustive minimum; 154 beat sequential zero/adjacent edits
and 427 beat every single edit. Longer searches are not exhaustive.

### Quality and cost

All 38 CLI/core encodes matched, and all active pixels agreed with AVM
and the project decoder. Twelve I400 streams improved in bytes, luma SSE
and SSIM; 26 streams, including all color inputs, were byte-identical.
The 14 prepared q100 photos alone went from 219,895 to 218,662 bytes
(-0.56%) and from 997,108,731 to 964,691,893 Y SSE (-3.25%).

| Input | qindex | Bytes saved | Y SSE saved | SSIM change |
| --- | ---: | ---: | ---: | ---: |
| Baya Weaver | 60 | 189 | 467,623 | +0.000545 |
| Baya Weaver | 80 | 150 | 987,690 | +0.001468 |
| Baya Weaver | 120 | 71 | 1,840,673 | +0.001777 |
| Elbrus Milky Way | 100 | 61 | 698,621 | +0.006150 |
| Emerald Swift | 100 | 148 | 7,519,562 | +0.011845 |
| Freiburg Minster Columns | 100 | 163 | 2,902,330 | +0.010280 |
| Hong Kong Harbour | 100 | 152 | 5,525,139 | +0.019888 |
| Pastel Chalks | 100 | 77 | 316,342 | +0.001495 |
| Pitti Ceiling | 100 | 366 | 13,707,287 | +0.024561 |
| Rome Ponte Blue Hour | 100 | 81 | 200,448 | +0.002979 |
| Succisa Flower Bud | 100 | 82 | 375,100 | +0.002015 |
| Toco Toucan | 100 | 103 | 1,172,009 | +0.003783 |

Boundary SSE decreased in nine winners. It increased by 14,835 on Elbrus,
486 on Pastel Chalks and 362,738 on Rome. Across the gate it fell from
951,810,692 to 945,960,987. Of 44,751 changed transforms, 35,605 changed
multiple levels and 17,775 moved the EOB. These counts overlap.

Serial CLI wall seconds, two-run means in old/new/new/old order, with
every OBU checked against the corresponding report:

| Input | qindex | P3 | P4 | Time saved |
| --- | ---: | ---: | ---: | ---: |
| Hong Kong Harbour I400 | 100 | 7.93 | 7.47 | 5.8% |
| Jinan Grand Theater I400 | 100 | 14.09 | 13.29 | 5.7% |
| Pastel Chalks I400 | 100 | 5.89 | 5.67 | 3.7% |
| Baya I420 | 80 | 9.86 | 9.45 | 4.1% |
| Baya I444 | 80 | 10.87 | 10.46 | 3.7% |

The shared hot-path optimizations also benefit color. The static CLI grew
from 409,112 to 430,256 bytes. Peak caller workspace stayed at 34,691,392
bytes; bounded path and inverse-transform storage uses additional stack.
See the [log](log.md) for timing caveats and rejected alternatives.

### Color trellis and chroma recovery

The [color gate](../metrics/astra-p4-color-gate.json) compares against the
[I400-only P4 gate](../metrics/astra-p4-gate.json). On I420/I444 the default
RD path refines only an admitted joint prediction tree. It keeps the winning
partitions, prediction modes and plane deltas. As in I400, the beam edits
only fully visible 8x8 DCT_DCT luma transforms. The saved rate trace now
includes intervening chroma syntax. Replay must reproduce the edited tile
bytes and luma SSE with the original UV coefficients.

On 16-aligned pictures, CfL depends on the new unfiltered Y. Recompute
chroma prediction and residuals before the final encode. For every 12
bytes saved on the replayed tile, allow one wider result per chroma plane.
Shortlist blocks above eight times that plane's original mean block SSE;
compare 16 diagonal positions against the usual eight. Only a strict local
SSE improvement spends a slot. This is a shortlist, **not** a UV trellis
or a guarantee about final size. On partial layouts the joint path keeps
DC chroma prediction. Recheck complete OBU bytes and all three plane errors
after filtering. A tie or any regression retains the earlier stream.

All 38 CLI/core streams and local/AVM/project pixel comparisons passed.
Six Baya Weaver points improved in bytes, all three plane errors and
luma SSIM; 32 streams were byte-identical, including every I400 winner.

| Format | qindex | Bytes before / after | Y SSE saved | U SSE saved | V SSE saved | Wider UV blocks |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| I420 | 60 | 32,528 / 32,366 | 483,570 | 38,358 | 6,153 | 40 |
| I420 | 80 | 25,698 / 25,582 | 751,613 | 13,824 | 3,950 | 32 |
| I420 | 120 | 11,933 / 11,885 | 1,303,251 | 17,976 | 6,820 | 14 |
| I444 | 60 | 35,538 / 35,462 | 496,792 | 211,934 | 25,153 | 46 |
| I444 | 80 | 28,631 / 28,553 | 548,168 | 163,071 | 20,429 | 36 |
| I444 | 120 | 14,136 / 14,075 | 320,824 | 32,998 | 6,261 | 18 |

On those six points, boundary SSE fell from 103,279,597 to 102,527,801;
only I444 q120 increased (+116,814). Of 15,272 edited Y transforms,
12,593 changed multiple levels and 4,703 moved the EOB. Peak caller
workspace stayed at 34,691,392 bytes. The static CLI grew from 430,256
to 434,384 bytes. Serial q80 CLI means in old/new/new/old order, checking
every OBU hash, rose from 9.51 to 9.68 s for I420 and from 10.47 to
10.78 s for I444. See the [log](log.md) for additional control cases.

## P1 follow-up: 32x32 competition

After the earlier passes, compare a separate candidate with the complete
incumbent. At each shortlisted full 32×32 node, try both binary orientations
and both three-way orientations. Start with the previous seam proposal and
keep it on ties. Each alternative reuses the nested 16×16 search, down to
8×8 leaves. Restore the range writer, probability rows, neighboring state
and reconstructed pixels after each trial. Compare terminated prefix bits
and SSE against the seam proposal. The final decision uses complete OBU
bytes and per-plane active-pixel SSE, not summed local gains.

- On 32–128 pixels per axis with at least one axis above 64, all three
  formats can try every full 32×32 node. The color pass changes the luma
  tree and retains the existing independent chroma search. Partial nodes
  still follow the boundary grammar.
- Larger images use this extra pass only for I400 with angular prediction,
  a prior large-node proposal and no hybrid or flipped transform winner.
  Only non-default 32×32 seam proposals trigger four-way competition.
  Reselect angular predictors on the resulting geometry and reserve 1/48
  of the replayed prefix for the new traversal before reinvesting trellis
  savings. The previous trellis still uses 1/128.
- The [96×96 oracle](../tests/m1_candidate_oracle_test.c) tried 36 choices
  across nine parents, changing one seam decision. The tile went from
  664 to 647 bytes and Y SSE from 1,512,799 to 1,502,514. Cached/pruned
  and uncached/unpruned runs agreed on all split decisions, bytes and
  pixels. This exhausts the four local choices, not all global trees.

The [gate](../metrics/astra-p1-tree32-gate.json) checked all 38 cases
against [P4 color](../metrics/astra-p4-color-gate.json). Six pictures
exercised 284 large-node trials. **Pitti Ceiling q100** selected 22 changed
decisions among 43 parents, including 20 three-way nodes in the final tree.
The other 37 streams were byte-identical. Peak caller workspace stayed
at 34,691,392 bytes. Nested transactions use additional bounded stack space.

| Pitti Ceiling | Previous | New |
| --- | ---: | ---: |
| OBU bytes | 46,448 | 46,204 |
| Y SSE | 221,257,207 | 220,394,001 |
| 8×8 boundary SSE | 73,842,538 | 73,543,599 |
| Y SSIM | 0.727949 | 0.725299 |
| Serial CLI seconds | 22.26 | 27.53 |

Timings are two-run means in old/new/new/old order with repeated OBU
hashes checked. On the [96×96 mixed bands](../tests/test_ac8x8_production.py)
at q140, I420 moved from 256 to 255 bytes and 253,474 to 242,202 Y SSE
(0.149 to 0.438 s); I444 moved from 256 to 252 bytes and 285,272 to
243,562 Y SSE (0.154 to 0.437 s). The next pass extends this work to
full-size color and larger nodes.

## P1 completion: upper-tree competition

The final RD candidate covers I400, I420 and I444. Keep the earlier
complete stream on ties or any increase in bytes or active-plane SSE.
The [new report](../metrics/astra-p1-tree64-gate.json) compares against
the [32×32 report](../metrics/astra-p1-tree32-gate.json).

1. **Shortlist.** Search all eligible regions on pictures up to 128×128.
   On larger pictures keep up to four 64-pixel-grid regions by squared
   edge energy at offsets 8, 24, 32, 40 and 56. Ties retain raster order.
   Preserve forced partitions; a clipped root can expose one complete
   64×32 or 32×64 half.
2. **Price the upper tree.** Try both binary root orientations. Each
   half independently chooses a long-axis binary split or uneven A/B
   bands (8/16/32/8 or 8/32/16/8). This gives 2×3×3 = 18 layouts per
   complete root, or three for a standalone half. Price the seam proposal
   first. Copy the live entropy state and finish each trial's actual
   writer suffix. Restore pixels between trials. Reject candidates above
   the proposal's terminated prefix size or SSE; minimize RD cost among
   the rest.
3. **Refine and replay.** Upper trials hold lower partition policy fixed.
   Refine the chosen tree with the bounded 32×32 and 16×16 searches, down
   to 8×8 prediction leaves. This is not a Cartesian search over all
   descendants. On larger angular I400 winners, reselect angular predictors
   and reserve 1/64 of the new prefix before trellis reinvestment.
4. **Color.** The chroma tree inherits the binary root orientation.
   Vertical traversal exchanges the middle two 32×32 quadrants of the
   stored chroma coefficients, not their sample locations. This candidate
   uses DC chroma prediction with independently selected UV splits. The
   earlier mixed UV and CfL candidate remains available unchanged.

The [native oracle](../tests/m1_candidate_oracle_test.c) independently
finished 42 layouts for two full roots and both half orientations. The
transactional winners matched all four exhaustive minima. The seam choice
missed three of the four. Pruned and unpruned runs agreed on the refined
bytes, pixels and SSE. The [color regressions](../tests/test_ac8x8_production.py)
include two vertical roots and two standalone halves on a 160×96
Chinnathurai crop at q100. I420 went from 866 to 855 bytes and I444
from 939 to 932; Y SSE fell by 141,045 and 211,722 respectively, with
unchanged chroma error.

All 38 full-image cases reproduced CLI/core bytes and matched both
decoders. The encoder tested 2,736 layouts at 152 roots. Two grayscale
cases improved and 36 streams were byte-identical, including all full
color inputs. Aggregate size fell from 549,487 to 549,324 bytes and
Y SSE from 3,061,736,318 to 3,052,794,745. Peak caller workspace stayed
at 34,691,392 bytes; the private tile copy uses bounded stack scratch.

| Input | Bytes before / after | Y SSE before / after | Boundary SSE saved | Y SSIM before / after |
| --- | ---: | ---: | ---: | ---: |
| Baya Weaver I400 q80 | 19,137 / 19,120 | 45,113,624 / 45,021,500 | 82,937 | 0.946985 / 0.946739 |
| Jinan Grand Theater I400 q100 | 24,196 / 24,050 | 165,522,570 / 156,673,121 | 185,336 | 0.727768 / 0.737256 |

The extra search costs time even on rejection. Serial wall seconds are
two-run means in old/new/new/old order, with all OBU hashes checked:

| Input | Previous | Upper pass | Increase |
| --- | ---: | ---: | ---: |
| Baya I400 q80 | 16.83 | 21.83 | 29.7% |
| Baya I420 q80 | 9.71 | 13.51 | 39.2% |
| Baya I444 q80 | 10.82 | 14.74 | 36.2% |
| Jinan I400 q100 | 13.28 | 18.83 | 41.9% |

The M4 rerun selected 278,099 bytes against the 278,134-byte DC ceiling.
Only the two color vertical-edge q180 selections changed, saving three
bytes together with unchanged SSE. The original M4 report remains frozen.
