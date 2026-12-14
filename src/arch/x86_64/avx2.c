#include "arch/simd.h"

#include <stdint.h>

#if AV2H_AVX2
static int detect_avx2(void) {
    unsigned int eax, ebx, ecx, edx;
    const unsigned int avx_osxsave = (1U << 28U) | (1U << 27U);
    __asm__("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(0U), "c"(0U));
    if (eax < 7U)
        return 0;
    __asm__("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(1U), "c"(0U));
    if ((ecx & avx_osxsave) != avx_osxsave)
        return 0;
    /* XGETBV is legal only after OSXSAVE; both XMM and YMM state must be enabled. */
    __asm__ volatile("xgetbv" : "=a"(eax), "=d"(edx) : "c"(0U));
    if ((eax & 6U) != 6U)
        return 0;
    __asm__("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(7U), "c"(0U));
    return (ebx & (1U << 5U)) != 0U;
}

int av2h_has_avx2(void) {
    /* Concurrent first calls may repeat the probe; no other data is published. */
    static int cached;
    int result = __atomic_load_n(&cached, __ATOMIC_RELAXED);
    if (result == 0) {
        result = detect_avx2() ? 1 : -1;
        __atomic_store_n(&cached, result, __ATOMIC_RELAXED);
    }
    return result > 0;
}
#endif
