#include "decoder/internal/reconstruct_modules.h"
#include "decoder/transform.h"
#include "decoder/tx_geometry.h"
#include "decoder_test_helpers.h"

#include <stdio.h>

static int failures;

#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                    \
            fprintf(stderr, "%s:%d: check failed: %s\n",                    \
                    __FILE__, __LINE__, #condition);                           \
            ++failures;                                                        \
        }                                                                      \
    } while (0)

static void test_secondary_adst_set_adaptation_metadata(void) {
    Av2hTransformCdfs cdfs;
    CHECK(av2h_transform_cdfs_init(&cdfs) == AV2H_OK);
    CHECK(cdfs.secondary_adst_set[4U] == 0U);
    CHECK(cdfs.secondary_adst_set[5U] == 3U);
    CHECK(cdfs.secondary_adst_set[6U] == 3U);
    CHECK(cdfs.secondary_adst_set[7U] == 5U);
}

#if 0
static void check_fixture(const char *name,
                          const unsigned char *bytes,
                          size_t size,
                          uint16_t width,
                          uint16_t height,
                          Av2hFrameState frame,
                          Av2hTxType expected_type,
                          uint8_t expected_primary_signaled,
                          uint8_t expected_primary_symbol,
                          uint8_t expected_secondary_signaled,
                          size_t expected_before_primary,
                          size_t expected_after_primary,
                          size_t expected_after_secondary) {
    Av2hSpan span = { bytes, size };
    Av2hSequenceState sequence = { 0 };
    Av2hRangeDecoder decoder;
    Av2hPartitionCdfs partition_cdfs;
    Av2hLeafCdfs leaf_cdfs;
    Av2hCoeffCdfs coeff_cdfs;
    Av2hTransformCdfs transform_cdfs;
    Av2hLeafPath path;
    Av2hLeafMode mode;
    Av2hCoeffPrefix prefix;
    Av2hTransformType transform;
    Av2hStatus status;
    sequence.enable_sdp = 1U;
    sequence.enable_idtx_intra = 1U;
    sequence.enable_ist = 1U;
    CHECK(av2h_partition_cdfs_init(&partition_cdfs) == AV2H_OK);
    CHECK(av2h_leaf_cdfs_init(&leaf_cdfs) == AV2H_OK);
    CHECK(av2h_coeff_cdfs_init(
        &coeff_cdfs, 128U) == AV2H_OK);
    CHECK(av2h_transform_cdfs_init(&transform_cdfs) == AV2H_OK);
    CHECK(av2h_range_init(&decoder, &span, 1U) == AV2H_OK);
    CHECK(av2h_partition_first_leaf_read(
              &decoder, &partition_cdfs, width, height, 1U, &path) == AV2H_OK);
    CHECK(test_first_leaf_mode_read(
              &decoder, &leaf_cdfs, &sequence, &frame, &path.leaf, &mode) ==
          AV2H_OK);
    CHECK(test_first_coeff_prefix_read(
              &decoder, &coeff_cdfs, &frame, &path.leaf, &mode, &prefix) ==
          AV2H_OK);
    status = av2h_transform_type_read(
        &decoder, &transform_cdfs, &sequence, &frame, &mode, &prefix,
        &transform);
    if (status != AV2H_OK) {
        fprintf(stderr, "%s: transform status=%d tell=%zu\n", name, status,
                av2h_range_tell(&decoder));
        ++failures;
        return;
    }
    CHECK(transform.primary_type == expected_type);
    CHECK(transform.primary_signaled == expected_primary_signaled);
    CHECK(transform.primary_symbol == expected_primary_symbol);
    CHECK(transform.secondary_signaled == expected_secondary_signaled);
    CHECK(transform.secondary_symbol == 0U);
    CHECK(transform.before_primary_bits == expected_before_primary);
    CHECK(transform.after_primary_bits == expected_after_primary);
    CHECK(transform.after_secondary_bits == expected_after_secondary);
    CHECK(transform_cdfs.primary_size0[AV2H_PRIMARY_TX_TYPE_SYMBOLS] ==
          (expected_primary_signaled && expected_primary_symbol == 0U));
    CHECK(transform_cdfs.primary_size1[AV2H_PRIMARY_TX_TYPE_SYMBOLS] ==
          (expected_primary_signaled && expected_primary_symbol == 4U));
    CHECK(transform_cdfs.secondary_32x32[AV2H_SECONDARY_TX_TYPE_SYMBOLS] ==
          expected_secondary_signaled);
}

static void test_fixture_transform_types(void) {
    static const unsigned char tiny[] = {
        0xd7U, 0xc3U, 0x43U, 0x86U, 0xffU, 0x01U, 0xfcU, 0x2aU,
        0x52U, 0xaaU, 0x8fU, 0x5dU, 0x63U, 0xc5U, 0x9cU, 0x36U
    };
    static const unsigned char odd[] = {
        0xf3U, 0x99U, 0x9cU, 0x59U, 0x42U, 0xfbU, 0xe6U, 0x50U,
        0x15U, 0x7dU, 0x6eU, 0x92U, 0x8aU, 0x57U, 0x4aU, 0x49U
    };
    static const unsigned char ordinary[] = {
        0xcdU, 0x77U, 0xc5U, 0x58U, 0x5fU, 0x4dU, 0x54U, 0x7fU,
        0xf3U, 0x9eU, 0xfcU, 0x9cU, 0x09U, 0x95U, 0xb7U, 0x37U
    };
    static const unsigned char detail[] = {
        0xc7U, 0x43U, 0xf5U, 0xb7U, 0xcbU, 0xdeU, 0xd0U, 0x78U,
        0xe8U, 0xfdU, 0x2dU, 0x87U, 0x60U, 0xdaU, 0x52U, 0x31U
    };
    Av2hFrameState tiny_frame = { 0 };
    Av2hFrameState odd_frame = { 0 };
    Av2hFrameState ordinary_frame = { 0 };
    Av2hFrameState detail_frame = { 0 };
    tiny_frame.base_q_index = 128U;
    tiny_frame.tx_mode = 1U;
    tiny_frame.cdef_strength_count = 1U;
    odd_frame.base_q_index = 128U;
    odd_frame.tx_mode = 1U;
    odd_frame.allow_intrabc = 1U;
    odd_frame.gdf_mode = 1U;
    odd_frame.cdef_strength_count = 1U;
    odd_frame.ccso[1].enabled = 1U;
    odd_frame.ccso[2].enabled = 1U;
    ordinary_frame.base_q_index = 128U;
    ordinary_frame.tx_mode = 1U;
    ordinary_frame.allow_intrabc = 1U;
    ordinary_frame.cdef_strength_count = 1U;
    ordinary_frame.ccso[0].enabled = 1U;
    detail_frame.base_q_index = 128U;
    detail_frame.tx_mode = 1U;
    detail_frame.allow_intrabc = 1U;
    detail_frame.ccso[0].enabled = 1U;
    check_fixture("tiny", tiny, sizeof(tiny), 16U, 16U, tiny_frame,
                  AV2H_TX_DCT_DCT, 1U, 0U, 0U, 18U, 20U, 20U);
    check_fixture("odd", odd, sizeof(odd), 17U, 15U, odd_frame,
                  AV2H_TX_DCT_DCT, 1U, 0U, 0U, 24U, 26U, 26U);
    check_fixture("ordinary", ordinary, sizeof(ordinary), 160U, 120U,
                  ordinary_frame, AV2H_TX_DCT_DCT, 0U, 0U, 1U,
                  15U, 15U, 19U);
    check_fixture("high-detail", detail, sizeof(detail), 96U, 80U,
                  detail_frame, AV2H_TX_V_DCT, 1U, 4U, 0U, 29U, 34U, 34U);
}
#endif

static void test_arguments(void) {
    static const uint16_t primary_size2[] = {
        19009U, 6660U, 5080U, 2975U, 2503U, 1192U,
        0U, 0U, 2U, 2U, 5U
    };
    static const uint16_t intrabc_secondary_16[] = {
        22278U, 17374U, 10562U, 0U, 0U, 2U, 3U, 4U
    };
    Av2hRangeDecoder decoder;
    Av2hTransformCdfs cdfs;
    Av2hSequenceState sequence = { 0 };
    Av2hFrameState frame = { 0 };
    Av2hLeafMode mode = { 0 };
    Av2hCoeffPrefix prefix = { 0 };
    Av2hTransformType transform;
    CHECK(sizeof(Av2hTransformCdfs) == 886U);
    CHECK(av2h_transform_cdfs_init(0) == AV2H_INVALID_ARGUMENT);
    CHECK(av2h_transform_cdfs_init(&cdfs) == AV2H_OK);
    for (size_t index = 0U;
         index < sizeof(primary_size2) / sizeof(primary_size2[0]); ++index) {
        CHECK(cdfs.primary_size2[index] == primary_size2[index]);
    }
    for (size_t index = 0U;
         index < sizeof(intrabc_secondary_16) /
                     sizeof(intrabc_secondary_16[0]);
         ++index) {
        CHECK(cdfs.intrabc_secondary[AV2H_TX_SQUARE_16][index] ==
              intrabc_secondary_16[index]);
    }
    CHECK(av2h_transform_type_read(
              0, &cdfs, &sequence, &frame, &mode, &prefix, &transform) ==
          AV2H_INVALID_ARGUMENT);
    frame.base_q_index = 128U;
    frame.reduced_tx_set = 1U;
    prefix.eob = 2U;
    CHECK(av2h_transform_type_read(
              &decoder, &cdfs, &sequence, &frame, &mode, &prefix,
              &transform) == AV2H_UNSUPPORTED);
}

static void test_fsc_single_coefficient_uses_idtx(void) {
    static const unsigned char bytes[] = { 0U, 0U, 0U, 0U };
    static const Av2hTxSize fsc_sizes[] = {
        AV2H_TX_4X4, AV2H_TX_4X8, AV2H_TX_8X4,
        AV2H_TX_8X16, AV2H_TX_16X4
    };
    Av2hSpan span = { bytes, sizeof(bytes) };
    Av2hTransformCdfs cdfs;
    Av2hSequenceState sequence = { 0 };
    Av2hFrameState frame = { 0 };
    Av2hLeafMode mode = { 0 };
    Av2hCoeffPrefix prefix = { 0 };
    size_t index;

    frame.base_q_index = 128U;
    mode.fsc_mode = 1U;
    prefix.eob = 1U;
    CHECK(av2h_transform_cdfs_init(&cdfs) == AV2H_OK);
    for (index = 0U; index < sizeof(fsc_sizes) / sizeof(fsc_sizes[0]);
         ++index) {
        Av2hRangeDecoder decoder;
        Av2hTransformType transform;
        prefix.tx_size = fsc_sizes[index];
        CHECK(av2h_range_init(&decoder, &span, 1U) == AV2H_OK);
        CHECK(av2h_transform_type_read(
                  &decoder, &cdfs, &sequence, &frame, &mode, &prefix,
                  &transform) == AV2H_OK);
        CHECK(transform.primary_type == AV2H_TX_IDTX);
        CHECK(transform.primary_signaled == 0U);
        CHECK(transform.secondary_signaled == 0U);
        CHECK(transform.after_primary_bits == transform.before_primary_bits);
        CHECK(transform.after_secondary_bits ==
              transform.before_primary_bits);
    }
}

static void check_primary_map(Av2hTxSize tx_size,
                              Av2hIntraMode mode,
                              uint8_t long_side_symbol,
                              uint8_t primary_symbol,
                              Av2hTxType expected_type) {
    Av2hTxType tx_type = AV2H_TX_TYPE_INVALID;
    CHECK(av2h_primary_tx_type_map(
              tx_size, mode, long_side_symbol, primary_symbol, &tx_type) ==
          AV2H_OK);
    CHECK(tx_type == expected_type);
}

static void test_emerald_primary_mappings(void) {
    Av2hTxType tx_type;
    check_primary_map(AV2H_TX_32X8, AV2H_INTRA_DC, 1U, 1U,
                      AV2H_TX_ADST_DCT);
    check_primary_map(AV2H_TX_32X32, AV2H_INTRA_SMOOTH, 0U, 0U,
                      AV2H_TX_DCT_DCT);
    check_primary_map(AV2H_TX_64X32, AV2H_INTRA_DC, 0U, 0U,
                      AV2H_TX_DCT_DCT);
    check_primary_map(AV2H_TX_32X64, AV2H_INTRA_DC, 0U, 0U,
                      AV2H_TX_DCT_DCT);
    check_primary_map(AV2H_TX_32X16, AV2H_INTRA_HORIZONTAL, 1U, 0U,
                      AV2H_TX_DCT_DCT);
    check_primary_map(AV2H_TX_16X64, AV2H_INTRA_D157, 1U, 0U,
                      AV2H_TX_DCT_DCT);
    check_primary_map(AV2H_TX_16X64, AV2H_INTRA_SMOOTH, 1U, 1U,
                      AV2H_TX_DCT_ADST);
    check_primary_map(AV2H_TX_64X16, AV2H_INTRA_SMOOTH_HORIZONTAL, 1U, 0U,
                      AV2H_TX_DCT_DCT);
    check_primary_map(AV2H_TX_16X16, AV2H_INTRA_SMOOTH, 0U, 1U,
                      AV2H_TX_ADST_ADST);

    check_primary_map(AV2H_TX_32X16, AV2H_INTRA_HORIZONTAL, 1U, 1U,
                      AV2H_TX_ADST_DCT);
    CHECK(av2h_primary_tx_type_map(
              AV2H_TX_64X32, AV2H_INTRA_DC, 1U, 0U, &tx_type) ==
          AV2H_UNSUPPORTED);
    check_primary_map(AV2H_TX_32X8, AV2H_INTRA_DC, 0U, 2U,
                      AV2H_TX_V_FLIPADST);
    CHECK(av2h_primary_tx_type_map(
              AV2H_TX_32X8, AV2H_INTRA_DC, 1U, 1U, 0) ==
          AV2H_INVALID_ARGUMENT);
}

static void test_v_flipadst_primary_mappings(void) {
    check_primary_map(AV2H_TX_4X4, AV2H_INTRA_D113, 0U, 6U,
                      AV2H_TX_V_FLIPADST);
    check_primary_map(AV2H_TX_4X8, AV2H_INTRA_D113, 0U, 6U,
                      AV2H_TX_V_FLIPADST);
    check_primary_map(AV2H_TX_8X4, AV2H_INTRA_D113, 0U, 6U,
                      AV2H_TX_V_FLIPADST);
    check_primary_map(AV2H_TX_32X4, AV2H_INTRA_DC, 0U, 2U,
                      AV2H_TX_V_FLIPADST);
    check_primary_map(AV2H_TX_4X32, AV2H_INTRA_DC, 0U, 2U,
                      AV2H_TX_H_FLIPADST);
}

#if 0
static void test_dct_adst_primary_mappings(void) {
    static const Av2hTxSize compact_sizes[] = {
        AV2H_TX_4X4, AV2H_TX_4X8, AV2H_TX_8X4,
        AV2H_TX_4X16, AV2H_TX_16X4, AV2H_TX_8X8,
        AV2H_TX_8X16, AV2H_TX_16X8, AV2H_TX_16X16
    };
    static const Av2hTxSize tall_sizes[] = {
        AV2H_TX_4X32, AV2H_TX_8X32, AV2H_TX_16X32,
        AV2H_TX_4X64, AV2H_TX_8X64, AV2H_TX_16X64
    };
    Av2hTxType tx_type;
    size_t size_index;
    size_t mode_index;

    for (size_index = 0U;
         size_index < sizeof(compact_sizes) / sizeof(compact_sizes[0]);
         ++size_index) {
        for (mode_index = AV2H_INTRA_DC;
             mode_index <= AV2H_INTRA_PAETH; ++mode_index) {
            uint8_t symbol = size_index < 5U &&
                mode_index == AV2H_INTRA_PAETH ? 2U : 3U;
            check_primary_map(
                compact_sizes[size_index],
                (Av2hIntraMode)mode_index, 0U, symbol,
                AV2H_TX_DCT_ADST);
        }
    }
    for (size_index = 0U;
         size_index < sizeof(tall_sizes) / sizeof(tall_sizes[0]);
         ++size_index) {
        for (mode_index = AV2H_INTRA_DC;
             mode_index <= AV2H_INTRA_PAETH; ++mode_index) {
            check_primary_map(
                tall_sizes[size_index],
                (Av2hIntraMode)mode_index, 1U, 1U,
                AV2H_TX_DCT_ADST);
        }
    }
    CHECK(av2h_primary_tx_type_map(
              AV2H_TX_4X4, AV2H_INTRA_PAETH, 0U, 3U, &tx_type) ==
          AV2H_UNSUPPORTED);
}
#endif

static void test_adst_dct_primary_mappings(void) {
    static const Av2hTxSize compact_sizes[] = {
        AV2H_TX_4X4, AV2H_TX_4X8, AV2H_TX_8X4,
        AV2H_TX_4X16, AV2H_TX_16X4, AV2H_TX_8X8,
        AV2H_TX_8X16, AV2H_TX_16X8, AV2H_TX_16X16
    };
    static const Av2hTxSize wide_sizes[] = {
        AV2H_TX_32X4, AV2H_TX_32X8, AV2H_TX_32X16,
        AV2H_TX_64X4, AV2H_TX_64X8, AV2H_TX_64X16
    };
    size_t size_index;
    size_t mode_index;

    for (size_index = 0U;
         size_index < sizeof(compact_sizes) / sizeof(compact_sizes[0]);
         ++size_index) {
        for (mode_index = AV2H_INTRA_DC;
             mode_index <= AV2H_INTRA_PAETH; ++mode_index) {
            if (size_index < 5U && mode_index == AV2H_INTRA_PAETH) continue;
            check_primary_map(
                compact_sizes[size_index],
                (Av2hIntraMode)mode_index, 0U, 2U,
                AV2H_TX_ADST_DCT);
        }
    }
    for (size_index = 0U;
         size_index < sizeof(wide_sizes) / sizeof(wide_sizes[0]);
         ++size_index) {
        for (mode_index = AV2H_INTRA_DC;
             mode_index <= AV2H_INTRA_PAETH; ++mode_index) {
            check_primary_map(
                wide_sizes[size_index],
                (Av2hIntraMode)mode_index, 1U, 1U,
                AV2H_TX_ADST_DCT);
        }
    }
}

#if 0
static void test_adst_flipadst_primary_mappings(void) {
    static const struct {
        Av2hTxSize tx_size;
        uint8_t size_class;
    } compact_sizes[] = {
        { AV2H_TX_4X4, 0U }, { AV2H_TX_4X8, 0U },
        { AV2H_TX_8X4, 0U }, { AV2H_TX_4X16, 1U },
        { AV2H_TX_16X4, 1U }, { AV2H_TX_8X8, 1U },
        { AV2H_TX_8X16, 1U }, { AV2H_TX_16X8, 1U },
        { AV2H_TX_16X16, 2U }
    };
    static const uint8_t symbols[3][13] = {
        { 4U, 4U, 0xffU, 5U, 4U, 4U, 4U,
          0xffU, 4U, 5U, 4U, 4U, 0xffU },
        { 5U, 4U, 6U, 5U, 5U, 5U, 5U,
          4U, 6U, 5U, 5U, 5U, 0xffU },
        { 5U, 5U, 6U, 5U, 5U, 5U, 5U,
          0xffU, 5U, 5U, 5U, 5U, 0xffU }
    };
    size_t size_index;
    size_t mode_index;

    for (size_index = 0U;
         size_index < sizeof(compact_sizes) / sizeof(compact_sizes[0]);
         ++size_index) {
        for (mode_index = AV2H_INTRA_DC;
             mode_index <= AV2H_INTRA_PAETH; ++mode_index) {
            uint8_t expected_symbol =
                symbols[compact_sizes[size_index].size_class][mode_index];
            uint8_t symbol;
            for (symbol = 0U; symbol < AV2H_PRIMARY_TX_TYPE_SYMBOLS;
                 ++symbol) {
                Av2hTxType tx_type = AV2H_TX_TYPE_INVALID;
                Av2hStatus status = av2h_primary_tx_type_map(
                    compact_sizes[size_index].tx_size,
                    (Av2hIntraMode)mode_index, 0U, symbol,
                    &tx_type);
                if (symbol == expected_symbol) {
                    CHECK(status == AV2H_OK);
                    CHECK(tx_type == AV2H_TX_ADST_FLIPADST);
                } else if (status == AV2H_OK) {
                    CHECK(tx_type != AV2H_TX_ADST_FLIPADST);
                }
            }
        }
    }
}
#endif

static void test_idtx_primary_mappings(void) {
    static const Av2hTxSize idtx_sizes[] = {
        AV2H_TX_4X32, AV2H_TX_32X4, AV2H_TX_8X32,
        AV2H_TX_32X8, AV2H_TX_16X32, AV2H_TX_32X16
    };
    size_t size_index;
    size_t mode_index;
    for (size_index = 0U;
         size_index < sizeof(idtx_sizes) / sizeof(idtx_sizes[0]);
         ++size_index) {
        for (mode_index = AV2H_INTRA_DC;
             mode_index <= AV2H_INTRA_PAETH; ++mode_index) {
            check_primary_map(
                idtx_sizes[size_index],
                (Av2hIntraMode)mode_index, 0U, 3U, AV2H_TX_IDTX);
        }
    }
}

static void check_secondary_signal(Av2hTxSize tx_size,
                                   Av2hIntraMode mode_value,
                                   uint16_t eob,
                                   Av2hTxType primary_type,
                                   uint8_t expected) {
    Av2hSequenceState sequence = { 0 };
    Av2hLeafMode mode = { 0 };
    Av2hCoeffPrefix coeff = { 0 };
    uint8_t signaled = 0U;
    sequence.enable_ist = 1U;
    mode.mode = mode_value;
    coeff.tx_size = tx_size;
    coeff.eob = eob;
    CHECK(av2h_secondary_tx_type_signal(
              &sequence, &mode, &coeff, primary_type, &signaled) == AV2H_OK);
    CHECK(signaled == expected);
}

static void test_emerald_secondary_signaling(void) {
    Av2hSequenceState sequence = { 0 };
    Av2hLeafMode mode = { 0 };
    Av2hCoeffPrefix coeff = { 0 };
    uint8_t signaled;
    check_secondary_signal(
        AV2H_TX_32X32, AV2H_INTRA_SMOOTH, 19U, AV2H_TX_DCT_DCT, 1U);
    check_secondary_signal(
        AV2H_TX_64X32, AV2H_INTRA_DC, 6U, AV2H_TX_DCT_DCT, 1U);
    check_secondary_signal(
        AV2H_TX_64X32, AV2H_INTRA_HORIZONTAL, 58U, AV2H_TX_DCT_DCT, 0U);
    check_secondary_signal(
        AV2H_TX_64X16, AV2H_INTRA_DC, 5U, AV2H_TX_DCT_DCT, 1U);
    check_secondary_signal(
        AV2H_TX_64X16, AV2H_INTRA_SMOOTH_HORIZONTAL, 63U,
        AV2H_TX_DCT_DCT, 0U);
    check_secondary_signal(
        AV2H_TX_16X16, AV2H_INTRA_SMOOTH, 4U, AV2H_TX_ADST_ADST, 1U);
    check_secondary_signal(
        AV2H_TX_16X16, AV2H_INTRA_SMOOTH, 9U, AV2H_TX_ADST_ADST, 1U);
    check_secondary_signal(
        AV2H_TX_16X16, AV2H_INTRA_SMOOTH, 12U, AV2H_TX_ADST_ADST, 1U);
    check_secondary_signal(
        AV2H_TX_32X16, AV2H_INTRA_HORIZONTAL, 18U, AV2H_TX_DCT_DCT, 1U);
    check_secondary_signal(
        AV2H_TX_16X64, AV2H_INTRA_D157, 4U, AV2H_TX_DCT_DCT, 1U);
    check_secondary_signal(
        AV2H_TX_8X64, AV2H_INTRA_VERTICAL, 4U, AV2H_TX_DCT_DCT, 1U);
    check_secondary_signal(
        AV2H_TX_64X8, AV2H_INTRA_SMOOTH, 5U, AV2H_TX_DCT_DCT, 1U);
    check_secondary_signal(
        AV2H_TX_32X64, AV2H_INTRA_DC, 4U, AV2H_TX_DCT_DCT, 1U);
    check_secondary_signal(
        AV2H_TX_32X8, AV2H_INTRA_DC, 2U, AV2H_TX_ADST_DCT, 0U);
    check_secondary_signal(
        AV2H_TX_8X4, AV2H_INTRA_D113, 3U, AV2H_TX_DCT_DCT, 1U);
    check_secondary_signal(
        AV2H_TX_8X4, AV2H_INTRA_D113, 8U, AV2H_TX_DCT_DCT, 1U);
    check_secondary_signal(
        AV2H_TX_8X4, AV2H_INTRA_D113, 9U, AV2H_TX_DCT_DCT, 0U);
    check_secondary_signal(
        AV2H_TX_8X8, AV2H_INTRA_D113, 20U, AV2H_TX_DCT_DCT, 1U);
    check_secondary_signal(
        AV2H_TX_8X8, AV2H_INTRA_D113, 21U, AV2H_TX_DCT_DCT, 0U);
    check_secondary_signal(
        AV2H_TX_16X16, AV2H_INTRA_D113, 32U, AV2H_TX_DCT_DCT, 1U);
    check_secondary_signal(
        AV2H_TX_16X16, AV2H_INTRA_D113, 33U, AV2H_TX_DCT_DCT, 0U);
    check_secondary_signal(
        AV2H_TX_16X16, AV2H_INTRA_D113, 20U, AV2H_TX_ADST_ADST, 1U);
    check_secondary_signal(
        AV2H_TX_16X16, AV2H_INTRA_D113, 21U, AV2H_TX_ADST_ADST, 0U);
    check_secondary_signal(
        AV2H_TX_8X4, AV2H_INTRA_PAETH, 3U, AV2H_TX_DCT_DCT, 0U);

    CHECK(av2h_secondary_tx_type_signal(
              0, &mode, &coeff, AV2H_TX_DCT_DCT, &signaled) ==
          AV2H_INVALID_ARGUMENT);
    CHECK(av2h_secondary_tx_type_signal(
              &sequence, &mode, &coeff, AV2H_TX_DCT_DCT, 0) ==
          AV2H_INVALID_ARGUMENT);
}

static void test_chroma_derived_transform_types(void) {
    static const unsigned char bytes[] = { 0U, 0U, 0U, 0U };
    static const Av2hTxType mode_types[13U] = {
        AV2H_TX_DCT_DCT,
        AV2H_TX_ADST_DCT,
        AV2H_TX_DCT_ADST,
        AV2H_TX_DCT_DCT,
        AV2H_TX_ADST_ADST,
        AV2H_TX_ADST_DCT,
        AV2H_TX_DCT_ADST,
        AV2H_TX_DCT_ADST,
        AV2H_TX_ADST_DCT,
        AV2H_TX_ADST_ADST,
        AV2H_TX_ADST_DCT,
        AV2H_TX_DCT_ADST,
        AV2H_TX_ADST_ADST
    };
    Av2hSpan span = { bytes, sizeof(bytes) };
    Av2hTransformCdfs cdfs;
    Av2hFrameState frame = { 0 };
    Av2hChromaLeafMode mode = { 0 };
    Av2hCoeffPrefix prefix = { 0 };
    size_t mode_index;

    prefix.tx_size = AV2H_TX_16X16;
    prefix.eob = 1U;
    CHECK(av2h_transform_cdfs_init(&cdfs) == AV2H_OK);
    for (mode_index = 0U; mode_index < 13U; ++mode_index) {
        Av2hRangeDecoder decoder;
        Av2hTransformType transform;
        mode.mode = (Av2hIntraMode)mode_index;
        CHECK(av2h_range_init(&decoder, &span, 1U) == AV2H_OK);
        CHECK(av2h_chroma_transform_type_read(
                  &decoder, &cdfs, &frame, &mode, 1U, 1U, &prefix,
                  &transform) == AV2H_OK);
        CHECK(transform.primary_type == mode_types[mode_index]);
        CHECK(transform.primary_signaled == 0U);
        CHECK(transform.secondary_signaled == 0U);
        CHECK(transform.after_primary_bits == transform.before_primary_bits);
    }

    prefix.tx_size = AV2H_TX_32X16;
    mode.mode = AV2H_INTRA_D203;
    {
        Av2hRangeDecoder decoder;
        Av2hTransformType transform;
        CHECK(av2h_range_init(&decoder, &span, 1U) == AV2H_OK);
        CHECK(av2h_chroma_transform_type_read(
                  &decoder, &cdfs, &frame, &mode, 1U, 1U, &prefix,
                  &transform) == AV2H_OK);
        CHECK(transform.primary_type == AV2H_TX_DCT_DCT);
    }

    mode.mode = AV2H_INTRA_SMOOTH;
    {
        static const Av2hTxSize sizes[] = {
            AV2H_TX_16X32, AV2H_TX_32X16
        };
        size_t size_index;
        for (size_index = 0U; size_index < 2U; ++size_index) {
            Av2hRangeDecoder decoder;
            Av2hTransformType transform;
            prefix.tx_size = sizes[size_index];
            CHECK(av2h_range_init(&decoder, &span, 1U) == AV2H_OK);
            CHECK(av2h_chroma_transform_type_read(
                      &decoder, &cdfs, &frame, &mode, 1U, 1U, &prefix,
                      &transform) == AV2H_OK);
            CHECK(transform.primary_type == AV2H_TX_DCT_DCT);
        }
    }

    prefix.tx_size = AV2H_TX_64X16;
    mode.mode = AV2H_INTRA_VERTICAL;
    {
        Av2hRangeDecoder decoder;
        Av2hTransformType transform;
        CHECK(av2h_range_init(&decoder, &span, 1U) == AV2H_OK);
        CHECK(av2h_chroma_transform_type_read(
                  &decoder, &cdfs, &frame, &mode, 1U, 1U, &prefix,
                  &transform) == AV2H_OK);
        CHECK(transform.primary_type == AV2H_TX_ADST_DCT);
    }
    prefix.tx_size = AV2H_TX_16X64;
    mode.mode = AV2H_INTRA_HORIZONTAL;
    {
        Av2hRangeDecoder decoder;
        Av2hTransformType transform;
        CHECK(av2h_range_init(&decoder, &span, 1U) == AV2H_OK);
        CHECK(av2h_chroma_transform_type_read(
                  &decoder, &cdfs, &frame, &mode, 1U, 1U, &prefix,
                  &transform) == AV2H_OK);
        CHECK(transform.primary_type == AV2H_TX_DCT_ADST);
    }

    prefix.tx_size = AV2H_TX_16X16;
    frame.reduced_tx_set = 1U;
    {
        Av2hRangeDecoder decoder;
        Av2hTransformType transform;
        CHECK(av2h_range_init(&decoder, &span, 1U) == AV2H_OK);
        CHECK(av2h_chroma_transform_type_read(
                  &decoder, &cdfs, &frame, &mode, 1U, 1U, &prefix,
                  &transform) == AV2H_OK);
        CHECK(transform.primary_type == AV2H_TX_DCT_DCT);
    }

    frame.reduced_tx_set = 0U;
    prefix.all_zero = 1U;
    prefix.eob = 0U;
    {
        Av2hRangeDecoder decoder;
        Av2hTransformType transform;
        CHECK(av2h_range_init(&decoder, &span, 1U) == AV2H_OK);
        CHECK(av2h_chroma_transform_type_read(
                  &decoder, &cdfs, &frame, &mode, 1U, 1U, &prefix,
                  &transform) == AV2H_OK);
        CHECK(transform.after_primary_bits == transform.before_primary_bits);
    }

    prefix.all_zero = 0U;
    prefix.eob = 2U;
    {
        Av2hRangeDecoder u_decoder;
        Av2hRangeDecoder v_decoder;
        Av2hTransformType transform;
        CHECK(av2h_transform_cdfs_init(&cdfs) == AV2H_OK);
        CHECK(av2h_range_init(&u_decoder, &span, 1U) == AV2H_OK);
        CHECK(av2h_chroma_transform_type_read(
                  &u_decoder, &cdfs, &frame, &mode, 1U, 1U, &prefix,
                  &transform) == AV2H_OK);
        CHECK(transform.after_primary_bits > transform.before_primary_bits);
        CHECK(cdfs.chroma_cross_type[7U] == 1U);
        CHECK(av2h_range_init(&v_decoder, &span, 1U) == AV2H_OK);
        CHECK(av2h_chroma_transform_type_read(
                  &v_decoder, &cdfs, &frame, &mode, 2U, 1U, &prefix,
                  &transform) == AV2H_OK);
        CHECK(transform.after_primary_bits == transform.before_primary_bits);
        CHECK(cdfs.chroma_cross_type[7U] == 1U);
        CHECK(av2h_range_init(&u_decoder, &span, 1U) == AV2H_OK);
        CHECK(av2h_chroma_transform_type_read(
                  &u_decoder, &cdfs, &frame, &mode, 1U, 0U, &prefix,
                  &transform) == AV2H_OK);
        CHECK(transform.after_primary_bits == transform.before_primary_bits);
        CHECK(cdfs.chroma_cross_type[7U] == 1U);
    }
}

static void test_luma_wide_angle_transform_mapping(void) {
    unsigned char bytes[] = { 0U, 0U, 0U, 0U };
    Av2hSpan span = { bytes, sizeof(bytes) };
    Av2hSequenceState sequence = { 0 };
    Av2hFrameState frame = { 0 };
    Av2hLeafMode mode = { 0 };
    Av2hCoeffPrefix prefix = { 0 };
    uint8_t found = 0U;
    unsigned int value;

    mode.mode = AV2H_INTRA_D203;
    mode.angle_delta = 3;
    prefix.tx_size = AV2H_TX_8X4;
    prefix.eob = 32U;
    for (value = 0U; value < 256U && found == 0U; ++value) {
        Av2hRangeDecoder decoder;
        Av2hTransformCdfs cdfs;
        Av2hTransformType transform;
        bytes[0] = (unsigned char)value;
        CHECK(av2h_transform_cdfs_init(&cdfs) == AV2H_OK);
        CHECK(av2h_range_init(&decoder, &span, 1U) == AV2H_OK);
        if (av2h_transform_type_read(
                &decoder, &cdfs, &sequence, &frame, &mode, &prefix,
                &transform) == AV2H_OK && transform.primary_symbol == 5U) {
            CHECK(transform.primary_type == AV2H_TX_ADST_FLIPADST);
            found = 1U;
        }
    }
    CHECK(found != 0U);

    mode.mode = AV2H_INTRA_D45;
    mode.angle_delta = 0;
    mode.mrl_index = 1U;
    prefix.tx_size = AV2H_TX_4X16;
    found = 0U;
    for (value = 0U; value < 256U && found == 0U; ++value) {
        Av2hRangeDecoder decoder;
        Av2hTransformCdfs cdfs;
        Av2hTransformType transform;
        bytes[0] = (unsigned char)value;
        CHECK(av2h_transform_cdfs_init(&cdfs) == AV2H_OK);
        CHECK(av2h_range_init(&decoder, &span, 1U) == AV2H_OK);
        if (av2h_transform_type_read(
                &decoder, &cdfs, &sequence, &frame, &mode, &prefix,
                &transform) == AV2H_OK && transform.primary_symbol == 4U) {
            CHECK(transform.primary_type == AV2H_TX_FLIPADST_DCT);
            found = 1U;
        }
    }
    CHECK(found != 0U);
}

static void test_16x4_d203_uses_size0_cdf(void) {
    unsigned char bytes[] = { 0U, 0U, 0U, 0U };
    Av2hSpan span = { bytes, sizeof(bytes) };
    Av2hSequenceState sequence = { 0 };
    Av2hFrameState frame = { 0 };
    Av2hLeafMode mode = { 0 };
    Av2hCoeffPrefix prefix = { 0 };
    Av2hTransformCdfs cdfs;
    Av2hTransformType transform;
    Av2hRangeDecoder decoder;

    mode.mode = AV2H_INTRA_D203;
    mode.angle_delta = -2;
    prefix.tx_size = AV2H_TX_16X4;
    prefix.eob = 3U;
    CHECK(av2h_transform_cdfs_init(&cdfs) == AV2H_OK);
    CHECK(av2h_range_init(&decoder, &span, 1U) == AV2H_OK);
    CHECK(av2h_transform_type_read(
              &decoder, &cdfs, &sequence, &frame, &mode, &prefix,
              &transform) == AV2H_OK);
    CHECK(transform.primary_signaled != 0U);
    CHECK(cdfs.primary_size0[AV2H_PRIMARY_TX_TYPE_SYMBOLS] == 1U);
    CHECK(cdfs.primary_size1[AV2H_PRIMARY_TX_TYPE_SYMBOLS] == 0U);
}

/* The chroma transform type is derived by applying the wide-angle
   intra-prediction mapping exactly once, using the signalled angle delta.
   A 4x16 chroma block with D67 and a positive angle delta stays at 76
   degrees, which is above the 4:1 wide-angle threshold, so the mapping must
   not fire and the derived type must remain ADST_DCT. */
static void test_chroma_wide_angle_uses_angle_delta(void) {
    static const unsigned char bytes[] = { 0U, 0U, 0U, 0U };
    Av2hSpan span = { bytes, sizeof(bytes) };
    Av2hTransformCdfs cdfs;
    Av2hFrameState frame = { 0 };
    Av2hChromaLeafMode mode = { 0 };
    Av2hCoeffPrefix prefix = { 0 };
    Av2hRangeDecoder decoder;
    Av2hTransformType transform;

    CHECK(av2h_transform_cdfs_init(&cdfs) == AV2H_OK);
    prefix.tx_size = AV2H_TX_4X16;
    prefix.eob = 1U;
    mode.mode = AV2H_INTRA_D67;

    mode.angle_delta = 3;
    CHECK(av2h_range_init(&decoder, &span, 1U) == AV2H_OK);
    CHECK(av2h_chroma_transform_type_read(
              &decoder, &cdfs, &frame, &mode, 1U, 1U, &prefix,
              &transform) == AV2H_OK);
    CHECK(transform.primary_type == AV2H_TX_ADST_DCT);

    /* An angle delta of one leaves the angle at 70, below the 4:1 threshold,
       so the mapping fires and the derived type becomes DCT_ADST. */
    mode.angle_delta = 1;
    CHECK(av2h_range_init(&decoder, &span, 1U) == AV2H_OK);
    CHECK(av2h_chroma_transform_type_read(
              &decoder, &cdfs, &frame, &mode, 1U, 1U, &prefix,
              &transform) == AV2H_OK);
    CHECK(transform.primary_type == AV2H_TX_DCT_ADST);

    mode.angle_delta = 0;
    CHECK(av2h_range_init(&decoder, &span, 1U) == AV2H_OK);
    CHECK(av2h_chroma_transform_type_read(
              &decoder, &cdfs, &frame, &mode, 1U, 1U, &prefix,
              &transform) == AV2H_OK);
    CHECK(transform.primary_type == AV2H_TX_DCT_ADST);

    mode.angle_delta = -3;
    CHECK(av2h_range_init(&decoder, &span, 1U) == AV2H_OK);
    CHECK(av2h_chroma_transform_type_read(
              &decoder, &cdfs, &frame, &mode, 1U, 1U, &prefix,
              &transform) == AV2H_OK);
    CHECK(transform.primary_type == AV2H_TX_DCT_ADST);
}

static void test_inverse_dct_sparse_and_dense(void) {
    static Av2hCoeffBlock coefficients;
    static Av2hReconstructionScratch scratch;
    static Av2hBlockReconstruction reconstruction;
    static int32_t transposed[AV2H_COEFF_CAPACITY];
    static int32_t expected[AV2H_COEFF_CAPACITY];
    static const struct {
        Av2hTxSize tx_size;
        uint16_t size;
        uint8_t row_shift;
        uint8_t column_shift;
    } shapes[] = {
        {AV2H_TX_4X4, 4U, 7U, 10U},
        {AV2H_TX_8X8, 8U, 7U, 11U},
        {AV2H_TX_16X16, 16U, 6U, 13U},
        {AV2H_TX_32X32, 32U, 6U, 13U},
    };
    const Av2hLeafMode mode = {.mode = AV2H_INTRA_DC};
    const Av2hTransformType transform = {.primary_type = AV2H_TX_DCT_DCT};
    for (size_t shape = 0U; shape < sizeof(shapes) / sizeof(shapes[0]); ++shape) {
        const uint16_t size = shapes[shape].size;
        const uint16_t count = (uint16_t)(size * size);
        Av2hCoeffPrefix prefix = {.tx_size = shapes[shape].tx_size, .q_index = 128U};
        coefficients.width = size;
        coefficients.height = size;
        coefficients.coefficient_count = count;
        for (unsigned int pattern = 0U; pattern < 4U; ++pattern) {
            prefix.eob = pattern == 0U ? 1U : count;
            coefficients.nonzero_count = 0U;
            for (uint16_t i = 0U; i < count; ++i) {
                int32_t value = 0;
                if (pattern == 0U && i == 0U)
                    value = -1025;
                else if (pattern == 1U && i == count - 1U)
                    value = 12345;
                else if (pattern == 2U)
                    value = (int32_t)((unsigned int)i * 511U % 2001U) - 1000;
                else if (pattern == 3U)
                    value = i & 1U ? INT32_MIN : INT32_MAX;
                coefficients.dequantized[i] = value;
                coefficients.nonzero_count += (uint16_t)(value != 0);
            }
            CHECK(av2h_inverse_rows(coefficients.dequantized, transposed, size, size,
                                    shapes[shape].row_shift, 0U, 0U, 0U) == AV2H_OK);
            CHECK(av2h_inverse_columns(transposed, expected, size, size, shapes[shape].column_shift,
                                       0U, 0U, 0U) == AV2H_OK);
            CHECK(av2h_reconstruct_transform_generic(NULL, &mode, &prefix, &transform,
                                                    &coefficients, NULL, 0U, &scratch,
                                                    &reconstruction) == AV2H_OK);
            for (uint16_t i = 0U; i < count; ++i)
                CHECK(reconstruction.residual[i] == expected[i]);
        }
    }
}

int main(void) {
    test_inverse_dct_sparse_and_dense();
    test_secondary_adst_set_adaptation_metadata();
    test_fsc_single_coefficient_uses_idtx();
    test_emerald_primary_mappings();
    test_v_flipadst_primary_mappings();
    test_adst_dct_primary_mappings();
    test_idtx_primary_mappings();
    test_emerald_secondary_signaling();
    test_chroma_derived_transform_types();
    test_chroma_wide_angle_uses_angle_delta();
    test_luma_wide_angle_transform_mapping();
    test_16x4_d203_uses_size0_cdf();
    test_arguments();
    if (failures != 0) {
        fprintf(stderr, "%d transform checks failed\n", failures);
        return 1;
    }
    puts("transform unit: pass");
    return 0;
}
