# Classic directional intra model for fixed production leaves

This note distinguishes the default RD path from the earlier whole-stream
comparators. `--search directional` compares cardinal DC/V/H. The broader
`--search directional-full` production path admits joint tokens 26..54,
covering V through D113/D135/D157 to H and every legal delta whose mapped
angle remains in 90°..180°. All 56 classic joint modes are implemented and
exercised by `--search directional-full-exact` and the syntax/kernel tests.
Those explicit comparators do not select nonzero MRLS.

## Default RD: extended I400 references

The [MRLS gate](../metrics/astra-mrl-gate.json) covers a separate default
I400 pass using all 56 classic tokens, including outward D45/D67/D203.
For each eligible prediction leaf the first 8x8 transform ranks angles
by active SSE on lines 0..3. Tokens 9..64 represent line zero; adding
56 per extra line lets the stored mode byte replay both decisions. Only
the base joint mode participates in luma neighbor reordering.

- Require both edges. Count contiguous reconstructed 4x4 cells to the
  right of the top edge and below the left edge, stopping at the first
  unavailable cell. The row above the superblock can extend to the right;
  the column to its left stops at the bottom of that superblock. Repeat
  the last available sample to fill the projection.
- For line `m`, sample column `x-1-m` and row `y-1-m` except that the top
  of a superblock always uses row `y-1`. Build distinct above and left
  corner samples at indices `-1` through `-1-m`. Availability still uses
  the adjacent cells. Rebuild these edges after each transform commit.
- Add angle offsets `{0,1,-1,0}` respectively. Only line zero applies the
  Smooth-sensitive edge filters. IDIF projection uses the selected line
  distance and extends the maximum base by `2*m`.
- `mrl_index` context counts nonzero-line neighbors among the first two
  available positions in the same superblock row: bottom-left, top-right,
  then the starts of the left and top edges. Both may lie along one edge.
  The original single-line candidate always writes `mrl_sec_index=0`.

## Joint RD: secondary prediction and color

For nonzero lines, the joint candidate also ranks `mrl_sec_index=1`.
Predict twice with the same line-adjusted angle: once on the distant
line and once on the adjacent unfiltered edge with zero projection
offset. Combine samples as `(far + near + 1) >> 1`. The secondary context
counts **blended** neighbors among the same two positions used for the
primary context. Keep usage separate from the six-bit joint mode through
trial rollback, mode reordering and replay.

For UV, use the luma mode at the top-left of the chroma block, stripping
the reference-line band but keeping the luma delta when bases match.
Select a shared U/V predictor on the reconstructed borders of completed
leaves. Reprice the complete interleaved tile after chroma reconstruction
and verify the replayed Y SSE. The previous complete stream still wins
ties. Only the fixed square UV grid on 16-aligned inputs uses mixed modes.

Controlled 64x64 probes varied the colocated luma mode and chroma mode
while holding the levels fixed. With `enable_chroma_dctonly=1`, the project
validator and AVM disagreed even for V and H when residuals were present.
With `enable_chroma_dctonly=0`, applying the normative `Mode_To_Txfm`
mapping restored parity for the admitted modes. Use ADST vertically for
V/D67/D113, horizontally for H/D157/D203, on both axes for D135/Paeth,
and DCT on both axes for DC/D45/CfL. These are inferred transforms, not
an extra transform type symbol.

Even prediction-only probes disagreed for Smooth-family UV. Outward
16x16 UV also differed at corners, so only 8x8 UV uses outward angles.
Do not infer general decoder support from the earlier one-leaf syntax
tests. See the [P2 report](../metrics/astra-p2-gate.json) for emitted wins.

The following sections describe the original explicit comparators and
their historical gates, not the eligibility of the default RD passes.

## Enablement and syntax

The production sequence disables DIP and IBP while enabling intra edge
filtering and MRLS syntax. A directional luma mode additionally codes
`mrl_index=0`; merely replacing the existing DC `y_mode_index` is not
conforming. Color leaves code `is_cfl=0`.

General mode syntax uses the normative neighbor reordering, `y_mode_set`,
`y_mode_index`, six-symbol `y_mode_offset`, and literal mode ranges. UV syntax
uses the eight-symbol CDF plus the extended literal and inherits the luma angle
delta when the colocated base modes match.

For every luma leaf the ordered surface is:

1. `y_mode_set=0`;
2. `y_mode_index` in context 0, 1, or 2, equal to the count of directional
   left/above mode neighbors;
3. `fsc_mode=0`; and
4. for V/H, `mrl_index=0` in context 0.

At 8x8 with no reordering, DC/V/H indices are 0/5/6. Larger fixed leaves
reorder directional joint modes using left then above neighbors, followed by
the normative default order. With a DC/V/H-only candidate set, V/H remain
within the first eight symbols, so `y_mode_offset` is never needed.

Color codes `is_cfl=0`, then `uv_mode`. If colocated luma is V/H, UV context 1
places the colocated mode at symbol 0 and DC at symbol 1. With colocated DC,
context 0 maps DC/V/H to symbols 0/5/6. Chroma inherits a zero angle delta
when it matches luma and has no separate MRLS syntax.

## References and kernels

Prediction is per transform in reconstruction order, not once per partition
leaf. Luma 16x16, 8x16, and 16x8 leaves therefore expose references created by
earlier 8x8 transforms in that same leaf. Above reconstructed state persists
across superblock rows. Left reconstructed pixels naturally persist across
adjacent superblocks in a row; the first transform at x=0 has no left edge.

Pure vertical copies the reconstructed top sample for each column into every
row. Pure horizontal copies the reconstructed left sample for each row into
every column. A short available edge repeats its final sample. If the selected
edge is absent, V uses `left[0]` or neutral 127; H uses `above[0]` or neutral
129. These asymmetric neutral values are normative midpoint-minus/plus-one,
not DC's neutral 128. Cardinal 90/180 prediction returns before edge filtering,
interpolation, or IBP.

Non-cardinal luma prediction uses the published four-tap IDIF table. Chroma
uses two-sample linear interpolation. Both use the normative derivative table,
wide-angle thresholds, edge extension, corner filtering, and strength-based
edge filtering. The generated constants are hash-locked to the published AV2
attachments by `tools/generate_directional_tables.py`.

The project-decoder kernel comparison covers all 56 tokens for luma and chroma
at 4x4, 4x8, 8x4, 8x8, 8x16, 16x8, and 16x16: 784 comparisons. The complete
syntax test additionally decodes every luma joint token and representative
chroma base/inherited-delta streams identically in pinned AVM and the project
decoder.

## Deterministic comparison against DC

The model clones the exact forward range-writer and adaptive CDF state.
Production performs deterministic complete-stream DC/V/H trials and scores:

```text
cost_q8 = total plane SSE * 256 + complete stream bits
```

Directional admission additionally requires no per-plane SSE or byte
regression. Ties retain DC, then V, then H. Complete coefficient-rate and OBU
cost are therefore included.

## Frozen evidence and limits

`tests/directional_intra_vectors.json` locks flat, horizontal/vertical
gradients, quadrant edges, and a hash-identified prepared pitti-ceiling crop
for 8x8, 8x16, 16x8, and 16x16 in I400/I420/I444. It also locks missing/short
edge behavior, exact syntax tell transitions, and a 128x128 two-by-two
superblock availability trace.

Local model tests establish syntax mapping, rate accounting, stable ties, the
requested matrix, and cross-leaf/superblock availability. Test-only drivers
link the pinned AVM library's 8x8/16x16 V/H kernels and the project decoder's
cardinal dispatcher; both reproduce the frozen copy kernels exactly. A
`tests/test_directional_intra_production.py` locks search-off compatibility,
I400/I420/I444 complete-stream parity between pinned AVM and the project
decoder, no SSE/byte regression, and three targeted wins. The default remains
off because the 90-case production policy remains too expensive for an
implicit default.

## Production bounded directional candidate evaluation

`tools/directional_fast_search.py` validates the production two-stage policy.
The prefilter measures source-edge DC/V/H predictor SSE after fitting the
single transform-local constant residual already represented by the production
DC coefficient. Pictures no larger than 64x64 are always shortlisted. Larger
pictures are shortlisted only when the best cardinal score is at most
3686/4096 of DC. This stable threshold prunes 18 of the locked 90 cases before
any directional stream trial.

The independent 140-case model uses transactional range-writer and CDF clones.
Each leaf trial starts from the committed state, measures its exact tell delta,
and is discarded without mutation. A candidate is safely pruned when its
distortion-only lower bound already exceeds the incumbent exact RD cost. This
evaluates 253 of 420 candidates, prunes 167, and agrees with all 140 exhaustive
choices. The winner alone advances the writer and adaptive CDF state.

For production, shortlisted pictures use the validator-exact full-stream
DC/V/H result. Each mode encode rebuilds the writer and CDFs from the same
state, and only the selected mode is encoded again into caller-visible output.
A distortion-times-256 lower bound safely skips exact rate comparison once a
candidate already loses to the incumbent. The result is committed only if
bytes and every plane SSE are no worse than a fresh search-off encode; this is
the stream-level transaction that prevents qdelta or entropy-state changes
from being mistaken for directional gain. Stable comparison order is DC, V, H,
so exact ties fall back to DC.

The frozen `metrics/directional-fast-search.json` covers the locked 90 cases
and the independent 140 cases. It records 90/90 safe-oracle decision agreement,
72 shortlisted cases, 18 early-pruned cases, 12 committed wins, and deterministic
reruns for all 72 shortlisted results. Exhaustive search changed 15 outputs;
the nonregression transaction rejected three and committed 12. The integrated
policy runtime is 262.186 s, below the 600 s gate.
Aggregate bytes improve 278134 to 276771 and aggregate Y/U/V SSE does not
regress. The nine I400 horizontal-edge, vertical-edge, and diagonal-edge cases
form the directional subset: 525 to 456 bytes (13.143%) at identical SSE.
The independent complete decode matrix records 276771 production bytes and
decoded aggregate Y/U/V improvements of 3622/44314/529398, with exact pinned
AVM/project parity, deterministic reruns, and a 7263744-byte peak workspace.

The ordinary default remains search-off because this runtime is acceptable for
an explicit quality mode but too expensive as an implicit default. Explicit
search-off streams retain their locked hashes.

`metrics/full-directional-gate.json` freezes 28 generated and prepared
I400/I420/I444 cases at qindex 100. The corrected production-safe search
applies the 29-token profile to luma and retains DC chroma. It passes all
cases with deterministic output, exact local/pinned-AVM/project parity, 21
strict wins, 12 prepared-image wins, 17,403,864 aggregate SSE reduction,
one fewer byte, and a 33.3 ms median measured process time.

**Explicit directional-full status:** the original 90°..180° profile is
unchanged. For the broader default path see the RD section above.
