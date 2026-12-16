static AV2H_MULTIVERSION_INLINE const AV2H_KERNEL_TYPE(uint8_t, uint16_t) *
    AV2H_KERNEL_NAME(
        gdf_source_row,
        gdf_source_row_u16)(const AV2H_KERNEL_TYPE(Av2hFilterPlane, Av2hFilterPlaneU16) *cdef_luma, const AV2H_KERNEL_TYPE(Av2hFilterPlane, Av2hFilterPlaneU16) *deblocked_luma, int y,
               int stripe_start, int stripe_end, const GdfTileBounds *bounds) {
    const AV2H_KERNEL_TYPE(Av2hFilterPlane, Av2hFilterPlaneU16) *source = cdef_luma;
    if (y < bounds->top)
        y = bounds->top;
    if (y >= bounds->bottom)
        y = bounds->bottom - 1;
    if (y < stripe_start) {
        int minimum = stripe_start - 2;
        if (y < minimum)
            y = minimum;
        source = deblocked_luma;
    } else if (y > stripe_end) {
        int maximum = stripe_end + 2;
        if (y > maximum)
            y = maximum;
        source = deblocked_luma;
    }
    y = av2h_sample_clamp(y, 0, (int)source->height - 1);
    return source->data + (size_t)y * source->stride_samples;
}

static void AV2H_KERNEL_NAME(
    gdf_source_rows,
    gdf_source_rows_u16)(const AV2H_KERNEL_TYPE(uint8_t, uint16_t) *rows[GDF_WINDOW_STRIDE],
                            const AV2H_KERNEL_TYPE(Av2hFilterPlane, Av2hFilterPlaneU16) *cdef_luma, const AV2H_KERNEL_TYPE(Av2hFilterPlane, Av2hFilterPlaneU16) *deblocked_luma,
                            uint16_t block_y, const GdfTileBounds *bounds) {
    unsigned int stripe_number = ((unsigned int)block_y + 8U) / 64U;
    int stripe_start = (int)(stripe_number * 64U) - 8;
    int stripe_end = stripe_start + 63;
    unsigned int row;
    if (stripe_start < bounds->top)
        stripe_start = bounds->top;
    if (stripe_end >= bounds->bottom)
        stripe_end = bounds->bottom - 1;
    for (row = 0U; row < GDF_WINDOW_STRIDE; ++row) {
        rows[row] = AV2H_KERNEL_NAME(
            gdf_source_row,
            gdf_source_row_u16)(cdef_luma, deblocked_luma, (int)block_y - 6 + (int)row,
                                   stripe_start, stripe_end, bounds);
    }
}

static AV2H_MULTIVERSION_INLINE void AV2H_KERNEL_NAME(gdf_filter_block, gdf_filter_block_u16)(
    AV2H_KERNEL_TYPE(Av2hFilterPlane, Av2hFilterPlaneU16) *destination, const AV2H_KERNEL_TYPE(uint8_t, uint16_t) *const rows[GDF_WINDOW_STRIDE],
                 uint16_t block_x, uint16_t block_y, unsigned int qp_index,
                 unsigned int pixel_scale, const GdfTileBounds *bounds, uint16_t gradient[4][6][6],
                 int reuse_gradients
#if AV2H_KERNEL_WIDE
                 ,
                 const Av2hSampleDomain *domain
#endif
) {
    unsigned int gradient_sums[4][2][2];
    AV2H_KERNEL_TYPE(uint8_t, uint16_t) samples[GDF_WINDOW_STRIDE * GDF_WINDOW_STRIDE];
    uint8_t classes[2][2];
    int x0 = (int)block_x - 6;
    unsigned int row;
    if (x0 >= bounds->left && x0 + GDF_WINDOW_STRIDE <= bounds->right && x0 >= 0 &&
        x0 + GDF_WINDOW_STRIDE <= destination->width) {
        for (row = 0U; row < GDF_WINDOW_STRIDE; ++row) {
            for (int col = 0; col < GDF_WINDOW_STRIDE; ++col)
                samples[row * GDF_WINDOW_STRIDE + (unsigned int)col] = rows[row][x0 + col];
        }
    } else {
        for (int col = 0; col < GDF_WINDOW_STRIDE; ++col) {
            int x = av2h_sample_clamp(x0 + col, bounds->left, bounds->right - 1);
            x = av2h_sample_clamp(x, 0, destination->width - 1);
            for (row = 0U; row < GDF_WINDOW_STRIDE; ++row)
                samples[row * GDF_WINDOW_STRIDE + (unsigned int)col] = rows[row][x];
        }
    }
    for (row = 0U; row < 6U; ++row) {
        unsigned int column;
        if (reuse_gradients) {
            for (unsigned int direction = 0U; direction < 4U; ++direction) {
                gradient[direction][row][0] = gradient[direction][row][4];
                gradient[direction][row][1] = gradient[direction][row][5];
            }
        }
        for (column = reuse_gradients ? 2U : 0U; column < 6U; ++column) {
            unsigned int direction;
            for (direction = 0U; direction < 4U; ++direction) {
                static const int8_t direction_offset[4][2] = {{0, 1}, {1, 0}, {1, 1}, {1, -1}};
                int dx = direction_offset[direction][0];
                int dy = direction_offset[direction][1];
                int x = (int)column + 5;
                int y = (int)row + 5;
                int index = y * GDF_WINDOW_STRIDE + x;
                int offset = dy * GDF_WINDOW_STRIDE + dx;
                int center = samples[index];
                int first = samples[index - offset];
                int second = samples[index + offset];
                gradient[direction][row][column] =
                    (uint16_t)av2h_sample_abs(center * 2 - first - second);
            }
        }
    }
    for (row = 0U; row < 2U; ++row) {
        unsigned int column;
        for (column = 0U; column < 2U; ++column) {
            unsigned int vertical = gdf_gradient_sum(gradient, 0U, row * 2U, column * 2U);
            unsigned int horizontal = gdf_gradient_sum(gradient, 1U, row * 2U, column * 2U);
            unsigned int diagonal_zero = gdf_gradient_sum(gradient, 2U, row * 2U, column * 2U);
            unsigned int diagonal_one = gdf_gradient_sum(gradient, 3U, row * 2U, column * 2U);
            gradient_sums[0][row][column] = vertical;
            gradient_sums[1][row][column] = horizontal;
            gradient_sums[2][row][column] = diagonal_zero;
            gradient_sums[3][row][column] = diagonal_one;
            classes[row][column] = (uint8_t)((vertical > horizontal ? 0U : 1U) |
                                             (diagonal_zero > diagonal_one ? 0U : 2U));
        }
    }
    /* Each 2x2 group shares a class and four gradient inputs, but not its spatial inputs. */
    for (row = 0U; row < 4U; row += 2U) {
        unsigned int column;
        for (column = 0U; column < 4U; column += 2U) {
            unsigned int class_index = classes[row >> 1U][column >> 1U];
            unsigned int origin = (row + 6U) * GDF_WINDOW_STRIDE + column + 6U;
#if AV2H_GDF_NEON && !AV2H_KERNEL_WIDE
            const uint8_t *top = samples + origin;
            const uint8_t *bottom = top + GDF_WINDOW_STRIDE;
            Av2hGdfNeonSamples center = av2h_gdf_neon_samples(top, bottom);
            Av2hGdfNeonSum spatial[3] = {{0}, {0}, {0}};
#else
            int spatial[3][4] = {{0}};
#endif
            int shared[3] = {0, 0, 0};
            unsigned int kernel_index;
            unsigned int output_index;
            unsigned int lane;
            for (kernel_index = 0U; kernel_index < 18U; ++kernel_index) {
                unsigned int alpha =
                    gdf_alpha[gdf_alpha_index(qp_index, kernel_index, class_index)];
                unsigned int offset = gdf_offsets[kernel_index];
#if AV2H_GDF_NEON && !AV2H_KERNEL_WIDE
                av2h_gdf_neon_accumulate(
                    spatial, top, bottom, center, (int)offset, (int16_t)alpha,
                    gdf_weight[gdf_weight_index(qp_index, 0U, kernel_index, class_index)],
                    gdf_weight[gdf_weight_index(qp_index, 1U, kernel_index, class_index)],
                    gdf_weight[gdf_weight_index(qp_index, 2U, kernel_index, class_index)]);
#else
                for (lane = 0U; lane < 4U; ++lane) {
                    unsigned int index = origin + (lane >> 1U) * GDF_WINDOW_STRIDE + (lane & 1U);
                    int center = samples[index];
                    int above = samples[index - offset] - center;
                    int below = samples[index + offset] - center;
                    int combination;
#if AV2H_KERNEL_WIDE
                    /* Learned spatial inputs use 10-bit units, independently of sample depth. */
                    if (domain->bit_depth < 10U) {
                        above *= 1 << (10U - domain->bit_depth);
                        below *= 1 << (10U - domain->bit_depth);
                    } else if (domain->bit_depth > 10U) {
                        int shift = (int)domain->bit_depth - 10;
                        above = av2h_sample_round_pow2_signed(above, shift);
                        below = av2h_sample_round_pow2_signed(below, shift);
                    }
#else
                    above *= 4;
                    below *= 4;
#endif
                    above = av2h_sample_clamp(above, -(int)alpha, (int)alpha);
                    below = av2h_sample_clamp(below, -(int)alpha, (int)alpha);
                    combination = av2h_sample_clamp(above + below, -512, 511);
                    for (output_index = 0U; output_index < 3U; ++output_index) {
                        spatial[output_index][lane] +=
                            combination * gdf_weight[gdf_weight_index(qp_index, output_index,
                                                                      kernel_index, class_index)];
                    }
                }
#endif
            }
            for (kernel_index = 18U; kernel_index < 22U; ++kernel_index) {
                unsigned int alpha =
                    gdf_alpha[gdf_alpha_index(qp_index, kernel_index, class_index)];
                unsigned int value = gradient_sums[kernel_index - 18U][row >> 1U][column >> 1U];
                int combination;
#if AV2H_KERNEL_WIDE
                value >>= domain->bit_depth - 6U;
#else
                value >>= 2U;
#endif
                combination = value < alpha ? (int)value : (int)alpha;
                for (output_index = 0U; output_index < 3U; ++output_index) {
                    shared[output_index] +=
                        combination * gdf_weight[gdf_weight_index(qp_index, output_index,
                                                                  kernel_index, class_index)];
                }
            }
            for (lane = 0U; lane < 4U; ++lane) {
                size_t x = (size_t)block_x + column + (lane & 1U);
                size_t y = (size_t)block_y + row + (lane >> 1U);
                size_t destination_index = y * destination->stride_samples + x;
                unsigned int position = 0U;
                for (output_index = 0U; output_index < 3U; ++output_index) {
                    int value = av2h_sample_round_pow2_signed(
                        (spatial[output_index][lane] + shared[output_index] +
                         gdf_bias[gdf_bias_index(qp_index, output_index)]) *
                            8,
                        15U);
                    position = position * 16U + (unsigned int)(av2h_sample_clamp(value, -8, 7) + 8);
                }
#if AV2H_KERNEL_WIDE
                av2h_sample_clip_store_u16(
                    destination->data, destination->stride_samples, x, y,
                    (int)destination->data[destination_index] +
                        av2h_sample_round_pow2_signed(
                            (int)gdf_intra_error[qp_index * 4096U + position] * (int)pixel_scale,
                            12U - domain->bit_depth),
                    domain);
#else
                av2h_sample_clip_store_u8(
                    destination->data, destination->stride_samples, x, y,
                    (int)destination->data[destination_index] +
                        av2h_sample_round_pow2_signed(
                            (int)gdf_intra_error[qp_index * 4096U + position] * (int)pixel_scale,
                            4U));
#endif
            }
        }
    }
}
#if AV2H_AVX2
static AV2H_TARGET_AVX2 void AV2H_KERNEL_NAME( gdf_block_avx2, gdf_block_u16_avx2)(
    AV2H_KERNEL_TYPE(Av2hFilterPlane, Av2hFilterPlaneU16) *destination,
                                            const AV2H_KERNEL_TYPE( uint8_t, uint16_t) *const rows[GDF_WINDOW_STRIDE],
                                            uint16_t x, uint16_t y, unsigned int qp_index,
                                            unsigned int pixel_scale, const GdfTileBounds *bounds,
                                            uint16_t gradient[4][6][6], int reuse_gradients
#if AV2H_KERNEL_WIDE
                                            ,
                                            const Av2hSampleDomain *domain
#endif
) {
#if AV2H_KERNEL_WIDE
    gdf_filter_block_u16(destination, rows, x, y, qp_index, pixel_scale, bounds, gradient,
                         reuse_gradients, domain);
#else
    gdf_filter_block(destination, rows, x, y, qp_index, pixel_scale, bounds, gradient,
                     reuse_gradients);
#endif
}
#endif

Av2hStatus AV2H_KERNEL_NAME(av2h_gdf_validate_frame, av2h_gdf_validate_frame_u16)(
    AV2H_KERNEL_TYPE(Av2hFilterPlane, Av2hFilterPlaneU16) *destination,
                                   const AV2H_KERNEL_TYPE(Av2hFilterPlane, Av2hFilterPlaneU16) *baseline_luma,
                                   const AV2H_KERNEL_TYPE(Av2hFilterPlane, Av2hFilterPlaneU16) *cdef_luma,
                                   const AV2H_KERNEL_TYPE(Av2hFilterPlane, Av2hFilterPlaneU16) *deblocked_luma,
                                   const Av2hSequenceState *sequence, const Av2hFrameState *frame,
                                   const Av2hGdfControlMap *controls
#if AV2H_KERNEL_WIDE
                                   ,
                                   const Av2hSampleDomain *domain
#endif
) {
    (void)sequence;
#if AV2H_KERNEL_WIDE
    if (!av2h_sample_domain_valid(domain))
        return AV2H_INVALID_ARGUMENT;
#endif
    if (!AV2H_KERNEL_NAME(
            gdf_frame_arguments_valid,
            gdf_frame_arguments_valid_u16)(destination, baseline_luma, cdef_luma, deblocked_luma, frame)) {
        return AV2H_INVALID_ARGUMENT;
    }
    if (frame->gdf_mode == 2U) {
        size_t index;
        if (controls == NULL || controls->flags == NULL ||
            controls->block_size != frame->gdf_block_size ||
            controls->columns != frame->gdf_block_columns ||
            controls->rows != frame->gdf_block_rows ||
            controls->stride_blocks < controls->columns ||
            controls->columns !=
                ((size_t)frame->width + controls->block_size - 1U) / controls->block_size ||
            controls->rows !=
                ((size_t)frame->height + controls->block_size - 1U) / controls->block_size) {
            return AV2H_INVALID_ARGUMENT;
        }
        for (index = 0U; index < controls->rows; ++index) {
            size_t column;
            for (column = 0U; column < controls->columns; ++column) {
                if (controls->flags[index * controls->stride_blocks + column] > 1U) {
                    return AV2H_INVALID_ARGUMENT;
                }
            }
        }
    }
    return AV2H_OK;
}

/* Geometry, controls, and disjoint writable storage must be validated first.
 * The two immutable source planes may share storage in the stage router. */
void AV2H_KERNEL_NAME(av2h_gdf_apply_rows, av2h_gdf_apply_rows_u16)(
    AV2H_KERNEL_TYPE(Av2hFilterPlane, Av2hFilterPlaneU16) *destination, const AV2H_KERNEL_TYPE(Av2hFilterPlane, Av2hFilterPlaneU16) *baseline_luma,
                         const AV2H_KERNEL_TYPE(Av2hFilterPlane, Av2hFilterPlaneU16) *cdef_luma, const AV2H_KERNEL_TYPE(Av2hFilterPlane, Av2hFilterPlaneU16) *deblocked_luma,
                         const Av2hSequenceState *sequence, const Av2hFrameState *frame,
                         const Av2hGdfControlMap *controls, size_t row_begin, size_t row_end
#if AV2H_KERNEL_WIDE
                         ,
                         const Av2hSampleDomain *domain
#endif
) {
    uint16_t row;
    unsigned int qp_index;
#if AV2H_KERNEL_WIDE
    qp_index = gdf_training_qp_index(frame, domain->bit_depth);
    filter_copy_rows_u16(destination, baseline_luma, row_begin, row_end);
#else
    qp_index = gdf_training_qp_index(frame, 8U);
    filter_copy_rows(destination, baseline_luma, row_begin, row_end);
#endif
    if (frame->gdf_mode == 0U)
        return;
#if AV2H_AVX2
    int use_avx2 = av2h_has_avx2();
#endif
    for (row = (uint16_t)row_begin; row < destination->height && row < row_end;
         row = (uint16_t)(row + 4U)) {
        const AV2H_KERNEL_TYPE(uint8_t, uint16_t) *source_rows[GDF_WINDOW_STRIDE];
        uint16_t gradient[4][6][6];
        GdfTileBounds bounds = {0, 0, 0, 0};
        int whole_frame = sequence == NULL || sequence->disable_loopfilters_across_tiles == 0U ||
                          (uint32_t)frame->tile_column_count * frame->tile_row_count <= 1U;
        if (whole_frame)
            bounds = (GdfTileBounds){0, 0, cdef_luma->width, cdef_luma->height};
        int source_rows_ready = 0;
        int previous_column = -8;
        uint16_t column;
        for (column = 0U; column < destination->width; column = (uint16_t)(column + 4U)) {
            if (frame->gdf_mode == 2U) {
                size_t control_row = ((size_t)row + 8U) / controls->block_size;
                if (control_row >= controls->rows) {
                    control_row = controls->rows - 1U;
                }
                if (controls->flags[control_row * controls->stride_blocks +
                                    (size_t)column / controls->block_size] == 0U) {
                    continue;
                }
            }
            if (!source_rows_ready || (!whole_frame && (int)column >= bounds.right)) {
                if (!whole_frame)
                    bounds = gdf_tile_bounds(sequence, frame, column, row);
                AV2H_KERNEL_NAME(
                    gdf_source_rows,
                    gdf_source_rows_u16)(source_rows, cdef_luma, deblocked_luma, row, &bounds);
                source_rows_ready = 1;
                previous_column = -8;
            }
            int reuse_gradients = (int)column == previous_column + 4;
            previous_column = column;
#if AV2H_AVX2
            if (use_avx2) {
                AV2H_KERNEL_NAME(
                gdf_block_avx2,
                    gdf_block_u16_avx2)(destination, source_rows, column, row, qp_index,
                               (unsigned int)frame->gdf_scale_index + 1U, &bounds, gradient,
                               reuse_gradients
#if AV2H_KERNEL_WIDE
                               ,
                               domain
#endif
                );
                continue;
            }
#endif
#if AV2H_KERNEL_WIDE
            gdf_filter_block_u16(destination, source_rows, column, row, qp_index,
                                 (unsigned int)frame->gdf_scale_index + 1U, &bounds, gradient,
                                 reuse_gradients, domain);
#else
            gdf_filter_block(destination, source_rows, column, row, qp_index,
                             (unsigned int)frame->gdf_scale_index + 1U, &bounds, gradient,
                             reuse_gradients);
#endif
        }
    }
}

Av2hStatus AV2H_KERNEL_NAME(av2h_gdf_filter_frame, av2h_gdf_filter_frame_u16)(
    AV2H_KERNEL_TYPE(Av2hFilterPlane, Av2hFilterPlaneU16) *destination,
#if !AV2H_KERNEL_WIDE
                                 const Av2hFilterPlane *baseline_luma,
#endif
                                 const AV2H_KERNEL_TYPE(Av2hFilterPlane, Av2hFilterPlaneU16) *cdef_luma,
                                 const AV2H_KERNEL_TYPE(Av2hFilterPlane, Av2hFilterPlaneU16) *deblocked_luma,
                                 const Av2hSequenceState *sequence, const Av2hFrameState *frame,
                                 const Av2hGdfControlMap *controls
#if AV2H_KERNEL_WIDE
                                 ,
                                 const Av2hSampleDomain *domain
#endif
) {
    Av2hStatus status = AV2H_KERNEL_NAME(
        av2h_gdf_validate_frame,
        av2h_gdf_validate_frame_u16)(destination,
#if AV2H_KERNEL_WIDE
                                                cdef_luma,
#else
                                baseline_luma,
#endif
                                                cdef_luma, deblocked_luma, sequence, frame, controls
#if AV2H_KERNEL_WIDE
                                                ,
                                                domain
#endif
    );
    if (status != AV2H_OK)
        return status;
    AV2H_KERNEL_NAME(
        av2h_gdf_apply_rows,
        av2h_gdf_apply_rows_u16)(destination,
#if AV2H_KERNEL_WIDE
                        cdef_luma,
#else
                        baseline_luma,
#endif
                        cdef_luma, deblocked_luma, sequence, frame, controls, 0U, SIZE_MAX
#if AV2H_KERNEL_WIDE
                        ,
                        domain
#endif
    );
    return AV2H_OK;
}