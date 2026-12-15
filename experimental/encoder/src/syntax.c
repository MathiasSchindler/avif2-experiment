#include "encoder/cdf.h"
#include "encoder/directional.h"
#include "encoder/m3.h"
#include "encoder/range.h"
#include "encoder/syntax.h"
#include "encoder/writer.h"

static EncStatus write_m3_mode(
    EncRangeWriter *writer, EncSyntaxCdfs *cdfs,
    size_t block_size_group);

static int m3_directional_mode(uint8_t mode) {
    return enc_directional_joint_is_directional(mode);
}

static size_t m3_luma_mode_index(
    uint8_t joint_mode, size_t block_width, size_t block_height,
    uint8_t left_joint_mode, uint8_t above_joint_mode) {
    static const uint8_t defaults[56U] = {
        22U, 50U, 8U, 15U, 29U, 36U, 43U, 57U,
        20U, 24U, 48U, 52U, 6U, 10U, 13U, 17U,
        27U, 31U, 34U, 38U, 41U, 45U, 55U, 59U,
        21U, 23U, 49U, 51U, 7U, 9U, 14U, 16U,
        28U, 30U, 35U, 37U, 42U, 44U, 56U, 58U,
        19U, 25U, 47U, 53U, 5U, 11U, 12U, 18U,
        26U, 32U, 33U, 39U, 40U, 46U, 54U, 60U
    };
    uint8_t ordered[61U];
    uint8_t selected[61U] = {0U};
    uint8_t neighbor[2U] = {left_joint_mode, above_joint_mode};
    size_t directional_count = 0U;
    size_t count = 5U;
    size_t index;
    if (joint_mode < 5U) return joint_mode;
    if (joint_mode > 60U) return 61U;
    for (index = 0U; index < 5U; ++index) {
        ordered[index] = (uint8_t)index;
        selected[index] = 1U;
    }
    for (index = 0U; index < 2U; ++index) {
        uint8_t candidate = neighbor[index];
        if (m3_directional_mode(candidate) && !selected[candidate]) {
            ordered[count++] = candidate;
            selected[candidate] = 1U;
            ++directional_count;
        }
    }
    if (block_width * block_height > 64U) {
        size_t offset;
        for (offset = 0U; offset < 4U; ++offset) {
            size_t neighbor_index;
            for (neighbor_index = 0U;
                 neighbor_index < directional_count; ++neighbor_index) {
                uint8_t center = ordered[5U + neighbor_index];
                uint8_t before = (uint8_t)(
                    5U + ((size_t)center - 5U + 55U - offset) % 56U);
                uint8_t after = (uint8_t)(
                    5U + ((size_t)center - 5U + 1U + offset) % 56U);
                if (!selected[before]) {
                    ordered[count++] = before;
                    selected[before] = 1U;
                }
                if (!selected[after]) {
                    ordered[count++] = after;
                    selected[after] = 1U;
                }
            }
        }
    }
    for (index = 0U; index < 56U; ++index) {
        uint8_t candidate = defaults[index];
        if (!selected[candidate]) {
            ordered[count++] = candidate;
            selected[candidate] = 1U;
        }
    }
    for (index = 5U; index < count; ++index) {
        if (ordered[index] == joint_mode) return index;
    }
    return 61U;
}

typedef struct {
    unsigned int line, context;
    unsigned int blend, blend_context;
    unsigned int fsc, fsc_context;
} EncMrl;

static EncStatus write_m3_intra_mode(
    EncRangeWriter *writer, EncSyntaxCdfs *cdfs,
    size_t block_width, size_t block_height, size_t block_size_group,
    uint8_t mode, uint8_t left_mode, uint8_t above_mode,
    EncMrl mrl) {
    size_t context = (size_t)m3_directional_mode(left_mode) +
        (size_t)m3_directional_mode(above_mode);
    size_t mode_index = m3_luma_mode_index(
        mode, block_width, block_height, left_mode, above_mode);
    uint32_t mode_set;
    if (mode > 60U || mode_index > 60U) return ENC_INVALID_ARGUMENT;
    mode_set = mode_index <= 12U ? 0U :
        1U + (uint32_t)(mode_index - 13U) / 16U;
    if (enc_range_writer_symbol(
            writer, mode_set, enc_syntax_y_mode_set_cdf(cdfs),
            4U, 1) != ENC_OK ||
        (mode_set == 0U && enc_range_writer_symbol(
            writer, mode_index < 7U ? (uint32_t)mode_index : 7U,
            enc_syntax_y_mode_index_cdf(cdfs, context), 8U, 1) != ENC_OK) ||
        (mode_set == 0U && mode_index >= 7U &&
         enc_range_writer_symbol(
            writer, (uint32_t)(mode_index - 7U),
            enc_syntax_y_mode_offset_cdf(cdfs, context), 6U, 1) != ENC_OK) ||
        (mode_set != 0U && enc_range_writer_literal(
            writer, (uint32_t)(mode_index - 13U) & 15U, 4U) != ENC_OK) ||
        enc_range_writer_symbol(
            writer, mrl.fsc,
            enc_syntax_fsc_mode_cdf(cdfs, mrl.fsc_context, block_size_group),
            2U, 1) != ENC_OK ||
        (m3_directional_mode(mode) && enc_range_writer_symbol(
            writer, mrl.line, enc_syntax_mrl_index_cdf(cdfs, mrl.context),
            4U, 1) != ENC_OK) ||
        (mrl.line && enc_range_writer_symbol(
            writer, mrl.blend, cdfs->mrl_sec_index[mrl.blend_context], 2U, 1) != ENC_OK)) {
        return enc_range_writer_status(writer);
    }
    return ENC_OK;
}

static EncStatus range_syntax_fail(
    EncRangeWriter *writer, EncStatus status) {
    if (writer == 0) {
        return ENC_INVALID_ARGUMENT;
    }
    if (writer->status == ENC_OK) {
        writer->status = status;
    }
    return writer->status;
}

EncStatus enc_range_writer_signed_literal(
    EncRangeWriter *writer, int32_t value, unsigned int magnitude_bits) {
    int64_t minimum;
    int64_t maximum;
    unsigned int total_bits;
    uint32_t encoded;
    if (writer == 0) {
        return ENC_INVALID_ARGUMENT;
    }
    if (magnitude_bits > 31U) {
        return range_syntax_fail(writer, ENC_INVALID_ARGUMENT);
    }
    total_bits = magnitude_bits + 1U;
    minimum = -(INT64_C(1) << magnitude_bits);
    maximum = (INT64_C(1) << magnitude_bits) - 1;
    if ((int64_t)value < minimum || (int64_t)value > maximum) {
        return range_syntax_fail(writer, ENC_INVALID_ARGUMENT);
    }
    encoded = (uint32_t)value;
    if (total_bits < 32U) {
        encoded &= (UINT32_C(1) << total_bits) - 1U;
    }
    return enc_range_writer_literal(writer, encoded, total_bits);
}

EncStatus enc_range_writer_ns(
    EncRangeWriter *writer, uint32_t value, uint32_t symbol_count) {
    unsigned int width = 0U;
    uint32_t cutoff;
    uint32_t probe;
    if (writer == 0) {
        return ENC_INVALID_ARGUMENT;
    }
    if (symbol_count == 0U || value >= symbol_count) {
        return range_syntax_fail(writer, ENC_INVALID_ARGUMENT);
    }
    if (symbol_count == 1U) {
        return enc_range_writer_status(writer);
    }
    probe = symbol_count - 1U;
    while (probe != 0U) {
        ++width;
        probe >>= 1U;
    }
    cutoff = (uint32_t)((UINT64_C(1) << width) - symbol_count);
    if (value < cutoff) {
        return enc_range_writer_literal(writer, value, width - 1U);
    }
    value += cutoff;
    if (enc_range_writer_literal(writer, value >> 1U, width - 1U) !=
        ENC_OK) {
        return enc_range_writer_status(writer);
    }
    return enc_range_writer_bypass(writer, value & 1U);
}

static unsigned int floor_log2_u32(uint32_t value) {
    unsigned int result = 0U;
    while (value > 1U) {
        value >>= 1U;
        ++result;
    }
    return result;
}

EncStatus enc_range_writer_coeff_remainder(
    EncRangeWriter *writer, uint32_t value, uint32_t predicted_level) {
    unsigned int m;
    unsigned int k;
    unsigned int cmax;
    unsigned int quotient;
    unsigned int length;
    unsigned int index;
    uint64_t xbase;
    if (writer == 0) {
        return ENC_INVALID_ARGUMENT;
    }
    m = floor_log2_u32(predicted_level);
    if (m < 1U) m = 1U;
    if (m > 6U) m = 6U;
    k = m + 1U;
    cmax = m + 4U < 6U ? m + 4U : 6U;
    quotient = value >> m;
    if (quotient < cmax) {
        if (writer->tell_only) return enc_range_writer_literal(writer, 0U, quotient + 1U + m);
        for (index = 0U; index < quotient; ++index) {
            if (enc_range_writer_bypass(writer, 0U) != ENC_OK) {
                return enc_range_writer_status(writer);
            }
        }
        if (enc_range_writer_bypass(writer, 1U) != ENC_OK) {
            return enc_range_writer_status(writer);
        }
        return enc_range_writer_literal(
            writer, value & ((UINT32_C(1) << m) - 1U), m);
    }
    for (index = 0U; index < cmax; ++index) {
        if (enc_range_writer_bypass(writer, 0U) != ENC_OK) {
            return enc_range_writer_status(writer);
        }
    }
    length = k;
    for (;;) {
        uint64_t next_base =
            ((uint64_t)cmax << m) +
            (UINT64_C(1) << (length + 1U)) -
            (UINT64_C(1) << k);
        if ((uint64_t)value < next_base) {
            break;
        }
        ++length;
    }
    for (index = k; index < length; ++index) {
        if (enc_range_writer_bypass(writer, 0U) != ENC_OK) {
            return enc_range_writer_status(writer);
        }
    }
    if (enc_range_writer_bypass(writer, 1U) != ENC_OK) {
        return enc_range_writer_status(writer);
    }
    xbase = ((uint64_t)cmax << m) +
            (UINT64_C(1) << length) -
            (UINT64_C(1) << k);
    return enc_range_writer_literal(
        writer, (uint32_t)((uint64_t)value - xbase), length);
}

EncStatus enc_range_writer_coeff_value(
    EncRangeWriter *writer, uint32_t magnitude, int is_eob,
    uint32_t base_levels, uint32_t base_range, uint32_t predicted_level,
    uint16_t *base_cdf, uint16_t *br_cdf, int update_cdf,
    EncCoeffValueCoding *coding) {
    uint32_t offset = is_eob != 0 ? 1U : 0U;
    uint32_t base_symbol_max;
    uint32_t base_symbol;
    uint32_t level;
    uint32_t br_symbol = 0U;
    uint32_t max_level;
    EncStatus status;
    if (writer == 0) {
        return ENC_INVALID_ARGUMENT;
    }
    if (base_levels == 0U || base_levels > 14U ||
        base_range == 0U || base_range > 15U ||
        base_cdf == 0 || br_cdf == 0 || magnitude < offset) {
        return range_syntax_fail(writer, ENC_INVALID_ARGUMENT);
    }
    base_symbol_max = base_levels + 1U - offset;
    base_symbol = magnitude - offset;
    if (base_symbol > base_symbol_max) {
        base_symbol = base_symbol_max;
    }
    status = enc_range_writer_symbol(
        writer, base_symbol, base_cdf, base_symbol_max + 1U, update_cdf);
    if (status != ENC_OK) {
        return status;
    }
    level = base_symbol + offset;
    if (level > base_levels) {
        br_symbol = magnitude - level;
        if (br_symbol > base_range) {
            br_symbol = base_range;
        }
        status = enc_range_writer_symbol(
            writer, br_symbol, br_cdf, base_range + 1U, update_cdf);
        if (status != ENC_OK) {
            return status;
        }
        level += br_symbol;
    }
    max_level = base_levels + base_range + 1U;
    if (level >= max_level) {
        status = enc_range_writer_coeff_remainder(
            writer, magnitude - level, predicted_level);
        if (status != ENC_OK) {
            return status;
        }
    }
    if (coding != 0) {
        coding->base_symbol = base_symbol;
        coding->br_symbol = br_symbol;
        coding->coded_level = level;
        coding->remainder = magnitude - level;
    }
    return ENC_OK;
}

static EncStatus finish_bits(EncBitWriter *writer, size_t *size) {
    EncStatus status;
    if (size == 0) {
        return ENC_INVALID_ARGUMENT;
    }
    status = enc_bit_writer_align_zero(writer);
    if (status == ENC_OK) {
        *size = enc_bit_writer_bytes_used(writer);
    }
    return status;
}

static unsigned int dimension_bits(size_t value) {
    unsigned int bits = 0U;
    size_t maximum = value - 1U;
    do {
        ++bits;
        maximum >>= 1U;
    } while (maximum != 0U);
    return bits;
}

static EncStatus write_sequence_header(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height, unsigned int enable_ibp,
    unsigned int enable_intra_ist, unsigned int chroma_format_idc,
    unsigned int enable_ext_partitions, int chroma_dct_only,
    const EncQuantizerDeltaConfig *qdelta, const EncFilterParams *filters) {
    EncBitWriter writer;
    unsigned int width_bits;
    unsigned int height_bits;
    unsigned int level_index;
    uint8_t flags[] = {
        0U, 0U, 0U, 1U, 1U, 0U, 0U, 0U, 0U, 1U, 1U, 1U, 1U, 1U,
        1U, 0U, 0U
    };
    uint8_t transform_filter_flags[] = {
        0U, 1U, 1U, 1U, 1U, 0U, 0U, 0U, 1U, 0U, 0U, 0U, 0U, 0U
    };
    size_t index;
    if (size == 0 || (data == 0 && capacity != 0U) ||
        width == 0U || height == 0U || width > 16384U || height > 16384U ||
        chroma_format_idc > 2U) {
        return ENC_INVALID_ARGUMENT;
    }
    if (qdelta != 0 &&
        (chroma_format_idc == 1U ||
         qdelta->separate_uv_delta_q < 0 ||
         qdelta->separate_uv_delta_q > 1 ||
         qdelta->equal_ac_dc_q < 0 || qdelta->equal_ac_dc_q > 1 ||
         qdelta->base_y_dc_delta_q < -23 ||
         qdelta->base_y_dc_delta_q > 8 ||
         qdelta->base_uv_dc_delta_q < -23 ||
         qdelta->base_uv_dc_delta_q > 8 ||
         qdelta->base_uv_ac_delta_q < -23 ||
         qdelta->base_uv_ac_delta_q > 8 ||
         qdelta->y_dc_delta_q_enabled < 0 ||
         qdelta->y_dc_delta_q_enabled > 1 ||
         qdelta->uv_dc_delta_q_enabled < 0 ||
         qdelta->uv_dc_delta_q_enabled > 1 ||
         qdelta->uv_ac_delta_q_enabled < 0 ||
         qdelta->uv_ac_delta_q_enabled > 1 ||
         (qdelta->equal_ac_dc_q &&
          (qdelta->base_y_dc_delta_q != 0 ||
           qdelta->y_dc_delta_q_enabled ||
           qdelta->base_uv_dc_delta_q != qdelta->base_uv_ac_delta_q ||
           qdelta->uv_dc_delta_q_enabled)))) {
        return ENC_INVALID_ARGUMENT;
    }
    width_bits = dimension_bits(width);
    height_bits = dimension_bits(height);
    level_index =
        width > ENC_M3_FROZEN_PRODUCTION_MAX_DIMENSION ||
        height > ENC_M3_FROZEN_PRODUCTION_MAX_DIMENSION
            ? 4U
            : width * height > 552960U ? 1U : 0U;
    if (width_bits == 0U || width_bits > 16U ||
        height_bits == 0U || height_bits > 16U) {
        return ENC_INVALID_ARGUMENT;
    }
    *size = 0U;
    flags[13U] = enable_ibp != 0U ? 1U : 0U;
    flags[3U] = enable_ext_partitions != 0U ? 1U : 0U;
    transform_filter_flags[3U] =
        enable_intra_ist != 0U ? 1U : 0U;
    transform_filter_flags[10U] = filters && filters->cdef;
    transform_filter_flags[12U] = filters && filters->restoration;
    enc_bit_writer_init(&writer, data, capacity);
    if (enc_bit_writer_uvlc(&writer, 0U) != ENC_OK ||
        enc_bit_writer_write(
            &writer, chroma_format_idc == 2U ? 4U : 0U, 5U) != ENC_OK ||
        enc_bit_writer_write(&writer, 1U, 1U) != ENC_OK ||
        enc_bit_writer_write(&writer, level_index, 5U) != ENC_OK ||
        enc_bit_writer_uvlc(&writer, chroma_format_idc) != ENC_OK ||
        enc_bit_writer_uvlc(&writer, 1U) != ENC_OK ||
        enc_bit_writer_write(&writer, width_bits - 1U, 4U) != ENC_OK ||
        enc_bit_writer_write(&writer, height_bits - 1U, 4U) != ENC_OK ||
        enc_bit_writer_write(&writer, width - 1U, width_bits) != ENC_OK ||
        enc_bit_writer_write(&writer, height - 1U, height_bits) != ENC_OK) {
        return writer.status;
    }
    for (index = 0U; index < sizeof(flags); ++index) {
        if (index == 3U && chroma_format_idc != 1U &&
            enc_bit_writer_write(&writer, 1U, 1U) != ENC_OK) {
            return writer.status;
        }
        if (index == 4U && enable_ext_partitions == 0U) continue;
        if (enc_bit_writer_write(&writer, flags[index], 1U) != ENC_OK) {
            return writer.status;
        }
        if (index == 11U && chroma_format_idc != 1U &&
            enc_bit_writer_write(&writer, 0U, 2U) != ENC_OK) {
            return writer.status;
        }
    }
    if (enc_bit_writer_ns(&writer, 2U, 3U) != ENC_OK) return writer.status;
    for (index = 0U; index < sizeof(transform_filter_flags); ++index) {
        if (index == 5U && chroma_format_idc != 1U &&
            enc_bit_writer_write(&writer, chroma_dct_only, 1U) != ENC_OK) {
            return writer.status;
        }
        if (index == 6U && chroma_format_idc != 1U &&
            enc_bit_writer_write(&writer, 0U, 1U) != ENC_OK) {
            return writer.status;
        }
        if (index == 13U && filters && filters->restoration &&
            enc_bit_writer_write(&writer, 4U, 3U) != ENC_OK) {
            return writer.status;
        }
        if (index == 8U && chroma_format_idc != 1U &&
            enc_bit_writer_write(
                &writer,
                qdelta != 0 ? (uint32_t)qdelta->separate_uv_delta_q : 0U,
                1U) != ENC_OK) {
            return writer.status;
        }
        if (enc_bit_writer_write(
                &writer,
                index == 8U && qdelta != 0
                    ? (uint32_t)qdelta->equal_ac_dc_q
                    : transform_filter_flags[index],
                1U) != ENC_OK) {
            return writer.status;
        }
        if (index == 8U && chroma_format_idc != 1U &&
            qdelta != 0 && !qdelta->equal_ac_dc_q) {
            if (enc_bit_writer_write(
                    &writer,
                    (uint32_t)(qdelta->base_y_dc_delta_q + 23), 5U) != ENC_OK ||
                enc_bit_writer_write(
                    &writer, (uint32_t)qdelta->y_dc_delta_q_enabled,
                    1U) != ENC_OK ||
                enc_bit_writer_write(
                    &writer,
                    (uint32_t)(qdelta->base_uv_dc_delta_q + 23),
                    5U) != ENC_OK ||
                enc_bit_writer_write(
                    &writer, (uint32_t)qdelta->uv_dc_delta_q_enabled,
                    1U) != ENC_OK) {
                return writer.status;
            }
        }
        if (index == 8U && chroma_format_idc != 1U) {
            uint32_t base = qdelta != 0
                ? (uint32_t)(qdelta->base_uv_ac_delta_q + 23) : 23U;
            uint32_t enabled = qdelta != 0
                ? (uint32_t)qdelta->uv_ac_delta_q_enabled : 0U;
            if (enc_bit_writer_write(&writer, base, 5U) != ENC_OK ||
                enc_bit_writer_write(&writer, enabled, 1U) != ENC_OK) {
                return writer.status;
            }
        }
    }
    if (enc_bit_writer_write(&writer, 1U, 2U) != ENC_OK ||
        enc_bit_writer_write(&writer, 0U, 1U) != ENC_OK ||
        enc_bit_writer_write(&writer, 0U, 1U) != ENC_OK ||
        enc_bit_writer_write(&writer, 0U, 1U) != ENC_OK ||
        enc_bit_writer_write(&writer, 1U, 1U) != ENC_OK) {
        return writer.status;
    }
    return finish_bits(&writer, size);
}

EncStatus enc_m1_sequence_header(void *data, size_t capacity, size_t *size) {
    return write_sequence_header(
        data, capacity, size, 8U, 8U, 1U, 1U, 1U, 1U, 1, 0, 0);
}

EncStatus enc_m3_sequence_header(void *data, size_t capacity, size_t *size,
                                 size_t width, size_t height) {
    return write_sequence_header(
        data, capacity, size, width, height, 0U, 1U, 1U, 1U, 1, 0, 0);
}

EncStatus enc_m3_sequence_header_filtered(
    void *data, size_t capacity, size_t *size, size_t width, size_t height,
    EncFilterParams filter) {
    return write_sequence_header(
        data, capacity, size, width, height, 0U, 1U, 1U, 1U, 1, 0, &filter);
}

EncStatus enc_m3_sequence_header_for_format(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height, unsigned int chroma_format_idc) {
    if (chroma_format_idc != 0U && chroma_format_idc != 2U) {
        return ENC_INVALID_ARGUMENT;
    }
    return write_sequence_header(
        data, capacity, size, width, height, 0U, 1U,
        chroma_format_idc, 1U, 1, 0, 0);
}

EncStatus enc_m3_sequence_header_for_qdelta(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height, unsigned int chroma_format_idc,
    const EncQuantizerDeltaConfig *config) {
    if (config == 0 ||
        (chroma_format_idc != 0U && chroma_format_idc != 2U)) {
        return ENC_INVALID_ARGUMENT;
    }
    return write_sequence_header(
        data, capacity, size, width, height, 0U, 1U,
        chroma_format_idc, 1U, 1, config, 0);
}

EncStatus enc_sequence_header_uv_modes(
    void *data, size_t capacity, size_t *size, size_t width, size_t height,
    unsigned int format, const EncQuantizerDeltaConfig *config) {
    if (format != 0U && format != 2U) return ENC_INVALID_ARGUMENT;
    return write_sequence_header(
        data, capacity, size, width, height, 0U, 1U, format, 1U, 0, config, 0);
}

EncStatus enc_m4_sequence_header(void *data, size_t capacity, size_t *size) {
    return write_sequence_header(
        data, capacity, size, 8U, 8U, 0U, 0U, 1U, 1U, 1, 0, 0);
}

EncStatus enc_m1_frame_header(void *data, size_t capacity, size_t *size) {
    EncBitWriter writer;
    static const uint8_t prefix_flags[] = {1U, 0U, 0U, 0U, 1U};
    static const uint8_t suffix_flags[] = {0U, 0U, 1U};
    size_t index;
    if (size == 0 || (data == 0 && capacity != 0U)) {
        return ENC_INVALID_ARGUMENT;
    }
    *size = 0U;
    enc_bit_writer_init(&writer, data, capacity);
    if (enc_bit_writer_uvlc(&writer, 0U) != ENC_OK ||
        enc_bit_writer_uvlc(&writer, 0U) != ENC_OK) {
        return writer.status;
    }
    for (index = 0U; index < sizeof(prefix_flags); ++index) {
        if (enc_bit_writer_write(
                &writer, prefix_flags[index], 1U) != ENC_OK) {
            return writer.status;
        }
    }
    if (enc_bit_writer_write(&writer, 255U, 8U) != ENC_OK) {
        return writer.status;
    }
    for (index = 0U; index < sizeof(suffix_flags); ++index) {
        if (enc_bit_writer_write(
                &writer, suffix_flags[index], 1U) != ENC_OK) {
            return writer.status;
        }
    }
    if (enc_bit_writer_write(&writer, 2U, 2U) != ENC_OK ||
        enc_bit_writer_write(&writer, 1U, 1U) != ENC_OK ||
        enc_bit_writer_write(&writer, 1U, 1U) != ENC_OK ||
        enc_bit_writer_write(&writer, 0U, 1U) != ENC_OK ||
        enc_bit_writer_write(&writer, 0U, 1U) != ENC_OK ||
        enc_bit_writer_write(&writer, 0U, 1U) != ENC_OK ||
        enc_bit_writer_write(&writer, 0U, 2U) != ENC_OK) {
        return writer.status;
    }
    return finish_bits(&writer, size);
}

EncStatus enc_m1_tile(void *data, size_t capacity, size_t *size) {
    EncSyntaxCdfs cdfs;
    uint16_t *do_split;
    uint16_t *delta_q;
    uint16_t *mode_set;
    uint16_t *mode_index;
    uint16_t *fsc;
    uint16_t *txb_skip;
    EncRangeWriter writer;
    EncStatus status;
    if (size == 0 || (data == 0 && capacity != 0U)) {
        return ENC_INVALID_ARGUMENT;
    }

    *size = 0U;
    status = enc_syntax_cdfs_init(&cdfs);
    if (status != ENC_OK) {
        return status;
    }
    do_split = enc_syntax_do_split_cdf(&cdfs, 0U, 0U);
    delta_q = enc_syntax_delta_q_cdf(&cdfs);
    mode_set = enc_syntax_y_mode_set_cdf(&cdfs);
    mode_index = enc_syntax_y_mode_index_cdf(&cdfs, 0U);
    fsc = enc_syntax_fsc_mode_cdf(&cdfs, 0U, 2U);
    txb_skip = enc_syntax_txb_skip_cdf(&cdfs, 3U, 0U, 1U, 0U);

    enc_range_writer_init(&writer, data, capacity);
    if (enc_range_writer_symbol(&writer, 0U, do_split, 2U, 1) != ENC_OK ||
        enc_range_writer_symbol(&writer, 1U, delta_q, 8U, 1) != ENC_OK ||
        enc_range_writer_bypass(&writer, 1U) != ENC_OK ||
        enc_range_writer_symbol(&writer, 0U, mode_set, 4U, 1) != ENC_OK ||
        enc_range_writer_symbol(&writer, 0U, mode_index, 8U, 1) != ENC_OK ||
        enc_range_writer_symbol(&writer, 0U, fsc, 2U, 1) != ENC_OK ||
        enc_range_writer_symbol(&writer, 1U, txb_skip, 2U, 1) != ENC_OK ||
        enc_range_writer_finish(&writer) != ENC_OK) {
        return enc_range_writer_status(&writer);
    }
    *size = enc_range_writer_bytes_used(&writer);
    return ENC_OK;
}

EncStatus enc_m3_frame_header_q(void *data, size_t capacity, size_t *size,
                                unsigned int qindex) {
    return enc_m3_frame_header_q_for_size(
        data, capacity, size, 64U, 64U, qindex);
}

static EncStatus write_frame_delta(
    EncBitWriter *writer, int value) {
    if (value < -64 || value > 63) return ENC_INVALID_ARGUMENT;
    if (enc_bit_writer_write(writer, value != 0, 1U) != ENC_OK) {
        return writer->status;
    }
    return value == 0
        ? ENC_OK
        : enc_bit_writer_write(writer, (uint32_t)value & 127U, 7U);
}

static EncStatus write_frame_header_q(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height, unsigned int qindex,
    const EncQuantizerDeltaConfig *config,
    const EncFrameQuantizerDeltas *deltas, int color, EncFilterParams filter) {
    EncBitWriter writer;
    static const uint8_t prefix_flags[] = {1U, 0U, 0U, 0U, 1U};
    size_t index;
    if (size == 0 || (data == 0 && capacity != 0U) ||
        width == 0U || width > 16384U ||
        height == 0U || height > 16384U ||
        qindex == 0U || qindex > 255U) {
        return ENC_INVALID_ARGUMENT;
    }
    if ((config == 0) != (deltas == 0)) return ENC_INVALID_ARGUMENT;
    if (config != 0 &&
        (config->separate_uv_delta_q < 0 ||
         config->separate_uv_delta_q > 1 ||
         config->equal_ac_dc_q < 0 || config->equal_ac_dc_q > 1 ||
         config->y_dc_delta_q_enabled < 0 ||
         config->y_dc_delta_q_enabled > 1 ||
         config->uv_dc_delta_q_enabled < 0 ||
         config->uv_dc_delta_q_enabled > 1 ||
         config->uv_ac_delta_q_enabled < 0 ||
         config->uv_ac_delta_q_enabled > 1 ||
         deltas->y_dc < -64 || deltas->y_dc > 63 ||
         deltas->u_dc < -64 || deltas->u_dc > 63 ||
         deltas->u_ac < -64 || deltas->u_ac > 63 ||
         deltas->v_dc < -64 || deltas->v_dc > 63 ||
         deltas->v_ac < -64 || deltas->v_ac > 63 ||
         (!config->y_dc_delta_q_enabled && deltas->y_dc != 0) ||
         (config->equal_ac_dc_q &&
          (deltas->u_dc != deltas->u_ac ||
           deltas->v_dc != deltas->v_ac)) ||
         (!config->equal_ac_dc_q &&
          !config->uv_dc_delta_q_enabled &&
          (deltas->u_dc != 0 || deltas->v_dc != 0)) ||
         (!config->uv_ac_delta_q_enabled &&
          (deltas->u_ac != 0 || deltas->v_ac != 0)) ||
         (!config->separate_uv_delta_q &&
          (deltas->u_dc != deltas->v_dc ||
           deltas->u_ac != deltas->v_ac)))) {
        return ENC_INVALID_ARGUMENT;
    }

    *size = 0U;
    enc_bit_writer_init(&writer, data, capacity);
    if (enc_bit_writer_uvlc(&writer, 0U) != ENC_OK ||
        enc_bit_writer_uvlc(&writer, 0U) != ENC_OK) return writer.status;
    for (index = 0U; index < sizeof(prefix_flags); ++index) {
        if (enc_bit_writer_write(
                &writer, prefix_flags[index], 1U) != ENC_OK) {
            return writer.status;
        }
    }
    if ((width > 64U &&
         enc_bit_writer_write(&writer, 0U, 1U) != ENC_OK) ||
        (height > 64U &&
         enc_bit_writer_write(&writer, 0U, 1U) != ENC_OK)) {
        return writer.status;
    }
    if (enc_bit_writer_write(&writer, qindex, 8U) != ENC_OK) {
        return writer.status;
    }
    if (config != 0) {
        int different =
            deltas->u_dc != deltas->v_dc ||
            deltas->u_ac != deltas->v_ac;
        if (config->y_dc_delta_q_enabled &&
            write_frame_delta(&writer, deltas->y_dc) != ENC_OK) {
            return writer.status;
        }
        if (config->uv_dc_delta_q_enabled ||
            config->uv_ac_delta_q_enabled) {
            if (config->separate_uv_delta_q &&
                enc_bit_writer_write(
                    &writer, different != 0, 1U) != ENC_OK) {
                return writer.status;
            }
            if (!config->equal_ac_dc_q &&
                config->uv_dc_delta_q_enabled &&
                write_frame_delta(&writer, deltas->u_dc) != ENC_OK) {
                return writer.status;
            }
            if (config->uv_ac_delta_q_enabled &&
                write_frame_delta(&writer, deltas->u_ac) != ENC_OK) {
                return writer.status;
            }
            if (different) {
                if (!config->equal_ac_dc_q &&
                    config->uv_dc_delta_q_enabled &&
                    write_frame_delta(&writer, deltas->v_dc) != ENC_OK) {
                    return writer.status;
                }
                if (config->uv_ac_delta_q_enabled &&
                    write_frame_delta(&writer, deltas->v_ac) != ENC_OK) {
                    return writer.status;
                }
            }
        }
    }
    if (enc_bit_writer_write(&writer, 0U, 3U) != ENC_OK) return writer.status;
    for (index = 0U; index < (color && filter.mask ? 4U : 2U); ++index) {
        if (enc_bit_writer_write(&writer, (filter.mask >> index) & 1U, 1U) != ENC_OK) {
            return writer.status;
        }
    }
    for (index = 0U; index < 4U; ++index) {
        if (filter.mask & (1U << index)) {
            int present = filter.delta != 0 &&
                (index == 0U || (index == 1U && !(filter.mask & 1U)));
            if (enc_bit_writer_write(&writer, (uint32_t)present, 1U) != ENC_OK ||
                (present && enc_bit_writer_write(
                    &writer, (uint32_t)(filter.delta + 4), 3U) != ENC_OK)) {
                return writer.status;
            }
        }
    }
    if (filter.cdef && (
        enc_bit_writer_write(&writer, 1U, 2U) != ENC_OK ||
        enc_bit_writer_write(&writer, 0U, 3U) != ENC_OK ||
        enc_bit_writer_write(&writer, 1U, 1U) != ENC_OK ||
        enc_bit_writer_write(&writer, 0U, 1U) != ENC_OK ||
        enc_bit_writer_write(&writer, filter.cdef, 4U) != ENC_OK ||
        enc_bit_writer_write(&writer, 0U, 2U) != ENC_OK)) {
        return writer.status;
    }
    /* One enabled LR tool, no frame filter bank, 64x64 units. */
    if (filter.restoration && enc_bit_writer_write(&writer, 16U, 5U) != ENC_OK) {
        return writer.status;
    }
    if (enc_bit_writer_write(&writer, 1U, 1U) != ENC_OK ||
        enc_bit_writer_write(&writer, 0U, 2U) != ENC_OK) {
        return writer.status;
    }
    return finish_bits(&writer, size);
}

EncStatus enc_m3_frame_header_q_for_size(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height, unsigned int qindex) {
    return write_frame_header_q(
        data, capacity, size, width, height, qindex, 0, 0, 0, (EncFilterParams){0});
}

EncStatus enc_m3_frame_header_filtered(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height, unsigned int qindex,
    int color, EncFilterParams filter) {
    if (filter.cdef > 15U || (color && (filter.cdef || filter.restoration)) ||
        filter.mask > (color ? 15U : 3U) ||
        (filter.mask && !(filter.mask & 3U)) ||
        filter.delta < -4 || filter.delta > 3) return ENC_INVALID_ARGUMENT;
    return write_frame_header_q(
        data, capacity, size, width, height, qindex, 0, 0, color, filter);
}

EncStatus enc_m3_frame_header_qdelta_for_size(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height, unsigned int qindex,
    const EncQuantizerDeltaConfig *config,
    const EncFrameQuantizerDeltas *deltas) {
    return write_frame_header_q(
        data, capacity, size, width, height, qindex, config, deltas, 1,
        (EncFilterParams){0});
}

EncStatus enc_m3_frame_header(void *data, size_t capacity, size_t *size) {
    return enc_m3_frame_header_q(data, capacity, size, 100U);
}

EncStatus enc_m4_frame_header(void *data, size_t capacity, size_t *size) {
    EncBitWriter writer;
    static const uint8_t prefix_flags[] = {1U, 0U, 0U, 0U, 1U};
    size_t index;
    if (size == 0 || (data == 0 && capacity != 0U)) {
        return ENC_INVALID_ARGUMENT;
    }
    *size = 0U;
    enc_bit_writer_init(&writer, data, capacity);
    if (enc_bit_writer_uvlc(&writer, 0U) != ENC_OK ||
        enc_bit_writer_uvlc(&writer, 0U) != ENC_OK) return writer.status;
    for (index = 0U; index < sizeof(prefix_flags); ++index) {
        if (enc_bit_writer_write(
                &writer, prefix_flags[index], 1U) != ENC_OK) {
            return writer.status;
        }
    }
    if (enc_bit_writer_write(&writer, 50U, 8U) != ENC_OK ||
        enc_bit_writer_write(&writer, 0U, 1U) != ENC_OK ||
        enc_bit_writer_write(&writer, 0U, 1U) != ENC_OK ||
        enc_bit_writer_write(&writer, 0U, 1U) != ENC_OK ||
        enc_bit_writer_write(&writer, 0U, 1U) != ENC_OK ||
        enc_bit_writer_write(&writer, 0U, 1U) != ENC_OK ||
        enc_bit_writer_write(&writer, 1U, 1U) != ENC_OK ||
        enc_bit_writer_write(&writer, 0U, 2U) != ENC_OK) {
        return writer.status;
    }
    return finish_bits(&writer, size);
}

EncStatus enc_m4_ac_tile(void *data, size_t capacity, size_t *size,
                         int16_t dc_level, int16_t ac_level) {
    EncSyntaxCdfs cdfs;
    EncRangeWriter writer;
    unsigned int dc_magnitude =
        dc_level < 0 ? (unsigned int)(-(int)dc_level) :
                       (unsigned int)dc_level;
    unsigned int ac_magnitude =
        ac_level < 0 ? (unsigned int)(-(int)ac_level) :
                       (unsigned int)ac_level;
    EncStatus status;
    if (size == 0 || (data == 0 && capacity != 0U) ||
        dc_magnitude < ENC_M4_MIN_LEVEL_MAGNITUDE ||
        dc_magnitude > ENC_M4_MAX_LEVEL_MAGNITUDE ||
        ac_magnitude < ENC_M4_MIN_LEVEL_MAGNITUDE ||
        ac_magnitude > ENC_M4_MAX_LEVEL_MAGNITUDE) {
        return ENC_INVALID_ARGUMENT;
    }
    *size = 0U;
    status = enc_syntax_cdfs_init(&cdfs);
    if (status != ENC_OK) return status;
    enc_range_writer_init(&writer, data, capacity);
    if (enc_range_writer_symbol(
            &writer, 0U, enc_syntax_do_split_cdf(&cdfs, 0U, 0U),
            2U, 1) != ENC_OK ||
        write_m3_mode(&writer, &cdfs, 2U) != ENC_OK ||
        enc_range_writer_symbol(
            &writer, 0U,
            enc_syntax_tx_do_partition_cdf(&cdfs, 0U, 0U, 1U),
            2U, 1) != ENC_OK ||
        enc_range_writer_symbol(
            &writer, 0U,
            enc_syntax_txb_skip_cdf(&cdfs, 0U, 0U, 1U, 0U),
            2U, 1) != ENC_OK ||
        enc_range_writer_symbol(
            &writer, 1U, enc_syntax_eob_pt_64_cdf(&cdfs, 0U, 0U),
            7U, 1) != ENC_OK ||
        enc_range_writer_symbol(
            &writer, 0U,
            enc_syntax_intra_tx_type_set1_cdf(&cdfs, 1U),
            7U, 1) != ENC_OK ||
        enc_range_writer_symbol(
            &writer, ac_magnitude - 1U,
            enc_syntax_coeff_base_lf_eob_cdf(&cdfs, 0U, 1U, 1U),
            5U, 1) != ENC_OK ||
        enc_range_writer_symbol(
            &writer, dc_magnitude,
            enc_syntax_coeff_base_lf_cdf(
                &cdfs, 0U, 1U, (ac_magnitude + 1U) >> 1U, 0U),
            6U, 1) != ENC_OK ||
        enc_range_writer_bypass(&writer, ac_level < 0 ? 1U : 0U) != ENC_OK ||
        enc_range_writer_symbol(
            &writer, dc_level < 0 ? 1U : 0U,
            enc_syntax_dc_sign_cdf(&cdfs, 0U, 0U, 0U, 0U),
            2U, 1) != ENC_OK ||
        enc_range_writer_finish(&writer) != ENC_OK) {
        return enc_range_writer_status(&writer);
    }
    *size = enc_range_writer_bytes_used(&writer);
    return ENC_OK;
}

static EncStatus write_m3_mode(
    EncRangeWriter *writer, EncSyntaxCdfs *cdfs,
    size_t block_size_group) {
    if (enc_range_writer_symbol(
            writer, 0U, enc_syntax_y_mode_set_cdf(cdfs), 4U, 1) != ENC_OK ||
        enc_range_writer_symbol(
            writer, 0U, enc_syntax_y_mode_index_cdf(cdfs, 0U),
            8U, 1) != ENC_OK ||
        enc_range_writer_symbol(
            writer, 0U,
            enc_syntax_fsc_mode_cdf(cdfs, 0U, block_size_group),
            2U, 1) != ENC_OK) {
        return enc_range_writer_status(writer);
    }
    return ENC_OK;
}

static EncStatus write_m3_dc_coeff(
    EncRangeWriter *writer, EncSyntaxCdfs *cdfs,
    int16_t level, size_t skip_context, size_t sign_context,
    size_t q_context) {
    unsigned int magnitude =
        level < 0 ? (unsigned int)(-(int)level) : (unsigned int)level;
    if (enc_range_writer_symbol(
            writer, magnitude == 0U ? 1U : 0U,
            enc_syntax_txb_skip_cdf(
                cdfs, q_context, 0U, 1U, skip_context),
            2U, 1) != ENC_OK) {
        return enc_range_writer_status(writer);
    }
    if (magnitude == 0U) return ENC_OK;
    if (enc_range_writer_symbol(
            writer, 0U, enc_syntax_eob_pt_64_cdf(cdfs, q_context, 0U),
            7U, 1) != ENC_OK ||
        enc_range_writer_symbol(
            writer, magnitude > 5U ? 4U : magnitude - 1U,
            enc_syntax_coeff_base_lf_eob_cdf(cdfs, q_context, 1U, 0U),
            5U, 1) != ENC_OK) {
        return enc_range_writer_status(writer);
    }
    if (magnitude >= 5U &&
        enc_range_writer_symbol(
            writer, magnitude > 8U ? 3U : magnitude - 5U,
            enc_syntax_coeff_br_lf_cdf(cdfs, q_context, 0U),
            4U, 1) != ENC_OK) {
        return enc_range_writer_status(writer);
    }
    if (enc_range_writer_symbol(
            writer, level < 0 ? 1U : 0U,
            enc_syntax_dc_sign_cdf(
                cdfs, q_context, 0U, 0U, sign_context),
            2U, 1) != ENC_OK) {
        return enc_range_writer_status(writer);
    }
    return magnitude >= 8U
        ? enc_range_writer_coeff_remainder(
              writer, magnitude - 8U, 0U) : ENC_OK;
}

static const uint8_t ac8x8_scan[64U] = {
        0U, 8U, 1U, 16U, 9U, 2U, 24U, 17U, 10U, 3U, 32U, 25U, 18U, 11U,
        4U, 40U, 33U, 26U, 19U, 12U, 5U, 48U, 41U, 34U, 27U, 20U, 13U,
        6U, 56U, 49U, 42U, 35U, 28U, 21U, 14U, 7U, 57U, 50U, 43U, 36U,
        29U, 22U, 15U, 58U, 51U, 44U, 37U, 30U, 23U, 59U, 52U, 45U,
        38U, 31U, 60U, 53U, 46U, 39U, 61U, 54U, 47U, 62U, 55U, 63U
    };

static int ac8x8_is_lf(size_t position) {
        return position / 8U + position % 8U < 4U;
    }

/* A two-sample zero border makes all five forward neighbors addressable. */
static unsigned int nearby_levels(const uint8_t *p, unsigned int cap) {
    return (p[1] < cap ? p[1] : cap) + (p[10] < cap ? p[10] : cap) +
           (p[11] < cap ? p[11] : cap);
}

static size_t ac8x8_base_context(const uint8_t *p, size_t position, int low) {
    unsigned int cap = low ? 5U : 3U;
    unsigned int sum = nearby_levels(p, cap) + (p[2] < cap ? p[2] : cap) +
                       (p[20] < cap ? p[20] : cap);
    size_t context = (sum + 1U) >> 1U;
    size_t diagonal = position / 8U + position % 8U;
    if (low) {
        if (position == 0U) return context > 8U ? 8U : context;
        if (diagonal < 2U) return 9U + (context > 6U ? 6U : context);
        return 16U + (context > 4U ? 4U : context);
    }
    if (context > 4U) context = 4U;
    return diagonal < 6U ? context : diagonal < 8U ? 5U + context : 10U + context;
}

static size_t ac8x8_br_context(const uint8_t *p, size_t position, int low) {
    size_t context = (nearby_levels(p, 5U) + 1U) >> 1U;
    if (context > 6U) context = 6U;
    return low && position != 0U ? context + 7U : context;
}

/* Horizontal transforms are transposed into the vertical scan. The first
 * two rows have distinct LF contexts; the remaining rows use HF 15..19. */
static size_t axis_context(const uint8_t *cell, size_t row, int br) {
    unsigned int cap = (br || row < 2) ? 5U : 3U;
    unsigned int sum = (cell[1] < cap ? cell[1] : cap) + (cell[10] < cap ? cell[10] : cap);
    for (size_t i = 2; i <= (br ? 2U : 4U) && row + i < 8U; ++i) {
        unsigned int v = cell[10 * i];
        sum += v < (br ? 5U : 3U) ? v : (br ? 5U : 3U);
    }
    size_t ctx = (sum + 1U) >> 1;
    if (br) return (row < 2 ? 7U : 0U) + (ctx < 6U ? ctx : 6U);
    if (!row) return 21U + (ctx < 6U ? ctx : 6U);
    return (row == 1U ? 28U : 15U) + (ctx < 4U ? ctx : 4U);
}

static EncStatus write_identity8(EncRangeWriter *writer, EncSyntaxCdfs *cdfs,
                                 const int16_t *levels, size_t q, size_t bob) {
    uint8_t base[64] = {0};
    int8_t signs[64] = {0};
    size_t group = q * 3U + 1U;
    uint32_t average = 0;
    for (size_t i = bob; i < 64U; ++i) {
        size_t pos = ac8x8_scan[i];
        unsigned int mag = (unsigned int)(levels[pos] < 0 ? -levels[pos] : levels[pos]);
        unsigned int left = pos % 8 ? base[pos - 1] : 0;
        unsigned int above = pos >= 8 ? base[pos - 8] : 0;
        unsigned int coded = mag < 3U ? mag : 3U;
        if (i == bob) {
            size_t ctx = bob <= 8 ? 0 : bob <= 16 ? 1 : 2;
            if (enc_range_writer_symbol(writer, coded - 1U,
                    cdfs->coeff_base_bob[group * 3 + ctx], 3U, 1) != ENC_OK) return writer->status;
        } else {
            size_t ctx = (left < 3 ? left : 3) + (above < 3 ? above : 3);
            if (enc_range_writer_symbol(writer, coded,
                    cdfs->coeff_base_idtx[group * 7 + ctx], 4U, 1) != ENC_OK) return writer->status;
        }
        if (coded == 3U) {
            size_t ctx = (left < 5 ? left : 5) + (above < 5 ? above : 5);
            unsigned int br = mag < 6U ? mag - 3U : 3U;
            if (enc_range_writer_symbol(writer, br,
                    cdfs->coeff_br_idtx[group * 7 + (ctx < 6 ? ctx : 6)], 4U, 1) != ENC_OK)
                return writer->status;
            coded += br;
        }
        base[pos] = (uint8_t)coded;
    }
    for (size_t i = bob; i < 64U; ++i) {
        size_t pos = ac8x8_scan[i];
        if (!base[pos]) continue;
        int score = (pos % 8 ? signs[pos - 1] : 0) + (pos >= 8 ? signs[pos - 8] : 0) +
                    (pos >= 8 && pos % 8 ? signs[pos - 9] : 0);
        size_t ctx = score > 2 ? 5 : score < -2 ? 6 : score > 0 ? 1 : score < 0 ? 2 : 0;
        if (base[pos] > 3 && ctx) ctx += 2;
        signs[pos] = levels[pos] < 0 ? -1 : 1;
        if (enc_range_writer_symbol(writer, levels[pos] < 0,
                cdfs->idtx_sign[group * 9 + ctx], 2U, 1) != ENC_OK) return writer->status;
        if (base[pos] == 6U) {
            uint32_t remainder = (uint32_t)(signs[pos] * levels[pos]) - 6U;
            if (enc_range_writer_coeff_remainder(writer, remainder, average) != ENC_OK)
                return writer->status;
            average = (average + remainder) >> 1;
        }
    }
    return ENC_OK;
}

enum { SCAN_DIAGONAL, SCAN_AXIS, SCAN_FSC, SCAN_LOW_BAND };

/* The first 24 diagonal ranks fit in the same 8x8 window for all sizes. */
static EncStatus write_luma_tx_coeff(
        EncRangeWriter *writer, EncSyntaxCdfs *cdfs, const int16_t *levels,
        size_t skip_context, size_t sign_context, size_t q_context,
        uint16_t *secondary_tx_cdf, unsigned int tx_token, size_t area, int scan) {
        size_t tx_size = area == 64U ? 1U : 2U;
        int axis = scan == SCAN_AXIS;
        int fsc = scan == SCAN_FSC;
        static const uint8_t group_start[9U] = {0U, 1U, 2U, 3U, 5U, 9U, 17U, 33U, 65U};
        static const uint8_t offset_bits[9U] = {0U, 0U, 0U, 1U, 2U, 3U, 4U, 5U, 6U};
        int last = -1;
        int scan_index;
        uint8_t base_levels[100] = {0};
        uint32_t high_average = 0U;
        /* These CDFs occur once per transform. In an isolated rate trial
         * their updates would immediately be undone without another read. */
        int persist = !writer->tell_only;
        int max_rank = scan == SCAN_LOW_BAND ? 8 : tx_size == 2U ? 23 : 63;
        for (scan_index = max_rank; scan_index >= 0; --scan_index) {
            if (levels[axis ? scan_index : ac8x8_scan[fsc ? 63 - scan_index : scan_index]]) {
                last = scan_index;
                break;
            }

        }
        if (enc_range_writer_symbol(
                writer, last < 0 ? 1U : 0U,
                enc_syntax_txb_skip_cdf(
                    cdfs, q_context, fsc, tx_size, fsc ? 9U : skip_context),
                2U, persist) != ENC_OK || last < 0) {
            return enc_range_writer_status(writer);
        }
        {
            unsigned int eob = (unsigned int)last + 1U;
            unsigned int point = 1U;
            unsigned int extra;
            unsigned int bits;
            while (point + 1U < 9U && group_start[point + 1U] <= eob) ++point;
            if (enc_range_writer_symbol(
                    writer, point - 1U,
                    area == 128U ? cdfs->chroma_eob_pt_128[q_context * 3U] :
                    area == 256U ? enc_syntax_eob_pt_256_cdf(cdfs, q_context, 0U) :
                                    enc_syntax_eob_pt_64_cdf(cdfs, q_context, 0U),
                    tx_size == 2U ? 8U : 7U, persist) != ENC_OK) {
                return enc_range_writer_status(writer);
            }
            bits = offset_bits[point];
            extra = eob - group_start[point];
            if (bits != 0U &&
                enc_range_writer_symbol(
                    writer, extra >> (bits - 1U),
                    enc_syntax_eob_extra_cdf(cdfs, q_context),
                    2U, persist) != ENC_OK) {
                return enc_range_writer_status(writer);
            }
            if (bits > 1U &&
                enc_range_writer_literal(
                    writer, extra & ((1U << (bits - 1U)) - 1U),
                    bits - 1U) != ENC_OK) {
                return enc_range_writer_status(writer);
            }
            if (fsc) return write_identity8(writer, cdfs, levels, q_context, 64U - eob);
            if (eob > 1U &&
                enc_range_writer_symbol(
                    writer, tx_token,
                    enc_syntax_intra_tx_type_set1_cdf(cdfs, area == 256U ? 2U : 1U),
                    7U, persist) != ENC_OK) {
                return enc_range_writer_status(writer);
            }
            if (eob > 1U && eob <= (area == 64U || tx_token == 1U ? 20U : 32U) &&
                tx_token <= 1U && secondary_tx_cdf != 0 &&
                enc_range_writer_symbol(
                    writer, 0U, secondary_tx_cdf, 4U, persist) != ENC_OK) {
                return enc_range_writer_status(writer);
            }
        }
        for (scan_index = last; scan_index >= 0; --scan_index) {
            size_t position = axis ? (size_t)scan_index : ac8x8_scan[scan_index];
            uint8_t *cell = base_levels + position + 2U * (position / 8U);
            int level = levels[position];
            unsigned int magnitude = (unsigned int)(level < 0 ? -level : level);
            int low = axis ? position < 16U : ac8x8_is_lf(position);
            unsigned int coded;
            if (scan_index == last) {
                size_t context = scan_index == 0 ? 0U :
                    (size_t)scan_index <= area / 8U ? 1U :
                    (size_t)scan_index <= area / 4U ? 2U : 3U;
                if (low) {
                    unsigned int symbol = magnitude - 1U;
                    if (symbol > 4U) symbol = 4U;
                    if (enc_range_writer_symbol(
                            writer, symbol,
                            enc_syntax_coeff_base_lf_eob_cdf(
                                cdfs, q_context, tx_size, context),
                            5U, persist) != ENC_OK) {
                        return enc_range_writer_status(writer);
                    }
                    coded = symbol + 1U;
                    if (coded > 4U) {
                        unsigned int br = magnitude - coded;
                        size_t br_context =
                            axis ? axis_context(cell, position / 8U, 1) :
                                   ac8x8_br_context(cell, position, 1);
                        if (br > 3U) br = 3U;
                        if (enc_range_writer_symbol(
                                writer, br,
                                enc_syntax_coeff_br_lf_cdf(
                                    cdfs, q_context, br_context),
                                4U, 1) != ENC_OK) {
                            return enc_range_writer_status(writer);
                        }
                        coded += br;
                    }
                } else {
                    unsigned int symbol = magnitude - 1U;
                    if (symbol > 2U) symbol = 2U;
                    if (enc_range_writer_symbol(
                            writer, symbol,
                            enc_syntax_coeff_base_eob_cdf(
                                cdfs, q_context, tx_size, context),
                            3U, persist) != ENC_OK) {
                        return enc_range_writer_status(writer);
                    }
                    coded = symbol + 1U;
                    if (coded > 2U) {
                        unsigned int br = magnitude - coded;
                        if (br > 3U) br = 3U;
                        if (enc_range_writer_symbol(
                                writer, br,
                                enc_syntax_coeff_br_cdf(cdfs, q_context, 0U),
                                4U, 1) != ENC_OK) {
                            return enc_range_writer_status(writer);
                        }
                        coded += br;
                    }
                }
            } else if (low) {
                /* Reverse diagonal ranks 0, 1 and 3 are the final reads
                 * of their respective LF context bands in this transform. */
                size_t context = axis ? axis_context(cell, position / 8U, 0) :
                                        ac8x8_base_context(cell, position, 1);
                unsigned int symbol = magnitude > 5U ? 5U : magnitude;
                if (enc_range_writer_symbol(
                        writer, symbol,
                        enc_syntax_coeff_base_lf_cdf(
                            cdfs, q_context, tx_size, context, 0U),
                        6U, persist || axis || (scan_index != 0 && scan_index != 1 &&
                                                scan_index != 3)) != ENC_OK) {
                    return enc_range_writer_status(writer);
                }
                coded = symbol;
                if (symbol > 4U) {
                    unsigned int br = magnitude - coded;
                    size_t br_context = axis ? axis_context(cell, position / 8U, 1) : ac8x8_br_context(
                        cell, position, 1);
                    if (br > 3U) br = 3U;
                    if (enc_range_writer_symbol(
                            writer, br,
                            enc_syntax_coeff_br_lf_cdf(
                                cdfs, q_context, br_context),
                            4U, persist || axis || scan_index > 1) != ENC_OK) {
                        return enc_range_writer_status(writer);
                    }
                    coded += br;
                }
            } else {
                size_t context = axis ? axis_context(cell, position / 8U, 0) :
                                        ac8x8_base_context(cell, position, 0);
                unsigned int symbol = magnitude > 3U ? 3U : magnitude;
                if (enc_range_writer_symbol(
                        writer, symbol,
                        enc_syntax_coeff_base_cdf(
                            cdfs, q_context, tx_size, context, 0U),
                        4U, 1) != ENC_OK) {
                    return enc_range_writer_status(writer);
                }
                coded = symbol;
                if (symbol > 2U) {
                    unsigned int br = magnitude - coded;
                    size_t br_context = axis ? axis_context(cell, position / 8U, 1) : ac8x8_br_context(
                        cell, position, 0);
                    if (br > 3U) br = 3U;
                    if (enc_range_writer_symbol(
                            writer, br,
                            enc_syntax_coeff_br_cdf(
                                cdfs, q_context, br_context),
                            4U, 1) != ENC_OK) {
                        return enc_range_writer_status(writer);
                    }
                    coded += br;
                }
            }
            *cell = (uint8_t)coded;
        }
        for (scan_index = last; scan_index >= 0; --scan_index) {
            size_t position = axis ? (size_t)scan_index : ac8x8_scan[scan_index];
            int level = levels[position];
            unsigned int magnitude =
                level < 0 ? (unsigned int)(-level) : (unsigned int)level;
            unsigned int threshold = (axis ? position < 16U : ac8x8_is_lf(position)) ? 8U : 6U;
            if (magnitude == 0U) continue;
            if (position == 0U || (axis && position < 8U)) {
                if (enc_range_writer_symbol(
                        writer, level < 0 ? 1U : 0U,
                        enc_syntax_dc_sign_cdf(
                            cdfs, q_context, 0U, 0U, position ? 0U : sign_context),
                        2U, persist) != ENC_OK) {
                    return enc_range_writer_status(writer);
                }
            } else if (enc_range_writer_bypass(
                           writer, level < 0 ? 1U : 0U) != ENC_OK) {
                return enc_range_writer_status(writer);
            }
            unsigned int base = base_levels[position + 2U * (position / 8U)];
            if (base >= threshold) {
                uint32_t remainder = magnitude - base;
                if (enc_range_writer_coeff_remainder(
                        writer, remainder, high_average) != ENC_OK) {
                    return enc_range_writer_status(writer);
                }
                high_average = (high_average + remainder) >> 1U;
            }
        }
        return ENC_OK;
}

static EncStatus write_ac8x8_coeff(
    EncRangeWriter *writer, EncSyntaxCdfs *cdfs, const int16_t *levels,
    size_t skip_context, size_t sign_context, size_t q_context,
    uint16_t *secondary_tx_cdf) {
    return write_luma_tx_coeff(writer, cdfs, levels, skip_context,
                               sign_context, q_context, secondary_tx_cdf, 0U, 64U, SCAN_DIAGONAL);
}

static EncStatus write_large_coeff(
    EncRangeWriter *writer, EncSyntaxCdfs *cdfs, const int16_t *levels,
    size_t skip_context, size_t sign_context, size_t q_context,
    size_t width, size_t height, uint16_t *secondary) {
    int16_t window[64] = {0};
    for (size_t i = 0; i < width * height; ++i) {
        if (!levels[i]) continue;
        size_t row = i / width, col = i % width;
        if (row + col > 6U || (row + col == 6U && row < 4U)) return ENC_INVALID_ARGUMENT;
        window[row * 8U + col] = levels[i];
    }
    return write_luma_tx_coeff(writer, cdfs, window, skip_context, sign_context,
        q_context, secondary, 0U, width * height, SCAN_DIAGONAL);
}

static EncStatus trial_rate(
    EncSyntaxCdfs *cdfs, const int16_t levels[64U], size_t q_context,
    size_t skip_context, size_t sign_context, unsigned int tx_token, size_t *tell_bits, int scan) {
    /* At most base + BR per position, skip, EOB, extra, TX type and sign. */
    EncCdfChange changes[2U * 64U + 5U];
    EncRangeWriter writer;
    EncStatus status;
    if (cdfs == 0 || levels == 0 || tell_bits == 0 || q_context >= 4U ||
        skip_context >= 10U || sign_context >= 3U || tx_token > 6U) {
        return ENC_INVALID_ARGUMENT;
    }
    enc_range_writer_init(&writer, 0, 0U);
    writer.tell_only = 1;
    writer.changes = changes;
    writer.change_capacity = sizeof(changes) / sizeof(changes[0U]);
    status = write_luma_tx_coeff(
        &writer, cdfs, levels, skip_context, sign_context, q_context, 0, tx_token, 64U, scan);
    enc_range_writer_undo_cdfs(&writer);
    if (status != ENC_OK) return status;
    *tell_bits = enc_range_writer_tell(&writer);
    return ENC_OK;
}

EncStatus enc_ac8x8_trial_rate(
    EncSyntaxCdfs *cdfs, const int16_t levels[64U], size_t q_context,
    size_t skip_context, size_t sign_context, unsigned int tx_token, size_t *tell_bits) {
    return trial_rate(cdfs, levels, q_context, skip_context, sign_context,
                      tx_token, tell_bits, SCAN_DIAGONAL);
}

EncStatus enc_ac8x8_sparse_rate(EncSyntaxCdfs *cdfs, const int16_t levels[64],
    size_t q_context, unsigned int tx_token, size_t *tell_bits) {
    return trial_rate(cdfs, levels, q_context, 0U, 0U, tx_token, tell_bits, SCAN_LOW_BAND);
}

EncStatus enc_ac8x8_coeff_rate(
    const int16_t levels[64U], unsigned int qindex,
    size_t skip_context, size_t sign_context, size_t *tell_bits) {
    EncSyntaxCdfs cdfs;
    EncStatus status;
    if (qindex == 0U || qindex > 255U) return ENC_INVALID_ARGUMENT;
    status = enc_syntax_cdfs_init(&cdfs);
    if (status != ENC_OK) return status;
    return enc_ac8x8_trial_rate(
        &cdfs, levels, qindex <= 90U ? 0U : qindex <= 140U ? 1U :
        qindex <= 190U ? 2U : 3U, skip_context, sign_context, 0U, tell_bits);
}

static EncStatus write_m3_chroma_dc_coeff(
    EncRangeWriter *writer, EncSyntaxCdfs *cdfs,
    int16_t level, size_t tx_size, size_t eob_class, size_t skip_context,
    size_t sign_context, size_t q_context, int is_v) {
    unsigned int magnitude =
        level < 0 ? (unsigned int)(-(int)level) : (unsigned int)level;
    size_t eob_symbols = 0U;
    uint16_t *eob_cdf;
    uint16_t *skip_cdf = is_v != 0
        ? enc_syntax_v_txb_skip_cdf(cdfs, q_context, skip_context)
        : enc_syntax_txb_skip_cdf(
              cdfs, q_context, 0U, tx_size, skip_context);
    if (enc_range_writer_symbol(
            writer, magnitude == 0U ? 1U : 0U,
            skip_cdf, 2U, 1) != ENC_OK) {
        return enc_range_writer_status(writer);
    }
    if (magnitude == 0U) return ENC_OK;
    eob_cdf = enc_syntax_chroma_eob_pt_cdf(
        cdfs, q_context, eob_class, &eob_symbols);
    if (enc_range_writer_symbol(
            writer, 0U, eob_cdf, eob_symbols, 1) != ENC_OK ||
        enc_range_writer_symbol(
            writer, magnitude > 5U ? 4U : magnitude - 1U,
            enc_syntax_coeff_base_lf_eob_uv_cdf(
                cdfs, q_context, 0U),
            5U, 1) != ENC_OK) {
        return enc_range_writer_status(writer);
    }
    (void)sign_context;
    if (enc_range_writer_bypass(
            writer, level < 0 ? 1U : 0U) != ENC_OK) {
        return enc_range_writer_status(writer);
    }
    return magnitude >= 5U
        ? enc_range_writer_coeff_remainder(
              writer, magnitude - 5U, 0U) : ENC_OK;
}

static int m3_chroma_scan(
    size_t width, size_t height, const int16_t *levels, uint8_t scan[256U]) {
    size_t diagonal;
    size_t seen = 0U;
    int last = -1;
    for (diagonal = 0U; diagonal < width + height - 1U; ++diagonal) {
        size_t row = diagonal < height ? diagonal : height - 1U;
        size_t minimum = diagonal >= width ? diagonal - width + 1U : 0U;
        for (;;) {
            size_t position = row * width + diagonal - row;
            scan[seen] = (uint8_t)position;
            if (levels[position] != 0) last = (int)seen;
            ++seen;
            if (row == minimum) break;
            --row;
        }
    }
    return last;
}

static unsigned int m3_chroma_magnitude(
    const int16_t *levels, size_t width, size_t height,
    int row, int column) {
    int level;
    if (row < 0 || column < 0 ||
        (size_t)row >= height || (size_t)column >= width) {
        return 0U;
    }
    level = levels[(size_t)row * width + (size_t)column];
    return level < 0 ? (unsigned int)(-level) : (unsigned int)level;
}

static size_t m3_chroma_base_context(
    const int16_t *levels, size_t width, size_t height,
    size_t position, int is_v, unsigned int limit) {
    int row = (int)(position / width);
    int column = (int)(position % width);
    unsigned int sum =
        (m3_chroma_magnitude(levels, width, height, row, column + 1) > limit
            ? limit
            : m3_chroma_magnitude(
                  levels, width, height, row, column + 1)) +
        (m3_chroma_magnitude(levels, width, height, row + 1, column) > limit
            ? limit
            : m3_chroma_magnitude(
                  levels, width, height, row + 1, column)) +
        (m3_chroma_magnitude(
             levels, width, height, row + 1, column + 1) > limit
            ? limit
            : m3_chroma_magnitude(
                  levels, width, height, row + 1, column + 1));
    size_t context = (sum + 1U) >> 1U;
    if (context > 3U) context = 3U;
    return context + (is_v != 0 ? 4U : 0U);
}

static size_t m3_chroma_br_context(
    const int16_t *levels, size_t width, size_t height, size_t position) {
    int row = (int)(position / width);
    int column = (int)(position % width);
    unsigned int sum =
        m3_chroma_magnitude(levels, width, height, row, column + 1) +
        m3_chroma_magnitude(levels, width, height, row + 1, column) +
        m3_chroma_magnitude(levels, width, height, row + 1, column + 1);
    size_t context = (sum + 1U) >> 1U;
    return context > 3U ? 3U : context;
}

static EncStatus write_m3_chroma_coeff(
    EncRangeWriter *writer, EncSyntaxCdfs *cdfs,
    const int16_t *levels, size_t width, size_t height,
    size_t tx_size, size_t eob_class, size_t skip_context,
    size_t q_context, int is_v) {
    static const uint16_t group_start[10U] = {
        0U, 1U, 2U, 3U, 5U, 9U, 17U, 33U, 65U, 129U
    };
    static const uint8_t offset_bits[10U] = {
        0U, 0U, 0U, 1U, 2U, 3U, 4U, 5U, 6U, 7U
    };
    size_t capacity = width * height;
    uint8_t scan[256U];
    int last = -1;
    int scan_index;
    int16_t base_levels[256U] = {0};
    uint32_t high_average = 0U;
    uint16_t *skip_cdf = is_v != 0
        ? enc_syntax_v_txb_skip_cdf(cdfs, q_context, skip_context)
        : enc_syntax_txb_skip_cdf(
              cdfs, q_context, 0U, tx_size, skip_context);
    if (capacity > 256U) return ENC_INVALID_ARGUMENT;
    last = m3_chroma_scan(width, height, levels, scan);
    if (last <= 0) {
        return write_m3_chroma_dc_coeff(
            writer, cdfs, levels[0U], tx_size, eob_class,
            skip_context, 0U, q_context, is_v);
    }
    if (enc_range_writer_symbol(
            writer, last < 0 ? 1U : 0U, skip_cdf, 2U, 1) != ENC_OK ||
        last < 0) {
        return enc_range_writer_status(writer);
    }
    {
        unsigned int eob = (unsigned int)last + 1U;
        unsigned int point = 1U;
        unsigned int bits;
        unsigned int extra;
        unsigned int point_symbol;
        size_t symbols = 0U;
        uint16_t *eob_cdf = enc_syntax_chroma_eob_pt_cdf(
            cdfs, q_context, eob_class, &symbols);
        while (point + 1U < 10U && group_start[point + 1U] <= eob) ++point;
        point_symbol = point - 1U;
        if (point_symbol >= symbols) point_symbol = (unsigned int)symbols - 1U;
        if (eob_cdf == 0 || point == 0U ||
            enc_range_writer_symbol(
                writer, point_symbol, eob_cdf, symbols, 1) != ENC_OK) {
            return enc_range_writer_status(writer);
        }
        if (eob_class == 4U && point_symbol == symbols - 1U &&
            enc_range_writer_literal(
                writer, point - 1U - point_symbol, 1U) != ENC_OK) {
            return enc_range_writer_status(writer);
        }
        bits = offset_bits[point];
        extra = eob - group_start[point];
        if (bits != 0U &&
            enc_range_writer_symbol(
                writer, extra >> (bits - 1U),
                enc_syntax_eob_extra_cdf(cdfs, q_context),
                2U, 1) != ENC_OK) {
            return enc_range_writer_status(writer);
        }
        if (bits > 1U &&
            enc_range_writer_literal(
                writer, extra & ((1U << (bits - 1U)) - 1U),
                bits - 1U) != ENC_OK) {
            return enc_range_writer_status(writer);
        }
    }
    for (scan_index = last; scan_index >= 0; --scan_index) {
        size_t position = scan[scan_index];
        unsigned int magnitude = m3_chroma_magnitude(
            levels, width, height,
            (int)(position / width), (int)(position % width));
        int low = position == 0U;
        unsigned int coded;
        if (scan_index == last) {
            size_t context = scan_index == 0 ? 0U :
                (size_t)scan_index <= capacity / 8U ? 1U :
                (size_t)scan_index <= capacity / 4U ? 2U : 3U;
            unsigned int symbol = magnitude - 1U;
            if (low) {
                if (symbol > 4U) symbol = 4U;
                if (enc_range_writer_symbol(
                        writer, symbol,
                        enc_syntax_coeff_base_lf_eob_uv_cdf(
                            cdfs, q_context, context),
                        5U, 1) != ENC_OK) {
                    return enc_range_writer_status(writer);
                }
            } else {
                if (symbol > 2U) symbol = 2U;
                if (enc_range_writer_symbol(
                        writer, symbol,
                        enc_syntax_coeff_base_eob_uv_cdf(
                            cdfs, q_context, context),
                        3U, 1) != ENC_OK) {
                    return enc_range_writer_status(writer);
                }
            }
            coded = symbol + 1U;
        } else {
            size_t context = m3_chroma_base_context(
                base_levels, width, height, position, is_v, low ? 5U : 3U);
            unsigned int symbol = magnitude;
            if (low) {
                if (symbol > 5U) symbol = 5U;
                if (enc_range_writer_symbol(
                        writer, symbol,
                        enc_syntax_coeff_base_lf_uv_cdf(
                            cdfs, q_context, context),
                        6U, 1) != ENC_OK) {
                    return enc_range_writer_status(writer);
                }
            } else {
                if (symbol > 3U) symbol = 3U;
                if (enc_range_writer_symbol(
                        writer, symbol,
                        enc_syntax_coeff_base_uv_cdf(
                            cdfs, q_context, context),
                        4U, 1) != ENC_OK) {
                    return enc_range_writer_status(writer);
                }
            }
            coded = symbol;
        }
        if (!low && coded > 2U) {
            unsigned int br = magnitude - coded;
            size_t context = scan_index == last ? 0U :
                m3_chroma_br_context(
                    base_levels, width, height, position);
            if (br > 3U) br = 3U;
            if (enc_range_writer_symbol(
                    writer, br,
                    enc_syntax_coeff_br_uv_cdf(cdfs, q_context, context),
                    4U, 1) != ENC_OK) {
                return enc_range_writer_status(writer);
            }
            coded += br;
        }
        base_levels[position] = (int16_t)coded;
    }
    for (scan_index = last; scan_index >= 0; --scan_index) {
        size_t position = scan[scan_index];
        int level = levels[position];
        unsigned int magnitude =
            level < 0 ? (unsigned int)(-level) : (unsigned int)level;
        unsigned int threshold = position == 0U ? 5U : 6U;
        if (magnitude == 0U) continue;
        if (enc_range_writer_bypass(
                writer, level < 0 ? 1U : 0U) != ENC_OK) {
            return enc_range_writer_status(writer);
        }
        if ((unsigned int)base_levels[position] >= threshold) {
            uint32_t remainder = magnitude - base_levels[position];
            if (enc_range_writer_coeff_remainder(
                    writer, remainder, high_average) != ENC_OK) {
                return enc_range_writer_status(writer);
            }
            high_average = (high_average + remainder) >> 1U;
        }
    }
    return ENC_OK;
}

typedef struct {
    EncRangeWriter *writer;
    EncSyntaxCdfs *cdfs;
    size_t width;
    size_t height;
    const int16_t *levels;
    size_t levels_per_block;
    uint16_t *secondary_tx_cdf;
    size_t q_context;
    size_t level_index;
    const uint8_t *modes;
    size_t mode_count;
    size_t mode_index;
    int has_chroma;
    int16_t u_level;
    int16_t v_level;
    uint8_t partition_above[ENC_M3_MAX_MI_COLUMNS];
    uint8_t partition_left[16U];
    uint8_t coeff_above[ENC_M3_MAX_MI_COLUMNS];
    uint8_t coeff_left[16U];
    uint8_t mode_above[ENC_M3_MAX_MI_COLUMNS];
    uint8_t mode_left[16U];
} EncM3TileState;

static uint32_t m3_commit_leaf_mode(
    EncM3TileState *state, uint8_t token, size_t block_x, size_t block_y,
    size_t block_width, size_t block_height) {
    size_t column = block_x / 4U;
    size_t row = (block_y / 4U) % 16U;
    uint8_t mode;
    size_t width_units = block_width / 4U;
    size_t height_units = block_height / 4U;
    /* AV2 get_joint_mode samples the far end of each edge. A neighboring
     * prediction block may cover only part of that edge. */
    uint8_t left_mode = block_x == 0U ? 0U : state->mode_left[row + height_units - 1U];
    uint8_t above_mode = block_y == 0U ? 0U : state->mode_above[column + width_units - 1U];
    size_t index;
    ++state->mode_index;
    if (token == 3U) token = block_y == 0U ? 0U : 1U;
    if (token == 4U) token = block_x == 0U ? 0U : 2U;
    if (!enc_directional_token_to_joint(token, &mode)) return UINT32_MAX;
    for (index = 0U;
         index < width_units && column + index < ENC_M3_MAX_MI_COLUMNS;
         ++index) {
        state->mode_above[column + index] = mode;
    }
    for (index = 0U; index < height_units && row + index < 16U; ++index) {
        state->mode_left[row + index] = mode;
    }
    return (uint32_t)mode | ((uint32_t)(left_mode & 63U) << 6U) |
        ((uint32_t)(above_mode & 63U) << 12U);
}

static uint32_t m3_leaf_mode(
    EncM3TileState *state, size_t block_x, size_t block_y,
    size_t block_width, size_t block_height) {
    uint8_t token = state->modes == 0 ? 0U :
        state->mode_count == 1U ? state->modes[0U] :
        state->mode_index < state->mode_count
            ? state->modes[state->mode_index] : 255U;
    return m3_commit_leaf_mode(state, token, block_x, block_y, block_width, block_height);
}

static const int16_t *m3_block_levels(
    const EncM3TileState *state, size_t block) {
    return state->levels + block * state->levels_per_block;
}

static uint8_t m3_cul_level(const int16_t *levels, size_t count) {
    unsigned int sum = 0U;
    size_t index;
    for (index = 0U; index < count; ++index) {
        int level = levels[index];
        sum += level < 0 ? (unsigned int)(-level) : (unsigned int)level;
        if (sum > 7U) sum = 7U;
    }
    if (levels[0] < 0) sum |= 8U;
    else if (levels[0] > 0) sum += 16U;
    return (uint8_t)sum;
}

static size_t m3_context_bit(
    uint8_t value, size_t dimension, size_t extension) {
    size_t shift = 0U;
    while (dimension > 1U) {
        dimension >>= 1U;
        ++shift;
    }
    shift = shift > extension ? shift - extension : 0U;
    return ((size_t)value >> shift) & 1U;
}

static size_t m3_or_low_levels(const uint8_t *values, size_t count) {
    size_t result = 0U;
    size_t index;
    for (index = 0U; index < count; ++index) result |= values[index] & 7U;
    return result;
}

static void m3_coeff_context(
    EncM3TileState *state, size_t x, size_t y,
    size_t block_width, size_t block_height,
    size_t *skip_context, size_t *sign_context) {
    size_t column = x / 4U;
    size_t row = (y / 4U) % 16U;
    size_t mi_columns = ((state->width + 7U) / 8U) * 2U;
    size_t mi_rows = ((state->height + 7U) / 8U) * 2U;
    size_t columns = column + 2U <= mi_columns ? 2U : mi_columns - column;
    size_t global_row = y / 4U;
    size_t rows =
        global_row + 2U <= mi_rows ? 2U : mi_rows - global_row;
    size_t top = m3_or_low_levels(state->coeff_above + column, columns);
    size_t side = m3_or_low_levels(state->coeff_left + row, rows);
    int score = 0;
    size_t index;
    static const uint8_t contexts[5U][5U] = {
        {1U, 2U, 2U, 3U, 3U}, {2U, 2U, 3U, 3U, 4U},
        {2U, 3U, 3U, 4U, 4U}, {3U, 3U, 4U, 4U, 5U},
        {3U, 4U, 4U, 5U, 5U}
    };
    for (index = 0U; index < columns; ++index) {
        uint8_t value = state->coeff_above[column + index];
        score += (value & 16U) != 0U ? 1 : (value & 8U) != 0U ? -1 : 0;
    }
    for (index = 0U; index < rows; ++index) {
        uint8_t value = state->coeff_left[row + index];
        score += (value & 16U) != 0U ? 1 : (value & 8U) != 0U ? -1 : 0;
    }
    *skip_context = block_width == 8U && block_height == 8U
        ? 0U : contexts[top > 4U ? 4U : top][side > 4U ? 4U : side];
    *sign_context = score < 0 ? 1U : score > 0 ? 2U : 0U;
}

static void m3_large_coeff_context(
    EncM3TileState *state, size_t x, size_t y,
    size_t block_width, size_t block_height,
    size_t *skip_context, size_t *sign_context) {
    size_t column = x / 4U;
    size_t row = (y / 4U) % 16U;
    size_t mi_columns = ((state->width + 7U) / 8U) * 2U;
    size_t mi_rows = ((state->height + 7U) / 8U) * 2U;
    size_t columns = block_width / 4U;
    size_t rows = block_height / 4U;
    size_t global_row = y / 4U;
    int score = 0;
    size_t index;
    if (column + columns > mi_columns) columns = mi_columns - column;
    if (global_row + rows > mi_rows) rows = mi_rows - global_row;
    for (index = 0U; index < columns; ++index) {
        uint8_t value = state->coeff_above[column + index];
        score += (value & 16U) != 0U ? 1 : (value & 8U) != 0U ? -1 : 0;
    }
    for (index = 0U; index < rows; ++index) {
        uint8_t value = state->coeff_left[row + index];
        score += (value & 16U) != 0U ? 1 : (value & 8U) != 0U ? -1 : 0;
    }
    /* The unsplit transform covers the entire prediction block. */
    *skip_context = 0U;
    *sign_context = score < 0 ? 1U : score > 0 ? 2U : 0U;
}

static void m3_commit_coeff_context(
    EncM3TileState *state, size_t x, size_t y, uint8_t value) {
    size_t column = x / 4U;
    size_t global_row = y / 4U;
    size_t row = global_row % 16U;
    size_t mi_columns = ((state->width + 7U) / 8U) * 2U;
    size_t mi_rows = ((state->height + 7U) / 8U) * 2U;
    size_t index;
    for (index = column; index < column + 2U && index < mi_columns; ++index) {
        state->coeff_above[index] = value;
    }
    for (index = row;
         index < row + 2U && global_row + index - row < mi_rows;
         ++index) {
        state->coeff_left[index] = value;
    }
}

static EncStatus write_m3_leaf_tail(
    EncM3TileState *state, size_t block_x, size_t block_y,
    size_t block_width, size_t block_height, uint8_t mode);

static EncStatus write_m3_leaf(
    EncM3TileState *state, size_t block_x, size_t block_y,
    size_t block_width, size_t block_height) {
    size_t block_size_group =
        block_width == block_height
            ? (block_width == 16U ? 4U : 2U) : 3U;
    size_t tx_size_group =
        block_width == block_height
            ? (block_width == 16U ? 3U : 1U) : 2U;
    uint32_t packed_mode = m3_leaf_mode(
        state, block_x, block_y, block_width, block_height);
    uint8_t mode = (uint8_t)(packed_mode & 63U);
    EncStatus status;
    if (packed_mode == UINT32_MAX) return ENC_INVALID_ARGUMENT;
    status = write_m3_intra_mode(
        state->writer, state->cdfs, block_width, block_height,
        block_size_group, mode,
        (uint8_t)((packed_mode >> 6U) & 63U),
        (uint8_t)((packed_mode >> 12U) & 63U), (EncMrl){0});
    if (status != ENC_OK) return status;
    if (enc_range_writer_symbol(
            state->writer,
            block_width != 8U || block_height != 8U ? 1U : 0U,
            enc_syntax_tx_do_partition_cdf(
                state->cdfs, 0U, 0U, tx_size_group),
            2U, 1) != ENC_OK) {
        return enc_range_writer_status(state->writer);
    }
    status = write_m3_leaf_tail(
        state, block_x, block_y, block_width, block_height, mode);
    if (status != ENC_OK || !state->has_chroma) return status;
    if (enc_range_writer_symbol(
            state->writer, 0U, enc_syntax_is_cfl_cdf(state->cdfs, 0U),
            2U, 1) != ENC_OK ||
        enc_range_writer_symbol(
            state->writer, 0U, enc_syntax_uv_mode_cdf(state->cdfs, 0U),
            8U, 1) != ENC_OK ||
        write_m3_chroma_dc_coeff(
            state->writer, state->cdfs, state->u_level,
            block_width == 8U ? 0U : 1U,
            block_width == 8U ? 0U : 2U,
            6U, 0U, state->q_context, 0) != ENC_OK ||
        write_m3_chroma_dc_coeff(
            state->writer, state->cdfs, state->v_level,
            block_width == 8U ? 0U : 1U,
            block_width == 8U ? 0U : 2U,
            (block_width == 8U ? 0U : 3U) +
                (state->u_level != 0 ? 6U : 0U),
            0U, state->q_context, 1) != ENC_OK) {
        return enc_range_writer_status(state->writer);
    }
    return ENC_OK;
}

static EncStatus write_m3_large_leaf(
        EncM3TileState *state, size_t block_x, size_t block_y,
        size_t block_width, size_t block_height) {
        size_t block_size_group =
            block_width == block_height
                ? (block_width == 16U ? 4U : 2U) : 3U;
        size_t tx_size_group =
            block_width == block_height
                ? (block_width == 16U ? 3U : 1U) : 2U;
        size_t tx_y;
        size_t tx_x;
        uint32_t packed_mode = m3_leaf_mode(
            state, block_x, block_y, block_width, block_height);
        uint8_t mode = (uint8_t)(packed_mode & 63U);
        EncStatus status;
        if (packed_mode == UINT32_MAX) return ENC_INVALID_ARGUMENT;
        status = write_m3_intra_mode(
            state->writer, state->cdfs, block_width, block_height,
            block_size_group, mode,
            (uint8_t)((packed_mode >> 6U) & 63U),
            (uint8_t)((packed_mode >> 12U) & 63U), (EncMrl){0});
        if (status != ENC_OK) return status;
        if (enc_range_writer_symbol(
                state->writer,
                block_width != 8U || block_height != 8U ? 1U : 0U,
                enc_syntax_tx_do_partition_cdf(
                    state->cdfs, 0U, 0U, tx_size_group),
                2U, 1) != ENC_OK) {
            return enc_range_writer_status(state->writer);
        }
        if ((block_width != 8U || block_height != 8U) &&
            enc_range_writer_symbol(
                state->writer,
                block_width == block_height ? 0U :
                block_width == 8U ? 1U : 2U,
                enc_syntax_tx_partition_type_cdf(
                    state->cdfs, 0U, 0U,
                    block_width == block_height ? 3U :
                    block_width == 8U ? 1U : 2U),
                7U, 1) != ENC_OK) {
            return enc_range_writer_status(state->writer);
        }
        for (tx_y = 0U; tx_y < block_height; tx_y += 8U) {
            for (tx_x = 0U; tx_x < block_width; tx_x += 8U) {
                const int16_t *block_levels =
                    m3_block_levels(state, state->level_index++);
                size_t skip_context;
                size_t sign_context;
                m3_coeff_context(
                    state, block_x + tx_x, block_y + tx_y,
                    block_width, block_height, &skip_context, &sign_context);
                status = state->levels_per_block == 1U
                    ? write_m3_dc_coeff(
                          state->writer, state->cdfs, block_levels[0],
                          skip_context, sign_context, state->q_context)
                    : write_ac8x8_coeff(
                          state->writer, state->cdfs, block_levels,
                          skip_context, sign_context, state->q_context,
                          mode == 4U ? 0 : state->secondary_tx_cdf);
                if (status != ENC_OK) return status;
                m3_commit_coeff_context(
                    state, block_x + tx_x, block_y + tx_y,
                    m3_cul_level(block_levels, state->levels_per_block));
            }
        }
        return ENC_OK;
    }

    static int m3_forced_axis(
        size_t mi_rows, size_t mi_columns, size_t row, size_t column,
        size_t width, size_t height) {
        int has_rows = row + height / 2U < mi_rows;
        int has_columns = column + width / 2U < mi_columns;
        if (has_rows && has_columns) return 0;
        if (width == height) {
            return has_rows && !has_columns ? 2 : 1;
        }
        if (height > width) {
            if (!has_rows) return 1;
            if (!has_columns && width >= 4U &&
                column + width / 4U >= mi_columns) return 1;
        } else {
            if (!has_columns) return 2;
            if (!has_rows && height >= 4U &&
                row + height / 4U >= mi_rows) return 2;
        }
        return 0;
    }

    static int m3_partial_boundary_axis(
        size_t mi_rows, size_t mi_columns, size_t row, size_t column,
        size_t width, size_t height) {
        int has_rows = row + height / 2U < mi_rows;
        int has_columns = column + width / 2U < mi_columns;
        if (height > width && has_rows && !has_columns) return 2;
        if (width > height && !has_rows && has_columns) return 1;
        return 0;
    }

    static void m3_partition_contexts(
        EncM3TileState *state, size_t row, size_t column,
        size_t width, size_t height, int axis,
        size_t *split_context, size_t *rect_context,
        size_t *extension_context) {
        size_t split_adjust =
            width >= 16U || height >= 16U
                ? (width >= 8U || height >= 8U ? 3U : 2U) : 1U;
        size_t rect_adjust;
        size_t left_index = row % 16U;
        size_t left_smaller =
            m3_context_bit(state->partition_left[left_index], height, 1U);
        size_t above_smaller =
            m3_context_bit(state->partition_above[column], width, 1U);
        size_t first;
        size_t second;
        if (width == height) {
            split_adjust = width == 16U ? 3U :
                           width == 8U ? 2U :
                           width == 4U ? 1U : 0U;
            rect_adjust = width == 16U ? 6U : width == 8U ? 3U : 0U;
        } else if (height > width) {
            split_adjust = height == 16U ? 3U : height == 8U ? 2U : 1U;
            rect_adjust = width == 8U ? 4U :
                          width == 4U || width == 2U ? 1U : 0U;
        } else {
            split_adjust = width == 16U ? 3U : width == 8U ? 2U : 1U;
            rect_adjust = height == 8U ? 5U :
                          height == 4U || height == 2U ? 2U : 0U;
        }
        if (width == 2U && height == 8U) {
            split_adjust = 12U;
            rect_adjust = 13U;
        } else if (width == 8U && height == 2U) {
            split_adjust = 13U;
            rect_adjust = 14U;
        }
        if (axis == 1) {
            first = m3_context_bit(
                state->partition_left[left_index], height, 2U);
            second = m3_context_bit(
                state->partition_left[
                    (left_index + height / 2U) % 16U], height, 2U);
        } else {
            first = m3_context_bit(
                state->partition_above[column], width, 2U);
            second = m3_context_bit(
                state->partition_above[column + width / 2U], width, 2U);
        }
        *split_context = split_adjust * 4U + left_smaller * 2U + above_smaller;
        *rect_context = rect_adjust * 4U + left_smaller * 2U + above_smaller;
        *extension_context = split_adjust * 4U + first * 2U + second;
    }

    static int m3_extension_allowed(
        size_t width, size_t height, int axis) {
        size_t pixel_width = width * 4U;
        size_t pixel_height = height * 4U;
        if (pixel_width <= 8U && pixel_height <= 8U) return 0;
        if ((pixel_width == 16U && pixel_height == 8U && axis == 1) ||
            (pixel_width == 8U && pixel_height == 16U && axis == 2) ||
            (pixel_width == 32U && pixel_height == 8U && axis == 1) ||
            (pixel_width == 8U && pixel_height == 32U && axis == 2) ||
            (pixel_width == 64U && pixel_height == 16U && axis == 1) ||
            (pixel_width == 16U && pixel_height == 64U && axis == 2)) {
            return 0;
        }
        return 1;
    }

    static void m3_commit_partition(
        EncM3TileState *state, size_t row, size_t column,
        size_t width, size_t height) {
        size_t index;
        size_t left_index = row % 16U;
        for (index = column;
             index < column + width && index < ENC_M3_MAX_MI_COLUMNS;
             ++index) {
            state->partition_above[index] = (uint8_t)(64U - width);
        }
        for (index = left_index;
             index < left_index + height && index < 16U;
             ++index) {
            state->partition_left[index] = (uint8_t)(64U - height);
        }
    }

    static EncStatus write_m3_large_partition(
        EncM3TileState *state, size_t row, size_t column,
        size_t width, size_t height) {
        size_t mi_columns = ((state->width + 7U) / 8U) * 2U;
        size_t mi_rows = ((state->height + 7U) / 8U) * 2U;
        int forced;
        int boundary;
        int axis;
        size_t split_context;
        size_t rect_context;
        size_t extension_context;
        EncStatus status;
        if (row >= mi_rows || column >= mi_columns) return ENC_OK;
        forced = m3_forced_axis(
            mi_rows, mi_columns, row, column, width, height);
        if (forced != 0) {
            if (forced == 1) {
                status = write_m3_large_partition(
                    state, row, column, width, height / 2U);
                if (status != ENC_OK) return status;
                return write_m3_large_partition(
                    state, row + height / 2U, column, width, height / 2U);
            }
            status = write_m3_large_partition(
                state, row, column, width / 2U, height);
            if (status != ENC_OK) return status;
            return write_m3_large_partition(
                state, row, column + width / 2U, width / 2U, height);
        }
        if (width <= 4U && height <= 4U) {
            m3_partition_contexts(
                state, row, column, width, height, 1,
                &split_context, &rect_context, &extension_context);
            if (enc_range_writer_symbol(
                    state->writer, 0U,
                    enc_syntax_do_split_cdf(state->cdfs, 0U, split_context),
                    2U, 1) != ENC_OK) {
                return enc_range_writer_status(state->writer);
            }
            status = write_m3_large_leaf(
                state, column * 4U, row * 4U, width * 4U, height * 4U);
            if (status == ENC_OK) {
                m3_commit_partition(state, row, column, width, height);
            }
            return status;
        }
        boundary = m3_partial_boundary_axis(
            mi_rows, mi_columns, row, column, width, height);
        axis = height >= width ? 1 : 2;
        m3_partition_contexts(
            state, row, column, width, height, axis,
            &split_context, &rect_context, &extension_context);
        if (boundary == 0 &&
            enc_range_writer_symbol(
                state->writer, 1U,
                enc_syntax_do_split_cdf(state->cdfs, 0U, split_context),
                2U, 1) != ENC_OK) {
            return enc_range_writer_status(state->writer);
        }
        if (enc_range_writer_symbol(
                state->writer, axis == 1 ? 0U : 1U,
                enc_syntax_rect_type_cdf(state->cdfs, 0U, rect_context),
                2U, 1) != ENC_OK) {
            return enc_range_writer_status(state->writer);
        }
        if (m3_extension_allowed(width, height, axis) &&
            enc_range_writer_symbol(
                state->writer, 0U,
                enc_syntax_do_ext_partition_cdf(
                    state->cdfs, 0U, extension_context),
                2U, 1) != ENC_OK) {
            return enc_range_writer_status(state->writer);
        }
        if (axis == 1) {
            status = write_m3_large_partition(
                state, row, column, width, height / 2U);
            if (status != ENC_OK) return status;
            return write_m3_large_partition(
                state, row + height / 2U, column, width, height / 2U);
        }
        status = write_m3_large_partition(
            state, row, column, width / 2U, height);
        if (status != ENC_OK) return status;
        return write_m3_large_partition(
            state, row, column + width / 2U, width / 2U, height);
}

#define ENC_AC8X8_RD_TRANSACTION_BYTES 1024U

typedef struct {
    EncRangeWriter writer;
    EncSyntaxCdfs cdfs;
    uint16_t secondary_tx_cdf[8U];
    EncM3TileState state;
    EncAc8x8RdLeafSearch search;
    EncPartitionRdLeafSearch partition_search;
    EncRdSplitSearch choose_split;
    void *opaque;
    int vertical_root;
} EncAc8x8RdTile;

typedef struct {
    EncAc8x8RdTile *tile;
    EncRangeWriter writer;
    /* FSC can adapt a base, range and sign row per coefficient. */
    EncCdfChange changes[4U * (3U * 64U + 6U) + 32U];
    EncM3TileState state;
    uint8_t bytes[ENC_AC8X8_RD_TRANSACTION_BYTES];
    size_t tail_offset;
    size_t byte_offset;
    size_t byte_count;
    uint8_t tail_byte;
    int tail_saved;
    size_t block_x;
    size_t block_y;
    size_t block_width;
    size_t block_height;
} EncAc8x8RdTransaction;

static EncStatus m3_rd_write_leaf(
    EncM3TileState *state, uint8_t token,
    const int16_t *levels, size_t transform_count, uint16_t shape,
    size_t block_x, size_t block_y,
    size_t block_width, size_t block_height, EncTxRate *prefix) {
    size_t block_size_group =
        block_width == block_height
            ? (block_width == 16U ? 4U : 2U) : 3U;
    size_t tx_size_group =
        block_width == block_height
            ? (block_width == 16U ? 3U : 1U) : 2U;
    uint32_t packed_mode;
    size_t tx = 0U;
    size_t tx_y;
    size_t tx_x;
    uint16_t packed_shape = shape;
    int fsc = (shape & ENC_RD_IDENTITY) != 0;
    shape &= ENC_RD_LAYOUT_MASK;
    if ((fsc && packed_shape != ENC_RD_IDENTITY) ||
        ((shape == 1U || shape == ENC_RD_ADST8) && packed_shape != shape)) {
        return ENC_INVALID_ARGUMENT;
    }
    int single = shape == 1U && transform_count > 1U;
    EncStatus status;
    if ((shape == 1U && !single) ||
        transform_count != (block_width / 8U) * (block_height / 8U) ||
        transform_count == 0U || transform_count > 4U) {
        return ENC_INVALID_ARGUMENT;
    }
    unsigned int line = enc_directional_line(token);
    EncMrl mrl = {.line = line, .blend = shape == ENC_RD_BLEND8, .fsc = fsc};
    if (line > 3U || (!line && mrl.blend) || (line && fsc)) return ENC_INVALID_ARGUMENT;
    size_t column = block_x / 4U;
    size_t row = (block_y / 4U) % 16U;
    /* add_neighbor takes the first two available positions in this SB row.
     * At a border both can lie on the same edge. */
    uint8_t first = block_x ? state->mode_left[row + block_height / 4U - 1U] :
                    row ? state->mode_above[column] : 0;
    uint8_t second = row ? state->mode_above[column + block_width / 4U - 1U] :
                     block_x ? state->mode_left[row] : 0;
    /* The top two bits hold mutually exclusive line, blend and FSC usage. */
    first >>= 6;
    second >>= 6;
    mrl.context = (first == 1 || first == 2) + (second == 1 || second == 2);
    mrl.blend_context = (first == 2) + (second == 2);
    mrl.fsc_context = (first == 3) + (second == 3);
    packed_mode = m3_commit_leaf_mode(
        state, (uint8_t)(token - line * ENC_DIRECTIONAL_COUNT),
        block_x, block_y, block_width, block_height);
    if (packed_mode == UINT32_MAX) return ENC_INVALID_ARGUMENT;
    if (line || fsc) {
        uint8_t usage = fsc ? 192U : mrl.blend ? 128U : 64U;
        for (size_t i = 0; i < block_width / 4U; ++i) state->mode_above[column + i] |= usage;
        for (size_t i = 0; i < block_height / 4U; ++i) state->mode_left[row + i] |= usage;
    }
    status = write_m3_intra_mode(
        state->writer, state->cdfs, block_width, block_height,
        block_size_group, (uint8_t)(packed_mode & 63U),
        (uint8_t)((packed_mode >> 6U) & 63U),
        (uint8_t)((packed_mode >> 12U) & 63U), mrl);
    if (status != ENC_OK) return status;
    if (enc_range_writer_symbol(
            state->writer,
            single ? 0U :
                block_width != 8U || block_height != 8U ? 1U : 0U,
            enc_syntax_tx_do_partition_cdf(
                state->cdfs, fsc, 0U, tx_size_group),
            2U, 1) != ENC_OK) {
        return enc_range_writer_status(state->writer);
    }
    if (!single && (block_width != 8U || block_height != 8U) &&
        enc_range_writer_symbol(
            state->writer,
            block_width == block_height ? 0U :
            block_width == 8U ? 1U : 2U,
            enc_syntax_tx_partition_type_cdf(
                state->cdfs, fsc, 0U,
                block_width == block_height ? 3U :
                block_width == 8U ? 1U : 2U),
            7U, 1) != ENC_OK) {
        return enc_range_writer_status(state->writer);
    }
    if (single) {
        size_t skip_context;
        size_t sign_context;
        size_t column = block_x / 4U;
        size_t row = (block_y / 4U) % 16U;
        size_t index;
        uint8_t value;
        m3_large_coeff_context(
            state, block_x, block_y, block_width, block_height,
            &skip_context, &sign_context);
        uint16_t *secondary = block_width == block_height ?
            state->cdfs->secondary_tx16 : state->secondary_tx_cdf;
        status = write_large_coeff(
            state->writer, state->cdfs, levels, skip_context,
            sign_context, state->q_context, block_width, block_height,
            (packed_mode & 63U) == 4U ? 0 : secondary);
        if (status != ENC_OK) return status;
        value = m3_cul_level(levels, block_width * block_height);
        for (index = column;
             index < column + block_width / 4U && index < ENC_M3_MAX_MI_COLUMNS;
             ++index) {
            state->coeff_above[index] = value;
        }
        for (index = row; index < row + block_height / 4U && index < 16U; ++index) {
            state->coeff_left[index] = value;
        }
        state->level_index += transform_count;
        return ENC_OK;
    }
    for (tx_y = 0U; tx_y < block_height; tx_y += 8U) {
        for (tx_x = 0U; tx_x < block_width; tx_x += 8U) {
            size_t skip_context;
            size_t sign_context;
            m3_coeff_context(
                state, block_x + tx_x, block_y + tx_y,
                block_width, block_height, &skip_context, &sign_context);
            unsigned int tx_token = enc_rd_tx_token(packed_shape, tx);
            if (tx_token > 6U) return ENC_INVALID_ARGUMENT;
            if (prefix && tx == prefix->tx) {
                if (tx_token || fsc) return ENC_INVALID_ARGUMENT;
                prefix->skip = skip_context;
                prefix->sign = sign_context;
                prefix->q_context = state->q_context;
                prefix->secondary = (packed_mode & 63U) == 4U ? 0 : state->secondary_tx_cdf;
                prefix->cdfs = state->cdfs;
                return ENC_OK;
            }
            int axis = (packed_mode & 63U) == 4U && tx_token >= 4U;
            int16_t transposed[64];
            const int16_t *coeff = levels + tx * 64U;
            if (axis) {
                /* EOB=1 infers DCT_DCT, including the DC base-range context. */
                size_t last = 63;
                while (last && !coeff[last]) --last;
                if (!last) axis = 0;
            }
            if (axis && tx_token != 4U) {
                for (size_t i = 0; i < 64; ++i) transposed[i] = coeff[i % 8 * 8 + i / 8];
                coeff = transposed;
            }
            status = write_luma_tx_coeff(
                state->writer, state->cdfs, coeff, skip_context,
                sign_context, state->q_context,
                (packed_mode & 63U) == 4U ? 0 : state->secondary_tx_cdf,
                tx_token, 64U, fsc ? SCAN_FSC : axis ? SCAN_AXIS : SCAN_DIAGONAL);
            if (status != ENC_OK) return status;
            m3_commit_coeff_context(
                state, block_x + tx_x, block_y + tx_y,
                m3_cul_level(levels + tx * 64U, 64U));
            ++tx;
            ++state->level_index;
        }
    }
    return ENC_OK;
}

EncStatus enc_rd_tx_prefix(void *transaction, uint8_t mode, uint16_t shape,
    const int16_t *levels, size_t tx, EncTxRate *prefix) {
    EncAc8x8RdTransaction *trial = transaction;
    if (!trial || !trial->tile || !levels || !prefix || shape == 1U) return ENC_INVALID_ARGUMENT;
    size_t count = trial->block_width * trial->block_height / 64U;
    if (tx >= count) return ENC_INVALID_ARGUMENT;
    /* Replay the header and preceding transforms on a private writer.
     * Only the shared probability rows need rollback. */
    EncM3TileState *state = &trial->state;
    EncStatus status = enc_memory_copy(state, sizeof(*state), &trial->tile->state, sizeof(*state));
    if (status != ENC_OK) return status;
    prefix->tx = tx;
    prefix->writer = trial->tile->writer;
    prefix->writer.data = trial->bytes;
    prefix->writer.capacity = sizeof(trial->bytes);
    prefix->writer.position = 0;
    prefix->writer.changes = trial->changes;
    prefix->writer.change_capacity = sizeof(trial->changes) / sizeof(trial->changes[0]);
    prefix->writer.change_count = 0;
    state->writer = &prefix->writer;
    status = m3_rd_write_leaf(state, mode, levels, count, shape,
        trial->block_x, trial->block_y, trial->block_width, trial->block_height, prefix);
    if (status != ENC_OK) enc_range_writer_undo_cdfs(&prefix->writer);
    return status;
}

/* Fractional log2 of a normalized [32768,65535] interval. Two paths with
 * the same integer tell can leave very different room for the next symbol. */
static unsigned int log_range_q4(uint32_t range) {
    uint32_t x = range << 16;
    unsigned int fraction = 0;
    for (unsigned int i = 0; i < 4; ++i) {
        uint64_t squared = ((uint64_t)x * x) >> 31;
        unsigned int bit = (unsigned int)(squared >> 32);
        x = (uint32_t)(squared >> bit);
        fraction = fraction * 2U + bit;
    }
    return fraction;
}

uint32_t enc_rd_prefix_q4(const void *transaction) {
    const EncAc8x8RdTransaction *trial = transaction;
    const EncRangeWriter *writer = &trial->tile->writer;
    return (uint32_t)(enc_range_writer_tell(writer) * 16U - log_range_q4(writer->range));
}

EncStatus enc_rd_tx_rate_q4(const EncTxRate *prefix, const int16_t levels[64], size_t *rate) {
    if (!prefix || !prefix->cdfs || !levels || !rate) return ENC_INVALID_ARGUMENT;
    EncCdfChange changes[2U * 64U + 6U];
    EncRangeWriter counter = prefix->writer;
    counter.tell_only = 1;
    counter.changes = changes;
    counter.change_capacity = sizeof(changes) / sizeof(changes[0]);
    counter.change_count = 0;
    EncStatus status = write_luma_tx_coeff(&counter, prefix->cdfs, levels,
        prefix->skip, prefix->sign, prefix->q_context, prefix->secondary, 0U, 64U, SCAN_DIAGONAL);
    enc_range_writer_undo_cdfs(&counter);
    if (status != ENC_OK) return status;
    size_t start = enc_range_writer_tell(&prefix->writer);
    size_t end = enc_range_writer_tell(&counter);
    if (!start || end < start) return ENC_OVERFLOW;
    *rate = (end - start) * 16U + log_range_q4(prefix->writer.range) -
            log_range_q4(counter.range);
    return ENC_OK;
}

static void m3_rd_copy_bytes(
    uint8_t *destination, const uint8_t *source, size_t size) {
    size_t index;
    for (index = 0U; index < size; ++index) destination[index] = source[index];
}

static EncStatus m3_rd_begin_trial(EncAc8x8RdTransaction *trial) {
    EncAc8x8RdTile *tile = trial->tile;
    size_t start;
    size_t available;
    start = tile->writer.position;
    if (start > tile->writer.capacity) return ENC_INVALID_ARGUMENT;
    trial->byte_offset = start == 0U ? 0U : start - 1U;
    available = tile->writer.capacity - trial->byte_offset;
    trial->byte_count = available < ENC_AC8X8_RD_TRANSACTION_BYTES
        ? available : ENC_AC8X8_RD_TRANSACTION_BYTES;
    m3_rd_copy_bytes(
        trial->bytes, tile->writer.data + trial->byte_offset,
        trial->byte_count);
    trial->writer = tile->writer;
    if (enc_memory_copy(
            &trial->state, sizeof(trial->state),
            &tile->state, sizeof(tile->state)) != ENC_OK) {
        return ENC_INVALID_ARGUMENT;
    }
    tile->writer.changes = trial->changes;
    /* A child mode trial owns a separate journal from the enclosing split. */
    tile->writer.change_count = 0U;
    tile->writer.change_capacity = sizeof(trial->changes) / sizeof(trial->changes[0U]);
    tile->writer.capacity = trial->byte_offset + trial->byte_count;
    trial->tail_saved = 0;
    return ENC_OK;
}

static EncStatus m3_rd_end_trial(
    EncAc8x8RdTransaction *trial, EncStatus status, size_t *tell_bits) {
    EncAc8x8RdTile *tile = trial->tile;
    if (status == ENC_OK) {
        size_t tell = enc_range_writer_tell(&tile->writer);
        if (tell == 0U) {
            status = ENC_OVERFLOW;
        } else {
            trial->tail_offset = (tell - 1U) >> 3U;
            if (trial->tail_offset < trial->byte_offset ||
                trial->tail_offset >=
                    trial->byte_offset + trial->byte_count) {
                if (trial->tail_offset >= tile->writer.capacity) {
                    status = ENC_OUT_OF_SPACE;
                } else {
                    trial->tail_byte =
                        tile->writer.data[trial->tail_offset];
                    trial->tail_saved = 1;
                }
            }
        }
    }
    if (status == ENC_OK) {
        status = enc_range_writer_finish(&tile->writer);
    }
    if (status == ENC_OK) {
        size_t bytes = enc_range_writer_bytes_used(&tile->writer);
        if (bytes > SIZE_MAX / 8U) status = ENC_OVERFLOW;
        else *tell_bits = bytes * 8U;
    }
    m3_rd_copy_bytes(
        tile->writer.data + trial->byte_offset,
        trial->bytes, trial->byte_count);
    if (trial->tail_saved) {
        tile->writer.data[trial->tail_offset] = trial->tail_byte;
    }
    enc_range_writer_undo_cdfs(&tile->writer);
    tile->writer = trial->writer;
    if (enc_memory_copy(
            &tile->state, sizeof(tile->state),
            &trial->state, sizeof(trial->state)) != ENC_OK) {
        return ENC_INVALID_ARGUMENT;
    }
    tile->state.writer = &tile->writer;
    tile->state.cdfs = &tile->cdfs;
    tile->state.secondary_tx_cdf = tile->secondary_tx_cdf;
    return status;
}

static EncStatus m3_rd_transaction_trial(
    void *transaction, uint8_t mode,
    const int16_t *levels, size_t transform_count, uint16_t shape,
    size_t *tell_bits) {
    EncAc8x8RdTransaction *trial = (EncAc8x8RdTransaction *)transaction;
    EncStatus status;
    if (!trial || !trial->tile || !levels || !tell_bits) return ENC_INVALID_ARGUMENT;
    status = m3_rd_begin_trial(trial);
    if (status != ENC_OK) return status;
    status = m3_rd_write_leaf(
        &trial->tile->state, mode, levels, transform_count, shape,
        trial->block_x, trial->block_y, trial->block_width, trial->block_height, 0);
    return m3_rd_end_trial(trial, status, tell_bits);
}

int enc_ac8x8_rd_smooth_edge(const void *transaction) {
    const EncAc8x8RdTransaction *trial = transaction;
    const EncM3TileState *state = &trial->tile->state;
    /* Unlike get_joint_mode, the filter uses the neighbors at the start
     * of the prediction block, even for its later transforms. */
    uint8_t left = trial->block_x ? state->mode_left[(trial->block_y / 4U) % 16U] : 0;
    uint8_t above = trial->block_y ? state->mode_above[trial->block_x / 4U] : 0;
    left &= 63U;
    above &= 63U;
    return (left >= 1U && left <= 3U) || (above >= 1U && above <= 3U);
}

EncStatus enc_ac8x8_rd_transaction_trial(
    void *transaction, uint8_t mode,
    const int16_t *levels, size_t transform_count,
    size_t *tell_bits) {
    return m3_rd_transaction_trial(
        transaction, mode, levels, transform_count, 0U, tell_bits);
}

EncStatus enc_partition_rd_transaction_trial(
    void *transaction, uint8_t mode, uint16_t shape,
    int16_t levels[4U][64U], size_t *tell_bits) {
    EncAc8x8RdTransaction *trial =
        (EncAc8x8RdTransaction *)transaction;
    size_t transform_count;
    if (trial == 0) return ENC_INVALID_ARGUMENT;
    transform_count =
        (trial->block_width / 8U) * (trial->block_height / 8U);
    return m3_rd_transaction_trial(
        transaction, mode, &levels[0U][0U],
        transform_count, shape, tell_bits);
}

static EncStatus m3_rd_select_and_write(
    EncAc8x8RdTile *tile,
    size_t block_x, size_t block_y,
    size_t block_width, size_t block_height) {
    EncAc8x8RdTransaction transaction;
    int16_t levels[4U][64U] = {{0}};
    uint8_t mode = 0U;
    uint16_t shape = 0U;
    size_t transform_count = (block_width / 8U) * (block_height / 8U);
    size_t tx;
    size_t coefficient;
    EncStatus status;
    if (transform_count == 0U || transform_count > 4U) {
        return ENC_INVALID_ARGUMENT;
    }
    transaction.tile = tile;
    transaction.block_x = block_x;
    transaction.block_y = block_y;
    transaction.block_width = block_width;
    transaction.block_height = block_height;
    status = tile->partition_search != 0
        ? tile->partition_search(
              tile->opaque, &transaction, block_x, block_y,
              block_width, block_height, &mode, &shape, levels)
        : tile->search(
              tile->opaque, &transaction, block_x, block_y,
              block_width, block_height, &mode, levels);
    if (status != ENC_OK) return status;
    if (shape == 1U && transform_count == 1U) {
        return ENC_INVALID_ARGUMENT;
    }
    for (tx = transform_count; tx < 4U; ++tx) {
        for (coefficient = 0U; coefficient < 64U; ++coefficient) {
            if (levels[tx][coefficient] != 0) return ENC_INVALID_ARGUMENT;
        }
    }
    return m3_rd_write_leaf(
        &tile->state, mode, &levels[0U][0U], transform_count,
        shape,
        block_x, block_y, block_width, block_height, 0);
}

static EncStatus m3_rd_large_partition_axis(
    EncAc8x8RdTile *tile, size_t row, size_t column,
    size_t width, size_t height, int axis);

/* A whole superblock can adapt more rows than the leaf rollback journal
 * holds. Use a private copy of the live tile and write only its suffix. */
static EncStatus m3_rd_upper_trial(const EncAc8x8RdTransaction *trial,
    void *opaque, uint8_t axis, size_t *tell_bits) {
    EncAc8x8RdTile tile;
    uint8_t bytes[64U * 128U] = {0};
    EncStatus status = enc_memory_copy(&tile, sizeof(tile), trial->tile, sizeof(tile));
    if (status != ENC_OK) return status;
    tile.opaque = opaque;
    tile.state.writer = &tile.writer;
    tile.state.cdfs = &tile.cdfs;
    tile.state.secondary_tx_cdf = tile.secondary_tx_cdf;
    size_t start = tile.writer.position;
    if (tile.writer.symbols_out < start) return ENC_INVALID_ARGUMENT;
    tile.writer.data = bytes;
    tile.writer.capacity = sizeof(bytes);
    tile.writer.position = 0;
    tile.writer.symbols_out -= start;
    tile.writer.changes = 0;
    tile.writer.change_count = tile.writer.change_capacity = 0;
    status = m3_rd_large_partition_axis(&tile, trial->block_y / 4U, trial->block_x / 4U,
        trial->block_width / 4U, trial->block_height / 4U, axis);
    if (status != ENC_OK) return status;
    status = enc_range_writer_finish(&tile.writer);
    if (status != ENC_OK) return status;
    *tell_bits = (start + enc_range_writer_bytes_used(&tile.writer)) * 8U;
    return ENC_OK;
}

EncStatus enc_rect_rd_trial(
    void *transaction, void *trial_state, uint8_t axis, size_t *tell_bits) {
    EncAc8x8RdTransaction *trial = transaction;
    void *saved;
    EncStatus status;
    if (!trial || !trial->tile || !trial_state || !tell_bits ||
        (axis && (!(axis & ENC_PRED_AXIS) || (axis & ENC_PRED_AXIS) > ENC_PRED_VERTICAL)))
        return ENC_INVALID_ARGUMENT;
    unsigned int flags = axis & ~ENC_PRED_AXIS;
    size_t w = trial->block_width, h = trial->block_height;
    if (w == 64U && h == 64U && !flags)
        return m3_rd_upper_trial(trial, trial_state, axis, tell_bits);
    if ((w == 64U && h == 32U) || (w == 32U && h == 64U)) {
        unsigned int direction = w > h ? ENC_PRED_VERTICAL : ENC_PRED_HORIZONTAL;
        if (axis && ((axis & ENC_PRED_AXIS) != direction ||
                     (flags != ENC_PRED_FOUR_A && flags != ENC_PRED_FOUR_B)))
            return ENC_INVALID_ARGUMENT;
        return m3_rd_upper_trial(trial, trial_state, axis, tell_bits);
    }
    if (w != h || (w != 16U && w != 32U)) return ENC_INVALID_ARGUMENT;
    size_t units = w / 4U;
    if (units == 4U ? flags >= ENC_PRED_THREE : flags && flags != ENC_PRED_THREE)
        return ENC_INVALID_ARGUMENT;
    status = m3_rd_begin_trial(trial);
    if (status != ENC_OK) return status;
    saved = trial->tile->opaque;
    trial->tile->opaque = trial_state;
    status = m3_rd_large_partition_axis(
        trial->tile, trial->block_y / 4U, trial->block_x / 4U, units, units, axis);
    trial->tile->opaque = saved;
    return m3_rd_end_trial(trial, status, tell_bits);
}

static EncStatus m3_rd_choose_split(
    EncAc8x8RdTile *tile, size_t row, size_t column,
    size_t width, size_t height, uint8_t *axis) {
    EncAc8x8RdTransaction trial;
    trial.tile = tile;
    trial.block_x = column * 4U;
    trial.block_y = row * 4U;
    trial.block_width = width;
    trial.block_height = height;
    return tile->choose_split(tile->opaque, &trial, trial.block_x, trial.block_y,
                              width, height, axis);
}

static EncStatus m3_rd_large_partition(
    EncAc8x8RdTile *tile, size_t row, size_t column,
    size_t width, size_t height) {
    uint8_t axis = ENC_PRED_KEEP;
    if (tile->choose_split && width >= 4U && height >= 4U &&
        (column + width) * 4U <= tile->state.width &&
        (row + height) * 4U <= tile->state.height) {
        EncStatus status = width == height || (width >= 8U && height >= 8U)
            ? m3_rd_choose_split(tile, row, column, width * 4U, height * 4U, &axis)
            : tile->choose_split(tile->opaque, 0, column * 4U, row * 4U,
                                 width * 4U, height * 4U, &axis);
        if (status != ENC_OK) return status;
        if (axis && (!(axis & ENC_PRED_AXIS) || (axis & ENC_PRED_AXIS) > ENC_PRED_VERTICAL)) {
            return ENC_INVALID_ARGUMENT;
        }
    }
    if (width == 16U && height == 16U) tile->vertical_root = axis == ENC_PRED_VERTICAL;
    return m3_rd_large_partition_axis(tile, row, column, width, height, axis);
}

static EncStatus m3_rd_large_partition_axis(
    EncAc8x8RdTile *tile, size_t row, size_t column,
    size_t width, size_t height, int axis) {
    EncM3TileState *state = &tile->state;
    size_t mi_columns = ((state->width + 7U) / 8U) * 2U;
    size_t mi_rows = ((state->height + 7U) / 8U) * 2U;
    int forced;
    int boundary;
    size_t split_context;
    size_t rect_context;
    size_t extension_context;
    EncStatus status;
    int flags = axis & ~ENC_PRED_AXIS;
    axis &= ENC_PRED_AXIS;
    if (row >= mi_rows || column >= mi_columns) return ENC_OK;
    forced = m3_forced_axis(mi_rows, mi_columns, row, column, width, height);
    if (forced != 0) {
        if (forced == 1) {
            status = m3_rd_large_partition(
                tile, row, column, width, height / 2U);
            if (status != ENC_OK) return status;
            return m3_rd_large_partition(
                tile, row + height / 2U, column, width, height / 2U);
        }
        status = m3_rd_large_partition(tile, row, column, width / 2U, height);
        if (status != ENC_OK) return status;
        return m3_rd_large_partition(
            tile, row, column + width / 2U, width / 2U, height);
    }
    if (width <= 4U && height <= 4U && axis == ENC_PRED_KEEP) {
        m3_partition_contexts(
            state, row, column, width, height, 1,
            &split_context, &rect_context, &extension_context);
        if (enc_range_writer_symbol(
                state->writer, 0U,
                enc_syntax_do_split_cdf(state->cdfs, 0U, split_context),
                2U, 1) != ENC_OK) {
            return enc_range_writer_status(state->writer);
        }
        status = m3_rd_select_and_write(
            tile, column * 4U, row * 4U, width * 4U, height * 4U);
        if (status == ENC_OK) {
            m3_commit_partition(state, row, column, width, height);
        }
        return status;
    }
    boundary = m3_partial_boundary_axis(
        mi_rows, mi_columns, row, column, width, height);
    if (axis == ENC_PRED_KEEP) axis = height >= width ? 1 : 2;
    m3_partition_contexts(
        state, row, column, width, height, axis,
        &split_context, &rect_context, &extension_context);
    if (boundary == 0 &&
        enc_range_writer_symbol(
            state->writer, 1U,
            enc_syntax_do_split_cdf(state->cdfs, 0U, split_context),
            2U, 1) != ENC_OK) {
        return enc_range_writer_status(state->writer);
    }
    if (enc_range_writer_symbol(
            state->writer, axis == 1 ? 0U : 1U,
            enc_syntax_rect_type_cdf(state->cdfs, 0U, rect_context),
            2U, 1) != ENC_OK) {
        return enc_range_writer_status(state->writer);
    }
    if (m3_extension_allowed(width, height, axis) &&
        enc_range_writer_symbol(
            state->writer, flags >= ENC_PRED_THREE,
            enc_syntax_do_ext_partition_cdf(
                state->cdfs, 0U, extension_context),
            2U, 1) != ENC_OK) {
        return enc_range_writer_status(state->writer);
    }
    if (flags >= ENC_PRED_THREE) {
        int uneven = flags != ENC_PRED_THREE;
        if ((uneven && !((width == 16U && height == 8U && axis == 2) ||
                         (width == 8U && height == 16U && axis == 1))) ||
            (!uneven && (width != 8U || height != 8U))) return ENC_INVALID_ARGUMENT;
        if (enc_range_writer_symbol(state->writer, (uint32_t)uneven,
                state->cdfs->do_uneven_4way_partition[extension_context], 2U, 1) != ENC_OK ||
            (uneven && enc_range_writer_bypass(state->writer, flags == ENC_PRED_FOUR_B) != ENC_OK)) {
            return enc_range_writer_status(state->writer);
        }
        /* In MI units both outer bands are 8 pixels. Three-way syntax
         * divides the middle band across the perpendicular axis. */
        size_t start = 0U;
        for (size_t i = 0U; i < 4U; ++i) {
            int middle = i == 1U || i == 2U;
            size_t length = !middle ? 2U : !uneven ? 4U :
                (i == 1U) == (flags == ENC_PRED_FOUR_B) ? 8U : 4U;
            size_t cross = !uneven && middle ? 4U : 8U;
            size_t offset = !uneven && i == 2U ? 4U : 0U;
            status = m3_rd_large_partition(tile,
                row + (axis == 1 ? start : offset), column + (axis == 1 ? offset : start),
                axis == 1 ? cross : length, axis == 1 ? length : cross);
            if (status != ENC_OK) return status;
            if (uneven || i != 1U) start += length;
        }
        return ENC_OK;
    }
    if (flags) {
        if (width != 4U || height != 4U) return ENC_INVALID_ARGUMENT;
        for (size_t i = 0U; i < 2U; ++i) {
            int child = flags & (ENC_PRED_FIRST << i) ? 3 - axis : ENC_PRED_KEEP;
            status = m3_rd_large_partition_axis(
                tile, row + (axis == 1 ? 2U * i : 0U), column + (axis == 2 ? 2U * i : 0U),
                axis == 1 ? 4U : 2U, axis == 1 ? 2U : 4U, child);
            if (status != ENC_OK) return status;
        }
        return ENC_OK;
    }
    if (axis == 1) {
        status = m3_rd_large_partition(
            tile, row, column, width, height / 2U);
        if (status != ENC_OK) return status;
        return m3_rd_large_partition(
            tile, row + height / 2U, column, width, height / 2U);
    }
    status = m3_rd_large_partition(tile, row, column, width / 2U, height);
    if (status != ENC_OK) return status;
    return m3_rd_large_partition(
        tile, row, column + width / 2U, width / 2U, height);
}

static EncStatus m3_rd_partition(
    EncAc8x8RdTile *tile, size_t block_x, size_t block_y,
    size_t block_size) {
    EncM3TileState *state = &tile->state;
    size_t half;
    size_t coded_width = (state->width + 7U) & ~(size_t)7U;
    size_t coded_height = (state->height + 7U) & ~(size_t)7U;
    EncStatus status;
    if (block_x >= coded_width || block_y >= coded_height) return ENC_OK;
    if (block_size == 16U &&
        block_x + block_size / 2U >= coded_width &&
        block_y + block_size / 2U < coded_height) {
        if (enc_range_writer_symbol(
                state->writer, 0U,
                enc_syntax_do_split_cdf(state->cdfs, 0U, 4U),
                2U, 1) != ENC_OK) {
            return enc_range_writer_status(state->writer);
        }
        return m3_rd_select_and_write(tile, block_x, block_y, 8U, 16U);
    }
    if (block_size == 16U &&
        block_y + block_size / 2U >= coded_height &&
        block_x + block_size / 2U < coded_width) {
        if (enc_range_writer_symbol(
                state->writer, 0U,
                enc_syntax_do_split_cdf(state->cdfs, 0U, 4U),
                2U, 1) != ENC_OK) {
            return enc_range_writer_status(state->writer);
        }
        return m3_rd_select_and_write(tile, block_x, block_y, 16U, 8U);
    }
    if (block_size > 8U &&
        (block_x + block_size / 2U >= coded_width ||
         block_y + block_size / 2U >= coded_height)) {
        half = block_size / 2U;
    } else {
        size_t context = block_size == 16U ? 4U : 0U;
        if (enc_range_writer_symbol(
                state->writer, 0U,
                enc_syntax_do_split_cdf(state->cdfs, 0U, context),
                2U, 1) != ENC_OK) {
            return enc_range_writer_status(state->writer);
        }
        return m3_rd_select_and_write(
            tile, block_x, block_y, block_size, block_size);
    }
    status = m3_rd_partition(tile, block_x, block_y, half);
    if (status != ENC_OK) return status;
    status = m3_rd_partition(tile, block_x + half, block_y, half);
    if (status != ENC_OK) return status;
    status = m3_rd_partition(tile, block_x, block_y + half, half);
    if (status != ENC_OK) return status;
    return m3_rd_partition(tile, block_x + half, block_y + half, half);
}

static EncStatus m3_rd_grid_tile_q(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height, unsigned int qindex,
    EncAc8x8RdLeafSearch search,
    EncPartitionRdLeafSearch partition_search, void *opaque, const uint8_t *units,
    EncRdSplitSearch choose_split) {
    EncAc8x8RdTile tile;
    size_t block_count;
    size_t index;
    EncStatus status;
    static const uint16_t thresholds[3U] = {2357U, 9504U, 16641U};
    if (size == 0 || (data == 0 && capacity != 0U) ||
        (search == 0 && partition_search == 0) ||
        (search != 0 && partition_search != 0) ||
        width == 0U || width > ENC_M3_PRODUCTION_MAX_DIMENSION ||
        height == 0U || height > ENC_M3_PRODUCTION_MAX_DIMENSION ||
        qindex == 0U || qindex > 255U) {
        return ENC_INVALID_ARGUMENT;
    }
    if (!enc_size_multiply((width + 7U) / 8U, (height + 7U) / 8U,
                           &block_count)) {
        return ENC_OVERFLOW;
    }
    *size = 0U;
    status = enc_syntax_cdfs_init(&tile.cdfs);
    if (status != ENC_OK) return status;
    status = enc_cdf_materialize(
        tile.secondary_tx_cdf, 8U, thresholds, 4U, 5U, 0U);
    if (status != ENC_OK) return status;
    enc_range_writer_init(&tile.writer, data, capacity);
    tile.state.writer = &tile.writer;
    tile.state.cdfs = &tile.cdfs;
    tile.state.width = width;
    tile.state.height = height;
    tile.state.levels = 0;
    tile.state.levels_per_block = 64U;
    tile.state.secondary_tx_cdf = tile.secondary_tx_cdf;
    tile.state.q_context = qindex <= 90U ? 0U :
                           qindex <= 140U ? 1U :
                           qindex <= 190U ? 2U : 3U;
    tile.state.level_index = 0U;
    tile.state.modes = 0;
    tile.state.mode_count = 0U;
    tile.state.mode_index = 0U;
    tile.state.has_chroma = 0;
    tile.state.u_level = 0;
    tile.state.v_level = 0;
    for (index = 0U; index < ENC_M3_MAX_MI_COLUMNS; ++index) {
        tile.state.partition_above[index] = 0U;
        tile.state.coeff_above[index] = 0U;
        tile.state.mode_above[index] = 0U;
    }
    for (index = 0U; index < 16U; ++index) {
        tile.state.partition_left[index] = 0U;
        tile.state.coeff_left[index] = 0U;
        tile.state.mode_left[index] = 0U;
    }
    tile.search = search;
    tile.partition_search = partition_search;
    tile.choose_split = choose_split;
    tile.opaque = opaque;
    if (width <= 16U && height <= 16U) {
        status = m3_rd_partition(&tile, 0U, 0U, 64U);
    } else {
        size_t mi_columns = ((width + 7U) / 8U) * 2U;
        size_t mi_rows = ((height + 7U) / 8U) * 2U;
        size_t row;
        size_t column;
        status = ENC_OK;
        for (row = 0U; row < mi_rows && status == ENC_OK; row += 16U) {
            if (row != 0U) {
                for (index = 0U; index < 16U; ++index) {
                    tile.state.partition_left[index] = 0U;
                    tile.state.coeff_left[index] = 0U;
                    tile.state.mode_left[index] = 0U;
                }
            }
            for (column = 0U;
                 column < mi_columns && status == ENC_OK;
                 column += 16U) {
                if (units && row / 16U < (height + 32U) / 64U &&
                    column / 16U < (width + 32U) / 64U) {
                    unsigned int enabled = *units++;
                    if (enc_range_writer_symbol(&tile.writer, enabled,
                            tile.cdfs.use_wiener_ns[0], 2U, 1) != ENC_OK ||
                        (enabled && enc_range_writer_bypass(&tile.writer, 1U) != ENC_OK)) {
                        return enc_range_writer_status(&tile.writer);
                    }
                }
                status = m3_rd_large_partition(
                    &tile, row, column, 16U, 16U);
            }
        }
    }
    if (status != ENC_OK) return status;
    if (tile.state.level_index != block_count) return ENC_INVALID_ARGUMENT;
    if (enc_range_writer_finish(&tile.writer) != ENC_OK) {
        return enc_range_writer_status(&tile.writer);
    }
    *size = enc_range_writer_bytes_used(&tile.writer);
    return ENC_OK;
}

EncStatus enc_ac8x8_rd_grid_tile_q(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height, unsigned int qindex,
    EncAc8x8RdLeafSearch search, void *opaque) {
    return m3_rd_grid_tile_q(
        data, capacity, size, width, height, qindex,
        search, 0, opaque, 0, 0);
}

EncStatus enc_ac8x8_restored_tile(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height, unsigned int qindex,
    EncAc8x8RdLeafSearch replay, void *opaque, const uint8_t *units) {
    if (!units || width <= 64U || height <= 64U) return ENC_INVALID_ARGUMENT;
    return m3_rd_grid_tile_q(data, capacity, size, width, height, qindex,
                             replay, 0, opaque, units, 0);
}

EncStatus enc_partition_rd_grid_tile_q(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height, unsigned int qindex,
    EncPartitionRdLeafSearch search, void *opaque) {
    return m3_rd_grid_tile_q(
        data, capacity, size, width, height, qindex,
        0, search, opaque, 0, 0);
}

EncStatus enc_rect_rd_grid_tile_q(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height, unsigned int qindex,
    EncPartitionRdLeafSearch search, void *opaque, EncRdSplitSearch choose_split) {
    if (!choose_split || width < 16U || height < 16U || (width == 16U && height == 16U)) {
        return ENC_INVALID_ARGUMENT;
    }
    return m3_rd_grid_tile_q(data, capacity, size, width, height, qindex,
                             0, search, opaque, 0, choose_split);
}

static EncStatus write_m3_leaf_tail(
    EncM3TileState *state, size_t block_x, size_t block_y,
    size_t block_width, size_t block_height, uint8_t mode) {
    size_t block_columns = (state->width + 7U) / 8U;
    size_t tx_columns = block_width / 8U;
    size_t tx_rows = block_height / 8U;
    size_t tx_y;
    size_t tx_x;
    EncStatus status;
    if (block_width == 16U && block_height == 16U &&
        enc_range_writer_symbol(
            state->writer, 0U,
            enc_syntax_tx_partition_type_cdf(
                state->cdfs, 0U, 0U, 3U),
            7U, 1) != ENC_OK) {
        return enc_range_writer_status(state->writer);
    }
    if (block_width != block_height &&
        enc_range_writer_symbol(
            state->writer, block_width == 8U ? 1U : 2U,
            enc_syntax_tx_partition_type_cdf(
                state->cdfs, 0U, 0U,
                block_width == 8U ? 1U : 2U),
            7U, 1) != ENC_OK) {
        return enc_range_writer_status(state->writer);
    }
    for (tx_y = 0U; tx_y < tx_rows; ++tx_y) {
        for (tx_x = 0U; tx_x < tx_columns; ++tx_x) {
            size_t column = block_x / 8U + tx_x;
            size_t row = block_y / 8U + tx_y;
            size_t block = row * block_columns + column;
            size_t sign_context = 0U;
            size_t skip_context = 0U;
            int score = 0;
            if (row != 0U) {
                const int16_t *above =
                    m3_block_levels(state, block - block_columns);
                uint8_t cul = m3_cul_level(above, state->levels_per_block);
                size_t magnitude = cul & 7U;
                skip_context += magnitude > 4U ? 4U : magnitude;
                score += (cul & 8U) != 0U ? -1 :
                         (cul & 16U) != 0U ? 1 : 0;
            }
            if (column != 0U) {
                const int16_t *left = m3_block_levels(state, block - 1U);
                uint8_t cul = m3_cul_level(left, state->levels_per_block);
                size_t magnitude = cul & 7U;
                skip_context += magnitude > 4U ? 4U : magnitude;
                score += (cul & 8U) != 0U ? -1 :
                         (cul & 16U) != 0U ? 1 : 0;
            }
            if (block_width != 8U || block_height != 8U) {
                skip_context = (skip_context + 3U) >> 1U;
            }
            if (score < 0) sign_context = 1U;
            if (score > 0) sign_context = 2U;
            status = state->levels_per_block == 1U
                ? write_m3_dc_coeff(
                      state->writer, state->cdfs,
                      m3_block_levels(state, block)[0],
                      skip_context, sign_context, state->q_context)
                : write_ac8x8_coeff(
                      state->writer, state->cdfs,
                      m3_block_levels(state, block),
                      skip_context, sign_context, state->q_context,
                      mode == 4U ? 0 : state->secondary_tx_cdf);
            if (status != ENC_OK) return status;
        }
    }
    return ENC_OK;
}

static EncStatus write_m3_partition(
    EncM3TileState *state, size_t block_x, size_t block_y,
    size_t block_size) {
    size_t half;
    size_t coded_width = (state->width + 7U) & ~(size_t)7U;
    size_t coded_height = (state->height + 7U) & ~(size_t)7U;
    EncStatus status;
    if (block_x >= coded_width || block_y >= coded_height) return ENC_OK;
    if (block_size == 16U &&
        block_x + block_size / 2U >= coded_width &&
        block_y + block_size / 2U < coded_height) {
        if (enc_range_writer_symbol(
                state->writer, 0U,
                enc_syntax_do_split_cdf(state->cdfs, 0U, 4U),
                2U, 1) != ENC_OK) {
            return enc_range_writer_status(state->writer);
        }
        return write_m3_leaf(
            state, block_x, block_y, 8U, 16U);
    }
    if (block_size == 16U &&
        block_y + block_size / 2U >= coded_height &&
        block_x + block_size / 2U < coded_width) {
        if (enc_range_writer_symbol(
                state->writer, 0U,
                enc_syntax_do_split_cdf(state->cdfs, 0U, 4U),
                2U, 1) != ENC_OK) {
            return enc_range_writer_status(state->writer);
        }
        return write_m3_leaf(
            state, block_x, block_y, 16U, 8U);
    }
    if (block_size > 8U &&
        (block_x + block_size / 2U >= coded_width ||
         block_y + block_size / 2U >= coded_height)) {
        half = block_size / 2U;
    } else {
        size_t context = block_size == 16U ? 4U : 0U;
        if (enc_range_writer_symbol(
                state->writer, 0U,
                enc_syntax_do_split_cdf(state->cdfs, 0U, context),
                2U, 1) != ENC_OK) {
            return enc_range_writer_status(state->writer);
        }
        return write_m3_leaf(
            state, block_x, block_y, block_size, block_size);
    }
    status = write_m3_partition(
        state, block_x, block_y, half);
    if (status != ENC_OK) return status;
    status = write_m3_partition(
        state, block_x + half, block_y, half);
    if (status != ENC_OK) return status;
    status = write_m3_partition(
        state, block_x, block_y + half, half);
    if (status != ENC_OK) return status;
    return write_m3_partition(
        state, block_x + half, block_y + half, half);
}

static EncStatus enc_m3_grid_tile_q(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height, const int16_t *levels, size_t level_count,
    const uint8_t *modes, size_t mode_count,
    unsigned int qindex, size_t levels_per_block) {
    EncSyntaxCdfs cdfs;
    EncRangeWriter writer;
    EncM3TileState state;
    size_t block_columns;
    size_t block_count;
    EncStatus status;
    uint16_t secondary_tx_cdf[8U];
    if (size == 0 || (data == 0 && capacity != 0U) || levels == 0 ||
        width == 0U || width > ENC_M3_PRODUCTION_MAX_DIMENSION ||
        height == 0U || height > ENC_M3_PRODUCTION_MAX_DIMENSION ||
        qindex == 0U || qindex > 255U ||
        ((modes == 0) != (mode_count == 0U)) ||
        (levels_per_block != 1U && levels_per_block != 64U)) {
        return ENC_INVALID_ARGUMENT;
    }
    block_columns = (width + 7U) / 8U;
    block_count = block_columns * ((height + 7U) / 8U);
    if (level_count != block_count * levels_per_block) {
        return ENC_INVALID_ARGUMENT;
    }
    *size = 0U;
    status = enc_syntax_cdfs_init(&cdfs);
    if (status != ENC_OK) return status;
    if (levels_per_block == 64U) {
        static const uint16_t thresholds[3U] = {2357U, 9504U, 16641U};
        status = enc_cdf_materialize(
            secondary_tx_cdf, 8U, thresholds, 4U, 5U, 0U);
        if (status != ENC_OK) return status;
    }
    enc_range_writer_init(&writer, data, capacity);
    state.writer = &writer;
    state.cdfs = &cdfs;
    state.width = width;
    state.height = height;
    state.levels = levels;
    state.levels_per_block = levels_per_block;
    state.secondary_tx_cdf =
        levels_per_block == 64U ? secondary_tx_cdf : 0;
    state.level_index = 0U;
    state.modes = modes;
    state.mode_count = mode_count;
    state.mode_index = 0U;
    state.has_chroma = 0;
    state.u_level = 0;
    state.v_level = 0;
    {
        size_t index;
        for (index = 0U; index < ENC_M3_MAX_MI_COLUMNS; ++index) {
            state.partition_above[index] = 0U;
            state.coeff_above[index] = 0U;
            state.mode_above[index] = 0U;
        }
        for (index = 0U; index < 16U; ++index) {
            state.partition_left[index] = 0U;
            state.coeff_left[index] = 0U;
            state.mode_left[index] = 0U;
        }
    }
    state.q_context = qindex <= 90U ? 0U :
                      qindex <= 140U ? 1U :
                      qindex <= 190U ? 2U : 3U;
    if (width <= 16U && height <= 16U) {
        status = write_m3_partition(&state, 0U, 0U, 64U);
    } else {
        size_t mi_columns = ((width + 7U) / 8U) * 2U;
        size_t mi_rows = ((height + 7U) / 8U) * 2U;
        size_t row;
        size_t column;
        status = ENC_OK;
        for (row = 0U; row < mi_rows && status == ENC_OK; row += 16U) {
            if (row != 0U) {
                size_t index;
                for (index = 0U; index < 16U; ++index) {
                    state.partition_left[index] = 0U;
                    state.coeff_left[index] = 0U;
                    state.mode_left[index] = 0U;
                }
            }
            for (column = 0U;
                 column < mi_columns && status == ENC_OK;
                 column += 16U) {
                status = write_m3_large_partition(
                    &state, row, column, 16U, 16U);
            }
        }
    }
    if (status != ENC_OK) return status;
    if (width > 16U && state.level_index != block_count) {
        return ENC_INVALID_ARGUMENT;
    }
    if (modes != 0 && mode_count != 1U && state.mode_index != mode_count) {
        return ENC_INVALID_ARGUMENT;
    }

    if (enc_range_writer_finish(&writer) != ENC_OK) {
        return enc_range_writer_status(&writer);
    }
    *size = enc_range_writer_bytes_used(&writer);
    return ENC_OK;
}

EncStatus enc_m3_dc_grid_tile_q(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height, const int16_t *levels, size_t level_count,
    unsigned int qindex) {
    return enc_m3_grid_tile_q(
        data, capacity, size, width, height, levels, level_count,
        0, 0U, qindex, 1U);
}

EncStatus enc_m3_intra_grid_tile_q(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height, const int16_t *levels, size_t level_count,
    const uint8_t *luma_modes, size_t luma_mode_count,
    unsigned int qindex) {
    return enc_m3_grid_tile_q(
        data, capacity, size, width, height, levels, level_count,
        luma_modes, luma_mode_count, qindex, 1U);
}

EncStatus enc_ac8x8_grid_tile_q(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height, const int16_t *levels, size_t level_count,
    unsigned int qindex) {
    return enc_m3_grid_tile_q(
        data, capacity, size, width, height, levels, level_count,
        0, 0U, qindex, 64U);
}

EncStatus enc_ac8x8_intra_grid_tile_q(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height, const int16_t *levels, size_t level_count,
    const uint8_t *luma_modes, size_t luma_mode_count,
    unsigned int qindex) {
    return enc_m3_grid_tile_q(
        data, capacity, size, width, height, levels, level_count,
        luma_modes, luma_mode_count, qindex, 64U);
}

EncStatus enc_m3_dc_grid_tile(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height, const int16_t *levels, size_t level_count) {
    return enc_m3_dc_grid_tile_q(
        data, capacity, size, width, height, levels, level_count, 100U);
}

EncStatus enc_m3_dc_i420_i444_8x8_tile_q(
    void *data, size_t capacity, size_t *size,
    int16_t y_level, int16_t u_level, int16_t v_level,
    unsigned int chroma_format_idc, unsigned int qindex) {
    EncSyntaxCdfs cdfs;
    EncRangeWriter writer;
    size_t q_context;
    size_t chroma_tx_size;
    EncStatus status;
    if (size == 0 || (data == 0 && capacity != 0U) ||
        (chroma_format_idc != 0U && chroma_format_idc != 2U) ||
        qindex == 0U || qindex > 255U) {
        return ENC_INVALID_ARGUMENT;
    }
    *size = 0U;
    status = enc_syntax_cdfs_init(&cdfs);
    if (status != ENC_OK) return status;
    q_context = qindex <= 90U ? 0U :
                qindex <= 140U ? 1U :
                qindex <= 190U ? 2U : 3U;
    chroma_tx_size = chroma_format_idc == 2U ? 1U : 0U;
    enc_range_writer_init(&writer, data, capacity);
    if (enc_range_writer_symbol(
            &writer, 0U, enc_syntax_do_split_cdf(&cdfs, 0U, 0U),
            2U, 1) != ENC_OK ||
        write_m3_mode(&writer, &cdfs, 2U) != ENC_OK ||
        enc_range_writer_symbol(
            &writer, 0U,
            enc_syntax_tx_do_partition_cdf(&cdfs, 0U, 0U, 1U),
            2U, 1) != ENC_OK ||
        write_m3_dc_coeff(
            &writer, &cdfs, y_level, 0U, 0U, q_context) != ENC_OK ||
        enc_range_writer_symbol(
            &writer, 0U, enc_syntax_is_cfl_cdf(&cdfs, 0U),
            2U, 1) != ENC_OK ||
        enc_range_writer_symbol(
            &writer, 0U, enc_syntax_uv_mode_cdf(&cdfs, 0U),
            8U, 1) != ENC_OK ||
        write_m3_chroma_dc_coeff(
            &writer, &cdfs, u_level, chroma_tx_size,
            chroma_tx_size == 0U ? 0U : 2U,
            6U, 0U, q_context, 0) != ENC_OK ||
        write_m3_chroma_dc_coeff(
            &writer, &cdfs, v_level, chroma_tx_size,
            chroma_tx_size == 0U ? 0U : 2U,
            u_level != 0 ? 6U : 0U, 0U, q_context, 1) != ENC_OK ||
        enc_range_writer_finish(&writer) != ENC_OK) {
        return enc_range_writer_status(&writer);
    }
    *size = enc_range_writer_bytes_used(&writer);
    return ENC_OK;
}

typedef struct {
    EncM3TileState base;
    const int16_t *plane_levels[3U];
    size_t level_index;
    size_t chroma_level_index;
    size_t chroma_coefficient_offset[2U];
    int chroma_ac;
    const EncUvMode *uv;
    const uint8_t *chroma_modes;
    size_t chroma_mode_count;
    size_t chroma_mode_index;
    const uint8_t *luma_modes;
    const uint8_t *luma_grid;
    const uint8_t *uv_splits;
    int vertical_root;
    size_t luma_mode_count;
    size_t luma_mode_index;
    uint8_t luma_mode;
    unsigned int chroma_format_idc;
    uint8_t chroma_above[2U][ENC_M3_MAX_MI_COLUMNS];
    uint8_t chroma_left[2U][16U];
} EncM3ColorTileState;

static size_t m3_uv_mode_symbol(uint8_t luma_mode, uint8_t chroma_mode) {
    static const uint8_t ordinary[13U] = {
        0U, 9U, 10U, 11U, 12U, 1U, 2U, 3U, 4U, 8U, 5U, 6U, 7U
    };
    static const uint8_t directional[8U] = {
        1U, 2U, 3U, 4U, 8U, 5U, 6U, 7U
    };
    uint8_t luma_base;
    uint8_t chroma_base;
    int8_t unused_delta;
    size_t count = 0U;
    size_t index;
    if (!enc_directional_joint_to_mode(
            luma_mode, &luma_base, &unused_delta) ||
        !enc_directional_joint_to_mode(
            chroma_mode, &chroma_base, &unused_delta)) {
        return 13U;
    }
    if (!m3_directional_mode(luma_mode)) {
        for (index = 0U; index < 13U; ++index) {
            if (ordinary[index] == chroma_base) return index;
        }
        return 13U;
    }
    if (chroma_base == luma_base) return 0U;
    if (chroma_base == 0U) return 1U;
    if (chroma_base >= 9U && chroma_base <= 12U) {
        return (size_t)chroma_base - 7U;
    }
    count = 6U;
    for (index = 0U; index < 8U; ++index) {
        if (directional[index] == luma_base) continue;
        if (directional[index] == chroma_base) return count;
        ++count;
    }
    return 13U;
}

static EncStatus write_m3_uv_mode(
    EncRangeWriter *writer, EncSyntaxCdfs *cdfs,
    uint8_t luma_joint_mode, uint8_t chroma_joint_mode) {
    size_t symbol = m3_uv_mode_symbol(luma_joint_mode, chroma_joint_mode);
    size_t context = m3_directional_mode(luma_joint_mode) ? 1U : 0U;
    if (symbol > 12U ||
        enc_range_writer_symbol(
            writer, symbol < 7U ? (uint32_t)symbol : 7U,
            enc_syntax_uv_mode_cdf(cdfs, context), 8U, 1) != ENC_OK ||
        (symbol >= 7U && enc_range_writer_literal(
            writer, (uint32_t)(symbol - 7U), 3U) != ENC_OK)) {
        return symbol > 12U
            ? range_syntax_fail(writer, ENC_INVALID_ARGUMENT)
            : enc_range_writer_status(writer);
    }
    return ENC_OK;
}

static void m3_chroma_coeff_context(
    EncM3ColorTileState *state, size_t plane, size_t x, size_t y,
    size_t tx_width, size_t tx_height,
    size_t *skip_context, size_t *sign_context) {
    size_t width_units = tx_width / 4U;
    size_t height_units = tx_height / 4U;
    size_t column = x / 4U;
    size_t row = (y / 4U) % 16U;
    size_t top = 0U;
    size_t side = 0U;
    int score = 0;
    size_t index;
    for (index = 0U; index < width_units; ++index) {
        uint8_t above = state->chroma_above[plane][column + index];
        top |= above & 7U;
        score += (above & 16U) != 0U ? 1 :
                 (above & 8U) != 0U ? -1 : 0;
    }
    for (index = 0U; index < height_units; ++index) {
        uint8_t left = state->chroma_left[plane][row + index];
        side |= left & 7U;
        score += (left & 16U) != 0U ? 1 :
                 (left & 8U) != 0U ? -1 : 0;
    }
    *skip_context = (top != 0U ? 1U : 0U) +
                    (side != 0U ? 1U : 0U);
    *sign_context = score < 0 ? 1U : score > 0 ? 2U : 0U;
}

static void m3_commit_chroma_coeff_context(
    EncM3ColorTileState *state, size_t plane, size_t x, size_t y,
    size_t tx_width, size_t tx_height,
    const int16_t *levels, size_t level_count) {
    size_t width_units = tx_width / 4U;
    size_t height_units = tx_height / 4U;
    size_t column = x / 4U;
    size_t row = (y / 4U) % 16U;
    uint8_t value = m3_cul_level(levels, level_count);
    size_t index;
    for (index = 0U; index < width_units; ++index) {
        state->chroma_above[plane][column + index] = value;
    }
    for (index = 0U; index < height_units; ++index) {
        state->chroma_left[plane][row + index] = value;
    }
}

static int uses_cfl(const EncUvMode *uv) {
    return uv->alpha[0] != 0 || uv->alpha[1] != 0;
}

static EncStatus write_cfl(EncRangeWriter *writer, EncSyntaxCdfs *cdfs,
                           const EncUvMode *uv) {
    unsigned int signs[2U];
    size_t p;
    for (p = 0U; p < 2U; ++p) {
        int alpha = uv->alpha[p];
        if (alpha < -8 || alpha > 8) return ENC_INVALID_ARGUMENT;
        signs[p] = alpha < 0 ? 1U : alpha > 0 ? 2U : 0U;
    }
    if (enc_range_writer_symbol(writer, 0U, cdfs->cfl_mhccp[0], 2U, 1) != ENC_OK ||
        enc_range_writer_symbol(writer, 0U, cdfs->cfl_index[0], 2U, 1) != ENC_OK ||
        enc_range_writer_symbol(writer, signs[0] * 3U + signs[1] - 1U,
                                cdfs->cfl_sign[0], 8U, 1) != ENC_OK) {
        return enc_range_writer_status(writer);
    }
    for (p = 0U; p < 2U; ++p) {
        if (signs[p]) {
            int a = uv->alpha[p];
            size_t context = (signs[p] - 1U) * 3U + signs[1U - p];
            if (enc_range_writer_symbol(writer, (uint32_t)(a < 0 ? -a : a) - 1U,
                                        cdfs->cfl_alpha[context], 8U, 1) != ENC_OK) {
                return enc_range_writer_status(writer);
            }
        }
    }
    return ENC_OK;
}

static EncStatus write_m3_color_leaf(
    EncM3ColorTileState *state, size_t block_x, size_t block_y,
    size_t block_width, size_t block_height) {
    size_t subsampling = state->chroma_format_idc == 0U ? 1U : 0U;
    size_t chroma_x = block_x >> subsampling;
    size_t chroma_y = block_y >> subsampling;
    size_t chroma_tx_width = block_width >> subsampling;
    size_t chroma_tx_height = block_height >> subsampling;
    size_t chroma_tx_max = chroma_tx_width > chroma_tx_height
        ? chroma_tx_width : chroma_tx_height;
    size_t chroma_tx_index = chroma_tx_max == 4U ? 0U :
                             chroma_tx_max == 8U ? 1U : 2U;
    size_t chroma_eob_class =
        chroma_tx_width * chroma_tx_height == 16U ? 0U :
        chroma_tx_width * chroma_tx_height == 32U ? 1U :
        chroma_tx_width * chroma_tx_height == 64U ? 2U :
        chroma_tx_width * chroma_tx_height == 128U ? 3U : 4U;
    size_t chroma_index = state->chroma_level_index++;
    size_t coefficient_count = chroma_tx_width * chroma_tx_height;
    size_t offset = state->chroma_coefficient_offset[0U];
    if (state->vertical_root) {
        if (!state->chroma_ac || state->uv) return ENC_INVALID_ARGUMENT;
        /* DC chroma coefficients were derived in horizontal-root order.
         * The two middle 32x32 quadrants exchange places under SDP. */
        size_t quadrant = 1024U >> (2U * subsampling);
        if ((block_x & 32U) && !(block_y & 32U)) offset -= quadrant;
        if ((block_y & 32U) && !(block_x & 32U)) offset += quadrant;
    }
    const int16_t *u_levels = state->chroma_ac
        ? state->plane_levels[1U] + offset
        : state->plane_levels[1U] + chroma_index;
    const int16_t *v_levels = state->chroma_ac
        ? state->plane_levels[2U] + offset
        : state->plane_levels[2U] + chroma_index;
    size_t u_skip;
    size_t u_sign;
    size_t v_skip;
    size_t v_sign;
    uint8_t luma_mode = state->luma_modes == 0 ? state->luma_mode :
        state->luma_mode_count == 1U ? state->luma_modes[0U] :
        state->luma_mode_index < state->luma_mode_count
            ? state->luma_modes[state->luma_mode_index] : 255U;
    uint8_t chroma_mode;
    const EncUvMode *uv = 0;
    size_t cfl_context = 0U;
    EncStatus status;
    ++state->luma_mode_index;
    if (state->luma_grid) {
        /* The chroma tree references Y at its own top-left MI, not at the
         * corresponding ordinal in the possibly deeper luma traversal. */
        size_t columns = (state->base.width + 7U) / 8U;
        luma_mode = state->luma_grid[block_y / 8U * columns + block_x / 8U];
    }
    luma_mode = luma_mode == 3U
        ? (block_y == 0U ? 0U : 1U)
        : luma_mode == 4U
            ? (block_x == 0U ? 0U : 2U) : luma_mode;
    chroma_mode = state->chroma_modes == 0 ? 0U :
        state->chroma_mode_count == 1U ? state->chroma_modes[0U] :
        state->chroma_mode_index < state->chroma_mode_count
            ? state->chroma_modes[state->chroma_mode_index] : 255U;
    ++state->chroma_mode_index;
    if (state->uv != 0) {
        size_t columns = state->base.width / 16U;
        size_t position = block_y / 16U * columns + block_x / 16U;
        if (block_width != 16U || block_height != 16U) return ENC_INVALID_ARGUMENT;
        uv = &state->uv[position];
        chroma_mode = uv->token;
        if (block_y) cfl_context += uses_cfl(&state->uv[position - columns]);
        if (block_x) cfl_context += uses_cfl(&state->uv[position - 1U]);
    }
    if (chroma_x == 0U || chroma_y == 0U) chroma_mode = 0U;
    if (!enc_directional_token_to_joint(luma_mode, &luma_mode) ||
        !enc_directional_token_to_joint(chroma_mode, &chroma_mode)) {
        return ENC_INVALID_ARGUMENT;
    }
    if (enc_range_writer_symbol(
            state->base.writer, uv && uses_cfl(uv),
            enc_syntax_is_cfl_cdf(state->base.cdfs, cfl_context),
            2U, 1) != ENC_OK) {
        return enc_range_writer_status(state->base.writer);
    }
    status = uv && uses_cfl(uv)
        ? write_cfl(state->base.writer, state->base.cdfs, uv)
        : write_m3_uv_mode(state->base.writer, state->base.cdfs, luma_mode, chroma_mode);
    if (status != ENC_OK) return status;
    m3_chroma_coeff_context(
        state, 0U, chroma_x, chroma_y,
        chroma_tx_width, chroma_tx_height,
        &u_skip, &u_sign);
    status = state->chroma_ac
        ? write_m3_chroma_coeff(
              state->base.writer, state->base.cdfs, u_levels,
              chroma_tx_width, chroma_tx_height, chroma_tx_index,
              chroma_eob_class, u_skip + 6U, state->base.q_context, 0)
        : write_m3_chroma_dc_coeff(
              state->base.writer, state->base.cdfs, u_levels[0U],
              chroma_tx_index, chroma_eob_class,
              u_skip + 6U, u_sign, state->base.q_context, 0);
    if (status != ENC_OK) return status;
    m3_commit_chroma_coeff_context(
        state, 0U, chroma_x, chroma_y,
        chroma_tx_width, chroma_tx_height,
        u_levels, state->chroma_ac ? coefficient_count : 1U);
    m3_chroma_coeff_context(
        state, 1U, chroma_x, chroma_y,
        chroma_tx_width, chroma_tx_height,
        &v_skip, &v_sign);
    status = state->chroma_ac
        ? write_m3_chroma_coeff(
              state->base.writer, state->base.cdfs, v_levels,
              chroma_tx_width, chroma_tx_height, chroma_tx_index,
              chroma_eob_class,
              v_skip + (m3_cul_level(u_levels, coefficient_count) != 0U
                  ? 6U : 0U),
              state->base.q_context, 1)
        : write_m3_chroma_dc_coeff(
              state->base.writer, state->base.cdfs, v_levels[0U],
              chroma_tx_index, chroma_eob_class,
              v_skip + (u_levels[0U] != 0 ? 6U : 0U),
              v_sign, state->base.q_context, 1);
    if (status != ENC_OK) return status;
    m3_commit_chroma_coeff_context(
        state, 1U, chroma_x, chroma_y,
        chroma_tx_width, chroma_tx_height,
        v_levels, state->chroma_ac ? coefficient_count : 1U);
    if (state->chroma_ac) {
        state->chroma_coefficient_offset[0U] += coefficient_count;
        state->chroma_coefficient_offset[1U] += coefficient_count;
    }
    return ENC_OK;
}

static EncStatus write_m3_color_partition(
    EncM3ColorTileState *state, size_t row, size_t column,
    size_t width, size_t height) {
    size_t mi_columns = ((state->base.width + 7U) / 8U) * 2U;
    size_t mi_rows = ((state->base.height + 7U) / 8U) * 2U;
    int forced;
    int boundary;
    int axis;
    size_t split_context;
    size_t rect_context;
    size_t extension_context;
    EncStatus status;
    if (row >= mi_rows || column >= mi_columns) return ENC_OK;
    forced = m3_forced_axis(
        mi_rows, mi_columns, row, column, width, height);
    if (forced != 0) {
        if (forced == 1) {
            status = write_m3_color_partition(
                state, row, column, width, height / 2U);
            if (status != ENC_OK) return status;
            return write_m3_color_partition(
                state, row + height / 2U, column, width, height / 2U);
        }
        status = write_m3_color_partition(
            state, row, column, width / 2U, height);
        if (status != ENC_OK) return status;
        return write_m3_color_partition(
            state, row, column + width / 2U, width / 2U, height);
    }
    axis = ENC_PRED_KEEP;
    if (state->uv_splits && width == 4U && height == 4U) {
        size_t cols = (state->base.width + 15U) / 16U;
        axis = state->uv_splits[row / 4U * cols + column / 4U];
        if (axis > ENC_PRED_VERTICAL) return ENC_INVALID_ARGUMENT;
    }
    if (width <= 4U && height <= 4U && axis == ENC_PRED_KEEP) {
        m3_partition_contexts(
            &state->base, row, column, width, height, 1,
            &split_context, &rect_context, &extension_context);
        if ((width != 2U || height != 2U) &&
            enc_range_writer_symbol(
                state->base.writer, 0U,
                enc_syntax_do_split_cdf(
                    state->base.cdfs, 1U, split_context),
                2U, 1) != ENC_OK) {
            return enc_range_writer_status(state->base.writer);
        }
        status = write_m3_color_leaf(
            state, column * 4U, row * 4U, width * 4U, height * 4U);
        if (status == ENC_OK) {
            m3_commit_partition(&state->base, row, column, width, height);
        }
        return status;
    }
    boundary = m3_partial_boundary_axis(
        mi_rows, mi_columns, row, column, width, height);
    if (!axis) axis = height >= width ? 1 : 2;
    m3_partition_contexts(
        &state->base, row, column, width, height, axis,
        &split_context, &rect_context, &extension_context);
    if (boundary == 0 &&
        enc_range_writer_symbol(
            state->base.writer, 1U,
            enc_syntax_do_split_cdf(
                state->base.cdfs, 1U, split_context),
            2U, 1) != ENC_OK) {
        return enc_range_writer_status(state->base.writer);
    }
    if (enc_range_writer_symbol(
            state->base.writer, axis == 1 ? 0U : 1U,
            enc_syntax_rect_type_cdf(
                state->base.cdfs, 1U, rect_context),
            2U, 1) != ENC_OK) {
        return enc_range_writer_status(state->base.writer);
    }
    if ((width > 4U || height > 4U) && m3_extension_allowed(width, height, axis) &&
        enc_range_writer_symbol(
            state->base.writer, 0U,
            enc_syntax_do_ext_partition_cdf(
                state->base.cdfs, 1U, extension_context),
            2U, 1) != ENC_OK) {
        return enc_range_writer_status(state->base.writer);
    }
    if (axis == 1) {
        status = write_m3_color_partition(
            state, row, column, width, height / 2U);
        if (status != ENC_OK) return status;
        return write_m3_color_partition(
            state, row + height / 2U, column, width, height / 2U);
    }
    status = write_m3_color_partition(
        state, row, column, width / 2U, height);
    if (status != ENC_OK) return status;
    return write_m3_color_partition(
        state, row, column + width / 2U, width / 2U, height);
}

static EncStatus enc_m3_yuv_grid_tile_q(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height,
    const int16_t *y_levels, const int16_t *u_levels,
    const int16_t *v_levels, size_t level_count,
    const uint8_t *luma_modes, size_t luma_mode_count,
    const uint8_t *chroma_modes, size_t chroma_mode_count,
    unsigned int chroma_format_idc, unsigned int qindex,
    size_t luma_levels_per_block, int chroma_ac,
    size_t chroma_level_count, const EncUvMode *uv) {
    EncSyntaxCdfs cdfs;
    EncRangeWriter writer;
    EncM3ColorTileState state;
    EncM3TileState luma;
    size_t block_count;
    size_t index;
    size_t row;
    size_t column;
    EncStatus status;
    uint16_t secondary_tx_cdf[8U];
    if (size == 0 || (data == 0 && capacity != 0U) ||
        y_levels == 0 || u_levels == 0 || v_levels == 0 ||
        width == 0U || height == 0U ||
        width > ENC_M3_PRODUCTION_MAX_DIMENSION ||
        height > ENC_M3_PRODUCTION_MAX_DIMENSION ||
        (chroma_format_idc != 0U && chroma_format_idc != 2U) ||
        ((luma_modes == 0) != (luma_mode_count == 0U)) ||
        ((chroma_modes == 0) != (chroma_mode_count == 0U)) ||
        qindex == 0U || qindex > 255U) {
        return ENC_INVALID_ARGUMENT;
    }
    block_count = ((width + 7U) / 8U) * ((height + 7U) / 8U);
    if (level_count != block_count) return ENC_INVALID_ARGUMENT;
    *size = 0U;
    status = enc_syntax_cdfs_init(&cdfs);
    if (status != ENC_OK) return status;
    if (luma_levels_per_block == 64U) {
        static const uint16_t thresholds[3U] = {2357U, 9504U, 16641U};
        status = enc_cdf_materialize(
            secondary_tx_cdf, 8U, thresholds, 4U, 5U, 0U);
        if (status != ENC_OK) return status;
    } else if (luma_levels_per_block != 1U) {
        return ENC_INVALID_ARGUMENT;
    }
    enc_range_writer_init(&writer, data, capacity);
    if (width == 8U && height == 8U) {
        uint8_t luma_mode = luma_modes == 0 ? 0U : luma_modes[0U];
        uint8_t chroma_mode = chroma_modes == 0 ? 0U : chroma_modes[0U];
        size_t q_context = qindex <= 90U ? 0U :
                           qindex <= 140U ? 1U :
                           qindex <= 190U ? 2U : 3U;
        size_t chroma_tx_size = chroma_format_idc == 2U ? 1U : 0U;
        size_t chroma_width = chroma_format_idc == 2U ? 8U : 4U;
        size_t chroma_height = chroma_format_idc == 2U ? 8U : 4U;
        size_t chroma_count = chroma_width * chroma_height;
        size_t chroma_eob_class = chroma_count == 16U ? 0U : 2U;
        size_t chroma_index;
        int u_has_eob = 0;
        if (chroma_ac && chroma_level_count != chroma_count) {
            return ENC_INVALID_ARGUMENT;
        }
        if (!enc_directional_token_to_joint(luma_mode, &luma_mode) ||
            !enc_directional_token_to_joint(chroma_mode, &chroma_mode)) {
            return ENC_INVALID_ARGUMENT;
        }
        if (chroma_ac) {
            for (chroma_index = 0U;
                 chroma_index < chroma_count; ++chroma_index) {
                u_has_eob |= u_levels[chroma_index] != 0;
            }
        }
        if (enc_range_writer_symbol(
                &writer, 0U, enc_syntax_do_split_cdf(&cdfs, 0U, 0U),
                2U, 1) != ENC_OK ||
            write_m3_intra_mode(
                &writer, &cdfs, 8U, 8U, 2U,
                luma_mode, 0U, 0U, (EncMrl){0}) != ENC_OK ||
            enc_range_writer_symbol(
                &writer, 0U,
                enc_syntax_tx_do_partition_cdf(&cdfs, 0U, 0U, 1U),
                2U, 1) != ENC_OK ||
            (luma_levels_per_block == 1U
                ? write_m3_dc_coeff(
                      &writer, &cdfs, y_levels[0U], 0U, 0U, q_context)
                : write_ac8x8_coeff(
                      &writer, &cdfs, y_levels, 0U, 0U, q_context,
                      luma_mode == 4U ? 0 : secondary_tx_cdf)) != ENC_OK ||
            enc_range_writer_symbol(
                &writer, 0U, enc_syntax_is_cfl_cdf(&cdfs, 0U),
                2U, 1) != ENC_OK ||
            write_m3_uv_mode(
                &writer, &cdfs, luma_mode, chroma_mode) != ENC_OK ||
            (chroma_ac
                ? write_m3_chroma_coeff(
                      &writer, &cdfs, u_levels,
                      chroma_width, chroma_height, chroma_tx_size,
                      chroma_eob_class, 6U, q_context, 0)
                : write_m3_chroma_dc_coeff(
                      &writer, &cdfs, u_levels[0U], chroma_tx_size,
                      chroma_eob_class, 6U, 0U, q_context, 0)) != ENC_OK ||
            (chroma_ac
                ? write_m3_chroma_coeff(
                      &writer, &cdfs, v_levels,
                      chroma_width, chroma_height, chroma_tx_size,
                      chroma_eob_class,
                      u_has_eob ? 6U : 0U, q_context, 1)
                : write_m3_chroma_dc_coeff(
                      &writer, &cdfs, v_levels[0U], chroma_tx_size,
                      chroma_eob_class,
                      u_levels[0U] != 0 ? 6U : 0U,
                      0U, q_context, 1)) != ENC_OK ||
            enc_range_writer_finish(&writer) != ENC_OK) {
            return enc_range_writer_status(&writer);
        }
        *size = enc_range_writer_bytes_used(&writer);
        return ENC_OK;
    }
    state.base.writer = &writer;
    state.base.cdfs = &cdfs;
    state.base.width = width;
    state.base.height = height;
    state.base.levels = y_levels;
    state.base.levels_per_block = luma_levels_per_block;
    state.base.secondary_tx_cdf =
        luma_levels_per_block == 64U ? secondary_tx_cdf : 0;
    state.base.q_context = qindex <= 90U ? 0U :
                           qindex <= 140U ? 1U :
                           qindex <= 190U ? 2U : 3U;
    state.base.level_index = 0U;
    state.base.modes = 0;
    state.base.mode_count = 0U;
    state.base.mode_index = 0U;
    state.plane_levels[0U] = y_levels;
    state.plane_levels[1U] = u_levels;
    state.plane_levels[2U] = v_levels;
    state.level_index = 0U;
    state.chroma_level_index = 0U;
    state.chroma_coefficient_offset[0U] = 0U;
    state.chroma_coefficient_offset[1U] = 0U;
    state.chroma_ac = chroma_ac;
    state.uv = uv;
    state.chroma_modes = chroma_modes;
    state.chroma_mode_count = chroma_mode_count;
    state.chroma_mode_index = 0U;
    state.luma_modes = luma_modes;
    state.luma_grid = 0;
    state.uv_splits = 0;
    state.vertical_root = 0;
    state.luma_mode_count = luma_mode_count;
    state.luma_mode_index = 0U;
    state.luma_mode = luma_modes == 0 ? 0U : luma_modes[0U];
    state.chroma_format_idc = chroma_format_idc;
    luma.writer = &writer;
    luma.cdfs = &cdfs;
    luma.width = width;
    luma.height = height;
    luma.levels = y_levels;
    luma.levels_per_block = luma_levels_per_block;
    luma.secondary_tx_cdf =
        luma_levels_per_block == 64U ? secondary_tx_cdf : 0;
    luma.q_context = state.base.q_context;
    luma.level_index = 0U;
    luma.modes = luma_modes;
    luma.mode_count = luma_mode_count;
    luma.mode_index = 0U;
    luma.has_chroma = 2;
    luma.u_level = 0;
    luma.v_level = 0;
    for (index = 0U; index < ENC_M3_MAX_MI_COLUMNS; ++index) {
        luma.partition_above[index] = 0U;
        luma.coeff_above[index] = 0U;
        luma.mode_above[index] = 0U;
        state.base.partition_above[index] = 0U;
        state.base.coeff_above[index] = 0U;
        state.base.mode_above[index] = 0U;
        state.chroma_above[0U][index] = 0U;
        state.chroma_above[1U][index] = 0U;
    }
    for (index = 0U; index < 16U; ++index) {
        luma.partition_left[index] = 0U;
        luma.coeff_left[index] = 0U;
        luma.mode_left[index] = 0U;
        state.base.partition_left[index] = 0U;
        state.base.coeff_left[index] = 0U;
        state.base.mode_left[index] = 0U;
        state.chroma_left[0U][index] = 0U;
        state.chroma_left[1U][index] = 0U;
    }
    status = ENC_OK;
    for (row = 0U;
         row < ((height + 7U) / 8U) * 2U && status == ENC_OK;
         row += 16U) {
        if (row != 0U) {
            for (index = 0U; index < 16U; ++index) {
                luma.partition_left[index] = 0U;
                luma.coeff_left[index] = 0U;
                luma.mode_left[index] = 0U;
                state.base.partition_left[index] = 0U;
                state.base.coeff_left[index] = 0U;
                state.base.mode_left[index] = 0U;
                state.chroma_left[0U][index] = 0U;
                state.chroma_left[1U][index] = 0U;
            }
        }
        for (column = 0U;
             column < ((width + 7U) / 8U) * 2U && status == ENC_OK;
             column += 16U) {
            size_t chroma_columns = ((width + 7U) / 8U) * 2U;
            size_t chroma_rows = ((height + 7U) / 8U) * 2U;
            status = write_m3_large_partition(
                &luma, row, column, 16U, 16U);
            if (status == ENC_OK) {
                if (chroma_columns - column > 8U &&
                    chroma_rows - row > 8U) {
                    status = write_m3_color_partition(
                        &state, row, column, 16U, 8U);
                    if (status == ENC_OK) {
                        status = write_m3_color_partition(
                            &state, row + 8U, column, 16U, 8U);
                    }
                } else {
                    status = write_m3_color_partition(
                        &state, row, column, 16U, 16U);
                }
            }
        }
    }
    if (status != ENC_OK) return status;
    if (luma.level_index != level_count) return ENC_INVALID_ARGUMENT;
    if (luma_modes != 0 && luma_mode_count != 1U &&
        luma.mode_index != luma_mode_count) {
        return ENC_INVALID_ARGUMENT;
    }
    if (state.chroma_level_index !=
        (width <= 8U && height <= 8U
            ? 1U : ((width + 15U) / 16U) * ((height + 15U) / 16U))) {
        return ENC_INVALID_ARGUMENT;
    }
    if (chroma_ac) {
        if (state.chroma_coefficient_offset[0U] != chroma_level_count ||
            state.chroma_coefficient_offset[1U] != chroma_level_count) {
            return ENC_INVALID_ARGUMENT;
        }
    }
    if (luma_modes != 0 && luma_mode_count != 1U &&
        state.luma_mode_index != luma_mode_count) {
        return ENC_INVALID_ARGUMENT;
    }
    if (chroma_modes != 0 && chroma_mode_count != 1U &&
        state.chroma_mode_index != chroma_mode_count) {
        return ENC_INVALID_ARGUMENT;
    }
    if (enc_range_writer_finish(&writer) != ENC_OK)
        return enc_range_writer_status(&writer);
    *size = enc_range_writer_bytes_used(&writer);
    return ENC_OK;
}

EncStatus enc_m3_dc_yuv_grid_tile_q(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height,
    const int16_t *y_levels, const int16_t *u_levels,
    const int16_t *v_levels, size_t level_count,
    unsigned int chroma_format_idc, unsigned int qindex) {
    return enc_m3_yuv_grid_tile_q(
        data, capacity, size, width, height,
        y_levels, u_levels, v_levels, level_count,
        0, 0U, 0, 0U, chroma_format_idc, qindex, 1U, 0, 0U, 0);
}

EncStatus enc_ac8x8_yuv_grid_tile_q(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height,
    const int16_t *y_levels, const int16_t *u_levels,
    const int16_t *v_levels, size_t level_count,
    unsigned int chroma_format_idc, unsigned int qindex) {
    return enc_m3_yuv_grid_tile_q(
        data, capacity, size, width, height,
        y_levels, u_levels, v_levels, level_count,
        0, 0U, 0, 0U, chroma_format_idc, qindex, 64U, 0, 0U, 0);
}

EncStatus enc_ac8x8_yuv_chroma_grid_tile_q(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height,
    const int16_t *y_levels, const int16_t *u_levels,
    const int16_t *v_levels, size_t level_count, size_t chroma_level_count,
    unsigned int chroma_format_idc, unsigned int qindex) {
    return enc_m3_yuv_grid_tile_q(
        data, capacity, size, width, height,
        y_levels, u_levels, v_levels, level_count,
        0, 0U, 0, 0U, chroma_format_idc, qindex,
        64U, 1, chroma_level_count, 0);
}

EncStatus enc_ac8x8_intra_yuv_chroma_grid_tile_q(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height,
    const int16_t *y_levels, const int16_t *u_levels,
    const int16_t *v_levels, size_t level_count, size_t chroma_level_count,
    const uint8_t *luma_modes, size_t luma_mode_count,
    unsigned int chroma_format_idc, unsigned int qindex, const EncUvMode *uv) {
    if (uv && (width % 16U || height % 16U)) return ENC_INVALID_ARGUMENT;
    return enc_m3_yuv_grid_tile_q(
        data, capacity, size, width, height,
        y_levels, u_levels, v_levels, level_count,
        luma_modes, luma_mode_count, 0, 0U, chroma_format_idc, qindex,
        64U, 1, chroma_level_count, uv);
}

/* With SDP each superblock emits Y then UV using one warm range writer. */
static EncStatus m3_rd_yuv_chroma_grid_tile_q(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height,
    const int16_t *u_levels, const int16_t *v_levels,
    size_t chroma_level_count, unsigned int chroma_format_idc,
    unsigned int qindex, const uint8_t *luma_modes,
    size_t luma_mode_count, EncAc8x8RdLeafSearch search,
    EncPartitionRdLeafSearch partition_search, void *opaque,
    EncRdSplitSearch choose_split, const uint8_t *luma_grid,
    const uint8_t *uv_splits, size_t uv_split_count, const EncUvMode *uv) {
    EncAc8x8RdTile tile;
    EncM3ColorTileState color;
    size_t block_count;
    size_t index;
    size_t row;
    size_t column;
    size_t expected_chroma_levels;
    EncStatus status;
    static const uint16_t thresholds[3U] = {2357U, 9504U, 16641U};
    if (size == 0 || (data == 0 && capacity != 0U) || u_levels == 0 ||
        v_levels == 0 || (search == 0 && partition_search == 0) ||
        (search != 0 && partition_search != 0) ||
        width <= 8U || height <= 8U ||
        width > ENC_M3_PRODUCTION_MAX_DIMENSION ||
        height > ENC_M3_PRODUCTION_MAX_DIMENSION ||
        (chroma_format_idc != 0U && chroma_format_idc != 2U) ||
        ((luma_modes == 0) != (luma_mode_count == 0U)) ||
        qindex == 0U || qindex > 255U) {
        return ENC_INVALID_ARGUMENT;
    }
    if (!enc_size_multiply((width + 7U) / 8U, (height + 7U) / 8U,
                           &block_count)) {
        return ENC_OVERFLOW;
    }
    expected_chroma_levels =
        ((width + 15U) / 16U) * ((height + 15U) / 16U) + uv_split_count;
    if (chroma_level_count == 0U) return ENC_INVALID_ARGUMENT;
    *size = 0U;
    status = enc_syntax_cdfs_init(&tile.cdfs);
    if (status != ENC_OK) return status;
    status = enc_cdf_materialize(
        tile.secondary_tx_cdf, 8U, thresholds, 4U, 5U, 0U);
    if (status != ENC_OK) return status;
    enc_range_writer_init(&tile.writer, data, capacity);
    tile.state.writer = &tile.writer;
    tile.state.cdfs = &tile.cdfs;
    tile.state.width = width;
    tile.state.height = height;
    tile.state.levels = 0;
    tile.state.levels_per_block = 64U;
    tile.state.secondary_tx_cdf = tile.secondary_tx_cdf;
    tile.state.q_context = qindex <= 90U ? 0U :
                           qindex <= 140U ? 1U :
                           qindex <= 190U ? 2U : 3U;
    tile.state.level_index = 0U;
    tile.state.modes = 0;
    tile.state.mode_count = 0U;
    tile.state.mode_index = 0U;
    tile.state.has_chroma = 0;
    tile.state.u_level = 0;
    tile.state.v_level = 0;
    for (index = 0U; index < ENC_M3_MAX_MI_COLUMNS; ++index) {
        tile.state.partition_above[index] = 0U;
        tile.state.coeff_above[index] = 0U;
        tile.state.mode_above[index] = 0U;
    }
    for (index = 0U; index < 16U; ++index) {
        tile.state.partition_left[index] = 0U;
        tile.state.coeff_left[index] = 0U;
        tile.state.mode_left[index] = 0U;
    }
    tile.search = search;
    tile.partition_search = partition_search;
    tile.choose_split = choose_split;
    tile.opaque = opaque;
    color.base.writer = &tile.writer;
    color.base.cdfs = &tile.cdfs;
    color.base.width = width;
    color.base.height = height;
    color.base.levels = 0;
    color.base.levels_per_block = 64U;
    color.base.secondary_tx_cdf = tile.secondary_tx_cdf;
    color.base.q_context = tile.state.q_context;
    color.base.level_index = 0U;
    color.base.modes = 0;
    color.base.mode_count = 0U;
    color.base.mode_index = 0U;
    color.base.has_chroma = 0;
    color.base.u_level = 0;
    color.base.v_level = 0;
    color.plane_levels[0U] = 0;
    color.plane_levels[1U] = u_levels;
    color.plane_levels[2U] = v_levels;
    color.level_index = 0U;
    color.chroma_level_index = 0U;
    color.chroma_coefficient_offset[0U] = 0U;
    color.chroma_coefficient_offset[1U] = 0U;
    color.chroma_ac = 1;
    color.chroma_modes = 0;
    color.uv = uv;
    color.chroma_mode_count = 0U;
    color.chroma_mode_index = 0U;
    color.luma_modes = luma_modes;
    color.luma_grid = luma_grid;
    color.uv_splits = uv_splits;
    color.luma_mode_count = luma_mode_count;
    color.luma_mode_index = 0U;
    color.luma_mode = 0U;
    color.chroma_format_idc = chroma_format_idc;
    for (index = 0U; index < ENC_M3_MAX_MI_COLUMNS; ++index) {
        color.base.partition_above[index] = 0U;
        color.base.coeff_above[index] = 0U;
        color.base.mode_above[index] = 0U;
        color.chroma_above[0U][index] = 0U;
        color.chroma_above[1U][index] = 0U;
    }
    status = ENC_OK;
    for (row = 0U;
         row < ((height + 7U) / 8U) * 2U && status == ENC_OK;
         row += 16U) {
        for (index = 0U; index < 16U; ++index) {
            tile.state.partition_left[index] = 0U;
            tile.state.coeff_left[index] = 0U;
            tile.state.mode_left[index] = 0U;
            color.base.partition_left[index] = 0U;
            color.base.coeff_left[index] = 0U;
            color.base.mode_left[index] = 0U;
            color.chroma_left[0U][index] = 0U;
            color.chroma_left[1U][index] = 0U;
        }
        for (column = 0U;
             column < ((width + 7U) / 8U) * 2U && status == ENC_OK;
             column += 16U) {
            size_t chroma_columns = ((width + 7U) / 8U) * 2U;
            size_t chroma_rows = ((height + 7U) / 8U) * 2U;
            status = m3_rd_large_partition(&tile, row, column, 16U, 16U);
            if (status != ENC_OK) return status;
            color.vertical_root = tile.vertical_root;
            if (color.vertical_root) {
                status = write_m3_color_partition(&color, row, column, 8U, 16U);
                if (status == ENC_OK)
                    status = write_m3_color_partition(&color, row, column + 8U, 8U, 16U);
            } else if (chroma_columns - column > 8U &&
                chroma_rows - row > 8U) {
                status = write_m3_color_partition(
                    &color, row, column, 16U, 8U);
                if (status == ENC_OK) {
                    status = write_m3_color_partition(
                        &color, row + 8U, column, 16U, 8U);
                }
            } else {
                status = write_m3_color_partition(
                    &color, row, column, 16U, 16U);
            }
        }
    }
    if (status != ENC_OK) return status;
    if (tile.state.level_index != block_count ||
        color.chroma_level_index != expected_chroma_levels ||
        color.chroma_coefficient_offset[0U] != chroma_level_count ||
        color.chroma_coefficient_offset[1U] != chroma_level_count) {
        return ENC_INVALID_ARGUMENT;
    }
    if (luma_modes != 0 && luma_mode_count != 1U &&
        color.luma_mode_index != luma_mode_count) {
        return ENC_INVALID_ARGUMENT;
    }
    if (enc_range_writer_finish(&tile.writer) != ENC_OK) {
        return enc_range_writer_status(&tile.writer);
    }
    *size = enc_range_writer_bytes_used(&tile.writer);
    return ENC_OK;
}

EncStatus enc_ac8x8_rd_yuv_chroma_grid_tile_q(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height,
    const int16_t *u_levels, const int16_t *v_levels,
    size_t chroma_level_count, unsigned int chroma_format_idc,
    unsigned int qindex, const uint8_t *luma_modes,
    size_t luma_mode_count, EncAc8x8RdLeafSearch search, void *opaque) {
    return m3_rd_yuv_chroma_grid_tile_q(
        data, capacity, size, width, height, u_levels, v_levels,
        chroma_level_count, chroma_format_idc, qindex, luma_modes,
        luma_mode_count, search, 0, opaque, 0, 0, 0, 0U, 0);
}

EncStatus enc_partition_rd_yuv_chroma_grid_tile_q(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height,
    const int16_t *u_levels, const int16_t *v_levels,
    size_t chroma_level_count, unsigned int chroma_format_idc,
    unsigned int qindex, const uint8_t *luma_modes,
    size_t luma_mode_count, EncPartitionRdLeafSearch search, void *opaque) {
    return m3_rd_yuv_chroma_grid_tile_q(
        data, capacity, size, width, height, u_levels, v_levels,
        chroma_level_count, chroma_format_idc, qindex, luma_modes,
        luma_mode_count, 0, search, opaque, 0, 0, 0, 0U, 0);
}

EncStatus enc_rect_rd_color_tile(
    void *data, size_t capacity, size_t *size, size_t width, size_t height,
    const int16_t *u, const int16_t *v, size_t chroma_count,
    unsigned int format, unsigned int qindex, const uint8_t *luma_grid,
    const uint8_t *uv_splits, size_t uv_split_count, const EncUvMode *uv,
    EncPartitionRdLeafSearch search, void *opaque, EncRdSplitSearch choose_split) {
    if (!luma_grid || !choose_split || !uv_splits ||
        uv_split_count > (width / 16U) * (height / 16U)) return ENC_INVALID_ARGUMENT;
    return m3_rd_yuv_chroma_grid_tile_q(data, capacity, size, width, height,
        u, v, chroma_count, format, qindex, 0, 0U, 0, search, opaque,
        choose_split, luma_grid, uv_splits, uv_split_count, uv);
}

EncStatus enc_m3_intra_yuv_grid_tile_q(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height,
    const int16_t *y_levels, const int16_t *u_levels,
    const int16_t *v_levels, size_t level_count,
    const uint8_t *luma_modes, size_t luma_mode_count,
    const uint8_t *chroma_modes, size_t chroma_mode_count,
    unsigned int chroma_format_idc, unsigned int qindex) {
    return enc_m3_yuv_grid_tile_q(
        data, capacity, size, width, height,
        y_levels, u_levels, v_levels, level_count,
        luma_modes, luma_mode_count, chroma_modes, chroma_mode_count,
        chroma_format_idc, qindex, 1U, 0, 0U, 0);
}

EncStatus enc_m3_dc_i420_single_leaf_tile_q(
    void *data, size_t capacity, size_t *size,
    size_t width, size_t height,
    const int16_t *y_levels, size_t y_level_count,
    int16_t u_level, int16_t v_level, unsigned int qindex) {
    EncSyntaxCdfs cdfs;
    EncRangeWriter writer;
    EncM3TileState state;
    size_t coded_width;
    size_t coded_height;
    size_t index;
    EncStatus status;
    if (size == 0 || (data == 0 && capacity != 0U) || y_levels == 0 ||
        width == 0U || width > 16U || height == 0U || height > 16U ||
        qindex == 0U || qindex > 255U) {
        return ENC_INVALID_ARGUMENT;
    }
    coded_width = (width + 7U) & ~(size_t)7U;
    coded_height = (height + 7U) & ~(size_t)7U;
    if (coded_width != coded_height ||
        y_level_count != (coded_width / 8U) * (coded_height / 8U)) {
        return ENC_UNSUPPORTED;
    }
    *size = 0U;
    status = enc_syntax_cdfs_init(&cdfs);
    if (status != ENC_OK) return status;
    enc_range_writer_init(&writer, data, capacity);
    state.writer = &writer;
    state.cdfs = &cdfs;
    state.width = width;
    state.height = height;
    state.levels = y_levels;
    state.levels_per_block = 1U;
    state.secondary_tx_cdf = 0;
    state.q_context = qindex <= 90U ? 0U :
                      qindex <= 140U ? 1U :
                      qindex <= 190U ? 2U : 3U;
    state.level_index = 0U;
    state.modes = 0;
    state.mode_count = 0U;
    state.mode_index = 0U;
    state.has_chroma = 1;
    state.u_level = u_level;
    state.v_level = v_level;
    for (index = 0U; index < ENC_M3_MAX_MI_COLUMNS; ++index) {
        state.partition_above[index] = 0U;
        state.coeff_above[index] = 0U;
        state.mode_above[index] = 0U;
    }
    for (index = 0U; index < 16U; ++index) {
        state.partition_left[index] = 0U;
        state.coeff_left[index] = 0U;
        state.mode_left[index] = 0U;
    }
    status = write_m3_partition(&state, 0U, 0U, 64U);
    if (status != ENC_OK) return status;
    if (enc_range_writer_finish(&writer) != ENC_OK) {
        return enc_range_writer_status(&writer);
    }
    *size = enc_range_writer_bytes_used(&writer);
    return ENC_OK;
}

EncStatus enc_m3_dc_tile(void *data, size_t capacity, size_t *size,
                         unsigned int quant_level, unsigned int sign) {
    int16_t level;
    if (quant_level > 32767U || sign > 1U) return ENC_INVALID_ARGUMENT;
    level = (int16_t)quant_level;
    if (sign != 0U) level = (int16_t)-level;
    return enc_m3_dc_grid_tile(
        data, capacity, size, 8U, 8U, &level, 1U);
}
