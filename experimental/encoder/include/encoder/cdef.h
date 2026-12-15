#ifndef EXPERIMENTAL_ENCODER_CDEF_H
#define EXPERIMENTAL_ENCODER_CDEF_H

#include "encoder/base.h"

EncStatus enc_cdef_search(const uint8_t *source, size_t stride, uint8_t *plane,
                          size_t width, size_t height, uint8_t *scratch, size_t capacity,
                          uint64_t *sse, uint64_t min_gain, uint8_t *selected);

#endif
