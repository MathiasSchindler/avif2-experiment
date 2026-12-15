#include "encoder/cdef.h"

/* One strength per frame, 8-bit Y, primary taps only (AV2 7.18). */
static unsigned int direction(const uint8_t *block, size_t stride, unsigned int *variance) {
    int sums[8][15] = {{0}};
    unsigned int counts[8][15] = {{0}};
    unsigned int cost[8] = {0};
    unsigned int best = 0U;
    unsigned int y, x, d;
    for (y = 0U; y < 8U; ++y) {
        for (x = 0U; x < 8U; ++x) {
            unsigned int line[8] = {
                y + x, y + x / 2U, y, 3U + y - x / 2U,
                7U + y - x, 3U + x - y / 2U, x, x + y / 2U
            };
            int sample = block[y * stride + x] - 128;
            for (d = 0U; d < 8U; ++d) {
                sums[d][line[d]] += sample;
                ++counts[d][line[d]];
            }
        }
    }
    for (d = 0U; d < 8U; ++d) {
        for (x = 0U; x < 15U; ++x) {
            int sum = sums[d][x];
            if (counts[d][x]) cost[d] += (unsigned int)(sum * sum) * (840U / counts[d][x]);
        }
        if (cost[d] > cost[best]) best = d;
    }
    *variance = (cost[best] - cost[(best + 4U) % 8U]) >> 10U;
    return best;
}

static unsigned int log2_floor(unsigned int value) {
    unsigned int bits = 0U;
    while (value > 1U) {
        ++bits;
        value >>= 1U;
    }
    return bits;
}

static uint64_t filter_luma(const uint8_t *source, size_t stride,
                            const uint8_t *in, uint8_t *out,
                            int width, int height, unsigned int strength) {
    static const int dx[8][2] = {{1,2},{1,2},{1,2},{1,2},{1,2},{0,1},{0,0},{0,-1}};
    static const int dy[8][2] = {{-1,-2},{0,-1},{0,0},{0,1},{1,2},{1,2},{1,2},{1,2}};
    uint64_t error = 0U;
    int by, bx;
    for (by = 0; by < height; by += 8) {
        for (bx = 0; bx < width; bx += 8) {
            unsigned int variance;
            unsigned int dir = direction(in + by * width + bx, (size_t)width, &variance);
            unsigned int factor = log2_floor(variance >> 6U);
            int limit;
            int shift;
            int y, x;
            if (factor > 12U) factor = 12U;
            limit = variance ? (int)((strength * (4U + factor) + 8U) >> 4U) : 0;
            shift = 4 - (int)log2_floor((unsigned int)limit);
            for (y = by; y < by + 8; ++y) {
                for (x = bx; x < bx + 8; ++x) {
                    int value = in[y * width + x];
                    int sum = 0;
                    int k;
                    int diff;
                    for (k = 0; k < 2 && limit; ++k) {
                        int sign;
                        int weight = (limit & 1) ? 3 : k ? 2 : 4;
                        for (sign = -1; sign <= 1; sign += 2) {
                            int xx = x + sign * dx[dir][k];
                            int yy = y + sign * dy[dir][k];
                            int delta, magnitude, bound;
                            if (xx < 0 || xx >= width || yy < 0 || yy >= height) continue;
                            delta = in[yy * width + xx] - value;
                            magnitude = delta < 0 ? -delta : delta;
                            bound = limit - (magnitude >> shift);
                            if (bound <= 0) continue;
                            if (magnitude > bound) magnitude = bound;
                            sum += weight * (delta < 0 ? -magnitude : magnitude);
                        }
                    }
                    /* Primary weights sum to 12/16, so this stays in the sample hull. */
                    value += sum < 0 ? -((-sum + 8) / 16) : (sum + 8) / 16;
                    out[y * width + x] = (uint8_t)value;
                    diff = value - source[(size_t)y * stride + (size_t)x];
                    error += (uint64_t)(diff * diff);
                }
            }
        }
    }
    return error;
}

EncStatus enc_cdef_search(const uint8_t *source, size_t stride, uint8_t *plane,
                          size_t width, size_t height, uint8_t *scratch, size_t capacity,
                          uint64_t *sse, uint64_t min_gain, uint8_t *selected) {
    static const uint8_t strengths[] = {4U, 8U, 12U};
    size_t i;
    uint64_t best;
    if (!source || !plane || !scratch || !sse || !selected || !width || !height ||
        width > 1440U || height > 1440U || width % 8U || height % 8U || stride < width) {
        return ENC_INVALID_ARGUMENT;
    }
    if (capacity < width * height) return ENC_OUT_OF_SPACE;
    *selected = 0U;
    if (*sse <= min_gain) return ENC_OK;
    best = *sse - min_gain;
    for (i = 0U; i < sizeof(strengths); ++i) {
        uint64_t error = filter_luma(source, stride, plane, scratch,
                                     (int)width, (int)height, strengths[i]);
        if (error < best) {
            best = error;
            *selected = strengths[i];
        }
    }
    if (!*selected) return ENC_OK;
    *sse = filter_luma(source, stride, plane, scratch, (int)width, (int)height, *selected);
    return enc_memory_copy(plane, width * height, scratch, width * height);
}
