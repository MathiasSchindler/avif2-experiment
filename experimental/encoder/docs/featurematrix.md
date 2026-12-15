# AV2 still-image encoder feature matrix

This inventory covers **the encoder**, not everything the decoder accepts or
AVM can enable. A sequence flag, generated probability table, model or trial
counter alone does not establish emission. See the [CLI contract](development.md#cli-reference),
[quality evidence](results.md), [experiment log](log.md) and
[feature checklist](plan.md).

**Implemented** means reachable and tested on the stated profile.
**Partial** means a restricted, validated subset. **Disabled** means fixed
off or inferred off. **Not implemented** means there is no production path.
**Out of scope** means deliberately outside the [experiment](development.md#explicit-non-goals).

## Current practical profile

The default is `--search rd`: one deterministic, quality-first search, not
a speed preset. Input is 8-bit I400, I420 or I444, 1..1440 pixels per axis,
qindex 1..255 (default 100). Output is one independently decodable, one-tile
closed-loop key picture in raw AV2 OBU form. Not every tool is eligible for
every size, format or other tool combination.

The [current Astra gate](../metrics/astra-p1-tree64-gate.json) covers 24 Baya points
(eight qindices in three formats) and 14 prepared I400 photographs. It checks
default CLI versus core OBU bytes, active-plane SSE and actual local pixels
versus both AVM and the project decoder. Baya has an aggregate byte budget;
the 17 q100 images also have individual M1 byte and per-plane SSE ceilings.
The [M2](../metrics/blocky-m2-gate.json) and [M3](../metrics/blocky-m3-gate.json)
snapshots separate wider residual search from filtering. Against the
[32×32 gate](../metrics/astra-p1-tree32-gate.json), Baya I400 q80 and Jinan
q100 improved in bytes, Y SSE and boundary error. SSIM rose on Jinan and
fell slightly on Baya. The other 36 streams
were byte-identical. The [90-case M4 comparison](results.md#m4-aggregate-ac-comparison)
has a separate aggregate byte budget; it is not a single-image rate controller.

## Picture structure and I/O

| Feature | Status | Behavior and limits |
| --- | --- | --- |
| Elementary stream | Implemented | Temporal delimiter, sequence header and combined closed-loop key frame OBU with canonical LEB128 lengths and termination. |
| Single-picture syntax | Implemented | Reduced still header, layer zero, immediate display, fixed reference and timing semantics. |
| Separate frame header and tile groups | Not implemented | Only the combined frame form is written. |
| Profile, level and color signaling | Partial | Format-specific profile and fixed color configuration, level derived by picture size. No general level/tier, colorimetry or siting controls. |
| 8-bit I400/I420/I444 | Implemented | Includes odd dimensions, ceil-divided I420 chroma and internally extended coded edges. Output retains active dimensions. |
| 10/12-bit and I422 | Not implemented | No higher-precision sample path or other subsampling layouts. |
| Independent crop window and super-resolution | Disabled | No separate display crop or upscaling. |
| Tiling | Partial | One tile with persistent above and entropy state. No multi-tile layout, tile groups or cross-tile filtering choice. |
| Raw planar inputs | Implemented | Checked plane spans and strides. CLI stride override is I400-only. |
| PNG and BMP | Partial | Documented dependency-free 8-bit subsets. Gray becomes I400; color becomes I444. Alpha is not preserved. |
| Other image/video input formats | Not implemented | No JPEG, WebP, AVIF, Y4M or video-sequence reader. |
| Metadata and grain | Disabled | No metadata OBU or film-grain parameters. |
| Containers and auxiliary images | Out of scope | No AVIF/HEIF, IVF, ICC, Exif, XMP, alpha or depth output. |
| Temporal and layered coding | Out of scope | No video motion search, inter prediction, frame reordering, hidden frames, scalability layers or multiple operating points. |

## Blocks and prediction

| Feature | Status | Behavior and limits |
| --- | --- | --- |
| Superblocks | Partial | 64x64, row-major; above state persists and left state resets at each superblock row. No 128x128 or 256x256 superblocks. |
| Boundary-implied partitions | Implemented | Normative MI alignment and inferred out-of-frame branches. Depth-first horizontal/vertical traversal reaches 8x8, 8x16, 16x8 and 16x16 prediction leaves. |
| Adaptive prediction partition search | Partial | All three formats: nine choices per eligible full 16x16 parent, including both axes and independent child subdivision to 8x8. Larger pictures shortlist parents by source gradients. See [Priority 1](results.md#priority-1-prediction-partitions). |
| Extended and uneven partitions | Partial | [Bounded P1 search](results.md#p1-completion-upper-tree-competition) in all formats: both 64×64 orientations, binary or uneven A/B halves, and binary or three-way 32×32 layouts. At most four upper regions per picture. Not the entire AV2 partition alphabet. |
| Semi-decoupled partitioning (SDP) | Partial | Y then UV per superblock. The upper pass follows the selected root orientation with spatially matched DC-predicted chroma coefficients and independent UV rectangles. The joint prediction candidate pairs adaptive Y with fixed UV leaves. |
| Luma and chroma DC | Implemented | Reconstructed neighbors, neutral fallback, padded reference bounds and rectangular chroma rounding. |
| Directional/angular prediction | Partial | All three formats rank 56 classic luma tokens on four lines, including outward angles. The best extra predictor per eligible leaf enters exact residual trials. |
| Intra edge filtering and MRLS | Implemented | Joint 8x8 luma prediction uses IDIF, Smooth-sensitive filtering on line zero, and lines 1, 2 and 3 with optional secondary-line blending. Chroma uses linear interpolation without MRLS. |
| Smooth and Paeth | Partial | Default RD tries Smooth, Smooth-V, Smooth-H and Paeth per luma leaf with reconstructed-cell availability. `intra` remains a whole-image comparator. |
| Explicit chroma from luma (CfL) | Partial | Signed U/V alpha search from -8 to 8 against unfiltered reconstructed Y, downsampling index zero. Fixed pass requires zero deltas; joint search can reuse winning plane deltas on 16-aligned images. |
| Other non-DC UV prediction | Partial | On aligned inputs with both references: Paeth plus all eight directional bases in I420 and effective 90..180 degree angles in I444. Same-base delta inheritance. Smooth-family and outward 16x16 UV fail independent parity and remain disabled. |
| Derived alpha, adaptive CfL downsampling and MHCCP | Not implemented | Explicit CfL only. |
| Data-driven intra prediction (DIP) and intra bi-prediction (IBP) | Disabled | No search or reconstruction path. |
| Screen-content coding | Partial | I400 can signal forward skip coding (FSC) for 8x8 identity transforms. No palette or intra block copy (IntraBC) search. |

## Transforms, coefficients and quantization

| Feature | Status | Behavior and limits |
| --- | --- | --- |
| DCT_DCT | Implemented | Scalar forward analysis and inverse reconstruction. I400 supports 8x8 and native 8x16, 16x8 and 16x16 with up to 24 diagonal positions. |
| Chroma transforms | Implemented | I420 uses 4x4, 4x8, 8x4 and 8x8. I444 uses 8x8, 8x16, 16x8 and 16x16. The mixed-mode search uses implicit DCT_DCT, ADST_DCT, DCT_ADST and ADST_ADST on square 8x8/16x16 UV. |
| Transform partition search | Partial | A fully visible I400 leaf with an ordinary predictor may replace two or four 8x8 transforms with a single larger DCT. Color retains 8x8 Y and geometry-derived UV sizes. |
| ADST, hybrid and flip-ADST | Partial | I400 8x8: independent prediction-dependent indices per transform. Ordinary EOB=1 infers DCT_DCT. See [Priority 3](results.md#independent-transforms-and-native-rectangles). |
| Identity and one-dimensional transforms | Partial | I400 8x8: full identity via FSC, or Paeth with V_DCT, H_DCT or H_ADST and class-specific scans. |
| IST and CCTX | Not implemented | No nonzero secondary transform or cross-chroma transform search. |
| Skip, DC and AC coding | Implemented | Adaptive all-zero, EOB, base, BR, remainder and sign syntax; immediate coefficient-context commits and U-to-V skip context coupling. |
| Residual optimization | Partial | Wide Y search adds eight magnitude-ranked positions to the initial eight, allows 12 nonzeros and magnitude 127, and refines levels by zeroing or stepping by one. UV uses eight positions (16 on shortlisted high-error blocks after luma trellis) and magnitude 63. |
| Ordinary coefficient trellis | Partial | I400 and admitted joint I420/I444 trees: up to 12 positions and four paths on full 8x8 DCT_DCT luma blocks. Two-position searches retain all first edits. Exact replay and complete-stream guard. [Color refinement](results.md#color-trellis-and-chroma-recovery) rebuilds CfL, not a UV trellis. |
| Trellis-coded quantization (TCQ) and parity hiding | Disabled | No corresponding state transitions or reconstruction. |
| Base quantizer | Implemented | Lossy qindex 1..255, tied DC/AC configuration. Lossless qindex zero is not supported. |
| U/V plane quantizer deltas | Partial | Default color RD freezes Y for nine frame-delta trials. The separate `plane-qdelta` comparator tries shared deltas and at most one independent pair under a two-byte cap. |
| Spatial delta-Q, adaptive quantization and segmentation | Disabled | No per-block map, segment ALT_Q or extended segmentation. |
| Quantization matrices | Disabled | No predefined or custom matrices. |

## Reconstruction and filters

| Feature | Status | Behavior and limits |
| --- | --- | --- |
| Closed-loop reconstruction | Implemented | Prediction uses previously reconstructed samples. Active pixels include clipping, dequantization, inverse transforms and all selected post-filters. |
| Deblocking | Partial | Wide, recursive and extended angular passes: Y on 8-aligned axes above 64; UV on 16-aligned inputs with luma filtering. Color requires zero qdelta. Actual transform geometry determines mixed-tree edges and spans. |
| CDEF | Partial | Eligible I400 wide pass, primary strengths 4/8/12 against off, one strength per frame, damping 4, no secondary taps. |
| Loop restoration | Partial | I400 after CDEF: merged initial non-separable Wiener versus off per 64x64 unit. No custom taps, pixel-classified Wiener, switchable or chroma restoration. |
| CCSO and GDF | Disabled | Neither cross-component sample offset nor guided detail filtering is signaled. |

## Search, entropy and measurement

| Feature | Status | Behavior and limits |
| --- | --- | --- |
| Combined block-local RD | Implemented | Live writer/CDF/context trials compare seven Y modes and skip/DC/AC. Wider passes run when an axis exceeds 64 and both exceed 8. Tiny color inputs with an axis at most 8 use bounded syntax. |
| General joint search | Partial | Earlier streams compete against bounded alternatives using complete bytes. Search is not exhaustive across legal trees, filters and transforms. |
| Compatibility and probes | Implemented | `bounded` is the M0 AC comparator, `off` is DC-only, `partition-rd` retains small transform probes. These are not separate quality presets. |
| Rate control and target size | Not implemented | Qindex is specified directly; tools-only target-size experiments are not a production rate controller. |
| Range coding and syntax helpers | Implemented | Forward carry handling and termination, capacity errors, literals, signed values, UVLC/SVLC, `ns`, subexponential coding, recentering and alignment. |
| CDFs and contexts | Partial | Hash-locked subset for emitted symbols, all 125 adaptation parameter combinations, trial rollback and tile-persistent state. Not the complete AV2 inventory. |
| SSE and PSNR | Implemented | The CLI reports active-pixel SSE and luma PSNR for grayscale, and separate Y/U/V SSE for color. The benchmark tools derive PSNR from SSE. |
| SSIM and boundary error | Partial | Gate tools compute deterministic luma SSIM and signed gradient error at 8x8 edges. SSIM is not a core search objective. |

Update a row only after validating the **emitted** stream. `rd_horizontal_splits`
and `rd_vertical_splits` count emitted prediction splits. `rd_partition_selected`
refers to the older 16x16 transform decision. `tree_selected` identifies
recursive output; `tree_angular` counts blocks using the additional predictor.
`tree_parents32` and `tree_trials32` include rejected work. `tree_changed32`
counts emitted choices different from the seam proposal and `tree_three32`
counts three-way nodes in the admitted comparison pass.
`tree_roots64`, `tree_halves64` and `tree_trials64` report work even when
rejected. `tree_changed64` and `tree_vertical64` count changed upper
layouts and vertical full roots in the emitted upper candidate.
`tree_outward`, `tree_blended` and `tree_mrl1` through `tree_mrl3` count
overlapping subsets of those blocks. `tree_uv_directional` and `tree_uv_paeth`
count emitted UV modes. `tree_tx_hybrid`, `tree_tx_flip` and `tree_tx_ac16`
count emitted transform choices; `tree_tx_rect` counts non-DCT 8x8 types
on rectangular leaves, not native rectangles. `tree_tx_8x16`, `tree_tx_16x8`,
`tree_tx_wide16`, `tree_tx_vert`, `tree_tx_horiz` and `tree_tx_identity`
count the corresponding emitted transforms. `tree_tx_mixed` counts leaves
with different signaled indices. `tree_trellis_blocks`, `tree_trellis_joint`
and `tree_trellis_eob` report emitted edits, including overlapping subsets
for multiple levels and EOB changes. `tree_trellis_uv` counts wider U or V
search winners in admitted color refinements. `tree_trellis_trials` counts Y work
even on rejection. Other `tree_*` and `rd_candidate_*` counters describe trials,
not necessarily emitted tools. See [spec notes](spec-notes/) for syntax derivations.
