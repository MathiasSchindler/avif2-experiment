#include "encoder/deblock.h"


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
            uint64_t boundary = abs_diff_u64(f1, f0);
            uint64_t source_boundary = abs_diff_u64(s1, s0);
            uint64_t diff = boundary > source_boundary
                ? boundary - source_boundary
                : source_boundary - boundary;
            error += diff * diff;
        }
    }
    for (y = block_size; y < height; y += block_size) {
        for (x = 0U; x < width; ++x) {
            int f0 = (int)filtered[(y - 1U) * filtered_stride + x];
            int f1 = (int)filtered[y * filtered_stride + x];
            int s0 = (int)source[(y - 1U) * source_stride + x];
            int s1 = (int)source[y * source_stride + x];
            uint64_t boundary = abs_diff_u64(f1, f0);
            uint64_t source_boundary = abs_diff_u64(s1, s0);
            uint64_t diff = boundary > source_boundary
                ? boundary - source_boundary
                : source_boundary - boundary;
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
