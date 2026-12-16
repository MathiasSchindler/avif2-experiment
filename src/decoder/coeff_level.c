#include "coeff_level.h"

#include "internal/coeff_common.h"
#include "internal/coeff_modules.h"
#include "internal/decode_diagnostics.h"

#include <stddef.h>

#if defined(AV2HEIF_ENABLE_DIAGNOSTICS)
const uint16_t *av2h_coeff_level_diagnostic_cdf(const Av2hDecodeDiagnostics *diagnostics) {
    return diagnostics != NULL ? diagnostics->coefficient_level_cdf : NULL;
}

const uint64_t *av2h_coeff_level_diagnostic_range(const Av2hDecodeDiagnostics *diagnostics) {
    return diagnostics != NULL ? diagnostics->coefficient_level_range : NULL;
}

#endif

uint8_t av2h_tcq_quantizer(uint8_t state) {
    return (uint8_t)((state & 2U) != 0U);
}

uint8_t av2h_tcq_next_state(uint8_t state, uint32_t absolute_level) {
    static const uint8_t next_state[8U][2U] = {{0U, 4U}, {4U, 0U}, {1U, 5U}, {5U, 1U},
                                               {6U, 2U}, {2U, 6U}, {7U, 3U}, {3U, 7U}};
    if (state >= 8U)
        state = 0U;
    return next_state[state][absolute_level & 1U];
}

static int q_level_profile_supported(const Av2hCoeffLevelCdfs *cdfs, const Av2hFrameState *frame,
                                     const Av2hCoeffPrefix *prefix,
                                     const Av2hTransformType *transform) {
    if (cdfs->q_context != av2h_coeff_q_context(frame->base_q_index)) {
        return 0;
    }
    {
        Av2hCoeffTxGeometry geometry;
        (void)transform;
        return av2h_coeff_tx_geometry(prefix->tx_size, &geometry) == AV2H_OK;
    }
}

static int q_eob_context_supported(const Av2hCoeffLevelCdfs *cdfs, uint8_t tx_context,
                                   uint8_t context) {
    return cdfs->q_context < 4U && tx_context < 5U && context < 4U;
}

static int q_base_context_supported(const Av2hCoeffLevelCdfs *cdfs, uint8_t tx_context,
                                    uint8_t context, uint8_t low) {
    return cdfs->q_context < 4U && tx_context < 5U && context < (low ? 33U : 20U);
}

static int q_br_context_supported(const Av2hCoeffLevelCdfs *cdfs, uint8_t context, uint8_t low) {
    return cdfs->q_context < 4U && context < (low ? 14U : 7U);
}

static uint16_t *q0_base_cdf(Av2hCoeffLevelCdfs *cdfs, uint8_t tx_context, uint8_t context,
                             uint8_t low) {
    switch (tx_context) {
    case 0U:
        return low ? cdfs->q0_txs0_base_lf[context] : cdfs->q0_txs0_base[context];
    case 1U:
        return low ? cdfs->q0_txs1_base_lf[context] : cdfs->q0_txs1_base[context];
    case 2U:
        return low ? cdfs->q0_txs2_base_lf[context] : cdfs->q0_txs2_base[context];
    case 3U:
        return low ? cdfs->q0_txs3_base_lf[context] : cdfs->q0_txs3_base[context];
    case 4U:
        return low ? cdfs->q0_txs4_base_lf[context] : cdfs->q0_txs4_base[context];
    default:
        return NULL;
    }
}

static uint16_t *q0_eob_cdf(Av2hCoeffLevelCdfs *cdfs, uint8_t tx_context, uint8_t context,
                            uint8_t low) {
    switch (tx_context) {
    case 0U:
        return low ? cdfs->q0_txs0_eob_base_lf[context] : cdfs->q0_txs0_eob_base[context];
    case 1U:
        return low ? cdfs->q0_txs1_eob_base_lf[context] : cdfs->q0_txs1_eob_base[context];
    case 2U:
        return low ? cdfs->q0_txs2_eob_base_lf[context] : cdfs->q0_txs2_eob_base[context];
    case 3U:
        return low ? cdfs->q0_txs3_eob_base_lf[context] : cdfs->q0_txs3_eob_base[context];
    case 4U:
        return low ? cdfs->q0_txs4_eob_base_lf[context] : cdfs->q0_txs4_eob_base[context];
    default:
        return NULL;
    }
}

static Av2hStatus read_base_level(Av2hRangeDecoder *decoder, Av2hCoeffLevelCdfs *cdfs,
                                  Av2hCoeffBlock *block, uint8_t tx_context, uint16_t position,
                                  uint8_t vertical, uint8_t low, uint8_t transpose,
                                  uint8_t tcq_quantizer, uint8_t *level) {
    uint8_t context = low ? av2h_coeff_lf_context(block, position, vertical, transpose)
                          : av2h_coeff_base_context(block, position, vertical, transpose);
    uint16_t *cdf;
    uint32_t symbol;
    block->diagnostic_position = position;
    block->diagnostic_context = context;
    block->diagnostic_kind = low ? 1U : 0U;
    if (!q_base_context_supported(cdfs, tx_context, context, low)) {
        return AV2H_UNSUPPORTED;
    }
    if (cdfs->q_context == 0U && tcq_quantizer == 0U) {
        cdf = q0_base_cdf(cdfs, tx_context, context, low);
    } else {
        cdf = low ? cdfs->full_base_lf[tx_context][context][tcq_quantizer]
                  : cdfs->full_base[tx_context][context][tcq_quantizer];
    }
    if (cdf == NULL)
        return AV2H_UNSUPPORTED;
    symbol = av2h_range_read_adaptive(decoder, cdf, low ? 6U : 4U);
    if (av2h_range_status(decoder) != AV2H_OK) {
        return av2h_range_status(decoder);
    }
    *level = (uint8_t)symbol;
    if (symbol > (low ? 4U : 2U)) {
        uint8_t context_br = av2h_coeff_br_context(block, position, vertical, low, transpose);
        block->diagnostic_context = context_br;
        block->diagnostic_kind = low ? 3U : 2U;
        if (!q_br_context_supported(cdfs, context_br, low)) {
            return AV2H_UNSUPPORTED;
        }
        cdf = low ? cdfs->full_br_lf[context_br] : cdfs->full_br[context_br];
        if (cdf == NULL)
            return AV2H_UNSUPPORTED;
        symbol = av2h_range_read_adaptive(decoder, cdf, 4U);
        if (av2h_range_status(decoder) != AV2H_OK) {
            return av2h_range_status(decoder);
        }
        *level = (uint8_t)(*level + symbol);
    }
    return AV2H_OK;
}

static Av2hStatus read_unary(Av2hRangeDecoder *decoder, uint8_t maximum, uint8_t *value) {
    uint8_t count;
    for (count = 0U; count < maximum; ++count) {
        uint32_t bit = av2h_range_read_bypass(decoder, 1U);
        if (av2h_range_status(decoder) != AV2H_OK) {
            return av2h_range_status(decoder);
        }
        if (bit != 0U)
            break;
    }
    *value = count;
    return AV2H_OK;
}

static Av2hStatus read_high_range(Av2hRangeDecoder *decoder, uint32_t context, uint32_t *value) {
    uint8_t rice = 1U;
    uint8_t quotient = 0U;
    uint8_t maximum;
    uint32_t remainder;
    Av2hStatus status;
    while (rice < 6U && context >= (4U << (rice - 1U)))
        ++rice;
    maximum = (uint8_t)av2h_coeff_minimum((unsigned int)rice + 4U, 6U);
    status = read_unary(decoder, maximum, &quotient);
    if (status != AV2H_OK)
        return status;
    if (quotient == maximum) {
        uint8_t length = 0U;
        status = read_unary(decoder, 21U, &length);
        if (status != AV2H_OK || length > 20U)
            return AV2H_INVALID_DATA;
        length = (uint8_t)(length + rice + 1U);
        if (length >= 32U)
            return AV2H_INVALID_DATA;
        remainder = (1U << length) + av2h_range_read_bypass(decoder, length) - (1U << (rice + 1U));
    } else {
        remainder = av2h_range_read_bypass(decoder, rice);
    }
    if (av2h_range_status(decoder) != AV2H_OK) {
        return av2h_range_status(decoder);
    }
    *value = remainder + ((uint32_t)quotient << rice);
    return AV2H_OK;
}

static Av2hStatus read_fsc_block(Av2hRangeDecoder *decoder, Av2hCoeffLevelCdfs *cdfs,
                                 const Av2hSequenceState *sequence, const Av2hFrameState *frame,
                                 const Av2hCoeffPrefix *prefix, const Av2hTransformType *transform,
                                 Av2hCoeffBlock *block) {
    uint16_t scan_index;
    uint16_t bob;
    uint32_t high_average = 0U;
    uint32_t cul_level = 0U;
    uint8_t tx_context;
    Av2hCoeffTxGeometry geometry;
    Av2hCoeffDequantSteps dequant_steps;
    Av2hStatus status;
    if (prefix->all_zero || prefix->eob == 0U ||
        (transform->primary_type != AV2H_TX_IDTX &&
         !(prefix->q_index == 0U && transform->primary_type == AV2H_TX_DCT_DCT)) ||
        transform->secondary_symbol != 0U) {
        return AV2H_UNSUPPORTED;
    }
    if (av2h_coeff_tx_geometry(prefix->tx_size, &geometry) != AV2H_OK) {
        return AV2H_UNSUPPORTED;
    }
    status = av2h_coeff_dequant_steps(sequence, frame,
                                      prefix->q_index != 0U ? prefix->q_index : frame->base_q_index,
                                      0U, &dequant_steps);
    if (status != AV2H_OK)
        return status;
    tx_context = geometry.tx_context > 2U ? 2U : geometry.tx_context;
    block->width = geometry.width;
    block->height = geometry.height;
    block->coefficient_count = (uint16_t)(block->width * block->height);
    if (prefix->eob > block->coefficient_count) {
        return AV2H_INVALID_DATA;
    }
    for (scan_index = 0U; scan_index < AV2H_COEFF_CAPACITY; ++scan_index) {
        block->base_levels[scan_index] = 0U;
        block->quantized[scan_index] = 0;
        block->dequantized[scan_index] = 0;
    }
    block->nonzero_count = 0U;
    block->dc_value = 0;
    block->before_levels_bits = av2h_range_tell(decoder);
    bob = (uint16_t)(block->coefficient_count - prefix->eob);
    const Av2hCoeffScanCursor first =
        av2h_coeff_scan_start(bob, block->width, block->height, 0U, 0U);
    Av2hCoeffScanCursor scan = first;
    {
        uint16_t position = av2h_coeff_scan_cursor_position(scan, block->width);
        uint8_t context = bob <= block->coefficient_count / 8U   ? 0U
                          : bob <= block->coefficient_count / 4U ? 1U
                                                                 : 2U;
        uint16_t *cdf = cdfs->fsc_bob_all[tx_context][context];
        uint32_t symbol;
        if (position >= AV2H_COEFF_CAPACITY)
            return AV2H_INVALID_DATA;
        block->diagnostic_position = position;
        block->diagnostic_context = context;
        block->diagnostic_kind = 13U;
        if (cdf == NULL)
            return AV2H_UNSUPPORTED;
        symbol = av2h_range_read_adaptive(decoder, cdf, 3U);
        if (av2h_range_status(decoder) != AV2H_OK) {
            return av2h_range_status(decoder);
        }
        block->base_levels[position] = (uint8_t)(symbol + 1U);
        if (block->base_levels[position] > 2U) {
            context = av2h_coeff_fsc_br_context(block, position);
            block->diagnostic_context = context;
            block->diagnostic_kind = 14U;
            cdf = cdfs->fsc_br_all[tx_context][context];
            symbol = av2h_range_read_adaptive(decoder, cdf, 4U);
            if (av2h_range_status(decoder) != AV2H_OK) {
                return av2h_range_status(decoder);
            }
            block->base_levels[position] = (uint8_t)(block->base_levels[position] + symbol);
        }
    }
    for (scan_index = (uint16_t)(bob + 1U); scan_index < block->coefficient_count; ++scan_index) {
        av2h_coeff_scan_next_diagonal(&scan, block->width, block->height);
        uint16_t position = av2h_coeff_scan_cursor_position(scan, block->width);
        uint8_t context = av2h_coeff_fsc_base_context(block, position);
        uint16_t *cdf = cdfs->fsc_base_all[tx_context][context];
        uint32_t symbol;
        block->diagnostic_position = position;
        block->diagnostic_context = context;
        block->diagnostic_kind = 15U;
        if (cdf == NULL)
            return AV2H_UNSUPPORTED;
        symbol = av2h_range_read_adaptive(decoder, cdf, 4U);
        if (av2h_range_status(decoder) != AV2H_OK) {
            return av2h_range_status(decoder);
        }
        block->base_levels[position] = (uint8_t)symbol;
        if (symbol > 2U) {
            context = av2h_coeff_fsc_br_context(block, position);
            block->diagnostic_context = context;
            block->diagnostic_kind = 16U;
            cdf = cdfs->fsc_br_all[tx_context][context];
            symbol = av2h_range_read_adaptive(decoder, cdf, 4U);
            if (av2h_range_status(decoder) != AV2H_OK) {
                return av2h_range_status(decoder);
            }
            block->base_levels[position] = (uint8_t)(block->base_levels[position] + symbol);
        }
    }
    block->after_levels_bits = av2h_range_tell(decoder);
    for (scan_index = bob, scan = first; scan_index < block->coefficient_count;
         ++scan_index, av2h_coeff_scan_next_diagonal(&scan, block->width, block->height)) {
        uint16_t position = av2h_coeff_scan_cursor_position(scan, block->width);
        uint32_t final_level = block->base_levels[position];
        uint8_t context;
        uint16_t *cdf;
        uint8_t sign;
        uint64_t dequantized_magnitude;
        if (final_level == 0U)
            continue;
        context = av2h_coeff_fsc_sign_context(block, position);
        block->diagnostic_position = position;
        block->diagnostic_context = context;
        block->diagnostic_kind = 17U;
        cdf = cdfs->fsc_sign_all[tx_context][context];
        sign = (uint8_t)av2h_range_read_adaptive(decoder, cdf, 2U);
        if (av2h_range_status(decoder) != AV2H_OK) {
            return av2h_range_status(decoder);
        }
        if (final_level >= 6U) {
            uint32_t high;
            block->diagnostic_context = (uint8_t)high_average;
            block->diagnostic_kind = 18U;
            status = read_high_range(decoder, high_average, &high);
            if (status != AV2H_OK)
                return status;
            final_level += high;
            high_average = (high_average + high) >> 1U;
        }
        if (final_level > 32767U)
            return AV2H_INVALID_DATA;
        block->quantized[position] = sign ? -(int32_t)final_level : (int32_t)final_level;
        if (position == 0U)
            block->dc_value = block->quantized[position];
        dequantized_magnitude = position == 0U ? dequant_steps.dc : dequant_steps.ac;
        block->dequantized[position] = av2h_coeff_dequantize_level_for_sequence(
            sequence, final_level, sign, (uint32_t)dequantized_magnitude, geometry.dequant_shift);
        ++block->nonzero_count;
        cul_level += final_level;
    }
    block->cul_level = av2h_coeff_finalize_cul_level(cul_level, block->dc_value);
    block->after_coefficients_bits = av2h_range_tell(decoder);
    return AV2H_OK;
}

static inline uint8_t scan_is_low(Av2hCoeffScanCursor scan, uint8_t vertical, uint8_t column_scan) {
    return (uint8_t)(vertical      ? scan.row < 2U
                     : column_scan ? scan.column < 2U
                                   : scan.row + scan.column < 4U);
}

Av2hStatus av2h_coeff_block_read(Av2hRangeDecoder *decoder, Av2hCoeffLevelCdfs *cdfs,
                                 const Av2hSequenceState *sequence, const Av2hFrameState *frame,
                                 const Av2hLeafMode *mode, const Av2hCoeffPrefix *prefix,
                                 const Av2hTransformType *transform, uint8_t dc_sign_context,
                                 Av2hCoeffBlock *block) {
    uint16_t scan_index;
    uint8_t tx_context;
    uint8_t vertical;
    uint8_t column_scan;
    uint8_t context;
    uint16_t *cdf;
    uint32_t symbol;
    uint32_t high_average = 0U;
    uint32_t cul_level = 0U;
    uint8_t tcq_mode;
    uint8_t tcq_state = 0U;
    uint8_t dequant_state = 0U;
    uint8_t parity_hiding = 0U;
    uint8_t parity_hidden = 0U;
    Av2hCoeffTxGeometry geometry;
    Av2hCoeffDequantSteps dequant_steps;
    Av2hStatus status;
    if (decoder == NULL || cdfs == NULL || sequence == NULL || frame == NULL || mode == NULL ||
        prefix == NULL || transform == NULL || block == NULL) {
        return AV2H_INVALID_ARGUMENT;
    }
    if (cdfs->q_context != av2h_coeff_q_context(frame->base_q_index)) {
        return AV2H_UNSUPPORTED;
    }
    if (prefix->all_zero || prefix->eob == 0U) {
        return AV2H_UNSUPPORTED;
    }
    if (mode->fsc_mode || transform->primary_type == AV2H_TX_IDTX) {
        return read_fsc_block(decoder, cdfs, sequence, frame, prefix, transform, block);
    }
    if (mode->fsc_mode || prefix->all_zero || prefix->eob == 0U || dc_sign_context >= 3U ||
        !q_level_profile_supported(cdfs, frame, prefix, transform)) {
        return AV2H_UNSUPPORTED;
    }
    if (av2h_coeff_tx_geometry(prefix->tx_size, &geometry) != AV2H_OK) {
        return AV2H_UNSUPPORTED;
    }
    status = av2h_coeff_dequant_steps(sequence, frame,
                                      prefix->q_index != 0U ? prefix->q_index : frame->base_q_index,
                                      0U, &dequant_steps);
    if (status != AV2H_OK)
        return status;
    block->width = geometry.width;
    block->height = geometry.height;
    tx_context = geometry.tx_context;
    if (frame->base_q_index == 224U && prefix->tx_size == AV2H_TX_8X16) {
        tx_context = 2U;
    }
    vertical = (uint8_t)(transform->primary_type == AV2H_TX_V_DCT ||
                         transform->primary_type == AV2H_TX_V_ADST ||
                         transform->primary_type == AV2H_TX_V_FLIPADST);
    column_scan = (uint8_t)(transform->primary_type == AV2H_TX_H_DCT ||
                            transform->primary_type == AV2H_TX_H_ADST ||
                            transform->primary_type == AV2H_TX_H_FLIPADST);
    if (transform->primary_type > AV2H_TX_H_FLIPADST) {
        return AV2H_UNSUPPORTED;
    }
    tcq_mode =
        (uint8_t)(sequence->enable_tcq != 0U && transform->primary_type <= AV2H_TX_FLIPADST_ADST &&
                  !av2h_quantizer_is_lossless(sequence, frame,
                                              prefix->q_index != 0U ? prefix->q_index
                                                                    : frame->base_q_index));
    parity_hiding = (uint8_t)(frame->allow_parity_hiding != 0U && !tcq_mode &&
                              transform->primary_type != AV2H_TX_IDTX && prefix->eob > 4U &&
                              !av2h_quantizer_is_lossless(
                                  sequence, frame,
                                  prefix->q_index != 0U ? prefix->q_index : frame->base_q_index));
    block->coefficient_count = (uint16_t)(block->width * block->height);
    if (prefix->eob > block->coefficient_count)
        return AV2H_INVALID_DATA;
    for (scan_index = 0U; scan_index < AV2H_COEFF_CAPACITY; ++scan_index) {
        block->base_levels[scan_index] = 0U;
        block->quantized[scan_index] = 0;
        block->dequantized[scan_index] = 0;
    }
    block->nonzero_count = 0U;
    block->before_levels_bits = av2h_range_tell(decoder);
    scan_index = (uint16_t)(prefix->eob - 1U);
    const Av2hCoeffScanCursor last =
        av2h_coeff_scan_start(scan_index, block->width, block->height, vertical, column_scan);
    Av2hCoeffScanCursor scan = last;
    {
        uint16_t position = av2h_coeff_scan_cursor_position(scan, block->width);
        uint8_t low = scan_is_low(scan, vertical, column_scan);
        uint8_t level;
        context = av2h_coeff_eob_context(scan_index, block->coefficient_count);
        block->diagnostic_position = position;
        block->diagnostic_context = context;
        block->diagnostic_kind = 7U;
        if (!q_eob_context_supported(cdfs, tx_context, context)) {
            return AV2H_UNSUPPORTED;
        }
        if (low) {
            if (cdfs->q_context == 0U) {
                cdf = q0_eob_cdf(cdfs, tx_context, context, 1U);
            } else {
                cdf = cdfs->full_eob_base_lf[tx_context][context];
            }
            symbol = av2h_range_read_adaptive(decoder, cdf, 5U);
            level = (uint8_t)(symbol + 1U);
            block->diagnostic_kind = 8U;
            if (av2h_range_status(decoder) != AV2H_OK) {
                return av2h_range_status(decoder);
            }
            if (level > 4U) {
                context = av2h_coeff_br_context(block, position, vertical, low, column_scan);
                block->diagnostic_context = context;
                block->diagnostic_kind = 9U;
                if (!q_br_context_supported(cdfs, context, low)) {
                    return AV2H_UNSUPPORTED;
                }
                cdf = cdfs->full_br_lf[context];
                if (cdf == NULL)
                    return AV2H_UNSUPPORTED;
                symbol = av2h_range_read_adaptive(decoder, cdf, 4U);
                if (av2h_range_status(decoder) != AV2H_OK) {
                    return av2h_range_status(decoder);
                }
                level = (uint8_t)(level + symbol);
                block->diagnostic_kind = 10U;
            }
        } else {
            if (cdfs->q_context == 0U) {
                cdf = q0_eob_cdf(cdfs, tx_context, context, 0U);
            } else {
                cdf = cdfs->full_eob_base[tx_context][context];
            }
            if (cdf == NULL)
                return AV2H_UNSUPPORTED;
#if defined(AV2HEIF_ENABLE_DIAGNOSTICS)
            if (decoder->diagnostics != NULL && av2h_range_tell(decoder) == 745163U &&
                scan_index == 335U) {
                size_t diagnostic_index;
                for (diagnostic_index = 0U; diagnostic_index < 4U; ++diagnostic_index) {
                    decoder->diagnostics->coefficient_level_cdf[diagnostic_index] =
                        cdf[diagnostic_index];
                }
                decoder->diagnostics->coefficient_level_range[0] = decoder->range;
                decoder->diagnostics->coefficient_level_range[1] = decoder->value;
                decoder->diagnostics->coefficient_level_range[2] = decoder->bit_position;
                decoder->diagnostics->coefficient_level_range[3] =
                    (uint64_t)decoder->available_bits;
            }
#endif
            symbol = av2h_range_read_adaptive(decoder, cdf, 3U);
            level = (uint8_t)(symbol + 1U);
            if (level > 2U) {
                if (!q_br_context_supported(cdfs, 0U, low)) {
                    return AV2H_UNSUPPORTED;
                }
                cdf = cdfs->full_br[0U];
                if (cdf == NULL)
                    return AV2H_UNSUPPORTED;
                symbol = av2h_range_read_adaptive(decoder, cdf, 4U);
                if (av2h_range_status(decoder) != AV2H_OK) {
                    return av2h_range_status(decoder);
                }
                level = (uint8_t)(level + symbol);
            }
        }
        if (av2h_range_status(decoder) != AV2H_OK) {
            return av2h_range_status(decoder);
        }
        block->base_levels[position] = level;
        if (tcq_mode)
            tcq_state = av2h_tcq_next_state(tcq_state, level);
    }
    while (scan_index != (parity_hiding ? 1U : 0U)) {
        uint16_t position;
        uint8_t low;
        uint8_t level = 0U;
        --scan_index;
        av2h_coeff_scan_prev(&scan, block->width, block->height, vertical, column_scan);
        position = av2h_coeff_scan_cursor_position(scan, block->width);
        low = scan_is_low(scan, vertical, column_scan);
        status =
            read_base_level(decoder, cdfs, block, tx_context, position, vertical, low, column_scan,
                            tcq_mode ? av2h_tcq_quantizer(tcq_state) : 0U, &level);
        if (status != AV2H_OK)
            return status;
        block->base_levels[position] = level;
        if (tcq_mode)
            tcq_state = av2h_tcq_next_state(tcq_state, level);
    }
    if (parity_hiding) {
        const uint16_t hidden_position = 0U;
        unsigned int nonzero_count = 0U;
        unsigned int level_sum = 0U;
        for (scan_index = (uint16_t)(prefix->eob - 1U), scan = last; scan_index != 0U; --scan_index,
            av2h_coeff_scan_prev(&scan, block->width, block->height, vertical, column_scan)) {
            uint16_t position = av2h_coeff_scan_cursor_position(scan, block->width);
            uint8_t level = block->base_levels[position];
            if (level != 0U) {
                ++nonzero_count;
                level_sum += av2h_coeff_minimum(level, 6U);
            }
        }
        if (nonzero_count >= 4U) {
            uint8_t base_context =
                av2h_coeff_base_context(block, hidden_position, vertical, column_scan);
            uint32_t hidden_symbol;
            if (base_context >= 15U)
                base_context = (uint8_t)(base_context - 15U);
            if (base_context >= 5U)
                return AV2H_INVALID_DATA;
            hidden_symbol = av2h_range_read_adaptive(decoder, cdfs->parity_base[base_context], 4U);
            if (av2h_range_status(decoder) != AV2H_OK) {
                return av2h_range_status(decoder);
            }
            block->base_levels[hidden_position] =
                (uint8_t)((hidden_symbol << 1U) + (level_sum & 1U));
            parity_hidden = 1U;
        } else {
            uint8_t level = 0U;
            status = read_base_level(decoder, cdfs, block, tx_context, hidden_position, vertical,
                                     1U, column_scan, 0U, &level);
            if (status != AV2H_OK)
                return status;
            block->base_levels[hidden_position] = level;
        }
    }
    block->after_levels_bits = av2h_range_tell(decoder);
    block->after_levels_range = decoder->range;
    block->after_levels_value = decoder->value;
    for (scan_index = prefix->eob, scan = last; scan_index != 0U;
         av2h_coeff_scan_prev(&scan, block->width, block->height, vertical, column_scan)) {
        uint16_t position;
        uint8_t level;
        uint8_t low;
        uint8_t sign;
        uint32_t final_level;
        uint32_t dequant_level;
        uint32_t dequant;
        uint8_t dequant_shift = geometry.dequant_shift;
        uint8_t tcq_quantizer = tcq_mode ? av2h_tcq_quantizer(dequant_state) : 0U;
        --scan_index;
        position = av2h_coeff_scan_cursor_position(scan, block->width);
        level = block->base_levels[position];
        if (level == 0U) {
            if (tcq_mode) {
                dequant_state = av2h_tcq_next_state(dequant_state, 0U);
            }
            continue;
        }
        uint8_t adaptive_sign = (uint8_t)(scan_index == 0U || (vertical && scan.row == 0U) ||
                                          (column_scan && scan.column == 0U));
        uint8_t sign_context = scan_index == 0U ? dc_sign_context : 0U;
        block->diagnostic_position = position;
        block->diagnostic_context = sign_context;
        block->diagnostic_kind = adaptive_sign ? 4U : 5U;
        if (adaptive_sign) {
            sign = (uint8_t)av2h_range_read_adaptive(decoder,
                                                     parity_hidden != 0U
                                                         ? cdfs->parity_dc_sign[sign_context]
                                                         : cdfs->dc_sign[sign_context],
                                                     2U);
        } else {
            sign = (uint8_t)av2h_range_read_bypass(decoder, 1U);
        }
        if (av2h_range_status(decoder) != AV2H_OK) {
            return av2h_range_status(decoder);
        }
        final_level = level;
        low = scan_is_low(scan, vertical, column_scan);
        if (parity_hidden != 0U && scan_index == 0U && final_level >= 6U) {
            uint32_t high;
            status = read_high_range(decoder, high_average >> 1U, &high);
            if (status != AV2H_OK || high > (32767U - final_level) / 2U) {
                return status != AV2H_OK ? status : AV2H_INVALID_DATA;
            }
            high <<= 1U;
            final_level += high;
            high_average = (high_average + high) >> 1U;
        } else if (final_level >= (low ? (tcq_mode ? 7U : 8U) : (tcq_mode ? 5U : 6U))) {
            uint32_t high;
            uint32_t high_multiplier = tcq_mode ? 2U : 1U;
            block->diagnostic_context = (uint8_t)high_average;
            block->diagnostic_kind = 6U;
            status = read_high_range(decoder, high_average, &high);
            if (status != AV2H_OK)
                return status;
            if (high > (32767U - final_level) / high_multiplier) {
                return AV2H_INVALID_DATA;
            }
            final_level += high * high_multiplier;
            high_average = (high_average + high) >> 1U;
        }
        if (final_level > 32767U)
            return AV2H_INVALID_DATA;
        block->quantized[position] = sign ? -(int32_t)final_level : (int32_t)final_level;
        dequant = scan_index == 0U ? dequant_steps.dc : dequant_steps.ac;
        dequant_level = final_level;
        if (tcq_mode) {
            dequant_level = final_level << 1U;
            if (dequant_level >= tcq_quantizer) {
                dequant_level -= tcq_quantizer;
            } else {
                dequant_level = 0U;
            }
            ++dequant_shift;
        }
        status = av2h_coeff_qmatrix_dequant_step(
            sequence, frame, prefix->q_index != 0U ? prefix->q_index : frame->base_q_index,
            mode->segment_id, 0U, geometry.width, geometry.height, (uint8_t)transform->primary_type,
            position, dequant, &dequant);
        if (status != AV2H_OK)
            return status;
        block->dequantized[position] = av2h_coeff_dequantize_level_for_sequence(
            sequence, dequant_level, sign, dequant, dequant_shift);
        ++block->nonzero_count;
        cul_level += final_level;
        if (scan_index == 0U) {
            block->dc_value = block->quantized[position];
        }
        if (tcq_mode) {
            dequant_state = av2h_tcq_next_state(dequant_state, final_level);
        }
    }
    block->cul_level = av2h_coeff_finalize_cul_level(cul_level, block->dc_value);
    block->after_coefficients_bits = av2h_range_tell(decoder);
    return AV2H_OK;
}

Av2hStatus av2h_coeff_block_read_with_state(Av2hRangeDecoder *decoder, Av2hCoeffLevelCdfs *cdfs,
                                            const Av2hSequenceState *sequence,
                                            const Av2hFrameState *frame,
                                            const Av2hPartitionNode *leaf, const Av2hLeafMode *mode,
                                            const Av2hCoeffPrefix *prefix,
                                            const Av2hTransformType *transform,
                                            Av2hCoeffContextState *state, Av2hCoeffBlock *block) {
    uint8_t txb_skip_context;
    uint8_t dc_sign_context;
    block->diagnostic_position = leaf != NULL ? (uint16_t)leaf->block_size : 0U;
    block->diagnostic_context = 0U;
    block->diagnostic_kind = 11U;
    Av2hStatus status = av2h_coeff_contexts_from_state(
        state, 0U, leaf, mode != NULL ? mode->fsc_mode : 0U, &txb_skip_context, &dc_sign_context);
    if (status != AV2H_OK)
        return status;
    block->diagnostic_context = dc_sign_context;
    block->diagnostic_kind = 12U;
    status = av2h_coeff_block_read(decoder, cdfs, sequence, frame, mode, prefix, transform,
                                   dc_sign_context, block);
    if (status != AV2H_OK)
        return status;
    return av2h_coeff_context_state_update(state, 0U, leaf, block->cul_level);
}

static Av2hStatus read_chroma_block(Av2hRangeDecoder *decoder, Av2hCoeffLevelCdfs *cdfs,
                                    const Av2hSequenceState *sequence, const Av2hFrameState *frame,
                                    uint8_t segment_id, uint8_t plane,
                                    const Av2hCoeffPrefix *prefix, uint8_t primary_type,
                                    Av2hCoeffBlock *block) {
    Av2hCoeffTxGeometry geometry;
    uint16_t scan_index;
    uint32_t high_average = 0U;
    uint32_t cul_level = 0U;
    uint32_t dc_step;
    uint32_t ac_step;
    Av2hCoeffDequantSteps dequant_steps;
    Av2hStatus status;
    block->diagnostic_kind = 100U;
    if (cdfs->q_context != av2h_coeff_q_context(frame->base_q_index)) {
        block->diagnostic_kind = 101U;
        return AV2H_UNSUPPORTED;
    }
    status = av2h_coeff_tx_geometry(prefix->tx_size, &geometry);
    if (status != AV2H_OK) {
        block->diagnostic_kind = 103U;
        return status;
    }
    if (geometry.coefficient_count > AV2H_COEFF_CAPACITY) {
        block->diagnostic_kind = 104U;
        return AV2H_OVERFLOW;
    }
    block->width = geometry.width;
    block->height = geometry.height;
    block->coefficient_count = (uint16_t)geometry.coefficient_count;
    for (scan_index = 0U; scan_index < AV2H_COEFF_CAPACITY; ++scan_index) {
        block->base_levels[scan_index] = 0U;
        block->quantized[scan_index] = 0;
        block->dequantized[scan_index] = 0;
    }
    block->nonzero_count = 0U;
    block->cul_level = 0U;
    block->dc_value = 0;
    block->diagnostic_position = 0U;
    block->diagnostic_context = 0U;
    block->diagnostic_kind = 0U;
    block->before_levels_bits = av2h_range_tell(decoder);
    block->after_levels_bits = block->before_levels_bits;
    block->after_levels_range = decoder->range;
    block->after_levels_value = decoder->value;
    block->after_coefficients_bits = block->before_levels_bits;
    if (prefix->all_zero && prefix->eob == 0U)
        return AV2H_OK;
    if (prefix->all_zero || prefix->eob == 0U || prefix->eob > geometry.coefficient_count) {
        block->diagnostic_kind = 105U;
        return AV2H_UNSUPPORTED;
    }
    const Av2hCoeffScanCursor last =
        av2h_coeff_scan_start((uint16_t)(prefix->eob - 1U), block->width, block->height, 0U, 0U);
    Av2hCoeffScanCursor scan = last;
    {
        uint16_t position = av2h_coeff_scan_cursor_position(scan, block->width);
        uint8_t context =
            av2h_coeff_eob_context((uint16_t)(prefix->eob - 1U), block->coefficient_count);
        uint8_t low = (uint8_t)(position == 0U);
        uint16_t *cdf;
        cdf = low ? cdfs->full_uv_eob_base_lf[context] : cdfs->full_uv_eob_base[context];
        uint32_t symbol = av2h_range_read_adaptive(decoder, cdf, low ? 5U : 3U);
        if (av2h_range_status(decoder) != AV2H_OK) {
            return av2h_range_status(decoder);
        }
        block->base_levels[position] = (uint8_t)(symbol + 1U);
        if (!low && symbol + 1U > 2U) {
            symbol = av2h_range_read_adaptive(decoder, cdfs->full_uv_br[0U], 4U);
            if (av2h_range_status(decoder) != AV2H_OK) {
                return av2h_range_status(decoder);
            }
            block->base_levels[position] = (uint8_t)(block->base_levels[position] + symbol);
        }
    }
    for (scan_index = (uint16_t)(prefix->eob - 1U); scan_index != 0U;) {
        uint16_t position;
        uint8_t low;
        uint8_t context;
        uint16_t *cdf;
        uint32_t symbol;
        --scan_index;
        av2h_coeff_scan_prev(&scan, block->width, block->height, 0U, 0U);
        position = av2h_coeff_scan_cursor_position(scan, block->width);
        low = (uint8_t)(position == 0U);
        context = av2h_coeff_uv_level_context(block, position, plane, low);
        if (context >= 12U)
            return AV2H_UNSUPPORTED;
        cdf = low ? cdfs->full_uv_base_lf[context] : cdfs->full_uv_base[context];
        symbol = av2h_range_read_adaptive(decoder, cdf, low ? 6U : 4U);
        if (av2h_range_status(decoder) != AV2H_OK) {
            return av2h_range_status(decoder);
        }
        block->base_levels[position] = (uint8_t)symbol;
        if (!low && symbol > 2U) {
            uint8_t br_context = av2h_coeff_uv_level_context(block, position, 1U, 1U);
            if (br_context >= 4U)
                return AV2H_UNSUPPORTED;
            symbol = av2h_range_read_adaptive(decoder, cdfs->full_uv_br[br_context], 4U);
            if (av2h_range_status(decoder) != AV2H_OK) {
                return av2h_range_status(decoder);
            }
            block->base_levels[position] = (uint8_t)(block->base_levels[position] + symbol);
        }
    }
    block->after_levels_bits = av2h_range_tell(decoder);
    block->after_levels_range = decoder->range;
    block->after_levels_value = decoder->value;
    status = av2h_coeff_dequant_steps(sequence, frame,
                                      prefix->q_index != 0U ? prefix->q_index : frame->base_q_index,
                                      plane, &dequant_steps);
    if (status != AV2H_OK)
        return status;
    dc_step = dequant_steps.dc;
    ac_step = dequant_steps.ac;
    for (scan_index = prefix->eob, scan = last; scan_index != 0U;
         av2h_coeff_scan_prev(&scan, block->width, block->height, 0U, 0U)) {
        uint16_t position;
        uint32_t final_level;
        uint8_t sign;
        uint32_t step;
        --scan_index;
        position = av2h_coeff_scan_cursor_position(scan, block->width);
        final_level = block->base_levels[position];
        if (final_level == 0U)
            continue;
        sign = (uint8_t)av2h_range_read_bypass(decoder, 1U);
        if (av2h_range_status(decoder) != AV2H_OK) {
            return av2h_range_status(decoder);
        }
        if (final_level >= (position == 0U ? 5U : 6U)) {
            uint32_t high;
            status = read_high_range(decoder, high_average, &high);
            if (status != AV2H_OK)
                return status;
            final_level += high;
            high_average = (high_average + high) >> 1U;
        }
        if (final_level > 32767U)
            return AV2H_INVALID_DATA;
        block->quantized[position] = sign ? -(int32_t)final_level : (int32_t)final_level;
        step = position == 0U ? dc_step : ac_step;
        status = av2h_coeff_qmatrix_dequant_step(
            sequence, frame, prefix->q_index != 0U ? prefix->q_index : frame->base_q_index,
            segment_id, plane, geometry.width, geometry.height, primary_type, position, step,
            &step);
        if (status != AV2H_OK)
            return status;
        block->dequantized[position] = av2h_coeff_dequantize_level_for_sequence(
            sequence, final_level, sign, step, geometry.dequant_shift);
        ++block->nonzero_count;
        cul_level += final_level;
        if (position == 0U)
            block->dc_value = block->quantized[position];
    }
    block->cul_level = av2h_coeff_finalize_cul_level(cul_level, block->dc_value);
    block->after_coefficients_bits = av2h_range_tell(decoder);
    return AV2H_OK;
}

Av2hStatus av2h_chroma_coeff_block_read(Av2hRangeDecoder *decoder, Av2hCoeffLevelCdfs *cdfs,
                                        const Av2hSequenceState *sequence,
                                        const Av2hFrameState *frame, uint8_t segment_id,
                                        uint8_t plane, const Av2hCoeffPrefix *prefix,
                                        Av2hCoeffBlock *block) {
    uint16_t scan_index;
    Av2hCoeffTxGeometry geometry;
    Av2hStatus status;
    if (decoder == NULL || cdfs == NULL || sequence == NULL || frame == NULL || prefix == NULL ||
        block == NULL) {
        return AV2H_INVALID_ARGUMENT;
    }
    if (plane != 1U && plane != 2U) {
        return AV2H_UNSUPPORTED;
    }
    status = av2h_coeff_tx_geometry(prefix->tx_size, &geometry);
    if (status != AV2H_OK)
        return status;
    if (geometry.coefficient_count > AV2H_COEFF_CAPACITY) {
        return AV2H_OVERFLOW;
    }
    if (prefix->all_zero && prefix->eob == 0U) {
        block->width = geometry.width;
        block->height = geometry.height;
        block->coefficient_count = (uint16_t)geometry.coefficient_count;
        for (scan_index = 0U; scan_index < AV2H_COEFF_CAPACITY; ++scan_index) {
            block->base_levels[scan_index] = 0U;
            block->quantized[scan_index] = 0;
            block->dequantized[scan_index] = 0;
        }
        block->nonzero_count = 0U;
        block->cul_level = 0U;
        block->dc_value = 0;
        block->diagnostic_position = 0U;
        block->diagnostic_context = 0U;
        block->diagnostic_kind = 0U;
        block->before_levels_bits = av2h_range_tell(decoder);
        block->after_levels_bits = block->before_levels_bits;
        block->after_levels_range = decoder->range;
        block->after_levels_value = decoder->value;
        block->after_coefficients_bits = block->before_levels_bits;
        return AV2H_OK;
    }
    return read_chroma_block(decoder, cdfs, sequence, frame, segment_id, plane, prefix,
                             AV2H_TX_DCT_DCT, block);
}

Av2hStatus av2h_chroma_coeff_block_read_with_state(
    Av2hRangeDecoder *decoder, Av2hCoeffLevelCdfs *cdfs, const Av2hSequenceState *sequence,
    const Av2hFrameState *frame, const Av2hPartitionNode *leaf, uint8_t segment_id, uint8_t plane,
    const Av2hCoeffPrefix *prefix, const Av2hTransformType *transform, Av2hCoeffContextState *state,
    Av2hCoeffBlock *block) {
    Av2hStatus status;
    if (decoder == NULL || cdfs == NULL || sequence == NULL || frame == NULL || leaf == NULL ||
        prefix == NULL || transform == NULL || state == NULL || block == NULL ||
        (plane != 1U && plane != 2U)) {
        return AV2H_INVALID_ARGUMENT;
    }
    status = read_chroma_block(decoder, cdfs, sequence, frame, segment_id, plane, prefix,
                               (uint8_t)transform->primary_type, block);
    if (status != AV2H_OK)
        return status;
    return av2h_coeff_context_state_update(state, plane, leaf, block->cul_level);
}
