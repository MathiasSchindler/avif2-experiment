#ifndef AV2H_ARCH_SIMD_H
#define AV2H_ARCH_SIMD_H

/* The vector kernels require vector_size and __builtin_convertvector. */
#if !defined(AV2H_DISABLE_SIMD) && (defined(__clang__) || (defined(__GNUC__) && __GNUC__ >= 9)) && \
    ((defined(__x86_64__) && defined(__SSE2__)) || (defined(__aarch64__) && defined(__ARM_NEON)))
#define AV2H_SIMD128 1
#else
#define AV2H_SIMD128 0
#endif

#if AV2H_SIMD128 && defined(__x86_64__) && !defined(AV2H_DISABLE_AVX2)
#define AV2H_AVX2 1
#define AV2H_TARGET_AVX2 __attribute__((target("avx2")))
#define AV2H_MULTIVERSION_INLINE inline __attribute__((always_inline))
#else
#define AV2H_AVX2 0
#define AV2H_MULTIVERSION_INLINE
#endif

#if AV2H_AVX2
int av2h_has_avx2(void);
#endif

#endif
