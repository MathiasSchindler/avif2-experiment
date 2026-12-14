/* Each group of eight lanes holds one row. Four-wide chroma uses only the low four. */
#define CdefBytes CDEF_NAME(CdefBytes)
#define CdefSamples CDEF_NAME(CdefSamples)
#define CdefSigned CDEF_NAME(CdefSigned)
#define CDEF_INLINE static inline CDEF_TARGET __attribute__((always_inline))

typedef uint8_t CdefBytes __attribute__((vector_size(8 * CDEF_ROWS)));
typedef uint16_t CdefSamples __attribute__((vector_size(16 * CDEF_ROWS)));
typedef int16_t CdefSigned __attribute__((vector_size(16 * CDEF_ROWS)));

CDEF_INLINE CdefSamples CDEF_NAME(minimum)(CdefSamples a, CdefSamples b) {
    CdefSamples mask = (CdefSamples)(a < b);
    return (a & mask) | (b & ~mask);
}

CDEF_INLINE CdefSamples CDEF_NAME(maximum)(CdefSamples a, CdefSamples b) {
    CdefSamples mask = (CdefSamples)(a > b);
    return (a & mask) | (b & ~mask);
}

CDEF_INLINE CdefSigned CDEF_NAME(constrain)(CdefSamples sample, CdefSamples center,
                                           unsigned int strength, unsigned int damping,
                                           CdefSamples *low, CdefSamples *high) {
    unsigned int log = av2h_floor_log2_u32(strength);
    unsigned int shift = damping > log ? damping - log : 0U;
    CdefSamples limit = (CdefSamples){0} + (uint16_t)strength;
    CdefSamples magnitude = CDEF_NAME(maximum)(sample, center) - CDEF_NAME(minimum)(sample, center);
    CdefSamples shifted = shift < 16U ? magnitude >> shift : (CdefSamples){0};
    CdefSamples room = limit - CDEF_NAME(minimum)(limit, shifted);
    CdefSigned amount = (CdefSigned)CDEF_NAME(minimum)(magnitude, room);
    CdefSigned sign = (CdefSigned)(sample < center);
    *low = CDEF_NAME(minimum)(*low, sample);
    *high = CDEF_NAME(maximum)(*high, sample);
    return (amount ^ sign) - sign;
}

/* Fixed-size copies allow unaligned starts without reading padding or crossing a tile. */
CDEF_INLINE CdefSamples CDEF_NAME(load)(const uint8_t *src, size_t stride, unsigned int width,
                                      size_t bytes) {
    CdefSamples raw = {0};
    CdefBytes narrow = {0};
    for (unsigned int r = 0U; r < CDEF_ROWS; ++r) {
        const uint8_t *row = src + r * stride;
        if (bytes == 1U) {
            uint8_t *p = (uint8_t *)&narrow + r * 8U;
            if (width == 8U)
                __builtin_memcpy(p, row, 8U);
            else
                __builtin_memcpy(p, row, 4U);
        } else {
            uint8_t *p = (uint8_t *)&raw + r * 16U;
            if (width == 8U)
                __builtin_memcpy(p, row, 16U);
            else
                __builtin_memcpy(p, row, 8U);
        }
    }
    return bytes == 1U ? __builtin_convertvector(narrow, CdefSamples) : raw;
}

CDEF_INLINE void CDEF_NAME(store)(uint8_t *dst, size_t stride, unsigned int width, size_t bytes,
                                 CdefSamples result) {
    CdefBytes narrow = __builtin_convertvector(result, CdefBytes);
    for (unsigned int r = 0U; r < CDEF_ROWS; ++r) {
        uint8_t *row = dst + r * stride;
        if (bytes == 1U) {
            const uint8_t *p = (const uint8_t *)&narrow + r * 8U;
            if (width == 8U)
                __builtin_memcpy(row, p, 8U);
            else
                __builtin_memcpy(row, p, 4U);
        } else {
            const uint8_t *p = (const uint8_t *)&result + r * 16U;
            if (width == 8U)
                __builtin_memcpy(row, p, 16U);
            else
                __builtin_memcpy(row, p, 8U);
        }
    }
}

CDEF_INLINE void CDEF_NAME(filter)(const Av2hCdefBlock *block, const uint8_t *src, uint8_t *dst,
                                  size_t bytes) {
    size_t stride = block->src_stride * bytes;
    size_t dst_stride = block->dst_stride * bytes;
    CdefSamples ceiling = (CdefSamples){0} + block->maximum;
    for (unsigned int r = 0U; r < block->height; r += CDEF_ROWS) {
        const uint8_t *base = src + r * stride;
        CdefSamples center =
            CDEF_NAME(load)(base + 2U * (stride + bytes), stride, block->width, bytes);
        CdefSamples low = center;
        CdefSamples high = center;
        CdefSigned sum = {0};
        for (unsigned int i = 0U; i < 4U; ++i) {
            const Av2hCdefTapOffsets *tap = &block->offsets[i];
            CdefSamples primary =
                CDEF_NAME(load)(base + tap->primary * bytes, stride, block->width, bytes);
            CdefSigned p = CDEF_NAME(constrain)(primary, center, block->primary, block->damping,
                                                &low, &high);
            CdefSigned s = {0};
            for (unsigned int j = 0U; j < 2U; ++j) {
                CdefSamples secondary = CDEF_NAME(load)(base + tap->secondary[j] * bytes, stride,
                                                       block->width, bytes);
                s += CDEF_NAME(constrain)(secondary, center, block->secondary, block->damping,
                                          &low, &high);
            }
            /* At 12 bits, |sum| <= 12 * 240 + 12 * 64, well within signed 16 bits. */
            sum += p * (int16_t)block->weights[i / 2U] + s * (int16_t)(2U - i / 2U);
        }
        /* A true comparison lane is -1, the negative correction for signed rounding. */
        CdefSigned delta = (sum + 8 + (sum < 0)) >> 4;
        CdefSamples positive = (CdefSamples)(delta & (delta > 0));
        CdefSamples negative = (CdefSamples)((-delta) & (delta < 0));
        CdefSamples result = center - CDEF_NAME(minimum)(center, negative);
        result += CDEF_NAME(minimum)(~result, positive);
        if (block->primary && block->secondary)
            result = CDEF_NAME(minimum)(high, CDEF_NAME(maximum)(low, result));
        CDEF_NAME(store)(dst + r * dst_stride, dst_stride, block->width, bytes,
                         CDEF_NAME(minimum)(result, ceiling));
    }
}

static CDEF_TARGET void CDEF_NAME(filter_u8)(const Av2hCdefBlock *block, const uint8_t *src,
                                            uint8_t *dst) {
    CDEF_NAME(filter)(block, src, dst, sizeof(*src));
}

static CDEF_TARGET void CDEF_NAME(filter_u16)(const Av2hCdefBlock *block, const uint16_t *src,
                                             uint16_t *dst) {
    CDEF_NAME(filter)(block, (const uint8_t *)src, (uint8_t *)dst, sizeof(*src));
}

#undef CDEF_INLINE
#undef CdefSigned
#undef CdefSamples
#undef CdefBytes
