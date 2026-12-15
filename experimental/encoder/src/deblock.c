#include "encoder/deblock.h"
#include "quant.h"


EncStatus enc_deblock_luma_off(
    uint8_t *plane, size_t width, size_t height, size_t stride) {
    (void)plane;
    (void)width;
    (void)height;
    (void)stride;
    return ENC_OK;
}

static int clamp_u8(int value) {
    if (value < 0) return 0;
    if (value > 255) return 255;
    return value;
}

static uint64_t abs_diff_u64(int left, int right) {
    int value = left - right;
    return (uint64_t)(value < 0 ? -value : value);
}

static int abs_i(int v) {
    return v < 0 ? -v : v;
}

/* AV2 7.17.5, first level yielding each nonzero 8-bit side threshold. */
static int side_threshold(int level) {
    static const uint16_t first[] = {
        79, 102, 124, 138, 141, 144, 147, 150, 154, 157, 160, 163,
        167, 170, 173, 176, 180, 183, 186, 189, 192, 196, 199, 202,
        205, 209, 212, 215, 218, 221, 225, 228, 231, 234, 238, 241,
        244, 247, 250, 254, 257, 260, 263, 267, 270, 273, 276
    };
    size_t i = 0U;
    while (i < sizeof(first) / sizeof(first[0]) && first[i] <= level) ++i;
    return (int)i;
}

static int edge_width(const uint8_t *q, int step, int along, int threshold,
                      int side, int positive, int negative) {
    const uint8_t *end = q + 3 * along;
    int d[4];
    int i;
    int outer;
    int transition;
    int dist;
    for (i = 0; i < 4; ++i) {
        int k = (i - 2) * step;
        int a = q[k - step] - 2 * q[k] + q[k + step];
        int b = end[k - step] - 2 * end[k] + end[k + step];
        d[i] = (abs_i(a) + abs_i(b) + 1) / 2;
    }
    outer = d[0] > d[3] ? d[0] : d[3];
    transition = d[1] + d[2];
    if (outer > side) return 0;
    if (positive == 1) return 1;
    if (outer > side / 4 || transition > threshold * 4) return 1;
    if (outer > side / 8 || transition > threshold * 3) return 2;
    for (dist = 3; dist <= positive; ++dist) {
        int sign;
        if (dist == 5) continue;
        if (dist == 4 && transition * 16 > threshold * 45) return 3;
        if (dist == 6 && transition * 16 > threshold * 40) return 4;
        for (sign = -1; sign <= 1; sign += 2) {
            int base = sign < 0 ? -step : 0;
            int offset = sign * step;
            int a, b;
            if (sign < 0 && negative < dist) continue;
            a = q[base] - q[base + dist * offset] -
                dist * (q[base] - q[base + offset]);
            b = end[base] - end[base + dist * offset] -
                dist * (end[base] - end[base + offset]);
            if ((abs_i(a) + abs_i(b) + 1) / 2 > side * dist / 16) {
                return dist == 6 ? 4 : dist - 1;
            }
        }
    }
    return positive;
}

static int rounded_delta(int delta) {
    /* Round2 with a portable floor division for negative values. */
    return delta < -1024 ? -((-delta + 1023) / 2048) : (delta + 1024) / 2048;
}

static void filter_group(uint8_t *edge, int step, int along, int threshold,
                         int side, int positive, int negative) {
    static const int scale[] = {0, 85, 51, 37, 28, 0, 20};
    int width = edge_width(edge, step, along, threshold, side, positive, negative);
    int limit = threshold * (width == 1 ? 32 : width == 2 ? 25 : width == 6 ? 18 : 19);
    int i;
    if (!width) return;
    if (negative > width) negative = width;
    for (i = 0; i < 4; ++i) {
        uint8_t *q = edge + i * along;
        int delta = 4 * (q[-2 * step] - q[step] + 3 * (q[0] - q[-step]));
        int j;
        if (delta > limit) delta = limit;
        if (delta < -limit) delta = -limit;
        for (j = 0; j < width; ++j) {
            int k = j * step;
            q[k] = (uint8_t)clamp_u8(q[k] -
                rounded_delta(delta * scale[width] * (width - j)));
            if (j < negative) {
                q[-k - step] = (uint8_t)clamp_u8(q[-k - step] +
                    rounded_delta(delta * scale[negative] * (negative - j)));
            }
        }
    }
}

static void filter_plane(uint8_t *plane, size_t stride, size_t width, size_t height,
                         size_t tx, int chroma, int mask, int threshold, int side,
                         const uint8_t *tx_map) {
    int pass;
    int positive = tx == 8U ? 3 : 4;
    for (pass = 0; pass < 2; ++pass) {
        size_t x, y;
        if (!(mask & (1 << pass))) continue;
        size_t spacing = chroma && tx_map ? tx / 2U : tx;
        for (y = pass ? spacing : 0U; y < height; y += pass ? spacing : 4U) {
            for (x = pass ? 0U : spacing; x < width; x += pass ? 4U : spacing) {
                int span = positive;
                if (tx_map && chroma) {
                    size_t cell = y / tx * (width / tx) + x / tx;
                    size_t location = pass ? y : x;
                    uint8_t axis = pass ? ENC_PRED_HORIZONTAL : ENC_PRED_VERTICAL;
                    int half = tx_map[cell] == axis;
                    if (location % tx) {
                        if (!half) continue;
                    } else {
                        half |= tx_map[cell - (pass ? width / tx : 1U)] == axis;
                    }
                    if (half) span = tx == 8U ? 1 : 3;
                } else if (tx_map) {
                    size_t cell = y / 8U * (width / 8U) + x / 8U;
                    size_t prev = cell - (pass ? width / 8U : 1U);
                    if (tx_map[cell] & (pass ? ENC_TX_INSIDE_Y : ENC_TX_INSIDE_X)) continue;
                    unsigned int large = pass ? ENC_TX_TALL : ENC_TX_WIDE;
                    span = (tx_map[cell] & tx_map[prev] & large) ? 6 : 3;
                }
                int negative = chroma && pass && y % (tx * 4U) == 0U && span > 2 ? 2 : span;
                filter_group(plane + y * stride + x, pass ? (int)stride : 1,
                             pass ? 1 : (int)stride, threshold, side, span, negative);
            }
        }
    }
}

/*
 * Simple 4-tap edge filter (AV1-style narrow filter shape, 8-bit).
 * This is an experimental kernel for M3 scaffold/search; it is not claimed to
 * be bit-exact AV2 normative deblocking for all AV2 edge cases.
 */
static void filter4_8(uint8_t *p1, uint8_t *p0, uint8_t *q0, uint8_t *q1,
                      int lvl) {
    int P1 = *p1;
    int P0 = *p0;
    int Q0 = *q0;
    int Q1 = *q1;
    int hev_mask;
    int mask;
    int limit = lvl;
    int blimit = limit * 2 + 4;
    int thresh = lvl >> 4;
    if (lvl == 0) return;
    mask = abs_i(P1 - P0) <= limit && abs_i(Q1 - Q0) <= limit &&
           abs_i(P0 - Q0) * 2 + (abs_i(P1 - Q1) >> 1) <= blimit;
    if (!mask) return;
    hev_mask = abs_i(P1 - P0) > thresh || abs_i(Q1 - Q0) > thresh;
    if (hev_mask) {
        /* strong-ish 4-tap: smooth only p0/q0 */
        int a = 3 * (Q0 - P0) + (P1 - Q1);
        int a1 = (a + 4) >> 3;
        int a2 = (a + 3) >> 3;
        *p0 = (uint8_t)clamp_u8(P0 + a2);
        *q0 = (uint8_t)clamp_u8(Q0 - a1);
    } else {
        /* weak filter */
        int a = 3 * (Q0 - P0) + (P1 - Q1);
        int a1 = (a + 4) >> 3;
        *p0 = (uint8_t)clamp_u8(P0 + a1);
        *q0 = (uint8_t)clamp_u8(Q0 - a1);
    }
}

static void filter_edge_pair(uint8_t *a, uint8_t *b, uint8_t level) {
    /* keep old simple pair for scaffold compatibility */
    int pa = (int)*a;
    int pb = (int)*b;
    int delta = pb - pa;
    int abs_delta = delta < 0 ? -delta : delta;
    int thresh = (int)level * 2;
    if (level == 0U || abs_delta == 0 || abs_delta > thresh) return;
    {
        int adjust = delta / 4;
        if (adjust == 0) adjust = delta > 0 ? 1 : -1;
        *a = (uint8_t)clamp_u8(pa + adjust);
        *b = (uint8_t)clamp_u8(pb - adjust);
    }
}

EncStatus enc_deblock_luma_simple(
    uint8_t *plane, size_t width, size_t height, size_t stride,
    uint8_t level) {
    size_t x;
    size_t y;
    if (plane == 0 || width == 0U || height == 0U || stride < width) {
        return ENC_INVALID_ARGUMENT;
    }
    if (level == 0U) return ENC_OK;
    /* Vertical edges (horizontal filtering) */
    for (y = 0U; y < height; ++y) {
        for (x = 8U; x < width; x += 8U) {
            if (x >= 2U && x + 1U < width) {
                filter4_8(&plane[y * stride + x - 2U],
                          &plane[y * stride + x - 1U],
                          &plane[y * stride + x],
                          &plane[y * stride + x + 1U], (int)level);
            } else {
                filter_edge_pair(&plane[y * stride + x - 1U],
                                 &plane[y * stride + x], level);
            }
        }
    }
    /* Horizontal edges (vertical filtering) */
    for (y = 8U; y < height; y += 8U) {
        for (x = 0U; x < width; ++x) {
            if (y >= 2U && y + 1U < height) {
                filter4_8(&plane[(y - 2U) * stride + x],
                          &plane[(y - 1U) * stride + x],
                          &plane[y * stride + x],
                          &plane[(y + 1U) * stride + x], (int)level);
            } else {
                filter_edge_pair(&plane[(y - 1U) * stride + x],
                                 &plane[y * stride + x], level);
            }
        }
    }
    return ENC_OK;
}

uint64_t enc_deblock_boundary_sse(
    const uint8_t *filtered, size_t filtered_stride,
    const uint8_t *source, size_t source_stride,
    size_t width, size_t height, size_t block_size) {
    uint64_t error = 0U;
    size_t x;
    size_t y;
    if (filtered == 0 || source == 0 || block_size == 0U) return 0U;
    for (y = 0U; y < height; ++y) {
        for (x = block_size; x < width; x += block_size) {
            int f0 = (int)filtered[y * filtered_stride + x - 1U];
            int f1 = (int)filtered[y * filtered_stride + x];
            int s0 = (int)source[y * source_stride + x - 1U];
            int s1 = (int)source[y * source_stride + x];
            uint64_t diff = abs_diff_u64(f1 - f0, s1 - s0);
            error += diff * diff;
        }
    }
    for (y = block_size; y < height; y += block_size) {
        for (x = 0U; x < width; ++x) {
            int f0 = (int)filtered[(y - 1U) * filtered_stride + x];
            int f1 = (int)filtered[y * filtered_stride + x];
            int s0 = (int)source[(y - 1U) * source_stride + x];
            int s1 = (int)source[y * source_stride + x];
            uint64_t diff = abs_diff_u64(f1 - f0, s1 - s0);
            error += diff * diff;
        }
    }
    return error;
}

static uint64_t plane_sse(
    const uint8_t *left, size_t left_stride,
    const uint8_t *right, size_t right_stride,
    size_t width, size_t height) {
    uint64_t error = 0U;
    size_t x;
    size_t y;
    for (y = 0U; y < height; ++y) {
        for (x = 0U; x < width; ++x) {
            int diff = (int)left[y * left_stride + x] -
                       (int)right[y * right_stride + x];
            error += (uint64_t)(diff * diff);
        }
    }
    return error;
}

EncStatus enc_deblock_search(
    const uint8_t *source, size_t source_stride, uint8_t *plane,
    size_t width, size_t height, size_t stride, unsigned int qindex,
    size_t tx_size, unsigned int chroma, uint8_t *scratch, size_t capacity,
    uint64_t *sse, EncFilterParams *params, const uint8_t *tx_map) {
    static const int deltas[] = {0, -2, 2, 3};
    uint64_t best_boundary;
    int best_mask = 0;
    int best_threshold = 0;
    int best_side = 0;
    size_t index;
    if (!source || !plane || !scratch || !sse || !params || !width || !height ||
        width > 1440U || height > 1440U || stride > 1440U ||
        stride < width || source_stride < width || qindex < 1U || qindex > 255U ||
        chroma > 2U || (tx_size != 8U && !(chroma && tx_size == 16U)) ||
        width % tx_size || height % tx_size ||
        (tx_map && !chroma && tx_size != 8U)) return ENC_INVALID_ARGUMENT;
    if (capacity < width * height) return ENC_OUT_OF_SPACE;
    best_boundary = enc_deblock_boundary_sse(
        plane, stride, source, source_stride, width, height, tx_size);
    for (index = 0U; index < (chroma ? 1U : 4U); ++index) {
        int level = (int)qindex + 8 * deltas[index];
        int side = side_threshold(level);
        int threshold;
        int mask;
        if (!side) continue;
        threshold = (int)((qlookup((unsigned int)(level > 255 ? 255 : level))
                           + 4U) >> 9U);
        if (!threshold) continue;
        for (mask = chroma ? 3 : 1; mask <= 3; ++mask) {
            size_t y;
            uint64_t error, boundary;
            for (y = 0U; y < height; ++y) {
                EncStatus status = enc_memory_copy(scratch + y * width, width,
                                                   plane + y * stride, width);
                if (status != ENC_OK) return status;
            }
            filter_plane(scratch, width, width, height, tx_size, chroma,
                         mask, threshold, side, tx_map);
            error = plane_sse(scratch, width, source, source_stride, width, height);
            if (error >= *sse) continue;
            boundary = enc_deblock_boundary_sse(
                scratch, width, source, source_stride, width, height, tx_size);
            if (boundary > best_boundary) continue;
            best_boundary = boundary;
            *sse = error;
            best_mask = mask;
            best_side = side;
            best_threshold = threshold;
            if (!chroma) params->delta = deltas[index];
        }
    }
    if (best_mask) {
        filter_plane(plane, stride, width, height, tx_size, chroma, best_mask,
                     best_threshold, best_side, tx_map);
        params->mask |= (uint8_t)(chroma ? 1U << (chroma + 1U) : (unsigned int)best_mask);
    }
    return ENC_OK;
}

static int better_candidate(uint64_t sse, uint64_t boundary, uint8_t level,
                            uint64_t best_sse, uint64_t best_boundary,
                            uint8_t best_level) {
    if (sse < best_sse) return 1;
    if (sse > best_sse) return 0;
    if (boundary < best_boundary) return 1;
    if (boundary > best_boundary) return 0;
    return level < best_level;
}

EncStatus enc_deblock_select_luma_level(
    const uint8_t *source, size_t source_stride,
    const uint8_t *reconstruction, size_t reconstruction_stride,
    size_t width, size_t height, size_t block_size,
    const uint8_t *levels, size_t level_count,
    uint8_t *scratch, size_t scratch_capacity,
    EncDeblockCandidate *result) {
    size_t index;
    size_t plane_size;
    uint64_t best_sse = 0U;
    uint64_t best_boundary = 0U;
    uint8_t best_level = 0U;
    int has_best = 0;
    if (source == 0 || reconstruction == 0 || levels == 0 || result == 0 ||
        level_count == 0U || width == 0U || height == 0U || block_size == 0U) {
        return ENC_INVALID_ARGUMENT;
    }
    if (source_stride < width || reconstruction_stride < width) {
        return ENC_INVALID_ARGUMENT;
    }
    if (!enc_size_multiply(width, height, &plane_size) ||
        scratch_capacity < plane_size || scratch == 0) {
        return ENC_OUT_OF_SPACE;
    }
    for (index = 0U; index < level_count; ++index) {
        EncStatus status;
        uint8_t level = levels[index];
        uint64_t sse;
        uint64_t boundary;
        {
            size_t y;
            for (y = 0U; y < height; ++y) {
                enc_memory_copy(scratch + y * width, width,
                    reconstruction + y * reconstruction_stride, width);
            }
        }
        status = enc_deblock_luma_simple(scratch, width, height, width, level);
        if (status != ENC_OK) return status;
        sse = plane_sse(scratch, width, source, source_stride, width, height);
        boundary = enc_deblock_boundary_sse(
            scratch, width, source, source_stride, width, height, block_size);
        if (!has_best || better_candidate(sse, boundary, level,
                best_sse, best_boundary, best_level)) {
            best_sse = sse;
            best_boundary = boundary;
            best_level = level;
            has_best = 1;
        }
    }
    result->level = best_level;
    result->sse = best_sse;
    result->boundary_error = best_boundary;
    result->selected = 1;
    return ENC_OK;
}
