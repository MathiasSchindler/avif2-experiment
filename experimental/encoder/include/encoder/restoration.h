#ifndef EXPERIMENTAL_ENCODER_RESTORATION_H
#define EXPERIMENTAL_ENCODER_RESTORATION_H

#include "encoder/base.h"

#define ENC_RESTORATION_MAX_UNITS (23U * 23U)

size_t enc_restore_luma(const uint8_t *source, size_t stride,
                        const uint8_t *deblocked, const uint8_t *cdef,
                        size_t width, size_t height, uint8_t *output,
                        uint8_t units[ENC_RESTORATION_MAX_UNITS],
                        uint64_t min_gain, uint64_t *gain);

#endif
