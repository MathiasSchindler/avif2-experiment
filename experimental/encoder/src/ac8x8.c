#include "encoder/ac8x8.h"
#include "encoder/cdef.h"
#include "encoder/directional.h"
#include "encoder/restoration.h"
#include "encoder/obu.h"
#include "encoder/syntax.h"
#include "encoder/writer.h"
#include "quant.h"

enum {
    SEARCH_SAFE = 1,
    SEARCH_DISTORTION = 2,
    SEARCH_TWO_POSITIONS = 4,
    SEARCH_BROAD = 8
};

enum {
    RD_FIXED = 0,
    RD_COLOR_FIXED,
    RD_PARTITION,
    RD_PARTITION_ADST,
    RD_RECT,
    RD_TREE,
    RD_ANGULAR,
    RD_EXTENDED,
    RD_JOINT,
    RD_TRANSFORMS,
    RD_LARGE_AC,
    RD_FLEX,
    RD_TRELLIS,
    RD_COMPETE,
    RD_SUPER
};

enum {
    LUMA_SELECT = 0,
    LUMA_REPLAY,
    LUMA_FINAL,
    LUMA_TREE,
    LUMA_JOINT,
    LUMA_TRELLIS,
    LUMA_COMPETE,
    LUMA_SUPER
};

static const int16_t dct8[8U][8U] = {
    {64, 64, 64, 64, 64, 64, 64, 64},
    {89, 75, 50, 18, -18, -50, -75, -89},
    {83, 35, -35, -83, -83, -35, 35, 83},
    {75, -18, -89, -50, 50, 89, 18, -75},
    {64, -64, -64, 64, 64, -64, -64, 64},
    {50, -89, 18, 75, -75, -18, 89, -50},
    {35, -83, 83, -35, -35, 83, -83, 35},
    {18, -50, 75, -89, 89, -75, 50, -18}
};

static const int16_t dct4[4U][4U] = {
    {64, 64, 64, 64},
    {83, 35, -35, -83},
    {64, -64, -64, 64},
    {35, -83, 83, -35}
};

#include "normative_dct16.inc"

typedef struct {
    const int16_t (*row)[8];
    const int16_t (*col)[8];
} EncBasis8;

static const int16_t identity8[8][8] = {
    [0][0] = 181, [1][1] = 181, [2][2] = 181, [3][3] = 181,
    [4][4] = 181, [5][5] = 181, [6][6] = 181, [7][7] = 181
};

/* Transform_1d_Type lists the horizontal kernel first. */
static const EncBasis8 bases8[] = {
    {dct8, dct8}, {dct8, adst8}, {adst8, dct8}, {adst8, adst8},
    {dct8, fdst8}, {fdst8, dct8}, {fdst8, fdst8},
    {fdst8, adst8}, {adst8, fdst8}, {identity8, identity8},
    {identity8, dct8}, {dct8, identity8}, {identity8, adst8}, {adst8, identity8}
};

static unsigned int tx8_type(uint8_t mode, unsigned int token) {
    uint8_t joint, base;
    int8_t delta;
    if (token == 0U) return 0U;
    if (token == 1U) return 3U;
    mode -= (uint8_t)(enc_directional_line(mode) * ENC_DIRECTIONAL_COUNT);
    if (token > 6U || !enc_directional_token_to_joint(mode, &joint) ||
        !enc_directional_joint_to_mode(joint, &base, &delta)) return UINT8_MAX;
    return intra_tx8[base][token];
}

static const uint8_t scan8[64U] = {
    0U, 8U, 1U, 16U, 9U, 2U, 24U, 17U, 10U, 3U, 32U, 25U, 18U, 11U,
    4U, 40U, 33U, 26U, 19U, 12U, 5U, 48U, 41U, 34U, 27U, 20U, 13U,
    6U, 56U, 49U, 42U, 35U, 28U, 21U, 14U, 7U, 57U, 50U, 43U, 36U,
    29U, 22U, 15U, 58U, 51U, 44U, 37U, 30U, 23U, 59U, 52U, 45U,
    38U, 31U, 60U, 53U, 46U, 39U, 61U, 54U, 47U, 62U, 55U, 63U
};

static EncStatus enc_ac8x8_i400_rd_workspace(
    const uint8_t *input, size_t width, size_t height, size_t stride,
    unsigned int qindex, void *workspace, size_t workspace_capacity,
    void *stream, size_t stream_capacity, uint8_t *reconstruction,
    size_t reconstruction_capacity, EncAc8x8Result *result);
static EncStatus enc_ac8x8_i400_partition_rd_workspace(
    const uint8_t *input, size_t width, size_t height, size_t stride,
    unsigned int qindex, void *workspace, size_t workspace_capacity,
    void *stream, size_t stream_capacity, uint8_t *reconstruction,
    size_t reconstruction_capacity, EncAc8x8Result *result);

static int clip_int(int low, int high, int value) {
    if (value < low) return low;
    if (value > high) return high;
    return value;
}

static int round_shift(int value, unsigned int bits) {
    if (!bits) return value;
    /* Bias before shifting to round negative sums without signed division. */
    uint32_t biased = (uint32_t)value + UINT32_C(0x80000000) + (1U << (bits - 1U));
    return (int)(biased >> bits) - (int)(UINT32_C(0x80000000) >> bits);
}

static const int16_t *chroma_basis(size_t size, size_t frequency, int adst) {
    if (size == 4U) return dct4[frequency];
    if (size == 8U) return adst ? adst8[frequency] : dct8[frequency];
    return adst ? adst16[frequency] : dct16[frequency];
}

static size_t chroma_scan_position(
    size_t width, size_t height, size_t rank) {
    size_t diagonal;
    size_t seen = 0U;
    for (diagonal = 0U; diagonal < width + height - 1U; ++diagonal) {
        size_t row = diagonal < height ? diagonal : height - 1U;
        size_t minimum = diagonal >= width ? diagonal - width + 1U : 0U;
        for (;;) {
            if (seen == rank) return row * width + diagonal - row;
            ++seen;
            if (row == minimum) break;
            --row;
        }
    }
    return 0U;
}

static int overlap(
    const void *a, size_t a_size, const void *b, size_t b_size) {
    uintptr_t aa = (uintptr_t)a;
    uintptr_t bb = (uintptr_t)b;
    if (a_size == 0U || b_size == 0U) return 0;
    if (a_size > UINTPTR_MAX - aa || b_size > UINTPTR_MAX - bb) return 1;
    return aa < bb + b_size && bb < aa + a_size;
}

static void clear_result(EncAc8x8Result *result) {
    size_t index;
    if (result == 0) return;
    result->stream_size = 0U;
    result->baseline_stream_size = 0U;
    result->candidate_stream_size = 0U;
    result->squared_error = 0U;
    result->baseline_squared_error = 0U;
    result->candidate_squared_error = 0U;
    result->pixel_count = 0U;
    result->workspace_size = 0U;
    result->searched_blocks = 0U;
    result->ac_blocks = 0U;
    result->candidate_trials = 0U;
    for (index = 0U; index < 7U; ++index) {
        result->rd_mode_counts[index] = 0U;
    }
    for (index = 0U; index < 3U; ++index) {
        result->rd_residual_counts[index] = 0U;
    }
    for (index = 0U; index < 2U; ++index) {
        result->rd_partition_counts[index] = 0U;
        result->rd_transform_counts[index] = 0U;
    }
    result->qindex = 0U;
    result->admitted = 0;
    result->rd_broad_selected = 0;
    result->rd_partition_selected = 0;
    result->rd_horizontal_splits = 0U;
    result->rd_vertical_splits = 0U;
    result->tree = (EncTreeStats){0};
    result->cdef_strength = 0U;
    result->restoration_units = 0U;
    result->adst_blocks = 0U;
    result->deblock_mask = 0U;
}

EncStatus enc_ac8x8_query_workspace(
    size_t width, size_t height, EncAc8x8WorkspaceLayout *layout) {
    EncM3WorkspaceLayout legacy;
    EncAc8x8WorkspaceLayout candidate;
    size_t padded;
    size_t coeff_count;
    size_t coeff_bytes;
    size_t size;
    size_t streams;
    EncStatus status;
    if (layout == 0) return ENC_INVALID_ARGUMENT;
    status = enc_m3_query_workspace(width, height, &legacy);
    if (status != ENC_OK) return status;
    if (!enc_size_multiply(legacy.padded_width, legacy.padded_height, &padded) ||
        !enc_size_multiply(legacy.block_count, 64U, &coeff_count) ||
        !enc_size_multiply(coeff_count, sizeof(int16_t), &coeff_bytes) ||
        !enc_size_multiply(legacy.stream_capacity, 4U, &streams) ||
        !enc_size_add(legacy.size, legacy.pixel_count, &size) ||
        !enc_size_add(size, legacy.stream_capacity, &size) ||
        !enc_size_add(size, padded, &size) ||
        !enc_size_add(size, ENC_M3_WORKSPACE_ALIGNMENT - 1U, &size) ||
        !enc_size_add(size, coeff_bytes, &size) ||
        !enc_size_add(size, legacy.block_count, &size) ||
        !enc_size_add(size, legacy.block_count, &size) ||
        !enc_size_add(size, streams, &size)) {
        return ENC_OVERFLOW;
    }
    candidate.size = size;
    candidate.alignment = ENC_M3_WORKSPACE_ALIGNMENT;
    candidate.stream_capacity = legacy.stream_capacity;
    candidate.pixel_count = legacy.pixel_count;
    candidate.block_count = legacy.block_count;
    *layout = candidate;
    return ENC_OK;
}

static uint8_t prediction(
    const uint8_t *reconstruction, size_t padded_width,
    size_t block_x, size_t block_y) {
    uint8_t above[8U];
    uint8_t left[8U];
    size_t index;
    if (block_y == 0U && block_x == 0U) return 128U;
    if (block_y != 0U) {
        for (index = 0U; index < 8U; ++index) {
            above[index] = reconstruction[
                (block_y - 1U) * padded_width + block_x + index];
        }
    }
    if (block_x != 0U) {
        for (index = 0U; index < 8U; ++index) {
            left[index] = reconstruction[
                (block_y + index) * padded_width + block_x - 1U];
        }
    }
    return enc_m3_dc_prediction(
        block_y != 0U ? above : 0, block_x != 0U ? left : 0, 8U);
}

static void source_block(
    const uint8_t *input, size_t width, size_t height, size_t stride,
    size_t block_x, size_t block_y, uint8_t samples[64U]) {
    size_t y;
    size_t x;
    for (y = 0U; y < 8U; ++y) {
        size_t sy = block_y + y < height ? block_y + y : height - 1U;
        for (x = 0U; x < 8U; ++x) {
            size_t sx = block_x + x < width ? block_x + x : width - 1U;
            samples[y * 8U + x] = input[sy * stride + sx];
        }
    }
}

static void forward_basis8(
    const uint8_t samples[64U], const uint8_t prediction[64U],
    int analysis[64U], EncBasis8 basis, size_t frequencies) {
    int rows[64U];
    size_t v;
    size_t u;
    size_t y;
    size_t x;
    for (y = 0U; y < 8U; ++y) {
        for (u = 0U; u < frequencies; ++u) {
            int sum = 0;
            for (x = 0U; x < 8U; ++x) {
                sum += ((int)samples[y * 8U + x] -
                        (int)prediction[y * 8U + x]) * basis.row[u][x];
            }
            rows[y * 8U + u] = sum;
        }
    }
    for (v = 0U; v < frequencies; ++v) {
        for (u = 0U; u < frequencies; ++u) {
            int sum = 0;
            for (y = 0U; y < 8U; ++y) {
                sum += rows[y * 8U + u] * basis.col[v][y];
            }
            analysis[v * 8U + u] = round_shift(sum, 12U);
        }
    }
}

static int dequant8(int level, uint32_t q) {
    unsigned int magnitude = (unsigned int)(level < 0 ? -level : level);
    int value = (int)((magnitude * q + 4U) >> 3U);
    return clip_int(-32768, 32767, level < 0 ? -value : value);
}

static uint64_t reconstruct8_until(
    const uint8_t samples[64U], const int16_t levels[64U],
    const uint8_t prediction[64U], uint32_t q, uint8_t output[64U],
    uint64_t max_sse, EncBasis8 basis) {
    int coeff[64U];
    int rows[64U];
    uint64_t error = 0U;
    size_t y;
    size_t x;
    size_t index;
    for (index = 0U; index < 64U; ++index) {
        coeff[index] = dequant8(levels[index], q);
    }
    for (y = 0U; y < 8U; ++y) {
        for (x = 0U; x < 8U; ++x) {
            int sum = 0;
            for (index = 0U; index < 8U; ++index) {
                sum += basis.row[index][x] * coeff[y * 8U + index];
            }
            rows[y * 8U + x] =
                clip_int(-32768, 32767, round_shift(sum, 7U));
        }
    }
    for (y = 0U; y < 8U; ++y) {
        for (x = 0U; x < 8U; ++x) {
            int sum = 0;
            int value;
            int difference;
            for (index = 0U; index < 8U; ++index) {
                sum += basis.col[index][y] * rows[index * 8U + x];
            }
            value = clip_int(
                0, 255, (int)prediction[y * 8U + x] +
                clip_int(-256, 255, round_shift(sum, 11U)));
            output[y * 8U + x] = (uint8_t)value;
            difference = (int)samples[y * 8U + x] - value;
            error += (uint64_t)(difference * difference);
        }
        if (error > max_sse) break;
    }
    return error;
}

static uint64_t reconstruct8(
    const uint8_t samples[64U], const int16_t levels[64U],
    const uint8_t prediction[64U], uint32_t q, uint8_t output[64U]) {
    return reconstruct8_until(samples, levels, prediction, q, output, UINT64_MAX, bases8[0]);
}

static void reconstruct_dc8(int level, const uint8_t prediction[64],
                            uint32_t q, uint8_t output[64]) {
    int row = round_shift(dequant8(level, q) * 64, 7);
    int residual = round_shift(row * 64, 11);
    for (size_t i = 0; i < 64; ++i) {
        output[i] = (uint8_t)clip_int(0, 255, prediction[i] + residual);
    }
}

static void source_transform(
    const uint8_t *input, size_t width, size_t height, size_t stride,
    size_t block_x, size_t block_y, size_t block_width, size_t block_height,
    uint8_t samples[256U]) {
    size_t y;
    size_t x;
    for (y = 0U; y < block_height; ++y) {
        size_t sy = block_y + y < height ? block_y + y : height - 1U;
        for (x = 0U; x < block_width; ++x) {
            size_t sx = block_x + x < width ? block_x + x : width - 1U;
            samples[y * block_width + x] = input[sy * stride + sx];
        }
    }
}

static uint64_t reconstruct_dc16(
    const uint8_t samples[256U], int level, const uint8_t prediction[256U],
    uint32_t q, uint8_t output[256U]) {
    unsigned int magnitude = level < 0 ? (unsigned int)-level : (unsigned int)level;
    int dequant = (int)((magnitude * q + 4U) >> 3U);
    int row = clip_int(-32768, 32767, level < 0 ? -dequant : dequant);
    int residual = clip_int(-256, 255, round_shift(row, 7U));
    uint64_t error = 0U;
    size_t index;
    for (index = 0U; index < 256U; ++index) {
        int value = clip_int(0, 255, prediction[index] + residual);
        int difference = (int)samples[index] - value;
        output[index] = (uint8_t)value;
        error += (uint64_t)(difference * difference);
    }
    return error;
}

static uint64_t search_dc16(
    const uint8_t samples[256U], const uint8_t prediction[256U],
    uint32_t q, int16_t *dc, uint8_t reconstructed[256U]) {
    int64_t sum = 0;
    int ideal;
    int choices[6U];
    uint64_t best_error = UINT64_MAX;
    size_t index;
    size_t choice;
    for (index = 0U; index < 256U; ++index) {
        sum += (int)samples[index] - (int)prediction[index];
    }
    ideal = (int)((sum * 4) / q);
    ideal = clip_int(
        -(int)ENC_AC8X8_LEVEL_LIMIT, (int)ENC_AC8X8_LEVEL_LIMIT, ideal);
    choices[0U] = 0;
    choices[1U] = ideal - 2;
    choices[2U] = ideal - 1;
    choices[3U] = ideal;
    choices[4U] = ideal + 1;
    choices[5U] = ideal + 2;
    for (choice = 0U; choice < 6U; ++choice) {
        uint8_t output[256U];
        int value = clip_int(
            -(int)ENC_AC8X8_LEVEL_LIMIT,
            (int)ENC_AC8X8_LEVEL_LIMIT, choices[choice]);
        uint64_t error;
        error = reconstruct_dc16(samples, value, prediction, q, output);
        if (error < best_error) {
            best_error = error;
            *dc = (int16_t)value;
            for (index = 0U; index < 256U; ++index) {
                reconstructed[index] = output[index];
            }
        }
    }
    return best_error;
}

static size_t nonzero_count(const int16_t levels[64U]) {
    size_t count = 0U;
    size_t index;
    for (index = 0U; index < 64U; ++index) count += levels[index] != 0;
    return count;
}

static int has_ac8(const int16_t *levels) {
    size_t i;
    for (i = 1U; i < 64U; ++i) if (levels[i]) return 1;
    return 0;
}

static uint64_t rd_cost(
    uint64_t sse, size_t bits, uint32_t q) {
    uint64_t lambda = (uint64_t)q * q;
    if (lambda < 1024U) lambda = 1024U;
    return sse * 4096U + lambda * bits;
}

static int candidate_better(
    uint64_t cost, uint64_t sse, size_t rate, const int16_t levels[64U],
    uint64_t best_cost, uint64_t best_sse, size_t best_rate,
    const int16_t best[64U]) {
    size_t index;
    unsigned int magnitude = 0U;
    unsigned int best_magnitude = 0U;
    if (cost != best_cost) return cost < best_cost;
    if (sse != best_sse) return sse < best_sse;
    if (rate != best_rate) return rate < best_rate;
    for (index = 0U; index < 64U; ++index) {
        magnitude += levels[index] < 0 ?
            (unsigned int)(-levels[index]) : (unsigned int)levels[index];
        best_magnitude += best[index] < 0 ?
            (unsigned int)(-best[index]) : (unsigned int)best[index];
    }
    if (magnitude != best_magnitude) return magnitude < best_magnitude;
    for (index = 0U; index < 64U; ++index) {
        if (levels[index] != best[index]) return levels[index] < best[index];
    }
    return 0;
}

static int ac8x8_is_safe_position(size_t candidate) {
    return candidate == 0U || candidate == 1U ||
           candidate == 2U || candidate == 8U ||
           candidate == 9U || candidate == 10U ||
           candidate == 16U || candidate == 17U;
}

static void search_block_collect_positions(
    const int analysis[64U], int full_search, int safe_positions,
    size_t position_count, size_t *positions) {
    size_t index;
    size_t count = 0U;
    int magnitudes[ENC_AC8X8_MAX_POSITIONS];
    /* The last safe position (10) is at scan rank eight. */
    size_t ranks = !full_search ? 1U : safe_positions > 0 ? 9U : 64U;
    for (index = 0U; index < ranks; ++index) {
        size_t candidate = scan8[index];
        size_t slot = count;
        int value;
        if ((safe_positions > 0 && !ac8x8_is_safe_position(candidate)) ||
            (safe_positions < 0 && ac8x8_is_safe_position(candidate))) continue;
        value = analysis[candidate] < 0 ? -analysis[candidate] : analysis[candidate];
        while (slot > 0U && value > magnitudes[slot - 1U]) {
            if (slot < position_count) {
                positions[slot] = positions[slot - 1U];
                magnitudes[slot] = magnitudes[slot - 1U];
            }
            --slot;
        }
        if (slot < position_count) {
            positions[slot] = candidate;
            magnitudes[slot] = value;
            if (count < position_count) ++count;
        }
    }
}

/* One level edit affects just one horizontal row. Keep both passes'
 * unrounded sums so the change crosses the rounding boundary exactly. */
typedef struct {
    int horizontal[64];
    int vertical[64];
} EncInverse8;

static void inverse8_delta(
    const EncInverse8 *state, const int16_t basis[8][8], size_t position,
    int change, int delta[8]) {
    const int *row = state->horizontal + position / 8U * 8U;
    for (size_t x = 0; x < 8; ++x) {
        int next = row[x] + basis[position % 8][x] * change;
        delta[x] = clip_int(-32768, 32767, round_shift(next, 7)) -
                   clip_int(-32768, 32767, round_shift(row[x], 7));
    }
}

static void inverse8_commit(
    EncInverse8 *state, EncBasis8 basis, size_t position,
    int before, int after, uint32_t q) {
    if (before == after) return;
    int change = dequant8(after, q) - dequant8(before, q);
    int delta[8];
    inverse8_delta(state, basis.row, position, change, delta);
    for (size_t x = 0; x < 8; ++x) {
        state->horizontal[position / 8 * 8 + x] += basis.row[position % 8][x] * change;
    }
    for (size_t y = 0; y < 8; ++y) {
        for (size_t x = 0; x < 8; ++x) {
            state->vertical[y * 8 + x] += basis.col[position / 8][y] * delta[x];
        }
    }
}

static uint32_t inverse8_trial(
    const EncInverse8 *state, EncBasis8 basis, size_t position,
    int before, int after, uint32_t q, const uint8_t samples[64],
    const uint8_t prediction[64], uint64_t limit) {
    int delta[8];
    uint32_t error = 0;
    inverse8_delta(state, basis.row, position, dequant8(after, q) - dequant8(before, q), delta);
    for (size_t y = 0; y < 8; ++y) {
        int scale = basis.col[position / 8][y];
        for (size_t x = 0; x < 8; ++x) {
            size_t i = y * 8 + x;
            int sum = state->vertical[i] + scale * delta[x];
            /* Clipping to 8-bit samples subsumes the residual clip. */
            int value = clip_int(0, 255, prediction[i] + round_shift(sum, 11));
            int diff = samples[i] - value;
            error += (uint32_t)(diff * diff);
        }
        if (error > limit) break;
    }
    return error;
}

enum { TRELLIS_WIDTH = 4, TRELLIS_CHOICES = 5, TRELLIS_POSITIONS = ENC_AC8X8_MAX_NONZERO_BROAD };

typedef struct {
    int16_t levels[64];
    uint64_t cost, sse;
    size_t rate_q4, parent;
} EncTrellisPath;

static int trellis_better(const EncTrellisPath *a, const EncTrellisPath *b) {
    return candidate_better(a->cost, a->sse, a->rate_q4, a->levels,
                            b->cost, b->sse, b->rate_q4, b->levels);
}

/* Unvisited positions retain their original levels. Each state is therefore
 * a complete encodable block, including its own EOB and adaptive rate. */
static EncStatus trellis8(const EncTxRate *prefix, const uint8_t samples[64],
    const uint8_t prediction[64], uint32_t q, const int16_t seed[64],
    const int analysis[64], const uint8_t *positions, size_t count,
    size_t allowance_q4, EncTrellisPath *winner, size_t *seed_rate_q4, size_t *trials) {
    /* For a two-position search we can retain every first edit. */
    const size_t width = count == 2U ? TRELLIS_CHOICES : TRELLIS_WIDTH;
    EncTrellisPath paths[2][TRELLIS_CHOICES];
    EncInverse8 sums[2][TRELLIS_CHOICES];
    EncTrellisPath *initial = &paths[0][0];
    size_t active = 1;
    uint8_t decoded[64];
    enc_memory_fill(&sums[0][0], 0, sizeof(EncInverse8));
    for (size_t i = 0; i < 64; ++i) {
        initial->levels[i] = seed[i];
        if (seed[i]) inverse8_commit(&sums[0][0], bases8[0], i, 0, seed[i], q);
    }
    EncStatus status = enc_rd_tx_rate_q4(prefix, seed, &initial->rate_q4);
    if (status != ENC_OK) return status;
    initial->sse = reconstruct8(samples, seed, prediction, q, decoded);
    initial->cost = rd_cost(initial->sse * 16U, initial->rate_q4, q);
    initial->parent = 0;
    *winner = *initial;
    uint64_t ceiling = initial->sse;
    *seed_rate_q4 = initial->rate_q4;
    size_t budget = initial->rate_q4 + allowance_q4;
    for (size_t depth = 0; depth < count; ++depth) {
        size_t src = depth & 1U, dst = src ^ 1U;
        size_t pos = positions[depth];
        int level = seed[pos];
        int sign = level < 0 || (!level && analysis[pos] < 0) ? -1 : 1;
        int ideal = clip_int(-127, 127, analysis[pos] * 8 / (int)q);
        int values[TRELLIS_CHOICES] = {level, 0, level - sign, level + sign, ideal};
        size_t used = 0, worst = 0;
        for (size_t parent = 0; parent < active; ++parent) {
            const EncTrellisPath *path = &paths[src][parent];
            for (size_t j = 0; j < TRELLIS_CHOICES; ++j) {
                int value = values[j];
                if (value < -127 || value > 127 || value * sign < 0) continue;
                size_t prior = 0;
                while (prior < j && values[prior] != value) ++prior;
                if (prior < j) continue;
                EncTrellisPath candidate = *path;
                candidate.parent = parent;
                if (j) {
                    ++*trials;
                    uint64_t limit = depth + 1 == count ? ceiling : used == width ?
                        paths[dst][worst].cost / (4096U * 16U) : UINT64_MAX;
                    if (limit < ceiling) limit = ceiling;
                    candidate.sse = inverse8_trial(&sums[src][parent], bases8[0], pos,
                        level, value, q, samples, prediction, limit);
                    if (candidate.sse > limit) continue;
                    candidate.levels[pos] = (int16_t)value;
                    status = enc_rd_tx_rate_q4(prefix, candidate.levels, &candidate.rate_q4);
                    if (status != ENC_OK) return status;
                    candidate.cost = rd_cost(candidate.sse * 16U, candidate.rate_q4, q);
                }
                /* Temporary increases can unlock a joint gain. The final
                 * choice may use only bits saved by earlier transforms. */
                if (candidate.sse <= ceiling && candidate.rate_q4 <= budget &&
                    candidate.cost < winner->cost) *winner = candidate;
                if (depth + 1 == count) continue;
                if (used < width) {
                    paths[dst][used++] = candidate;
                } else {
                    if (!trellis_better(&candidate, &paths[dst][worst])) continue;
                    paths[dst][worst] = candidate;
                }
                worst = 0;
                for (size_t k = 1; k < used; ++k) {
                    if (trellis_better(&paths[dst][worst], &paths[dst][k])) worst = k;
                }
            }
        }
        for (size_t k = 0; k < used; ++k) {
            const EncTrellisPath *path = &paths[dst][k];
            sums[dst][k] = sums[src][path->parent];
            inverse8_commit(&sums[dst][k], bases8[0], pos, level, path->levels[pos], q);
        }
        active = used;
    }
    return ENC_OK;
}

/* In the first low-band sweep only eight positions can be nonzero. All trials
 * start at the same pristine CDFs and zero skip/sign contexts for this pass. */
typedef struct {
    uint64_t keys[4096];
    uint16_t rates[4096];
    EncSyntaxCdfs cdfs;
    size_t context_plus_one;
} EncRateCache;

static EncRateCache *rd_rate_cache(uint8_t *payload, size_t capacity) {
    size_t alignment = _Alignof(EncRateCache);
    size_t offset = (alignment - (uintptr_t)payload % alignment) % alignment;
    if (capacity < offset + sizeof(EncRateCache)) return 0;
    EncRateCache *cache = (EncRateCache *)(void *)(payload + offset);
    cache->context_plus_one = 0;
    return cache;
}

static EncStatus trial_low_band_rate(EncRateCache *cache, EncSyntaxCdfs *cdfs,
    const int16_t *levels, size_t context, unsigned int token, size_t *rate) {
    _Static_assert(ENC_AC8X8_LEVEL_LIMIT_BROAD <= 127, "rate key fits signed bytes");
    /* AC signs are bypass bits; only the DC sign affects rate. */
    static const uint8_t ac[7] = {1, 2, 8, 9, 10, 16, 17};
    uint64_t key = (token << 8) | (uint8_t)levels[0];
    for (unsigned int i = 0; i < 7; ++i) {
        int level = levels[ac[i]];
        key = (key << 7) | (unsigned int)(level < 0 ? -level : level);
    }
    size_t slot = (key * UINT64_C(11400714819323198485)) >> 52;
    if (cache->rates[slot] && cache->keys[slot] == key) {
        *rate = cache->rates[slot];
        return ENC_OK;
    }
    EncStatus status = enc_ac8x8_sparse_rate(cdfs, levels, context, token, rate);
    if (status == ENC_OK && *rate <= UINT16_MAX) {
        cache->keys[slot] = key;
        cache->rates[slot] = (uint16_t)*rate;
    }
    return status;
}

static EncStatus search_block_range(
    EncSyntaxCdfs *cdfs, size_t q_context, EncRateCache *cache,
    EncInverse8 *inverse, EncBasis8 basis, unsigned int tx_token,
    const uint8_t samples[64U], const uint8_t prediction[64U],
    unsigned int qindex, uint32_t cost_q,
    const int analysis[64U], const size_t positions[ENC_AC8X8_MAX_POSITIONS],
    size_t start, size_t end, size_t nonzero_limit, int level_limit,
    int16_t best[64U],
    uint64_t *best_sse, uint64_t *best_cost, size_t *best_rate) {
    uint32_t q = qlookup(qindex);
    size_t index;
    size_t nonzero = nonzero_count(best);
    for (index = start; index < end; ++index) {
        size_t position = positions[index];
        int ideal = analysis[position] * 8 / (int)q;
        int choices[6U];
        size_t choice;
        int16_t trial[64U];
        int16_t local = best[position];
        uint64_t local_sse = *best_sse;
        uint64_t local_cost = *best_cost;
        size_t local_rate = *best_rate;
        size_t other_nonzero = nonzero - (best[position] != 0);
        for (choice = 0U; choice < 64U; ++choice) trial[choice] = best[choice];
        ideal = clip_int(-level_limit, level_limit, ideal);
        choices[0] = 0;
        choices[1] = ideal - 2;
        choices[2] = ideal - 1;
        choices[3] = ideal;
        choices[4] = ideal + 1;
        choices[5] = ideal + 2;
        for (choice = 0U; choice < 6U; ++choice) {
            uint64_t sse;
            uint64_t cost;
            size_t rate;
            int value = clip_int(-level_limit, level_limit, choices[choice]);
            if (value == best[position] || (value != 0 && other_nonzero >= nonzero_limit) ||
                (choice > 1U && value == choices[choice - 1U])) continue;
            choices[choice] = value;
            trial[position] = (int16_t)value;
            /* Even a zero-bit residual cannot recover excess distortion. */
            uint64_t ceiling = local_cost / 4096U;
            sse = inverse8_trial(inverse, basis, position, best[position], value,
                                 q, samples, prediction, ceiling);
            if (sse > ceiling) continue;
            EncStatus status = cache ? trial_low_band_rate(cache, cdfs, trial, q_context, tx_token, &rate) :
                enc_ac8x8_trial_rate(cdfs, trial, q_context, 0U, 0U, tx_token, &rate);
            if (status != ENC_OK) return status;
            cost = rd_cost(sse, rate, cost_q);
            /* Only this level differs, including for magnitude and sign ties. */
            if (cost < local_cost || (cost == local_cost &&
                (sse < local_sse || (sse == local_sse &&
                 (value * value < local * local ||
                  (value * value == local * local && value < local)))))) {
                local = (int16_t)value;
                local_sse = sse;
                local_cost = cost;
                local_rate = rate;
            }
        }
        inverse8_commit(inverse, basis, position, best[position], local, q);
        best[position] = local;
        nonzero = other_nonzero + (local != 0);
        *best_sse = local_sse;
        *best_cost = local_cost;
        *best_rate = local_rate;
    }
    return ENC_OK;
}

static EncStatus search_block_refine(
    EncSyntaxCdfs *cdfs, size_t q_context, EncInverse8 *inverse,
    const uint8_t samples[64U], const uint8_t prediction[64U],
    unsigned int qindex, uint32_t cost_q,
    const size_t positions[ENC_AC8X8_MAX_POSITIONS], size_t position_count,
    size_t nonzero_limit, int level_limit,
    int16_t best[64U],
    uint64_t *best_sse, uint64_t *best_cost, size_t *best_rate) {
    uint32_t q = qlookup(qindex);
    size_t index;
    for (index = 0U; index < position_count; ++index) {
        size_t position = positions[index];
        int base = (int)best[position];
        int choices[3U];
        int16_t trial[64U];
        size_t other_nonzero = nonzero_count(best) - (base != 0);
        for (size_t i = 0; i < 64; ++i) trial[i] = best[i];
        size_t choice;
        choices[0] = 0;
        choices[1] = base - 1;
        choices[2] = base + 1;
        for (choice = 0U; choice < 3U; ++choice) {
            uint64_t sse;
            uint64_t cost;
            size_t rate;
            int value = clip_int(-level_limit, level_limit, choices[choice]);
            if (value == base || (value && other_nonzero >= nonzero_limit)) continue;
            trial[position] = (int16_t)value;
            uint64_t ceiling = *best_cost / 4096U;
            sse = inverse8_trial(inverse, bases8[0], position, base, value,
                                 q, samples, prediction, ceiling);
            if (sse > ceiling) continue;
            EncStatus status = enc_ac8x8_trial_rate(
                cdfs, trial, q_context, 0U, 0U, 0U, &rate);
            if (status != ENC_OK) return status;
            cost = rd_cost(sse, rate, cost_q);
            if (candidate_better(cost, sse, rate, trial,
                    *best_cost, *best_sse, *best_rate, best)) {
                inverse8_commit(inverse, bases8[0], position, base, value, q);
                best[position] = (int16_t)value;
                *best_sse = sse;
                *best_cost = cost;
                *best_rate = rate;
                base = value;
            }
        }
    }
    return ENC_OK;
}

static EncStatus search_block_cached(
    const uint8_t samples[64U], const uint8_t prediction[64U],
    unsigned int qindex,
    int full_search, int search_policy, EncRateCache *cache, uint8_t mode, unsigned int tx_token,
    int16_t best[64U], uint8_t reconstructed[64U]) {
    int analysis[64U];
    EncInverse8 inverse = {0};
    uint32_t q = qlookup(qindex);
    uint64_t best_sse;
    uint64_t best_cost;
    size_t best_rate;
    size_t positions[ENC_AC8X8_MAX_POSITIONS];
    int safe_positions = (search_policy & SEARCH_SAFE) != 0;
    uint32_t cost_q = (search_policy & SEARCH_DISTORTION) != 0 ? 1U : q;
    int broad = (search_policy & SEARCH_BROAD) != 0;
    unsigned int type = tx8_type(mode, tx_token);
    if (type >= sizeof(bases8) / sizeof(bases8[0]) || (broad && tx_token)) {
        return ENC_INVALID_ARGUMENT;
    }
    EncBasis8 basis = bases8[type];
    /* Price the longer EOBs in the wide pass. Final admission uses bytes. */
    if (broad) cost_q = q * 3U / 2U;
    size_t base_count = full_search
        ? ((search_policy & SEARCH_TWO_POSITIONS) != 0 ? 2U :
           safe_positions ? 8U : ENC_AC8X8_MAX_POSITIONS)
        : 1U;
    size_t broad_count = base_count;
    size_t index;
    size_t q_context = qindex <= 90U ? 0U : qindex <= 140U ? 1U :
                       qindex <= 190U ? 2U : 3U;
    EncSyntaxCdfs local;
    EncSyntaxCdfs *cdfs = cache ? &cache->cdfs : &local;
    EncStatus status;
    if (!cache || cache->context_plus_one != q_context + 1U) {
        status = enc_syntax_ac8x8_cdfs_init(cdfs, q_context);
        if (status != ENC_OK) return status;
        if (cache) {
            enc_memory_fill(cache->rates, 0U, sizeof(cache->rates));
            cache->context_plus_one = q_context + 1U;
        }
    }
    forward_basis8(samples, prediction, analysis, basis, safe_positions && !broad ? 3U : 8U);
    for (index = 0U; index < 64U; ++index) best[index] = 0;
    search_block_collect_positions(
        analysis, full_search, safe_positions, base_count, positions);
    best_sse = 0;
    for (index = 0; index < 64; ++index) {
        int difference = samples[index] - prediction[index];
        best_sse += (unsigned int)(difference * difference);
    }
    status = enc_ac8x8_sparse_rate(cdfs, best, q_context, 0U, &best_rate);
    if (status != ENC_OK) return status;
    best_cost = rd_cost(best_sse, best_rate, cost_q);
    status = search_block_range(
        cdfs, q_context, safe_positions ? cache : 0, &inverse, basis, tx_token,
        samples, prediction, qindex, cost_q, analysis, positions,
        0U, base_count, ENC_AC8X8_MAX_NONZERO,
        broad ? (int)ENC_AC8X8_LEVEL_LIMIT_BROAD : (int)ENC_AC8X8_LEVEL_LIMIT,
        best, &best_sse, &best_cost, &best_rate);
    if (status != ENC_OK) return status;
    if (broad && full_search && (search_policy & SEARCH_TWO_POSITIONS) == 0 &&
        base_count < ENC_AC8X8_MAX_POSITIONS) {
        broad_count = ENC_AC8X8_MAX_POSITIONS;
        search_block_collect_positions(
            analysis, full_search, -1, broad_count - base_count, positions + base_count);
        status = search_block_range(
            cdfs, q_context, 0, &inverse, basis, tx_token,
            samples, prediction, qindex, cost_q, analysis, positions,
            base_count, broad_count, ENC_AC8X8_MAX_NONZERO_BROAD,
            (int)ENC_AC8X8_LEVEL_LIMIT_BROAD,
            best, &best_sse, &best_cost, &best_rate);
        if (status != ENC_OK) return status;
    }
    if (broad && full_search && (search_policy & SEARCH_TWO_POSITIONS) == 0) {
        status = search_block_refine(cdfs, q_context, &inverse,
            samples, prediction, qindex, cost_q,
            positions, broad_count, ENC_AC8X8_MAX_NONZERO_BROAD,
            (int)ENC_AC8X8_LEVEL_LIMIT_BROAD,
            best, &best_sse, &best_cost, &best_rate);
        if (status != ENC_OK) return status;
    }
    /* EOB=1 implies DCT_DCT, regardless of the trial basis. */
    if (tx_token && !has_ac8(best)) {
        reconstruct_dc8(best[0], prediction, q, reconstructed);
    } else {
        for (index = 0; index < 64; ++index) {
            reconstructed[index] = (uint8_t)clip_int(0, 255,
                prediction[index] + round_shift(inverse.vertical[index], 11));
        }
    }
    return ENC_OK;
}

static EncStatus search_block(
    const uint8_t samples[64U], const uint8_t prediction[64U], unsigned int qindex,
    int full_search, int search_policy, int16_t best[64U], uint8_t reconstructed[64U]) {
    return search_block_cached(samples, prediction, qindex, full_search, search_policy,
                               0, 0U, 0U, best, reconstructed);
}

static void constant_prediction(uint8_t value, uint8_t output[64U]) {
    size_t index;
    for (index = 0U; index < 64U; ++index) output[index] = value;
}

static uint64_t active_error(
    const uint8_t *input, size_t width, size_t height, size_t stride,
    size_t block_x, size_t block_y, const uint8_t block[64U]) {
    uint64_t error = 0U;
    size_t y;
    size_t x;
    size_t bh = block_y + 8U <= height ? 8U : height - block_y;
    size_t bw = block_x + 8U <= width ? 8U : width - block_x;
    for (y = 0U; y < bh; ++y) {
        for (x = 0U; x < bw; ++x) {
            int difference =
                (int)input[(block_y + y) * stride + block_x + x] -
                (int)block[y * 8U + x];
            error += (uint64_t)(difference * difference);
        }

    }
    return error;
}

static int forced_axis(
    size_t rows, size_t columns, size_t row, size_t column,
    size_t width, size_t height) {
    int has_rows = row + height / 2U < rows;
    int has_columns = column + width / 2U < columns;
    if (has_rows && has_columns) return 0;
    if (width == height) return has_rows && !has_columns ? 2 : 1;
    if (height > width) {
        if (!has_rows) return 1;
        if (!has_columns && width >= 4U &&
            column + width / 4U >= columns) return 1;
    } else {
        if (!has_columns) return 2;
        if (!has_rows && height >= 4U &&
            row + height / 4U >= rows) return 2;
    }
    return 0;
}

static int find_block(
    size_t rows, size_t columns, size_t row, size_t column,
    size_t width, size_t height, size_t *ordinal,
    size_t *block_x, size_t *block_y) {
    int axis;
    size_t y;
    size_t x;
    if (row >= rows || column >= columns) return 0;
    axis = forced_axis(rows, columns, row, column, width, height);
    if (axis == 1) {
        if (find_block(
                rows, columns, row, column, width, height / 2U,
                ordinal, block_x, block_y)) return 1;
        return find_block(
            rows, columns, row + height / 2U, column, width, height / 2U,
            ordinal, block_x, block_y);
    }
    if (axis == 2) {
        if (find_block(
                rows, columns, row, column, width / 2U, height,
                ordinal, block_x, block_y)) return 1;
        return find_block(
            rows, columns, row, column + width / 2U, width / 2U, height,
            ordinal, block_x, block_y);
    }
    if (width <= 4U && height <= 4U) {
        for (y = 0U; y < height * 4U; y += 8U) {
            for (x = 0U; x < width * 4U; x += 8U) {
                if (*ordinal == 0U) {
                    *block_x = column * 4U + x;
                    *block_y = row * 4U + y;
                    return 1;
                }
                --*ordinal;
            }
        }
        return 0;
    }
    axis = height >= width ? 1 : 2;
    if (axis == 1) {
        if (find_block(
                rows, columns, row, column, width, height / 2U,
                ordinal, block_x, block_y)) return 1;
        return find_block(
            rows, columns, row + height / 2U, column, width, height / 2U,
            ordinal, block_x, block_y);
    }
    if (find_block(
            rows, columns, row, column, width / 2U, height,
            ordinal, block_x, block_y)) return 1;
    return find_block(
        rows, columns, row, column + width / 2U, width / 2U, height,
        ordinal, block_x, block_y);
}

static void block_coordinates(
    size_t ordinal, size_t width, size_t height,
    size_t *block_x, size_t *block_y) {
    size_t columns = ((width + 7U) / 8U) * 2U;
    size_t rows = ((height + 7U) / 8U) * 2U;
    size_t row_blocks = (columns / 2U) * 8U;
    size_t row = (ordinal / row_blocks) * 16U;
    size_t band_height = rows - row < 16U ? rows - row : 16U;
    size_t column;
    ordinal %= row_blocks;
    column = (ordinal / (band_height * 4U)) * 16U;
    ordinal %= band_height * 4U;
    if (find_block(rows, columns, row, column, 16U, 16U, &ordinal,
                   block_x, block_y)) return;
    *block_x = 0U;
    *block_y = 0U;
}

static int rd_sample_reconstructed(
    size_t superblock_x, size_t superblock_y,
    const uint8_t cells[32U], size_t sample_x, size_t sample_y) {
    size_t cell;
    if (sample_y < superblock_y || sample_x < superblock_x ||
        sample_y >= superblock_y + 64U || sample_x >= superblock_x + 64U) {
        return sample_y < superblock_y ||
            (sample_y < superblock_y + 64U && sample_x < superblock_x);
    }
    cell = ((sample_y - superblock_y) / 4U) * 16U +
           (sample_x - superblock_x) / 4U;
    return (cells[cell / 8U] >> (cell % 8U)) & 1U;
}

static void rd_mark_reconstructed(
    size_t superblock_x, size_t superblock_y, uint8_t cells[32U],
    size_t block_x, size_t block_y, size_t block_width, size_t block_height) {
    size_t y;
    size_t x;
    for (y = block_y; y < block_y + block_height; y += 4U) {
        for (x = block_x; x < block_x + block_width; x += 4U) {
            size_t cell;
            if (x < superblock_x || y < superblock_y ||
                x >= superblock_x + 64U || y >= superblock_y + 64U) {
                continue;
            }
            cell = ((y - superblock_y) / 4U) * 16U +
                   (x - superblock_x) / 4U;
            cells[cell / 8U] |= (uint8_t)(1U << (cell % 8U));
        }
    }
}

/* Angular candidates require both edges. The corner availability mask is
 * always on the adjacent line, even when sampling a more distant line. */
static void rd_directional_edges(
    EncDirectionalEdges8 *edges, unsigned int line,
    const uint8_t *pixels, size_t stride, size_t width, size_t height,
    size_t x, size_t y, size_t sb_x, size_t sb_y, const uint8_t cells[32]) {
    size_t top = y == sb_y ? y - 1U : y - 1U - line;
    size_t left = x - 1U - line;
    edges->above_count = edges->left_count = 8U;
    for (size_t i = 8U; i < 16U && x + i < width; i += 4U) {
        if (!rd_sample_reconstructed(sb_x, sb_y, cells, x + i, y - 1U)) break;
        edges->above_count += 4U;
    }
    for (size_t i = 8U; i < 16U && y + i < height; i += 4U) {
        if (!rd_sample_reconstructed(sb_x, sb_y, cells, x - 1U, y + i)) break;
        edges->left_count += 4U;
    }
    for (size_t i = 0; i < edges->above_count; ++i) {
        edges->above[i] = pixels[top * stride + x + i];
    }
    for (size_t i = 0; i < edges->left_count; ++i) {
        edges->left[i] = pixels[(y + i) * stride + left];
    }
    for (size_t i = 0; i <= line; ++i) {
        edges->above_corner[i] = pixels[top * stride + x - 1U - i];
        edges->left_corner[i] = pixels[(y == sb_y ? top : y - 1U - i) * stride + left];
    }
}

static void rd_intra_prediction(
    uint8_t mode, const uint8_t *reconstruction, size_t padded_width,
    size_t width, size_t height, size_t block_x, size_t block_y,
    size_t superblock_x, size_t superblock_y, const uint8_t cells[32U],
    size_t block_width, size_t block_height,
    int smooth_edge, int blend, uint8_t output[256U]) {
    uint8_t above_storage[33U];
    uint8_t left[32U];
    uint8_t *above = above_storage + 1U;
    const uint8_t *above_edge = 0;
    const uint8_t *left_edge = 0;
    uint8_t corner = 128U;
    size_t edge;
    size_t above_count = 0U;
    size_t left_count = 0U;
    width = (width + 7U) & ~(size_t)7U;
    height = (height + 7U) & ~(size_t)7U;
    if (mode >= ENC_DIRECTIONAL_FIRST_TOKEN) {
        EncDirectionalEdges8 edges;
        rd_directional_edges(&edges, enc_directional_line(mode), reconstruction,
            padded_width, width, height, block_x, block_y,
            superblock_x, superblock_y, cells);
        (void)enc_directional_predict8(mode, &edges, smooth_edge, output);
        if (blend) {
            rd_directional_edges(&edges, 0U, reconstruction, padded_width,
                width, height, block_x, block_y, superblock_x, superblock_y, cells);
            (void)enc_directional_blend8(mode, &edges, output);
        }
        return;
    }
    if (block_y != 0U) {
        size_t limit = mode >= 5U && mode <= 7U
            ? 2U * block_width : block_width;
        for (edge = 0U; edge < limit; ++edge) {
            size_t edge_x = block_x + edge < width
                ? block_x + edge : width - 1U;
            if (mode >= 5U && mode <= 7U &&
                !rd_sample_reconstructed(
                    superblock_x, superblock_y, cells, edge_x, block_y - 1U)) {
                break;
            }
            above[edge] = reconstruction[
                (block_y - 1U) * padded_width + edge_x];
        }
        above_count = edge;
        above_edge = above_count == 0U ? 0 : above;
        above[-1] = above_edge == 0 ? 128U :
            block_x == 0U ? above[0U] :
                reconstruction[
                    (block_y - 1U) * padded_width + block_x - 1U];
    }
    if (block_x != 0U) {
        size_t limit = mode >= 5U && mode <= 6U &&
                block_y + block_height < height
            ? block_height + 1U
            : mode >= 5U && mode <= 7U ? block_height : block_height;
        for (edge = 0U; edge < limit; ++edge) {
            size_t edge_y = block_y + edge < height
                ? block_y + edge : height - 1U;
            if (mode >= 5U && mode <= 7U &&
                !rd_sample_reconstructed(
                    superblock_x, superblock_y, cells, block_x - 1U, edge_y)) {
                break;
            }
            left[edge] = reconstruction[edge_y * padded_width + block_x - 1U];
        }
        left_count = edge;
        left_edge = left_count == 0U ? 0 : left;
    }
    corner = above_edge != 0 && left_edge != 0 ? above[-1] :
             above_edge != 0 ? above[0U] :
             left_edge != 0 ? left[0U] : 128U;
    enc_m3_intra_prediction(
        mode, 0U, above_edge, above_count, left_edge, left_count, corner,
        block_width, block_height, output);
}

typedef struct {
    uint8_t prediction[64U];
    int16_t levels[64U];
    uint8_t decoded[64U];
    uint8_t tx_type;
} EncRdTransform;

typedef struct {
    size_t count[4U];
    EncRdTransform transforms[4U][16U];
} EncRdLeafCache;

/* Project one-axis coefficients in scan order; full identity uses all
 * spatial samples. The warm writer prices the resulting entire leaf. */
static void search_axis8(const uint8_t *samples, const uint8_t *prediction,
                         uint32_t q, unsigned int type, EncRdTransform *entry) {
    EncBasis8 basis = bases8[type];
    size_t count = type == 9U ? 64U : 24U;
    if (type != 9U) enc_memory_fill(entry->levels, 0U, sizeof(entry->levels));
    for (size_t rank = 0; rank < count; ++rank) {
        size_t i = type <= 10U ? rank : rank % 8U * 8U + rank / 8U;
        int sum = 0;
        if (type == 9U) {
            sum = (samples[i] - prediction[i]) * 181;
        } else {
            size_t start = type == 10U ? i % 8U : i / 8U * 8U;
            size_t step = type == 10U ? 8U : 1U;
            const int16_t *kernel = type == 10U ? basis.col[i / 8U] : basis.row[i % 8U];
            for (size_t j = 0; j < 8; ++j) {
                size_t pos = start + j * step;
                sum += (samples[pos] - prediction[pos]) * kernel[j];
            }
        }
        int scaled = round_shift(sum * 181, 12U) * 8;
        int magnitude = ((scaled < 0 ? -scaled : scaled) + (int)q / 2) / (int)q;
        if (magnitude > 127) magnitude = 127;
        entry->levels[i] = (int16_t)(scaled < 0 ? -magnitude : magnitude);
    }
    if (type != 9U && !has_ac8(entry->levels)) basis = bases8[0];
    (void)reconstruct8_until(samples, entry->levels, prediction, q,
                             entry->decoded, UINT64_MAX, basis);
}

static EncStatus rd_evaluate_leaf_candidate(
    EncRdLeafCache *cache, EncRateCache *rates,
    const uint8_t *input, size_t width, size_t height, size_t stride,
    uint8_t *padded_reconstruction, size_t padded_width,
    size_t leaf_x, size_t leaf_y, size_t leaf_width, size_t leaf_height,
    size_t superblock_x, size_t superblock_y, uint8_t cells[32U],
    unsigned int qindex, int search_policy, int smooth_edge, int blend, uint8_t mode,
    uint16_t tx_shape, size_t residual_kind, uint64_t error_limit, int16_t levels[4U][64U],
    uint8_t reconstruction[256U], uint64_t *squared_error) {
    uint8_t saved_reconstruction[256U];
    uint8_t saved_cells[32U];
    size_t transform_count = (leaf_width / 8U) * (leaf_height / 8U);
    uint32_t q = qlookup(qindex);
    size_t tx;
    size_t y;
    size_t x;
    EncStatus status = ENC_OK;
    if (input == 0 || padded_reconstruction == 0 || cells == 0 ||
        levels == 0 || reconstruction == 0 || squared_error == 0 ||
        leaf_width == 0U || leaf_width > 16U ||
        leaf_height == 0U || leaf_height > 16U ||
        transform_count == 0U || transform_count > 4U ||
        residual_kind > 2U) {
        return ENC_INVALID_ARGUMENT;
    }
    for (y = 0U; y < leaf_height; ++y) {
        for (x = 0U; x < leaf_width; ++x) {
            saved_reconstruction[y * leaf_width + x] =
                padded_reconstruction[
                    (leaf_y + y) * padded_width + leaf_x + x];
        }
    }
    for (x = 0U; x < sizeof(saved_cells); ++x) {
        saved_cells[x] = cells[x];
    }
    *squared_error = 0U;
    for (tx = 0U; tx < transform_count; ++tx) {
        size_t tx_x = (tx % (leaf_width / 8U)) * 8U;
        size_t tx_y = (tx / (leaf_width / 8U)) * 8U;
        uint8_t samples[64U];
        uint8_t prediction[256U];
        uint8_t decoded[64U];
        size_t index;
        source_block(
            input, width, height, stride,
            leaf_x + tx_x, leaf_y + tx_y, samples);
        rd_intra_prediction(
            mode, padded_reconstruction, padded_width, width, height,
            leaf_x + tx_x, leaf_y + tx_y, superblock_x, superblock_y,
            cells, 8U, 8U, smooth_edge, blend, prediction);
        if (residual_kind == 0U) {
            for (index = 0U; index < 64U; ++index) {
                levels[tx][index] = 0;
                decoded[index] = prediction[index];
            }
        } else {
            /* Sibling trials share one 16x16 source region and search policy.
             * Index by physical 8x8 position, not by the traversal ordinal. */
            size_t cell = ((leaf_y + tx_y) / 8U % 2U) * 2U + (leaf_x + tx_x) / 8U % 2U;
            unsigned int tx_token = tx_shape == ENC_RD_IDENTITY ? 7U :
                enc_rd_tx_token(tx_shape, tx);
            unsigned int tx_type = tx_token == 7U ? 9U : tx8_type(mode, tx_token);
            size_t slot;
            EncRdTransform *entry;
            for (slot = 0U; slot < cache->count[cell]; ++slot) {
                entry = &cache->transforms[cell][slot];
                if (entry->tx_type != tx_type) continue;
                for (index = 0U; index < 64U; ++index) {
                    if (entry->prediction[index] != prediction[index]) break;
                }
                if (index == 64U) break;
            }
            if (slot == cache->count[cell]) {
                /* Evict only the final slot when a shared cache fills. */
                size_t capacity = sizeof(cache->transforms[cell]) / sizeof(EncRdTransform);
                if (slot == capacity) --slot;
                else ++cache->count[cell];
                entry = &cache->transforms[cell][slot];
                entry->tx_type = (uint8_t)tx_type;
                for (index = 0U; index < 64U; ++index) {
                    entry->prediction[index] = prediction[index];
                }
                if (tx_type >= 9U) {
                    if (tx_type >= sizeof(bases8) / sizeof(bases8[0])) {
                        status = ENC_INVALID_ARGUMENT;
                        break;
                    }
                    search_axis8(samples, prediction, q, tx_type, entry);
                } else {
                    status = search_block_cached(samples, prediction, qindex, 1,
                        search_policy, rates, mode, tx_token, entry->levels, entry->decoded);
                }
                if (status != ENC_OK) break;
            }
            for (index = 0U; index < 64U; ++index) {
                levels[tx][index] = residual_kind == 1U && index != 0U
                    ? 0 : entry->levels[index];
                decoded[index] = entry->decoded[index];
            }
            if (residual_kind == 1U) {
                reconstruct_dc8(levels[tx][0], prediction, q, decoded);
            }
        }
        *squared_error += active_error(
            input, width, height, stride,
            leaf_x + tx_x, leaf_y + tx_y, decoded);
        if (*squared_error > error_limit) {
            status = ENC_TRIAL_PRUNED;
            break;
        }
        for (y = 0U; y < 8U; ++y) {
            for (x = 0U; x < 8U; ++x) {
                padded_reconstruction[
                    (leaf_y + tx_y + y) * padded_width +
                    leaf_x + tx_x + x] = decoded[y * 8U + x];
                reconstruction[
                    (tx_y + y) * leaf_width + tx_x + x] =
                    decoded[y * 8U + x];
            }
        }
        rd_mark_reconstructed(
            superblock_x, superblock_y, cells,
            leaf_x + tx_x, leaf_y + tx_y, 8U, 8U);
    }
    for (y = 0U; y < leaf_height; ++y) {
        for (x = 0U; x < leaf_width; ++x) {
            padded_reconstruction[
                (leaf_y + y) * padded_width + leaf_x + x] =
                saved_reconstruction[y * leaf_width + x];
        }
    }
    for (x = 0U; x < sizeof(saved_cells); ++x) {
        cells[x] = saved_cells[x];
    }
    return status;
}

static int rd_evaluate_16x16_candidate(
    const uint8_t *input, size_t width, size_t height, size_t stride,
    uint8_t *padded_reconstruction, size_t padded_width,
    size_t leaf_x, size_t leaf_y,
    size_t superblock_x, size_t superblock_y, uint8_t cells[32U],
    unsigned int qindex, uint8_t mode, size_t residual_kind,
    int16_t levels[4U][64U], uint8_t reconstruction[256U],
    uint64_t *squared_error) {
    uint8_t samples[256U];
    uint8_t prediction[256U];
    uint32_t q = qlookup(qindex);
    size_t index;
    if (leaf_x + 16U > width || leaf_y + 16U > height ||
        residual_kind > 1U) {
        return 0;
    }
    source_transform(
        input, width, height, stride, leaf_x, leaf_y, 16U, 16U, samples);
    rd_intra_prediction(
        mode, padded_reconstruction, padded_width, width, height,
        leaf_x, leaf_y, superblock_x, superblock_y, cells,
        16U, 16U, 0, 0, prediction);
    for (index = 0U; index < 256U; ++index) {
        levels[index / 64U][index % 64U] = 0;
    }
    if (residual_kind == 0U) {
        *squared_error = reconstruct_dc16(samples, 0, prediction, q, reconstruction);
    } else {
        *squared_error = search_dc16(samples, prediction, q, &levels[0][0], reconstruction);
    }
    return 1;
}

/*
 * RD is intentionally integer-only: accumulated active luma SSE is scaled by
 * 4096 and added to q(qindex)^2 times exact range-writer bits. Candidates are
 * visited in this order and equal objectives never replace an earlier one:
 * DC, vertical, horizontal, Smooth, Smooth-V, Smooth-H, Paeth; for each
 * predictor skip, DC-only, and bounded AC are visited in that order.
 */
static int rd_select_leaf(
    const uint8_t *input, size_t width, size_t height, size_t stride,
    uint8_t *padded_reconstruction, size_t padded_width,
    const uint8_t *incumbent_reconstruction, size_t incumbent_stride,
    size_t leaf_x, size_t leaf_y, size_t leaf_width, size_t leaf_height,
    size_t superblock_x, size_t superblock_y, uint8_t cells[32U],
    unsigned int qindex, int16_t *levels, uint8_t *modes,
    size_t level_index, size_t leaf_index, size_t block_count,
    size_t leaf_count, uint64_t accumulated_error, uint8_t *tile,
    size_t tile_capacity, int16_t selected_levels[4U][64U],
    uint8_t selected_reconstruction[256U], uint8_t *selected_mode,
    size_t *trial_count, uint64_t *selected_error) {
    static const uint8_t candidate_modes[7U] = {
        0U, 1U, 2U, 5U, 6U, 7U, 8U
    };
    size_t transform_count = (leaf_width / 8U) * (leaf_height / 8U);
    uint64_t best_cost = UINT64_MAX;
    int selected = 0;
    size_t mode_index;
    uint32_t q = qlookup(qindex);
    EncRdLeafCache cache;
    enc_memory_fill(cache.count, 0U, sizeof(cache.count));
    uint64_t incumbent_error = 0U;
    size_t active_height =
        leaf_y + leaf_height <= height ? leaf_height : height - leaf_y;
    size_t active_width =
        leaf_x + leaf_width <= width ? leaf_width : width - leaf_x;
    size_t y;
    size_t x;
    if (transform_count == 0U || transform_count > 4U ||
        level_index + transform_count > block_count ||
        leaf_index >= leaf_count || incumbent_reconstruction == 0 ||
        incumbent_stride < width) {
        return 0;
    }
    for (y = 0U; y < active_height; ++y) {
        for (x = 0U; x < active_width; ++x) {
            int difference =
                (int)input[(leaf_y + y) * stride + leaf_x + x] -
                (int)incumbent_reconstruction[
                    (leaf_y + y) * incumbent_stride + leaf_x + x];
            incumbent_error += (uint64_t)(difference * difference);
        }
    }
    for (mode_index = 0U; mode_index < 7U; ++mode_index) {
        size_t residual_kind;
        for (residual_kind = 0U; residual_kind < 3U; ++residual_kind) {
            int16_t trial_levels[4U][64U];
            uint8_t trial_reconstruction[256U];
            uint64_t error;
            uint64_t cost;
            size_t tile_size;
            size_t tx;
            if (rd_evaluate_leaf_candidate(
                    &cache, 0,
                    input, width, height, stride,
                    padded_reconstruction, padded_width,
                    leaf_x, leaf_y, leaf_width, leaf_height,
                    superblock_x, superblock_y, cells, qindex, 1, 0, 0,
                    candidate_modes[mode_index], 0U, residual_kind, UINT64_MAX,
                    trial_levels, trial_reconstruction, &error) != ENC_OK) {
                return 0;
            }
            for (tx = 0U; tx < transform_count; ++tx) {
                size_t index;
                for (index = 0U; index < 64U; ++index) {
                    levels[(level_index + tx) * 64U + index] =
                        trial_levels[tx][index];
                }
            }
            modes[leaf_index] = candidate_modes[mode_index];
            if (enc_ac8x8_intra_grid_tile_q(
                    tile, tile_capacity, &tile_size, width, height, levels,
                    block_count * 64U, modes, leaf_count, qindex) != ENC_OK) {
                continue;
            }
            ++*trial_count;
            if (error > incumbent_error) continue;
            cost = rd_cost(accumulated_error + error, tile_size * 8U, q);
            if (!selected || cost < best_cost) {
                size_t index;
                size_t tx;
                best_cost = cost;
                for (tx = 0U; tx < transform_count; ++tx) {
                    for (index = 0U; index < 64U; ++index) {
                        selected_levels[tx][index] = trial_levels[tx][index];
                    }
                }
                for (index = 0U; index < leaf_width * leaf_height; ++index) {
                    selected_reconstruction[index] = trial_reconstruction[index];
                }
                *selected_mode = candidate_modes[mode_index];
                *selected_error = error;
                selected = 1;
            }
        }
    }
    if (selected) {
        size_t tx;
        for (tx = 0U; tx < transform_count; ++tx) {
            size_t index;
            for (index = 0U; index < 64U; ++index) {
                levels[(level_index + tx) * 64U + index] =
                    selected_levels[tx][index];
            }
        }
        modes[leaf_index] = *selected_mode;
    }
    return selected;
}

typedef struct {
    const uint8_t *input;
    size_t width;
    size_t height;
    size_t stride;
    uint8_t *padded_reconstruction;
    size_t padded_width;
    unsigned int qindex;
    size_t superblock_x;
    size_t superblock_y;
    uint8_t reconstructed_cells[32U];
    uint64_t squared_error;
    size_t searched_blocks;
    size_t ac_blocks;
    size_t trials;
    int16_t *stored_levels;
    uint8_t *stored_modes;
    size_t stored_block_count;
    size_t stored_level_index;
    size_t stored_mode_index;
    const uint8_t *incumbent_reconstruction;
    size_t incumbent_stride;
    int replay;
    int trellis;
    size_t trellis_credit_q4;
    uint32_t *prefix_q4;
    int partition_search;
    int broad;
    uint8_t *stored_shapes;
    uint8_t *shape_high;
    uint8_t *prediction_splits;
    size_t horizontal_splits;
    size_t vertical_splits;
    EncTreeStats tree;
    uint64_t trial_limit;
    int unpruned;
    int compete32;
    uint8_t *upper;
    const uint8_t *trial_plan;
    int color;
    uint8_t *tx_map;
    uint8_t *uv_luma_modes;
    EncRdLeafCache *branch_cache;
    EncRateCache *rates;
    size_t mode_counts[7U];
    size_t residual_counts[3U];
    size_t partition_counts[2U];
    size_t transform_counts[2U];
    size_t adst_blocks;
} EncAc8x8RdSearchState;

static uint16_t rd_shape(const EncAc8x8RdSearchState *state, size_t index) {
    uint16_t shape = state->stored_shapes ? state->stored_shapes[index] : 0U;
    if (state->shape_high) shape |= (uint16_t)state->shape_high[index] << 8;
    return shape;
}

static EncStatus rd_trellis_transform(EncAc8x8RdSearchState *state, void *transaction,
    uint8_t mode, uint16_t shape, int16_t levels[4][64], size_t tx,
    const uint8_t samples[64], const uint8_t prediction[64]) {
    uint8_t positions[TRELLIS_POSITIONS];
    size_t count = 0, old_eob = 0;
    for (size_t i = 64; i && count < TRELLIS_POSITIONS; --i) {
        uint8_t pos = scan8[i - 1];
        if (levels[tx][pos]) {
            if (!count) old_eob = i;
            positions[count++] = pos;
        }
    }
    if (!count && state->trellis_credit_q4 < 16U) return ENC_OK;
    int analysis[64];
    forward_basis8(samples, prediction, analysis, bases8[0], 8U);
    /* Re-estimate the DC term and the strongest omitted AC on the actual
     * reconstructed edges, which can differ from the original pass. */
    if (!levels[tx][0] && count < TRELLIS_POSITIONS) positions[count++] = 0;
    if (state->trellis_credit_q4 >= 16U && count < TRELLIS_POSITIONS) {
        size_t missing = 0;
        int peak = 0;
        for (size_t i = 1; i < 64; ++i) {
            size_t pos = scan8[i];
            int magnitude = analysis[pos] < 0 ? -analysis[pos] : analysis[pos];
            if (!levels[tx][pos] && magnitude > peak) {
                peak = magnitude;
                missing = pos;
            }
        }
        if (missing) positions[count++] = (uint8_t)missing;
    }
    EncTxRate prefix;
    EncStatus status = enc_rd_tx_prefix(transaction, mode, shape, &levels[0][0], tx, &prefix);
    if (status != ENC_OK) return status;
    EncTrellisPath winner;
    size_t original_rate;
    size_t allowance = state->trellis_credit_q4 / 2U;
    if (allowance > 24U * 16U) allowance = 24U * 16U;
    status = trellis8(&prefix, samples, prediction, qlookup(state->qindex),
        levels[tx], analysis, positions, count, allowance, &winner, &original_rate,
        &state->tree.trellis_trials);
    enc_range_writer_undo_cdfs(&prefix.writer);
    if (status != ENC_OK) return status;
    int changed = 0;
    for (size_t i = 0; i < count; ++i) {
        size_t pos = positions[i];
        if (winner.levels[pos] == levels[tx][pos]) continue;
        levels[tx][pos] = winner.levels[pos];
        state->stored_levels[(state->stored_level_index + tx) * 64 + pos] = winner.levels[pos];
        ++changed;
    }
    if (changed) {
        if (winner.rate_q4 > original_rate) state->trellis_credit_q4 -= winner.rate_q4 - original_rate;
        ++state->tree.trellis_blocks;
        state->tree.trellis_joint += changed > 1;
        size_t eob = 64U;
        while (eob && !winner.levels[scan8[eob - 1]]) --eob;
        state->tree.trellis_eob += eob != old_eob;
    }
    return ENC_OK;
}

static void rd_record_search_telemetry(
    EncAc8x8Result *result, const EncAc8x8RdSearchState *search) {
    size_t index;
    result->candidate_trials = search->trials;
    for (index = 0U; index < 7U; ++index) {
        result->rd_mode_counts[index] = search->mode_counts[index];
    }
    for (index = 0U; index < 3U; ++index) {
        result->rd_residual_counts[index] = search->residual_counts[index];
    }
    for (index = 0U; index < 2U; ++index) {
        result->rd_partition_counts[index] = search->partition_counts[index];
        result->rd_transform_counts[index] = search->transform_counts[index];
    }
}

static uint64_t rd_incumbent_leaf_error(
    const EncAc8x8RdSearchState *state,
    size_t leaf_x, size_t leaf_y, size_t leaf_width, size_t leaf_height) {
    uint64_t error = 0U;
    size_t active_height =
        leaf_y + leaf_height <= state->height
            ? leaf_height : state->height - leaf_y;
    size_t active_width =
        leaf_x + leaf_width <= state->width
            ? leaf_width : state->width - leaf_x;
    size_t y;
    size_t x;
    for (y = 0U; y < active_height; ++y) {
        for (x = 0U; x < active_width; ++x) {
            int difference =
                (int)state->input[(leaf_y + y) * state->stride + leaf_x + x] -
                (int)state->incumbent_reconstruction[
                    (leaf_y + y) * state->incumbent_stride + leaf_x + x];
            error += (uint64_t)(difference * difference);
        }
    }
    return error;
}

static uint64_t reconstruct_rect(
    const uint8_t samples[256U], const int16_t levels[256U],
    size_t width, size_t height, const uint8_t *prediction, unsigned int tx,
    uint32_t q, uint8_t output[256U], uint64_t limit);
static uint64_t search_rect_block(
    const uint8_t samples[256U], size_t width, size_t height,
    const uint8_t *prediction, unsigned int tx, uint32_t q, int16_t dc_level, size_t positions,
    int16_t best[256U], uint8_t reconstructed[256U], size_t *trials);

static EncStatus rd_refine_subtransforms(
    EncAc8x8RdSearchState *state, void *transaction, EncRdLeafCache *cache,
    size_t x, size_t y, size_t width, size_t height, int policy, int smooth,
    uint8_t *mode, uint16_t *shape, int16_t levels[4][64], uint8_t *pixels,
    uint64_t *error, size_t *bits, size_t *residual) {
    size_t count = width * height / 64U;
    uint16_t chosen = *shape | ENC_RD_INDEPENDENT;
    /* Each trial rebuilds later predictors and prices the entire leaf.
     * Its prefix must not get longer or less accurate. */
    for (size_t tx = 0; tx <= count + 1; ++tx) {
        int identity = tx == count;
        /* Only Paeth has one-axis indices in the 8x8 intra alphabet.
         * Trial the predictor and its axis together, even if Paeth lost DCT. */
        int axis = tx > count;
        if (identity && enc_directional_line(*mode)) continue;
        if (tx < count && (*residual != 2U || !has_ac8(levels[tx]))) continue;
        unsigned int shift = ENC_RD_TX_SHIFT + 3U * tx;
        uint16_t prefix = chosen;
        for (unsigned int token = axis ? 4U : 1U; token <= (identity ? 1U : 6U); ++token) {
            uint8_t trial_mode = axis ? 8U : *mode;
            uint16_t trial_shape = identity ? ENC_RD_IDENTITY :
                axis ? (uint16_t)(token << ENC_RD_TX_SHIFT) :
                (uint16_t)(prefix | (token << shift));
            int16_t trial[4][64] = {{0}};
            uint8_t decoded[256];
            uint64_t sse;
            size_t tell;
            EncStatus status = rd_evaluate_leaf_candidate(cache, state->rates,
                state->input, state->width, state->height, state->stride,
                state->padded_reconstruction, state->padded_width, x, y, width, height,
                state->superblock_x, state->superblock_y, state->reconstructed_cells,
                state->qindex, policy, smooth, (trial_shape & ENC_RD_LAYOUT_MASK) == ENC_RD_BLEND8,
                trial_mode, trial_shape, 2U, *error, trial, decoded, &sse);
            if (status == ENC_TRIAL_PRUNED) continue;
            if (status != ENC_OK) return status;
            if (tx < count && !has_ac8(trial[tx])) continue;
            if (axis) {
                size_t i = 0;
                while (i < count && !has_ac8(trial[i])) ++i;
                if (i == count) continue;
            }
            status = enc_partition_rd_transaction_trial(transaction, trial_mode, trial_shape, trial, &tell);
            if (status != ENC_OK) return status;
            ++state->trials;
            if (tell >= *bits) continue;
            chosen = trial_shape;
            *mode = trial_mode;
            *error = sse;
            *bits = tell;
            *residual = 2U;
            for (size_t i = 0; i < width * height; ++i) {
                pixels[i] = decoded[i];
                levels[i / 64][i % 64] = trial[i / 64][i % 64];
            }
        }
    }
    *shape = chosen;
    return ENC_OK;
}

/* Rank angles on the first transform. Exact trials rebuild the edges of
 * subsequent transforms from the selected residuals. */
static uint8_t rd_angular_shortlist(
    const EncAc8x8RdSearchState *state, size_t x, size_t y, int smooth_edge, int *blend) {
    uint8_t best = 0U;
    uint64_t best_error = UINT64_MAX;
    EncDirectionalEdges8 adjacent;
    if (!x || !y) return 0U;
    int extended = state->partition_search >= RD_EXTENDED;
    for (unsigned int line = 0; line <= (extended ? 3U : 0U); ++line) {
        EncDirectionalEdges8 edges;
        EncDirectionalEdges8 *refs = line ? &edges : &adjacent;
        rd_directional_edges(refs, line, state->padded_reconstruction,
            state->padded_width, (state->width + 7U) & ~(size_t)7U,
            (state->height + 7U) & ~(size_t)7U, x, y,
            state->superblock_x, state->superblock_y, state->reconstructed_cells);
        for (unsigned int base = extended ? ENC_DIRECTIONAL_FIRST_TOKEN : 26U;
             base <= (extended ? ENC_DIRECTIONAL_LAST_TOKEN : 54U); ++base) {
            uint8_t token = (uint8_t)(base + line * ENC_DIRECTIONAL_COUNT);
            uint8_t predicted[64];
            (void)enc_directional_predict8(token, refs, smooth_edge, predicted);
            uint64_t error = active_error(
                state->input, state->width, state->height, state->stride, x, y, predicted);
            if (error < best_error ||
                (error == best_error && (token == 26U || token == 54U))) {
                best_error = error;
                best = token;
                *blend = 0;
            }
            if (line && state->partition_search == RD_JOINT) {
                (void)enc_directional_blend8(token, &adjacent, predicted);
                error = active_error(state->input, state->width, state->height,
                                     state->stride, x, y, predicted);
                if (error < best_error) {
                    best_error = error;
                    best = token;
                    *blend = 1;
                }
            }
        }
    }
    return best == 26U || best == 54U ? 0U : best;
}

/*
 * RD is integer-only: each leaf compares active SSE scaled by 4096 plus
 * q(qindex)^2 times the exact terminated warm-prefix size. Predictors are
 * visited in stable order, followed by skip, DC-only, and bounded-AC residual
 * forms; strict comparison keeps earlier candidates on ties.
 */
static EncStatus rd_select_transaction_leaf(
    void *opaque, void *transaction,
    size_t leaf_x, size_t leaf_y, size_t leaf_width, size_t leaf_height,
    uint8_t *selected_mode, int16_t selected_levels[4U][64U]) {
    EncAc8x8RdSearchState *state = (EncAc8x8RdSearchState *)opaque;
    uint8_t candidate_modes[8U] = {
        0U, 1U, 2U, 5U, 6U, 7U, 8U
    };
    size_t mode_count = 7U;
    size_t transform_count = (leaf_width / 8U) * (leaf_height / 8U);
    uint64_t best_cost = UINT64_MAX;
    uint64_t fallback_cost = UINT64_MAX;
    uint64_t selected_error = 0U;
    uint64_t fallback_error = 0U;
    uint8_t selected_reconstruction[256U];
    uint8_t fallback_reconstruction[256U];
    int16_t fallback_levels[4U][64U];
    int selected = 0;
    int fallback_selected = 0;
    size_t selected_mode_index = 0U;
    size_t selected_residual_kind = 0U;
    size_t fallback_mode_index = 0U;
    size_t fallback_residual_kind = 0U;
    uint32_t q;
    size_t mode_index;
    size_t superblock_x;
    size_t superblock_y;
    int search_policy;
    uint64_t incumbent_error;
    EncRdLeafCache cache;
    if (state == 0 || selected_mode == 0 || transaction == 0 ||
        transform_count == 0U || transform_count > 4U) {
        return ENC_INVALID_ARGUMENT;
    }
    int smooth_edge = state->partition_search >= RD_ANGULAR &&
        enc_ac8x8_rd_smooth_edge(transaction);
    if (state->replay != 0) {
        size_t superblock_x = leaf_x & ~(size_t)63U;
        size_t superblock_y = leaf_y & ~(size_t)63U;
        size_t tx;
        size_t index;
        if (state->stored_levels == 0 || state->stored_modes == 0 ||
            state->stored_level_index + transform_count >
                state->stored_block_count ||
            state->stored_mode_index >= state->stored_block_count) {
            return ENC_INVALID_ARGUMENT;
        }
        if (superblock_x != state->superblock_x ||
            superblock_y != state->superblock_y) {
            enc_memory_fill(
                state->reconstructed_cells, 0U,
                sizeof(state->reconstructed_cells));
            state->superblock_x = superblock_x;
            state->superblock_y = superblock_y;
        }
        *selected_mode = state->stored_modes[state->stored_mode_index];
        if (state->prefix_q4) {
            uint32_t *before = &state->prefix_q4[state->stored_level_index];
            uint32_t now = enc_rd_prefix_q4(transaction);
            if (state->trellis) {
                /* Reset at each leaf: adaptation changes later symbol costs.
                 * Only reinvest savings that actually survived in the writer. */
                /* A new traversal must also pay for its changed split syntax. */
                uint32_t target = *before - *before / (state->upper ? 64U : state->compete32 ? 48U : 128U);
                state->trellis_credit_q4 = now < target ? target - now : 0U;
            } else {
                *before = now;
            }
        }
        for (tx = 0U; tx < transform_count; ++tx) {
            size_t tx_x = (tx % (leaf_width / 8U)) * 8U;
            size_t tx_y = (tx / (leaf_width / 8U)) * 8U;
            const int16_t *levels;
            uint8_t samples[64U];
            uint8_t prediction[256U];
            uint8_t decoded[64U];
            size_t y;
            size_t x;
            levels = state->stored_levels +
                (state->stored_level_index + tx) * 64U;
            for (index = 0U; index < 64U; ++index) {
                selected_levels[tx][index] = levels[index];
            }
            source_block(
                state->input, state->width, state->height, state->stride,
                leaf_x + tx_x, leaf_y + tx_y, samples);
            rd_intra_prediction(
                *selected_mode, state->padded_reconstruction,
                state->padded_width, state->width, state->height,
                leaf_x + tx_x, leaf_y + tx_y,
                state->superblock_x, state->superblock_y,
                state->reconstructed_cells, 8U, 8U, smooth_edge,
                state->partition_search >= RD_JOINT &&
                (state->stored_shapes[state->stored_mode_index] & ENC_RD_LAYOUT_MASK) ==
                    ENC_RD_BLEND8, prediction);
            uint16_t shape = rd_shape(state, state->stored_mode_index);
            unsigned int tx_token = enc_rd_tx_token(shape, tx);
            if (state->trellis && !tx_token && shape != ENC_RD_IDENTITY &&
                leaf_x + tx_x + 8U <= state->width && leaf_y + tx_y + 8U <= state->height) {
                EncStatus status = rd_trellis_transform(state, transaction, *selected_mode,
                    shape, selected_levels, tx, samples, prediction);
                if (status != ENC_OK) return status;
            }
            if (shape == ENC_RD_IDENTITY || (tx_token && has_ac8(selected_levels[tx]))) {
                unsigned int type = shape == ENC_RD_IDENTITY ? 9U : tx8_type(*selected_mode, tx_token);
                if (type >= sizeof(bases8) / sizeof(bases8[0])) return ENC_INVALID_ARGUMENT;
                (void)reconstruct8_until(samples, selected_levels[tx], prediction,
                    qlookup(state->qindex), decoded, UINT64_MAX, bases8[type]);
            } else {
                (void)reconstruct8(samples, selected_levels[tx], prediction,
                    qlookup(state->qindex), decoded);
            }
            state->squared_error += active_error(
                state->input, state->width, state->height, state->stride,
                leaf_x + tx_x, leaf_y + tx_y, decoded);
            for (y = 0U; y < 8U; ++y) {
                for (x = 0U; x < 8U; ++x) {
                    state->padded_reconstruction[
                        (leaf_y + tx_y + y) * state->padded_width +
                        leaf_x + tx_x + x] = decoded[y * 8U + x];
                }
            }
            rd_mark_reconstructed(
                state->superblock_x, state->superblock_y,
                state->reconstructed_cells,
                leaf_x + tx_x, leaf_y + tx_y, 8U, 8U);
            for (index = 1U; index < 64U; ++index) {
                if (selected_levels[tx][index] != 0) {
                    ++state->ac_blocks;
                    break;
                }
            }
        }
        if (state->trellis) {
            size_t kind = 0;
            unsigned int previous = UINT8_MAX;
            int mixed = 0;
            uint16_t shape = rd_shape(state, state->stored_mode_index);
            for (tx = 0; tx < transform_count; ++tx) {
                if (has_ac8(selected_levels[tx])) {
                    kind = 2;
                    unsigned int token = enc_rd_tx_token(shape, tx);
                    if (previous != UINT8_MAX && previous != token) mixed = 1;
                    previous = token;
                } else if (!kind && selected_levels[tx][0]) {
                    kind = 1;
                }
            }
            state->tree.tx_mixed += mixed;
            ++state->residual_counts[kind];
        }
        state->stored_level_index += transform_count;
        ++state->stored_mode_index;
        state->searched_blocks += transform_count;
        return ENC_OK;
    }

    superblock_x = leaf_x & ~(size_t)63U;
    superblock_y = leaf_y & ~(size_t)63U;
    if (superblock_x != state->superblock_x ||
        superblock_y != state->superblock_y) {
        enc_memory_fill(
            state->reconstructed_cells, 0U, sizeof(state->reconstructed_cells));
        state->superblock_x = superblock_x;
        state->superblock_y = superblock_y;
    }
    q = qlookup(state->qindex);
    if (state->incumbent_reconstruction == 0 ||
        state->incumbent_stride < state->width) {
        return ENC_INVALID_ARGUMENT;
    }
    incumbent_error = state->broad ? UINT64_MAX : rd_incumbent_leaf_error(
        state, leaf_x, leaf_y, leaf_width, leaf_height);
    if (state->broad) q = q * 3U / 2U;
    enc_memory_fill(cache.count, 0U, sizeof(cache.count));
    /*
     * Compare skip, DC-only and AC forms for every admitted predictor.
     * The transaction supplies exact terminated-prefix bits. Prefer
     * non-regressing candidates, but retain the best legal fallback so a leaf
     * with no locally non-regressing form cannot disable the complete-stream
     * candidate. Final admission remains the strict full-stream guard.
     */
    search_policy =
        (state->upper || state->width > 64U || state->height > 64U ? SEARCH_SAFE : 0) |
        (state->broad ? SEARCH_BROAD : 0) |
        (state->qindex >= 141U && state->width >= 64U &&
         state->height >= 64U ? SEARCH_DISTORTION : 0);
    int blend = 0;
    int refine_tx = state->partition_search >= RD_TRANSFORMS;
    size_t fixed_mode = 0;
    unsigned int selected_tx = 0, fallback_tx = 0;
    size_t selected_bits = 0, fallback_bits = 0;
    if (refine_tx) {
        /* Keep the preceding pass's tree, predictor and reference lines. Only
         * residuals compete, with the actual reconstructed edges so far. */
        uint8_t mode = state->stored_modes[state->stored_mode_index];
        blend = (state->stored_shapes[state->stored_mode_index] & ENC_RD_LAYOUT_MASK) == ENC_RD_BLEND8;
        while (fixed_mode < 7U && candidate_modes[fixed_mode] != mode) ++fixed_mode;
        candidate_modes[7] = mode;
        /* Paeth indices 4..6 are one-dimensional and use different scans. */
        mode_count = state->partition_search == RD_FLEX ? 1U : mode == 8U ? 4U : 7U;
    } else if (state->partition_search >= RD_ANGULAR) {
        candidate_modes[7] = rd_angular_shortlist(state, leaf_x, leaf_y, smooth_edge, &blend);
        if (candidate_modes[7]) ++mode_count;
    }
    for (size_t choice = 0; choice < mode_count; ++choice) {
        unsigned int tx_token = refine_tx ? (unsigned int)choice : 0U;
        mode_index = refine_tx ? fixed_mode : choice;
        if (tx_token && (selected ? selected_residual_kind : fallback_residual_kind) != 2U) break;
        if (tx_token) enc_memory_fill(cache.count, 0U, sizeof(cache.count));
        size_t residual_kind;
        for (residual_kind = tx_token ? 2U : 0U; residual_kind < 3U; ++residual_kind) {
            int16_t trial_levels[4U][64U];
            uint8_t trial_reconstruction[256U];
            uint64_t error;
            uint64_t cost;
            size_t tell_bits;
            EncStatus status = rd_evaluate_leaf_candidate(
                    state->branch_cache ? state->branch_cache : &cache, state->rates,
                    state->input, state->width, state->height, state->stride,
                    state->padded_reconstruction, state->padded_width,
                    leaf_x, leaf_y, leaf_width, leaf_height,
                    state->superblock_x, state->superblock_y,
                    state->reconstructed_cells, state->qindex, search_policy, smooth_edge,
                    blend && mode_index == 7U, candidate_modes[mode_index],
                    (uint16_t)(tx_token << ENC_RD_TX_SHIFT), residual_kind,
                    tx_token ? (selected ? selected_error : fallback_error) : UINT64_MAX,
                    trial_levels, trial_reconstruction, &error);
            if (status == ENC_TRIAL_PRUNED) continue;
            if (status != ENC_OK) return status;
            uint8_t shape = (uint8_t)((tx_token << ENC_RD_TX_SHIFT) |
                (blend && mode_index == 7U ? ENC_RD_BLEND8 : 0U));
            if (tx_token) {
                size_t tx = 0;
                while (tx < transform_count && !has_ac8(trial_levels[tx])) ++tx;
                if (tx == transform_count) continue;
            }
            status = shape ?
                enc_partition_rd_transaction_trial(transaction, candidate_modes[mode_index],
                    shape, trial_levels, &tell_bits) :
                enc_ac8x8_rd_transaction_trial(transaction, candidate_modes[mode_index],
                    &trial_levels[0U][0U], transform_count, &tell_bits);
            if (status != ENC_OK) {
                continue;
            }
            ++state->trials;
            if (tx_token && tell_bits >= (selected ? selected_bits : fallback_bits)) continue;
            cost = rd_cost(error, tell_bits, q);
            if (!fallback_selected || cost < fallback_cost) {
                size_t index;
                size_t tx;
                fallback_cost = cost;
                fallback_bits = tell_bits;
                fallback_error = error;
                for (tx = 0U; tx < transform_count; ++tx) {
                    for (index = 0U; index < 64U; ++index) {
                        fallback_levels[tx][index] = trial_levels[tx][index];
                    }
                }
                for (index = 0U; index < leaf_width * leaf_height; ++index) {
                    fallback_reconstruction[index] =
                        trial_reconstruction[index];
                }
                fallback_mode_index = mode_index;
                fallback_tx = tx_token;
                fallback_residual_kind = residual_kind;
                fallback_selected = 1;
            }
            if (error > incumbent_error) continue;
            if (!selected || cost < best_cost) {
                size_t index;
                size_t tx;
                best_cost = cost;
                selected_bits = tell_bits;
                selected_error = error;
                for (tx = 0U; tx < transform_count; ++tx) {
                    for (index = 0U; index < 64U; ++index) {
                        selected_levels[tx][index] = trial_levels[tx][index];
                    }
                }
                for (index = 0U; index < leaf_width * leaf_height; ++index) {
                    selected_reconstruction[index] = trial_reconstruction[index];
                }
                *selected_mode = candidate_modes[mode_index];
                selected_mode_index = mode_index;
                selected_tx = tx_token;
                selected_residual_kind = residual_kind;
                selected = 1;
            }
        }
    }
    if (!selected && fallback_selected) {
        size_t index;
        size_t tx;
        selected_error = fallback_error;
        for (tx = 0U; tx < transform_count; ++tx) {
            for (index = 0U; index < 64U; ++index) {
                selected_levels[tx][index] = fallback_levels[tx][index];
            }
        }
        for (index = 0U; index < leaf_width * leaf_height; ++index) {
            selected_reconstruction[index] = fallback_reconstruction[index];
        }
        *selected_mode = candidate_modes[fallback_mode_index];
        selected_mode_index = fallback_mode_index;
        selected_tx = fallback_tx;
        selected_bits = fallback_bits;
        selected_residual_kind = fallback_residual_kind;
        selected = 1;
    }
    if (!selected) return ENC_OUT_OF_SPACE;
    int flexible = state->partition_search == RD_FLEX;
    int selected_blend = blend && selected_mode_index == 7U;
    uint16_t chosen_shape = (uint16_t)((selected_tx << ENC_RD_TX_SHIFT) |
        (selected_blend ? ENC_RD_BLEND8 : 0U));
    if (flexible && selected_error) {
        EncStatus status = rd_refine_subtransforms(state, transaction, &cache,
            leaf_x, leaf_y, leaf_width, leaf_height, search_policy, smooth_edge,
            selected_mode, &chosen_shape, selected_levels, selected_reconstruction,
            &selected_error, &selected_bits, &selected_residual_kind);
        if (status != ENC_OK) return status;
        if (*selected_mode == 8U) {
            selected_mode_index = 6U;
            selected_blend = 0;
        }
    }
    int large_ac = 0;
    if ((flexible || (state->partition_search == RD_LARGE_AC && transform_count == 4U)) &&
        transform_count > 1U &&
        leaf_x + leaf_width <= state->width && leaf_y + leaf_height <= state->height &&
        selected_mode_index != 7U && selected_residual_kind == 2U) {
        uint8_t samples[256], prediction[256], pixels[256];
        int16_t trial[4][64];
        size_t tell;
        source_transform(state->input, state->width, state->height, state->stride,
                         leaf_x, leaf_y, leaf_width, leaf_height, samples);
        rd_intra_prediction(*selected_mode, state->padded_reconstruction, state->padded_width,
            state->width, state->height, leaf_x, leaf_y, superblock_x, superblock_y,
            state->reconstructed_cells, leaf_width, leaf_height, 0, 0, prediction);
        int16_t levels16[256];
        uint64_t error = search_rect_block(samples, leaf_width, leaf_height, prediction,
                                           0U, q, 0, flexible ? 24U : 8U,
                                           levels16, pixels, &state->trials);
        size_t area = leaf_width * leaf_height;
        size_t last = area;
        while (last && !levels16[last - 1U]) --last;
        if (error <= selected_error && last > 1U) {
            for (size_t i = 0; i < area; ++i) trial[i / 64][i % 64] = levels16[i];
            EncStatus status = enc_partition_rd_transaction_trial(transaction,
                *selected_mode, 1U, trial, &tell);
            if (status != ENC_OK) return status;
            if (tell < selected_bits) {
                selected_error = error;
                chosen_shape = 1U;
                large_ac = 1;
                if (leaf_width == 8U) ++state->tree.tx_8x16;
                else if (leaf_height == 8U) ++state->tree.tx_16x8;
                else {
                    ++state->tree.tx_ac16;
                    for (size_t rank = 8; rank < 24; ++rank) {
                        if (levels16[chroma_scan_position(16, 16, rank)]) {
                            ++state->tree.tx_wide16;
                            break;
                        }
                    }
                }
                for (size_t i = 0; i < area; ++i) {
                    selected_levels[i / 64][i % 64] = levels16[i];
                    selected_reconstruction[i] = pixels[i];
                }
            }
        }
    }
    state->squared_error += selected_error;
    if (state->partition_search >= RD_JOINT) {
        state->stored_shapes[state->stored_mode_index] = (uint8_t)chosen_shape;
        if (state->shape_high) state->shape_high[state->stored_mode_index] = (uint8_t)(chosen_shape >> 8);
        state->tree.blended += selected_blend;
        if (chosen_shape == ENC_RD_IDENTITY) {
            for (size_t tx = 0; tx < transform_count; ++tx) {
                if (nonzero_count(selected_levels[tx])) ++state->tree.tx_identity;
            }
        } else if (!large_ac && (selected_tx || flexible)) {
            unsigned int previous = UINT8_MAX;
            int mixed = 0;
            for (size_t tx = 0; tx < transform_count; ++tx) {
                if (!has_ac8(selected_levels[tx])) continue;
                unsigned int token = enc_rd_tx_token(chosen_shape, tx);
                if (previous != UINT8_MAX && token != previous) mixed = 1;
                previous = token;
                if (!token) continue;
                if (token == 1U) ++state->adst_blocks;
                else if (token <= 3U) ++state->tree.tx_hybrid;
                else if (*selected_mode == 8U && token == 4U) ++state->tree.tx_vert;
                else if (*selected_mode == 8U) ++state->tree.tx_horiz;
                else ++state->tree.tx_flip;
                if (leaf_width != leaf_height) ++state->tree.tx_rect;
            }
            state->tree.tx_mixed += mixed;
        }
    }
    if (selected_mode_index == 7U) {
        unsigned int line = enc_directional_line(*selected_mode);
        unsigned int base = *selected_mode - line * ENC_DIRECTIONAL_COUNT;
        ++state->tree.angular;
        if (line) ++state->tree.mrl[line - 1U];
        if (base < 26U || base > 54U || (base == 26U && line == 2U) ||
            (base == 54U && line == 1U)) ++state->tree.outward;
    } else ++state->mode_counts[selected_mode_index];
    ++state->residual_counts[selected_residual_kind];
    if (state->stored_levels != 0 && state->stored_modes != 0) {
        size_t tx;
        size_t index;
        if (state->stored_level_index + transform_count >
                state->stored_block_count ||
            state->stored_mode_index >= state->stored_block_count) {
            return ENC_INVALID_ARGUMENT;
        }
        for (tx = 0U; tx < transform_count; ++tx) {
            for (index = 0U; index < 64U; ++index) {
                state->stored_levels[
                    (state->stored_level_index + tx) * 64U + index] =
                    selected_levels[tx][index];
            }
        }
        state->stored_modes[state->stored_mode_index] = *selected_mode;
        state->stored_level_index += transform_count;
        ++state->stored_mode_index;
    }
    if (large_ac) ++state->ac_blocks;
    for (size_t tx = 0U; !large_ac && tx < transform_count; ++tx) {
        for (size_t index = 1U; index < 64U; ++index) {
            if (selected_levels[tx][index] != 0) {
                ++state->ac_blocks;
                break;
            }
        }
    }
    for (size_t y = 0U; y < leaf_height; ++y) {
        for (size_t x = 0U; x < leaf_width; ++x) {
            state->padded_reconstruction[
                (leaf_y + y) * state->padded_width + leaf_x + x] =
                selected_reconstruction[y * leaf_width + x];
        }
    }
    rd_mark_reconstructed(
        state->superblock_x, state->superblock_y,
        state->reconstructed_cells, leaf_x, leaf_y, leaf_width, leaf_height);
    state->searched_blocks += large_ac ? 1U : transform_count;
    return ENC_OK;
}

static void rd_map_chroma_mode(EncAc8x8RdSearchState *state, uint8_t mode,
                               size_t x, size_t y, size_t w, size_t h) {
    if (!state->uv_luma_modes) return;
    for (size_t row = y; row < y + h; row += 8U) {
        for (size_t col = x; col < x + w; col += 8U) {
            state->uv_luma_modes[(row / 8U) * (state->padded_width / 8U) + col / 8U] =
                (uint8_t)(mode - enc_directional_line(mode) * ENC_DIRECTIONAL_COUNT);
        }
    }
}

static EncStatus partition_rd_select_transaction_leaf(
    void *opaque, void *transaction,
    size_t leaf_x, size_t leaf_y, size_t leaf_width, size_t leaf_height,
    uint8_t *selected_mode, uint16_t *selected_shape,
    int16_t selected_levels[4U][64U]) {
    EncAc8x8RdSearchState *state = (EncAc8x8RdSearchState *)opaque;
    static const uint8_t candidate_modes[7U] = {
        0U, 1U, 2U, 5U, 6U, 7U, 8U
    };
    size_t transform_count = (leaf_width / 8U) * (leaf_height / 8U);
    size_t shape_index;
    if (state == 0 || transaction == 0 || selected_mode == 0 ||
        selected_shape == 0 || state->stored_shapes == 0 ||
        state->stored_levels == 0 || state->stored_modes == 0 ||
        transform_count == 0U || transform_count > 4U) {
        return ENC_INVALID_ARGUMENT;
    }
    shape_index = state->stored_mode_index;
    if (state->partition_search == RD_TREE && !state->replay &&
        state->squared_error > state->trial_limit) return ENC_TRIAL_PRUNED;
    if (shape_index >= state->stored_block_count ||
        state->stored_level_index + transform_count >
            state->stored_block_count) {
        return ENC_INVALID_ARGUMENT;
    }
    if (state->replay != 0) {
        uint16_t shape = rd_shape(state, shape_index);
        if (state->prediction_splits || state->tx_map) {
            rd_map_chroma_mode(state, state->stored_modes[shape_index],
                               leaf_x, leaf_y, leaf_width, leaf_height);
            if (state->tx_map) {
                for (size_t y = 0; y < leaf_height; y += 8U) {
                    for (size_t x = 0; x < leaf_width; x += 8U) {
                        size_t cell = (leaf_y + y) / 8U * (state->padded_width / 8U) +
                                      (leaf_x + x) / 8U;
                        state->tx_map[cell] = shape == 1U ?
                            (uint8_t)((leaf_width == 16 ? ENC_TX_WIDE : 0U) |
                                      (leaf_height == 16 ? ENC_TX_TALL : 0U) |
                                      (x ? ENC_TX_INSIDE_X : 0U) |
                                      (y ? ENC_TX_INSIDE_Y : 0U)) : 0U;
                    }
                }
            }
        }
        *selected_shape = shape;
        if (shape != 1U) {
            EncStatus status = rd_select_transaction_leaf(
                opaque, transaction, leaf_x, leaf_y, leaf_width, leaf_height,
                selected_mode, selected_levels);
            if (status != ENC_OK) return status;
            return ENC_OK;
        }
        if (transform_count < 2U || (transform_count != 4U && state->partition_search != RD_FLEX)) {
            return ENC_INVALID_ARGUMENT;
        }
        {
            const int16_t *levels =
                state->stored_levels + state->stored_level_index * 64U;
            uint8_t samples[256U];
            uint8_t prediction[256U];
            uint8_t decoded[256U];
            size_t index;
            size_t y;
            size_t x;
            size_t superblock_x = leaf_x & ~(size_t)63U;
            size_t superblock_y = leaf_y & ~(size_t)63U;
            if (superblock_x != state->superblock_x ||
                superblock_y != state->superblock_y) {
                enc_memory_fill(
                    state->reconstructed_cells, 0U,
                    sizeof(state->reconstructed_cells));
                state->superblock_x = superblock_x;
                state->superblock_y = superblock_y;
            }
            *selected_mode = state->stored_modes[state->stored_mode_index];
            for (index = 0U; index < leaf_width * leaf_height; ++index) {
                selected_levels[index / 64U][index % 64U] = levels[index];
            }
            source_transform(
                state->input, state->width, state->height, state->stride,
                leaf_x, leaf_y, leaf_width, leaf_height, samples);
            rd_intra_prediction(
                *selected_mode, state->padded_reconstruction,
                state->padded_width, state->width, state->height,
                leaf_x, leaf_y, state->superblock_x, state->superblock_y,
                state->reconstructed_cells, leaf_width, leaf_height, 0, 0, prediction);
            if (state->partition_search >= RD_LARGE_AC) {
                state->squared_error += reconstruct_rect(samples, levels, leaf_width, leaf_height,
                    prediction, 0U, qlookup(state->qindex), decoded, UINT64_MAX);
                ++state->ac_blocks;
                if (state->trellis) ++state->residual_counts[2];
            } else {
                state->squared_error += reconstruct_dc16(
                    samples, levels[0], prediction, qlookup(state->qindex), decoded);
                if (state->trellis) ++state->residual_counts[levels[0] != 0];
            }
            for (y = 0U; y < leaf_height; ++y) {
                for (x = 0U; x < leaf_width; ++x) {
                    state->padded_reconstruction[
                        (leaf_y + y) * state->padded_width + leaf_x + x] =
                        decoded[y * leaf_width + x];
                }
            }
            rd_mark_reconstructed(
                state->superblock_x, state->superblock_y,
                state->reconstructed_cells, leaf_x, leaf_y, leaf_width, leaf_height);
            state->stored_level_index += transform_count;
            ++state->stored_mode_index;
            ++state->searched_blocks;
        }
        return ENC_OK;
    }
    if (state->partition_search < RD_PARTITION || state->partition_search == RD_RECT ||
        state->partition_search >= RD_ANGULAR ||
        (state->partition_search == RD_TREE &&
         (state->color || state->width > 128U || state->height > 128U)) ||
        leaf_width != 16U || leaf_height != 16U ||
        leaf_x + 16U > state->width || leaf_y + 16U > state->height) {
        EncStatus status = rd_select_transaction_leaf(
            opaque, transaction, leaf_x, leaf_y, leaf_width, leaf_height,
            selected_mode, selected_levels);
        if (status != ENC_OK) return status;
        if (state->partition_search < RD_JOINT) state->stored_shapes[shape_index] = 0U;
        *selected_shape = rd_shape(state, shape_index);
        if (state->uv_luma_modes) {
            rd_map_chroma_mode(state, *selected_mode, leaf_x, leaf_y, leaf_width, leaf_height);
        }
        if (*selected_shape == 1U) {
            if (transform_count == 4U) {
                ++state->partition_counts[1U];
                ++state->transform_counts[1U];
            }
            return ENC_OK;
        }
        if (leaf_width == 16U && leaf_height == 16U) {
            ++state->partition_counts[0U];
        }
        state->transform_counts[0U] += transform_count;
        return ENC_OK;
    }
    {
        uint8_t prefix_pixels[256U];
        uint8_t split_pixels[256U];
        uint8_t prefix_cells[32U];
        int16_t split_levels[4U][64U];
        size_t saved_mode_counts[7U];
        size_t saved_residual_counts[3U];
        size_t saved_level_index = state->stored_level_index;
        size_t saved_mode_index = state->stored_mode_index;
        size_t saved_ac_blocks = state->ac_blocks;
        size_t saved_searched_blocks = state->searched_blocks;
        uint64_t saved_error = state->squared_error;
        uint64_t incumbent_error = rd_incumbent_leaf_error(
            state, leaf_x, leaf_y, leaf_width, leaf_height);
        uint8_t split_mode;
        uint8_t best_mode;
        uint8_t best_shape = 0U;
        size_t best_mode_index = 0U;
        size_t best_residual_kind = 0U;
        uint64_t best_error;
        uint64_t best_cost;
        size_t tell_bits;
        size_t split_bits;
        size_t index;
        size_t y;
        size_t x;
        EncStatus status;
        for (index = 0U; index < 7U; ++index) {
            saved_mode_counts[index] = state->mode_counts[index];
        }
        for (index = 0U; index < 3U; ++index) {
            saved_residual_counts[index] = state->residual_counts[index];
        }
        if (state->superblock_x != (leaf_x & ~(size_t)63U) ||
            state->superblock_y != (leaf_y & ~(size_t)63U)) {
            enc_memory_fill(state->reconstructed_cells, 0U, sizeof(state->reconstructed_cells));
        }
        for (index = 0U; index < sizeof(prefix_cells); ++index) {
            prefix_cells[index] = state->reconstructed_cells[index];
        }
        for (y = 0U; y < 16U; ++y) {
            for (x = 0U; x < 16U; ++x) {
                prefix_pixels[y * 16U + x] =
                    state->padded_reconstruction[
                        (leaf_y + y) * state->padded_width + leaf_x + x];
            }
        }
        status = rd_select_transaction_leaf(
            state, transaction, leaf_x, leaf_y, leaf_width, leaf_height,
            &split_mode, split_levels);
        if (status != ENC_OK) return status;
        best_error = state->squared_error - saved_error;
        for (y = 0U; y < 16U; ++y) {
            for (x = 0U; x < 16U; ++x) {
                split_pixels[y * 16U + x] =
                    state->padded_reconstruction[
                        (leaf_y + y) * state->padded_width + leaf_x + x];
                state->padded_reconstruction[
                    (leaf_y + y) * state->padded_width + leaf_x + x] =
                    prefix_pixels[y * 16U + x];
            }
        }
        for (index = 0U; index < sizeof(prefix_cells); ++index) {
            state->reconstructed_cells[index] = prefix_cells[index];
        }
        status = enc_partition_rd_transaction_trial(
            transaction, split_mode, 0U, split_levels, &tell_bits);
        if (status != ENC_OK) return status;
        ++state->trials;
        split_bits = tell_bits;
        best_cost = rd_cost(best_error, tell_bits, qlookup(state->qindex));
        best_mode = split_mode;
        for (index = 0U; index < 7U; ++index) {
            if (state->mode_counts[index] != saved_mode_counts[index]) {
                best_mode_index = index;
                break;
            }
        }
        for (index = 0U; index < 3U; ++index) {
            if (state->residual_counts[index] !=
                saved_residual_counts[index]) {
                best_residual_kind = index;
                break;
            }
        }
        for (size_t mode_index = 0U; mode_index < 7U; ++mode_index) {
            for (size_t residual_kind = 0U;
                 residual_kind < 2U; ++residual_kind) {
                int16_t trial_levels[4U][64U];
                uint8_t trial_pixels[256U];
                uint64_t error;
                uint64_t cost;
                if (!rd_evaluate_16x16_candidate(
                        state->input, state->width, state->height,
                        state->stride, state->padded_reconstruction,
                        state->padded_width, leaf_x, leaf_y,
                        state->superblock_x, state->superblock_y,
                        state->reconstructed_cells, state->qindex,
                        candidate_modes[mode_index], residual_kind,
                        trial_levels, trial_pixels, &error)) {
                    continue;
                }
                if (enc_partition_rd_transaction_trial(
                        transaction, candidate_modes[mode_index], 1U,
                        trial_levels, &tell_bits) != ENC_OK) {
                    continue;
                }
                ++state->trials;
                if (error > incumbent_error || tell_bits > split_bits) continue;
                cost = rd_cost(error, tell_bits, qlookup(state->qindex));
                if (cost < best_cost) {
                    best_cost = cost;
                    best_error = error;
                    best_mode = candidate_modes[mode_index];
                    best_mode_index = mode_index;
                    best_residual_kind = residual_kind;
                    best_shape = 1U;
                    for (index = 0U; index < 256U; ++index) {
                        selected_levels[index / 64U][index % 64U] =
                            trial_levels[index / 64U][index % 64U];
                        split_pixels[index] = trial_pixels[index];
                    }
                }
            }
        }
        if (state->partition_search == RD_PARTITION_ADST && best_error != 0U) {
            EncRdLeafCache cache;
            int16_t trial_levels[4U][64U];
            uint8_t pixels[256U];
            uint64_t error;
            size_t ac = 0U;
            enc_memory_fill(cache.count, 0U, sizeof(cache.count));
            status = rd_evaluate_leaf_candidate(
                &cache, 0, state->input, state->width, state->height, state->stride,
                state->padded_reconstruction, state->padded_width,
                leaf_x, leaf_y, 16U, 16U, state->superblock_x, state->superblock_y,
                state->reconstructed_cells, state->qindex, SEARCH_SAFE, 0, 0,
                split_mode, ENC_RD_ADST8, 2U, UINT64_MAX,
                trial_levels, pixels, &error);
            if (status != ENC_OK) return status;
            for (index = 0U; index < 4U; ++index) ac += has_ac8(trial_levels[index]);
            if (ac && error <= incumbent_error) {
                status = enc_partition_rd_transaction_trial(
                    transaction, split_mode, ENC_RD_ADST8, trial_levels, &tell_bits);
                if (status != ENC_OK) return status;
                ++state->trials;
                if (tell_bits <= split_bits &&
                    rd_cost(error, tell_bits, qlookup(state->qindex)) < best_cost) {
                    best_error = error;
                    best_mode = split_mode;
                    best_shape = ENC_RD_ADST8;
                    best_residual_kind = 2U;
                    for (index = 0U; index < 7U; ++index) {
                        if (candidate_modes[index] == best_mode) best_mode_index = index;
                    }
                    state->adst_blocks += ac;
                    saved_ac_blocks += ac;
                    for (index = 0U; index < 256U; ++index) {
                        selected_levels[index / 64U][index % 64U] =
                            trial_levels[index / 64U][index % 64U];
                        split_pixels[index] = pixels[index];
                    }
                }
            }
        }
        if (best_shape == 0U) {
            for (index = 0U; index < 256U; ++index) {
                selected_levels[index / 64U][index % 64U] =
                    split_levels[index / 64U][index % 64U];
            }
        } else {
            state->squared_error = saved_error + best_error;
            state->ac_blocks = saved_ac_blocks;
            state->searched_blocks = saved_searched_blocks + (best_shape == 1U ? 1U : 4U);
            for (index = 0U; index < 7U; ++index) {
                state->mode_counts[index] = saved_mode_counts[index];
            }
            for (index = 0U; index < 3U; ++index) {
                state->residual_counts[index] =
                    saved_residual_counts[index];
            }
            ++state->mode_counts[best_mode_index];
            ++state->residual_counts[best_residual_kind];
            state->stored_level_index = saved_level_index + 4U;
            state->stored_mode_index = saved_mode_index + 1U;
        }
        *selected_mode = best_mode;
        *selected_shape = best_shape;
        for (index = 0U; index < 256U; ++index) {
            state->stored_levels[saved_level_index * 64U + index] =
                selected_levels[index / 64U][index % 64U];
        }
        state->stored_modes[saved_mode_index] = best_mode;
        state->stored_shapes[saved_mode_index] = best_shape;
        for (y = 0U; y < 16U; ++y) {
            for (x = 0U; x < 16U; ++x) {
                state->padded_reconstruction[
                    (leaf_y + y) * state->padded_width + leaf_x + x] =
                    split_pixels[y * 16U + x];
            }
        }
        for (index = 0U; index < sizeof(prefix_cells); ++index) {
            state->reconstructed_cells[index] = prefix_cells[index];
        }
        rd_mark_reconstructed(
            state->superblock_x, state->superblock_y,
            state->reconstructed_cells, leaf_x, leaf_y, 16U, 16U);
        ++state->partition_counts[best_shape == 1U];
        if (best_shape != 1U) {
            state->transform_counts[0U] += 4U;
        } else {
            ++state->transform_counts[1U];
        }
    }
    return ENC_OK;
}

EncStatus enc_ac8x8_i400_q_workspace(
    const uint8_t *input, size_t width, size_t height, size_t stride,
    unsigned int qindex, EncAc8x8Search search,
    void *workspace, size_t workspace_capacity,
    void *stream, size_t stream_capacity,
    uint8_t *reconstruction, size_t reconstruction_capacity,
    EncAc8x8Result *result) {
    EncAc8x8WorkspaceLayout layout;
    EncM3WorkspaceLayout legacy_layout;
    EncM3Result legacy_result;
    uint8_t *cursor = (uint8_t *)workspace;
    uint8_t *legacy_workspace;
    uint8_t *legacy_reconstruction;
    uint8_t *legacy_stream;
    uint8_t *padded_reconstruction;
    int16_t *levels;
    uint8_t *tile;
    uint8_t *payload;
    uint8_t *candidate_stream;
    uint8_t sequence[16U];
    uint8_t frame_header[8U];
    EncByteWriter payload_writer;
    EncByteWriter obu_writer;
    size_t sequence_size;
    size_t frame_header_size;
    size_t tile_size;
    size_t block;
    size_t offset;
    size_t input_size;
    size_t last_row;
    uint64_t candidate_error = 0U;
    size_t ac_blocks = 0U;
    EncStatus status;
    clear_result(result);
    if (result == 0) return ENC_INVALID_ARGUMENT;
    if (search == ENC_AC8X8_SEARCH_RD) {
        return enc_ac8x8_i400_rd_workspace(
            input, width, height, stride, qindex, workspace,
            workspace_capacity, stream, stream_capacity, reconstruction,
            reconstruction_capacity, result);
    }
    if (search == ENC_AC8X8_SEARCH_PARTITION_RD) {
        return enc_ac8x8_i400_partition_rd_workspace(
            input, width, height, stride, qindex, workspace,
            workspace_capacity, stream, stream_capacity, reconstruction,
            reconstruction_capacity, result);
    }
    if (input == 0 || width == 0U || height == 0U || stride < width ||
        workspace == 0 ||
        (uintptr_t)workspace % ENC_M3_WORKSPACE_ALIGNMENT != 0U ||
        (stream == 0 && stream_capacity != 0U) || reconstruction == 0 ||
        qindex == 0U || qindex > 255U ||
        (search != ENC_AC8X8_SEARCH_OFF &&
         search != ENC_AC8X8_SEARCH_BOUNDED)) {
        return ENC_INVALID_ARGUMENT;
    }
    status = enc_ac8x8_query_workspace(width, height, &layout);
    if (status != ENC_OK) return status;
    status = enc_m3_query_workspace(width, height, &legacy_layout);
    if (status != ENC_OK) return status;
    if (workspace_capacity < layout.size ||
        reconstruction_capacity < layout.pixel_count) {
        return ENC_OUT_OF_SPACE;
    }
    if (!enc_size_multiply(height - 1U, stride, &last_row) ||
        !enc_size_add(last_row, width, &input_size)) {
        return ENC_OVERFLOW;
    }
    if (overlap(workspace, layout.size, input, input_size) ||
        overlap(workspace, layout.size, stream, stream_capacity) ||
        overlap(workspace, layout.size, reconstruction, layout.pixel_count) ||
        overlap(stream, stream_capacity, reconstruction, layout.pixel_count)) {
        return ENC_INVALID_ARGUMENT;
    }
    legacy_workspace = cursor;
    cursor += legacy_layout.size;
    legacy_reconstruction = cursor;
    cursor += legacy_layout.pixel_count;
    padded_reconstruction = cursor;
    cursor += legacy_layout.padded_pixel_count;
    if ((uintptr_t)cursor % ENC_M3_WORKSPACE_ALIGNMENT != 0U) ++cursor;
    levels = (int16_t *)(void *)cursor;
    cursor += legacy_layout.block_count * 64U * sizeof(int16_t);
    cursor += legacy_layout.block_count;
    cursor += legacy_layout.block_count;
    legacy_stream = cursor;
    cursor += legacy_layout.stream_capacity;
    tile = cursor;
    cursor += legacy_layout.stream_capacity;
    payload = cursor;
    cursor += legacy_layout.stream_capacity;
    candidate_stream = cursor;
    status = enc_m3_dc_i400_q_workspace(
        input, width, height, stride, qindex,
        legacy_workspace, legacy_layout.size,
        legacy_stream, legacy_layout.stream_capacity,
        legacy_reconstruction, legacy_layout.pixel_count, &legacy_result);
    if (status != ENC_OK) return status;
    result->baseline_stream_size = legacy_result.stream_size;
    result->baseline_squared_error = legacy_result.squared_error;
    if (search == ENC_AC8X8_SEARCH_OFF) {
        if (legacy_result.stream_size > stream_capacity) return ENC_OUT_OF_SPACE;
        status = enc_memory_copy(
            stream, stream_capacity, legacy_stream, legacy_result.stream_size);
        if (status != ENC_OK) return status;
        status = enc_memory_copy(
            reconstruction, reconstruction_capacity,
            legacy_reconstruction, legacy_layout.pixel_count);
        if (status != ENC_OK) return status;
        result->stream_size = legacy_result.stream_size;
        result->candidate_stream_size = legacy_result.stream_size;
        result->squared_error = legacy_result.squared_error;
        result->candidate_squared_error = legacy_result.squared_error;
        result->pixel_count = legacy_layout.pixel_count;
        result->workspace_size = layout.size;
        result->qindex = qindex;
        return ENC_OK;
    }

    for (block = 0U; block < legacy_layout.block_count; ++block) {
        size_t block_x;
        size_t block_y;
        uint8_t samples[64U];
        uint8_t decoded[64U];
        uint8_t block_prediction[64U];
        uint8_t pred;
        block_coordinates(block, width, height, &block_x, &block_y);
        pred = prediction(
            padded_reconstruction, legacy_layout.padded_width,
            block_x, block_y);
        constant_prediction(pred, block_prediction);
        size_t y;
        size_t x;
        source_block(
            input, width, height, stride, block_x, block_y, samples);
        status = search_block(
            samples, block_prediction, qindex, 1,
            (width > 64U || height > 64U ? 1 : 0) |
            (qindex >= 141U && width >= 64U && height >= 64U ? 2 : 0),
            levels + block * 64U, decoded);
        if (status != ENC_OK) return status;
        result->searched_blocks++;
        for (offset = 1U; offset < 64U; ++offset) {
            if (levels[block * 64U + offset] != 0) {
                ++ac_blocks;
                break;
            }
        }
        candidate_error += active_error(
            input, width, height, stride, block_x, block_y, decoded);
        for (y = 0U; y < 8U; ++y) {
            for (x = 0U; x < 8U; ++x) {
                padded_reconstruction[
                    (block_y + y) * legacy_layout.padded_width +
                    block_x + x] = decoded[y * 8U + x];
            }
        }
    }
    status = enc_m3_sequence_header(
        sequence, sizeof(sequence), &sequence_size, width, height);
    if (status != ENC_OK) return status;
    status = enc_m3_frame_header_q_for_size(
        frame_header, sizeof(frame_header), &frame_header_size,
        width, height, qindex);
    if (status != ENC_OK) return status;
    status = enc_ac8x8_grid_tile_q(
        tile, legacy_layout.stream_capacity, &tile_size,
        width, height, levels, legacy_layout.block_count * 64U, qindex);
    if (status != ENC_OK) return status;
    enc_byte_writer_init(
        &payload_writer, payload, legacy_layout.stream_capacity);
    if (enc_byte_writer_write(
            &payload_writer, frame_header, frame_header_size) != ENC_OK ||
        enc_byte_writer_write(&payload_writer, tile, tile_size) != ENC_OK) {
        return payload_writer.status;
    }
    enc_byte_writer_init(
        &obu_writer, candidate_stream, legacy_layout.stream_capacity);
    if (enc_obu_write(&obu_writer, 2U, 0, 0U) != ENC_OK ||
        enc_obu_write(&obu_writer, 1U, sequence, sequence_size) != ENC_OK ||
        enc_obu_write(
            &obu_writer, 4U, payload, payload_writer.position) != ENC_OK) {
        return obu_writer.status;
    }
    result->candidate_stream_size = obu_writer.position;
    result->candidate_squared_error = candidate_error;
    result->admitted = candidate_error < legacy_result.squared_error;
    if (result->admitted) {
        if (obu_writer.position > stream_capacity) return ENC_OUT_OF_SPACE;
        status = enc_memory_copy(
            stream, stream_capacity, candidate_stream, obu_writer.position);
        if (status != ENC_OK) return status;
        for (block = 0U; block < height; ++block) {
            status = enc_memory_copy(
                reconstruction + block * width, width,
                padded_reconstruction + block * legacy_layout.padded_width,
                width);
            if (status != ENC_OK) return status;
        }
        result->stream_size = obu_writer.position;
        result->squared_error = candidate_error;
        result->ac_blocks = ac_blocks;
    } else {
        if (legacy_result.stream_size > stream_capacity) return ENC_OUT_OF_SPACE;
        status = enc_memory_copy(
            stream, stream_capacity, legacy_stream, legacy_result.stream_size);
        if (status != ENC_OK) return status;
        status = enc_memory_copy(
            reconstruction, reconstruction_capacity,
            legacy_reconstruction, legacy_layout.pixel_count);
        if (status != ENC_OK) return status;
        result->stream_size = legacy_result.stream_size;
        result->squared_error = legacy_result.squared_error;
        result->ac_blocks = 0U;
    }
    result->pixel_count = legacy_layout.pixel_count;
    result->workspace_size = layout.size;
    result->qindex = qindex;
    return ENC_OK;
}

static EncStatus pack_rd_mono(
    size_t width, size_t height, unsigned int qindex, EncFilterParams filter,
    const uint8_t *tile, size_t tile_size, uint8_t *payload,
    uint8_t *stream, size_t capacity, size_t *size) {
    uint8_t sequence[16U];
    uint8_t header[8U];
    size_t sequence_size, header_size;
    EncByteWriter writer;
    EncStatus status = enc_m3_sequence_header_filtered(
        sequence, sizeof(sequence), &sequence_size, width, height, filter);
    if (status != ENC_OK) return status;
    status = enc_m3_frame_header_filtered(
        header, sizeof(header), &header_size, width, height, qindex, 0, filter);
    if (status != ENC_OK) return status;
    enc_byte_writer_init(&writer, payload, capacity);
    if (enc_byte_writer_write(&writer, header, header_size) != ENC_OK ||
        enc_byte_writer_write(&writer, tile, tile_size) != ENC_OK) return writer.status;
    enc_byte_writer_init(&writer, stream, capacity);
    if (enc_obu_write(&writer, 2U, 0, 0U) != ENC_OK ||
        enc_obu_write(&writer, 1U, sequence, sequence_size) != ENC_OK ||
        enc_obu_write(&writer, 4U, payload, header_size + tile_size) != ENC_OK) {
        return writer.status;
    }
    *size = writer.position;
    return ENC_OK;
}

/* Estimate the benefit of independent predictors from within-transform
 * gradients. A shared direction costs min(sum dx^2, sum dy^2); a split
 * lets the two halves take that minimum independently. */
static uint8_t prediction_split(const uint8_t *input, size_t stride) {
    uint32_t dx[4] = {0}, dy[4] = {0};
    uint32_t horizontal = 0U, vertical = 0U;
    uint32_t sum_x = 0U, sum_y = 0U;
    size_t y, x;
    for (y = 0U; y < 16U; ++y) {
        for (x = 0U; x < 16U; ++x) {
            size_t block = (y / 8U) * 2U + x / 8U;
            const uint8_t *p = input + y * stride + x;
            if (x % 8U) {
                int d = *p - p[-1];
                dx[block] += (uint32_t)(d * d);
            }
            if (y % 8U) {
                int d = *p - *(p - stride);
                dy[block] += (uint32_t)(d * d);
            }
        }
    }
    for (size_t i = 0U; i < 2U; ++i) {
        uint32_t hx = dx[2U * i] + dx[2U * i + 1U];
        uint32_t hy = dy[2U * i] + dy[2U * i + 1U];
        uint32_t vx = dx[i] + dx[i + 2U];
        uint32_t vy = dy[i] + dy[i + 2U];
        sum_x += hx;
        sum_y += hy;
        horizontal += hx < hy ? hx : hy;
        vertical += vx < vy ? vx : vy;
    }
    uint32_t shared = sum_x < sum_y ? sum_x : sum_y;
    uint32_t split = horizontal < vertical ? horizontal : vertical;
    if (split >= shared) return ENC_PRED_KEEP;
    return horizontal <= vertical ? ENC_PRED_HORIZONTAL : ENC_PRED_VERTICAL;
}

static uint32_t seam_energy(const uint8_t *input, size_t stride, size_t length,
                            size_t offset, int vertical) {
    size_t step = vertical ? 1U : stride;
    size_t along = vertical ? stride : 1U;
    uint32_t energy = 0U;
    for (size_t i = 0U; i < length; ++i) {
        const uint8_t *p = input + offset * step + i * along;
        int delta = *p - *(p - step);
        energy += (uint32_t)(delta * delta);
    }
    return energy;
}

/* One immutable-source proposal per large node. Its signaling cost is
 * included in the final comparison with the original binary tree. */
static uint8_t larger_split(const EncAc8x8RdSearchState *state,
                            size_t x, size_t y, size_t w, size_t h) {
    const uint8_t *p = state->input + y * state->stride + x;
    size_t stride = state->stride;
    /* Avoid spending extension symbols on noise and tiny edge variations. */
    uint32_t step = qlookup(state->qindex) / 64U;
    uint64_t minimum = (uint64_t)step * step * 32U;
    if (w == 64U && h == 64U && !state->color) {
        if (seam_energy(p, stride, 64U, 32U, 1) > minimum + 8U * seam_energy(p, stride, 64U, 32U, 0)) {
            return ENC_PRED_VERTICAL;
        }
    }
    if (!state->color && ((w == 64U && h == 32U) || (w == 32U && h == 64U))) {
        int v = w == 64U;
        uint32_t edges = seam_energy(p, stride, 32U, 8U, v) +
                         seam_energy(p, stride, 32U, 56U, v);
        uint32_t a = seam_energy(p, stride, 32U, 24U, v);
        uint32_t b = seam_energy(p, stride, 32U, 40U, v);
        uint32_t center = seam_energy(p, stride, 32U, 32U, v);
        if (edges + (a > b ? a : b) > minimum * 3U + 24U * center) {
            return (uint8_t)((v ? ENC_PRED_VERTICAL : ENC_PRED_HORIZONTAL) |
                             (a >= b ? ENC_PRED_FOUR_A : ENC_PRED_FOUR_B));
        }
    }
    if (w == 32U && h == 32U) {
        uint32_t hor = seam_energy(p, stride, 32U, 8U, 0) +
                       seam_energy(p, stride, 32U, 24U, 0);
        uint32_t ver = seam_energy(p, stride, 32U, 8U, 1) +
                       seam_energy(p, stride, 32U, 24U, 1);
        uint32_t mid_h = seam_energy(p, stride, 32U, 16U, 0);
        uint32_t mid_v = seam_energy(p, stride, 32U, 16U, 1);
        if ((hor > ver ? hor : ver) > minimum * 2U + 12U * (mid_h + mid_v)) {
            return ENC_PRED_THREE | (hor >= ver ? ENC_PRED_HORIZONTAL : ENC_PRED_VERTICAL);
        }
        if (mid_v > minimum + 8U * mid_h) return ENC_PRED_VERTICAL;
    }
    return ENC_PRED_KEEP;
}

enum { UPPER_LIMIT = 4, UPPER_SEAM = 254, UPPER_SEARCH = 255 };

static int has_upper_node(size_t width, size_t height) {
    return width >= 32U && height >= 32U && (width >= 64U || height >= 64U);
}

static size_t upper_index(const EncAc8x8RdSearchState *state, size_t x, size_t y) {
    return (y / 64U) * ((state->width + 63U) / 64U) + x / 64U;
}

/* One byte per superblock: horizontal/vertical root and two base-three
 * digits for the halves (binary, uneven A or uneven B). A partial root
 * can contain at most one fully visible half. */
static uint8_t upper_axis(unsigned int plan, size_t x, size_t y, size_t w, size_t h) {
    if (w == h) return plan >= 9U ? ENC_PRED_VERTICAL : ENC_PRED_KEEP;
    unsigned int half = ((w > h ? y : x) & 32U) ? plan % 3U : plan / 3U % 3U;
    if (!half) return ENC_PRED_KEEP;
    return (uint8_t)((w > h ? ENC_PRED_VERTICAL : ENC_PRED_HORIZONTAL) |
                     (half == 1U ? ENC_PRED_FOUR_A : ENC_PRED_FOUR_B));
}

static uint8_t upper_proposal(const EncAc8x8RdSearchState *state,
    size_t x, size_t y, size_t w, size_t h) {
    int vertical = w == h && larger_split(state, x, y, w, h) == ENC_PRED_VERTICAL;
    unsigned int plan = vertical ? 9U : 0U;
    size_t half_w = vertical ? 32U : w;
    size_t half_h = w == h && !vertical ? 32U : h;
    for (size_t i = 0; i < (w == h ? 2U : 1U); ++i) {
        uint8_t axis = larger_split(state, x + (vertical ? 32U * i : 0U),
            y + (vertical ? 0U : 32U * i), half_w, half_h);
        unsigned int digit = axis & ENC_PRED_FOUR_A ? 1U : axis & ENC_PRED_FOUR_B ? 2U : 0U;
        plan += digit * (i ? 1U : 3U);
    }
    return (uint8_t)plan;
}

/* Rank by energy at the boundaries the upper layouts can expose. */
static void shortlist_upper(EncAc8x8RdSearchState *state) {
    size_t selected[UPPER_LIMIT], count = 0;
    uint32_t scores[UPPER_LIMIT];
    size_t index = 0;
    for (size_t y = 0; y < state->height; y += 64U) {
        for (size_t x = 0; x < state->width; x += 64U, ++index) {
            state->upper[index] = UPPER_SEAM;
            size_t w = state->width - x >= 64U ? 64U : state->width - x >= 32U ? 32U : 0U;
            size_t h = state->height - y >= 64U ? 64U : state->height - y >= 32U ? 32U : 0U;
            if (!w || !h || (w < 64U && h < 64U)) continue;
            if (state->width <= 128U && state->height <= 128U) {
                state->upper[index] = UPPER_SEARCH;
                continue;
            }
            const uint8_t *p = state->input + y * state->stride + x;
            uint32_t score = 0;
            for (size_t i = 8U; i < 64U; i += 8U) {
                if (i == 16U || i == 48U) continue;
                if (w == 64U) score += seam_energy(p, state->stride, h, i, 1);
                if (h == 64U) score += seam_energy(p, state->stride, w, i, 0);
            }
            if (!score || (count == UPPER_LIMIT && score <= scores[count - 1U])) continue;
            if (count == UPPER_LIMIT) state->upper[selected[--count]] = UPPER_SEAM;
            size_t pos = count++;
            while (pos && score > scores[pos - 1U]) {
                scores[pos] = scores[pos - 1U];
                selected[pos] = selected[pos - 1U];
                --pos;
            }
            selected[pos] = index;
            scores[pos] = score;
            state->upper[index] = UPPER_SEARCH;
        }
    }
}

static const uint8_t layouts32[] = {
    ENC_PRED_KEEP, ENC_PRED_VERTICAL,
    ENC_PRED_THREE | ENC_PRED_HORIZONTAL, ENC_PRED_THREE | ENC_PRED_VERTICAL
};

/* Price the original proposal first, with the same live entropy prefix
 * and neighboring pixels for every alternative. */
static EncStatus rd_compare_layouts(EncAc8x8RdSearchState *state, void *transaction,
    size_t x, size_t y, size_t w, size_t h, uint8_t first, uint8_t *winner) {
    int upper = w == 64U || h == 64U;
    unsigned int count = !upper ? sizeof(layouts32) : w == h ? 18U : 3U;
    uint8_t saved[64 * 64];
    uint8_t *pixels = state->padded_reconstruction + y * state->padded_width + x;
    for (size_t row = 0; row < h; ++row)
        for (size_t col = 0; col < w; ++col)
            saved[row * w + col] = pixels[row * state->padded_width + col];
    uint8_t best = first;
    uint64_t best_cost = UINT64_MAX, ceiling_error = 0;
    size_t ceiling_bits = 0;
    for (unsigned int pass = 0; pass < count; ++pass) {
        unsigned int plan = w == h ? pass : pass * 3U;
        uint8_t choice = (uint8_t)(!pass ? first : plan == first ? 0 : plan);
        uint8_t axis;
        if (upper) {
            axis = upper_axis(choice, x, y, w, h);
            ++state->tree.trials64;
        } else {
            axis = layouts32[choice];
            ++state->tree.trials32;
        }
        EncAc8x8RdSearchState trial;
        int16_t levels[64 * 64];
        uint8_t modes[64], shapes[64];
        size_t bits;
        EncStatus status = enc_memory_copy(&trial, sizeof(trial), state, sizeof(*state));
        if (status != ENC_OK) return status;
        trial.stored_levels = levels;
        trial.stored_modes = modes;
        trial.stored_shapes = shapes;
        trial.stored_block_count = w * h / 64U;
        trial.stored_level_index = trial.stored_mode_index = 0;
        trial.squared_error = trial.trials = 0;
        trial.uv_luma_modes = trial.prediction_splits = 0;
        trial.trial_plan = upper ? &choice : 0;
        trial.trial_limit = pass && !state->unpruned ? ceiling_error : UINT64_MAX;
        status = enc_rect_rd_trial(transaction, &trial, axis, &bits);
        for (size_t row = 0; row < h; ++row)
            for (size_t col = 0; col < w; ++col)
                pixels[row * state->padded_width + col] = saved[row * w + col];
        state->trials += trial.trials;
        if (status == ENC_TRIAL_PRUNED) continue;
        if (status != ENC_OK) return status;
        if (!pass) {
            ceiling_bits = bits;
            ceiling_error = trial.squared_error;
        }
        uint64_t cost = rd_cost(trial.squared_error, bits, qlookup(state->qindex));
        if (bits <= ceiling_bits && trial.squared_error <= ceiling_error && cost < best_cost) {
            best_cost = cost;
            best = choice;
        }
    }
    *winner = best;
    return ENC_OK;
}

static EncStatus rd_choose_upper(EncAc8x8RdSearchState *state, void *transaction,
    size_t x, size_t y, size_t w, size_t h, uint8_t *record, uint8_t *axis) {
    int root = w == h;
    if (*record == UPPER_SEARCH) {
        if (state->replay || !transaction) return ENC_INVALID_ARGUMENT;
        uint8_t first = upper_proposal(state, x, y, w, h);
        uint8_t best;
        EncStatus status = rd_compare_layouts(state, transaction, x, y, w, h, first, &best);
        if (status != ENC_OK) return status;
        *record = best;
        state->tree.roots64 += root;
        state->tree.halves64 += !root;
        state->tree.changed64 += best != first;
        state->tree.vertical64 += root && best >= 9U;
    }
    *axis = upper_axis(*record, x, y, w, h);
    if (!state->replay) {
        state->tree.large += *axis != ENC_PRED_KEEP;
        state->tree.uneven += *axis >= ENC_PRED_FOUR_A;
    }
    return ENC_OK;
}

/* A 32x32 node shares its upper-left map byte with a possible 16x16
 * descendant. The low four bits already encode that descendant's tree. */
static EncStatus rd_choose32(EncAc8x8RdSearchState *state, void *transaction,
    size_t x, size_t y, uint8_t *axis) {
    size_t index = y / 8U * (state->padded_width / 8U) + x / 8U;
    uint8_t *record = state->prediction_splits + index;
    uint8_t proposal = larger_split(state, x, y, 32U, 32U);
    uint8_t first = 0;
    while (first < sizeof(layouts32) && layouts32[first] != proposal) ++first;
    if (first == sizeof(layouts32)) return ENC_INVALID_ARGUMENT;
    uint8_t best = first;
    if (state->replay || state->partition_search >= RD_JOINT) {
        best = *record >> 4;
        if (best >= sizeof(layouts32)) return ENC_INVALID_ARGUMENT;
    } else if (proposal || (state->width <= 128U && state->height <= 128U) ||
               (state->color && state->upper && state->upper[upper_index(state, x, y)] != UPPER_SEAM)) {
        EncStatus status = rd_compare_layouts(state, transaction, x, y, 32U, 32U, first, &best);
        if (status != ENC_OK) return status;
        ++state->tree.parents32;
        *record = (uint8_t)((best << 4) | (*record & 15U));
    }
    *axis = layouts32[best];
    if (!state->replay) {
        state->tree.changed32 += best != first;
        state->tree.three32 += best >= 2U;
        state->tree.large += *axis != ENC_PRED_KEEP;
    }
    return ENC_OK;
}

static EncStatus rd_choose_split(
    void *opaque, void *transaction, size_t x, size_t y,
    size_t width, size_t height, uint8_t *axis) {
    EncAc8x8RdSearchState *state = opaque;
    int deep = state->partition_search == RD_TREE || state->partition_search >= RD_JOINT;
    /* Freeze descendant policy while comparing the upper layouts. The
     * selected geometry then gets the usual 32x32 and 16x16 competition. */
    if (state->trial_plan) {
        *axis = has_upper_node(width, height)
            ? upper_axis(*state->trial_plan, x, y, width, height)
            : larger_split(state, x, y, width, height);
        return ENC_OK;
    }
    if (state->upper && has_upper_node(width, height)) {
        size_t index = upper_index(state, x, y);
        if (state->upper[index] != UPPER_SEAM)
            return rd_choose_upper(state, transaction, x, y, width, height, &state->upper[index], axis);
    }
    if (state->compete32 && width == 32U && height == 32U)
        return rd_choose32(state, transaction, x, y, axis);
    if (!transaction || width > 16U || height > 16U) {
        *axis = deep ? larger_split(state, x, y, width, height) : ENC_PRED_KEEP;
        if (*axis && !state->replay) {
            ++state->tree.large;
            if (*axis >= ENC_PRED_FOUR_A) ++state->tree.uneven;
        }
        return ENC_OK;
    }
    size_t index = deep ? y / 8U * (state->padded_width / 8U) + x / 8U :
                          y / 16U * (state->width / 16U) + x / 16U;
    uint8_t scratch = 0;
    uint8_t *record = state->prediction_splits ? &state->prediction_splits[index] : &scratch;
    uint8_t *pixels = state->padded_reconstruction + y * state->padded_width + x;
    uint8_t saved[256U];
    EncRdLeafCache branch_cache;
    size_t parent_bits = 0U;
    uint64_t parent_error = 0U;
    size_t row, col;
    *axis = *record & 15U;
    if (state->replay) return ENC_OK;
    if (state->partition_search >= RD_JOINT) {
        /* Reuse the recursive pass's chosen geometry, not its predictors. */
        state->horizontal_splits += (*axis & ENC_PRED_AXIS) == ENC_PRED_HORIZONTAL;
        state->vertical_splits += (*axis & ENC_PRED_AXIS) == ENC_PRED_VERTICAL;
        state->tree.split8 += !!(*axis & ENC_PRED_FIRST) + !!(*axis & ENC_PRED_SECOND);
        return ENC_OK;
    }
    uint8_t proposal = deep ? prediction_split(
        state->input + y * state->stride + x, state->stride) : *record;
    int oracle = state->width <= 128U && state->height <= 128U;
    if (!proposal && !(deep && oracle)) return ENC_OK;
    uint8_t choices[] = {
        ENC_PRED_KEEP, ENC_PRED_HORIZONTAL, ENC_PRED_VERTICAL,
        ENC_PRED_HORIZONTAL | ENC_PRED_FIRST, ENC_PRED_HORIZONTAL | ENC_PRED_SECOND,
        ENC_PRED_VERTICAL | ENC_PRED_FIRST, ENC_PRED_VERTICAL | ENC_PRED_SECOND,
        ENC_PRED_HORIZONTAL | ENC_PRED_FIRST | ENC_PRED_SECOND,
        ENC_PRED_VERTICAL | ENC_PRED_FIRST | ENC_PRED_SECOND
    };
    size_t count = deep ? sizeof(choices) : 2U;
    if (!deep) choices[1U] = proposal;
    uint64_t best_cost = UINT64_MAX;
    uint32_t q = qlookup(state->qindex);
    *axis = ENC_PRED_KEEP;
    if (deep) ++state->tree.parents;
    enc_memory_fill(branch_cache.count, 0U, sizeof(branch_cache.count));

    for (row = 0U; row < 16U; ++row) {
        for (col = 0U; col < 16U; ++col) {
            saved[row * 16U + col] = pixels[row * state->padded_width + col];
        }
    }
    for (size_t pass = 0U; pass < count; ++pass) {
        EncAc8x8RdSearchState trial;
        /* Score the original shortlist before considering deeper branches,
         * even if the last binary alternative was pruned. */
        if (pass == 3U && *axis && *axis != proposal) ++state->tree.shortlist_misses;
        int16_t levels[4U * 64U];
        uint8_t modes[4U], shapes[4U];
        size_t bits;
        EncStatus status = enc_memory_copy(&trial, sizeof(trial), state, sizeof(*state));
        if (status != ENC_OK) return status;
        trial.stored_block_count = 4U;
        trial.stored_levels = levels;
        trial.stored_modes = modes;
        trial.stored_shapes = shapes;
        trial.stored_level_index = trial.stored_mode_index = 0U;
        trial.trials = 0U;
        trial.squared_error = 0U;
        trial.uv_luma_modes = 0;
        trial.branch_cache = state->unpruned ? 0 : &branch_cache;
        trial.trial_limit = pass && !state->unpruned ? parent_error : UINT64_MAX;
        status = enc_rect_rd_trial(transaction, &trial, choices[pass], &bits);
        for (row = 0U; row < 16U; ++row) {
            for (col = 0U; col < 16U; ++col) {
                pixels[row * state->padded_width + col] = saved[row * 16U + col];
            }
        }
        state->trials += trial.trials;
        if (deep) ++state->tree.trials;
        if (status == ENC_TRIAL_PRUNED) {
            ++state->tree.pruned;
            continue;
        }
        if (status != ENC_OK) return status;
        if (!pass) {
            parent_bits = bits;
            parent_error = trial.squared_error;
        }
        uint64_t cost = rd_cost(trial.squared_error, bits, q);
        if (bits <= parent_bits && trial.squared_error <= parent_error && cost < best_cost) {
            best_cost = cost;
            *axis = choices[pass];
        }
    }
    *record = (uint8_t)((*record & 0xf0U) | *axis);
    state->horizontal_splits += (*axis & ENC_PRED_AXIS) == ENC_PRED_HORIZONTAL;
    state->vertical_splits += (*axis & ENC_PRED_AXIS) == ENC_PRED_VERTICAL;
    if (deep) {
        state->tree.split8 += !!(*axis & ENC_PRED_FIRST) + !!(*axis & ENC_PRED_SECOND);
    }
    return ENC_OK;
}

static EncStatus rd_write_mono_tile(
    EncAc8x8RdSearchState *search, uint8_t *tile, size_t capacity,
    size_t *tile_size) {
    if (search->prediction_splits) {
        return enc_rect_rd_grid_tile_q(
            tile, capacity, tile_size, search->width, search->height, search->qindex,
            partition_rd_select_transaction_leaf, search, rd_choose_split);
    }
    if (search->partition_search) {
        return enc_partition_rd_grid_tile_q(
            tile, capacity, tile_size, search->width, search->height, search->qindex,
            partition_rd_select_transaction_leaf, search);
    }
    return enc_ac8x8_rd_grid_tile_q(
        tile, capacity, tile_size, search->width, search->height, search->qindex,
        rd_select_transaction_leaf, search);
}

static void rd_restart_replay(EncAc8x8RdSearchState *search, size_t pixels) {
    enc_memory_fill(search->padded_reconstruction, 0U, pixels);
    search->superblock_x = search->superblock_y = SIZE_MAX;
    enc_memory_fill(search->reconstructed_cells, 0U, sizeof(search->reconstructed_cells));
    search->squared_error = search->searched_blocks = search->ac_blocks = 0U;
    search->stored_level_index = search->stored_mode_index = 0U;
    search->replay = 1;
}

static EncStatus enc_ac8x8_i400_rd_transaction_workspace(
    const uint8_t *input, size_t width, size_t height, size_t stride,
    unsigned int qindex, void *workspace, size_t workspace_capacity,
    void *stream, size_t stream_capacity, uint8_t *reconstruction,
    size_t reconstruction_capacity, EncAc8x8Result *result,
    int partition_search, int broad) {
    EncAc8x8Result current;
    EncAc8x8WorkspaceLayout layout;
    EncM3WorkspaceLayout m3_layout;
    EncAc8x8RdSearchState search = {0};
    EncFilterParams filter = {0};
    size_t restoration_units = 0U;
    uint8_t *cursor;
    uint8_t *padded_reconstruction;
    int16_t *levels;
    uint8_t *modes;
    uint8_t *shapes;
    uint8_t *splits = 0;
    uint8_t *tile;
    uint8_t *payload;
    uint8_t *candidate_stream;
    size_t candidate_size;
    size_t tile_size;
    size_t selected_size = 0U;
    uint64_t selected_error = 0U;
    int trellis = partition_search == RD_TRELLIS;
    int upper = partition_search == RD_SUPER;
    if (partition_search == RD_COMPETE || upper) {
        search.compete32 = 1;
        partition_search = RD_TREE;
    }
    int bounded_seed = 0;
    size_t row;
    EncStatus status;
    if (broad || partition_search) {
        current = *result;
    } else {
        status = enc_ac8x8_i400_q_workspace(
            input, width, height, stride, qindex, ENC_AC8X8_SEARCH_BOUNDED,
            workspace, workspace_capacity, stream, stream_capacity,
            reconstruction, reconstruction_capacity, &current);
        if (status != ENC_OK) return status;
        current.baseline_stream_size = current.stream_size;
        current.baseline_squared_error = current.squared_error;
    }
    status = enc_ac8x8_query_workspace(width, height, &layout);
    if (status != ENC_OK) return status;
    status = enc_m3_query_workspace(width, height, &m3_layout);
    if (status != ENC_OK) return status;
    uint8_t *bounded_reference = (uint8_t *)workspace + m3_layout.size;
    if (partition_search == RD_FIXED && !broad &&
        width >= 16U && height >= 16U && (width >= 64U || height >= 64U)) {
        /* Compare alternate prediction trees against the same per-leaf
         * ceiling as the first RD pass, independent of later full frames. */
        status = enc_memory_copy(bounded_reference, m3_layout.pixel_count,
                                 reconstruction, m3_layout.pixel_count);
        if (status != ENC_OK) return status;
    }
    cursor = bounded_reference + m3_layout.pixel_count;
    padded_reconstruction = cursor;
    cursor += m3_layout.padded_pixel_count;
    if ((uintptr_t)cursor % ENC_M3_WORKSPACE_ALIGNMENT != 0U) ++cursor;
    levels = (int16_t *)(void *)cursor;
    cursor += m3_layout.block_count * 64U * sizeof(*levels);
    modes = cursor;
    cursor += m3_layout.block_count;
    shapes = cursor;
    cursor += m3_layout.block_count;
    /* The first five staging maps belong to P3. Retain the last admitted
     * syntax decisions after them, and signed byte levels beyond the
     * restoration scratch. Neither region is needed to pack the frame. */
    _Static_assert(ENC_AC8X8_LEVEL_LIMIT_BROAD <= INT8_MAX, "saved levels fit in one byte");
    size_t blocks = m3_layout.block_count;
    int eligible = width >= 16U && height >= 16U && (width > 64U || height > 64U);
    size_t alignment = _Alignof(uint32_t);
    size_t map_bytes = 9U + 2U * sizeof(uint32_t);
    if (eligible && (blocks > (m3_layout.stream_capacity - alignment) / map_bytes ||
        3U * m3_layout.pixel_count + m3_layout.stream_capacity +
        m3_layout.padded_pixel_count > m3_layout.size)) return ENC_OUT_OF_SPACE;
    uint8_t *seed = cursor + 5U * blocks;
    uint8_t *prefix_space = seed + 1U + 4U * blocks;
    size_t misalignment = (uintptr_t)prefix_space % alignment;
    if (misalignment) prefix_space += alignment - misalignment;
    uint32_t *prefix_q4 = (uint32_t *)(void *)prefix_space;
    if (eligible) {
        search.prefix_q4 = trellis ? prefix_q4 : prefix_q4 + blocks;
        if (!trellis) enc_memory_fill(search.prefix_q4, 0U, blocks * sizeof(*prefix_q4));
    }
    int8_t *seed_levels = (int8_t *)(bounded_reference - m3_layout.padded_pixel_count);
    if (trellis) {
        if (!eligible || !seed[0]) return ENC_OK;
        bounded_seed = seed[0] == UINT8_MAX;
        partition_search = bounded_seed ? RD_FIXED : seed[0] - 1;
        broad = current.rd_broad_selected;
    } else if (eligible && !partition_search && !broad) {
        seed[0] = 0;
        /* The bounded AC encode just left its levels in this slot. */
        if (current.admitted) {
            seed[0] = UINT8_MAX;
            enc_memory_fill(seed + 1U, 0U, 2U * blocks);
            for (size_t i = 0; i < blocks * 64U; ++i) seed_levels[i] = (int8_t)levels[i];
        }
    }
    int fixed_tx = partition_search == RD_LARGE_AC;
    if (partition_search == RD_EXTENDED || fixed_tx) {
        /* Keep the fixed angular modes alongside the joint split and TX maps.
         * The joint search can lose, so it must not overwrite this seed. */
        if (m3_layout.block_count > m3_layout.stream_capacity / 4U) return ENC_OUT_OF_SPACE;
        modes = cursor + 2U * m3_layout.block_count;
        shapes = modes + m3_layout.block_count;
        if (fixed_tx) search.tx_map = cursor + m3_layout.block_count;
    } else if (partition_search == RD_TREE || partition_search >= RD_JOINT) {
        if (m3_layout.block_count > m3_layout.stream_capacity / 2U) return ENC_OUT_OF_SPACE;
        splits = cursor;
        search.tx_map = splits + m3_layout.block_count;
        if (upper) {
            if (blocks > m3_layout.stream_capacity / 3U) return ENC_OUT_OF_SPACE;
            search.upper = cursor + 2U * blocks;
        }
        if (partition_search == RD_FLEX) {
            if (m3_layout.block_count > m3_layout.stream_capacity / 5U) return ENC_OUT_OF_SPACE;
            search.shape_high = cursor + 4U * m3_layout.block_count;
        }
        if (partition_search == RD_TREE && !trellis) enc_memory_fill(splits, 0U, m3_layout.block_count);
        enc_memory_fill(search.tx_map, 0U, m3_layout.block_count);
        search.trial_limit = UINT64_MAX;
    } else if (partition_search == RD_RECT && trellis) {
        splits = cursor;
    } else if (partition_search == RD_RECT) {
        /* The bounded stream staging slot is idle throughout RD and replay. */
        size_t index = 0U;
        int proposed = 0;
        splits = cursor;
        if ((width / 16U) * (height / 16U) > m3_layout.stream_capacity) {
            return ENC_OUT_OF_SPACE;
        }
        for (size_t y = 0U; y + 16U <= height; y += 16U) {
            for (size_t x = 0U; x + 16U <= width; x += 16U) {
                uint8_t axis = prediction_split(input + y * stride + x, stride);
                splits[index++] = axis;
                proposed |= axis != ENC_PRED_KEEP;
            }
        }
        if (!proposed) return ENC_OK;
    }
    cursor += m3_layout.stream_capacity;
    tile = cursor;
    cursor += m3_layout.stream_capacity;
    payload = cursor;
    cursor += m3_layout.stream_capacity;
    candidate_stream = cursor;
    if ((size_t)(cursor + m3_layout.stream_capacity - (uint8_t *)workspace) >
        layout.size) {
        return ENC_OVERFLOW;
    }
    enc_memory_fill(
        padded_reconstruction, 0U, m3_layout.padded_pixel_count);
    search.input = input;
    search.width = width;
    search.height = height;
    search.stride = stride;
    search.padded_reconstruction = padded_reconstruction;
    search.padded_width = m3_layout.padded_width;
    search.qindex = qindex;
    search.superblock_x = SIZE_MAX;
    search.superblock_y = SIZE_MAX;
    enc_memory_fill(
        search.reconstructed_cells, 0U, sizeof(search.reconstructed_cells));
    search.squared_error = 0U;
    search.searched_blocks = 0U;
    search.ac_blocks = 0U;
    search.trials = current.candidate_trials;
    search.stored_levels = levels;
    search.stored_modes = modes;
    search.stored_block_count = m3_layout.block_count;
    search.stored_level_index = 0U;
    search.stored_mode_index = 0U;
    search.incumbent_reconstruction = splits || partition_search >= RD_ANGULAR
        ? bounded_reference : reconstruction;
    search.incumbent_stride = width;
    search.replay = trellis;
    search.trellis = trellis;
    search.partition_search = partition_search;
    search.broad = broad;
    search.adst_blocks = 0U;
    search.stored_shapes = shapes;
    search.prediction_splits = splits;
    if (upper) shortlist_upper(&search);
    search.horizontal_splits = search.vertical_splits = 0U;
    for (row = 0U; row < 7U; ++row) search.mode_counts[row] = 0U;
    for (row = 0U; row < 3U; ++row) search.residual_counts[row] = 0U;
    for (row = 0U; row < 2U; ++row) {
        search.partition_counts[row] = 0U;
        search.transform_counts[row] = 0U;
    }
    if (trellis) {
        for (size_t i = 0; i < blocks * 64U; ++i) levels[i] = seed_levels[i];
        for (size_t i = 0; i < blocks; ++i) {
            modes[i] = seed[1U + i];
            shapes[i] = seed[1U + blocks + i];
            if (search.shape_high) search.shape_high[i] = seed[1U + 2U * blocks + i];
            if (splits) splits[i] = seed[1U + 3U * blocks + i];
        }
        if (bounded_seed) {
            /* The bounded writer has no per-leaf trace. Obtain it only if
             * that stream survived the entire search. */
            search.trellis = 0;
            status = rd_write_mono_tile(&search, tile, m3_layout.stream_capacity, &tile_size);
            if (status != ENC_OK) return status;
            if (search.squared_error != current.squared_error) return ENC_SIZE_MISMATCH;
            search.trellis = 1;
            search.superblock_x = search.superblock_y = SIZE_MAX;
            search.stored_mode_index = search.stored_level_index = 0;
            search.ac_blocks = search.searched_blocks = search.squared_error = 0;
            enc_memory_fill(padded_reconstruction, 0U, m3_layout.padded_pixel_count);
        }
    } else {
        enc_memory_fill(levels, 0U, blocks * 64U * sizeof(*levels));
    }
    if (!trellis && partition_search < RD_TRANSFORMS) {
        enc_memory_fill(modes, 0U, m3_layout.block_count);
        enc_memory_fill(shapes, 0U, m3_layout.block_count);
    }
    /* Both payload and candidate-stream staging are idle until replay. */
    search.rates = trellis ? 0 : rd_rate_cache(payload, 2U * m3_layout.stream_capacity);
    status = rd_write_mono_tile(&search, tile, m3_layout.stream_capacity,
                                &tile_size);
    search.rates = 0;
    if (status != ENC_OK) {
        if (trellis || broad || partition_search) return status;
        *result = current;
        rd_record_search_telemetry(result, &search);
        return ENC_OK;
    }
    if (trellis) {
        result->tree.trellis_trials = search.tree.trellis_trials;
        result->candidate_trials += search.tree.trellis_trials;
        if (!search.tree.trellis_blocks) return ENC_OK;
        search.trellis = 0;
        search.prefix_q4 = 0;
    } else if (search.compete32) {
        result->tree.parents32 += search.tree.parents32;
        result->tree.trials32 += search.tree.trials32;
        result->tree.roots64 = search.tree.roots64;
        result->tree.halves64 = search.tree.halves64;
        result->tree.trials64 = search.tree.trials64;
        search.tree.parents32 = result->tree.parents32;
        search.tree.trials32 = result->tree.trials32;
        result->candidate_trials = search.trials;
        if (!(upper ? search.tree.changed64 : search.tree.changed32)) return ENC_OK;
        if ((width > 128U || height > 128U) && (!upper || current.tree.angular)) {
            partition_search = search.partition_search = RD_JOINT;
            search.tree.changed32 = search.tree.three32 = search.tree.large = search.tree.uneven = 0;
            search.horizontal_splits = search.vertical_splits = search.tree.split8 = 0;
            enc_memory_fill(search.mode_counts, 0U, sizeof(search.mode_counts));
            enc_memory_fill(search.residual_counts, 0U, sizeof(search.residual_counts));
            enc_memory_fill(search.partition_counts, 0U, sizeof(search.partition_counts));
            enc_memory_fill(search.transform_counts, 0U, sizeof(search.transform_counts));
            rd_restart_replay(&search, m3_layout.padded_pixel_count);
            search.replay = 0;
            search.rates = rd_rate_cache(payload, 2U * m3_layout.stream_capacity);
            status = rd_write_mono_tile(&search, tile, m3_layout.stream_capacity, &tile_size);
            if (status != ENC_OK) return status;
            search.rates = 0;
            /* Reprice the changed traversal before spending any trellis credit. */
            rd_restart_replay(&search, m3_layout.padded_pixel_count);
            status = rd_write_mono_tile(&search, tile, m3_layout.stream_capacity, &tile_size);
            if (status != ENC_OK) return status;
            rd_restart_replay(&search, m3_layout.padded_pixel_count);
            search.trellis = 1;
            enc_memory_fill(search.residual_counts, 0U, sizeof(search.residual_counts));
            status = rd_write_mono_tile(&search, tile, m3_layout.stream_capacity, &tile_size);
            if (status != ENC_OK) return status;
            search.trials += search.tree.trellis_trials;
            search.trellis = 0;
            search.prefix_q4 = 0;
        }
        search.tree.trellis_trials += current.tree.trellis_trials;
        result->tree.trellis_trials = search.tree.trellis_trials;
    } else if (partition_search == RD_TREE) result->tree = search.tree;
    if (trellis || splits || partition_search >= RD_ANGULAR) {
        if (!trellis && (partition_search == RD_FLEX ?
            !(search.tree.tx_mixed || search.tree.tx_8x16 || search.tree.tx_16x8 ||
              search.tree.tx_wide16 || search.tree.tx_identity ||
              search.tree.tx_vert || search.tree.tx_horiz) :
            partition_search >= RD_TRANSFORMS ?
            !(search.tree.tx_hybrid || search.tree.tx_flip || search.adst_blocks ||
              search.tree.tx_ac16) :
            !(search.horizontal_splits || search.vertical_splits || search.tree.large ||
              search.tree.changed32 || search.tree.changed64 ||
              search.tree.angular))) {
            result->candidate_trials = search.trials;
            return ENC_OK;
        }
        selected_size = tile_size;
        selected_error = search.squared_error;
        status = enc_memory_copy(payload, m3_layout.stream_capacity, tile, tile_size);
        if (status != ENC_OK) return status;
    }
    rd_restart_replay(&search, m3_layout.padded_pixel_count);
    status = rd_write_mono_tile(&search, tile, m3_layout.stream_capacity,
                                &tile_size);
    if (status != ENC_OK) {
        if (trellis || broad || partition_search) return status;
        *result = current;
        rd_record_search_telemetry(result, &search);
        return ENC_OK;
    }
    if (trellis || splits || partition_search >= RD_ANGULAR) {
        if (selected_size != tile_size || selected_error != search.squared_error) {
            return ENC_SIZE_MISMATCH;
        }
        for (size_t i = 0U; i < tile_size; ++i) {
            if (payload[i] != tile[i]) return ENC_SIZE_MISMATCH;
        }
    }
    int extended = partition_search >= RD_EXTENDED;
    if ((broad || partition_search == RD_TREE || (extended && tile_size < current.stream_size)) &&
        width > 64U && height > 64U &&
        !(width % 8U || height % 8U)) {
        status = enc_deblock_search(
            input, stride, padded_reconstruction, width, height, m3_layout.padded_width,
            qindex, 8U, 0U, payload, m3_layout.stream_capacity, &search.squared_error,
            &filter, search.tx_map);
        if (status != ENC_OK) return status;
        if (broad && tile_size < current.stream_size && search.squared_error < current.squared_error) {
            status = enc_memory_copy(workspace, m3_layout.size, padded_reconstruction,
                                     m3_layout.pixel_count);
            if (status != ENC_OK) return status;
            /* At most two extra header bytes plus one OBU length byte. */
            status = enc_cdef_search(input, stride, padded_reconstruction, width, height,
                payload, m3_layout.stream_capacity, &search.squared_error,
                rd_cost(0U, 24U, qlookup(qindex)) / 4096U, &filter.cdef);
            if (status != ENC_OK) return status;
        }
    }
    status = pack_rd_mono(width, height, qindex, filter, tile, tile_size,
                          payload, candidate_stream, m3_layout.stream_capacity, &candidate_size);
    if (status != ENC_OK) return status;
    if (filter.cdef) {
        uint8_t units[ENC_RESTORATION_MAX_UNITS];
        uint8_t *restored = (uint8_t *)workspace + m3_layout.pixel_count;
        uint64_t gain;
        size_t selected = enc_restore_luma(
            input, stride, workspace, padded_reconstruction, width, height, restored, units,
            rd_cost(0U, 2U, qlookup(qindex)) / 4096U, &gain);
        if (selected) {
            uint64_t unfiltered = search.squared_error;
            size_t restored_size;
            uint8_t *restored_stream = restored + 2U * m3_layout.pixel_count;
            if (3U * m3_layout.pixel_count + m3_layout.stream_capacity > m3_layout.size) {
                return ENC_OUT_OF_SPACE;
            }
            search.padded_reconstruction = restored + m3_layout.pixel_count;
            enc_memory_fill(search.padded_reconstruction, 0U, m3_layout.pixel_count);
            search.stored_level_index = search.stored_mode_index = 0U;
            search.superblock_x = search.superblock_y = SIZE_MAX;
            search.ac_blocks = search.searched_blocks = search.squared_error = 0U;
            status = enc_ac8x8_restored_tile(tile, m3_layout.stream_capacity, &tile_size,
                width, height, qindex, rd_select_transaction_leaf, &search, units);
            if (status != ENC_OK) return status;
            filter.restoration = 1;
            status = pack_rd_mono(width, height, qindex, filter, tile, tile_size,
                                  payload, restored_stream, m3_layout.stream_capacity,
                                  &restored_size);
            if (status != ENC_OK) return status;
            search.squared_error = unfiltered;
            if (restored_size <= current.stream_size &&
                rd_cost(unfiltered - gain, restored_size * 8U, qlookup(qindex)) <
                rd_cost(unfiltered, candidate_size * 8U, qlookup(qindex))) {
                candidate_stream = restored_stream;
                candidate_size = restored_size;
                padded_reconstruction = restored;
                search.squared_error -= gain;
                restoration_units = selected;
            }
        }
    }
    if ((trellis || broad || partition_search) &&
        ((!trellis && partition_search && !splits && partition_search < RD_ANGULAR &&
          search.transform_counts[1U] == 0U &&
          !search.adst_blocks && !search.tree.angular) ||
         candidate_size > current.stream_size ||
         search.squared_error > current.squared_error ||
         (candidate_size == current.stream_size &&
          search.squared_error == current.squared_error))) {
        if (!trellis) result->candidate_trials = search.trials;
        result->candidate_stream_size = candidate_size;
        result->candidate_squared_error = search.squared_error;
        if (!trellis && partition_search && !splits && partition_search < RD_ANGULAR) {
            for (row = 0U; row < 2U; ++row) {
                result->rd_partition_counts[row] = search.partition_counts[row];
                result->rd_transform_counts[row] = search.transform_counts[row];
            }
        }
        return ENC_OK;
    }
    if ((extended || trellis || search.compete32) && current.deblock_mask &&
        enc_deblock_boundary_sse(padded_reconstruction, m3_layout.padded_width,
                                 input, stride, width, height, 8U) >
        enc_deblock_boundary_sse(reconstruction, width, input, stride, width, height, 8U)) {
        if (!trellis) result->candidate_trials = search.trials;
        return ENC_OK;
    }
    /*
     * Admission is a complete-objective comparison: retain the incumbent
     * unless candidate SSE is no worse and SSE*4096 + q^2*exact bits is
     * strictly lower. The M1 partial-edge candidate remains diagnostic;
     * the wide and adaptive passes use the padded reference dimensions.
     */
    if ((!trellis && !broad && !partition_search && ((width & 15U) != 0U || (height & 15U) != 0U)) ||
        candidate_size > stream_capacity ||
        search.squared_error > current.squared_error ||
        rd_cost(search.squared_error, candidate_size * 8U, qlookup(qindex)) >=
            rd_cost(current.squared_error, current.stream_size * 8U,
                    qlookup(qindex))) {
        *result = current;
        result->admitted = 0;
        result->baseline_stream_size = current.stream_size;
        result->baseline_squared_error = current.squared_error;
        result->candidate_stream_size = candidate_size;
        result->candidate_squared_error = search.squared_error;
        rd_record_search_telemetry(result, &search);
        return ENC_OK;
    }
    for (row = 0U; row < height; ++row) {
        status = enc_memory_copy(
            reconstruction + row * width, width,
            padded_reconstruction + row * m3_layout.padded_width, width);
        if (status != ENC_OK) return status;
    }
    status = enc_memory_copy(
        stream, stream_capacity, candidate_stream, candidate_size);
    if (status != ENC_OK) return status;
    *result = current;
    result->stream_size = candidate_size;
    result->baseline_stream_size = current.stream_size;
    result->candidate_stream_size = candidate_size;
    result->squared_error = search.squared_error;
    result->baseline_squared_error = current.squared_error;
    result->candidate_squared_error = search.squared_error;
    result->searched_blocks = search.searched_blocks;
    result->ac_blocks = search.ac_blocks;
    if (trellis) {
        result->tree.trellis_trials = search.tree.trellis_trials;
        result->tree.trellis_blocks = search.tree.trellis_blocks;
        result->tree.trellis_joint = search.tree.trellis_joint;
        result->tree.trellis_eob = search.tree.trellis_eob;
        result->tree.tx_mixed = search.tree.tx_mixed;
        for (size_t i = 0; i < 3; ++i) result->rd_residual_counts[i] = search.residual_counts[i];
        result->candidate_trials += search.tree.trellis_trials;
        result->admitted = 1;
        if (bounded_seed) {
            enc_memory_fill(result->rd_mode_counts, 0, sizeof(result->rd_mode_counts));
            result->rd_mode_counts[0] = search.stored_mode_index;
        }
        result->deblock_mask = filter.mask;
        result->cdef_strength = filter.cdef;
        result->restoration_units = restoration_units;
        return ENC_OK;
    }
    if (eligible && !search.compete32) {
        seed[0] = (uint8_t)(partition_search + 1);
        for (size_t i = 0; i < blocks; ++i) {
            prefix_q4[i] = search.prefix_q4[i];
            seed[1U + i] = modes[i];
            seed[1U + blocks + i] = shapes[i];
            if (search.shape_high) seed[1U + 2U * blocks + i] = search.shape_high[i];
            if (splits) seed[1U + 3U * blocks + i] = splits[i];
        }
        for (size_t i = 0; i < blocks * 64U; ++i) seed_levels[i] = (int8_t)levels[i];
    }
    rd_record_search_telemetry(result, &search);
    result->workspace_size = layout.size;
    result->qindex = qindex;
    result->admitted = 1;
    result->rd_broad_selected = broad;
    result->deblock_mask = filter.mask;
    result->rd_partition_selected = search.transform_counts[1U] != 0U;
    result->rd_horizontal_splits = search.horizontal_splits;
    result->rd_vertical_splits = search.vertical_splits;
    if (partition_search == RD_TREE || partition_search >= RD_JOINT) {
        result->tree = search.tree;
        result->tree.selected = search.horizontal_splits || search.vertical_splits ||
                                search.tree.large || search.tree.changed32 || search.tree.changed64;
    } else if (partition_search >= RD_ANGULAR) {
        result->tree.selected = 0;
        result->tree.angular = search.tree.angular;
        result->tree.outward = search.tree.outward;
        for (size_t i = 0; i < 3U; ++i) result->tree.mrl[i] = search.tree.mrl[i];
    }
    result->adst_blocks = search.adst_blocks;
    result->cdef_strength = filter.cdef;
    result->restoration_units = restoration_units;
    return ENC_OK;
}

static EncStatus enc_ac8x8_i400_rd_workspace(
    const uint8_t *input, size_t width, size_t height, size_t stride,
    unsigned int qindex, void *workspace, size_t workspace_capacity,
    void *stream, size_t stream_capacity, uint8_t *reconstruction,
    size_t reconstruction_capacity, EncAc8x8Result *result) {
    EncStatus status = enc_ac8x8_i400_rd_transaction_workspace(
        input, width, height, stride, qindex, workspace, workspace_capacity,
        stream, stream_capacity, reconstruction, reconstruction_capacity,
        result, RD_FIXED, 0);
    if (status != ENC_OK || width <= 8U || height <= 8U) return status;
    if (width <= 64U && height <= 64U) {
        if (!has_upper_node(width, height) || !result->squared_error) return ENC_OK;
        return enc_ac8x8_i400_rd_transaction_workspace(
            input, width, height, stride, qindex, workspace, workspace_capacity,
            stream, stream_capacity, reconstruction, reconstruction_capacity,
            result, RD_SUPER, 0);
    }
    status = enc_ac8x8_i400_rd_transaction_workspace(
        input, width, height, stride, qindex, workspace, workspace_capacity,
        stream, stream_capacity, reconstruction, reconstruction_capacity,
        result, RD_FIXED, 1);
    if (status != ENC_OK || !result->squared_error) return status;
    status = enc_ac8x8_i400_rd_transaction_workspace(
        input, width, height, stride, qindex, workspace, workspace_capacity,
        stream, stream_capacity, reconstruction, reconstruction_capacity,
        result, RD_PARTITION, 0);
    if (status != ENC_OK) return status;
    if (!result->rd_partition_selected && !result->rd_broad_selected) {
        status = enc_ac8x8_i400_rd_transaction_workspace(
            input, width, height, stride, qindex, workspace, workspace_capacity,
            stream, stream_capacity, reconstruction, reconstruction_capacity,
            result, RD_PARTITION_ADST, 0);
        if (status != ENC_OK) return status;
        if (!result->rd_partition_selected && !result->adst_blocks && width >= 16U && height >= 16U) {
            status = enc_ac8x8_i400_rd_transaction_workspace(
                input, width, height, stride, qindex, workspace, workspace_capacity,
                stream, stream_capacity, reconstruction, reconstruction_capacity,
                result, RD_RECT, 0);
        }
    }
    if (status != ENC_OK || width < 16U || height < 16U || !result->squared_error) return status;
    status = enc_ac8x8_i400_rd_transaction_workspace(
        input, width, height, stride, qindex, workspace, workspace_capacity,
        stream, stream_capacity, reconstruction, reconstruction_capacity,
        result, RD_TREE, 0);
    if (status != ENC_OK) return status;
    if (!result->tree.selected && !result->rd_broad_selected &&
        !result->adst_blocks && !result->rd_partition_selected) {
        status = enc_ac8x8_i400_rd_transaction_workspace(
            input, width, height, stride, qindex, workspace, workspace_capacity,
            stream, stream_capacity, reconstruction, reconstruction_capacity,
            result, RD_ANGULAR, 0);
        if (status != ENC_OK) return status;
    }
    status = enc_ac8x8_i400_rd_transaction_workspace(
        input, width, height, stride, qindex, workspace, workspace_capacity,
        stream, stream_capacity, reconstruction, reconstruction_capacity,
        result, RD_EXTENDED, 0);
    if (status != ENC_OK) return status;
    status = enc_ac8x8_i400_rd_transaction_workspace(
        input, width, height, stride, qindex, workspace, workspace_capacity,
        stream, stream_capacity, reconstruction, reconstruction_capacity,
        result, RD_JOINT, 0);
    if (status != ENC_OK) return status;
    status = enc_ac8x8_i400_rd_transaction_workspace(
        input, width, height, stride, qindex, workspace, workspace_capacity,
        stream, stream_capacity, reconstruction, reconstruction_capacity,
        result, RD_TRANSFORMS, 0);
    if (status != ENC_OK) return status;
    if (!result->tree.tx_hybrid && !result->tree.tx_flip) {
        status = enc_ac8x8_i400_rd_transaction_workspace(
            input, width, height, stride, qindex, workspace, workspace_capacity,
            stream, stream_capacity, reconstruction, reconstruction_capacity,
            result, RD_LARGE_AC, 0);
        if (status != ENC_OK) return status;
    }
    status = enc_ac8x8_i400_rd_transaction_workspace(
        input, width, height, stride, qindex, workspace, workspace_capacity,
        stream, stream_capacity, reconstruction, reconstruction_capacity,
        result, RD_FLEX, 0);
    if (status != ENC_OK || !result->squared_error) return status;
    status = enc_ac8x8_i400_rd_transaction_workspace(
        input, width, height, stride, qindex, workspace, workspace_capacity,
        stream, stream_capacity, reconstruction, reconstruction_capacity,
        result, RD_TRELLIS, 0);
    if (status != ENC_OK || !result->squared_error || width < 32U || height < 32U) return status;
    if ((width <= 128U && height <= 128U) ||
        (result->tree.angular && !result->tree.tx_hybrid && !result->tree.tx_flip &&
         result->tree.large)) {
        status = enc_ac8x8_i400_rd_transaction_workspace(
            input, width, height, stride, qindex, workspace, workspace_capacity,
            stream, stream_capacity, reconstruction, reconstruction_capacity,
            result, RD_COMPETE, 0);
        if (status != ENC_OK || !result->squared_error) return status;
    }
    return enc_ac8x8_i400_rd_transaction_workspace(
        input, width, height, stride, qindex, workspace, workspace_capacity,
        stream, stream_capacity, reconstruction, reconstruction_capacity,
        result, RD_SUPER, 0);
}

static EncStatus enc_ac8x8_i400_partition_rd_workspace(
    const uint8_t *input, size_t width, size_t height, size_t stride,
    unsigned int qindex, void *workspace, size_t workspace_capacity,
    void *stream, size_t stream_capacity, uint8_t *reconstruction,
    size_t reconstruction_capacity, EncAc8x8Result *result) {
    EncStatus status = enc_ac8x8_i400_rd_workspace(
        input, width, height, stride, qindex, workspace, workspace_capacity,
        stream, stream_capacity, reconstruction, reconstruction_capacity, result);
    if (status != ENC_OK || width > 64U || height > 64U) return status;
    return enc_ac8x8_i400_rd_transaction_workspace(
        input, width, height, stride, qindex, workspace, workspace_capacity,
        stream, stream_capacity, reconstruction, reconstruction_capacity,
        result, RD_PARTITION, 0);
}

    static void clear_yuv_result(EncAc8x8YuvResult *result) {
        size_t plane;
        size_t index;
        if (result == 0) return;
        result->rd_broad_selected = 0;
        result->deblock_mask = 0U;
        result->stream_size = 0U;
        result->baseline_stream_size = 0U;
        result->candidate_stream_size = 0U;
        result->workspace_size = 0U;
        result->searched_blocks = 0U;
        result->ac_blocks = 0U;
        result->candidate_trials = 0U;
        for (index = 0U; index < 7U; ++index) {
            result->rd_mode_counts[index] = 0U;
        }
        for (index = 0U; index < 3U; ++index) {
            result->rd_residual_counts[index] = 0U;
        }
        for (index = 0U; index < 2U; ++index) {
            result->rd_partition_counts[index] = 0U;
            result->rd_transform_counts[index] = 0U;
        }
        result->rd_qdelta_trials = 0U;
        result->rd_horizontal_splits = 0U;
        result->rd_vertical_splits = 0U;
        result->tree = (EncTreeStats){0};
        result->cfl_blocks = 0U;
        result->qindex = 0U;
        result->format = ENC_M3_PIXEL_I400;
        result->u_qdelta = 0;
        result->v_qdelta = 0;
        result->rd_qdelta_y_preserved = 0;
        result->luma_mode = 0U;
        result->chroma_mode = 0U;
        result->admitted = 0;
        for (plane = 0U; plane < 3U; ++plane) {
            result->plane_size[plane] = 0U;
            result->transform_count[plane] = 0U;
            result->squared_error[plane] = 0U;
            result->baseline_squared_error[plane] = 0U;
            result->candidate_squared_error[plane] = 0U;
        }
    }

    EncStatus enc_ac8x8_query_yuv8_workspace(
        EncM3PixelFormat format, size_t width, size_t height,
        EncAc8x8YuvWorkspaceLayout *layout) {
        EncAc8x8YuvWorkspaceLayout candidate = {0};
        EncM3ChromaWorkspaceLayout m3;
        EncAc8x8WorkspaceLayout i400;
        size_t offset = 0U;
        size_t plane;
        size_t bytes;
        if (layout == 0 || width == 0U || height == 0U ||
            (format != ENC_M3_PIXEL_I400 && format != ENC_M3_PIXEL_I420 &&
             format != ENC_M3_PIXEL_I444)) {
            return ENC_INVALID_ARGUMENT;
        }
        if (width > ENC_M3_PRODUCTION_MAX_DIMENSION ||
            height > ENC_M3_PRODUCTION_MAX_DIMENSION) {
            return ENC_UNSUPPORTED;
        }
        candidate.alignment = ENC_M3_WORKSPACE_ALIGNMENT;
        if (format == ENC_M3_PIXEL_I400) {
            EncM3WorkspaceLayout legacy;
            EncStatus status = enc_ac8x8_query_workspace(width, height, &i400);
            if (status != ENC_OK) return status;
            status = enc_m3_query_workspace(width, height, &legacy);
            if (status != ENC_OK) return status;
            candidate.size = i400.size;
            candidate.stream_capacity = i400.stream_capacity;
            candidate.plane_width[0U] = width;
            candidate.plane_height[0U] = height;
            candidate.plane_size[0U] = i400.pixel_count;
            candidate.coded_plane_width[0U] = (width + 7U) & ~(size_t)7U;
            candidate.coded_plane_height[0U] = (height + 7U) & ~(size_t)7U;
            candidate.coded_plane_size[0U] =
                candidate.coded_plane_width[0U] *
                candidate.coded_plane_height[0U];
            candidate.transform_count[0U] = i400.block_count;
            candidate.entropy_state_offset = 0U;
            candidate.entropy_state_size = legacy.size;
            candidate.baseline_reconstruction_offset = legacy.size;
            if (!enc_size_add(
                    legacy.size, legacy.pixel_count, &offset)) {
                return ENC_OVERFLOW;
            }
            candidate.coded_reconstruction_offset = offset;
            if (!enc_size_add(
                    offset, legacy.padded_pixel_count, &offset)) {
                return ENC_OVERFLOW;
            }
            if ((offset & 1U) != 0U &&
                !enc_size_add(offset, 1U, &offset)) {
                return ENC_OVERFLOW;
            }
            candidate.luma_coefficients_offset = offset;
            if (!enc_size_multiply(
                    legacy.block_count, 64U * sizeof(int16_t), &bytes) ||
                !enc_size_add(offset, bytes, &offset)) {
                return ENC_OVERFLOW;
            }
                    candidate.luma_modes_offset = offset;
                    if (!enc_size_add(offset, legacy.block_count, &offset)) {
                        return ENC_OVERFLOW;
                    }
                    candidate.luma_shapes_offset = offset;
                    if (!enc_size_add(offset, legacy.block_count, &offset)) {
                        return ENC_OVERFLOW;
                    }
                    if ((offset & 1U) != 0U &&
                        !enc_size_add(offset, 1U, &offset)) {
                        return ENC_OVERFLOW;
                    }
                    candidate.chroma_dc_levels_offset = offset;
            candidate.chroma_coefficients_offset = offset;
            candidate.stream_staging_offset = offset;
            candidate.stream_staging_count = 4U;
            *layout = candidate;
            return ENC_OK;
        }
        {
            EncStatus status =
                enc_m3_query_chroma_workspace(format, width, height, &m3);
            if (status != ENC_OK) return status;
        }
        candidate.stream_capacity = m3.stream_capacity;
        for (plane = 0U; plane < 3U; ++plane) {
            candidate.plane_width[plane] = m3.plane_width[plane];
            candidate.plane_height[plane] = m3.plane_height[plane];
            candidate.plane_size[plane] = m3.plane_size[plane];
            candidate.coded_plane_width[plane] = m3.coded_plane_width[plane];
            candidate.coded_plane_height[plane] = m3.coded_plane_height[plane];
            candidate.coded_plane_size[plane] = m3.coded_plane_size[plane];
            candidate.transform_count[plane] = m3.transform_count[plane];
            if (!enc_size_add(offset, m3.coded_plane_size[plane], &offset)) {
                return ENC_OVERFLOW;
            }
        }
        candidate.coded_reconstruction_offset = 0U;
        candidate.baseline_reconstruction_offset = offset;
        if (!enc_size_add(offset, m3.reconstruction_size, &offset)) {
            return ENC_OVERFLOW;
        }
        if ((offset & 1U) != 0U && !enc_size_add(offset, 1U, &offset)) {
            return ENC_OVERFLOW;
        }
        candidate.luma_coefficients_offset = offset;
        if (!enc_size_multiply(
                m3.transform_count[0U], 64U * sizeof(int16_t), &bytes) ||
            !enc_size_add(offset, bytes, &offset)) {
            return ENC_OVERFLOW;
        }
        candidate.luma_modes_offset = offset;
        if (!enc_size_add(offset, m3.transform_count[0U], &offset)) {
            return ENC_OVERFLOW;
        }
        candidate.luma_shapes_offset = offset;
        if (!enc_size_add(offset, m3.transform_count[0U], &offset)) {
            return ENC_OVERFLOW;
        }
        if ((offset & 1U) != 0U && !enc_size_add(offset, 1U, &offset)) {
            return ENC_OVERFLOW;
        }
        candidate.chroma_dc_levels_offset = offset;
        if (!enc_size_add(
                m3.transform_count[1U], m3.transform_count[2U], &bytes) ||
            !enc_size_multiply(bytes, sizeof(int16_t), &bytes) ||
            !enc_size_add(offset, bytes, &offset)) {
            return ENC_OVERFLOW;
        }
        candidate.chroma_coefficients_offset = offset;
        if (!enc_size_add(
                m3.coded_plane_size[1U], m3.coded_plane_size[2U], &bytes) ||
            !enc_size_multiply(bytes, sizeof(int16_t), &bytes) ||
            !enc_size_add(offset, bytes, &offset)) {
            return ENC_OVERFLOW;
        }
        candidate.entropy_state_offset = offset;
        candidate.entropy_state_size = m3.size;
        if (!enc_size_add(offset, m3.size, &offset)) return ENC_OVERFLOW;
        candidate.stream_staging_offset = offset;
        candidate.stream_staging_count = 4U;
        if (!enc_size_multiply(m3.stream_capacity, 4U, &bytes) ||
            !enc_size_add(offset, bytes, &offset)) {
            return ENC_OVERFLOW;
        }
        candidate.size = offset;
        *layout = candidate;
        return ENC_OK;
    }

    static uint8_t staged_sample(
        const uint8_t *plane, size_t width, size_t height,
        size_t x, size_t y) {
        if (x >= width) x = width - 1U;
        if (y >= height) y = height - 1U;
        return plane[y * width + x];
    }

    static int16_t chroma_level_from_value(
        uint8_t prediction, uint8_t value, uint32_t q,
        size_t width, size_t height) {
        unsigned int max_level =
            (unsigned int)((UINT32_C(32768) * 8U + q - 1U) / q + 1U);
        int low = -(int)max_level;
        int high = (int)max_level;
        while (low < high) {
            int middle = low + (high - low) / 2;
            if (enc_m3_dc_value(middle, prediction, q, width, height) < value) {
                low = middle + 1;
            } else {
                high = middle;
            }
        }
        return (int16_t)low;
    }

    static uint8_t chroma_prediction(
        const uint8_t *coded, size_t coded_width,
        size_t x, size_t y, size_t width, size_t height) {
        uint32_t sum = 0U;
        size_t count = 0U;
        size_t edge;
        if (y != 0U) {
            for (edge = 0U; edge < width; ++edge) {
                sum += coded[(y - 1U) * coded_width + x + edge];
            }
            count += width;
        }
        if (x != 0U) {
            for (edge = 0U; edge < height; ++edge) {
                sum += coded[(y + edge) * coded_width + x - 1U];
            }
            count += height;
        }
        return enc_m3_dc_average(sum, count);
    }

    static void chroma_source_block(
        const uint8_t *input, size_t plane_width, size_t plane_height,
        size_t stride, size_t x, size_t y,
        size_t width, size_t height, uint8_t samples[256U]) {
        size_t py;
        size_t px;
        for (py = 0U; py < height; ++py) {
            size_t sy = y + py < plane_height ? y + py : plane_height - 1U;
            for (px = 0U; px < width; ++px) {
                size_t sx = x + px < plane_width ? x + px : plane_width - 1U;
                samples[py * width + px] = input[sy * stride + sx];
            }
        }
    }

    static uint64_t reconstruct_rect(
        const uint8_t samples[256U], const int16_t levels[256U],
        size_t width, size_t height, const uint8_t *prediction, unsigned int tx,
        uint32_t q, uint8_t output[256U], uint64_t limit) {
        int rows[256U] = {0};
        size_t active_rows = 0U;
        uint64_t error = 0U;
        unsigned int row_shift =
            width == 16U && height == 16U ? 6U : 7U;
        unsigned int column_shift =
            width == 16U && height == 16U ? 13U :
            width >= 8U && height >= 8U ? 11U : 10U;
        size_t count = width * height;
        size_t index;
        size_t y;
        size_t x;
        for (index = 0U; index < count; ++index) {
            int level = levels[index];
            if (level == 0) continue;
            unsigned int magnitude =
                level < 0 ? (unsigned int)(-level) : (unsigned int)level;
            int value = (int)((magnitude * q + 4U) >> 3U);
            if (level < 0) value = -value;
            value = clip_int(-32768, 32767, value);
            if (width != height) value = round_shift(value * 2896, 12U);
            y = index / width;
            active_rows = y + 1U;
            const int16_t *basis = chroma_basis(width, index % width, tx & 2U);
            for (x = 0U; x < width; ++x) {
                rows[y * width + x] += basis[x] * value;
            }
        }
        for (y = 0U; y < active_rows; ++y) {
            for (x = 0U; x < width; ++x) {
                rows[y * width + x] =
                    clip_int(-32768, 32767, round_shift(rows[y * width + x], row_shift));
            }
        }
        for (y = 0U; y < height; ++y) {
            int sums[16] = {0};
            for (index = 0U; index < active_rows; ++index) {
                int scale = chroma_basis(height, index, tx & 1U)[y];
                for (x = 0U; x < width; ++x) sums[x] += scale * rows[index * width + x];
            }
            for (x = 0U; x < width; ++x) {
                int value;
                int difference;
                value = clip_int(
                    0, 255, (int)prediction[y * width + x] +
                    clip_int(-256, 255, round_shift(sums[x], column_shift)));
                output[y * width + x] = (uint8_t)value;
                difference = (int)samples[y * width + x] - value;
                error += (uint64_t)(difference * difference);
            }
            if (error >= limit) break;
        }
        return error;
    }

    static uint64_t search_rect_block(
        const uint8_t samples[256U], size_t width, size_t height,
        const uint8_t *prediction, unsigned int tx, uint32_t q, int16_t dc_level, size_t positions,
        int16_t best[256U], uint8_t reconstructed[256U],
        size_t *trials) {
        uint8_t trial_reconstruction[256U];
        size_t count = width * height;
        size_t position_count = positions ? positions : 8U;
        uint64_t best_sse;
        size_t y;
        size_t x;
        size_t index;
        /* 16x16: two 2^16 basis norms and inverse shifts 6+13 give
         * a forward shift of 13. Keep the historical UV seed unchanged. */
        unsigned int shift = positions && width == 16U && height == 16U ? 5U : 6U;
        size_t scale = count;
        while (scale > 1U) {
            ++shift;
            scale >>= 1U;
        }
        for (index = 0U; index < count; ++index) best[index] = 0;
        best[0U] = dc_level;
        best_sse = reconstruct_rect(
            samples, best, width, height, prediction, tx, q, reconstructed, UINT64_MAX);
        for (index = 0U; index < position_count; ++index) {
            size_t position = chroma_scan_position(width, height, index);
            int sum = 0;
            int ideal;
            int choices[6U];
            int16_t local[256U];
            uint64_t local_sse = best_sse;
            size_t choice;
            size_t copy;
            const int16_t *horizontal = chroma_basis(width, position % width, tx & 2U);
            const int16_t *vertical = chroma_basis(height, position / width, tx & 1U);
            for (y = 0U; y < height; ++y) {
                int row = 0;
                for (x = 0U; x < width; ++x) {
                    row += ((int)samples[y * width + x] - prediction[y * width + x]) *
                           horizontal[x];
                }
                sum += row * vertical[y];
            }
            ideal = round_shift(sum, shift);
            if (width != height) ideal = round_shift(ideal * 5793, 12U);
            ideal = ideal * 8 / (int)q;
            ideal = clip_int(
                -(int)ENC_AC8X8_LEVEL_LIMIT,
                (int)ENC_AC8X8_LEVEL_LIMIT, ideal);
            choices[0U] = 0;
            choices[1U] = ideal - 2;
            choices[2U] = ideal - 1;
            choices[3U] = ideal;
            choices[4U] = ideal + 1;
            choices[5U] = ideal + 2;
            for (copy = 0U; copy < count; ++copy) local[copy] = best[copy];
            for (choice = 0U; choice < 6U; ++choice) {
                uint64_t sse;
                int value = clip_int(
                    -(int)ENC_AC8X8_LEVEL_LIMIT,
                    (int)ENC_AC8X8_LEVEL_LIMIT, choices[choice]);
                ++*trials;
                if (value == best[position] ||
                    (choice > 1U && value == choices[choice - 1U])) continue;
                choices[choice] = value;
                local[position] = (int16_t)value;
                sse = reconstruct_rect(
                    samples, local, width, height,
                    prediction, tx, q, trial_reconstruction, local_sse);
                if (sse < local_sse) {
                    best[position] = (int16_t)value;
                    for (copy = 0U; copy < count; ++copy) {
                        reconstructed[copy] = trial_reconstruction[copy];
                    }
                    local_sse = sse;
                }
            }
            best_sse = local_sse;
        }
        return best_sse;
    }

    typedef struct {
        const EncM3ChromaWorkspaceLayout *layout;
        EncM3PixelFormat format;
        const EncM3Image8 *input;
        const uint8_t *reconstruction[3U];
        uint8_t *coded[3U];
        int16_t *levels[3U];
        int16_t *coefficients[3U];
        size_t index[3U];
        size_t coefficient_offset[3U];
        uint64_t error[3U];
        size_t ac_blocks;
        size_t trials;
        uint32_t q[3U];
        EncUvMode *uv;
        const uint8_t *luma_grid;
        EncTreeStats *stats;
        uint8_t *splits;
        size_t split_count;
        int split_child;
        size_t cfl_count;
        size_t extra_uv[3];
        uint64_t uv_threshold[3];
    } EncAc8x8ChromaLevels;

    static int chroma_complete(const EncAc8x8ChromaLevels *state) {
        for (size_t plane = 1; plane < 3; ++plane) {
            if (state->index[plane] != state->layout->transform_count[plane] + state->split_count ||
                state->coefficient_offset[plane] != state->layout->coded_plane_size[plane])
                return 0;
        }
        return 1;
    }

    static int cfl_luma(const uint8_t *y, size_t stride, size_t scale) {
        return scale == 1U ? 8 * y[0] :
            2 * (y[0] + y[1] + y[stride] + y[stride + 1U]);
    }

    static int cfl_sample(int dc, int ac, int alpha) {
        int product = ac * alpha;
        int residual = product < 0 ? -((-product + 32) / 64) : (product + 32) / 64;
        return clip_int(0, 255, dc + residual);
    }

    static unsigned int uv_transform(uint8_t token) {
        /* Mode_To_Txfm for square UV: bit 0 vertical ADST, bit 1 horizontal. */
        static const uint8_t transforms[8] = {0, 1, 1, 1, 3, 2, 2, 2};
        if (token == 8U) return 3U;
        if (token < ENC_DIRECTIONAL_FIRST_TOKEN) return 0U;
        return transforms[(token - ENC_DIRECTIONAL_FIRST_TOKEN) / 7U];
    }

    static void select_uv_mode(EncAc8x8ChromaLevels *state,
        size_t x, size_t y, size_t n, EncUvMode *mode,
        uint8_t prediction[2][256], uint64_t best_cost) {
        static const uint8_t modes[] = {26, 54, 8, 12, 19, 33, 40, 47, 61};
        size_t cols = state->input->width / 16U;
        size_t stride = state->layout->coded_plane_width[1];
        size_t pos = y / n * cols + x / n;
        uint8_t luma = state->luma_grid[y / n * 2U * (2U * cols) + x / n * 2U];
        size_t top_count = n, left_count = n;
        if (x + n < stride && state->uv[pos - cols + 1].token != 255U) top_count += n;
        if (y + n < state->layout->coded_plane_height[1] &&
            state->uv[pos + cols - 1].token != 255U) left_count += n;
        uint8_t left[2][32];
        const uint8_t *top[2];
        for (size_t p = 0; p < 2; ++p) {
            const uint8_t *coded = state->coded[p + 1];
            top[p] = coded + (y - 1) * stride + x;
            for (size_t i = 0; i < left_count; ++i) {
                left[p][i] = coded[(y + i) * stride + x - 1];
            }
        }
        for (size_t m = 0; m < sizeof(modes); ++m) {
            uint8_t token = modes[m];
            /* UV inherits the co-located luma delta only for the same base. */
            if (token >= ENC_DIRECTIONAL_FIRST_TOKEN &&
                luma >= token - 3U && luma <= token + 3U) token = luma;
            /* The two validators disagree on outward 16x16 UV corners. */
            if (n == 16U && token != 8U && (token < 26U || token > 54U)) continue;
            uint8_t trial[2][256];
            uint64_t error = 0;
            for (size_t p = 0; p < 2; ++p) {
                const EncM3Plane8 *source = &state->input->planes[p + 1];
                if (token >= ENC_DIRECTIONAL_FIRST_TOKEN) {
                    (void)enc_directional_predict_context(token, 1U, top[p], top_count,
                        left[p], left_count, top[p][-1], n, n, 0, trial[p]);
                } else {
                    enc_m3_intra_prediction(token, 1U, top[p], top_count, left[p],
                        left_count, top[p][-1], n, n, trial[p]);
                }
                for (size_t j = 0; j < n; ++j) {
                    const uint8_t *row = source->data + (y + j) * source->stride + x;
                    for (size_t i = 0; i < n; ++i) {
                        int d = row[i] - trial[p][j * n + i];
                        error += (uint64_t)(d * d);
                    }
                }
            }
            uint64_t cost = rd_cost(error, 4U, state->q[0]);
            if (cost >= best_cost) continue;
            best_cost = cost;
            mode->token = token;
            mode->alpha[0] = mode->alpha[1] = 0;
            for (size_t p = 0; p < 2; ++p) {
                for (size_t i = 0; i < n * n; ++i) prediction[p][i] = trial[p][i];
            }
        }
        if (mode->token >= ENC_DIRECTIONAL_FIRST_TOKEN) ++state->stats->uv_directional;
        else if (mode->token == 8U) ++state->stats->uv_paeth;
    }

    /* AV2 7.13.5, filter index zero. Use reconstructed, unfiltered Y and
     * reference edges, not the source image or a whole-block average. */
    static void select_uv_prediction(
        EncAc8x8ChromaLevels *state, size_t x, size_t y, size_t n,
        EncUvMode *mode, uint8_t prediction[2U][256U]) {
        size_t scale = state->format == ENC_M3_PIXEL_I420 ? 2U : 1U;
        size_t stride = state->layout->coded_plane_width[0];
        size_t uv_stride = state->layout->coded_plane_width[1];
        const uint8_t *luma = state->coded[0] + scale * (y * stride + x);
        int ac[256U];
        int sum = 0;
        int avg;
        size_t i, p;
        uint64_t dc_cost = 0U, cfl_cost = 0U;
        int dc[2U];
        mode->token = 0;
        for (i = 0U; i < n; ++i) {
            if (x) sum += cfl_luma(luma + i * scale * stride - scale, stride, scale);
            if (y) {
                const uint8_t *above = luma + i * scale - stride;
                if (scale == 2U && y * scale % 64U == 0U) {
                    sum += 4 * (above[0] + above[1]);
                } else {
                    sum += cfl_luma(above - (scale - 1U) * stride, stride, scale);
                }
            }
        }
        avg = x && y ? (sum + (int)n) / (int)(2U * n) :
            x || y ? (sum + (int)n / 2) / (int)n : 1024;
        for (i = 0U; i < n * n; ++i) {
            ac[i] = cfl_luma(luma + scale * ((i / n) * stride + i % n),
                             stride, scale) - avg;
        }
        for (p = 0U; p < 2U; ++p) {
            const EncM3Plane8 *source = &state->input->planes[p + 1U];
            const uint8_t *coded = state->coded[p + 1U];
            uint64_t alpha_error = UINT64_MAX;
            int a;
            dc[p] = chroma_prediction(coded, uv_stride, x, y, n, n);
            for (a = 0; a <= 16; ++a) {
                int alpha = (a & 1) ? -(a + 1) / 2 : a / 2;
                uint64_t error = 0U;
                for (i = 0U; i < n * n; ++i) {
                    size_t sx = x + i % n;
                    size_t sy = y + i / n;
                    int sample = source->data[sy * source->stride + sx];
                    int d = sample - cfl_sample(dc[p], ac[i], alpha);
                    error += (uint64_t)(d * d);
                }
                if (!a) dc_cost += error;
                if (error < alpha_error) {
                    alpha_error = error;
                    mode->alpha[p] = (int8_t)alpha;
                }
            }
            cfl_cost += alpha_error;
        }
        /* Shortlist by prediction SSE; exact complete tile bytes decide admission. */
        uint64_t best_cost = rd_cost(dc_cost, 0U, state->q[0]);
        if (rd_cost(cfl_cost, 8U, state->q[0]) >= best_cost) {
            mode->alpha[0] = mode->alpha[1] = 0;
        } else {
            best_cost = rd_cost(cfl_cost, 8U, state->q[0]);
        }
        for (p = 0U; p < 2U; ++p) {
            for (i = 0U; i < n * n; ++i) {
                prediction[p][i] = (uint8_t)cfl_sample(dc[p], ac[i], mode->alpha[p]);
            }
        }
        if (state->luma_grid && x && y) {
            select_uv_mode(state, x, y, n, mode, prediction, best_cost);
        }
        if (mode->alpha[0] || mode->alpha[1]) ++state->cfl_count;
    }

    /* Preserve the 16x16 AC search's original DC proposal, not its old
     * reconstruction. The proposal rounded (d + 65) / 128 down rather
     * than (d + 64) / 128. Only the level at that boundary can differ.
     * Every proposed level is scored with the actual inverse transform. */
    static int16_t chroma_dc16_seed(int16_t level, uint32_t base_q) {
        if (!level) return 0;
        int edge = dequant8(level > 0 ? level - 1 : level, base_q);
        return (int16_t)(level - (round_shift(edge + 1, 7U) != round_shift(edge, 7U)));
    }

    static void derive_chroma_transform(
        EncAc8x8ChromaLevels *state, size_t plane,
        size_t x, size_t y, size_t width, size_t height, const uint8_t *predictor) {
        const uint8_t *reconstruction = state->reconstruction[plane];
        uint8_t *coded = state->coded[plane];
        size_t plane_width = state->layout->plane_width[plane];
        size_t plane_height = state->layout->plane_height[plane];
        size_t coded_width = state->layout->coded_plane_width[plane];
        uint8_t prediction;
        size_t level_index = state->index[plane]++;
        prediction = chroma_prediction(
            coded, coded_width, x, y, width, height);
        if (state->coefficients[plane] != 0) {
            uint8_t constant[256U];
            uint8_t samples[256U] = {0};
            uint8_t decoded[256U] = {0};
            int16_t *coefficients =
                state->coefficients[plane] +
                state->coefficient_offset[plane];
            size_t count = width * height;
            size_t py;
            size_t px;
            size_t index;
            int has_ac = 0;
            chroma_source_block(
                state->input->planes[plane].data,
                plane_width, plane_height,
                state->input->planes[plane].stride,
                x, y, width, height, samples);
            if (!predictor) {
                enc_memory_fill(constant, prediction, count);
                predictor = constant;
            }
            unsigned int tx = state->uv ? uv_transform(state->uv[
                y / height * (state->input->width / 16U) + x / width].token) : 0U;
            int16_t dc = state->split_child ? 0 : state->levels[plane][level_index - state->split_count];
            if (width == 16U && height == 16U) dc = chroma_dc16_seed(dc, state->q[0]);
            uint64_t error = search_rect_block(
                samples, width, height, predictor, tx, state->q[plane],
                dc, 0, coefficients, decoded, &state->trials);
            if (state->extra_uv[plane] && error > state->uv_threshold[plane]) {
                int16_t wider[256];
                uint8_t pixels[256];
                uint64_t refined = search_rect_block(samples, width, height, predictor,
                    tx, state->q[plane], dc, 16U, wider, pixels, &state->trials);
                if (refined < error) {
                    --state->extra_uv[plane];
                    ++state->stats->trellis_uv;
                    for (size_t i = 0; i < count; ++i) {
                        coefficients[i] = wider[i];
                        decoded[i] = pixels[i];
                    }
                }
            }
            for (index = 1U; index < count; ++index) {
                if (coefficients[index] != 0) {
                    has_ac = 1;
                    break;
                }
            }
            state->ac_blocks += (size_t)has_ac;
            state->coefficient_offset[plane] += count;
            for (py = 0U; py < height; ++py) {
                for (px = 0U; px < width; ++px) {
                    size_t sx = x + px;
                    size_t sy = y + py;
                    uint8_t value = decoded[py * width + px];
                    coded[sy * coded_width + sx] = value;
                    if (sx < plane_width && sy < plane_height) {
                        int difference =
                            (int)state->input->planes[plane].data[
                                sy * state->input->planes[plane].stride + sx] -
                            (int)value;
                        state->error[plane] +=
                            (uint64_t)(difference * difference);
                    }
                }
            }
            return;
        }
        {
            uint8_t value =
                staged_sample(reconstruction, plane_width, plane_height, x, y);
            size_t py;
            size_t px;
            state->levels[plane][level_index] =
                chroma_level_from_value(
                    prediction, value, state->q[plane], width, height);
            for (py = 0U; py < height; ++py) {
                for (px = 0U; px < width; ++px) {
                    coded[(y + py) * coded_width + x + px] = value;
                }
            }
        }
    }

    static void derive_chroma_partition(
        EncAc8x8ChromaLevels *state, size_t row, size_t column,
        size_t width, size_t height) {
        size_t rows =
            ((state->layout->plane_height[0U] + 7U) / 8U) * 2U;
        size_t columns =
            ((state->layout->plane_width[0U] + 7U) / 8U) * 2U;
        int axis;
        int split_parent = 0;
        if (row >= rows || column >= columns) return;
        axis = forced_axis(rows, columns, row, column, width, height);
        if (state->splits && width == 4U && height == 4U &&
            (column + width) * 4U <= state->input->width &&
            (row + height) * 4U <= state->input->height) {
            size_t n = state->format == ENC_M3_PIXEL_I420 ? 8U : 16U;
            size_t pos = row / 4U * ((state->input->width + 15U) / 16U) + column / 4U;
            uint32_t hor = 0U, ver = 0U;
            for (size_t plane = 1U; plane < 3U; ++plane) {
                const EncM3Plane8 *uv = &state->input->planes[plane];
                const uint8_t *start = uv->data + (row / 4U * uv->stride + column / 4U) * n;
                hor += seam_energy(start, uv->stride, n, n / 2U, 0);
                ver += seam_energy(start, uv->stride, n, n / 2U, 1);
            }
            uint64_t step = state->q[0] / 64U;
            uint64_t floor = step * step * n * 2U;
            if (hor > floor + 4U * ver) axis = ENC_PRED_HORIZONTAL;
            if (ver > floor + 4U * hor) axis = ENC_PRED_VERTICAL;
            state->splits[pos] = (uint8_t)axis;
            split_parent = axis != 0;
            state->split_child = split_parent;
        }
        if (axis == 0 && width <= 4U && height <= 4U) {
            size_t subsampling =
                state->format == ENC_M3_PIXEL_I420 ? 1U : 0U;
            size_t tx_width = width * 4U >> subsampling;
            size_t tx_height = height * 4U >> subsampling;
            size_t x = column * 4U >> subsampling;
            size_t y = row * 4U >> subsampling;
            uint8_t prediction[2U][256U];
            if (state->uv) {
                size_t position = row / 4U * (state->input->width / 16U) + column / 4U;
                select_uv_prediction(state, x, y, tx_width, &state->uv[position], prediction);
            }
            derive_chroma_transform(state, 1U, x, y, tx_width, tx_height,
                                    state->uv ? prediction[0] : 0);
            derive_chroma_transform(state, 2U, x, y, tx_width, tx_height,
                                    state->uv ? prediction[1] : 0);
            return;
        }
        if (axis == 0) axis = height >= width ? 1 : 2;
        if (axis == 1) {
            derive_chroma_partition(state, row, column, width, height / 2U);
            derive_chroma_partition(
                state, row + height / 2U, column, width, height / 2U);
        } else {
            derive_chroma_partition(state, row, column, width / 2U, height);
            derive_chroma_partition(
                state, row, column + width / 2U, width / 2U, height);
        }
        if (split_parent) {
            state->split_child = 0;
            ++state->split_count;
        }
    }

    static EncStatus plane_span(
        size_t width, size_t height, size_t stride, size_t *span) {
        size_t last;
        if (width == 0U || height == 0U || stride < width ||
            !enc_size_multiply(height - 1U, stride, &last) ||
            !enc_size_add(last, width, span)) {
            return ENC_INVALID_ARGUMENT;
        }
        return ENC_OK;
    }

    /* The DC stream, DC planes and UV seeds occupy dedicated workspace
     * regions for the duration of one image, independent of trial deltas. */
    typedef struct {
        EncM3ChromaResult dc;
        uint64_t y_error;
        size_t y_ac;
        size_t joint_tile_size;
    } EncColorBaseline;

    static EncStatus enc_ac8x8_yuv8_q_workspace_inner(
        const EncM3Image8 *input, unsigned int qindex,
        EncAc8x8CoefficientSearch search,
        void *workspace, size_t workspace_capacity,
        void *stream, size_t stream_capacity,
        EncM3MutableImage8 *reconstruction,
        EncAc8x8YuvResult *result,
        int qdelta_enabled, int u_qdelta, int v_qdelta,
        int replay_luma, EncColorBaseline *frozen,
        const EncAc8x8YuvResult *incumbent) {
        EncAc8x8YuvWorkspaceLayout layout;
        EncM3ChromaWorkspaceLayout m3_layout;
        EncM3ChromaResult baseline;
        EncAc8x8ChromaLevels chroma_search = {0};
        uint8_t *base = (uint8_t *)workspace;
        uint8_t *coded[3U];
        uint8_t *baseline_planes[3U];
        uint8_t *baseline_stream;
        uint8_t *tile;
        uint8_t *payload;
        uint8_t *candidate_stream;
        int16_t *y_levels;
        uint8_t *y_modes;
        uint8_t *y_shapes;
        int16_t *u_levels;
        int16_t *v_levels;
        int16_t *u_coefficients;
        int16_t *v_coefficients;
        EncM3MutableImage8 staged_reconstruction;
        EncByteWriter payload_writer;
        EncByteWriter stream_writer;
        uint8_t sequence[16U];
        uint8_t frame_header[16U];
        size_t sequence_size;
        size_t frame_header_size;
        size_t tile_size;
        size_t input_span[3U];
        size_t output_span[3U];
        size_t plane;
        size_t offset;
        size_t block;
        uint64_t candidate_error = 0U;
        uint64_t chroma_error[2U] = {0U, 0U};
        size_t ac_blocks = 0U;
        int exact_chroma_levels = 0;
        uint8_t rd_cells[32U];
        size_t rd_superblock_x = SIZE_MAX;
        size_t rd_superblock_y = SIZE_MAX;
        size_t rd_next_block = 0U;
        size_t rd_leaf_index = 0U;
        size_t rd_leaf_count = 0U;
        EncStatus status;
        int trellis = replay_luma == LUMA_TRELLIS;
        int upper = replay_luma == LUMA_SUPER;
        int compete32 = replay_luma == LUMA_COMPETE || upper;
        int joint = replay_luma == LUMA_JOINT || trellis;
        int joint_uv = joint && input && !(input->width % 16U || input->height % 16U);
        int tree_pass = replay_luma == LUMA_TREE || joint || compete32;
        if (tree_pass && !trellis) replay_luma = LUMA_SELECT;
        if (result == 0) return ENC_INVALID_ARGUMENT;
        if (input == 0 || reconstruction == 0 ||
            overlap(result, sizeof(*result), input, sizeof(*input)) ||
            overlap(result, sizeof(*result), reconstruction,
                    sizeof(*reconstruction))) {
            return ENC_INVALID_ARGUMENT;
        }
        if (overlap(result, sizeof(*result), workspace, workspace_capacity) ||
            overlap(result, sizeof(*result), stream, stream_capacity)) {
            return ENC_INVALID_ARGUMENT;
        }
        if (overlap(input, sizeof(*input), reconstruction,
                    sizeof(*reconstruction)) ||
            overlap(input, sizeof(*input), workspace, workspace_capacity) ||
            overlap(input, sizeof(*input), stream, stream_capacity) ||
            overlap(reconstruction, sizeof(*reconstruction),
                    workspace, workspace_capacity) ||
            overlap(reconstruction, sizeof(*reconstruction),
                    stream, stream_capacity)) {
            return ENC_INVALID_ARGUMENT;
        }
        for (plane = 0U; plane < 3U; ++plane) {
            if (overlap(result, sizeof(*result),
                        input->planes[plane].data,
                        input->planes[plane].capacity) ||
                overlap(result, sizeof(*result),
                        reconstruction->planes[plane].data,
                        reconstruction->planes[plane].capacity)) {
                return ENC_INVALID_ARGUMENT;
            }
            if (overlap(input, sizeof(*input),
                        input->planes[plane].data,
                        input->planes[plane].capacity) ||
                overlap(input, sizeof(*input),
                        reconstruction->planes[plane].data,
                        reconstruction->planes[plane].capacity) ||
                overlap(reconstruction, sizeof(*reconstruction),
                        input->planes[plane].data,
                        input->planes[plane].capacity) ||
                overlap(reconstruction, sizeof(*reconstruction),
                        reconstruction->planes[plane].data,
                        reconstruction->planes[plane].capacity)) {
                return ENC_INVALID_ARGUMENT;
            }
        }
        clear_yuv_result(result);
        if (input->format == ENC_M3_PIXEL_I400) {
            EncAc8x8Result mono;
            EncAc8x8YuvWorkspaceLayout mono_layout;
            status = enc_ac8x8_query_yuv8_workspace(
                ENC_M3_PIXEL_I400, input->width, input->height, &mono_layout);
            if (status != ENC_OK) return status;
            status = enc_ac8x8_i400_q_workspace(
                input->planes[0U].data, input->width, input->height,
                input->planes[0U].stride, qindex,
                search == ENC_AC8X8_COEFFICIENT_SEARCH_RD
                    ? ENC_AC8X8_SEARCH_RD
                    : search == ENC_AC8X8_COEFFICIENT_SEARCH_PARTITION_RD
                        ? ENC_AC8X8_SEARCH_PARTITION_RD
                    : (EncAc8x8Search)search,
                workspace, workspace_capacity, stream, stream_capacity,
                reconstruction->planes[0U].data,
                reconstruction->planes[0U].capacity, &mono);
            if (status != ENC_OK) return status;
            result->stream_size = mono.stream_size;
            result->baseline_stream_size = mono.baseline_stream_size;
            result->candidate_stream_size = mono.candidate_stream_size;
            result->workspace_size = mono.workspace_size;
            result->plane_size[0U] = mono.pixel_count;
            result->transform_count[0U] =
                mono_layout.transform_count[0U];
            result->squared_error[0U] = mono.squared_error;
            result->baseline_squared_error[0U] =
                mono.baseline_squared_error;
            result->candidate_squared_error[0U] =
                mono.candidate_squared_error;
            result->searched_blocks = mono.searched_blocks;
            result->ac_blocks = mono.ac_blocks;
            result->candidate_trials = mono.candidate_trials;
            for (plane = 0U; plane < 7U; ++plane) {
                result->rd_mode_counts[plane] = mono.rd_mode_counts[plane];
            }
            for (plane = 0U; plane < 3U; ++plane) {
                result->rd_residual_counts[plane] =
                    mono.rd_residual_counts[plane];
            }
            for (plane = 0U; plane < 2U; ++plane) {
                result->rd_partition_counts[plane] =
                    mono.rd_partition_counts[plane];
                result->rd_transform_counts[plane] =
                    mono.rd_transform_counts[plane];
            }
            result->qindex = mono.qindex;
            result->format = ENC_M3_PIXEL_I400;
            result->admitted = mono.admitted;
            result->rd_broad_selected = mono.rd_broad_selected;
            result->rd_horizontal_splits = mono.rd_horizontal_splits;
            result->rd_vertical_splits = mono.rd_vertical_splits;
            result->tree = mono.tree;
            result->deblock_mask = mono.deblock_mask;
            return ENC_OK;
        }
        if (qindex == 0U || qindex > 255U ||
            (qdelta_enabled != 0 &&
             (u_qdelta < -64 || u_qdelta > 63 ||
              v_qdelta < -64 || v_qdelta > 63)) ||
            (search != ENC_AC8X8_COEFFICIENT_SEARCH_OFF &&
             search != ENC_AC8X8_COEFFICIENT_SEARCH_BOUNDED &&
            search != ENC_AC8X8_COEFFICIENT_SEARCH_RD &&
            search != ENC_AC8X8_COEFFICIENT_SEARCH_PARTITION_RD) ||
            input->format != reconstruction->format ||
            input->width != reconstruction->width ||
            input->height != reconstruction->height ||
            workspace == 0 ||
            (uintptr_t)workspace % ENC_M3_WORKSPACE_ALIGNMENT != 0U ||
            (stream == 0 && stream_capacity != 0U)) {
            return ENC_INVALID_ARGUMENT;
        }
        status = enc_ac8x8_query_yuv8_workspace(
            input->format, input->width, input->height, &layout);
        if (status != ENC_OK) return status;
        status = enc_m3_query_chroma_workspace(
            input->format, input->width, input->height, &m3_layout);
        if (status != ENC_OK) return status;
        if (workspace_capacity < layout.size) return ENC_OUT_OF_SPACE;
        for (plane = 0U; plane < 3U; ++plane) {
            if (input->planes[plane].data == 0 ||
                reconstruction->planes[plane].data == 0 ||
                plane_span(
                    layout.plane_width[plane], layout.plane_height[plane],
                    input->planes[plane].stride, &input_span[plane]) != ENC_OK ||
                plane_span(
                    layout.plane_width[plane], layout.plane_height[plane],
                    reconstruction->planes[plane].stride,
                    &output_span[plane]) != ENC_OK) {
                return ENC_INVALID_ARGUMENT;
            }
            if (input->planes[plane].capacity < input_span[plane] ||
                reconstruction->planes[plane].capacity < output_span[plane]) {
                return ENC_OUT_OF_SPACE;
            }
            if (overlap(workspace, layout.size,
                        input->planes[plane].data, input_span[plane]) ||
                overlap(workspace, layout.size,
                        reconstruction->planes[plane].data, output_span[plane]) ||
                overlap(stream, stream_capacity,
                        input->planes[plane].data, input_span[plane]) ||
                overlap(stream, stream_capacity,
                        reconstruction->planes[plane].data, output_span[plane]) ||
                overlap(result, sizeof(*result),
                        input->planes[plane].data, input_span[plane]) ||
                overlap(result, sizeof(*result),
                        reconstruction->planes[plane].data, output_span[plane])) {
                return ENC_INVALID_ARGUMENT;
            }
    }
    for (plane = 0U; plane < 3U; ++plane) {
            size_t other;
            for (other = 0U; other < 3U; ++other) {
                if (other != plane &&
                    overlap(input->planes[plane].data, input_span[plane],
                            input->planes[other].data, input_span[other])) {
                    return ENC_INVALID_ARGUMENT;
                }
                if (overlap(reconstruction->planes[plane].data,
                            output_span[plane],
                            input->planes[other].data, input_span[other]) ||
                    (other > plane &&
                     overlap(reconstruction->planes[plane].data,
                             output_span[plane],
                             reconstruction->planes[other].data,
                             output_span[other]))) {
                    return ENC_INVALID_ARGUMENT;
                }
            }
        }
        if (overlap(workspace, layout.size, stream, stream_capacity) ||
            overlap(result, sizeof(*result), workspace, layout.size) ||
            overlap(result, sizeof(*result), stream, stream_capacity)) {
            return ENC_INVALID_ARGUMENT;
        }
        offset = layout.coded_reconstruction_offset;
        for (plane = 0U; plane < 3U; ++plane) {
            coded[plane] = base + offset;
            offset += layout.coded_plane_size[plane];
        }
        offset = layout.baseline_reconstruction_offset;
        staged_reconstruction.format = input->format;
        staged_reconstruction.width = input->width;
        staged_reconstruction.height = input->height;
        for (plane = 0U; plane < 3U; ++plane) {
            baseline_planes[plane] = base + offset;
            staged_reconstruction.planes[plane].data = baseline_planes[plane];
            staged_reconstruction.planes[plane].stride =
                layout.plane_width[plane];
            staged_reconstruction.planes[plane].capacity =
                layout.plane_size[plane];
            offset += layout.plane_size[plane];
        }
        y_levels =
            (int16_t *)(void *)(base + layout.luma_coefficients_offset);
        y_modes = base + layout.luma_modes_offset;
        y_shapes = base + layout.luma_shapes_offset;
        u_levels =
            (int16_t *)(void *)(base + layout.chroma_dc_levels_offset);
        v_levels = u_levels + layout.transform_count[1U];
        u_coefficients =
            (int16_t *)(void *)(base + layout.chroma_coefficients_offset);
        v_coefficients =
            u_coefficients + layout.coded_plane_size[1U];
        baseline_stream = base + layout.stream_staging_offset;
        tile = baseline_stream + layout.stream_capacity;
        payload = tile + layout.stream_capacity;
        candidate_stream = payload + layout.stream_capacity;
        if (frozen && frozen->dc.stream_size) {
            baseline = frozen->dc;
            exact_chroma_levels = 1;
            status = ENC_OK;
        } else if (input->width != 8U && input->height != 8U) {
            status = enc_m3_dc_yuv8_q_workspace_levels(
                input, qindex, base + layout.entropy_state_offset,
                layout.entropy_state_size,
                baseline_stream, layout.stream_capacity,
                &staged_reconstruction, u_levels, v_levels,
                layout.transform_count[1U], &baseline);
            exact_chroma_levels = status == ENC_OK;
            if (frozen && exact_chroma_levels) frozen->dc = baseline;
        } else {
            status = enc_m3_dc_yuv8_q_workspace(
                input, qindex, base + layout.entropy_state_offset,
                layout.entropy_state_size,
                baseline_stream, layout.stream_capacity,
                &staged_reconstruction, &baseline);
        }
        if (status != ENC_OK) return status;
        result->baseline_stream_size = baseline.stream_size;
        for (plane = 0U; plane < 3U; ++plane) {
            result->plane_size[plane] = layout.plane_size[plane];
            result->transform_count[plane] = layout.transform_count[plane];
            result->baseline_squared_error[plane] =
                baseline.squared_error[plane];
        }
        if (search == ENC_AC8X8_COEFFICIENT_SEARCH_OFF) {
            if (baseline.stream_size > stream_capacity) return ENC_OUT_OF_SPACE;
            for (plane = 0U; plane < 3U; ++plane) {
                size_t y;
                for (y = 0U; y < layout.plane_height[plane]; ++y) {
                    status = enc_memory_copy(
                        reconstruction->planes[plane].data +
                            y * reconstruction->planes[plane].stride,
                        reconstruction->planes[plane].capacity -
                            y * reconstruction->planes[plane].stride,
                        baseline_planes[plane] +
                            y * layout.plane_width[plane],
                        layout.plane_width[plane]);
                    if (status != ENC_OK) return status;
                }
                result->squared_error[plane] = baseline.squared_error[plane];
            }
            status = enc_memory_copy(
                stream, stream_capacity, baseline_stream, baseline.stream_size);
            if (status != ENC_OK) return status;
            result->stream_size = baseline.stream_size;
            result->workspace_size = layout.size;
            result->qindex = qindex;
            result->format = input->format;
            return ENC_OK;
        }
        if ((search == ENC_AC8X8_COEFFICIENT_SEARCH_RD ||
             search == ENC_AC8X8_COEFFICIENT_SEARCH_PARTITION_RD) &&
            replay_luma == 0) {
            enc_memory_fill(
                y_levels, 0U,
                layout.transform_count[0U] * 64U * sizeof(*y_levels));
            enc_memory_fill(y_modes, 0U, layout.transform_count[0U]);
            enc_memory_fill(y_shapes, 0U, layout.transform_count[0U]);
            enc_memory_fill(rd_cells, 0U, sizeof(rd_cells));
            rd_leaf_count =
                ((layout.coded_plane_width[0U] + 15U) / 16U) *
                ((layout.coded_plane_height[0U] + 15U) / 16U);
        }
        for (block = 0U; block < layout.transform_count[0U]; ++block) {
            size_t block_x;
            size_t block_y;
            uint8_t samples[64U];
            uint8_t decoded[64U];
            uint8_t block_prediction[64U];
            uint8_t pred;
            size_t y;
            size_t x;
            if ((search == ENC_AC8X8_COEFFICIENT_SEARCH_RD ||
                 search == ENC_AC8X8_COEFFICIENT_SEARCH_PARTITION_RD) &&
                input->width > 8U && input->height > 8U) {
                continue;
            }
            block_coordinates(
                block, input->width, input->height, &block_x, &block_y);
            source_block(
                input->planes[0U].data, input->width, input->height,
                input->planes[0U].stride, block_x, block_y, samples);
            if (search == ENC_AC8X8_COEFFICIENT_SEARCH_RD ||
                search == ENC_AC8X8_COEFFICIENT_SEARCH_PARTITION_RD) {
                size_t coded_width = layout.coded_plane_width[0U];
                size_t coded_height = layout.coded_plane_height[0U];
                size_t leaf_width;
                size_t leaf_height;
                size_t leaf_transforms;
                size_t block_superblock_x;
                size_t block_superblock_y;
                uint8_t selected_leaf_reconstruction[256U];
                int16_t selected_leaf_levels[4U][64U];
                uint8_t selected_mode;
                uint64_t leaf_error;
                size_t leaf_y;
                size_t leaf_x;
                if (block < rd_next_block) continue;
                leaf_width = block_x + 16U <= coded_width ? 16U : 8U;
                leaf_height = block_y + 16U <= coded_height ? 16U : 8U;
                leaf_transforms = (leaf_width / 8U) * (leaf_height / 8U);
                block_superblock_x = block_x & ~(size_t)63U;
                block_superblock_y = block_y & ~(size_t)63U;
                if (block_superblock_x != rd_superblock_x ||
                    block_superblock_y != rd_superblock_y) {
                    enc_memory_fill(rd_cells, 0U, sizeof(rd_cells));
                    rd_superblock_x = block_superblock_x;
                    rd_superblock_y = block_superblock_y;
                }
                if (!rd_select_leaf(
                        input->planes[0U].data, input->width, input->height,
                        input->planes[0U].stride, coded[0U],
                        layout.coded_plane_width[0U],
                        baseline_planes[0U], layout.plane_width[0U],
                        block_x, block_y,
                        leaf_width, leaf_height, rd_superblock_x,
                        rd_superblock_y, rd_cells, qindex, y_levels, y_modes,
                        block, rd_leaf_index, layout.transform_count[0U],
                        rd_leaf_count, candidate_error, tile,
                        layout.stream_capacity, selected_leaf_levels,
                        selected_leaf_reconstruction, &selected_mode,
                        &result->candidate_trials, &leaf_error)) {
                    return ENC_OUT_OF_SPACE;
                }
                (void)selected_mode;
                candidate_error += leaf_error;
                for (x = 0U; x < leaf_transforms; ++x) {
                    for (offset = 1U; offset < 64U; ++offset) {
                        if (selected_leaf_levels[x][offset] != 0) {
                            ++ac_blocks;
                            break;
                        }
                    }
                }
                for (leaf_y = 0U; leaf_y < leaf_height; ++leaf_y) {
                    for (leaf_x = 0U; leaf_x < leaf_width; ++leaf_x) {
                        coded[0U][(block_y + leaf_y) *
                            layout.coded_plane_width[0U] + block_x + leaf_x] =
                            selected_leaf_reconstruction[
                                leaf_y * leaf_width + leaf_x];
                    }
                }
                rd_mark_reconstructed(
                    rd_superblock_x, rd_superblock_y, rd_cells,
                    block_x, block_y, leaf_width, leaf_height);
                result->searched_blocks += leaf_transforms;
                rd_next_block = block + leaf_transforms;
                ++rd_leaf_index;
                continue;
            }
            pred = prediction(
                coded[0U], layout.coded_plane_width[0U], block_x, block_y);
            constant_prediction(pred, block_prediction);
            status = search_block(
                samples, block_prediction, qindex, 1,
                1 | (qindex >= 141U && input->width >= 64U &&
                     input->height >= 64U ? 2 : 0),
                y_levels + block * 64U, decoded);
            if (status != ENC_OK) return status;
            ++result->searched_blocks;
            result->candidate_trials += 8U * 6U;
            for (offset = 1U; offset < 64U; ++offset) {
                if (y_levels[block * 64U + offset] != 0) {
                    ++ac_blocks;
                    break;
                }
            }
            candidate_error += active_error(
                input->planes[0U].data, input->width, input->height,
                input->planes[0U].stride, block_x, block_y, decoded);
            for (y = 0U; y < 8U; ++y) {
                for (x = 0U; x < 8U; ++x) {
                    coded[0U][(block_y + y) *
                        layout.coded_plane_width[0U] + block_x + x] =
                        decoded[y * 8U + x];
                }
            }
        }
        if ((search == ENC_AC8X8_COEFFICIENT_SEARCH_RD ||
             search == ENC_AC8X8_COEFFICIENT_SEARCH_PARTITION_RD) &&
            (input->width <= 8U || input->height <= 8U) &&
            (rd_next_block != layout.transform_count[0U] ||
             rd_leaf_index != rd_leaf_count)) {
            return ENC_INVALID_ARGUMENT;
        }
        if (!exact_chroma_levels) {
            EncAc8x8ChromaLevels derivation = {0};
            size_t sb_y;
            size_t sb_x;
            derivation.layout = &m3_layout;
            derivation.format = input->format;
            derivation.input = input;
            derivation.q[0U] = qlookup(qindex);
            derivation.q[1U] = qlookup(
                (unsigned int)clip_int(1, 255, (int)qindex + u_qdelta));
            derivation.q[2U] = qlookup(
                (unsigned int)clip_int(1, 255, (int)qindex + v_qdelta));
            derivation.ac_blocks = 0U;
            derivation.trials = 0U;
            for (plane = 0U; plane < 3U; ++plane) {
                derivation.reconstruction[plane] = baseline_planes[plane];
                derivation.coded[plane] = coded[plane];
                derivation.levels[plane] =
                    plane == 1U ? u_levels : plane == 2U ? v_levels : 0;
                derivation.coefficients[plane] = 0;
                derivation.index[plane] = 0U;
                derivation.coefficient_offset[plane] = 0U;
                derivation.error[plane] = 0U;
            }
            if (input->width == 8U && input->height == 8U) {
                derive_chroma_transform(
                    &derivation, 1U, 0U, 0U,
                    layout.coded_plane_width[1U],
                    layout.coded_plane_height[1U], 0);
                derive_chroma_transform(
                    &derivation, 2U, 0U, 0U,
                    layout.coded_plane_width[2U],
                    layout.coded_plane_height[2U], 0);
            } else {
                for (sb_y = 0U; sb_y < input->height; sb_y += 64U) {
                    for (sb_x = 0U; sb_x < input->width; sb_x += 64U) {
                        size_t row = sb_y / 4U;
                        size_t column = sb_x / 4U;
                        size_t rows = ((input->height + 7U) / 8U) * 2U;
                        size_t columns = ((input->width + 7U) / 8U) * 2U;
                        if (columns - column > 8U && rows - row > 8U) {
                            derive_chroma_partition(
                                &derivation, row, column, 16U, 8U);
                            derive_chroma_partition(
                                &derivation, row + 8U, column, 16U, 8U);
                        } else {
                            derive_chroma_partition(
                                &derivation, row, column, 16U, 16U);
                        }
                    }
                }
            }
            if (derivation.index[1U] != layout.transform_count[1U] ||
                derivation.index[2U] != layout.transform_count[2U]) {
                return ENC_INVALID_ARGUMENT;
            }
        }
        {
            size_t sb_y;
            size_t sb_x;
            chroma_search.layout = &m3_layout;
            if (tree_pass && !joint) {
                size_t blocks = layout.transform_count[0];
                if (blocks > layout.entropy_state_size / 4U) return ENC_OUT_OF_SPACE;
                chroma_search.splits = base + layout.entropy_state_offset + 3U * blocks;
                enc_memory_fill(chroma_search.splits, 0U, blocks);
            }
            chroma_search.format = input->format;
            chroma_search.input = input;
            chroma_search.q[0U] = qlookup(qindex);
            chroma_search.q[1U] = qlookup(
                (unsigned int)clip_int(1, 255, (int)qindex + u_qdelta));
            chroma_search.q[2U] = qlookup(
                (unsigned int)clip_int(1, 255, (int)qindex + v_qdelta));
            chroma_search.ac_blocks = 0U;
            chroma_search.trials = 0U;
            for (plane = 0U; plane < 3U; ++plane) {
                chroma_search.reconstruction[plane] =
                    baseline_planes[plane];
                chroma_search.coded[plane] = coded[plane];
                chroma_search.levels[plane] =
                    plane == 1U ? u_levels : plane == 2U ? v_levels : 0;
                chroma_search.coefficients[plane] =
                    plane == 1U ? u_coefficients :
                    plane == 2U ? v_coefficients : 0;
                chroma_search.index[plane] = 0U;
                chroma_search.coefficient_offset[plane] = 0U;
                chroma_search.error[plane] = 0U;
            }
            if (input->width == 8U && input->height == 8U) {
                derive_chroma_transform(
                    &chroma_search, 1U, 0U, 0U,
                    layout.coded_plane_width[1U],
                    layout.coded_plane_height[1U], 0);
                derive_chroma_transform(
                    &chroma_search, 2U, 0U, 0U,
                    layout.coded_plane_width[2U],
                    layout.coded_plane_height[2U], 0);
            } else if (!trellis || !joint_uv) {
                /* During trellis replay the interleaved writer needs the
                 * admitted UV coefficients until edited Y is available. */
                for (sb_y = 0U; sb_y < input->height; sb_y += 64U) {
                    for (sb_x = 0U; sb_x < input->width; sb_x += 64U) {
                        size_t row = sb_y / 4U;
                        size_t column = sb_x / 4U;
                        size_t rows = ((input->height + 7U) / 8U) * 2U;
                        size_t columns = ((input->width + 7U) / 8U) * 2U;
                        if (columns - column > 8U && rows - row > 8U) {
                            derive_chroma_partition(
                                &chroma_search, row, column, 16U, 8U);
                            derive_chroma_partition(
                                &chroma_search,
                                row + 8U, column, 16U, 8U);
                        } else {
                            derive_chroma_partition(
                                &chroma_search, row, column, 16U, 16U);
                        }
                    }
                }
            }
            if ((!trellis || !joint_uv) && !chroma_complete(&chroma_search))
                return ENC_INVALID_ARGUMENT;
            chroma_error[0U] = chroma_search.error[1U];
            chroma_error[1U] = chroma_search.error[2U];
            ac_blocks += chroma_search.ac_blocks;
            result->searched_blocks += layout.transform_count[1] + layout.transform_count[2] +
                                       2U * chroma_search.split_count;
            result->candidate_trials += chroma_search.trials;
        }
        if (qdelta_enabled) {
            EncQuantizerDeltaConfig config;
            EncFrameQuantizerDeltas deltas;
            config.separate_uv_delta_q = u_qdelta != v_qdelta;
            config.equal_ac_dc_q = 1;
            config.base_y_dc_delta_q = 0;
            config.y_dc_delta_q_enabled = 0;
            config.base_uv_dc_delta_q = 0;
            config.uv_dc_delta_q_enabled = 0;
            config.base_uv_ac_delta_q = 0;
            config.uv_ac_delta_q_enabled = 1;
            deltas.y_dc = 0;
            deltas.u_dc = (int16_t)u_qdelta;
            deltas.u_ac = (int16_t)u_qdelta;
            deltas.v_dc = (int16_t)v_qdelta;
            deltas.v_ac = (int16_t)v_qdelta;
            status = (joint ? enc_sequence_header_uv_modes : enc_m3_sequence_header_for_qdelta)(
                sequence, sizeof(sequence), &sequence_size,
                input->width, input->height, (unsigned int)input->format,
                &config);
            if (status != ENC_OK) return status;
            status = enc_m3_frame_header_qdelta_for_size(
                frame_header, sizeof(frame_header), &frame_header_size,
                input->width, input->height, qindex, &config, &deltas);
        } else {
            status = joint ? enc_sequence_header_uv_modes(sequence, sizeof(sequence),
                &sequence_size, input->width, input->height, (unsigned int)input->format, 0) :
                enc_m3_sequence_header_for_format(sequence, sizeof(sequence), &sequence_size,
                    input->width, input->height, (unsigned int)input->format);
            if (status != ENC_OK) return status;
            status = enc_m3_frame_header_q_for_size(
                frame_header, sizeof(frame_header), &frame_header_size,
                input->width, input->height, qindex);
        }
        if (status != ENC_OK) return status;
        if ((search == ENC_AC8X8_COEFFICIENT_SEARCH_RD ||
             search == ENC_AC8X8_COEFFICIENT_SEARCH_PARTITION_RD) &&
            input->width > 8U && input->height > 8U) {
            EncAc8x8RdSearchState rd_search = {0};
            size_t pass;
            size_t selected_size = 0U;
            uint64_t selected_error = 0U;
            size_t pass_count = tree_pass || !replay_luma ? 2U : 1U;
            if (replay_luma == LUMA_REPLAY && frozen) {
                /* These eight qdelta trials change only UV. Y pixels, levels
                 * and modes are untouched; still write the full color tile. */
                pass_count = 0;
                candidate_error = frozen->y_error;
                ac_blocks += frozen->y_ac;
                result->searched_blocks += layout.transform_count[0];
            }
            if (tree_pass) {
                size_t blocks = layout.transform_count[0U];
                if (blocks > layout.entropy_state_size / 3U) return ENC_OUT_OF_SPACE;
                rd_search.prediction_splits = base + layout.entropy_state_offset;
                rd_search.tx_map = rd_search.prediction_splits + blocks;
                rd_search.uv_luma_modes = rd_search.tx_map + blocks;
                rd_search.color = 1;
                rd_search.compete32 = compete32;
                if (upper) {
                    if (blocks > layout.entropy_state_size / 5U) return ENC_OUT_OF_SPACE;
                    rd_search.upper = rd_search.prediction_splits + 4U * blocks;
                }
                rd_search.tree.uv_splits = chroma_search.split_count;
                rd_search.trial_limit = UINT64_MAX;
                if (!trellis) enc_memory_fill(rd_search.prediction_splits, 0U, 2U * blocks);
                if (joint) {
                    size_t map_size = 4U * blocks + layout.transform_count[1] * sizeof(EncUvMode);
                    size_t alignment = _Alignof(uint32_t);
                    if (map_size + alignment - 1U + blocks * sizeof(uint32_t) >
                        layout.entropy_state_size) return ENC_OUT_OF_SPACE;
                    chroma_search.splits = rd_search.uv_luma_modes + blocks;
                    enc_memory_fill(chroma_search.splits, 0U, blocks);
                    uint8_t *trace = rd_search.prediction_splits + map_size;
                    size_t misalignment = (uintptr_t)trace % alignment;
                    if (misalignment) trace += alignment - misalignment;
                    rd_search.prefix_q4 = (uint32_t *)(void *)trace;
                    if (trellis) {
                        if (joint_uv) chroma_search.uv = (EncUvMode *)(void *)(chroma_search.splits + blocks);
                        rd_search.trellis = 1;
                        rd_search.tree = incumbent->tree;
                        rd_search.tree.uv_directional = rd_search.tree.uv_paeth = 0;
                        result->rd_horizontal_splits = incumbent->rd_horizontal_splits;
                        result->rd_vertical_splits = incumbent->rd_vertical_splits;
                        for (size_t i = 0; i < 7; ++i)
                            result->rd_mode_counts[i] = incumbent->rd_mode_counts[i];
                        for (size_t i = 0; i < 2; ++i) {
                            result->rd_partition_counts[i] = incumbent->rd_partition_counts[i];
                            result->rd_transform_counts[i] = incumbent->rd_transform_counts[i];
                        }
                    }
                }
            }
            for (pass = 0U; pass < pass_count; ++pass) {
                int replay_pass = replay_luma != 0 || pass != 0U;
                rd_search.rates = replay_pass ? 0 : rd_rate_cache(payload, 2U * layout.stream_capacity);
                enc_memory_fill(
                    coded[0U], 0U, layout.coded_plane_size[0U]);
                rd_search.input = input->planes[0U].data;
                rd_search.width = input->width;
                rd_search.height = input->height;
                rd_search.stride = input->planes[0U].stride;
                rd_search.padded_reconstruction = coded[0U];
                rd_search.padded_width = layout.coded_plane_width[0U];
                rd_search.qindex = qindex;
                rd_search.superblock_x = SIZE_MAX;
                rd_search.superblock_y = SIZE_MAX;
                enc_memory_fill(
                    rd_search.reconstructed_cells, 0U,
                    sizeof(rd_search.reconstructed_cells));
                rd_search.squared_error = 0U;
                rd_search.searched_blocks = 0U;
                rd_search.ac_blocks = 0U;
                rd_search.trials = 0U;
                rd_search.stored_levels = y_levels;
                rd_search.stored_modes = y_modes;
                rd_search.stored_shapes = y_shapes;
                rd_search.stored_block_count = layout.transform_count[0U];
                rd_search.stored_level_index = 0U;
                rd_search.stored_mode_index = 0U;
                rd_search.incumbent_reconstruction = baseline_planes[0U];
                rd_search.incumbent_stride = layout.plane_width[0U];
                rd_search.replay = replay_pass;
                rd_search.broad = incumbent != 0 && !tree_pass;
                rd_search.partition_search = joint ? RD_JOINT : tree_pass ? RD_TREE :
                    search == ENC_AC8X8_COEFFICIENT_SEARCH_PARTITION_RD
                    ? RD_COLOR_FIXED : RD_FIXED;
                if (upper && !pass) shortlist_upper(&rd_search);
                for (offset = 0U; offset < 7U; ++offset) {
                    rd_search.mode_counts[offset] = 0U;
                }
                for (offset = 0U; offset < 3U; ++offset) {
                    rd_search.residual_counts[offset] = 0U;
                }
                for (offset = 0U; offset < 2U; ++offset) {
                    rd_search.partition_counts[offset] = 0U;
                    rd_search.transform_counts[offset] = 0U;
                }
                if (tree_pass) {
                    enc_memory_fill(rd_search.uv_luma_modes, 255U, layout.transform_count[0U]);
                    status = enc_rect_rd_color_tile(
                        tile, layout.stream_capacity, &tile_size,
                        input->width, input->height, u_coefficients, v_coefficients,
                        layout.coded_plane_size[1], (unsigned int)input->format, qindex,
                        rd_search.uv_luma_modes, chroma_search.splits,
                        chroma_search.split_count, chroma_search.uv, partition_rd_select_transaction_leaf,
                        &rd_search, rd_choose_split);
                    if (status != ENC_OK) return status;
                    if (rd_search.trellis) {
                        result->tree = rd_search.tree;
                        result->candidate_trials += result->tree.trellis_trials;
                        if (!result->tree.trellis_blocks) return ENC_OK;
                        for (size_t i = 0; i < 3; ++i)
                            result->rd_residual_counts[i] = rd_search.residual_counts[i];
                        rd_search.trellis = 0;
                        rd_search.prefix_q4 = 0;
                    }
                    if (!pass) {
                        if (!trellis) {
                            result->tree = rd_search.tree;
                            if (compete32 && !result->tree.changed32 && !result->tree.changed64)
                                return ENC_OK;
                            result->rd_horizontal_splits = rd_search.horizontal_splits;
                            result->rd_vertical_splits = rd_search.vertical_splits;
                        }
                        selected_size = tile_size;
                        selected_error = rd_search.squared_error;
                        status = enc_memory_copy(payload, layout.stream_capacity, tile, tile_size);
                        if (status != ENC_OK) return status;
                    } else {
                        if (selected_size != tile_size || selected_error != rd_search.squared_error)
                            return ENC_SIZE_MISMATCH;
                        for (size_t i = 0U; i < tile_size; ++i) {
                            if (payload[i] != tile[i]) return ENC_SIZE_MISMATCH;
                        }
                    }
                } else {
                    status = rd_write_mono_tile(&rd_search, tile, layout.stream_capacity, &tile_size);
                }
                if (status != ENC_OK) break;
                if (!replay_pass) {
                    if (frozen && !incumbent) {
                        frozen->y_error = rd_search.squared_error;
                        frozen->y_ac = rd_search.ac_blocks;
                    }
                    result->candidate_trials += rd_search.trials;
                    for (offset = 0U; offset < 7U; ++offset) {
                        result->rd_mode_counts[offset] =
                            rd_search.mode_counts[offset];
                    }
                    for (offset = 0U; offset < 3U; ++offset) {
                        result->rd_residual_counts[offset] =
                            rd_search.residual_counts[offset];
                    }
                    for (offset = 0U; offset < 2U; ++offset) {
                        result->rd_partition_counts[offset] =
                            rd_search.partition_counts[offset];
                        result->rd_transform_counts[offset] =
                            rd_search.transform_counts[offset];
                    }
                } else if (pass + 1U == pass_count) {
                    candidate_error = rd_search.squared_error;
                    ac_blocks += rd_search.ac_blocks;
                    result->searched_blocks += rd_search.searched_blocks;
                }
            }
            if (joint_uv) {
                /* Replay the chosen luma tree with UV decisions made from its
                 * actual unfiltered samples and per-position luma modes. */
                size_t blocks = layout.transform_count[0];
                chroma_search.uv = (EncUvMode *)(void *)(chroma_search.splits + blocks);
                enc_memory_fill(chroma_search.uv, 255U, layout.transform_count[1] * sizeof(EncUvMode));
                chroma_search.luma_grid = rd_search.uv_luma_modes;
                chroma_search.stats = &result->tree;
                chroma_search.splits = 0;
                ac_blocks -= chroma_search.ac_blocks;
                chroma_search.trials = chroma_search.ac_blocks = 0U;
                for (plane = 1; plane < 3; ++plane) {
                    chroma_search.index[plane] = chroma_search.coefficient_offset[plane] = 0;
                    chroma_search.error[plane] = 0;
                    if (trellis && tile_size < frozen->joint_tile_size) {
                        /* CfL changes with Y. Shortlist high-error UV blocks,
                         * reserving six saved bytes per plane per wider trial. */
                        chroma_search.extra_uv[plane] = (frozen->joint_tile_size - tile_size) / 12U;
                        chroma_search.uv_threshold[plane] = 8U * incumbent->squared_error[plane] /
                            layout.transform_count[plane];
                    }
                }
                for (size_t row = 0; row < input->height / 4U; row += 16U) {
                    for (size_t col = 0; col < input->width / 4U; col += 16U) {
                        derive_chroma_partition(&chroma_search, row, col, 16U, 16U);
                    }
                }
                if (!chroma_complete(&chroma_search)) return ENC_INVALID_ARGUMENT;
                result->candidate_trials += chroma_search.trials;
                result->cfl_blocks = chroma_search.cfl_count;
                ac_blocks += chroma_search.ac_blocks;
                chroma_error[0] = chroma_search.error[1];
                chroma_error[1] = chroma_search.error[2];
                rd_search.stored_level_index = rd_search.stored_mode_index = 0;
                rd_search.superblock_x = rd_search.superblock_y = SIZE_MAX;
                rd_search.squared_error = 0;
                status = enc_rect_rd_color_tile(tile, layout.stream_capacity, &tile_size,
                    input->width, input->height, u_coefficients, v_coefficients,
                    layout.coded_plane_size[1], (unsigned int)input->format, qindex,
                    rd_search.uv_luma_modes, rd_search.uv_luma_modes + blocks, 0U,
                    chroma_search.uv, partition_rd_select_transaction_leaf, &rd_search,
                    rd_choose_split);
                if (status != ENC_OK) return status;
                if (rd_search.squared_error != candidate_error) return ENC_SIZE_MISMATCH;
                if (!trellis) frozen->joint_tile_size = tile_size;
            }
            if (status == ENC_OK && !tree_pass) {
                status = enc_ac8x8_intra_yuv_chroma_grid_tile_q(
                    tile, layout.stream_capacity, &tile_size,
                    input->width, input->height,
                    y_levels, u_coefficients, v_coefficients,
                    layout.transform_count[0U], layout.coded_plane_size[1U],
                    y_modes,
                    ((layout.coded_plane_width[0U] + 15U) / 16U) *
                        ((layout.coded_plane_height[0U] + 15U) / 16U),
                    (unsigned int)input->format, qindex, 0);
            }
        } else if (search == ENC_AC8X8_COEFFICIENT_SEARCH_RD ||
                   search == ENC_AC8X8_COEFFICIENT_SEARCH_PARTITION_RD) {
            status = enc_ac8x8_intra_yuv_chroma_grid_tile_q(
                tile, layout.stream_capacity, &tile_size,
                input->width, input->height,
                y_levels, u_coefficients, v_coefficients,
                layout.transform_count[0U], layout.coded_plane_size[1U],
                y_modes, rd_leaf_count,
                (unsigned int)input->format, qindex, 0);
        } else {
            status = enc_ac8x8_yuv_chroma_grid_tile_q(
                tile, layout.stream_capacity, &tile_size,
                input->width, input->height,
                y_levels, u_coefficients, v_coefficients,
                layout.transform_count[0U], layout.coded_plane_size[1U],
                (unsigned int)input->format, qindex);
        }
        if (status != ENC_OK) return status;
        if (!tree_pass && (incumbent || replay_luma == LUMA_FINAL) && !qdelta_enabled &&
            input->width % 16U == 0U && input->height % 16U == 0U &&
            input->width > 64U && input->height > 64U) {
            size_t trial_size;
            size_t previous_ac = chroma_search.ac_blocks;
            size_t row, col;
            size_t uv_size = layout.coded_plane_size[1];
            /* Four shape bytes per aligned leaf are idle on the fixed color tree. */
            _Static_assert(sizeof(EncUvMode) <= 4U, "UV workspace per leaf");
            if (layout.entropy_state_size < 2U * uv_size) return ENC_OUT_OF_SPACE;
            chroma_search.uv = (EncUvMode *)(void *)y_shapes;
            for (plane = 1U; plane < 3U; ++plane) {
                chroma_search.coded[plane] = base + layout.entropy_state_offset +
                    (plane - 1U) * uv_size;
                chroma_search.index[plane] = 0U;
                chroma_search.coefficient_offset[plane] = 0U;
                chroma_search.error[plane] = 0U;
            }
            chroma_search.trials = 0U;
            chroma_search.ac_blocks = 0U;
            for (row = 0U; row < input->height / 4U; row += 16U) {
                for (col = 0U; col < input->width / 4U; col += 16U) {
                    derive_chroma_partition(&chroma_search, row, col, 16U, 16U);
                }
            }
            result->candidate_trials += chroma_search.trials;
            status = enc_ac8x8_intra_yuv_chroma_grid_tile_q(
                payload, layout.stream_capacity, &trial_size,
                input->width, input->height, y_levels, u_coefficients, v_coefficients,
                layout.transform_count[0], uv_size, y_modes, layout.transform_count[1],
                (unsigned int)input->format, qindex, chroma_search.uv);
            if (status != ENC_OK) return status;
            if (trial_size <= tile_size && chroma_search.error[1] <= chroma_error[0] &&
                chroma_search.error[2] <= chroma_error[1] &&
                (trial_size < tile_size || chroma_search.error[1] < chroma_error[0] ||
                 chroma_search.error[2] < chroma_error[1])) {
                status = enc_memory_copy(tile, layout.stream_capacity, payload, trial_size);
                if (status != ENC_OK) return status;
                tile_size = trial_size;
                ac_blocks = ac_blocks - previous_ac + chroma_search.ac_blocks;
                result->cfl_blocks = chroma_search.cfl_count;
                for (plane = 1U; plane < 3U; ++plane) {
                    chroma_error[plane - 1U] = chroma_search.error[plane];
                    coded[plane] = chroma_search.coded[plane];
                }
            }
        }
        if (incumbent && !qdelta_enabled && input->width > 64U && input->height > 64U &&
            !(input->width % 8U || input->height % 8U)) {
            EncFilterParams filter = {0};
            status = enc_deblock_search(
                input->planes[0].data, input->planes[0].stride, coded[0],
                input->width, input->height, layout.coded_plane_width[0],
                qindex, 8U, 0U, payload, layout.stream_capacity, &candidate_error, &filter,
                tree_pass ? base + layout.entropy_state_offset + layout.transform_count[0] : 0);
            if (status != ENC_OK) return status;
            if (filter.mask) {
                if (input->width % 16U == 0U && input->height % 16U == 0U) {
                    size_t tx = input->format == ENC_M3_PIXEL_I420 ? 8U : 16U;
                    for (plane = 1U; plane < 3U; ++plane) {
                        status = enc_deblock_search(
                            input->planes[plane].data, input->planes[plane].stride,
                            coded[plane], layout.plane_width[plane], layout.plane_height[plane],
                            layout.coded_plane_width[plane], qindex, tx, (unsigned int)plane,
                            payload, layout.stream_capacity, &chroma_error[plane - 1U], &filter,
                            chroma_search.splits);
                        if (status != ENC_OK) return status;
                    }
                }
                status = enc_m3_frame_header_filtered(
                    frame_header, sizeof(frame_header), &frame_header_size,
                    input->width, input->height, qindex, 1, filter);
                if (status != ENC_OK) return status;
                result->deblock_mask = filter.mask;
            }
        }
        enc_byte_writer_init(&payload_writer, payload, layout.stream_capacity);
        if (enc_byte_writer_write(
                &payload_writer, frame_header, frame_header_size) != ENC_OK ||
            enc_byte_writer_write(
                &payload_writer, tile, tile_size) != ENC_OK) {
            return payload_writer.status;
        }
        enc_byte_writer_init(
            &stream_writer, candidate_stream, layout.stream_capacity);
        if (enc_obu_write(&stream_writer, 2U, 0, 0U) != ENC_OK ||
            enc_obu_write(
                &stream_writer, 1U, sequence, sequence_size) != ENC_OK ||
            enc_obu_write(
                &stream_writer, 4U, payload,
                payload_writer.position) != ENC_OK) {
            return stream_writer.status;
        }
        result->candidate_stream_size = stream_writer.position;
        result->candidate_squared_error[0U] = candidate_error;
        result->candidate_squared_error[1U] = chroma_error[0U];
        result->candidate_squared_error[2U] = chroma_error[1U];
        result->admitted =
            candidate_error <= baseline.squared_error[0U] &&
            chroma_error[0U] <= baseline.squared_error[1U] &&
            chroma_error[1U] <= baseline.squared_error[2U];
        if (search == ENC_AC8X8_COEFFICIENT_SEARCH_BOUNDED) {
            /* The frozen M0 AC baseline compares distortion, not RD vs DC. */
            result->admitted = result->admitted &&
                (candidate_error < baseline.squared_error[0U] ||
                 chroma_error[0U] < baseline.squared_error[1U] ||
                 chroma_error[1U] < baseline.squared_error[2U]);
        } else if (incumbent == 0) {
            result->admitted = result->admitted &&
                rd_cost(candidate_error + chroma_error[0U] + chroma_error[1U],
                        stream_writer.position * 8U, qlookup(qindex)) <
                rd_cost(baseline.squared_error[0U] + baseline.squared_error[1U] +
                        baseline.squared_error[2U], baseline.stream_size * 8U,
                        qlookup(qindex));
        }
        if (incumbent != 0) {
            int changed_tree = result->rd_horizontal_splits || result->rd_vertical_splits ||
                               result->tree.large || result->tree.uv_splits ||
                               result->tree.changed32 || result->tree.changed64;
            int new_modes = result->tree.angular || result->tree.uv_directional ||
                            result->tree.uv_paeth;
            int unchanged = stream_writer.position == incumbent->stream_size &&
                (!joint || (chroma_error[0] == incumbent->squared_error[1] &&
                            chroma_error[1] == incumbent->squared_error[2]));
            if (!result->admitted || (tree_pass && !(joint ? new_modes : changed_tree)) ||
                stream_writer.position > incumbent->stream_size ||
                candidate_error > incumbent->squared_error[0U] ||
                (candidate_error == incumbent->squared_error[0U] && (!tree_pass || unchanged)) ||
                chroma_error[0U] > incumbent->squared_error[1U] ||
                chroma_error[1U] > incumbent->squared_error[2U]) {
                result->admitted = 0;
                return ENC_OK;
            }
        }
        if ((result->admitted ? stream_writer.position : baseline.stream_size) >
            stream_capacity) {
            clear_yuv_result(result);
            return ENC_OUT_OF_SPACE;
        }
        for (plane = 0U; plane < 3U; ++plane) {
            size_t y;
            const uint8_t *selected =
                result->admitted ? coded[plane] : baseline_planes[plane];
            size_t selected_stride =
                result->admitted
                    ? layout.coded_plane_width[plane] :
                      layout.plane_width[plane];
            for (y = 0U; y < layout.plane_height[plane]; ++y) {
                status = enc_memory_copy(
                    reconstruction->planes[plane].data +
                        y * reconstruction->planes[plane].stride,
                    reconstruction->planes[plane].capacity -
                        y * reconstruction->planes[plane].stride,
                    selected + y * selected_stride,
                    layout.plane_width[plane]);
                if (status != ENC_OK) return status;
            }
            result->squared_error[plane] = result->admitted
                ? (plane == 0U ? candidate_error : chroma_error[plane - 1U])
                : baseline.squared_error[plane];
        }
        status = enc_memory_copy(
            stream, stream_capacity,
            result->admitted ? candidate_stream : baseline_stream,
            result->admitted ? stream_writer.position : baseline.stream_size);
        if (status != ENC_OK) return status;
        result->stream_size =
            result->admitted ? stream_writer.position : baseline.stream_size;
        if (tree_pass && result->admitted) {
            result->transform_count[1] = chroma_search.index[1];
            result->transform_count[2] = chroma_search.index[2];
        }
        result->workspace_size = layout.size;
        result->ac_blocks = result->admitted ? ac_blocks : 0U;
        result->qindex = qindex;
        result->format = input->format;
        result->u_qdelta = result->admitted ? (int8_t)u_qdelta : 0;
        result->v_qdelta = result->admitted ? (int8_t)v_qdelta : 0;
        return ENC_OK;
    }

EncStatus enc_ac8x8_yuv8_q_workspace(
    const EncM3Image8 *input, unsigned int qindex,
    EncAc8x8CoefficientSearch search,
    void *workspace, size_t workspace_capacity,
    void *stream, size_t stream_capacity,
    EncM3MutableImage8 *reconstruction,
    EncAc8x8YuvResult *result) {
    static const int8_t qdelta_values[5U] = {0, -16, -8, 8, 16};
    EncAc8x8YuvResult best;
    EncAc8x8YuvResult trial;
    EncAc8x8YuvResult luma_stats;
    EncColorBaseline frozen = {0};
    int best_u = 0;
    int best_v = 0;
    int qdelta_y_preserved = 1;
    size_t qdelta_trials = 1U;
    size_t delta_index;
    EncStatus status;
    if ((search != ENC_AC8X8_COEFFICIENT_SEARCH_RD &&
         search != ENC_AC8X8_COEFFICIENT_SEARCH_PARTITION_RD) ||
        input == 0 || input->format == ENC_M3_PIXEL_I400) {
        return enc_ac8x8_yuv8_q_workspace_inner(
            input, qindex, search, workspace, workspace_capacity,
            stream, stream_capacity, reconstruction, result, 0, 0, 0, 0, 0, 0);
    }
    if (input->width <= 8U || input->height <= 8U) {
        return enc_ac8x8_yuv8_q_workspace_inner(
            input, qindex, ENC_AC8X8_COEFFICIENT_SEARCH_BOUNDED,
            workspace, workspace_capacity, stream, stream_capacity,
            reconstruction, result, 0, 0, 0, 0, 0, 0);
    }
    status = enc_ac8x8_yuv8_q_workspace_inner(
        input, qindex, search, workspace, workspace_capacity,
        stream, stream_capacity, reconstruction, &best, 0, 0, 0, LUMA_SELECT,
        &frozen, 0);
    if (status != ENC_OK) return status;
    luma_stats = best;
    /*
     * qdelta changes only one chroma plane at a time. Search U around the
     * mandatory (0,0) first candidate, then V around the selected U. Every
     * point remains a complete-stream trial with replayed luma decisions,
     * while avoiding the 25-point Cartesian product.
     */
    for (delta_index = 1U; delta_index < 5U; ++delta_index) {
        uint64_t best_error;
        uint64_t trial_error;
        uint64_t best_cost;
        uint64_t trial_cost;
        int u_delta = qdelta_values[delta_index];
        ++qdelta_trials;
        status = enc_ac8x8_yuv8_q_workspace_inner(
            input, qindex, search, workspace, workspace_capacity,
            stream, stream_capacity, reconstruction, &trial,
            1, u_delta, 0, LUMA_REPLAY, &frozen, 0);
        if (status == ENC_OUT_OF_SPACE) {
            qdelta_y_preserved = 0;
            continue;
        }
        if (status != ENC_OK) return status;
        if (trial.candidate_squared_error[0U] != frozen.y_error) {
            qdelta_y_preserved = 0;
        }
        if (trial.squared_error[0U] != best.squared_error[0U] ||
            trial.squared_error[1U] > best.squared_error[1U] ||
            trial.squared_error[2U] > best.squared_error[2U]) {
            continue;
        }
        best_error = best.squared_error[0U] + best.squared_error[1U] +
                     best.squared_error[2U];
        trial_error = trial.squared_error[0U] + trial.squared_error[1U] +
                      trial.squared_error[2U];
        best_cost = rd_cost(
            best_error, best.stream_size * 8U, qlookup(qindex));
        trial_cost = rd_cost(
            trial_error, trial.stream_size * 8U, qlookup(qindex));
        if (trial_cost < best_cost) {
            best = trial;
            best_u = u_delta;
        }
    }
    for (delta_index = 1U; delta_index < 5U; ++delta_index) {
        uint64_t best_error;
        uint64_t trial_error;
        uint64_t best_cost;
        uint64_t trial_cost;
        int v_delta = qdelta_values[delta_index];
        ++qdelta_trials;
        status = enc_ac8x8_yuv8_q_workspace_inner(
            input, qindex, search, workspace, workspace_capacity,
            stream, stream_capacity, reconstruction, &trial,
            1, best_u, v_delta, LUMA_REPLAY, &frozen, 0);
        if (status == ENC_OUT_OF_SPACE) {
            qdelta_y_preserved = 0;
            continue;
        }
        if (status != ENC_OK) return status;
        if (trial.candidate_squared_error[0U] != frozen.y_error) {
            qdelta_y_preserved = 0;
        }
        if (trial.squared_error[0U] != best.squared_error[0U] ||
            trial.squared_error[1U] > best.squared_error[1U] ||
            trial.squared_error[2U] > best.squared_error[2U]) {
            continue;
        }
        best_error = best.squared_error[0U] + best.squared_error[1U] +
                     best.squared_error[2U];
        trial_error = trial.squared_error[0U] + trial.squared_error[1U] +
                      trial.squared_error[2U];
        best_cost = rd_cost(
            best_error, best.stream_size * 8U, qlookup(qindex));
        trial_cost = rd_cost(
            trial_error, trial.stream_size * 8U, qlookup(qindex));
        if (trial_cost < best_cost) {
            best = trial;
            best_v = v_delta;
        }
    }
    status = enc_ac8x8_yuv8_q_workspace_inner(
        input, qindex, search, workspace, workspace_capacity,
        stream, stream_capacity, reconstruction, result,
        best_u != 0 || best_v != 0, best_u, best_v, LUMA_FINAL,
        &frozen, 0);
    if (status == ENC_OK) {
        result->rd_qdelta_trials = qdelta_trials;
        result->rd_qdelta_y_preserved =
            qdelta_y_preserved &&
            result->candidate_squared_error[0U] == frozen.y_error;
    }
    if (status == ENC_OK && result->admitted) {
        for (delta_index = 0U; delta_index < 7U; ++delta_index) {
            result->rd_mode_counts[delta_index] =
                luma_stats.rd_mode_counts[delta_index];
        }
        for (delta_index = 0U; delta_index < 3U; ++delta_index) {
            result->rd_residual_counts[delta_index] =
                luma_stats.rd_residual_counts[delta_index];
        }
        for (delta_index = 0U; delta_index < 2U; ++delta_index) {
            result->rd_partition_counts[delta_index] =
                luma_stats.rd_partition_counts[delta_index];
            result->rd_transform_counts[delta_index] =
                luma_stats.rd_transform_counts[delta_index];
        }
    }
    if (status == ENC_OK && !result->admitted) {
        /* A rejected M1 color stream must not discard the admitted AC path. */
        status = enc_ac8x8_yuv8_q_workspace_inner(
            input, qindex, ENC_AC8X8_COEFFICIENT_SEARCH_BOUNDED,
            workspace, workspace_capacity, stream, stream_capacity,
            reconstruction, &trial, 0, 0, 0, 0, &frozen, 0);
        if (status != ENC_OK) return status;
        trial.rd_qdelta_trials = result->rd_qdelta_trials;
        trial.rd_qdelta_y_preserved = result->rd_qdelta_y_preserved;
        trial.candidate_trials += result->candidate_trials;
        *result = trial;
        best_u = best_v = 0;
    }
    if (status == ENC_OK && (input->width > 64U || input->height > 64U) &&
        input->width > 8U && input->height > 8U) {
        /* Reuse the winning chroma deltas; do not overwrite M1 on rejection. */
        status = enc_ac8x8_yuv8_q_workspace_inner(
            input, qindex, search, workspace, workspace_capacity,
            stream, stream_capacity, reconstruction, &trial,
            best_u != 0 || best_v != 0, best_u, best_v, LUMA_SELECT,
            &frozen, result);
        if (status != ENC_OK) return status;
        if (trial.admitted) {
            trial.rd_broad_selected = 1;
            trial.rd_qdelta_trials = result->rd_qdelta_trials;
            trial.rd_qdelta_y_preserved = result->rd_qdelta_y_preserved;
            trial.candidate_trials += result->candidate_trials;
            *result = trial;
        } else {
            result->candidate_trials += trial.candidate_trials;
        }
    }
    if (status == ENC_OK && (input->width > 64U || input->height > 64U ||
                             has_upper_node(input->width, input->height))) {
        int first = input->width <= 64U && input->height <= 64U ? LUMA_SUPER : LUMA_TREE;
        for (int pass = first; pass <= LUMA_SUPER &&
             input->width >= 16U && input->height >= 16U; ++pass) {
            if (pass == LUMA_TREE && !result->squared_error[0]) continue;
            if (pass == LUMA_TRELLIS &&
                (!trial.admitted || search != ENC_AC8X8_COEFFICIENT_SEARCH_RD)) continue;
            if (pass >= LUMA_COMPETE && (input->width < 32U || input->height < 32U ||
                !result->squared_error[0] || search != ENC_AC8X8_COEFFICIENT_SEARCH_RD)) break;
            if (pass == LUMA_COMPETE && (input->width > 128U || input->height > 128U)) continue;
            status = enc_ac8x8_yuv8_q_workspace_inner(
                input, qindex, search, workspace, workspace_capacity,
                stream, stream_capacity, reconstruction, &trial,
                best_u != 0 || best_v != 0, best_u, best_v, pass,
                &frozen, result);
            if (status != ENC_OK) return status;
            if (pass == LUMA_TREE) result->tree = trial.tree;
            if (pass == LUMA_TRELLIS) result->tree.trellis_trials = trial.tree.trellis_trials;
            if (pass >= LUMA_COMPETE) {
                result->tree.parents32 += trial.tree.parents32;
                result->tree.trials32 += trial.tree.trials32;
                result->tree.roots64 = trial.tree.roots64;
                result->tree.halves64 = trial.tree.halves64;
                result->tree.trials64 = trial.tree.trials64;
                trial.tree.parents32 = result->tree.parents32;
                trial.tree.trials32 = result->tree.trials32;
                trial.tree.trellis_trials = result->tree.trellis_trials;
            }
            result->candidate_trials += trial.candidate_trials;
            if (trial.admitted) {
                trial.tree.selected = trial.rd_horizontal_splits || trial.rd_vertical_splits ||
                    trial.tree.large || trial.tree.uv_splits || trial.tree.changed32 || trial.tree.changed64;
                trial.rd_qdelta_trials = result->rd_qdelta_trials;
                trial.rd_qdelta_y_preserved = result->rd_qdelta_y_preserved;
                trial.candidate_trials = result->candidate_trials;
                *result = trial;
            }
        }
    }
    return status;
}
