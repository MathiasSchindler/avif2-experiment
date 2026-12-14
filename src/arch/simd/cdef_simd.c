#include "cdef_simd.h"

#include "shared/bit_math.h"

#if AV2H_SIMD128
#define CDEF_ROWS 1
#define CDEF_NAME(name) name##_128
#define CDEF_TARGET
#include "cdef_vector.inc"
#undef CDEF_TARGET
#undef CDEF_NAME
#undef CDEF_ROWS

#if AV2H_AVX2
#define CDEF_ROWS 2
#define CDEF_NAME(name) name##_256
#define CDEF_TARGET AV2H_TARGET_AVX2
#include "cdef_vector.inc"
#undef CDEF_TARGET
#undef CDEF_NAME
#undef CDEF_ROWS
#endif

void av2h_cdef_interior_u8(const Av2hCdefBlock *block, const uint8_t *src, uint8_t *dst) {
#if AV2H_AVX2
    if ((block->height & 1U) == 0U && av2h_has_avx2()) {
        filter_u8_256(block, src, dst);
        return;
    }
#endif
    filter_u8_128(block, src, dst);
}

void av2h_cdef_interior_u16(const Av2hCdefBlock *block, const uint16_t *src, uint16_t *dst) {
#if AV2H_AVX2
    if ((block->height & 1U) == 0U && av2h_has_avx2()) {
        filter_u16_256(block, src, dst);
        return;
    }
#endif
    filter_u16_128(block, src, dst);
}
#endif
