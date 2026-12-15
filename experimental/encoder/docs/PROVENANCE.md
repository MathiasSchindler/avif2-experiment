# Encoder-local provenance

All code in this experiment is distributed under the repository's CC0-1.0
license. The sibling `newos` project was reviewed as a CC0 source of
freestanding implementation concepts; it is not a source, build, link, or
runtime dependency.

## Checked substrate

- **Revision:** `57667e4e01f62bc03593e2f84129eca428afaa7b`
- **Reviewed paths:** `src/base.c`, `src/base.h`, `src/shared/limits.h`,
  `src/shared/stddef.h`, and `src/shared/stdint.h`
- **Concepts adapted:** fixed-width freestanding types, checked size
  arithmetic, small memory primitives, bounded caller-owned buffers, and
  sticky error propagation.
- **Local boundary:** `include/encoder/base.h`, `src/memory.c`, and
  `src/writer.c` use encoder-local names and interfaces. No newos file is
  compiled or linked.

The planar input implementation reuses only those already recorded
encoder-local checked-addition, checked-multiplication, bounded-span, and
explicit-ownership patterns. No additional newos source or interface was
copied for the I400/I420/I444 loader.

## Linux x86-64 process substrate

- **Revision:** `972ca695b3f4b401a00f596ed78172dd1ceb03cf`
- **Reviewed paths:** `src/platform/linux/common.h` and
  `src/arch/x86_64/linux/syscall_stubs.S`
- **Concepts adapted:** reading the kernel-provided initial process stack,
  entering without a C runtime, issuing raw Linux syscalls, and terminating
  through the kernel.
- **Local boundary:** `platform/x86_64/start.S` and `platform/linux.c` are
  experiment-specific implementations with only the syscalls required by the
  encoder scaffold.

The reviewed newos revisions declare CC0-1.0. This record covers copied or
adapted concepts and their local ownership boundary; no decoder source,
header, object, library, generated table, or build target is part of the
encoder implementation.

## BMP, PNG, CRC, and zlib/DEFLATE input research

- **Revision:** `972ca695b3f4b401a00f596ed78172dd1ceb03cf`
- **Reviewed paths:** `src/shared/image/bmp.c`,
  `src/shared/image/png.c`, `src/shared/compression/crc32.c`,
  `src/shared/compression/zlib.c`, and their local headers.
- **License checked:** `/home/mathias/newos/LICENSE`, CC0 1.0 Universal.
- **Concepts adapted:** bounded endian reads, BMP signed-height and
  compression classification, PNG chunk walking, nibble-table CRC-32,
  Adler-32, LSB-first DEFLATE reads, canonical Huffman construction,
  stored/fixed/dynamic blocks, and overlapping LZ77 copies.
- **Local boundary:** `include/encoder/image_input.h` and
  `src/image_input.c` use encoder-local interfaces, caller-owned storage,
  stricter subset validation, local unfiltering, and local integer YUV
  conversion. No newos file is compiled, linked, or required at runtime.
  The CLI now maps files through the existing Linux syscall substrate and
  passes typed planes to encoder-local workspace APIs; no external image or
  allocation library was introduced.

## AVM reference decoder/encoder (recorded main revision)

The recorded AVM binaries were built from `main` by
[`scripts/setup-avm.sh --current`](../../../scripts/setup-avm.sh).
This command follows a moving branch; verify the commit and binary hashes
before comparing with frozen results. The default reference path is
`build/reference/avm-current/`.

- **Repository:** `https://github.com/AOMediaCodec/avm.git`
- **Branch/selection:** current `main` (`--current` setup mode)
- **Recorded commit:** `a2354de79c2827628a7bedf80932dbd5433ae47f` (2026-12-15 local build)
- **avmdec SHA-256:** `01af4ccc4af98850449e67af6a97c92e34e036671afb36d63931c1fd133741d7`
- **avmenc SHA-256:** `41735787cdb24179efbe91b5228fb5646a14a95110284cc189141193ae781173`

Historical metrics/log entries may record earlier pinned AVM binaries; those
entries remain historical evidence and are not rewritten. New validation runs
should record the AVM commit and binary hashes they used.

## AV2 v1.0.0 normative CDF attachments

The quality path additionally uses `default_use_wiener_ns_cdf.h` and the
explicit CfL MHCCP, index, sign and alpha rows. The encoder-local generators
pin each normative attachment by SHA-256 and emit the corresponding digest
with the generated rows. `generate_dct16.py` also checks `adst_kernel8.h`
against SHA-256 `3844dbe5dd96926dbdf905eaae7ee33b84214283e9b9712616a6a12072046e58`.

The filters implement subsets of AV2 sections 7.17, 7.18 and 7.20. The
8-bit threshold breakpoints are derived by applying the section 7.17.5
rounding rule to `side_thresholds.h` (SHA-256
`9880d3ac26c5f31372ebeeaeb9302ac07bae51c514c89e58e37e0e8ba763bed0`).
Width-dependent constants use the applicable numerical entries from the
normative `q_thresh_mults.h`, `w_mult.h` and `q_first.h` attachments.
No decoder source, object, or runtime library is used.

`tools/generate_cdf_subset.py` reads only official local specification
attachments corresponding to
`https://av2.aomedia.org/v1.0.0/attachments/`. It verifies each SHA-256,
expected row/value count, ascending Q15 thresholds, parameter index, and
adaptation count before emitting tracked `src/normative_cdfs.inc`. The
generated file records every input hash next to its table.

The 3,806-row subset covers partition, prediction, filter, transform,
quantizer and coefficient syntax for the supported paths. This includes
128 rows from `default_do_uneven_4way_partition_cdf.h` (SHA-256
`a7644325eb682179358f27dc1d788d1c996efec6e23f00e9f512de312ff2d3b3`).
Partition traversal and split contexts follow AV2 sections 5.20.3 and
5.20.5. Directional reference filtering follows the intra prediction
process in section 7.13.2, including `get_filter_type_above` and
`get_filter_type_left` for Smooth-family neighbors.
MRLS, including secondary-line blending, uses the three normative rows from
`default_mrl_sec_index_cdf.h` (SHA-256
`42edaf55429854a15be6ca82d660e39da9192afe300590702d0b1b04d7043d5b`).
The line offsets and reference construction follow sections 7.13.2.7-8
and the sample availability rules in sections 5.20.2.3 and 5.20.7.24.
Mixed UV modes use the inference rules of section 5.20.7.29 and
`mode_to_txfm.h` (SHA-256
`21ae963e4b7fb22e4d4087ff3ee1ecd757b5a09959b65ef512b221e4771bf73e`).
In addition to the 8-point basis, `generate_dct16.py` checks and emits
the normative `adst_kernel16.h` basis (SHA-256
`2772336e86fc63081b5061b8bb3b87e124694ea58fa61975e584b3025cd96a52`).
For luma refinement it checks `fdst_kernel8.h` (SHA-256
`85ea08b28fd7334bb585c41c4e5717e3e550e18ff28ad48df63a57cb2c72a353`)
and size class 1 of `md_idx_to_type.h` (attachment SHA-256
`1829fa631cc789d4f952aff761b1af27d7e2f8df899218baa392dae6ee8a5aac`).
Primary transform indices and axis order follow sections 5.20.8.2 and
7.15.4. The 16x16 secondary type uses the intra row at index 2 of
`default_sec_tx_type_cdf.h` (SHA-256
`02cbe3ded9ee46ef807d11e96098191e2c66831a511a1f028ad9e7a5d996173b`).
The 16-point DCT uses `dct_kernel16.h` (SHA-256
`28b83de71f616590c8f3691d9ca45a75d61b9617d601d1a5227bdb3e6ce52f39`),
not a rounded cosine approximation. Sections 5.20.7.30 and 7.15.2.3
define the one-axis scans and identity scaling. FSC uses 312 additional
hash-checked rows from `default_coeff_base_bob_cdf.h`,
`default_coeff_base_idtx_cdf.h`, `default_coeff_br_idtx_cdf.h` and
`default_idtx_sign_cdf.h`. The rectangular luma EOB alphabet reuses the
existing 128-coefficient attachment with the intra-luma context.
It also hash-checks all 125 normative
parameter-adjustment rows.
`make check-generated` rejects changed attachments or stale generated data.

This is deliberately not an AVM table extraction: no AVM source is read, and
no implementation table is copied. The subset is not a complete inventory
of AV2 syntax.

The M4 scalar inverse uses `dct_kernel8.h`, SHA-256
`e89f5aac7056f3a8e55ee93a855520e3efb6392666a611563c17be3d9b86d560`,
from the same normative attachment set.

CDF inverse-threshold conversion, parameter-index expansion, adaptive update,
probability increments, and interval termination are implemented locally from
the normative decoding process. No AVM implementation source or table is
copied.
