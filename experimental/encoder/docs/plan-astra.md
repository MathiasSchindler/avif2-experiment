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
| 1 | General adaptive partitioning | Start with I400 prediction rectangles, then bounded recursive split/no-split search. Prove independent child modes and exact traversal; see below. |
| 2 | Complete directional prediction, MRLS and chroma modes | Model actual reconstructed reference availability for outward angles and extra reference lines. Resolve mixed UV prediction mismatches before combining them with CfL. |
| 3 | Broader transform sizes and types | Expand DCT/ADST choices to rectangular leaves, larger AC blocks, flip-ADST and identity. Verify basis orientation, scans and EOB-dependent signaling. |
| 4 | Better coefficient optimization and trellis search | Compare a bounded ordinary trellis with existing zero/adjacent-level refinement. Cross-check tiny cases against exhaustive rate and distortion. |
| 5 | DIP and IBP | Implement data-driven and bi-directional intra predictors separately; verify their references, syntax, edge handling and incremental wins. |
| 6 | TCQ and parity hiding | Add normative state transitions and parity constraints independently of ordinary trellis optimization. Test valid combinations, sign boundaries and tool-off decisions. |
| 7 | Quantization matrices | Start with predefined matrices and matched inverse quantization. Consider custom signaling after measuring gains on textures and gradients. |
| 8 | Spatial delta-Q and adaptive quantization | Allocate bits by region, retaining frame and plane baselines. Test superblock resets, clipping and aggregate quality at matched rate. |
| 9 | Advanced CfL, MHCCP and CCTX | Extend explicit CfL with adaptive subsampling and derived prediction; trial multi-hypothesis prediction and cross-chroma transforms separately. Check Y invariance and both UV planes. |
| 10 | Complete deblocking, CDEF and restoration | Extend fixed-grid filters to mixed trees, edges, color and plane deltas. Add secondary strengths, custom Wiener taps, pixel-classified and switchable restoration with stage-by-stage parity. |
| 11 | CCSO and GDF | Add cross-component sample offset and guided filtering independently, then verify the normative filter order and combined output on sharp edges. |
| 12 | Palette, FSC and IntraBC | Test indexed graphics, transform-skip-like residuals and repeated patterns. Prove block-copy references are already reconstructed and legal. |
| 13 | Lossless encoding | Admit qindex zero with lossless transforms, syntax and filter constraints. Require decoded pixels identical to source, including odd chroma extents. |
| 14 | Segmentation and extended segmentation | Start with non-temporal segment maps and ALT_Q, then matrix selection and mixed lossless regions. Verify segment boundaries and dependencies on 7, 8 and 13. |
| 15 | Larger superblocks and multiple tiles | Add 128/256 geometries and independent tile state with bounded workspace. Check uniform and nonuniform layouts, context resets and both filter-boundary policies. |
| 16 | Rate control and target file size | Use complete encodes to build a quality ladder and deterministic target-size search. Apply the original plan's `max(32 bytes, 2%)` tolerance where feasible and report impossible targets explicitly. |
| 17 | 10-bit encoding | Extend the verified paths to higher precision, starting with supported I420/I444 combinations. Test high-range arithmetic, rounded filters and independent 10-bit reconstruction. |

## Priority 1: prediction partitions

**Status: first I400 increment admitted.** The [P1 report](../metrics/astra-p1-gate.json)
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
2. **Exact subtree competition (first increment implemented).** Trial the
   parent and its two proposed children from the same entropy, neighbor
   and pixel state. Include split syntax in the terminated-prefix rate.
   Accept a local change only if bits and SSE do not increase and one
   decreases. Replay stored decisions and check tile bytes and SSE before
   comparing complete OBUs. Next, evaluate both legal axes against the
   parent on a small exhaustive oracle; measure how often the shortlist
   misses the best branch and whether the extra trials justify their cost.
3. **Expand depth and shapes.** Add 8x8 prediction leaves, then larger
   parents and legal uneven splits. Cap depth, candidate count and scratch.
   Use a distortion lower bound for pruning; retain an unpruned small oracle.
4. **Color and filters.** Derive legal chroma leaves and reference
   availability for I420 and I444, including semi-decoupled trees. Derive
   filter edges from actual transforms instead of assuming a fixed grid.
5. **Admission.** Check deterministic pixels and bytes, not just split
   counters. Report strict gains and regressions against the pre-Astra
   search on prepared images and on opposing edge orientations. Update the
   matrix, [experiment log](../log.md) and evidence with each admitted step.

Run the encoder-local checks with explicit validator paths, for example:

```sh
make -C experimental/encoder test-unit \
  PROJECT_DECODER="$PWD/build/host-debug/av2heif-decoder"
make -C experimental/encoder blocky-quality-gate \
  AVMDEC="$PWD/build/reference/avm-current/avmdec" \
  PROJECT_DECODER="$PWD/build/host-debug/av2heif-decoder"
```
