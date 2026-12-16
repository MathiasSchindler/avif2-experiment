#include "internal/reconstruct_modules.h"

#include "arch/simd.h"
#include "internal/decode_diagnostics.h"
#include "internal/sample_math.h"

#include <stddef.h>

#define RECON_TX_4X4 0
#define RECON_TX_8X8 1
#define RECON_TX_16X16 2
#define RECON_TX_32X32 3
#define RECON_TX_64X64 4
#define RECON_TX_4X8 5
#define RECON_TX_8X4 6
#define RECON_TX_8X16 7
#define RECON_TX_16X8 8
#define RECON_TX_16X32 9
#define RECON_TX_32X64 11
#define RECON_TX_32X16 10
#define RECON_TX_64X32 12
#define RECON_TX_4X16 13
#define RECON_TX_16X4 14
#define RECON_TX_16X64 17
#define RECON_TX_32X8 16
#define RECON_TX_8X32 15
#define RECON_TX_64X16 18
#define RECON_TX_4X32 19
#define RECON_TX_32X4 20
#define RECON_TX_8X64 21
#define RECON_TX_64X8 22
#define RECON_TX_4X64 23
#define RECON_TX_64X4 24

typedef enum {
    RECON_1D_DCT,
    RECON_1D_ADST,
    RECON_1D_FLIPADST,
    RECON_1D_IDENTITY,
    RECON_1D_NONE
} Av2hRecon1dKind;

typedef void (*ReconTransform1d)(const int32_t *, int32_t *, Av2hRecon1dKind, uint16_t, uint8_t,
                                 uint8_t, uint8_t);

typedef struct {
    uint16_t output_width;
    uint16_t output_height;
    uint16_t coeff_width;
    uint16_t coeff_height;
    uint8_t row_shift;
    uint8_t column_shift;
    Av2hRecon1dKind row_kind;
    Av2hRecon1dKind column_kind;
    uint8_t scale_before_secondary;
} Av2hInverseTransformPlan;

/* clang-format off */
static const int8_t dct4[4U][4U] = {
    { 64, 64, 64, 64 },
    { 83, 35, -35, -83 },
    { 64, -64, -64, 64 },
    { 35, -83, 83, -35 }
};

static const int8_t adst4[4U][4U] = {
    { 18, 50, 75, 89 },
    { 50, 89, 18, -75 },
    { 75, 18, -89, 50 },
    { 89, -75, 50, -18 }
};

static const int8_t adst8[8U][8U] = {
    { 11, 28, 44, 58, 70, 79, 86, 89 },
    { 34, 74, 89, 76, 39, -12, -58, -86 },
    { 54, 89, 48, -34, -87, -66, 12, 79 },
    { 71, 68, -41, -86, 1, 87, 38, -70 },
    { 84, 17, -89, 10, 86, -35, -75, 58 },
    { 88, -44, -44, 88, -44, -44, 88, -44 },
    { 79, -83, 50, 6, -59, 86, -74, 29 },
    { 50, -69, 81, -84, 78, -62, 40, -14 }
};

static const int8_t dct8[8U][8U] = {
    { 64, 64, 64, 64, 64, 64, 64, 64 },
    { 89, 75, 50, 18, -18, -50, -75, -89 },
    { 83, 35, -35, -83, -83, -35, 35, 83 },
    { 75, -18, -89, -50, 50, 89, 18, -75 },
    { 64, -64, -64, 64, 64, -64, -64, 64 },
    { 50, -89, 18, 75, -75, -18, 89, -50 },
    { 35, -83, 83, -35, -35, 83, -83, 35 },
    { 18, -50, 75, -89, 89, -75, 50, -18 }
};

static const uint8_t dct16_frequency[] = {
    0U, 1U, 2U, 3U, 4U, 5U, 6U, 7U,
    8U, 9U, 10U, 11U, 12U, 13U, 14U, 15U
};
static const int8_t dct16[16][16] = {
        { 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64 },
        { 90, 87, 80, 70, 57, 43, 26, 9,
            -9, -26, -43, -57, -70, -80, -87, -90 },
        { 89, 75, 50, 18, -18, -50, -75, -89,
            -89, -75, -50, -18, 18, 50, 75, 89 },
        { 87, 57, 9, -43, -80, -90, -70, -26,
            26, 70, 90, 80, 43, -9, -57, -87 },
        { 83, 35, -35, -83, -83, -35, 35, 83,
            83, 35, -35, -83, -83, -35, 35, 83 },
        { 80, 9, -70, -87, -26, 57, 90, 43,
            -43, -90, -57, 26, 87, 70, -9, -80 },
        { 75, -18, -89, -50, 50, 89, 18, -75,
            -75, 18, 89, 50, -50, -89, -18, 75 },
        { 70, -43, -87, 9, 90, 26, -80, -57,
            57, 80, -26, -90, -9, 87, 43, -70 },
        { 64, -64, -64, 64, 64, -64, -64, 64,
            64, -64, -64, 64, 64, -64, -64, 64 },
        { 57, -80, -26, 90, -9, -87, 43, 70,
            -70, -43, 87, 9, -90, 26, 80, -57 },
        { 50, -89, 18, 75, -75, -18, 89, -50,
            -50, 89, -18, -75, 75, 18, -89, 50 },
        { 43, -90, 57, 26, -87, 70, 9, -80,
            80, -9, -70, 87, -26, -57, 90, -43 },
        { 35, -83, 83, -35, -35, 83, -83, 35,
            35, -83, 83, -35, -35, 83, -83, 35 },
        { 26, -70, 90, -80, 43, 9, -57, 87,
            -87, 57, -9, -43, 80, -90, 70, -26 },
        { 18, -50, 75, -89, 89, -75, 50, -18,
            -18, 50, -75, 89, -89, 75, -50, 18 },
        { 9, -26, 43, -57, 70, -80, 87, -90,
            90, -87, 80, -70, 57, -43, 26, -9 }
};

static const int8_t adst16[16][16] = {
        { 8, 17, 25, 33, 41, 48, 55, 62,
            67, 73, 77, 81, 84, 87, 88, 89 },
        { 25, 48, 67, 81, 88, 88, 81, 67,
            48, 25, 0, -25, -48, -67, -81, -88 },
        { 41, 73, 88, 84, 62, 25, -17, -55,
            -81, -89, -77, -48, -8, 33, 67, 87 },
        { 55, 87, 81, 41, -17, -67, -89, -73,
            -25, 33, 77, 88, 62, 8, -48, -84 },
        { 67, 88, 48, -25, -81, -81, -25, 48,
            88, 67, 0, -67, -88, -48, 25, 81 },
        { 77, 77, 0, -77, -77, 0, 77, 77,
            0, -77, -77, 0, 77, 77, 0, -77 },
        { 84, 55, -48, -87, -8, 81, 62, -41,
            -88, -17, 77, 67, -33, -89, -25, 73 },
        { 88, 25, -81, -48, 67, 67, -48, -81,
            25, 88, 0, -88, -25, 81, 48, -67 },
        { 89, -8, -88, 17, 87, -25, -84, 33,
            81, -41, -77, 48, 73, -55, -67, 62 },
        { 87, -41, -67, 73, 33, -88, 8, 84,
            -48, -62, 77, 25, -89, 17, 81, -55 },
        { 81, -67, -25, 88, -48, -48, 88, -25,
            -67, 81, 0, -81, 67, 25, -88, 48 },
        { 73, -84, 25, 55, -89, 48, 33, -87,
            67, 8, -77, 81, -17, -62, 88, -41 },
        { 62, -89, 67, -8, -55, 88, -73, 17,
            48, -87, 77, -25, -41, 84, -81, 33 },
        { 48, -81, 88, -67, 25, 25, -67, 88,
            -81, 48, 0, -48, 81, -88, 67, -25 },
        { 33, -62, 81, -89, 84, -67, 41, -8,
            -25, 55, -77, 88, -87, 73, -48, 17 },
        { 17, -33, 48, -62, 73, -81, 87, -89,
            88, -84, 77, -67, 55, -41, 25, -8 }
};

static const uint8_t dct32_frequency[] = {
    0U, 1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U, 9U, 10U, 11U,
    12U, 13U, 14U, 15U, 16U, 17U, 18U, 19U, 20U, 21U, 22U, 23U,
    24U, 25U, 26U, 27U, 28U, 29U, 30U, 31U
};
static const int8_t dct32[32][32] = {
    {
        64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64,
        64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64
    },
    {
        90, 90, 88, 85, 82, 78, 73, 67, 61, 54, 47, 39, 30, 22, 13, 4,
        -4, -13, -22, -30, -39, -47, -54, -61, -67, -73, -78, -82, -85, -88, -90, -90
    },
    {
        90, 87, 80, 70, 57, 43, 26, 9, -9, -26, -43, -57, -70, -80, -87, -90,
        -90, -87, -80, -70, -57, -43, -26, -9, 9, 26, 43, 57, 70, 80, 87, 90
    },
    {
        90, 82, 67, 47, 22, -4, -30, -54, -73, -85, -90, -88, -78, -61, -39, -13,
        13, 39, 61, 78, 88, 90, 85, 73, 54, 30, 4, -22, -47, -67, -82, -90
    },
    {
        89, 75, 50, 18, -18, -50, -75, -89, -89, -75, -50, -18, 18, 50, 75, 89,
        89, 75, 50, 18, -18, -50, -75, -89, -89, -75, -50, -18, 18, 50, 75, 89
    },
    {
        88, 67, 30, -13, -54, -82, -90, -78, -47, -4, 39, 73, 90, 85, 61, 22,
        -22, -61, -85, -90, -73, -39, 4, 47, 78, 90, 82, 54, 13, -30, -67, -88
    },
    {
        87, 57, 9, -43, -80, -90, -70, -26, 26, 70, 90, 80, 43, -9, -57, -87,
        -87, -57, -9, 43, 80, 90, 70, 26, -26, -70, -90, -80, -43, 9, 57, 87
    },
    {
        85, 47, -13, -67, -90, -73, -22, 39, 82, 88, 54, -4, -61, -90, -78, -30,
        30, 78, 90, 61, 4, -54, -88, -82, -39, 22, 73, 90, 67, 13, -47, -85
    },
    {
        83, 35, -35, -83, -83, -35, 35, 83, 83, 35, -35, -83, -83, -35, 35, 83,
        83, 35, -35, -83, -83, -35, 35, 83, 83, 35, -35, -83, -83, -35, 35, 83
    },
    {
        82, 22, -54, -90, -61, 13, 78, 85, 30, -47, -90, -67, 4, 73, 88, 39,
        -39, -88, -73, -4, 67, 90, 47, -30, -85, -78, -13, 61, 90, 54, -22, -82
    },
    {
        80, 9, -70, -87, -26, 57, 90, 43, -43, -90, -57, 26, 87, 70, -9, -80,
        -80, -9, 70, 87, 26, -57, -90, -43, 43, 90, 57, -26, -87, -70, 9, 80
    },
    {
        78, -4, -82, -73, 13, 85, 67, -22, -88, -61, 30, 90, 54, -39, -90, -47,
        47, 90, 39, -54, -90, -30, 61, 88, 22, -67, -85, -13, 73, 82, 4, -78
    },
    {
        75, -18, -89, -50, 50, 89, 18, -75, -75, 18, 89, 50, -50, -89, -18, 75,
        75, -18, -89, -50, 50, 89, 18, -75, -75, 18, 89, 50, -50, -89, -18, 75
    },
    {
        73, -30, -90, -22, 78, 67, -39, -90, -13, 82, 61, -47, -88, -4, 85, 54,
        -54, -85, 4, 88, 47, -61, -82, 13, 90, 39, -67, -78, 22, 90, 30, -73
    },
    {
        70, -43, -87, 9, 90, 26, -80, -57, 57, 80, -26, -90, -9, 87, 43, -70,
        -70, 43, 87, -9, -90, -26, 80, 57, -57, -80, 26, 90, 9, -87, -43, 70
    },
    {
        67, -54, -78, 39, 85, -22, -90, 4, 90, 13, -88, -30, 82, 47, -73, -61,
        61, 73, -47, -82, 30, 88, -13, -90, -4, 90, 22, -85, -39, 78, 54, -67
    },
    {
        64, -64, -64, 64, 64, -64, -64, 64, 64, -64, -64, 64, 64, -64, -64, 64,
        64, -64, -64, 64, 64, -64, -64, 64, 64, -64, -64, 64, 64, -64, -64, 64
    },
    {
        61, -73, -47, 82, 30, -88, -13, 90, -4, -90, 22, 85, -39, -78, 54, 67,
        -67, -54, 78, 39, -85, -22, 90, 4, -90, 13, 88, -30, -82, 47, 73, -61
    },
    {
        57, -80, -26, 90, -9, -87, 43, 70, -70, -43, 87, 9, -90, 26, 80, -57,
        -57, 80, 26, -90, 9, 87, -43, -70, 70, 43, -87, -9, 90, -26, -80, 57
    },
    {
        54, -85, -4, 88, -47, -61, 82, 13, -90, 39, 67, -78, -22, 90, -30, -73,
        73, 30, -90, 22, 78, -67, -39, 90, -13, -82, 61, 47, -88, 4, 85, -54
    },
    {
        50, -89, 18, 75, -75, -18, 89, -50, -50, 89, -18, -75, 75, 18, -89, 50,
        50, -89, 18, 75, -75, -18, 89, -50, -50, 89, -18, -75, 75, 18, -89, 50
    },
    {
        47, -90, 39, 54, -90, 30, 61, -88, 22, 67, -85, 13, 73, -82, 4, 78,
        -78, -4, 82, -73, -13, 85, -67, -22, 88, -61, -30, 90, -54, -39, 90, -47
    },
    {
        43, -90, 57, 26, -87, 70, 9, -80, 80, -9, -70, 87, -26, -57, 90, -43,
        -43, 90, -57, -26, 87, -70, -9, 80, -80, 9, 70, -87, 26, 57, -90, 43
    },
    {
        39, -88, 73, -4, -67, 90, -47, -30, 85, -78, 13, 61, -90, 54, 22, -82,
        82, -22, -54, 90, -61, -13, 78, -85, 30, 47, -90, 67, 4, -73, 88, -39
    },
    {
        35, -83, 83, -35, -35, 83, -83, 35, 35, -83, 83, -35, -35, 83, -83, 35,
        35, -83, 83, -35, -35, 83, -83, 35, 35, -83, 83, -35, -35, 83, -83, 35
    },
    {
        30, -78, 90, -61, 4, 54, -88, 82, -39, -22, 73, -90, 67, -13, -47, 85,
        -85, 47, 13, -67, 90, -73, 22, 39, -82, 88, -54, -4, 61, -90, 78, -30
    },
    {
        26, -70, 90, -80, 43, 9, -57, 87, -87, 57, -9, -43, 80, -90, 70, -26,
        -26, 70, -90, 80, -43, -9, 57, -87, 87, -57, 9, 43, -80, 90, -70, 26
    },
    {
        22, -61, 85, -90, 73, -39, -4, 47, -78, 90, -82, 54, -13, -30, 67, -88,
        88, -67, 30, 13, -54, 82, -90, 78, -47, 4, 39, -73, 90, -85, 61, -22
    },
    {
        18, -50, 75, -89, 89, -75, 50, -18, -18, 50, -75, 89, -89, 75, -50, 18,
        18, -50, 75, -89, 89, -75, 50, -18, -18, 50, -75, 89, -89, 75, -50, 18
    },
    {
        13, -39, 61, -78, 88, -90, 85, -73, 54, -30, 4, 22, -47, 67, -82, 90,
        -90, 82, -67, 47, -22, -4, 30, -54, 73, -85, 90, -88, 78, -61, 39, -13
    },
    {
        9, -26, 43, -57, 70, -80, 87, -90, 90, -87, 80, -70, 57, -43, 26, -9,
        -9, 26, -43, 57, -70, 80, -87, 90, -90, 87, -80, 70, -57, 43, -26, 9
    },
    {
        4, -13, 22, -30, 39, -47, 54, -61, 67, -73, 78, -82, 85, -88, 90, -90,
        90, -90, 88, -85, 82, -78, 73, -67, 61, -54, 47, -39, 30, -22, 13, -4
    }
};

/* clang-format on */

static Av2hStatus inverse_transform_samples(
    Av2hDecodeDiagnostics *diagnostics, const Av2hLeafMode *mode, const Av2hCoeffPrefix *prefix,
    const Av2hTransformType *transform, const Av2hCoeffBlock *coefficients,
    const uint8_t *predictor, size_t predictor_stride_samples, Av2hReconstructionScratch *scratch,
    Av2hBlockReconstruction *reconstruction, const Av2hInverseTransformPlan *plan,
    uint8_t first_stage, const Av2hSampleDomain *domain);

static Av2hStatus inverse_transform_samples_u16(
    Av2hDecodeDiagnostics *diagnostics, const Av2hLeafMode *mode, const Av2hCoeffPrefix *prefix,
    const Av2hTransformType *transform, const Av2hCoeffBlock *coefficients,
    const uint16_t *predictor, size_t predictor_stride_samples,
    Av2hReconstructionScratchU16 *scratch, Av2hBlockReconstructionU16 *reconstruction,
    const Av2hInverseTransformPlan *plan, uint8_t first_stage, const Av2hSampleDomain *domain);

static int32_t identity_scale(uint16_t size) {
    return size == 4U ? 128 : size == 8U ? 181 : size == 16U ? 256 : 362;
}

static Av2hStatus matrix_value(uint16_t size, uint16_t frequency, uint16_t output, int32_t *value) {
    size_t index;
    if (size == 4U) {
        *value = dct4[frequency][output];
        return AV2H_OK;
    }
    if (size == 8U) {
        *value = dct8[frequency][output];
        return AV2H_OK;
    }
    if (size == 16U) {
        for (index = 0U; index < sizeof(dct16_frequency) / sizeof(dct16_frequency[0]); ++index) {
            if (dct16_frequency[index] == frequency) {
                *value = dct16[index][output];
                return AV2H_OK;
            }
        }
        return AV2H_UNSUPPORTED;
    }
    if (size == 32U) {
        for (index = 0U; index < sizeof(dct32_frequency) / sizeof(dct32_frequency[0]); ++index) {
            if (dct32_frequency[index] == frequency) {
                *value = dct32[index][output];
                return AV2H_OK;
            }
        }
        return AV2H_UNSUPPORTED;
    }
    return AV2H_UNSUPPORTED;
}

static Av2hStatus flip_adst_matrix_value(uint16_t size, uint16_t frequency, uint16_t output,
                                         int32_t *value) {
    if (size == 4U) {
        *value = adst4[frequency][size - output - 1U];
        if ((frequency & 1U) != 0U)
            *value = -*value;
        return AV2H_OK;
    }
    if (size == 8U) {
        *value = adst8[frequency][size - output - 1U];
        return AV2H_OK;
    }
    if (size == 16U) {
        *value = adst16[frequency][size - output - 1U];
        if ((frequency & 1U) != 0U)
            *value = -*value;
        return AV2H_OK;
    }
    return AV2H_UNSUPPORTED;
}

Av2hStatus av2h_inverse_rows(const int32_t *input, int32_t *transposed, uint16_t width,
                             uint16_t height, uint8_t shift, uint8_t identity, uint8_t adst,
                             uint8_t flip_adst) {
    uint16_t row;
    uint16_t output;
    uint16_t frequency;
    for (row = 0U; row < height; ++row) {
        for (output = 0U; output < width; ++output) {
            int64_t sum = 0;
            if (identity) {
                sum = (int64_t)input[(size_t)row * width + output] * identity_scale(width);
            } else if (adst) {
                if (width == 4U) {
                    for (frequency = 0U; frequency < width; ++frequency) {
                        sum += (int64_t)input[(size_t)row * width + frequency] *
                               adst4[frequency][output];
                    }
                } else if (width == 8U) {
                    for (frequency = 0U; frequency < width; ++frequency) {
                        sum += (int64_t)input[(size_t)row * width + frequency] *
                               adst8[frequency][output];
                    }
                } else if (width == 16U) {
                    for (frequency = 0U; frequency < width; ++frequency) {
                        sum += (int64_t)input[(size_t)row * width + frequency] *
                               adst16[frequency][output];
                    }
                } else {
                    return AV2H_UNSUPPORTED;
                }
            } else {
                for (frequency = 0U; frequency < width; ++frequency) {
                    int32_t source = input[(size_t)row * width + frequency];
                    int32_t matrix;
                    Av2hStatus status;
                    if (source == 0)
                        continue;
                    status = flip_adst ? flip_adst_matrix_value(width, frequency, output, &matrix)
                                       : matrix_value(width, frequency, output, &matrix);
                    if (status != AV2H_OK)
                        return status;
                    sum += (int64_t)source * matrix;
                }
            }
            transposed[(size_t)output * height + row] =
                av2h_sample_clamp(av2h_sample_round_pow2(sum, shift), -32768, 32767);
        }
    }
    return AV2H_OK;
}

Av2hStatus av2h_inverse_columns(const int32_t *transposed, int32_t *output_block, uint16_t width,
                                uint16_t height, uint8_t shift, uint8_t identity, uint8_t adst,
                                uint8_t flip_adst) {
    uint16_t column;
    uint16_t output;
    uint16_t frequency;
    for (column = 0U; column < width; ++column) {
        for (output = 0U; output < height; ++output) {
            int64_t sum = 0;
            if (identity) {
                sum =
                    (int64_t)transposed[(size_t)column * height + output] * identity_scale(height);
            }
            for (frequency = 0U; !identity && frequency < height; ++frequency) {
                int32_t source = transposed[(size_t)column * height + frequency];
                int32_t matrix;
                Av2hStatus status;
                if (source == 0)
                    continue;
                if (adst) {
                    if (height == 4U) {
                        matrix = adst4[frequency][output];
                    } else if (height == 8U) {
                        matrix = adst8[frequency][output];
                    } else if (height == 16U) {
                        matrix = adst16[frequency][output];
                    } else {
                        return AV2H_UNSUPPORTED;
                    }
                    status = AV2H_OK;
                } else {
                    status = flip_adst ? flip_adst_matrix_value(height, frequency, output, &matrix)
                                       : matrix_value(height, frequency, output, &matrix);
                }
                if (status != AV2H_OK)
                    return status;
                sum += (int64_t)source * matrix;
            }
            output_block[(size_t)output * width + column] =
                av2h_sample_clamp(av2h_sample_round_pow2(sum, shift), -256, 255);
        }
    }
    return AV2H_OK;
}

/*
 * Dimension-parametrized reconstruction kernel shared by the Emerald Q208
 * luma blocks.  It implements the AV2 2D inverse transform (spec 7.15.4)
 * directly on adjusted coefficient dimensions (each clamped to 32), then
 * expands the residual to the full output geometry by sample duplication
 * for the 64-wide/64-tall transforms.  Row/column transform kinds are
 * derived from the transform type and shifts from the transform size, so
 * this branch never depends on transform-size enum names that are still
 * being introduced by the parallel geometry work.
 */

/*
 * Transform size integer values fixed by the AV2 bitstream format.  Some
 * are not yet named in coeff.h; use the raw values so the kernel stays
 * independent of the parallel geometry branch.
 */

static Av2hStatus recon_geometry(uint8_t tx_size, uint16_t *output_width, uint16_t *output_height,
                                 uint8_t *row_shift, uint8_t *column_shift) {
    switch (tx_size) {
    case RECON_TX_4X4:
        *output_width = 4U;
        *output_height = 4U;
        *row_shift = 7U;
        *column_shift = 10U;
        return AV2H_OK;
    case RECON_TX_4X8:
        *output_width = 4U;
        *output_height = 8U;
        *row_shift = 7U;
        *column_shift = 10U;
        return AV2H_OK;
    case RECON_TX_8X8:
        *output_width = 8U;
        *output_height = 8U;
        *row_shift = 7U;
        *column_shift = 11U;
        return AV2H_OK;
    case RECON_TX_8X4:
        *output_width = 8U;
        *output_height = 4U;
        *row_shift = 7U;
        *column_shift = 10U;
        return AV2H_OK;
    case RECON_TX_16X16:
        *output_width = 16U;
        *output_height = 16U;
        *row_shift = 6U;
        *column_shift = 13U;
        return AV2H_OK;
    case RECON_TX_32X32:
        *output_width = 32U;
        *output_height = 32U;
        *row_shift = 6U;
        *column_shift = 13U;
        return AV2H_OK;
    case RECON_TX_64X64:
        *output_width = 64U;
        *output_height = 64U;
        *row_shift = 6U;
        *column_shift = 13U;
        return AV2H_OK;
    case RECON_TX_8X16:
        *output_width = 8U;
        *output_height = 16U;
        *row_shift = 7U;
        *column_shift = 11U;
        return AV2H_OK;
    case RECON_TX_16X8:
        *output_width = 16U;
        *output_height = 8U;
        *row_shift = 7U;
        *column_shift = 11U;
        return AV2H_OK;
    case RECON_TX_16X4:
        *output_width = 16U;
        *output_height = 4U;
        *row_shift = 6U;
        *column_shift = 12U;
        return AV2H_OK;
    case RECON_TX_4X16:
        *output_width = 4U;
        *output_height = 16U;
        *row_shift = 6U;
        *column_shift = 12U;
        return AV2H_OK;
    case RECON_TX_32X8:
        *output_width = 32U;
        *output_height = 8U;
        *row_shift = 6U;
        *column_shift = 13U;
        return AV2H_OK;
    case RECON_TX_32X4:
        *output_width = 32U;
        *output_height = 4U;
        *row_shift = 7U;
        *column_shift = 11U;
        return AV2H_OK;
    case RECON_TX_64X16:
        *output_width = 64U;
        *output_height = 16U;
        *row_shift = 6U;
        *column_shift = 13U;
        return AV2H_OK;
    case RECON_TX_4X32:
        *output_width = 4U;
        *output_height = 32U;
        *row_shift = 7U;
        *column_shift = 11U;
        return AV2H_OK;
    case RECON_TX_32X16:
        *output_width = 32U;
        *output_height = 16U;
        *row_shift = 6U;
        *column_shift = 12U;
        return AV2H_OK;
    case RECON_TX_16X32:
        *output_width = 16U;
        *output_height = 32U;
        *row_shift = 6U;
        *column_shift = 12U;
        return AV2H_OK;
    case RECON_TX_64X32:
        *output_width = 64U;
        *output_height = 32U;
        *row_shift = 6U;
        *column_shift = 12U;
        return AV2H_OK;
    case RECON_TX_16X64:
        *output_width = 16U;
        *output_height = 64U;
        *row_shift = 6U;
        *column_shift = 13U;
        return AV2H_OK;
    case RECON_TX_8X64:
        *output_width = 8U;
        *output_height = 64U;
        *row_shift = 6U;
        *column_shift = 12U;
        return AV2H_OK;
    case RECON_TX_4X64:
        *output_width = 4U;
        *output_height = 64U;
        *row_shift = 6U;
        *column_shift = 13U;
        return AV2H_OK;
    case RECON_TX_64X4:
        *output_width = 64U;
        *output_height = 4U;
        *row_shift = 6U;
        *column_shift = 13U;
        return AV2H_OK;
    case RECON_TX_64X8:
        *output_width = 64U;
        *output_height = 8U;
        *row_shift = 6U;
        *column_shift = 12U;
        return AV2H_OK;
    case RECON_TX_8X32:
        *output_width = 8U;
        *output_height = 32U;
        *row_shift = 6U;
        *column_shift = 13U;
        return AV2H_OK;
    case RECON_TX_32X64:
        *output_width = 32U;
        *output_height = 64U;
        *row_shift = 6U;
        *column_shift = 12U;
        return AV2H_OK;
    default:
        return AV2H_UNSUPPORTED;
    }
}

static Av2hStatus recon_transform_kinds(uint8_t primary_type, Av2hRecon1dKind *row_kind,
                                        Av2hRecon1dKind *column_kind) {
    switch (primary_type) {
    case AV2H_TX_DCT_DCT:
        *row_kind = RECON_1D_DCT;
        *column_kind = RECON_1D_DCT;
        return AV2H_OK;
    case AV2H_TX_ADST_DCT:
        *row_kind = RECON_1D_DCT;
        *column_kind = RECON_1D_ADST;
        return AV2H_OK;
    case AV2H_TX_DCT_ADST:
        *row_kind = RECON_1D_ADST;
        *column_kind = RECON_1D_DCT;
        return AV2H_OK;
    case AV2H_TX_DCT_FLIPADST:
        *row_kind = RECON_1D_FLIPADST;
        *column_kind = RECON_1D_DCT;
        return AV2H_OK;
    case AV2H_TX_FLIPADST_DCT:
        *row_kind = RECON_1D_DCT;
        *column_kind = RECON_1D_FLIPADST;
        return AV2H_OK;
    case AV2H_TX_ADST_ADST:
        *row_kind = RECON_1D_ADST;
        *column_kind = RECON_1D_ADST;
        return AV2H_OK;
    case AV2H_TX_FLIPADST_FLIPADST:
        *row_kind = RECON_1D_FLIPADST;
        *column_kind = RECON_1D_FLIPADST;
        return AV2H_OK;
    case AV2H_TX_FLIPADST_ADST:
        *row_kind = RECON_1D_ADST;
        *column_kind = RECON_1D_FLIPADST;
        return AV2H_OK;
    case AV2H_TX_ADST_FLIPADST:
        *row_kind = RECON_1D_FLIPADST;
        *column_kind = RECON_1D_ADST;
        return AV2H_OK;
    case AV2H_TX_H_ADST:
        *row_kind = RECON_1D_ADST;
        *column_kind = RECON_1D_IDENTITY;
        return AV2H_OK;
    case AV2H_TX_V_ADST:
        *row_kind = RECON_1D_IDENTITY;
        *column_kind = RECON_1D_ADST;
        return AV2H_OK;
    case AV2H_TX_V_DCT:
        *row_kind = RECON_1D_IDENTITY;
        *column_kind = RECON_1D_DCT;
        return AV2H_OK;
    case AV2H_TX_H_DCT:
        *row_kind = RECON_1D_DCT;
        *column_kind = RECON_1D_IDENTITY;
        return AV2H_OK;
    case AV2H_TX_V_FLIPADST:
        *row_kind = RECON_1D_IDENTITY;
        *column_kind = RECON_1D_FLIPADST;
        return AV2H_OK;
    case AV2H_TX_H_FLIPADST:
        *row_kind = RECON_1D_FLIPADST;
        *column_kind = RECON_1D_IDENTITY;
        return AV2H_OK;
    case AV2H_TX_IDTX:
        *row_kind = RECON_1D_IDENTITY;
        *column_kind = RECON_1D_IDENTITY;
        return AV2H_OK;
    default:
        *row_kind = RECON_1D_NONE;
        *column_kind = RECON_1D_NONE;
        return AV2H_UNSUPPORTED;
    }
}

static Av2hStatus recon_kind_supported(Av2hRecon1dKind kind, uint16_t size) {
    if (kind == RECON_1D_DCT) {
        return (size == 4U || size == 8U || size == 16U || size == 32U) ? AV2H_OK
                                                                        : AV2H_UNSUPPORTED;
    }
    if (kind == RECON_1D_ADST || kind == RECON_1D_FLIPADST) {
        return (size == 4U || size == 8U || size == 16U) ? AV2H_OK : AV2H_UNSUPPORTED;
    }
    if (kind == RECON_1D_IDENTITY) {
        return (size == 4U || size == 8U || size == 16U || size == 32U) ? AV2H_OK
                                                                        : AV2H_UNSUPPORTED;
    }
    return AV2H_UNSUPPORTED;
}

static const int8_t *recon_adst_kernel_row(uint16_t size, uint16_t frequency) {
    if (size == 4U)
        return adst4[frequency];
    if (size == 8U)
        return adst8[frequency];
    return adst16[frequency];
}

static inline int32_t recon_round_clamp(int64_t sum, uint8_t shift, int32_t minimum,
                                        int32_t maximum) {
    /* Recover a sign-extended shift without shifting a negative signed integer. */
    const int64_t half = INT64_C(1) << (shift - 1U);
    const int64_t sign_bit = INT64_C(1) << (63U - shift);
    const int64_t biased = (int64_t)((uint64_t)(sum + half) >> shift) ^ sign_bit;
    const int64_t rounded = biased - sign_bit;
    return rounded < minimum ? minimum : rounded > maximum ? maximum : (int32_t)rounded;
}

static inline void recon_dct4_sums(int32_t dc, int32_t first, int32_t second, int32_t third,
                                   int64_t sums[4U]) {
    const int64_t even0 = ((int64_t)dc + second) * 64;
    const int64_t even1 = ((int64_t)dc - second) * 64;
    const int64_t odd0 = (int64_t)first * 83 + (int64_t)third * 35;
    const int64_t odd1 = (int64_t)first * 35 - (int64_t)third * 83;
    sums[0] = even0 + odd0;
    sums[1] = even1 + odd1;
    sums[2] = even1 - odd1;
    sums[3] = even0 - odd0;
}

static inline void recon_small_dct(const int32_t *input, int32_t *output, uint16_t size,
                                   uint8_t shift, int32_t minimum, int32_t maximum) {
    int64_t sums[4U];
    if (size == 4U) {
        if ((input[1] | input[2] | input[3]) == 0) {
            const int32_t dc = recon_round_clamp((int64_t)input[0] * 64, shift, minimum, maximum);
            for (uint16_t i = 0U; i < 4U; ++i)
                output[i] = dc;
            return;
        }
        recon_dct4_sums(input[0], input[1], input[2], input[3], sums);
        for (uint16_t i = 0U; i < 4U; ++i)
            output[i] = recon_round_clamp(sums[i], shift, minimum, maximum);
        return;
    }
    if ((input[1] | input[2] | input[3] | input[4] | input[5] | input[6] | input[7]) == 0) {
        const int32_t dc = recon_round_clamp((int64_t)input[0] * 64, shift, minimum, maximum);
        for (uint16_t i = 0U; i < 8U; ++i)
            output[i] = dc;
        return;
    }
    /* Even frequencies are the DCT4 matrix; odd frequencies are antisymmetric. */
    recon_dct4_sums(input[0], input[2], input[4], input[6], sums);
    for (uint16_t i = 0U; i < 4U; ++i) {
        const int64_t odd = (int64_t)input[1] * dct8[1][i] + (int64_t)input[3] * dct8[3][i] +
                            (int64_t)input[5] * dct8[5][i] + (int64_t)input[7] * dct8[7][i];
        output[i] = recon_round_clamp(sums[i] + odd, shift, minimum, maximum);
        output[7U - i] = recon_round_clamp(sums[i] - odd, shift, minimum, maximum);
    }
}

static inline void recon_large_dct(const int32_t *input, int32_t *output, uint16_t size,
                                   uint16_t frequency_count, uint8_t shift, int32_t minimum,
                                   int32_t maximum) {
    const uint16_t half = (uint16_t)(size / 2U);
    int64_t even[16U] = {0};
    int64_t odd[16U] = {0};
    for (uint16_t frequency = 0U; frequency < frequency_count; ++frequency) {
        const int64_t value = input[frequency];
        if (value != 0) {
            const int8_t *kernel = size == 16U ? dct16[frequency] : dct32[frequency];
            int64_t *sums = (frequency & 1U) != 0U ? odd : even;
            for (uint16_t i = 0U; i < half; ++i)
                sums[i] += value * kernel[i];
        }
    }
    /* Only the odd-frequency contribution changes sign in the mirrored output. */
    for (uint16_t i = 0U; i < half; ++i) {
        output[i] = recon_round_clamp(even[i] + odd[i], shift, minimum, maximum);
        output[size - i - 1U] = recon_round_clamp(even[i] - odd[i], shift, minimum, maximum);
    }
}

static AV2H_MULTIVERSION_INLINE void recon_transform_1d_impl(
    const int32_t *input, int32_t *output, Av2hRecon1dKind kind, uint16_t size, uint8_t shift,
    uint8_t column_transform, uint8_t bit_depth) {
    int32_t magnitude_bits = (int32_t)bit_depth + (column_transform ? 0 : 7);
    int32_t minimum = -((int32_t)1 << magnitude_bits);
    int32_t maximum = ((int32_t)1 << magnitude_bits) - 1;
    uint16_t out;
    uint16_t frequency;
    uint16_t frequency_count = size;
    if (kind == RECON_1D_DCT && size <= 8U) {
        recon_small_dct(input, output, size, shift, minimum, maximum);
        return;
    }
    if (kind == RECON_1D_IDENTITY) {
        for (out = 0U; out < size; ++out) {
            output[out] = recon_round_clamp((int64_t)input[out] * identity_scale(size), shift,
                                            minimum, maximum);
        }
        return;
    }
    while (frequency_count != 0U && input[frequency_count - 1U] == 0)
        --frequency_count;
    if (frequency_count == 0U) {
        for (out = 0U; out < size; ++out)
            output[out] = 0;
        return;
    }
    if (kind == RECON_1D_DCT) {
        if (frequency_count == 1U) {
            const int32_t dc = recon_round_clamp((int64_t)input[0] * 64, shift, minimum, maximum);
            for (out = 0U; out < size; ++out)
                output[out] = dc;
        } else {
            recon_large_dct(input, output, size, frequency_count, shift, minimum, maximum);
        }
        return;
    }
    int64_t sums[32U] = {0};
    for (frequency = 0U; frequency < frequency_count; ++frequency) {
        int64_t value = input[frequency];
        const int8_t *kernel;
        if (value == 0)
            continue;
        /* FLIPADST reverses the outputs, but only sizes 4 and 16 negate odd frequencies. */
        if (kind == RECON_1D_FLIPADST && size != 8U && (frequency & 1U) != 0U)
            value = -value;
        kernel = recon_adst_kernel_row(size, frequency);
        for (out = 0U; out < size; ++out) {
            sums[out] += value * kernel[out];
        }
    }
    for (out = 0U; out < size; ++out) {
        unsigned int index = kind == RECON_1D_FLIPADST ? size - out - 1U : out;
        output[index] = recon_round_clamp(sums[out], shift, minimum, maximum);
    }
}

#if AV2H_AVX2
static AV2H_TARGET_AVX2 void recon_transform_1d_avx2(
    const int32_t *input, int32_t *output, Av2hRecon1dKind kind, uint16_t size, uint8_t shift,
    uint8_t column_transform, uint8_t bit_depth) {
    recon_transform_1d_impl(input, output, kind, size, shift, column_transform, bit_depth);
}
#endif

static void recon_transform_1d(const int32_t *input, int32_t *output, Av2hRecon1dKind kind,
                               uint16_t size, uint8_t shift, uint8_t column_transform,
                               uint8_t bit_depth) {
    recon_transform_1d_impl(input, output, kind, size, shift, column_transform, bit_depth);
}

static int32_t lossless_half(int64_t value) {
    return av2h_sample_floor_shift(value, 1U);
}

static void lossless_iwht4(int32_t *values) {
    int64_t first = (int64_t)values[0] + values[1];
    int64_t fourth = (int64_t)values[2] - values[3];
    int64_t half = lossless_half(first - fourth);
    int64_t second = half - values[3];
    int64_t third = half - values[1];
    values[0] = av2h_sample_clamp_i64(first - second);
    values[1] = av2h_sample_clamp_i64(second);
    values[2] = av2h_sample_clamp_i64(third);
    values[3] = av2h_sample_clamp_i64(fourth + third);
}

void av2h_inverse_lossless_4x4(const int32_t *dequantized, uint8_t use_wht, uint8_t use_dpcm,
                               uint8_t horizontal, int32_t residual[16U]) {
    size_t row;
    size_t column;
    for (row = 0U; row < 4U; ++row) {
        for (column = 0U; column < 4U; ++column) {
            residual[row * 4U + column] =
                av2h_sample_floor_shift(dequantized[row * 4U + column], 3U);
        }
        if (use_wht)
            lossless_iwht4(&residual[row * 4U]);
    }
    if (use_wht) {
        for (column = 0U; column < 4U; ++column) {
            int32_t values[4U];
            for (row = 0U; row < 4U; ++row)
                values[row] = residual[row * 4U + column];
            lossless_iwht4(values);
            for (row = 0U; row < 4U; ++row)
                residual[row * 4U + column] = values[row];
        }
    }
    if (use_dpcm && horizontal) {
        for (row = 0U; row < 4U; ++row) {
            for (column = 1U; column < 4U; ++column) {
                residual[row * 4U + column] = av2h_sample_clamp_i64(
                    (int64_t)residual[row * 4U + column] + residual[row * 4U + column - 1U]);
            }
        }
    } else if (use_dpcm) {
        for (column = 0U; column < 4U; ++column) {
            for (row = 1U; row < 4U; ++row) {
                residual[row * 4U + column] = av2h_sample_clamp_i64(
                    (int64_t)residual[row * 4U + column] + residual[(row - 1U) * 4U + column]);
            }
        }
    }
}

Av2hStatus av2h_reconstruct_lossless_4x4(const Av2hLeafMode *mode,
                                         const Av2hTransformType *transform,
                                         const Av2hCoeffBlock *coefficients,
                                         const uint8_t *predictor, size_t predictor_stride_samples,
                                         Av2hBlockReconstruction *reconstruction) {
    int32_t residual[16U];
    size_t row;
    size_t column;
    if (coefficients->width != 4U || coefficients->height != 4U ||
        coefficients->coefficient_count != 16U ||
        (transform->primary_type != AV2H_TX_DCT_DCT && transform->primary_type != AV2H_TX_IDTX) ||
        (predictor != NULL && predictor_stride_samples < 4U)) {
        return AV2H_UNSUPPORTED;
    }
    av2h_inverse_lossless_4x4(coefficients->dequantized,
                              (uint8_t)(transform->primary_type == AV2H_TX_DCT_DCT &&
                                        !(mode->use_dpcm_y != 0U && mode->fsc_mode != 0U)),
                              mode->use_dpcm_y, mode->dpcm_mode_y, residual);
    reconstruction->width = 4U;
    reconstruction->height = 4U;
    for (row = 0U; row < 4U; ++row) {
        for (column = 0U; column < 4U; ++column) {
            size_t index = row * 4U + column;
            int32_t predicted = predictor == NULL
                                    ? av2h_sample_midpoint_8bit()
                                    : predictor[row * predictor_stride_samples + column];
            reconstruction->residual[index] = (int16_t)residual[index];
            reconstruction->pixels[index] =
                av2h_sample_clip(av2h_sample_clamp_i64((int64_t)predicted + residual[index]));
        }
    }
    return AV2H_OK;
}

Av2hStatus av2h_reconstruct_transform_8x16_u16(
    const Av2hLeafMode *mode, const Av2hCoeffPrefix *prefix, const Av2hTransformType *transform,
    const Av2hCoeffBlock *coefficients, const uint16_t *predictor, size_t predictor_stride_samples,
    Av2hReconstructionScratchU16 *scratch, Av2hBlockReconstructionU16 *reconstruction,
    const Av2hSampleDomain *domain) {
    if (!av2h_sample_domain_valid(domain))
        return AV2H_INVALID_ARGUMENT;
    size_t index;
    if (mode == NULL || prefix == NULL || transform == NULL || coefficients == NULL ||
        predictor == NULL || scratch == NULL || reconstruction == NULL) {
        return AV2H_INVALID_ARGUMENT;
    }
    if (mode->mode != AV2H_INTRA_DC || mode->angle_delta != 0 || mode->mrl_index != 0U ||
        mode->enable_ibp != 0U || mode->use_intrabc != 0U || mode->fsc_mode != 0U ||
        mode->palette_size != 0U || prefix->tx_size != RECON_TX_8X16 ||
        transform->primary_type != AV2H_TX_DCT_DCT || transform->secondary_signaled != 0U ||
        coefficients->width != 8U || coefficients->height != 16U ||
        coefficients->coefficient_count != 128U || predictor_stride_samples < 8U) {
        return AV2H_UNSUPPORTED;
    }
    reconstruction->width = 8U;
    reconstruction->height = 16U;
    if (prefix->all_zero) {
        if (prefix->eob != 0U || coefficients->nonzero_count != 0U) {
            return AV2H_INVALID_DATA;
        }
        for (index = 0U; index < 128U; ++index) {
            if (coefficients->quantized[index] != 0 || coefficients->dequantized[index] != 0) {
                return AV2H_INVALID_DATA;
            }
            reconstruction->residual[index] = 0;
            reconstruction->pixels[index] =
                predictor[(index / 8U) * predictor_stride_samples + index % 8U];
        }
        return AV2H_OK;
    }
    {
        const Av2hInverseTransformPlan plan = {8U,  16U,          8U,           16U, 7U,
                                               11U, RECON_1D_DCT, RECON_1D_DCT, 1U};
        return inverse_transform_samples_u16(NULL, mode, prefix, transform, coefficients, predictor,
                                             predictor_stride_samples, scratch, reconstruction,
                                             &plan, 0U, domain);
    }
}

Av2hStatus av2h_reconstruct_transform_8x4_u16(
    const Av2hLeafMode *mode, const Av2hCoeffPrefix *prefix, const Av2hTransformType *transform,
    const Av2hCoeffBlock *coefficients, const uint16_t *predictor, size_t predictor_stride_samples,
    Av2hReconstructionScratchU16 *scratch, Av2hBlockReconstructionU16 *reconstruction,
    const Av2hSampleDomain *domain) {
    if (!av2h_sample_domain_valid(domain))
        return AV2H_INVALID_ARGUMENT;
    if (mode == NULL || prefix == NULL || transform == NULL || coefficients == NULL ||
        predictor == NULL || scratch == NULL || reconstruction == NULL) {
        return AV2H_INVALID_ARGUMENT;
    }
    if (mode->mode != AV2H_INTRA_DC || mode->angle_delta != 0 || mode->enable_ibp != 0U ||
        prefix->tx_size != RECON_TX_8X4 || transform->primary_type != AV2H_TX_DCT_DCT ||
        transform->secondary_signaled != 0U || coefficients->width != 8U ||
        coefficients->height != 4U || coefficients->coefficient_count != 32U ||
        predictor_stride_samples < 8U) {
        return AV2H_UNSUPPORTED;
    }
    reconstruction->width = 8U;
    reconstruction->height = 4U;
    {
        const Av2hInverseTransformPlan plan = {8U,  4U,           8U,           4U, 7U,
                                               10U, RECON_1D_DCT, RECON_1D_DCT, 1U};
        return inverse_transform_samples_u16(NULL, mode, prefix, transform, coefficients, predictor,
                                             predictor_stride_samples, scratch, reconstruction,
                                             &plan, 0U, domain);
    }
}

int av2h_reconstruct_generic_selected(const Av2hLeafMode *mode, const Av2hTransformType *transform,
                                      uint8_t tx_size) {
    uint16_t output_width;
    uint16_t output_height;
    uint8_t row_shift;
    uint8_t column_shift;
    Av2hRecon1dKind row_kind;
    Av2hRecon1dKind column_kind;
    int identity = transform->primary_type == AV2H_TX_IDTX;
    if (identity) {
        int legal_identity =
            mode->fsc_mode || mode->use_intrabc ||
            (!mode->fsc_mode && !mode->use_intrabc &&
             (tx_size == RECON_TX_4X32 || tx_size == RECON_TX_32X4 || tx_size == RECON_TX_8X32 ||
              tx_size == RECON_TX_32X8 || tx_size == RECON_TX_16X32 || tx_size == RECON_TX_32X16));
        if (mode->skip_transform || !legal_identity)
            return 0;
    } else if (mode->skip_transform || mode->fsc_mode) {
        return 0;
    }
    if (recon_geometry(tx_size, &output_width, &output_height, &row_shift, &column_shift) !=
        AV2H_OK) {
        return 0;
    }
    if (!identity && !mode->use_intrabc && tx_size == RECON_TX_4X4 &&
        transform->primary_type != AV2H_TX_FLIPADST_FLIPADST &&
        transform->primary_type != AV2H_TX_ADST_DCT &&
        transform->primary_type != AV2H_TX_DCT_ADST &&
        transform->primary_type != AV2H_TX_DCT_FLIPADST &&
        transform->primary_type != AV2H_TX_FLIPADST_DCT &&
        transform->primary_type != AV2H_TX_ADST_FLIPADST &&
        transform->primary_type != AV2H_TX_FLIPADST_ADST &&
        transform->primary_type != AV2H_TX_ADST_ADST && transform->primary_type != AV2H_TX_H_ADST &&
        transform->primary_type != AV2H_TX_V_ADST && transform->primary_type != AV2H_TX_V_DCT &&
        transform->primary_type != AV2H_TX_H_DCT && transform->primary_type != AV2H_TX_V_FLIPADST &&
        transform->primary_type != AV2H_TX_H_FLIPADST &&
        !((mode->mode == AV2H_INTRA_D157 || mode->mode == AV2H_INTRA_VERTICAL) &&
          transform->primary_type == AV2H_TX_DCT_ADST)) {
        return 0;
    }
    if (!identity && !mode->use_intrabc && tx_size == RECON_TX_8X4 &&
        transform->primary_type != AV2H_TX_DCT_DCT &&
        transform->primary_type != AV2H_TX_FLIPADST_FLIPADST &&
        transform->primary_type != AV2H_TX_ADST_DCT &&
        transform->primary_type != AV2H_TX_DCT_ADST &&
        transform->primary_type != AV2H_TX_DCT_FLIPADST &&
        transform->primary_type != AV2H_TX_FLIPADST_DCT &&
        transform->primary_type != AV2H_TX_ADST_FLIPADST &&
        transform->primary_type != AV2H_TX_FLIPADST_ADST &&
        transform->primary_type != AV2H_TX_ADST_ADST && transform->primary_type != AV2H_TX_H_ADST &&
        transform->primary_type != AV2H_TX_V_ADST && transform->primary_type != AV2H_TX_V_DCT &&
        transform->primary_type != AV2H_TX_H_DCT && transform->primary_type != AV2H_TX_V_FLIPADST &&
        transform->primary_type != AV2H_TX_H_FLIPADST) {
        return 0;
    }
    if (recon_transform_kinds((uint8_t)transform->primary_type, &row_kind, &column_kind) !=
        AV2H_OK) {
        return 0;
    }
    return 1;
}

Av2hStatus av2h_reconstruct_transform_generic(
    Av2hDecodeDiagnostics *diagnostics, const Av2hLeafMode *mode, const Av2hCoeffPrefix *prefix,
    const Av2hTransformType *transform, const Av2hCoeffBlock *coefficients,
    const uint8_t *predictor, size_t predictor_stride_samples, Av2hReconstructionScratch *scratch,
    Av2hBlockReconstruction *reconstruction) {
    const Av2hSampleDomain *domain = &av2h_sample_domain_8bit;
    uint16_t output_width;
    uint16_t output_height;
    uint8_t row_shift;
    uint8_t column_shift;
    uint16_t coeff_width;
    uint16_t coeff_height;
    Av2hRecon1dKind row_kind;
    Av2hRecon1dKind column_kind;
    uint16_t row;
    uint16_t column;
    size_t index;
    av2h_reconstruction_diagnostics_set_inverse_transform_stage(diagnostics, 1U);
    if (recon_geometry((uint8_t)prefix->tx_size, &output_width, &output_height, &row_shift,
                       &column_shift) != AV2H_OK) {
        return AV2H_UNSUPPORTED;
    }
    coeff_width = output_width > 32U ? 32U : output_width;
    coeff_height = output_height > 32U ? 32U : output_height;
    av2h_reconstruction_diagnostics_set_inverse_transform_stage(diagnostics, 2U);
    if (coefficients->width != coeff_width || coefficients->height != coeff_height ||
        coefficients->coefficient_count != (uint32_t)coeff_width * coeff_height) {
        return AV2H_UNSUPPORTED;
    }
    if (predictor != NULL && predictor_stride_samples < output_width) {
        return AV2H_INVALID_ARGUMENT;
    }
    if (prefix->q_index == 0U && prefix->tx_size == AV2H_TX_4X4 &&
        (transform->primary_type == AV2H_TX_DCT_DCT || transform->primary_type == AV2H_TX_IDTX)) {
        return av2h_reconstruct_lossless_4x4(mode, transform, coefficients, predictor,
                                             predictor_stride_samples, reconstruction);
    }
    if (prefix->all_zero && prefix->eob == 0U && coefficients->nonzero_count == 0U) {
        for (index = 0U; index < coefficients->coefficient_count; ++index) {
            if (coefficients->quantized[index] != 0 || coefficients->dequantized[index] != 0) {
                return AV2H_UNSUPPORTED;
            }
        }
        reconstruction->width = output_width;
        reconstruction->height = output_height;
        for (row = 0U; row < output_height; ++row) {
            for (column = 0U; column < output_width; ++column) {
                size_t out_index = (size_t)row * output_width + column;
                int32_t sample = predictor == NULL
                                     ? domain->midpoint
                                     : predictor[(size_t)row * predictor_stride_samples + column];
                reconstruction->residual[out_index] = 0;
                reconstruction->pixels[out_index] = (uint8_t)sample;
            }
        }
        return AV2H_OK;
    }
    av2h_reconstruction_diagnostics_set_inverse_transform_stage(diagnostics, 3U);
    if (recon_transform_kinds((uint8_t)transform->primary_type, &row_kind, &column_kind) !=
            AV2H_OK ||
        recon_kind_supported(row_kind, coeff_width) != AV2H_OK ||
        recon_kind_supported(column_kind, coeff_height) != AV2H_OK) {
        return AV2H_UNSUPPORTED;
    }
    if (transform->primary_type == AV2H_TX_IDTX && prefix->tx_size == RECON_TX_32X4) {
        row_shift = 7U;
        column_shift = 11U;
    }
    reconstruction->width = output_width;
    reconstruction->height = output_height;
    {
        Av2hInverseTransformPlan plan = {output_width, output_height, coeff_width,
                                         coeff_height, row_shift,     column_shift,
                                         row_kind,     column_kind,   0U};
        return inverse_transform_samples(diagnostics, mode, prefix, transform, coefficients,
                                         predictor, predictor_stride_samples, scratch,
                                         reconstruction, &plan, 4U, domain);
    }
}

Av2hStatus av2h_reconstruct_transform_generic_u16(
    Av2hDecodeDiagnostics *diagnostics, const Av2hLeafMode *mode, const Av2hCoeffPrefix *prefix,
    const Av2hTransformType *transform, const Av2hCoeffBlock *coefficients,
    const uint16_t *predictor, size_t predictor_stride_samples,
    Av2hReconstructionScratchU16 *scratch, Av2hBlockReconstructionU16 *reconstruction,
    const Av2hSampleDomain *domain) {
    if (!av2h_sample_domain_valid(domain))
        return AV2H_INVALID_ARGUMENT;
    uint16_t output_width;
    uint16_t output_height;
    uint8_t row_shift;
    uint8_t column_shift;
    uint16_t coeff_width;
    uint16_t coeff_height;
    Av2hRecon1dKind row_kind;
    Av2hRecon1dKind column_kind;
    uint16_t row;
    uint16_t column;
    size_t index;
    av2h_reconstruction_diagnostics_set_inverse_transform_stage(diagnostics, 1U);
    if (mode == NULL || prefix == NULL || transform == NULL || coefficients == NULL ||
        predictor == NULL || scratch == NULL || reconstruction == NULL ||
        recon_geometry((uint8_t)prefix->tx_size, &output_width, &output_height, &row_shift,
                       &column_shift) != AV2H_OK) {
        return AV2H_INVALID_ARGUMENT;
    }
    coeff_width = output_width > 32U ? 32U : output_width;
    coeff_height = output_height > 32U ? 32U : output_height;
    av2h_reconstruction_diagnostics_set_inverse_transform_stage(diagnostics, 10U);
    if (coefficients->width != coeff_width || coefficients->height != coeff_height ||
        coefficients->coefficient_count != (uint32_t)coeff_width * coeff_height) {
        return AV2H_UNSUPPORTED;
    }
    av2h_reconstruction_diagnostics_set_inverse_transform_stage(diagnostics, 11U);
    if (predictor_stride_samples < output_width ||
        (size_t)output_width * output_height > AV2H_RECON_SAMPLE_CAPACITY) {
        return AV2H_UNSUPPORTED;
    }
    av2h_reconstruction_diagnostics_set_inverse_transform_stage(diagnostics, 12U);
    if (mode->skip_transform != 0U &&
        !(prefix->all_zero && prefix->eob == 0U && coefficients->nonzero_count == 0U)) {
        return AV2H_UNSUPPORTED;
    }
    av2h_reconstruction_diagnostics_set_inverse_transform_stage(diagnostics, 13U);
    reconstruction->width = output_width;
    reconstruction->height = output_height;
    if (prefix->all_zero && prefix->eob == 0U && coefficients->nonzero_count == 0U) {
        for (index = 0U; index < coefficients->coefficient_count; ++index) {
            if (coefficients->quantized[index] != 0 || coefficients->dequantized[index] != 0) {
                return AV2H_INVALID_DATA;
            }
        }
        for (row = 0U; row < output_height; ++row) {
            for (column = 0U; column < output_width; ++column) {
                index = (size_t)row * output_width + column;
                reconstruction->residual[index] = 0;
                reconstruction->pixels[index] =
                    predictor[(size_t)row * predictor_stride_samples + column];
            }
        }
        return AV2H_OK;
    }
    av2h_reconstruction_diagnostics_set_inverse_transform_stage(diagnostics, 2U);
    if (recon_transform_kinds((uint8_t)transform->primary_type, &row_kind, &column_kind) !=
            AV2H_OK ||
        recon_kind_supported(row_kind, coeff_width) != AV2H_OK ||
        recon_kind_supported(column_kind, coeff_height) != AV2H_OK) {
        return AV2H_UNSUPPORTED;
    }
    {
        Av2hInverseTransformPlan plan = {output_width, output_height, coeff_width,
                                         coeff_height, row_shift,     column_shift,
                                         row_kind,     column_kind,   0U};
        return inverse_transform_samples_u16(diagnostics, mode, prefix, transform, coefficients,
                                             predictor, predictor_stride_samples, scratch,
                                             reconstruction, &plan, 3U, domain);
    }
}

/* Instantiate typed kernels after the shared helpers. */
#include "internal/sample_kernel_u8.inc"
#include "internal/inverse_transform_kernel.inc"
#include "internal/sample_kernel_end.inc"
#include "internal/sample_kernel_u16.inc"
#include "internal/inverse_transform_kernel.inc"
#include "internal/sample_kernel_end.inc"
