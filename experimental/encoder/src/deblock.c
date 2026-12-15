#include "encoder/deblock.h"

EncStatus enc_deblock_luma_off(
    uint8_t *plane, size_t width, size_t height, size_t stride) {
    (void)plane;
    (void)width;
    (void)height;
    (void)stride;
    return ENC_OK;
}

static uint64_t abs_diff_u64(int left, int right) {
    int value = left - right;
    return (uint64_t)(value < 0 ? -value : value);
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
