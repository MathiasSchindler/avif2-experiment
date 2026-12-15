# AV2 still-image encoder: feature checklist

This is the single work queue for the [encoder](../README.md). The goal is
one deterministic, quality-first encoder for the useful spatial tools in
[`spatial-still-8bit`](../../../images/recipes/encodings.json). Matching
AVM's output bytes is not a goal. See the [feature matrix](featurematrix.md)
for current limits, the [development guide](development.md#common-admission-rule)
for acceptance rules and the [measurements](results.md) for evidence.

**Next new feature: P5, DIP and IBP.** The bounded versions of P1–P4 have
passed their gates. Their broader extensions are separate rows below. They
do not have to be exhaustive before P5 can start.

## How to read the table

Use **P1–P17** for the ordered Astra priorities. To disambiguate older
references, **M0–M10** mean the original bring-up milestones and **B0–B7**
mean the milestones previously called M0–M7 in the blockiness plan. Thus
M4 is the original AC milestone, B4 is partition and transform search, and
P4 is coefficient optimization. IDs in the same cell refer to the same work.

- **Fully implemented**: reachable and verified for the scope named in that row.
- **Partially implemented**: some of the scope works, or a required exit check is outstanding.
- **Not implemented**: no admitted implementation for that feature. A model,
  decoder capability or syntax flag alone does not count.

## Features and acceptance criteria

| ID | Feature | Status | Evidence or remaining work |
| --- | --- | --- | --- |
| M0 | Isolated Linux x86-64 build | Fully implemented | Freestanding C11, static executable, checked buffers, syscall backend and [dependency and ELF audits](development.md#build-and-checks). |
| M0 | Input and atomic output | Fully implemented | Packed I400/I420/I444 and the documented PNG/BMP subsets. Check dimensions, strides, aliases and capacity before replacing output. |
| M1 | Single independently decodable still | Fully implemented | Sequence header, closed-loop key picture, OBU lengths and one tile. [Constant 8×8 reference](development.md#reference-modes-and-vectors) decodes to 64 samples of 128. |
| M2 | Entropy writer and syntax helpers | Fully implemented | Range coding, CDF adaptation, bypass, carry, termination and exhaustion. [Transcript and stream matrices](spec-notes/m2-validator-matrix.md) cover the admitted syntax. |
| M3 | Grayscale DC baseline | Fully implemented | Qindex 1–255, padded transforms, active crop, odd edges and row-major 64×64 superblocks. [Corpus and qindex sweeps](m3-benchmark.md). |
| M3, M5 | Scalable caller-owned workspace | Fully implemented | Overflow-checked sizes, alignment, independent plane strides and atomic failure for 1–1440 pixels per axis. |
| M4 | Scalar transforms and quantization | Fully implemented | [8×8 DCT model](spec-notes/ac8x8-model.md), signed levels, scans, EOB, base, base range, remainder and inverse clipping. Shape and type extensions are under P3. |
| M4 | Original AC versus DC exit comparison | Fully implemented | [90-case aggregate gate](results.md#m4-aggregate-ac-comparison): fixed source, format and qindex, 278,102 vs 278,134 complete bytes. All three pooled PSNRs improved; texture Y SSE fell 56.9% with 18/27 AC wins. This is not a per-image size cap. |
| M5 | 8-bit I420 and I444 | Fully implemented | [Chroma geometry and rounding](spec-notes/m3-chroma-8x8.md), separate U/V contexts, odd edges and chroma AC. Higher precision is tracked under P17. |
| M5, B1 | Frame U/V quantizer deltas | Fully implemented | [Explicit comparator](spec-notes/m3-plane-qdelta-model.md) preserves Y with a two-byte allowance. Default RD checks nine pairs with Y fixed during these trials. |
| B0 | Diagnose blocking | Fully implemented | [Baya sweep](../metrics/blockiness-m0.json) measures bytes, plane error, luma SSIM and source-relative boundary error. More residual capacity was the first priority. |
| B1, M6 | Combined block-local rate-distortion search | Fully implemented | [Transactions](spec-notes/blocky-m1-rd-transaction.md) restore writer, CDFs, neighbors and pixels. Seven luma predictors compete with skip, DC and AC. [27-case gate](../metrics/blocky-m1-gate.json). |
| B2, M4 | Wider luma DCT residual search | Fully implemented | Eight original positions plus eight ranked positions, up to 12 nonzeros and magnitude 127. Zero and adjacent-level edits; [38-case gate](../metrics/blocky-m2-gate.json). |
| B3, M7 | Bounded deblocking | Fully implemented | Off and nonzero levels, transform-aware edges, exact filtered pixels and [measured wins](../metrics/blocky-m3-gate.json). Broader coverage is P10. |
| P1, B4, M6 | Bounded adaptive partitioning | Fully implemented | [Nine 16×16 choices](results.md#priority-1-prediction-partitions), 8×8 children, larger seam proposals, selected three-way/uneven shapes and independent chroma rectangles. Cached search matches the small exhaustive oracle. |
| P1 | Broader tree competition | Fully implemented | [Upper-tree gate](results.md#p1-completion-upper-tree-competition): exact comparisons of 18 layouts per shortlisted 64×64 root and three per standalone 64×32 or 32×64 half. Includes larger I420/I444 inputs, inherited chroma traversal, four-way 32×32 and nine-way 16×16 refinement. Bounded, not global exhaustive search. |
| P2, B1 | Luma directions and reference lines | Fully implemented | [56 classic tokens on four lines](results.md#outward-angles-and-reference-lines), secondary blending, reconstructed edge availability and Smooth-sensitive filtering. The residual shortlist is not exhaustive. |
| P2, B5 | Chroma prediction modes | Partially implemented | [Joint search](results.md#joint-prediction-and-secondary-reference-lines) admits DC, explicit CfL, Paeth and selected directions on aligned inputs. Resolve UV Smooth-family and outward 16×16 UV decoder disagreement; extend to partial layouts. |
| P3, B4, B7 | Independent I400 primary transforms | Fully implemented | [Independent 8×8 types](results.md#independent-transforms-and-native-rectangles), DCT/ADST/flip combinations, Paeth one-axis choices, identity via FSC and native 8×16, 16×8 and 16×16 DCT with up to 24 positions. |
| P3, B4 | Broader transform sizes and color search | Partially implemented | Extend luma type and subdivision competition to color and larger legal sizes. Check basis orientation, EOB inference, rectangular scaling, reduced sets and rollback. |
| P3, B7 | Intra secondary transforms (IST) | Not implemented | Add nonzero secondary indices and matching forward/inverse kernels. Validate legal primary/secondary combinations before RD trials. |
| P4, B2 | Ordinary 8×8 luma DCT trellis | Fully implemented | [Beam and exhaustive pair oracle](results.md#priority-4-ordinary-coefficient-trellis). I400 and [admitted joint color trees](results.md#color-trellis-and-chroma-recovery) use live entropy prefixes, exact replay and full-stream fallback. |
| P4 | Trellis beyond the admitted luma subset | Partially implemented | Add non-DCT and larger luma transforms and other color seeds. Check EOB changes, class-specific scans and entropy costs against tiny exhaustive searches. |
| P4 | U/V coefficient trellis | Not implemented | Wider UV search is not a trellis. Price dependent U/V decisions, rebuild CfL from unfiltered Y and retain per-plane error ceilings. |
| M6, B7 | Combined search exit gate | Partially implemented | Existing gates show incremental wins. Verify the original joint-search criterion against the best earlier streams at matched rate, including deterministic search-off controls. |
| P5 | Data-driven intra prediction (DIP) | Not implemented | Derive references, syntax and scalar prediction independently. Test unavailable edges, tool-off fallback and an incremental photographic win. |
| P5 | Bidirectional intra prediction (IBP) | Not implemented | Test blending, angles and reference boundaries separately from DIP and from existing secondary-line blending. |
| P6, B7 | Trellis-coded quantization (TCQ) | Not implemented | Implement normative state transitions and inverse quantization. Compare paths with an independent oracle. The P4 beam does not enable TCQ. |
| P6, B7 | Coefficient parity hiding | Not implemented | Cover sign and magnitude boundaries, eligibility, interactions with TCQ and exact disabled syntax. |
| P7 | Quantization matrices | Not implemented | Start with predefined matrices and matched inverse weights. Measure gradients and textures before considering custom signaling. |
| P8 | Spatial delta-Q and adaptive quantization | Not implemented | Allocate bits by region with superblock resets and clipping. Compare at matched bytes to constant-Q and frame-delta baselines. |
| P9, B5 | Explicit and derived chroma from luma | Partially implemented | Signed alpha −8…8 and subsampling index zero work on eligible frames. Add adaptive subsampling, derived alpha and edge coverage; isolate chroma gains with Y held fixed. |
| P9, B5 | Joint chroma RD | Partially implemented | Compete chroma predictor, residual and plane delta together using actual syntax cost. Report U/V separately on correlated, neutral, saturated and odd-size inputs. |
| P9 | Multi-hypothesis cross-component prediction (MHCCP) | Not implemented | Verify derivation and reference availability before combining with other UV modes. |
| P9 | Cross-component transform (CCTX) | Not implemented | Implement forward/inverse chroma coupling and validate both planes and transform restrictions. |
| P10, B3, M7 | Full deblocking coverage | Partially implemented | Extend the bounded filter to remaining edges, mixed trees, chroma and plane-delta combinations. Compare against off with signed boundary error. |
| P10, B6, M7 | CDEF | Partially implemented | I400 primary strengths 4/8/12 at damping 4 are admitted. Add secondary strengths, color, mixed trees and unit decisions. |
| P10, B6, M7 | Loop restoration | Partially implemented | Initial merged Wiener versus off works after I400 CDEF. Add custom taps, pixel-classified and switchable filters, color and unit-edge tests. |
| P10, B6 | Filter-chain validation | Partially implemented | Preserve intermediate planes and compare after each stage, then verify legal combinations and filtering order on odd and subsampled frames. |
| P11, M7 | Cross-component sample offset (CCSO) | Not implemented | Derive offset signaling and reconstruction. Test independently before combining with restoration. |
| P11 | Guided detail filtering (GDF) | Not implemented | Check the standalone kernel and combined output on sharp edges, with off as a candidate. |
| P12 | Palette | Not implemented | Search indexed colors and maps on flat graphics and text; count complete signaling cost. |
| P12 | Forward skip coding (FSC) for screen content | Partially implemented | P3 uses FSC for 8×8 identity. Extend the search and verify scan, sign and context behavior on graphics. |
| P12 | Intra block copy (IntraBC) | Not implemented | Prove every source block is legal and already reconstructed, including near tile boundaries. |
| P13 | Lossless encoding | Not implemented | Implement qindex zero, required transforms and filter constraints. Require source-identical decoded samples including odd chroma extents. |
| P14 | Segmentation and extended segmentation | Not implemented | Begin with non-temporal maps and ALT_Q. Verify boundaries, matrix selection and mixed lossless regions with P7, P8 and P13. |
| P15 | Larger superblocks | Not implemented | Add 128×128 and 256×256 geometry, traversal, neighbor lifetimes and bounded scratch. Current roots are 64×64. |
| P15 | Multiple tiles and tile groups | Not implemented | Support uniform and nonuniform layouts, independent tile state, context resets and both cross-tile filtering policies. |
| M3, P15 | Images larger than 1440 pixels per axis | Not implemented | Revisit workspace and capacity bounds, then test full images, odd tails and both orientations before increasing the public limit. |
| P16, M8 | Quality ladder | Partially implemented | Direct qindex and measured sweeps exist. Define a stable quality mapping and at least three useful points. Document departures from monotonic size caused by syntax granularity. |
| P16, M8 | Target bytes or bits per pixel | Not implemented | Search bounded complete encodes in caller scratch. Meet `max(32 bytes, 2%)` when feasible, explicitly report impossible targets and commit only the selected stream. |
| P17, M5 | 10-bit stills | Not implemented | Begin with supported I420/I444 configurations. Validate storage, high-range arithmetic, filtered rounding and independent 10-bit reconstruction. |
| M5 | 12-bit API and samples | Not implemented | Reserve a precision-aware interface and extend validation after the lower bit depths are stable. This is not part of P17's 10-bit exit. |
| M9 | Corpus and rate-distortion comparisons | Partially implemented | Extend the [locked baseline](../metrics/encoder-quality-baseline.json) across noise, text and natural detail. Run the [original comparison targets](#original-comparison-targets) and compare with a separately pinned AVM encode. |
| M9 | Validation and resource hardening | Partially implemented | Extend input, capacity, truncation, mutation, sanitizer and deterministic benchmark checks. Record hashes, per-plane and weighted PSNR, SSIM, speed, peak memory and executable size. |
| M10 | Portable backends | Partially implemented | Scalar C core and hosted checks exist. Freeze the backend contract, add another architecture or WebAssembly, audit alignment and endianness and require identical streams and pixels without weakening Linux nolibc. |

## Original comparison targets

These are the original 90-case **DC baseline** objectives, not claims about
the later 38-case RD gate. Use the same source, format and qindex under the
aggregate complete-byte ceiling. M4 closes the AC comparison only; the
other objectives below belong to the broader M9 comparison.

- AC: no aggregate Y SSE increase; at least 8% less Y SSE and 9/27 wins on
  checkerboard and line cases.
- Directional prediction: no aggregate Y SSE increase; at least 10% less
  Y SSE and 12/36 wins on edge and line cases, including both orientations.
- U/V deltas: at least 5% less combined chroma SSE, no worse Y SSE and
  6/24 wins on full color photographs within the aggregate byte budget.
- Combined: meet all three targets with no increase in total bytes or
  aggregate SSE on any plane. Compare peak workspace and median time
  against the original limits of +25% and 4×, respectively.

Keep the [experiment log](log.md) append-only. When a row changes, update
its status, link the evidence and revise the feature matrix if the emitted
profile changed. Container muxing, inter prediction, animation and decoder
integration are [outside this project](development.md#explicit-non-goals).
