#ifndef AV2H_ARCH_CDEF_SIMD_H
#define AV2H_ARCH_CDEF_SIMD_H

#include "arch/simd.h"

#include <stddef.h>
#include <stdint.h>

typedef struct {
    size_t primary;
    size_t secondary[2];
} Av2hCdefTapOffsets;

#if AV2H_SIMD128
typedef struct {
    const Av2hCdefTapOffsets *offsets;
    const uint8_t *weights;
    unsigned int primary;
    unsigned int secondary;
    unsigned int damping;
    uint16_t maximum;
    uint16_t width;
    uint16_t height;
    size_t src_stride;
    size_t dst_stride;
} Av2hCdefBlock;

/* Source starts at the top-left of the two-sample halo. Strides are in samples. */
void av2h_cdef_interior_u8(const Av2hCdefBlock *block, const uint8_t *src, uint8_t *dst);
void av2h_cdef_interior_u16(const Av2hCdefBlock *block, const uint16_t *src, uint16_t *dst);
#endif

#endif
