#ifndef EXPERIMENTAL_ENCODER_SYNTAX_H
#define EXPERIMENTAL_ENCODER_SYNTAX_H

#include "encoder/base.h"
#include "encoder/deblock.h"
#include "encoder/range.h"

#define ENC_M4_MIN_LEVEL_MAGNITUDE 1U
#define ENC_M4_MAX_LEVEL_MAGNITUDE 4U
#define ENC_RD_ADST8 2U
#define ENC_RD_BLEND8 3U
/* Bits 2..13 hold either a shared index or four independent 3-bit indices. */
#define ENC_RD_LAYOUT_MASK 3U
#define ENC_RD_TX_SHIFT 2U
#define ENC_RD_INDEPENDENT 0x8000U
#define ENC_RD_IDENTITY 0x4000U

static inline unsigned int enc_rd_tx_token(uint16_t shape, size_t tx) {
    if (shape == ENC_RD_ADST8) return 1U;
    unsigned int shift = ENC_RD_TX_SHIFT + ((shape & ENC_RD_INDEPENDENT) ? 3U * tx : 0U);
    return (shape >> shift) & 7U;
}

#define ENC_DO_SPLIT_ROWS 128U
#define ENC_RECT_TYPE_ROWS 128U
#define ENC_DO_EXT_PARTITION_ROWS 128U
#define ENC_DELTA_Q_ROWS 1U
#define ENC_Y_MODE_SET_ROWS 1U
#define ENC_Y_MODE_INDEX_ROWS 3U
#define ENC_Y_MODE_OFFSET_ROWS 3U
#define ENC_MRL_INDEX_ROWS 3U
#define ENC_IS_CFL_ROWS 3U
#define ENC_UV_MODE_ROWS 2U
#define ENC_FSC_MODE_ROWS 24U
#define ENC_TX_DO_PARTITION_ROWS 36U
#define ENC_TX_PARTITION_TYPE_ROWS 56U
#define ENC_PALETTE_Y_MODE_ROWS 1U
#define ENC_TXB_SKIP_ROWS 400U
#define ENC_V_TXB_SKIP_ROWS 48U
#define ENC_CHROMA_EOB_PT_16_ROWS 12U
#define ENC_CHROMA_EOB_PT_32_ROWS 12U
#define ENC_CHROMA_EOB_PT_64_ROWS 12U
#define ENC_CHROMA_EOB_PT_128_ROWS 12U
#define ENC_CHROMA_EOB_PT_256_ROWS 12U
#define ENC_COEFF_BASE_LF_EOB_UV_ROWS 16U
#define ENC_COEFF_BASE_EOB_UV_ROWS 16U
#define ENC_COEFF_BASE_LF_UV_ROWS 48U
#define ENC_COEFF_BASE_UV_ROWS 48U
#define ENC_COEFF_BR_UV_ROWS 16U
#define ENC_EOB_PT_64_ROWS 12U
#define ENC_EOB_PT_256_ROWS 12U
#define ENC_EOB_EXTRA_ROWS 4U
#define ENC_COEFF_BASE_EOB_ROWS 80U
#define ENC_COEFF_BASE_LF_EOB_ROWS 80U
#define ENC_COEFF_BASE_LF_ROWS 1320U
#define ENC_COEFF_BASE_ROWS 800U
#define ENC_COEFF_BR_LF_ROWS 56U
#define ENC_COEFF_BR_ROWS 28U
#define ENC_DC_SIGN_ROWS 48U
#define ENC_INTRA_TX_TYPE_SET1_ROWS 3U
#define ENC_INTRA_TX_TYPE_SET2_ROWS 3U
#define ENC_INTRA_TX_TYPE_LONG_ROWS 4U

typedef struct {
    uint16_t do_split[ENC_DO_SPLIT_ROWS][6U];
    uint16_t rect_type[ENC_RECT_TYPE_ROWS][6U];
    uint16_t do_ext_partition[ENC_DO_EXT_PARTITION_ROWS][6U];
    uint16_t do_uneven_4way_partition[ENC_DO_EXT_PARTITION_ROWS][6U];
    uint16_t delta_q[ENC_DELTA_Q_ROWS][12U];
    uint16_t y_mode_set[ENC_Y_MODE_SET_ROWS][8U];
    uint16_t y_mode_index[ENC_Y_MODE_INDEX_ROWS][12U];
    uint16_t y_mode_offset[ENC_Y_MODE_OFFSET_ROWS][10U];
    uint16_t mrl_index[ENC_MRL_INDEX_ROWS][8U];
    uint16_t mrl_sec_index[ENC_MRL_INDEX_ROWS][6U];
    uint16_t is_cfl[ENC_IS_CFL_ROWS][6U];
    uint16_t cfl_mhccp[1U][6U];
    uint16_t cfl_index[1U][6U];
    uint16_t cfl_sign[1U][12U];
    uint16_t cfl_alpha[6U][12U];
    uint16_t use_wiener_ns[1U][6U];
    uint16_t uv_mode[ENC_UV_MODE_ROWS][12U];
    uint16_t fsc_mode[ENC_FSC_MODE_ROWS][6U];
    uint16_t coeff_base_bob[36][7];
    uint16_t coeff_base_idtx[84][8];
    uint16_t coeff_br_idtx[84][8];
    uint16_t idtx_sign[108][6];
    uint16_t tx_do_partition[ENC_TX_DO_PARTITION_ROWS][6U];
    uint16_t tx_partition_type[ENC_TX_PARTITION_TYPE_ROWS][11U];
    uint16_t palette_y_mode[ENC_PALETTE_Y_MODE_ROWS][6U];
    uint16_t txb_skip[ENC_TXB_SKIP_ROWS][6U];
    uint16_t v_txb_skip[ENC_V_TXB_SKIP_ROWS][6U];
    uint16_t chroma_eob_pt_16[ENC_CHROMA_EOB_PT_16_ROWS][9U];
    uint16_t chroma_eob_pt_32[ENC_CHROMA_EOB_PT_32_ROWS][10U];
    uint16_t chroma_eob_pt_64[ENC_CHROMA_EOB_PT_64_ROWS][11U];
    uint16_t chroma_eob_pt_128[ENC_CHROMA_EOB_PT_128_ROWS][12U];
    uint16_t chroma_eob_pt_256[ENC_CHROMA_EOB_PT_256_ROWS][12U];
    uint16_t coeff_base_lf_eob_uv[ENC_COEFF_BASE_LF_EOB_UV_ROWS][9U];
    uint16_t coeff_base_eob_uv[ENC_COEFF_BASE_EOB_UV_ROWS][7U];
    uint16_t coeff_base_lf_uv[ENC_COEFF_BASE_LF_UV_ROWS][10U];
    uint16_t coeff_base_uv[ENC_COEFF_BASE_UV_ROWS][8U];
    uint16_t coeff_br_uv[ENC_COEFF_BR_UV_ROWS][8U];
    uint16_t eob_pt_64[ENC_EOB_PT_64_ROWS][11U];
    uint16_t eob_pt_256[ENC_EOB_PT_256_ROWS][12U];
    uint16_t eob_extra[ENC_EOB_EXTRA_ROWS][6U];
    uint16_t coeff_base_eob[ENC_COEFF_BASE_EOB_ROWS][7U];
    uint16_t coeff_base_lf_eob[ENC_COEFF_BASE_LF_EOB_ROWS][9U];
    uint16_t coeff_base_lf[ENC_COEFF_BASE_LF_ROWS][10U];
    uint16_t coeff_base[ENC_COEFF_BASE_ROWS][8U];
    uint16_t coeff_br_lf[ENC_COEFF_BR_LF_ROWS][8U];
    uint16_t coeff_br[ENC_COEFF_BR_ROWS][8U];
    uint16_t dc_sign[ENC_DC_SIGN_ROWS][6U];
    uint16_t intra_tx_type_set1[ENC_INTRA_TX_TYPE_SET1_ROWS][11U];
    uint16_t intra_tx_type_set2[ENC_INTRA_TX_TYPE_SET2_ROWS][6U];
    uint16_t intra_tx_type_long[ENC_INTRA_TX_TYPE_LONG_ROWS][8U];
    uint16_t secondary_tx16[8U];
} EncSyntaxCdfs;

typedef struct {
    int8_t alpha[2U];
    uint8_t token;
} EncUvMode;

typedef struct {
    uint32_t base_symbol;
    uint32_t br_symbol;
    uint32_t coded_level;
    uint32_t remainder;
} EncCoeffValueCoding;

typedef struct {
    int separate_uv_delta_q;
    int equal_ac_dc_q;
    int base_y_dc_delta_q;
    int y_dc_delta_q_enabled;
    int base_uv_dc_delta_q;
    int uv_dc_delta_q_enabled;
    int base_uv_ac_delta_q;
    int uv_ac_delta_q_enabled;
} EncQuantizerDeltaConfig;

typedef struct {
    int16_t y_dc;
    int16_t u_dc;
    int16_t u_ac;
    int16_t v_dc;
    int16_t v_ac;
} EncFrameQuantizerDeltas;

typedef EncStatus (*EncAc8x8RdLeafSearch)(
    void *opaque, void *transaction,
    size_t block_x, size_t block_y,
    size_t block_width, size_t block_height,
    uint8_t *selected_mode, int16_t selected_levels[4U][64U]);

typedef EncStatus (*EncPartitionRdLeafSearch)(
    void *opaque, void *transaction,
    size_t block_x, size_t block_y,
    size_t block_width, size_t block_height,
    uint8_t *selected_mode, uint16_t *selected_shape,
    int16_t selected_levels[4U][64U]);

EncStatus enc_range_writer_signed_literal(
    EncRangeWriter *writer, int32_t value, unsigned int magnitude_bits);
EncStatus enc_range_writer_ns(
    EncRangeWriter *writer, uint32_t value, uint32_t symbol_count);
EncStatus enc_range_writer_coeff_remainder(
    EncRangeWriter *writer, uint32_t value, uint32_t predicted_level);
EncStatus enc_range_writer_coeff_value(
    EncRangeWriter *writer, uint32_t magnitude, int is_eob,
    uint32_t base_levels, uint32_t base_range, uint32_t predicted_level,
    uint16_t *base_cdf, uint16_t *br_cdf, int update_cdf,
    EncCoeffValueCoding *coding);

EncStatus enc_syntax_cdfs_init(EncSyntaxCdfs *cdfs);
EncStatus enc_syntax_ac8x8_cdfs_init(EncSyntaxCdfs *cdfs, size_t q_context);
EncStatus enc_ac8x8_trial_rate(
    EncSyntaxCdfs *cdfs, const int16_t levels[64U], size_t q_context,
    size_t skip_context, size_t sign_context, unsigned int tx_token, size_t *tell_bits);
/* The caller guarantees all coefficients past scan rank eight are zero. */
EncStatus enc_ac8x8_sparse_rate(EncSyntaxCdfs *cdfs, const int16_t levels[64],
    size_t q_context, unsigned int tx_token, size_t *tell_bits);

/* A borrowed entropy prefix. Undo its CDF journal before committing the leaf. */
typedef struct {
    EncRangeWriter writer;
    EncSyntaxCdfs *cdfs;
    uint16_t *secondary;
    size_t tx, q_context, skip, sign;
} EncTxRate;

EncStatus enc_rd_tx_prefix(void *transaction, uint8_t mode, uint16_t shape,
    const int16_t *levels, size_t tx, EncTxRate *prefix);
uint32_t enc_rd_prefix_q4(const void *transaction);
EncStatus enc_rd_tx_rate_q4(const EncTxRate *prefix, const int16_t levels[64], size_t *rate);
uint16_t *enc_syntax_do_split_cdf(
    EncSyntaxCdfs *cdfs, size_t partition_structure, size_t context);
uint16_t *enc_syntax_rect_type_cdf(
    EncSyntaxCdfs *cdfs, size_t partition_structure, size_t context);
uint16_t *enc_syntax_do_ext_partition_cdf(
    EncSyntaxCdfs *cdfs, size_t partition_structure, size_t context);
uint16_t *enc_syntax_delta_q_cdf(EncSyntaxCdfs *cdfs);
uint16_t *enc_syntax_y_mode_set_cdf(EncSyntaxCdfs *cdfs);
uint16_t *enc_syntax_y_mode_index_cdf(EncSyntaxCdfs *cdfs, size_t context);
uint16_t *enc_syntax_y_mode_offset_cdf(EncSyntaxCdfs *cdfs, size_t context);
uint16_t *enc_syntax_mrl_index_cdf(EncSyntaxCdfs *cdfs, size_t context);
uint16_t *enc_syntax_is_cfl_cdf(EncSyntaxCdfs *cdfs, size_t context);
uint16_t *enc_syntax_uv_mode_cdf(EncSyntaxCdfs *cdfs, size_t context);
uint16_t *enc_syntax_fsc_mode_cdf(
    EncSyntaxCdfs *cdfs, size_t context, size_t block_size_context);
uint16_t *enc_syntax_tx_do_partition_cdf(
    EncSyntaxCdfs *cdfs, size_t fsc_mode, size_t is_inter,
    size_t size_group);
uint16_t *enc_syntax_tx_partition_type_cdf(
    EncSyntaxCdfs *cdfs, size_t fsc_mode, size_t is_inter,
    size_t size_group);
uint16_t *enc_syntax_palette_y_mode_cdf(EncSyntaxCdfs *cdfs);
uint16_t *enc_syntax_txb_skip_cdf(
    EncSyntaxCdfs *cdfs, size_t q_context, size_t plane_type,
    size_t tx_size, size_t skip_context);
uint16_t *enc_syntax_v_txb_skip_cdf(
    EncSyntaxCdfs *cdfs, size_t q_context, size_t skip_context);
uint16_t *enc_syntax_chroma_eob_pt_cdf(
    EncSyntaxCdfs *cdfs, size_t q_context, size_t eob_class,
    size_t *symbol_count);
uint16_t *enc_syntax_coeff_base_lf_eob_uv_cdf(
    EncSyntaxCdfs *cdfs, size_t q_context, size_t context);
uint16_t *enc_syntax_coeff_base_eob_uv_cdf(
    EncSyntaxCdfs *cdfs, size_t q_context, size_t context);
uint16_t *enc_syntax_coeff_base_lf_uv_cdf(
    EncSyntaxCdfs *cdfs, size_t q_context, size_t context);
uint16_t *enc_syntax_coeff_base_uv_cdf(
    EncSyntaxCdfs *cdfs, size_t q_context, size_t context);
uint16_t *enc_syntax_coeff_br_uv_cdf(
    EncSyntaxCdfs *cdfs, size_t q_context, size_t context);
uint16_t *enc_syntax_eob_pt_64_cdf(
    EncSyntaxCdfs *cdfs, size_t q_context, size_t plane_context);
uint16_t *enc_syntax_eob_pt_256_cdf(
    EncSyntaxCdfs *cdfs, size_t q_context, size_t plane_context);
uint16_t *enc_syntax_eob_extra_cdf(
    EncSyntaxCdfs *cdfs, size_t q_context);
uint16_t *enc_syntax_coeff_base_eob_cdf(
    EncSyntaxCdfs *cdfs, size_t q_context, size_t tx_size, size_t context);
uint16_t *enc_syntax_coeff_base_lf_eob_cdf(
    EncSyntaxCdfs *cdfs, size_t q_context, size_t tx_size, size_t context);
uint16_t *enc_syntax_coeff_base_lf_cdf(
    EncSyntaxCdfs *cdfs, size_t q_context, size_t tx_size, size_t context,
    size_t tcq_state);
uint16_t *enc_syntax_coeff_base_cdf(
    EncSyntaxCdfs *cdfs, size_t q_context, size_t tx_size, size_t context,
    size_t tcq_state);
uint16_t *enc_syntax_coeff_br_lf_cdf(
    EncSyntaxCdfs *cdfs, size_t q_context, size_t context);
uint16_t *enc_syntax_coeff_br_cdf(
    EncSyntaxCdfs *cdfs, size_t q_context, size_t context);
uint16_t *enc_syntax_dc_sign_cdf(
    EncSyntaxCdfs *cdfs, size_t q_context, size_t plane_type,
    size_t sign_group, size_t context);
uint16_t *enc_syntax_intra_tx_type_set1_cdf(
    EncSyntaxCdfs *cdfs, size_t context);
uint16_t *enc_syntax_intra_tx_type_set2_cdf(
    EncSyntaxCdfs *cdfs, size_t context);
uint16_t *enc_syntax_intra_tx_type_long_cdf(
    EncSyntaxCdfs *cdfs, size_t tx_size_context);

EncStatus enc_m1_sequence_header(void *data, size_t capacity, size_t *size);
EncStatus enc_m1_frame_header(void *data, size_t capacity, size_t *size);
EncStatus enc_m1_tile(void *data, size_t capacity, size_t *size);
EncStatus enc_m3_sequence_header(void *data, size_t capacity, size_t *size,
                                 size_t width, size_t height);
EncStatus enc_m3_sequence_header_for_format(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height, unsigned int chroma_format_idc);
EncStatus enc_sequence_header_uv_modes(
    void *data, size_t capacity, size_t *size, size_t width, size_t height,
    unsigned int format, const EncQuantizerDeltaConfig *config);
EncStatus enc_m3_sequence_header_for_qdelta(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height, unsigned int chroma_format_idc,
    const EncQuantizerDeltaConfig *config);
EncStatus enc_m4_sequence_header(void *data, size_t capacity, size_t *size);
EncStatus enc_m3_frame_header(void *data, size_t capacity, size_t *size);
EncStatus enc_m3_frame_header_q(void *data, size_t capacity, size_t *size,
                                unsigned int qindex);
EncStatus enc_m3_frame_header_q_for_size(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height, unsigned int qindex);
EncStatus enc_m3_frame_header_filtered(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height, unsigned int qindex,
    int color, EncFilterParams filter);
EncStatus enc_m3_sequence_header_filtered(
    void *data, size_t capacity, size_t *size, size_t width, size_t height,
    EncFilterParams filter);
EncStatus enc_ac8x8_restored_tile(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height, unsigned int qindex,
    EncAc8x8RdLeafSearch replay, void *opaque, const uint8_t *units);
EncStatus enc_m3_frame_header_qdelta_for_size(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height, unsigned int qindex,
    const EncQuantizerDeltaConfig *config,
    const EncFrameQuantizerDeltas *deltas);
EncStatus enc_m4_frame_header(void *data, size_t capacity, size_t *size);
EncStatus enc_m4_ac_tile(void *data, size_t capacity, size_t *size,
                         int16_t dc_level, int16_t ac_level);
EncStatus enc_m3_dc_tile(void *data, size_t capacity, size_t *size,
                         unsigned int quant_level, unsigned int sign);
EncStatus enc_m3_dc_grid_tile(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height, const int16_t *levels, size_t level_count);
EncStatus enc_m3_dc_grid_tile_q(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height, const int16_t *levels, size_t level_count,
    unsigned int qindex);
EncStatus enc_m3_intra_grid_tile_q(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height, const int16_t *levels, size_t level_count,
    const uint8_t *luma_modes, size_t luma_mode_count,
    unsigned int qindex);
EncStatus enc_ac8x8_grid_tile_q(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height, const int16_t *levels, size_t level_count,
    unsigned int qindex);
EncStatus enc_ac8x8_intra_grid_tile_q(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height, const int16_t *levels, size_t level_count,
    const uint8_t *luma_modes, size_t luma_mode_count,
    unsigned int qindex);
EncStatus enc_ac8x8_rd_grid_tile_q(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height, unsigned int qindex,
    EncAc8x8RdLeafSearch search, void *opaque);
EncStatus enc_ac8x8_rd_yuv_chroma_grid_tile_q(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height,
    const int16_t *u_levels, const int16_t *v_levels,
    size_t chroma_level_count, unsigned int chroma_format_idc,
    unsigned int qindex, const uint8_t *luma_modes,
    size_t luma_mode_count, EncAc8x8RdLeafSearch search, void *opaque);
int enc_ac8x8_rd_smooth_edge(const void *transaction);
EncStatus enc_ac8x8_rd_transaction_trial(
    void *transaction, uint8_t mode,
    const int16_t *levels, size_t transform_count,
    size_t *tell_bits);
EncStatus enc_partition_rd_transaction_trial(
    void *transaction, uint8_t mode, uint16_t shape,
    int16_t levels[4U][64U], size_t *tell_bits);
EncStatus enc_partition_rd_grid_tile_q(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height, unsigned int qindex,
    EncPartitionRdLeafSearch search, void *opaque);
typedef EncStatus (*EncRdSplitSearch)(
    void *opaque, void *transaction, size_t x, size_t y,
    size_t width, size_t height, uint8_t *split);
EncStatus enc_rect_rd_trial(
    void *transaction, void *trial_state, uint8_t axis, size_t *tell_bits);
EncStatus enc_rect_rd_grid_tile_q(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height, unsigned int qindex,
    EncPartitionRdLeafSearch search, void *opaque, EncRdSplitSearch choose_split);
EncStatus enc_rect_rd_color_tile(
    void *data, size_t capacity, size_t *size, size_t width, size_t height,
    const int16_t *u, const int16_t *v, size_t chroma_count,
    unsigned int format, unsigned int qindex, const uint8_t *luma_grid,
    const uint8_t *uv_splits, size_t uv_split_count, const EncUvMode *uv,
    EncPartitionRdLeafSearch search, void *opaque, EncRdSplitSearch choose_split);
EncStatus enc_partition_rd_yuv_chroma_grid_tile_q(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height,
    const int16_t *u_levels, const int16_t *v_levels,
    size_t chroma_level_count, unsigned int chroma_format_idc,
    unsigned int qindex, const uint8_t *luma_modes,
    size_t luma_mode_count, EncPartitionRdLeafSearch search, void *opaque);
EncStatus enc_ac8x8_coeff_rate(
    const int16_t levels[64U], unsigned int qindex,
    size_t skip_context, size_t sign_context, size_t *tell_bits);
EncStatus enc_m3_dc_i420_i444_8x8_tile_q(
    void *data, size_t capacity, size_t *size,
    int16_t y_level, int16_t u_level, int16_t v_level,
    unsigned int chroma_format_idc, unsigned int qindex);
EncStatus enc_m3_dc_yuv_grid_tile_q(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height,
    const int16_t *y_levels, const int16_t *u_levels,
    const int16_t *v_levels, size_t level_count,
    unsigned int chroma_format_idc, unsigned int qindex);
EncStatus enc_ac8x8_yuv_grid_tile_q(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height,
    const int16_t *y_levels, const int16_t *u_levels,
    const int16_t *v_levels, size_t level_count,
    unsigned int chroma_format_idc, unsigned int qindex);
EncStatus enc_ac8x8_yuv_chroma_grid_tile_q(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height,
    const int16_t *y_levels, const int16_t *u_levels,
    const int16_t *v_levels, size_t level_count, size_t chroma_level_count,
    unsigned int chroma_format_idc, unsigned int qindex);
EncStatus enc_ac8x8_intra_yuv_chroma_grid_tile_q(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height,
    const int16_t *y_levels, const int16_t *u_levels,
    const int16_t *v_levels, size_t level_count, size_t chroma_level_count,
    const uint8_t *luma_modes, size_t luma_mode_count,
    unsigned int chroma_format_idc, unsigned int qindex, const EncUvMode *uv);
EncStatus enc_m3_intra_yuv_grid_tile_q(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height,
    const int16_t *y_levels, const int16_t *u_levels,
    const int16_t *v_levels, size_t level_count,
    const uint8_t *luma_modes, size_t luma_mode_count,
    const uint8_t *chroma_modes, size_t chroma_mode_count,
    unsigned int chroma_format_idc, unsigned int qindex);
EncStatus enc_m3_dc_i420_single_leaf_tile_q(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height,
    const int16_t *y_levels, size_t y_level_count,
    int16_t u_level, int16_t v_level, unsigned int qindex);

#endif
