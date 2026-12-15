#include "encoder/deblock.h"

#include <stdio.h>
#include <string.h>

static int expect_u64(const char *name, uint64_t got, uint64_t want) {
    if (got != want) {
        fprintf(stderr, "%s: got %llu want %llu\n", name,
                (unsigned long long)got, (unsigned long long)want);
        return 1;
    }
    return 0;
}

static void fill_blocky(uint8_t *plane, size_t width, size_t height,
                        size_t stride) {
    size_t y;
    size_t x;
    for (y = 0; y < height; ++y) {
        for (x = 0; x < width; ++x) {
            size_t bx = x / 8U;
            size_t by = y / 8U;
            plane[y * stride + x] = (uint8_t)(((bx + by) & 1U) ? 220 : 40);
        }
    }
}

static int test_off_noop(void) {
    uint8_t plane[64];
    memset(plane, 0x55, sizeof(plane));
    if (enc_deblock_luma_off(plane, 8, 8, 8) != ENC_OK) return 1;
    return expect_u64("off keeps sample", plane[0], 0x55);
}

static int test_boundary_metric_zero(void) {
    uint8_t filtered[16 * 16];
    uint8_t source[16 * 16];
    fill_blocky(filtered, 16, 16, 16);
    memcpy(source, filtered, sizeof(source));
    return expect_u64("identical boundary sse",
        enc_deblock_boundary_sse(filtered, 16, source, 16, 16, 16, 8), 0);
}

static int test_selection_prefers_off_when_no_gain(void) {
    uint8_t source[16 * 16];
    uint8_t recon[16 * 16];
    uint8_t scratch[16 * 16];
    uint8_t levels[] = {0U, 4U, 8U};
    EncDeblockCandidate result;
    fill_blocky(source, 16, 16, 16);
    memcpy(recon, source, sizeof(source));
    if (enc_deblock_select_luma_level(source, 16, recon, 16, 16, 16, 8,
            levels, 3U, scratch, sizeof(scratch), &result) != ENC_OK) {
        return 1;
    }
    return expect_u64("off selected", result.level, 0);
}

static int test_selection_can_pick_nonzero(void) {
    uint8_t source[16 * 16];
    uint8_t recon[16 * 16];
    uint8_t scratch[16 * 16];
    uint8_t levels[] = {0U, 16U};
    EncDeblockCandidate result;
    size_t y;
    fill_blocky(source, 16, 16, 16);
    memcpy(recon, source, sizeof(source));
    /* Small artificial boundary step: filter should smooth toward source. */
    for (y = 0; y < 16; ++y) {
        recon[y * 16 + 7] = 95;
        recon[y * 16 + 8] = 115;
        source[y * 16 + 7] = 100;
        source[y * 16 + 8] = 110;
    }
    if (enc_deblock_select_luma_level(source, 16, recon, 16, 16, 16, 8,
            levels, 2U, scratch, sizeof(scratch), &result) != ENC_OK) {
        return 1;
    }
    if (result.level != 16U) {
        fprintf(stderr, "expected level 16 got %u\n", (unsigned)result.level);
        return 1;
    }
    return 0;
}

int main(void) {
    int failures = 0;
    failures += test_off_noop();
    failures += test_boundary_metric_zero();
    failures += test_selection_prefers_off_when_no_gain();
    failures += test_selection_can_pick_nonzero();
    if (failures != 0) {
        fprintf(stderr, "deblock scaffold tests failed: %d\n", failures);
        return 1;
    }
    puts("ok");
    return 0;
}
