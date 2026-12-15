#include "encoder/restoration.h"

/* AV2 7.20.2: a stripe reads the two rows outside it before CDEF. */
static int vertical(const uint8_t *deblocked, const uint8_t *cdef,
                    int w, int h, int x, int y, int dy) {
    int row = y + dy;
    if (row < 0) row = 0;
    if (row >= h) row = h - 1;
    return ((row + 8) / 64 == (y + 8) / 64 ? cdef : deblocked)[row * w + x];
}

static int horizontal(const uint8_t *row, int width, int x) {
    return row[x < 0 ? 0 : x >= width ? width - 1 : x];
}

size_t enc_restore_luma(const uint8_t *source, size_t stride,
                        const uint8_t *deblocked, const uint8_t *cdef,
                        size_t width, size_t height, uint8_t *output,
                        uint8_t units[ENC_RESTORATION_MAX_UNITS],
                        uint64_t min_gain, uint64_t *gain) {
    int w = (int)width, h = (int)height;
    int columns = (w + 32) / 64, rows = (h + 32) / 64;
    int r, c;
    size_t selected = 0U;
    *gain = 0U;
    for (r = 0; r < rows; ++r) {
        int top = r ? r * 64 - 8 : 0;
        int bottom = r + 1 == rows ? h : top + (r ? 64 : 56);
        for (c = 0; c < columns; ++c) {
            int left = c * 64;
            int right = c + 1 == columns ? w : left + 64;
            int x, y;
            uint64_t off = 0U, on = 0U;
            for (y = top; y < bottom; ++y) {
                const uint8_t *row = cdef + y * w;
                for (x = left; x < right; ++x) {
                    int sample = source[(size_t)y * stride + (size_t)x];
                    int d = sample - row[x];
                    /* Merged initial Wiener bank: axis pairs 8,8,2,2. */
                    int sum = 88 * row[x];
                    int k;
                    off += (uint64_t)(d * d);
                    for (k = 1; k <= 2; ++k) {
                        sum += (k == 1 ? 8 : 2) * (
                            horizontal(row, w, x - k) + horizontal(row, w, x + k) +
                            vertical(deblocked, cdef, w, h, x, y, -k) +
                            vertical(deblocked, cdef, w, h, x, y, k));
                    }
                    output[y * w + x] = (uint8_t)((sum + 64) >> 7);
                    d = sample - output[y * w + x];
                    on += (uint64_t)(d * d);
                }
            }
            units[r * columns + c] = off > on + min_gain;
            if (units[r * columns + c]) {
                ++selected;
                *gain += off - on;
            } else {
                for (y = top; y < bottom; ++y) {
                    for (x = left; x < right; ++x) output[y * w + x] = cdef[y * w + x];
                }
            }
        }
    }
    return selected;
}
