# Astra: still-image encoder roadmap

The goal is one quality-first AV2 still encoder, not a set of speed presets.
The long-term reference is the useful spatial toolset of
[`spatial-still-8bit`](../../../images/recipes/encodings.json), not a
byte-for-byte imitation of AVM. [Decoder support](../../../docs/capabilities.md),
permission in a recipe, observation in a reference OBU, and an emitted
encoder win are four different claims. Record them separately.

This is the forward work queue. [The feature matrix](../featurematrix.md)
describes what works now; [blocky.md](../blocky.md) records earlier quality
milestones. The [original contract](../plan.md) still applies: isolated
freestanding C11, scalar integer reference, caller-owned bounded memory,
one deterministic closed-loop key picture, no container or video tools.
Use the specification and independently derived test vectors. Invoke AVM and
the project decoder as black boxes only.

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
budget before default admission. Keep the existing [38-case gate](../metrics/blocky-quality-gate.json)
as a regression comparator, not a claim about every legal combination.

Use the [reference recipes](../../../images/recipes/) and
[census tooling](../../../tools/census/) to prioritize individual cases
within a group. Measure actual usage and paired tool-on/off results at
comparable bytes. Do not infer frequency or benefit from an enable flag.

## Ordered work

| Priority | Feature group | First work and evidence needed |
| ---: | --- | --- |
| 1 | General adaptive partitioning | Bounded recursive search verified for I400, I420 and I444; see below. |
| 2 | Complete directional prediction, MRLS and chroma modes | Bounded joint search verified in all three formats. UV Smooth and outward 16x16 UV remain excluded by parity; see below. |
| 3 | Broader transform sizes and types | Bounded I400 search verified: independent 8x8 choices, 8x16/16x8 and wider 16x16 AC, one-axis transforms and full identity. |
| 4 | Better coefficient optimization and trellis search | Ordinary 8x8 luma DCT trellis verified for I400 and admitted joint I420/I444 trees, with selective wider UV search. |
| 5 | DIP and IBP | Implement data-driven and bi-directional intra predictors separately; verify their references, syntax, edge handling and incremental wins. |
| 6 | TCQ and parity hiding | Add normative state transitions and parity constraints independently of ordinary trellis optimization. Test valid combinations, sign boundaries and tool-off decisions. |
| 7 | Quantization matrices | Start with predefined matrices and matched inverse quantization. Consider custom signaling after measuring gains on textures and gradients. |
| 8 | Spatial delta-Q and adaptive quantization | Allocate bits by region, retaining frame and plane baselines. Test superblock resets, clipping and aggregate quality at matched rate. |
| 9 | Advanced CfL, MHCCP and CCTX | Extend explicit CfL with adaptive subsampling and derived prediction; trial multi-hypothesis prediction and cross-chroma transforms separately. Check Y invariance and both UV planes. |
| 10 | Complete deblocking, CDEF and restoration | Extend fixed-grid filters to mixed trees, edges, color and plane deltas. Add secondary strengths, custom Wiener taps, pixel-classified and switchable restoration with stage-by-stage parity. |
| 11 | CCSO and GDF | Add cross-component sample offset and guided filtering independently, then verify the normative filter order and combined output on sharp edges. |
| 12 | Palette, FSC and IntraBC | Extend P3's 8x8 forward skip coding (FSC) to screen-content search. Test indexed graphics and prove block-copy references are already reconstructed and legal. |
| 13 | Lossless encoding | Admit qindex zero with lossless transforms, syntax and filter constraints. Require decoded pixels identical to source, including odd chroma extents. |
| 14 | Segmentation and extended segmentation | Start with non-temporal segment maps and ALT_Q, then matrix selection and mixed lossless regions. Verify segment boundaries and dependencies on 7, 8 and 13. |
| 15 | Larger superblocks and multiple tiles | Add 128/256 geometries and independent tile state with bounded workspace. Check uniform and nonuniform layouts, context resets and both filter-boundary policies. |
| 16 | Rate control and target file size | Use complete encodes to build a quality ladder and deterministic target-size search. Apply the original plan's `max(32 bytes, 2%)` tolerance where feasible and report impossible targets explicitly. |
| 17 | 10-bit encoding | Extend the verified paths to higher precision, starting with supported I420/I444 combinations. Test high-range arithmetic, rounded filters and independent 10-bit reconstruction. |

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
[rectangle traversal](../spec-notes/m3-large-partitions.md) provides the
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
tree. See [reference derivation](../spec-notes/directional-intra-model.md).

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
[experiment log](../log.md) separates the speed-only result.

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
retain DC chroma in the joint candidate. The [model notes](../spec-notes/directional-intra-model.md)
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
from 307,160 to 393,448 bytes. The [log](../log.md) records the compiler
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
See the [log](../log.md) for timing caveats and rejected alternatives.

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
10.78 s for I444. See the [log](../log.md) for additional control cases.

Non-DCT and larger luma transforms, other color seeds and an actual UV
coefficient trellis remain extensions. Next roadmap group: Priority 5,
DIP and IBP.

## Running the gates

Run the encoder-local checks with explicit validator paths, for example:

```sh
make -C experimental/encoder test-unit \
  PROJECT_DECODER="$PWD/build/host-debug/av2heif-decoder"
make -C experimental/encoder blocky-quality-gate \
  AVMDEC="$PWD/build/reference/avm-current/avmdec" \
  PROJECT_DECODER="$PWD/build/host-debug/av2heif-decoder"
```
