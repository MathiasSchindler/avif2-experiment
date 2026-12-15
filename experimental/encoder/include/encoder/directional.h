#ifndef EXPERIMENTAL_ENCODER_DIRECTIONAL_H
#define EXPERIMENTAL_ENCODER_DIRECTIONAL_H

#include "encoder/base.h"

#define ENC_DIRECTIONAL_FIRST_TOKEN 9U
#define ENC_DIRECTIONAL_LAST_TOKEN 64U
#define ENC_DIRECTIONAL_COUNT 56U

/* RD stores each reference line as a consecutive band of classic tokens. */
static inline unsigned int enc_directional_line(uint8_t token) {
    return token < ENC_DIRECTIONAL_FIRST_TOKEN ? 0U :
        (token - ENC_DIRECTIONAL_FIRST_TOKEN) / ENC_DIRECTIONAL_COUNT;
}

typedef struct {
    uint8_t above[16];
    uint8_t left[16];
    uint8_t above_corner[4];
    uint8_t left_corner[4];
    size_t above_count;
    size_t left_count;
} EncDirectionalEdges8;

int enc_directional_token_to_joint(uint8_t token, uint8_t *joint_mode);
int enc_directional_joint_to_mode(
    uint8_t joint_mode, uint8_t *mode, int8_t *angle_delta);
int enc_directional_joint_is_directional(uint8_t joint_mode);
int enc_directional_predict8(uint8_t token, const EncDirectionalEdges8 *edges,
                             int smooth_edge, uint8_t *output);
int enc_directional_blend8(uint8_t token, const EncDirectionalEdges8 *adjacent,
                           uint8_t *prediction);
int enc_directional_predict_context(
    uint8_t token, unsigned int plane,
    const uint8_t *above, size_t above_count,
    const uint8_t *left, size_t left_count, uint8_t corner,
    size_t width, size_t height, int smooth_edge, uint8_t *output);
int enc_directional_predict(
    uint8_t token, unsigned int plane,
    const uint8_t *above, size_t above_count,
    const uint8_t *left, size_t left_count, uint8_t corner,
    size_t width, size_t height, uint8_t *output);

#endif
