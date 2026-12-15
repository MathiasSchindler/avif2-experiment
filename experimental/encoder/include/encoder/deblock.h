#ifndef EXPERIMENTAL_ENCODER_DEBLOCK_H
#define EXPERIMENTAL_ENCODER_DEBLOCK_H

#include "encoder/base.h"

typedef struct {
    uint8_t mask;
    int delta;
    uint8_t cdef;
    int restoration;
} EncFilterParams;

enum {
    ENC_TX_WIDE = 1,
    ENC_TX_INSIDE_X = 2,
    ENC_TX_INSIDE_Y = 4,
    ENC_TX_TALL = 8
};

EncStatus enc_deblock_search(
    const uint8_t *source, size_t source_stride, uint8_t *plane,
    size_t width, size_t height, size_t stride, unsigned int qindex,
    size_t tx_size, unsigned int chroma, uint8_t *scratch, size_t capacity,
    uint64_t *sse, EncFilterParams *params, const uint8_t *tx_map);

/*
 * M3 bounded deblocking scaffold.
 *
 * "Off" is always a valid candidate. Nonzero filtering is only selected when
 * it improves the deterministic boundary/distortion objective on a bounded
 * shortlist. This scaffold does not signal filtering in the stream.
 */
typedef struct {
    uint8_t level;
    uint64_t sse;
    uint64_t boundary_error;
    int selected;
} EncDeblockCandidate;

EncStatus enc_deblock_luma_off(
    uint8_t *plane, size_t width, size_t height, size_t stride);

/* Experimental non-normative luma edge smoother (M3 scaffold). */
EncStatus enc_deblock_luma_simple(
    uint8_t *plane, size_t width, size_t height, size_t stride,
    uint8_t level);

uint64_t enc_deblock_boundary_sse(
    const uint8_t *filtered, size_t filtered_stride,
    const uint8_t *source, size_t source_stride,
    size_t width, size_t height, size_t block_size);

EncStatus enc_deblock_select_luma_level(
    const uint8_t *source, size_t source_stride,
    const uint8_t *reconstruction, size_t reconstruction_stride,
    size_t width, size_t height, size_t block_size,
    const uint8_t *levels, size_t level_count,
    uint8_t *scratch, size_t scratch_capacity,
    EncDeblockCandidate *result);

#endif
