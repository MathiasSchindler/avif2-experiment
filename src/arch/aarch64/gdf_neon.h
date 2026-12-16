#ifndef AV2H_ARCH_AARCH64_GDF_NEON_H
#define AV2H_ARCH_AARCH64_GDF_NEON_H

#include "arch/simd.h"
#include <stdint.h>

#if AV2H_SIMD128 && defined(__aarch64__)
#define AV2H_GDF_NEON 1

typedef uint8_t Av2hGdfNeonBytes __attribute__((vector_size(4)));
typedef int16_t Av2hGdfNeonSamples __attribute__((vector_size(8)));
typedef int32_t Av2hGdfNeonSum __attribute__((vector_size(16)));

static inline Av2hGdfNeonSamples av2h_gdf_neon_samples(const uint8_t *top, const uint8_t *bottom) {
    Av2hGdfNeonBytes bytes;
    __builtin_memcpy(&bytes, top, 2U);
    __builtin_memcpy((uint8_t *)&bytes + 2U, bottom, 2U);
    return __builtin_convertvector(bytes, Av2hGdfNeonSamples);
}

static inline Av2hGdfNeonSamples av2h_gdf_neon_clamp(Av2hGdfNeonSamples samples, int16_t lo,
                                                     int16_t hi) {
    Av2hGdfNeonSamples lower = samples < lo;
    samples = (lower & lo) | (~lower & samples);
    Av2hGdfNeonSamples upper = samples > hi;
    return (upper & hi) | (~upper & samples);
}

static inline void av2h_gdf_neon_accumulate(Av2hGdfNeonSum sums[3], const uint8_t *top,
                                            const uint8_t *bottom, Av2hGdfNeonSamples center,
                                            int offset, int16_t alpha, int16_t weight0,
                                            int16_t weight1, int16_t weight2) {
    /* The scaled differences are at most 1020 in magnitude, so both taps fit in 16 bits. */
    Av2hGdfNeonSamples above = (av2h_gdf_neon_samples(top - offset, bottom - offset) - center) * 4;
    Av2hGdfNeonSamples below = (av2h_gdf_neon_samples(top + offset, bottom + offset) - center) * 4;
    above = av2h_gdf_neon_clamp(above, (int16_t)-alpha, alpha);
    below = av2h_gdf_neon_clamp(below, (int16_t)-alpha, alpha);
    Av2hGdfNeonSamples combined = av2h_gdf_neon_clamp(above + below, -512, 511);
    Av2hGdfNeonSum wide = __builtin_convertvector(combined, Av2hGdfNeonSum);
    sums[0] += wide * weight0;
    sums[1] += wide * weight1;
    sums[2] += wide * weight2;
}

#else
#define AV2H_GDF_NEON 0
#endif

#endif
