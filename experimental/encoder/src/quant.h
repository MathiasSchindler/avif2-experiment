#ifndef EXPERIMENTAL_ENCODER_QUANT_H
#define EXPERIMENTAL_ENCODER_QUANT_H

#include "encoder/base.h"

static inline uint32_t qlookup(unsigned int qindex) {
    static const uint16_t ac[25U] = {
        64U, 40U, 41U, 43U, 44U, 45U, 47U, 48U, 49U, 51U, 52U, 54U, 55U,
        57U, 59U, 60U, 62U, 64U, 66U, 68U, 70U, 72U, 74U, 76U, 78U
    };
    if (qindex < 25U) return ac[qindex];
    return (uint32_t)ac[((qindex - 1U) % 24U) + 1U] << ((qindex - 1U) / 24U);
}

#endif
