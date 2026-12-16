#include "decoder/frame_output.h"
#include "decoder/internal/filter_modules.h"
#include "decoder/internal/filter_common.h"
#include "decoder/internal/wiener_nonsep.h"
#include "decoder/internal/frame_workspace.h"
#include "parallel_test.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                    \
            fprintf(stderr, "%s:%d: check failed: %s\n",                    \
                    __FILE__, __LINE__, #condition);                           \
            ++failures;                                                        \
        }                                                                      \
    } while (0)

static int buffer_is_value(const uint8_t *data,
                           size_t size,
                           uint8_t value) {
    size_t index;
    for (index = 0U; index < size; ++index) {
        if (data[index] != value) return 0;
    }
    return 1;
}

static void initialize_planes(Av2hFilterPlanes *planes,
                              uint8_t *y,
                              uint8_t *u,
                              uint8_t *v) {
    planes->plane[0] = (Av2hFilterPlane){ y, 8U, 8U, 8U };
    planes->plane[1] = (Av2hFilterPlane){ u, 4U, 4U, 4U };
    planes->plane[2] = (Av2hFilterPlane){ v, 4U, 4U, 4U };
}

static void populate_workspace_maps(
    const Av2hFilterWorkspaceLayout *layout,
    Av2hFilterWorkspaceStorage *storage,
    Av2hQIndex q_index) {
    unsigned int plane;
    for (plane = 0U; plane < AV2H_FRAME_PLANE_COUNT; ++plane) {
        size_t row;
        for (row = 0U; row < layout->deblock_rows[plane]; ++row) {
            size_t column;
            for (column = 0U;
                 column < layout->deblock_columns[plane]; ++column) {
                storage->deblock_cells[plane][
                    row * layout->deblock_columns[plane] + column] =
                    (Av2hDeblockCell){
                        (uint16_t)column,
                        (uint16_t)row,
                        (uint16_t)column,
                        (uint16_t)row,
                        4U,
                        4U,
                        q_index,
                        0U,
                        0U
                    };
            }
        }
    }
}

static void test_wide_q_index_handoff(void) {
    Av2hDeblockCell cell;
    Av2hDeblockMap map;
    Av2hPartitionNode leaf = { 0U, 0U, AV2H_BLOCK_4X4 };
    Av2hCoeffPrefix prefix;
    av2h_memory_fill(&cell, 0U, sizeof(cell));
    av2h_memory_fill(&map, 0U, sizeof(map));
    av2h_memory_fill(&prefix, 0U, sizeof(prefix));
    map.plane[0] = &cell;
    map.stride_cells[0] = 1U;
    map.columns[0] = 1U;
    map.rows[0] = 1U;
    prefix.tx_size = AV2H_TX_4X4;
    prefix.q_index = 400U;
    CHECK(sizeof(Av2hQIndex) == 2U);
    CHECK(prefix.q_index == 400U);
    CHECK(av2h_deblock_map_commit_transform(
              &map, 0U, 0U, &leaf, &prefix, 0U, 0U, 0U) == AV2H_OK);
    CHECK(cell.q_index == 400U);
}

static void test_quantizer_threshold_domains(void) {
    Av2hDeblockCell cell = { 0 };
    Av2hSequenceState sequence = { 0 };
    Av2hFrameState frame = { 0 };
    uint16_t q_threshold = 0U;
    uint16_t side_threshold = 0U;
    sequence.info.bit_depth_idc = 1U;
    cell.q_index = 255U;
    CHECK(av2h_deblock_quantizer_thresholds(
              &cell, &sequence, &frame, 0U, 0U,
              &q_threshold, &side_threshold) == AV2H_OK);
    CHECK(q_threshold == 120U && side_threshold == 40U);
    sequence.info.bit_depth_idc = 0U;
    cell.q_index = 256U;
    CHECK(av2h_deblock_quantizer_thresholds(
              &cell, &sequence, &frame, 0U, 0U,
              &q_threshold, &side_threshold) == AV2H_OK);
    CHECK(q_threshold == 124U && side_threshold == 102U);
    cell.q_index = 511U;
    CHECK(av2h_deblock_quantizer_thresholds(
              &cell, &sequence, &frame, 0U, 0U,
              &q_threshold, &side_threshold) == AV2H_OK);
    CHECK(q_threshold == 480U && side_threshold == 160U);
    cell.q_index = 1U;
    frame.deblock_delta[0] = -1;
    CHECK(av2h_deblock_quantizer_thresholds(
              &cell, &sequence, &frame, 0U, 0U,
              &q_threshold, &side_threshold) == AV2H_OK);
    CHECK(q_threshold == 0U && side_threshold == 0U);
    CHECK(av2h_deblock_quantizer_thresholds(
              0, &sequence, &frame, 0U, 0U,
              &q_threshold, &side_threshold) == AV2H_INVALID_ARGUMENT);
}

static void copy_test_planes(Av2hFilterPlanes *destination,
                             const Av2hFilterPlanes *source) {
    unsigned int plane;
    for (plane = 0U; plane < AV2H_FRAME_PLANE_COUNT; ++plane) {
        uint16_t row;
        for (row = 0U; row < source->plane[plane].height; ++row) {
            av2h_memory_copy(
                destination->plane[plane].data +
                    (size_t)row * destination->plane[plane].stride_samples,
                source->plane[plane].data +
                    (size_t)row * source->plane[plane].stride_samples,
                source->plane[plane].width);
        }
    }
}

static void test_workspace_model(void) {
    _Alignas(16) uint8_t memory[4096];
    Av2hFrameState frame;
    Av2hFilterWorkspaceLayout layout;
    Av2hFilterWorkspace workspace;
    Av2hFilterWorkspaceStorage storage;
    av2h_memory_fill(&frame, 0U, sizeof(frame));
    frame.width = 17U;
    frame.height = 15U;
    CHECK(av2h_filter_workspace_query(
        &frame, 1U, &layout) == AV2H_OK);
    CHECK(layout.plane_width[0] == 24U);
    CHECK(layout.plane_height[0] == 16U);
    CHECK(layout.plane_width[1] == 12U);
    CHECK(layout.plane_height[1] == 8U);
    CHECK(layout.stage_plane_bytes[0] == 384U);
    CHECK(layout.stage_plane_bytes[1] == 96U);
    CHECK(layout.stage_plane_bytes[2] == 96U);
    CHECK(layout.deblock_cell_count[0] == 24U);
    CHECK(layout.deblock_cell_count[1] == 24U);
    CHECK(layout.deblock_cell_count[2] == 24U);
    CHECK(layout.ccso_columns == 1U);
    CHECK(layout.ccso_rows == 1U);
    CHECK(layout.ccso_control_count == 1U);
    CHECK(layout.alignment == _Alignof(Av2hDeblockCell));
    CHECK(layout.size_bytes <= sizeof(memory));
    CHECK(av2h_filter_workspace_init(
        &frame, 1U, memory + 1U, sizeof(memory) - 1U, &workspace, &storage) == AV2H_INVALID_ARGUMENT);
    CHECK(av2h_filter_workspace_init(
        &frame, 1U, memory, layout.size_bytes - 1U, &workspace, &storage) == AV2H_OUT_OF_MEMORY);
    CHECK(av2h_filter_workspace_init(
        &frame, 1U, memory, sizeof(memory), &workspace, &storage) == AV2H_OK);
    CHECK(workspace.deblocked.plane[0].width == 24U);
    CHECK(workspace.cdef.plane[2].height == 8U);
    CHECK(workspace.deblock_map.columns[0] == 6U);
    CHECK(workspace.deblock_map.rows[0] == 4U);
    CHECK(workspace.ccso_controls.columns == 1U);
    CHECK(storage.deblock_cells[0] != 0);
    CHECK(storage.ccso_controls[2] != 0);
    CHECK(storage.deblock_cells[0][0].transform_width == 0U);
    CHECK(storage.ccso_controls[2][0] == 0U);

    frame.width = 160U;
    frame.height = 120U;
    CHECK(av2h_filter_workspace_query(
        &frame, 1U, &layout) == AV2H_OK);
    CHECK(layout.deblock_cell_count[0] == 1200U);
    CHECK(layout.deblock_cell_count[1] == 1200U);
    CHECK(layout.deblock_cell_count[2] == 1200U);
    CHECK(layout.ccso_columns == 3U);
    CHECK(layout.ccso_rows == 2U);
    CHECK(layout.ccso_control_count == 6U);
    frame.ccso_unit_size = 256U;
    CHECK(av2h_filter_workspace_query(
        &frame, 1U, &layout) == AV2H_OK);
    CHECK(layout.ccso_columns == 1U);
    CHECK(layout.ccso_rows == 1U);
    CHECK(layout.ccso_control_count == 1U);
    frame.ccso_unit_size = 63U;
    CHECK(av2h_filter_workspace_query(
        &frame, 1U, &layout) ==
          AV2H_INVALID_ARGUMENT);

    frame.width = 0U;
    CHECK(av2h_filter_workspace_query(
        &frame, 1U, &layout) ==
          AV2H_INVALID_ARGUMENT);
}

static void test_frame_decode_workspace_model(void) {
    static _Alignas(max_align_t) uint8_t memory[4U * 1024U * 1024U];
    Av2hSequenceState sequence;
    Av2hFrameState frame;
    Av2hFrameDecodeWorkspaceLayout layout;
    Av2hFrameDecodeWorkspace workspace;
    Av2hFilterWorkspace filter_workspace;
    Av2hFilterWorkspaceStorage filter_storage;
    av2h_memory_fill(&sequence, 0U, sizeof(sequence));
    av2h_memory_fill(&frame, 0U, sizeof(frame));
    sequence.info.bit_depth_idc = 1U;
    sequence.superblock_size = 64U;
    frame.width = 17U;
    frame.height = 15U;
    CHECK(av2h_frame_decode_workspace_query(
        &sequence, &frame, 1U, NULL, &layout) == AV2H_OK);
    CHECK(layout.size_bytes != 0U);
    CHECK(layout.alignment != 0U);
    CHECK(layout.size_bytes <= sizeof(memory));
    CHECK(av2h_frame_decode_workspace_init(
        &sequence, &frame, 1U, &layout, memory, layout.size_bytes, &workspace,
        &filter_workspace, &filter_storage, NULL) == AV2H_OK);

#define CHECK_FRAME_WORKSPACE_FAILURE(expected, pointer, size) \
    do { \
        av2h_memory_fill(&workspace, 0xa5U, sizeof(workspace)); \
        av2h_memory_fill( \
            &filter_workspace, 0xa5U, sizeof(filter_workspace)); \
        av2h_memory_fill(&filter_storage, 0xa5U, sizeof(filter_storage)); \
        CHECK(av2h_frame_decode_workspace_init( \
            &sequence, &frame, 1U, &layout, (pointer), (size), &workspace, \
            &filter_workspace, &filter_storage, NULL) == \
              (expected)); \
        CHECK(buffer_is_value( \
            (const uint8_t *)&workspace, sizeof(workspace), 0xa5U)); \
        CHECK(buffer_is_value( \
            (const uint8_t *)&filter_workspace, \
            sizeof(filter_workspace), 0xa5U)); \
        CHECK(buffer_is_value( \
            (const uint8_t *)&filter_storage, \
            sizeof(filter_storage), 0xa5U)); \
    } while (0)
    CHECK_FRAME_WORKSPACE_FAILURE(
        AV2H_OUT_OF_MEMORY, memory, layout.size_bytes - 1U);
    CHECK_FRAME_WORKSPACE_FAILURE(
        AV2H_INVALID_ARGUMENT, memory + 1U, layout.size_bytes);
    frame.width = 33U;
    CHECK_FRAME_WORKSPACE_FAILURE(
        AV2H_INVALID_ARGUMENT, memory, layout.size_bytes);
#undef CHECK_FRAME_WORKSPACE_FAILURE
}

static void test_frame_workspace_prepare_rejection(size_t bytes_per_sample) {
    static _Alignas(max_align_t) uint8_t memory[4U * 1024U * 1024U];
    _Alignas(uint16_t) uint8_t output[1024U];
    Av2hSequenceState sequence;
    Av2hFrameState frame;
    Av2hFrameDecodeWorkspaceLayout decode_layout;
    Av2hFilterWorkspaceLayout filter_layout;
    Av2hFrameDecodeWorkspace workspace;
    Av2hFilterWorkspace filter_workspace;
    Av2hFilterWorkspaceStorage filter_storage;
    Av2hFrameDecodeResult result;
    size_t output_size = 0U;
    av2h_memory_fill(&sequence, 0U, sizeof(sequence));
    av2h_memory_fill(&frame, 0U, sizeof(frame));
    av2h_memory_fill(&result, 0U, sizeof(result));
    sequence.info.bit_depth_idc = bytes_per_sample == 1U ? 1U : 0U;
    sequence.superblock_size = 64U;
    frame.width = 17U;
    frame.height = 15U;
    CHECK(av2h_frame_decode_workspace_query(
        &sequence, &frame, bytes_per_sample, NULL, &decode_layout) == AV2H_OK);
    CHECK(decode_layout.size_bytes <= sizeof(memory));
    CHECK(av2h_frame_decode_workspace_init(
        &sequence, &frame, bytes_per_sample, &decode_layout, memory, decode_layout.size_bytes,
        &workspace, &filter_workspace, &filter_storage, NULL) == AV2H_OK);
    CHECK(av2h_planar_output_size(
        &frame, bytes_per_sample, &output_size) == AV2H_OK);
    CHECK(output_size <= sizeof(output));

#define CHECK_PREPARE_FAILURE(pointer, result_pointer)                        \
    do {                                                                       \
        av2h_memory_fill(memory, 0xa5U, decode_layout.size_bytes);                  \
        av2h_memory_fill(output, 0xa5U, sizeof(output));                         \
        CHECK(av2h_frame_workspace_prepare(                                   \
              &sequence, &frame, &workspace, (uint8_t *)(pointer),        \
              output_size,                                                \
                  (result_pointer), &filter_layout) ==                        \
              AV2H_INVALID_ARGUMENT);                                         \
        CHECK(buffer_is_value(memory, decode_layout.size_bytes, 0xa5U));            \
        CHECK(buffer_is_value(output, sizeof(output), 0xa5U));                   \
    } while (0)
    CHECK_PREPARE_FAILURE(
        bytes_per_sample == 1U ? (void *)workspace.coded[0].data
                              : (void *)workspace.coded_u16[0].data, &result);
    CHECK_PREPARE_FAILURE(
        bytes_per_sample == 1U ? (void *)filter_workspace.cdef.plane[1].data
                              : (void *)filter_workspace.cdef_u16.plane[1].data, &result);
    CHECK_PREPARE_FAILURE(workspace.tile_context.luma_mode_above, &result);
    CHECK_PREPARE_FAILURE(&workspace.decode_scratch->tile_decoder, &result);
    CHECK_PREPARE_FAILURE(workspace.decode_scratch->active_blocks, &result);
    CHECK_PREPARE_FAILURE(workspace.decode_scratch->pending_chroma_leaves, &result);
    CHECK_PREPARE_FAILURE(workspace.decode_scratch->pending_chroma_blocks, &result);
    CHECK_PREPARE_FAILURE(&workspace.decode_scratch->preparation, &result);
    CHECK_PREPARE_FAILURE(&workspace.decode_scratch->syntax, &result);
    CHECK_PREPARE_FAILURE(&workspace.decode_scratch->group, &result);
    frame.using_qmatrix = 1U;
    frame.custom_qm_bitmap = 1U;
    CHECK_PREPARE_FAILURE(output, &result);
    frame.using_qmatrix = 0U;
    frame.custom_qm_bitmap = 0U;
    frame.ccso[0].enabled = 1U;
    CHECK_PREPARE_FAILURE(output, &result);
    frame.ccso[0].enabled = 0U;
    frame.restoration_frame_filters_on[0] = 1U;
    CHECK_PREPARE_FAILURE(output, &result);
    frame.restoration_frame_filters_on[0] = 0U;
    CHECK_PREPARE_FAILURE(
        (uint8_t *)workspace.decode_scratch + sizeof(*workspace.decode_scratch) - 1U, &result);
    {
        Av2hFrameDecodeScratch *saved = workspace.decode_scratch;
        workspace.decode_scratch = NULL;
        CHECK_PREPARE_FAILURE(output, &result);
        workspace.decode_scratch = (Av2hFrameDecodeScratch *)((uint8_t *)saved + 1U);
        CHECK_PREPARE_FAILURE(output, &result);
        workspace.decode_scratch = saved;
    }
    if (bytes_per_sample == 1U) {
        CHECK_PREPARE_FAILURE(workspace.reconstruction_scratch, &result);
        CHECK_PREPARE_FAILURE(workspace.reconstruction_scratch->reconstruction.residual, &result);
        CHECK_PREPARE_FAILURE(workspace.reconstruction_scratch->reconstruction.pixels, &result);
        CHECK_PREPARE_FAILURE(
            (uint8_t *)workspace.reconstruction_scratch +
                sizeof(*workspace.reconstruction_scratch) - 1U, &result);
    } else {
        CHECK_PREPARE_FAILURE(workspace.reconstruction_scratch_u16, &result);
        CHECK_PREPARE_FAILURE(
            workspace.reconstruction_scratch_u16->reconstruction.residual, &result);
        CHECK_PREPARE_FAILURE(workspace.reconstruction_scratch_u16->reconstruction.pixels, &result);
        CHECK_PREPARE_FAILURE(
            (uint8_t *)workspace.reconstruction_scratch_u16 +
                sizeof(*workspace.reconstruction_scratch_u16) - sizeof(uint16_t), &result);
    }
    CHECK_PREPARE_FAILURE((uint8_t *)&result, &result);
    frame.width = 33U;
    CHECK_PREPARE_FAILURE(output, &result);
#undef CHECK_PREPARE_FAILURE
}

static void test_filter_pipeline(void) {
    _Alignas(16) uint8_t actual_memory[4096];
    _Alignas(16) uint8_t expected_memory[4096];
    uint8_t actual_y[64];
    uint8_t actual_u[16];
    uint8_t actual_v[16];
    uint8_t expected_y[64];
    uint8_t expected_u[16];
    uint8_t expected_v[16];
    uint8_t original_y[64];
    uint8_t cdef_y[64];
    Av2hFilterPlanes actual;
    Av2hFilterPlanes expected;
    Av2hFilterWorkspace actual_workspace;
    Av2hFilterWorkspace expected_workspace;
    Av2hFilterWorkspaceStorage actual_storage;
    Av2hFilterWorkspaceStorage expected_storage;
    Av2hFilterWorkspaceLayout layout;
    Av2hSequenceState sequence;
    Av2hFrameState frame;
    Av2hFrameSyntaxStorage syntax_storage = {0};
    size_t row;
    size_t column;
    av2h_memory_fill(&sequence, 0U, sizeof(sequence));
    av2h_memory_fill(&frame, 0U, sizeof(frame));
    av2h_frame_syntax_storage_bind(&frame, &syntax_storage);
    frame.width = 8U;
    frame.height = 8U;
    frame.deblock_enabled[0] = 1U;
    frame.deblock_enabled[1] = 1U;
    frame.cdef_strength_count = 1U;
    frame.cdef_on_skip_transform = 1U;
    frame.cdef_damping = 5U;
    frame.cdef_y_strength[0] = 58U;
    frame.cdef_uv_strength[0] = 56U;
    frame.ccso[0].enabled = 1U;
    frame.ccso[0].band_only = 1U;
    frame.ccso[0].offset_count = 1U;
    frame.ccso[0].filter_offset[0] = 1;
    frame.gdf_mode = 1U;
    frame.gdf_qp_index = 3U;
    frame.gdf_scale_index = 0U;
    sequence.enable_cdef = 1U;
    sequence.enable_ccso = 1U;
    sequence.enable_gdf = 1U;
    for (row = 0U; row < 8U; ++row) {
        for (column = 0U; column < 8U; ++column) {
            actual_y[row * 8U + column] = (uint8_t)(
                (column < 4U ? 100U : 104U) +
                (row < 4U ? 0U : 2U));
        }
    }
    for (column = 0U; column < 16U; ++column) {
        actual_u[column] = column < 8U ? 90U : 94U;
        actual_v[column] = column < 8U ? 80U : 84U;
    }
    av2h_memory_copy(original_y, actual_y, sizeof(original_y));
    av2h_memory_copy(expected_y, actual_y, sizeof(actual_y));
    av2h_memory_copy(expected_u, actual_u, sizeof(actual_u));
    av2h_memory_copy(expected_v, actual_v, sizeof(actual_v));
    initialize_planes(&actual, actual_y, actual_u, actual_v);
    initialize_planes(&expected, expected_y, expected_u, expected_v);
    CHECK(av2h_filter_workspace_query(
        &frame, 1U, &layout) == AV2H_OK);
    CHECK(av2h_filter_workspace_init(
        &frame, 1U, actual_memory, sizeof(actual_memory), &actual_workspace,
        &actual_storage) == AV2H_OK);
    CHECK(av2h_filter_workspace_init(
        &frame, 1U, expected_memory, sizeof(expected_memory),
        &expected_workspace, &expected_storage) == AV2H_OK);
    populate_workspace_maps(&layout, &actual_storage, 128U);
    populate_workspace_maps(&layout, &expected_storage, 128U);
    actual_storage.ccso_controls[0][0] = 1U;
    expected_storage.ccso_controls[0][0] = 1U;

    copy_test_planes(&expected_workspace.deblocked, &expected);
    CHECK(av2h_deblock_filter_frame(
              &expected_workspace.deblocked, &sequence, &frame,
              &expected_workspace.deblock_map) == AV2H_OK);
    CHECK(av2h_memory_compare(
              original_y, expected_workspace.deblocked.plane[0].data,
              sizeof(original_y)) != 0);
    CHECK(av2h_cdef_filter_rows(
        &expected_workspace.cdef, &expected_workspace.deblocked, NULL, &frame,
        NULL, 0U, SIZE_MAX) == AV2H_OK);
    av2h_memory_copy(
        cdef_y, expected_workspace.cdef.plane[0].data, sizeof(cdef_y));
    CHECK(av2h_ccso_filter_rows(
        &expected_workspace.cdef, expected_workspace.deblocked.plane[0].data,
        expected_workspace.deblocked.plane[0].stride_samples, NULL, &frame,
        &expected_workspace.ccso_controls, 0U, SIZE_MAX) == AV2H_OK);
    CHECK(av2h_memory_compare(
              cdef_y, expected_workspace.cdef.plane[0].data,
              sizeof(cdef_y)) != 0);
    CHECK(av2h_gdf_filter_frame(
        &expected.plane[0], &expected_workspace.cdef.plane[0],
        &expected_workspace.cdef.plane[0],
        &expected_workspace.deblocked.plane[0], NULL, &frame, NULL) == AV2H_OK);
    av2h_memory_copy(
        expected.plane[1].data,
        expected_workspace.cdef.plane[1].data,
        expected_workspace.cdef.plane[1].width *
            expected_workspace.cdef.plane[1].height);
    av2h_memory_copy(
        expected.plane[2].data,
        expected_workspace.cdef.plane[2].data,
        expected_workspace.cdef.plane[2].width *
            expected_workspace.cdef.plane[2].height);

    CHECK(av2h_filter_frame(
              &actual, &sequence, &frame, &actual_workspace, NULL) == AV2H_OK);
    CHECK(av2h_memory_compare(actual_y, expected_y, sizeof(actual_y)) == 0);
    CHECK(av2h_memory_compare(actual_u, expected_u, sizeof(actual_u)) == 0);
    CHECK(av2h_memory_compare(actual_v, expected_v, sizeof(actual_v)) == 0);
    CHECK(av2h_memory_compare(
              actual_workspace.deblocked.plane[0].data,
              expected_workspace.deblocked.plane[0].data,
              sizeof(actual_y)) == 0);
    CHECK(av2h_memory_compare(
              actual_workspace.cdef.plane[0].data,
              expected_workspace.cdef.plane[0].data,
              sizeof(actual_y)) == 0);
}

static void test_disabled_filters_no_op(void) {
    _Alignas(16) uint8_t memory[4096];
    uint8_t y[64];
    uint8_t u[16];
    uint8_t v[16];
    uint8_t expected_y[64];
    uint8_t expected_u[16];
    uint8_t expected_v[16];
    Av2hFilterPlanes planes;
    Av2hFilterWorkspace workspace;
    Av2hFilterWorkspaceStorage storage;
    Av2hFilterWorkspaceLayout layout;
    Av2hSequenceState sequence;
    Av2hFrameState frame;
    size_t index;
    av2h_memory_fill(&sequence, 0U, sizeof(sequence));
    av2h_memory_fill(&frame, 0U, sizeof(frame));
    frame.width = 8U;
    frame.height = 8U;
    for (index = 0U; index < sizeof(y); ++index) {
        y[index] = (uint8_t)(index * 3U + 7U);
        expected_y[index] = y[index];
    }
    for (index = 0U; index < sizeof(u); ++index) {
        u[index] = (uint8_t)(index * 5U + 11U);
        v[index] = (uint8_t)(index * 7U + 13U);
        expected_u[index] = u[index];
        expected_v[index] = v[index];
    }
    initialize_planes(&planes, y, u, v);
    CHECK(av2h_filter_workspace_query(
        &frame, 1U, &layout) == AV2H_OK);
    CHECK(av2h_filter_workspace_init(
        &frame, 1U, memory, sizeof(memory), &workspace, &storage) == AV2H_OK);
    populate_workspace_maps(&layout, &storage, 208U);
    for (index = 0U; index < AV2H_FRAME_PLANE_COUNT; ++index) {
        av2h_memory_fill(workspace.deblocked.plane[index].data, 0xa5U,
                        layout.stage_plane_bytes[index]);
        av2h_memory_fill(workspace.cdef.plane[index].data, 0xa5U,
                        layout.stage_plane_bytes[index]);
    }
    CHECK(av2h_filter_frame(
              &planes, &sequence, &frame, &workspace, NULL) == AV2H_OK);
    CHECK(av2h_memory_compare(y, expected_y, sizeof(y)) == 0);
    CHECK(av2h_memory_compare(u, expected_u, sizeof(u)) == 0);
    CHECK(av2h_memory_compare(v, expected_v, sizeof(v)) == 0);
    for (index = 0U; index < AV2H_FRAME_PLANE_COUNT; ++index) {
        CHECK(buffer_is_value(workspace.deblocked.plane[index].data,
                              layout.stage_plane_bytes[index], 0xa5U));
        CHECK(buffer_is_value(workspace.cdef.plane[index].data,
                              layout.stage_plane_bytes[index], 0xa5U));
    }
}

static void test_visible_i420_crop(void) {
    uint8_t y[26U * 16U];
    uint8_t u[14U * 8U];
    uint8_t v[14U * 8U];
    uint8_t output[403U];
    size_t capacities[AV2H_FRAME_PLANE_COUNT] = {
        sizeof(y), sizeof(u), sizeof(v)
    };
    Av2hFilterPlanes coded = {
        {
            { y, 26U, 24U, 16U },
            { u, 14U, 12U, 8U },
            { v, 14U, 12U, 8U }
        }
    };
    Av2hFrameState frame;
    size_t expected_size = 0U;
    size_t offset;
    size_t row;
    av2h_memory_fill(&frame, 0U, sizeof(frame));
    frame.width = 17U;
    frame.height = 15U;
    av2h_memory_fill(y, 0xeeU, sizeof(y));
    av2h_memory_fill(u, 0xeeU, sizeof(u));
    av2h_memory_fill(v, 0xeeU, sizeof(v));
    for (row = 0U; row < 15U; ++row) {
        size_t column;
        for (column = 0U; column < 17U; ++column) {
            y[row * 26U + column] = (uint8_t)(row + column);
        }
    }
    for (row = 0U; row < 8U; ++row) {
        size_t column;
        for (column = 0U; column < 9U; ++column) {
            u[row * 14U + column] = (uint8_t)(40U + row + column);
            v[row * 14U + column] = (uint8_t)(90U + row + column);
        }
    }
    CHECK(av2h_planar_output_size(
        &frame, 1U, &expected_size) == AV2H_OK);
    CHECK(expected_size == 399U);
    av2h_memory_fill(output, 0xa5U, sizeof(output));
    CHECK(av2h_copy_visible_planar_private(
        &frame, &coded, capacities, output, expected_size - 1U, NULL) == AV2H_OUT_OF_MEMORY);
    CHECK(buffer_is_value(output, sizeof(output), 0xa5U));
    CHECK(av2h_copy_visible_planar_private(
        &frame, &coded, capacities, output, sizeof(output), NULL) == AV2H_OK);
    offset = 0U;
    for (row = 0U; row < 15U; ++row) {
        CHECK(av2h_memory_compare(
                  output + offset, y + row * 26U, 17U) == 0);
        offset += 17U;
    }
    for (row = 0U; row < 8U; ++row) {
        CHECK(av2h_memory_compare(
                  output + offset, u + row * 14U, 9U) == 0);
        offset += 9U;
    }
    for (row = 0U; row < 8U; ++row) {
        CHECK(av2h_memory_compare(
                  output + offset, v + row * 14U, 9U) == 0);
        offset += 9U;
    }
    CHECK(offset == expected_size);
    CHECK(buffer_is_value(
              output + expected_size,
              sizeof(output) - expected_size, 0xa5U));
}

static void test_deblock_edge(void) {
    uint8_t pixels[16U * 12U];
    Av2hFilterPlane plane = { pixels, 16U, 16U, 12U };
    size_t row;
    size_t column;
    for (row = 0U; row < 12U; ++row) {
      for (column = 0U; column < 16U; ++column) {
        pixels[row * 16U + column] = column < 8U ? 100U : 104U;
      }
    }
    CHECK(av2h_deblock_edge(&plane, 8U, 2U, 1U, 4U, 4U, 3U, 3U) ==
        AV2H_OK);
    for (row = 2U; row < 6U; ++row) {
      CHECK(pixels[row * 16U + 7U] == 101U);
      CHECK(pixels[row * 16U + 8U] == 103U);
    }
    CHECK(pixels[1U * 16U + 7U] == 100U);
    CHECK(pixels[6U * 16U + 8U] == 104U);

    CHECK(av2h_deblock_edge(&plane, 2U, 4U, 0U, 4U, 4U, 3U, 3U) ==
        AV2H_OK);
    CHECK(av2h_deblock_edge(&plane, 2U, 4U, 0U, 4U, 4U, 0U, 3U) ==
        AV2H_OK);
    CHECK(av2h_deblock_edge(&plane, 2U, 2U, 0U, 4U, 4U, 3U, 3U) ==
        AV2H_INVALID_ARGUMENT);
    CHECK(av2h_deblock_edge(&plane, 8U, 2U, 1U, 5U, 6U, 3U, 3U) ==
        AV2H_INVALID_ARGUMENT);
}

static void test_deblock_edge_u16(void) {
    uint16_t pixels[16U * 12U];
    Av2hFilterPlaneU16 plane = { pixels, 16U, 16U, 12U };
    size_t row;
    size_t column;
    for (row = 0U; row < 12U; ++row) {
        for (column = 0U; column < 16U; ++column) {
            pixels[row * 16U + column] = column < 8U ? 400U : 416U;
        }
    }
    CHECK(av2h_deblock_edge_u16(
              &plane, 8U, 2U, 1U, 4U, 4U, 12U, 12U, &av2h_sample_domain_10bit) == AV2H_OK);
    for (row = 2U; row < 6U; ++row) {
        CHECK(pixels[row * 16U + 7U] == 405U);
        CHECK(pixels[row * 16U + 8U] == 411U);
    }
    CHECK(pixels[1U * 16U + 7U] == 400U);
    CHECK(pixels[6U * 16U + 8U] == 416U);

    for (row = 0U; row < 12U; ++row) {
        for (column = 0U; column < 16U; ++column) {
            pixels[row * 16U + column] = row < 8U ? 400U : 416U;
        }
    }
    CHECK(av2h_deblock_edge_u16(
              &plane, 2U, 8U, 0U, 4U, 4U, 12U, 12U, &av2h_sample_domain_10bit) == AV2H_OK);
    for (column = 2U; column < 6U; ++column) {
        CHECK(pixels[7U * 16U + column] == 405U);
        CHECK(pixels[8U * 16U + column] == 411U);
    }
    CHECK(pixels[7U * 16U + 1U] == 400U);
    CHECK(pixels[8U * 16U + 6U] == 416U);

    for (row = 0U; row < 12U; ++row) {
        for (column = 0U; column < 16U; ++column) {
            pixels[row * 16U + column] = column < 8U ? 400U : 416U;
        }
    }
    CHECK(av2h_deblock_edge_u16(
              &plane, 8U, 2U, 1U, 4U, 4U, 0U, 12U, &av2h_sample_domain_10bit) == AV2H_OK);
    CHECK(pixels[2U * 16U + 7U] == 400U);
    CHECK(pixels[2U * 16U + 8U] == 416U);

    for (row = 0U; row < 12U; ++row) {
        for (column = 0U; column < 16U; ++column) {
            pixels[row * 16U + column] = 0U;
        }
    }
    CHECK(av2h_deblock_edge_u16(
              &plane, 8U, 2U, 1U, 4U, 4U, 12U, 12U, &av2h_sample_domain_10bit) == AV2H_OK);
    CHECK(pixels[2U * 16U + 7U] == 0U);
    CHECK(pixels[2U * 16U + 8U] == 0U);
    for (row = 0U; row < 12U; ++row) {
        for (column = 0U; column < 16U; ++column) {
            pixels[row * 16U + column] = 1023U;
        }
    }
    CHECK(av2h_deblock_edge_u16(
              &plane, 8U, 2U, 1U, 4U, 4U, 12U, 12U, &av2h_sample_domain_10bit) == AV2H_OK);
    CHECK(pixels[2U * 16U + 7U] == 1023U);
    CHECK(pixels[2U * 16U + 8U] == 1023U);
}

static void test_deblock_asymmetric_lengths(void) {
    static const uint8_t expected_full[16] = {
        101U, 102U, 104U, 105U, 106U, 107U, 108U, 109U,
        111U, 112U, 113U, 114U, 115U, 116U, 118U, 119U
    };
    static const uint8_t expected_capped[16] = {
        100U, 100U, 102U, 103U, 105U, 106U, 108U, 109U,
        111U, 112U, 113U, 114U, 115U, 116U, 118U, 119U
    };
    uint8_t full[4U * 25U];
    uint8_t capped[4U * 25U];
    Av2hFilterPlane full_plane = { full, 4U, 4U, 25U };
    Av2hFilterPlane capped_plane = { capped, 4U, 4U, 25U };
    size_t row;
    size_t column;
    for (row = 0U; row < 25U; ++row) {
        for (column = 0U; column < 4U; ++column) {
            full[row * 4U + column] = row < 16U ? 100U : 120U;
            capped[row * 4U + column] = row < 16U ? 100U : 120U;
        }
    }
    CHECK(av2h_deblock_edge(
              &full_plane, 0U, 16U, 0U, 18U, 18U, 255U, 255U) ==
          AV2H_OK);
    CHECK(av2h_deblock_edge(
              &capped_plane, 0U, 16U, 0U, 14U, 18U, 255U, 255U) ==
          AV2H_OK);
    for (row = 0U; row < 16U; ++row) {
        CHECK(full[(row + 8U) * 4U] == expected_full[row]);
        CHECK(capped[(row + 8U) * 4U] == expected_capped[row]);
    }
}

static void test_deblock_frame(void) {
    uint8_t y[16U * 8U];
    uint8_t u[8U * 4U];
    uint8_t v[8U * 4U];
    Av2hDeblockCell y_cells[4U * 2U];
    Av2hDeblockCell u_cells[2U];
    Av2hDeblockCell v_cells[2U];
    Av2hFilterPlanes planes;
    Av2hDeblockMap map;
    Av2hSequenceState sequence;
    Av2hFrameState frame;
    size_t row;
    size_t column;
    av2h_memory_fill(&sequence, 0U, sizeof(sequence));
    av2h_memory_fill(&frame, 0U, sizeof(frame));
    av2h_memory_fill(&map, 0U, sizeof(map));
    for (row = 0U; row < 8U; ++row) {
        for (column = 0U; column < 16U; ++column) {
            y[row * 16U + column] = column < 8U ? 100U : 104U;
        }
    }
    av2h_memory_fill(u, 90U, sizeof(u));
    av2h_memory_fill(v, 80U, sizeof(v));
    planes.plane[0] = (Av2hFilterPlane){ y, 16U, 16U, 8U };
    planes.plane[1] = (Av2hFilterPlane){ u, 8U, 8U, 4U };
    planes.plane[2] = (Av2hFilterPlane){ v, 8U, 8U, 4U };
    for (row = 0U; row < 2U; ++row) {
        for (column = 0U; column < 4U; ++column) {
            Av2hDeblockCell *cell = &y_cells[row * 4U + column];
            *cell = (Av2hDeblockCell){
                (uint16_t)column, (uint16_t)row,
                (uint16_t)column, (uint16_t)row,
                4U, 4U, 128U, 0U, 0U
            };
        }
    }
    for (column = 0U; column < 2U; ++column) {
        u_cells[column] = (Av2hDeblockCell){
            (uint16_t)column, 0U, (uint16_t)column, 0U,
            4U, 4U, 128U, 0U, 0U
        };
        v_cells[column] = u_cells[column];
    }
    map.plane[0] = y_cells;
    map.plane[1] = u_cells;
    map.plane[2] = v_cells;
    map.stride_cells[0] = 4U;
    map.stride_cells[1] = 2U;
    map.stride_cells[2] = 2U;
    map.columns[0] = 4U;
    map.columns[1] = 2U;
    map.columns[2] = 2U;
    map.rows[0] = 2U;
    map.rows[1] = 1U;
    map.rows[2] = 1U;
    frame.width = 16U;
    frame.height = 8U;
    frame.deblock_enabled[0] = 1U;
    CHECK(av2h_deblock_filter_frame(
              &planes, &sequence, &frame, &map) == AV2H_OK);
    for (row = 0U; row < 8U; ++row) {
        CHECK(y[row * 16U + 7U] == 101U);
        CHECK(y[row * 16U + 8U] == 103U);
    }
    map.columns[0] = 3U;
    y[0] = 77U;
    CHECK(av2h_deblock_filter_frame(
              &planes, &sequence, &frame, &map) == AV2H_INVALID_ARGUMENT);
    CHECK(y[0] == 77U);
}

static void test_deblock_frame_u16(void) {
    uint16_t y[16U * 8U];
    uint16_t u[8U * 4U];
    uint16_t v[8U * 4U];
    Av2hDeblockCell y_cells[4U * 2U];
    Av2hDeblockCell u_cells[2U];
    Av2hDeblockCell v_cells[2U];
    Av2hFilterPlanesU16 planes;
    Av2hDeblockMap map;
    Av2hSequenceState sequence;
    Av2hFrameState frame;
    size_t row;
    size_t column;
    av2h_memory_fill(&sequence, 0U, sizeof(sequence));
    av2h_memory_fill(&frame, 0U, sizeof(frame));
    av2h_memory_fill(&map, 0U, sizeof(map));
    for (row = 0U; row < 8U; ++row) {
        for (column = 0U; column < 16U; ++column) {
            y[row * 16U + column] = column < 8U ? 400U : 416U;
        }
    }
    for (row = 0U; row < 4U; ++row) {
        for (column = 0U; column < 8U; ++column) {
            u[row * 8U + column] = 360U;
            v[row * 8U + column] = 320U;
        }
    }
    planes.plane[0] = (Av2hFilterPlaneU16){ y, 16U, 16U, 8U };
    planes.plane[1] = (Av2hFilterPlaneU16){ u, 8U, 8U, 4U };
    planes.plane[2] = (Av2hFilterPlaneU16){ v, 8U, 8U, 4U };
    for (row = 0U; row < 2U; ++row) {
        for (column = 0U; column < 4U; ++column) {
            y_cells[row * 4U + column] = (Av2hDeblockCell){
                (uint16_t)column, (uint16_t)row,
                (uint16_t)column, (uint16_t)row,
                4U, 4U, 128U, 0U, 0U
            };
        }
    }
    for (column = 0U; column < 2U; ++column) {
        u_cells[column] = (Av2hDeblockCell){
            (uint16_t)column, 0U, (uint16_t)column, 0U,
            4U, 4U, 128U, 0U, 0U
        };
        v_cells[column] = u_cells[column];
    }
    map.plane[0] = y_cells;
    map.plane[1] = u_cells;
    map.plane[2] = v_cells;
    map.stride_cells[0] = 4U;
    map.stride_cells[1] = 2U;
    map.stride_cells[2] = 2U;
    map.columns[0] = 4U;
    map.columns[1] = 2U;
    map.columns[2] = 2U;
    map.rows[0] = 2U;
    map.rows[1] = 1U;
    map.rows[2] = 1U;
    frame.width = 16U;
    frame.height = 8U;
    frame.deblock_enabled[0] = 1U;
    CHECK(av2h_deblock_filter_frame_u16(
              &planes, &sequence, &frame, &map, &av2h_sample_domain_10bit) == AV2H_OK);
    for (row = 0U; row < 8U; ++row) {
        CHECK(y[row * 16U + 7U] == 404U);
        CHECK(y[row * 16U + 8U] == 412U);
    }

    for (row = 0U; row < 8U; ++row) {
        for (column = 0U; column < 16U; ++column) {
            y[row * 16U + column] = column < 8U ? 400U : 416U;
        }
    }
    y_cells[1].lossless = 1U;
    CHECK(av2h_deblock_filter_frame_u16(
              &planes, &sequence, &frame, &map, &av2h_sample_domain_10bit) == AV2H_OK);
    CHECK(y[7U] == 400U && y[8U] == 412U);
    for (row = 0U; row < 8U; ++row) {
        for (column = 0U; column < 16U; ++column) {
            y[row * 16U + column] = column < 8U ? 400U : 416U;
        }
    }
    y_cells[2].lossless = 1U;
    CHECK(av2h_deblock_filter_frame_u16(
              &planes, &sequence, &frame, &map, &av2h_sample_domain_10bit) == AV2H_OK);
    CHECK(y[7U] == 400U && y[8U] == 416U);
    map.columns[0] = 3U;
    y[0] = 77U;
    CHECK(av2h_deblock_filter_frame_u16(
              &planes, &sequence, &frame, &map, &av2h_sample_domain_10bit) == AV2H_INVALID_ARGUMENT);
    CHECK(y[0] == 77U);
}

static void test_deblock_stage_u16_odd_noop(void) {
    uint16_t source_y[24U * 16U];
    uint16_t source_u[12U * 8U];
    uint16_t source_v[12U * 8U];
    uint16_t destination_y[24U * 16U];
    uint16_t destination_u[12U * 8U];
    uint16_t destination_v[12U * 8U];
    Av2hDeblockCell y_cells[6U * 4U];
    Av2hDeblockCell u_cells[3U * 2U];
    Av2hDeblockCell v_cells[3U * 2U];
    Av2hFilterPlanesU16 reconstructed = { 0 };
    Av2hFilterWorkspace workspace = { 0 };
    Av2hSequenceState sequence = { 0 };
    Av2hFrameState frame = { 0 };
    size_t plane;
    size_t index;
    uint16_t *sources[3U] = { source_y, source_u, source_v };
    uint16_t *destinations[3U] = {
        destination_y, destination_u, destination_v
    };
    Av2hDeblockCell *cells[3U] = { y_cells, u_cells, v_cells };
    const size_t widths[3U] = { 24U, 12U, 12U };
    const size_t heights[3U] = { 16U, 8U, 8U };
    const size_t columns[3U] = { 6U, 3U, 3U };
    const size_t rows[3U] = { 4U, 2U, 2U };
    frame.width = 17U;
    frame.height = 15U;
    for (plane = 0U; plane < 3U; ++plane) {
        for (index = 0U; index < widths[plane] * heights[plane]; ++index) {
            sources[plane][index] = index == 0U ? 0U :
                index + 1U == widths[plane] * heights[plane] ? 1023U :
                (uint16_t)((index * 37U + plane * 101U) & 1023U);
            destinations[plane][index] = 0xa5U;
        }
        reconstructed.plane[plane] = (Av2hFilterPlaneU16){
            sources[plane], widths[plane],
            (uint16_t)widths[plane], (uint16_t)heights[plane]
        };
        workspace.deblocked_u16.plane[plane] = (Av2hFilterPlaneU16){
            destinations[plane], widths[plane],
            (uint16_t)widths[plane], (uint16_t)heights[plane]
        };
        workspace.deblock_map.plane[plane] = cells[plane];
        workspace.deblock_map.stride_cells[plane] = columns[plane];
        workspace.deblock_map.columns[plane] = columns[plane];
        workspace.deblock_map.rows[plane] = rows[plane];
        for (index = 0U; index < columns[plane] * rows[plane]; ++index) {
            size_t column = index % columns[plane];
            size_t row = index / columns[plane];
            cells[plane][index] = (Av2hDeblockCell){
                (uint16_t)column, (uint16_t)row,
                (uint16_t)column, (uint16_t)row,
                4U, 4U, 128U, 0U, 0U
            };
        }
    }
    CHECK(av2h_deblock_stage_u16(
              &reconstructed, &sequence, &frame, &workspace, &av2h_sample_domain_10bit) == AV2H_OK);
    for (plane = 0U; plane < 3U; ++plane) {
        CHECK(av2h_memory_compare(
                  sources[plane], destinations[plane],
                  widths[plane] * heights[plane] * sizeof(uint16_t)) == 0);
    }
    sequence.info.bit_depth_idc = 1U;
    destination_y[0] = 0xa5U;
    CHECK(av2h_deblock_stage_u16(
              &reconstructed, &sequence, &frame, &workspace, &av2h_sample_domain_10bit) ==
          AV2H_INVALID_ARGUMENT);
    CHECK(destination_y[0] == 0xa5U);
}

static void test_deblock_skip_and_lossless(void) {
    uint8_t y[16U * 8U];
    uint8_t u[8U * 4U];
    uint8_t v[8U * 4U];
    Av2hDeblockCell y_cells[4U * 2U];
    Av2hDeblockCell u_cells[2U];
    Av2hDeblockCell v_cells[2U];
    Av2hFilterPlanes planes;
    Av2hDeblockMap map;
    Av2hSequenceState sequence;
    Av2hFrameState frame;
    size_t row;
    size_t column;
    av2h_memory_fill(&sequence, 0U, sizeof(sequence));
    av2h_memory_fill(&frame, 0U, sizeof(frame));
    av2h_memory_fill(&map, 0U, sizeof(map));
    av2h_memory_fill(u, 90U, sizeof(u));
    av2h_memory_fill(v, 80U, sizeof(v));
    planes.plane[0] = (Av2hFilterPlane){ y, 16U, 16U, 8U };
    planes.plane[1] = (Av2hFilterPlane){ u, 8U, 8U, 4U };
    planes.plane[2] = (Av2hFilterPlane){ v, 8U, 8U, 4U };
    for (row = 0U; row < 2U; ++row) {
        for (column = 0U; column < 4U; ++column) {
            y_cells[row * 4U + column] = (Av2hDeblockCell){
                0U,
                0U,
                (uint16_t)(column < 2U ? 0U : 2U),
                0U,
                4U,
                4U,
                128U,
                0U,
                0U
            };
        }
    }
    for (column = 0U; column < 2U; ++column) {
        u_cells[column] = (Av2hDeblockCell){
            0U, 0U, 0U, 0U, 4U, 4U, 128U, 0U, 0U
        };
        v_cells[column] = u_cells[column];
    }
    map.plane[0] = y_cells;
    map.plane[1] = u_cells;
    map.plane[2] = v_cells;
    map.stride_cells[0] = 4U;
    map.stride_cells[1] = 2U;
    map.stride_cells[2] = 2U;
    map.columns[0] = 4U;
    map.columns[1] = 2U;
    map.columns[2] = 2U;
    map.rows[0] = 2U;
    map.rows[1] = 1U;
    map.rows[2] = 1U;
    frame.width = 16U;
    frame.height = 8U;
    frame.deblock_enabled[0] = 1U;

    for (row = 0U; row < 8U; ++row) {
        for (column = 0U; column < 16U; ++column) {
            y[row * 16U + column] = column < 8U ? 100U : 104U;
        }
    }
    y_cells[2].skip = 1U;
    CHECK(av2h_deblock_filter_frame(
              &planes, &sequence, &frame, &map) == AV2H_OK);
    CHECK(y[7U] == 100U && y[8U] == 104U);

    for (row = 0U; row < 8U; ++row) {
        for (column = 0U; column < 16U; ++column) {
            y[row * 16U + column] = column < 8U ? 100U : 104U;
        }
    }
    y_cells[2].skip = 0U;
    CHECK(av2h_deblock_filter_frame(
              &planes, &sequence, &frame, &map) == AV2H_OK);
    CHECK(y[7U] == 101U && y[8U] == 103U);

    for (row = 0U; row < 8U; ++row) {
        for (column = 0U; column < 16U; ++column) {
            y[row * 16U + column] = column < 8U ? 100U : 104U;
        }
    }
    y_cells[1].lossless = 1U;
    y_cells[2].lossless = 1U;
    CHECK(av2h_deblock_filter_frame(
              &planes, &sequence, &frame, &map) == AV2H_OK);
    CHECK(y[7U] == 100U && y[8U] == 104U);

    y_cells[1].lossless = 0U;
    CHECK(av2h_deblock_filter_frame(
              &planes, &sequence, &frame, &map) == AV2H_OK);
    CHECK(y[7U] == 101U && y[8U] == 104U);
}

static void filter_chroma_horizontal_edge(uint8_t chroma_format_idc,
                                          uint8_t output[4U * 64U]) {
    uint8_t y[8U * 128U];
    uint8_t u[8U * 64U];
    uint8_t v[8U * 64U];
    Av2hDeblockCell y_cells[2U * 32U];
    Av2hDeblockCell u_cells[4U * 32U];
    Av2hDeblockCell v_cells[4U * 32U];
    Av2hFilterPlanes planes;
    Av2hDeblockMap map;
    Av2hSequenceState sequence;
    Av2hFrameState frame;
    size_t y_columns = 2U;
    size_t y_rows = chroma_format_idc == 2U ? 16U : 32U;
    size_t chroma_columns = chroma_format_idc == 2U ? 4U : 2U;
    size_t chroma_width = chroma_format_idc == 2U ? 8U : 4U;
    size_t row;
    size_t column;
    av2h_memory_fill(&sequence, 0U, sizeof(sequence));
    av2h_memory_fill(&frame, 0U, sizeof(frame));
    av2h_memory_fill(&map, 0U, sizeof(map));
    av2h_memory_fill(y, 100U, sizeof(y));
    for (row = 0U; row < 64U; ++row) {
        for (column = 0U; column < chroma_width; ++column) {
            u[row * chroma_width + column] = row < 32U ? 100U : 104U;
            v[row * chroma_width + column] = 80U;
        }
    }
    planes.plane[0] = (Av2hFilterPlane){
        y, 8U, 8U,
        (uint16_t)(chroma_format_idc == 2U ? 64U : 128U)
    };
    planes.plane[1] = (Av2hFilterPlane){
        u, (uint16_t)chroma_width, (uint16_t)chroma_width, 64U
    };
    planes.plane[2] = (Av2hFilterPlane){
        v, (uint16_t)chroma_width, (uint16_t)chroma_width, 64U
    };
    for (row = 0U; row < y_rows; ++row) {
        for (column = 0U; column < y_columns; ++column) {
            y_cells[row * y_columns + column] = (Av2hDeblockCell){
                (uint16_t)column, (uint16_t)row,
                0U, 0U, 4U, 16U, 128U, 0U, 0U
            };
        }
    }
    for (row = 0U; row < 32U; ++row) {
        for (column = 0U; column < chroma_columns; ++column) {
            u_cells[row * chroma_columns + column] = (Av2hDeblockCell){
                (uint16_t)column, (uint16_t)row,
                0U, (uint16_t)(row < 16U ? 0U : 16U),
                4U, 16U, 128U, 0U, 0U
            };
            v_cells[row * chroma_columns + column] =
                u_cells[row * chroma_columns + column];
        }
    }
    map.plane[0] = y_cells;
    map.plane[1] = u_cells;
    map.plane[2] = v_cells;
    map.stride_cells[0] = y_columns;
    map.stride_cells[1] = chroma_columns;
    map.stride_cells[2] = chroma_columns;
    map.columns[0] = y_columns;
    map.columns[1] = chroma_columns;
    map.columns[2] = chroma_columns;
    map.rows[0] = y_rows;
    map.rows[1] = 32U;
    map.rows[2] = 32U;
    frame.width = planes.plane[0].width;
    frame.height = planes.plane[0].height;
    frame.chroma_format_idc = chroma_format_idc;
    frame.deblock_enabled[2] = 1U;
    CHECK(av2h_deblock_filter_frame(
              &planes, &sequence, &frame, &map) == AV2H_OK);
    for (row = 0U; row < 64U; ++row) {
        av2h_memory_copy(output + row * 4U,
                         u + row * chroma_width, 4U);
    }
}

static void test_i444_deblock_superblock_cadence(void) {
    uint8_t i420[4U * 64U];
    uint8_t i444[4U * 64U];
    filter_chroma_horizontal_edge(1U, i420);
    filter_chroma_horizontal_edge(2U, i444);
    CHECK(av2h_memory_compare(i420, i444, sizeof(i420)) != 0);
}

static void test_cdef(void) {
    uint8_t source_data[16U * 16U];
    uint8_t destination_data[16U * 16U];
    Av2hFilterPlane source = { source_data, 16U, 16U, 16U };
    Av2hFilterPlane destination = {
        destination_data, 16U, 16U, 16U
    };
    uint8_t direction;
    uint32_t variance;
    size_t row;
    size_t column;
    for (row = 0U; row < 16U; ++row) {
        for (column = 0U; column < 16U; ++column) {
            source_data[row * 16U + column] = 128U;
            destination_data[row * 16U + column] = 128U;
        }
    }
    CHECK(av2h_cdef_find_direction(&source, 0U, 0U, &direction, &variance) ==
          AV2H_OK);
    CHECK(direction == 0U && variance == 0U);
    for (row = 0U; row < 8U; ++row) {
        for (column = 0U; column < 8U; ++column) {
            source_data[row * 16U + column] = (uint8_t)(column * 16U);
        }
    }
    CHECK(av2h_cdef_find_direction(&source, 0U, 0U, &direction, &variance) ==
          AV2H_OK);
    CHECK(direction == 6U && variance != 0U);
    for (row = 0U; row < 16U; ++row) {
        for (column = 0U; column < 16U; ++column) {
            source_data[row * 16U + column] = 100U;
            destination_data[row * 16U + column] = 100U;
        }
    }
    source_data[8U * 16U + 8U] = 140U;
    destination_data[8U * 16U + 8U] = 140U;
    CHECK(av2h_cdef_filter_block(
              &destination, &source, 8U, 8U, 8U, 8U, 0U,
              14U, 0U, 5U, 2U, 262144U) == AV2H_OK);
    CHECK(destination_data[8U * 16U + 8U] == 137U);
    CHECK(source_data[8U * 16U + 8U] == 140U);
    CHECK(av2h_cdef_find_direction(&source, 9U, 9U, &direction, &variance) ==
          AV2H_INVALID_ARGUMENT);
}

static void test_cdef_u16(void) {
    uint16_t source_data[16U * 16U];
    uint16_t destination_data[16U * 16U];
    Av2hFilterPlaneU16 source = { source_data, 16U, 16U, 16U };
    Av2hFilterPlaneU16 destination = {
        destination_data, 16U, 16U, 16U
    };
    uint8_t direction;
    uint32_t variance;
    size_t row;
    size_t column;
    for (row = 0U; row < 16U; ++row) {
        for (column = 0U; column < 16U; ++column) {
            source_data[row * 16U + column] = 512U;
            destination_data[row * 16U + column] = 512U;
        }
    }
    CHECK(av2h_cdef_find_direction_u16(
              &source, 0U, 0U, &direction, &variance, &av2h_sample_domain_10bit) == AV2H_OK);
    CHECK(direction == 0U && variance == 0U);
    for (row = 0U; row < 8U; ++row) {
        for (column = 0U; column < 8U; ++column) {
            source_data[row * 16U + column] = (uint16_t)(column * 64U);
        }
    }
    CHECK(av2h_cdef_find_direction_u16(
              &source, 0U, 0U, &direction, &variance, &av2h_sample_domain_10bit) == AV2H_OK);
    CHECK(direction == 6U && variance != 0U);
    for (row = 0U; row < 16U; ++row) {
        for (column = 0U; column < 16U; ++column) {
            source_data[row * 16U + column] = 400U;
            destination_data[row * 16U + column] = 400U;
        }
    }
    source_data[8U * 16U + 8U] = 560U;
    destination_data[8U * 16U + 8U] = 560U;
    CHECK(av2h_cdef_filter_block_u16(
              &destination, &source, 8U, 8U, 8U, 8U, 0U,
              14U, 0U, 5U, 2U, 262144U, &av2h_sample_domain_10bit) == AV2H_OK);
    CHECK(destination_data[8U * 16U + 8U] == 548U);
    CHECK(source_data[8U * 16U + 8U] == 560U);
}

static void test_cdef_interior(void) {
    uint8_t input[11U * 8U];
    uint16_t input16[11U * 8U];
    uint8_t full[8U * 8U], inner[8U * 8U];
    uint16_t full16[8U * 8U], inner16[8U * 8U];
    Av2hFilterPlane source = { input, 11U, 8U, 8U };
    Av2hFilterPlaneU16 source16 = { input16, 11U, 8U, 8U };
    Av2hFilterPlane checked = { full, 8U, 8U, 8U };
    Av2hFilterPlane interior = { inner, 8U, 8U, 8U };
    Av2hFilterPlaneU16 checked16 = { full16, 8U, 8U, 8U };
    Av2hFilterPlaneU16 interior16 = { inner16, 8U, 8U, 8U };
    for (size_t i = 0U; i < sizeof(input); ++i) {
        input[i] = (uint8_t)(100U + (i * i + 3U * i) % 17U);
        input16[i] = (uint16_t)(4U * input[i] + i % 4U);
    }
    /* The full block touches the view edges; the inner block has exactly two samples of margin. */
    for (uint8_t direction = 0U; direction < 8U; ++direction) {
        CHECK(av2h_cdef_filter_block(
                  &checked, &source, 0U, 0U, 8U, 8U, 0U,
                  13U, 4U, 5U, direction, 262144U) == AV2H_OK);
        CHECK(av2h_cdef_filter_block(
                  &interior, &source, 2U, 2U, 4U, 4U, 0U,
                  13U, 4U, 5U, direction, 262144U) == AV2H_OK);
        CHECK(av2h_cdef_filter_block_u16(
                  &checked16, &source16, 0U, 0U, 8U, 8U, 1U,
                  12U, 2U, 6U, direction, 0U, &av2h_sample_domain_10bit) == AV2H_OK);
        CHECK(av2h_cdef_filter_block_u16(
                  &interior16, &source16, 2U, 2U, 4U, 4U, 1U,
                  12U, 2U, 6U, direction, 0U, &av2h_sample_domain_10bit) == AV2H_OK);
        for (size_t y = 2U; y < 6U; ++y) {
            size_t start = y * 8U + 2U;
            CHECK(memcmp(full + start, inner + start, 4U) == 0);
            CHECK(memcmp(full16 + start, inner16 + start, 4U * sizeof(uint16_t)) == 0);
        }
    }
}

static void test_cdef_vector_rows(void) {
    static const struct {
        uint16_t width, height;
        uint8_t primary, secondary, damping;
        const Av2hSampleDomain *domain;
    } cases[] = {
        {8U, 8U, 15U, 4U, 6U, &av2h_sample_domain_12bit},
        {8U, 3U, 0U, 2U, 5U, &av2h_sample_domain_10bit},
        {4U, 4U, 9U, 0U, 0U, &av2h_sample_domain_8bit},
        {4U, 1U, 7U, 4U, 3U, &av2h_sample_domain_10bit},
    };
    uint8_t input[13U * 12U], actual[15U * 12U], expected[15U * 12U];
    uint16_t input16[13U * 12U], actual16[15U * 12U], expected16[15U * 12U];
    Av2hFilterPlane source = {input + 1, 13U, 12U, 12U};
    Av2hFilterPlane result = {actual, 15U, 12U, 12U};
    Av2hFilterPlane reference = {expected, 15U, 12U, 12U};
    Av2hFilterPlaneU16 source16 = {input16 + 1, 13U, 12U, 12U};
    Av2hFilterPlaneU16 result16 = {actual16, 15U, 12U, 12U};
    Av2hFilterPlaneU16 reference16 = {expected16, 15U, 12U, 12U};
    for (size_t i = 0U; i < sizeof(input); ++i)
        input[i] = (uint8_t)(100U + (i * 13U + i * i) % 23U);
    for (size_t c = 0U; c < sizeof(cases) / sizeof(cases[0]); ++c) {
        const Av2hSampleDomain *domain = cases[c].domain;
        for (size_t i = 0U; i < sizeof(input); ++i)
            input16[i] = (uint16_t)((input[i] << (domain->bit_depth - 8U)) + i % 4U);
        input16[5U * 13U + 5U] = domain->maximum;
        for (uint8_t direction = 0U; direction < 8U; ++direction) {
            memset(actual, 0xa5, sizeof(actual));
            memset(expected, 0xa5, sizeof(expected));
            memset(actual16, 0xa5, sizeof(actual16));
            memset(expected16, 0xa5, sizeof(expected16));
            CHECK(av2h_cdef_filter_block(
                &result, &source, 2U, 2U, cases[c].width, cases[c].height, 1U,
                cases[c].primary, cases[c].secondary, cases[c].damping, direction, 0U) == AV2H_OK);
            CHECK(av2h_cdef_filter_block_u16(
                &result16, &source16, 2U, 2U, cases[c].width, cases[c].height, 1U,
                cases[c].primary, cases[c].secondary, cases[c].damping, direction, 0U,
                domain) == AV2H_OK);
            /* Single-pixel blocks use the scalar path. Compare the surrounding padding too. */
            for (uint16_t y = 2U; y < 2U + cases[c].height; ++y) {
                for (uint16_t x = 2U; x < 2U + cases[c].width; ++x) {
                    CHECK(av2h_cdef_filter_block(
                        &reference, &source, x, y, 1U, 1U, 1U, cases[c].primary,
                        cases[c].secondary, cases[c].damping, direction, 0U) == AV2H_OK);
                    CHECK(av2h_cdef_filter_block_u16(
                        &reference16, &source16, x, y, 1U, 1U, 1U, cases[c].primary,
                        cases[c].secondary, cases[c].damping, direction, 0U, domain) == AV2H_OK);
                }
            }
            CHECK(memcmp(actual, expected, sizeof(actual)) == 0);
            CHECK(memcmp(actual16, expected16, sizeof(actual16)) == 0);
        }
    }
}

static void test_cdef_u16_odd_geometry(void) {
    uint16_t source_y[24U * 16U];
    uint16_t source_u[12U * 8U];
    uint16_t source_v[12U * 8U];
    uint16_t destination_y[24U * 16U];
    uint16_t destination_u[12U * 8U];
    uint16_t destination_v[12U * 8U];
    Av2hFilterPlanesU16 source;
    Av2hFilterPlanesU16 destination;
    Av2hFrameState frame;
    size_t index;
    av2h_memory_fill(&frame, 0U, sizeof(frame));
    for (index = 0U; index < 24U * 16U; ++index) {
        source_y[index] = 400U;
        destination_y[index] = 0U;
    }
    for (index = 0U; index < 12U * 8U; ++index) {
        source_u[index] = 400U;
        source_v[index] = 400U;
        destination_u[index] = 0U;
        destination_v[index] = 0U;
    }
    source_u[7U * 12U + 10U] = 456U;
    source.plane[0] = (Av2hFilterPlaneU16){ source_y, 24U, 24U, 16U };
    source.plane[1] = (Av2hFilterPlaneU16){ source_u, 12U, 12U, 8U };
    source.plane[2] = (Av2hFilterPlaneU16){ source_v, 12U, 12U, 8U };
    destination.plane[0] =
        (Av2hFilterPlaneU16){ destination_y, 24U, 24U, 16U };
    destination.plane[1] =
        (Av2hFilterPlaneU16){ destination_u, 12U, 12U, 8U };
    destination.plane[2] =
        (Av2hFilterPlaneU16){ destination_v, 12U, 12U, 8U };
    frame.width = 17U;
    frame.height = 15U;
    frame.cdef_strength_count = 1U;
    frame.cdef_on_skip_transform = 1U;
    frame.cdef_damping = 5U;
    frame.cdef_uv_strength[0] = 56U;
    CHECK(av2h_cdef_filter_rows_u16(
        &destination, &source, NULL, &frame, NULL, 0U, SIZE_MAX, &av2h_sample_domain_10bit) == AV2H_OK);
    CHECK(destination_y[15U * 24U + 23U] == 400U);
    CHECK(destination_u[7U * 12U + 10U] < 456U);
    CHECK(source_u[7U * 12U + 10U] == 456U);
}

static void test_cdef_rounding_and_parameters(void) {
    uint8_t source_data[8U * 8U];
    uint8_t destination_data[8U * 8U];
    Av2hFilterPlane source = { source_data, 8U, 8U, 8U };
    Av2hFilterPlane destination = {
        destination_data, 8U, 8U, 8U
    };
    av2h_memory_fill(source_data, 140U, sizeof(source_data));
    av2h_memory_fill(destination_data, 0U, sizeof(destination_data));
    source_data[4U * 8U + 4U] = 100U;
    CHECK(av2h_cdef_filter_block(
              &destination, &source, 4U, 4U, 1U, 1U, 0U,
              14U, 0U, 5U, 2U, 262144U) == AV2H_OK);
    CHECK(destination_data[4U * 8U + 4U] == 103U);

    av2h_memory_fill(source_data, 100U, sizeof(source_data));
    source_data[4U * 8U + 4U] = 140U;
    CHECK(av2h_cdef_filter_block(
              &destination, &source, 4U, 4U, 1U, 1U, 0U,
              14U, 0U, 5U, 2U, 262144U) == AV2H_OK);
    CHECK(destination_data[4U * 8U + 4U] == 137U);

    destination_data[4U * 8U + 4U] = 77U;
    CHECK(av2h_cdef_filter_block(
              &destination, &source, 4U, 4U, 1U, 1U, 0U,
              16U, 0U, 5U, 2U, 262144U) == AV2H_INVALID_ARGUMENT);
    CHECK(av2h_cdef_filter_block(
              &destination, &source, 4U, 4U, 1U, 1U, 0U,
              14U, 3U, 5U, 2U, 262144U) == AV2H_INVALID_ARGUMENT);
    CHECK(av2h_cdef_filter_block(
              &destination, &source, 4U, 4U, 1U, 1U, 0U,
              14U, 0U, 7U, 2U, 262144U) == AV2H_INVALID_ARGUMENT);
    CHECK(destination_data[4U * 8U + 4U] == 77U);
}

static void test_cdef_frame(void) {
    uint8_t source_y[16U * 16U];
    uint8_t source_u[8U * 8U];
    uint8_t source_v[8U * 8U];
    uint8_t destination_y[16U * 16U];
    uint8_t destination_u[8U * 8U];
    uint8_t destination_v[8U * 8U];
    uint8_t expected_y[16U * 16U];
    Av2hFilterPlanes source;
    Av2hFilterPlanes destination;
    Av2hFilterPlane expected;
    Av2hCdefControlMap controls;
    Av2hFrameState frame;
    uint8_t strength = 1U;
    size_t index;
    av2h_memory_fill(&frame, 0U, sizeof(frame));
    for (index = 0U; index < sizeof(source_y); ++index) {
        source_y[index] = 100U;
        destination_y[index] = 100U;
    }
    for (index = 0U; index < sizeof(source_u); ++index) {
        source_u[index] = 100U;
        source_v[index] = 100U;
        destination_u[index] = 100U;
        destination_v[index] = 100U;
    }
    source_y[4U * 16U + 4U] = 108U;
    destination_y[4U * 16U + 4U] = 108U;
    source.plane[0] = (Av2hFilterPlane){ source_y, 16U, 16U, 16U };
    source.plane[1] = (Av2hFilterPlane){ source_u, 8U, 8U, 8U };
    source.plane[2] = (Av2hFilterPlane){ source_v, 8U, 8U, 8U };
    destination.plane[0] =
        (Av2hFilterPlane){ destination_y, 16U, 16U, 16U };
    destination.plane[1] =
        (Av2hFilterPlane){ destination_u, 8U, 8U, 8U };
    destination.plane[2] =
        (Av2hFilterPlane){ destination_v, 8U, 8U, 8U };
    frame.width = 16U;
    frame.height = 16U;
    frame.cdef_strength_count = 1U;
    frame.cdef_on_skip_transform = 1U;
    frame.cdef_damping = 5U;
    frame.cdef_y_strength[0] = 58U;
    frame.cdef_uv_strength[0] = 56U;
    CHECK(av2h_cdef_filter_rows(
        &destination, &source, NULL, &frame, NULL, 0U, SIZE_MAX) == AV2H_OK);
    CHECK(destination_y[4U * 16U + 4U] < 108U);
    CHECK(source_y[4U * 16U + 4U] == 108U);
    CHECK(av2h_cdef_filter_rows(
        &source, &source, NULL, &frame, NULL, 0U, SIZE_MAX) ==
          AV2H_INVALID_ARGUMENT);
    frame.cdef_strength_count = 2U;
        frame.cdef_y_strength[1] = 0U;
        frame.cdef_uv_strength[1] = 0U;
    controls = (Av2hCdefControlMap){ &strength, 1U, 1U };
    CHECK(av2h_cdef_filter_rows(
        &destination, &source, NULL, &frame, &controls, 0U, SIZE_MAX) == AV2H_OK);
        CHECK(destination_y[4U * 16U + 4U] == 108U);

    for (index = 0U; index < sizeof(source_y); ++index) {
        source_y[index] = (uint8_t)((index % 16U) * 16U);
    }
    av2h_memory_copy(expected_y, source_y, sizeof(expected_y));
    expected = (Av2hFilterPlane){ expected_y, 16U, 16U, 16U };
    frame.cdef_strength_count = 1U;
    frame.cdef_y_strength[0] = 2U;
    frame.cdef_uv_strength[0] = 0U;
    for (index = 0U; index < 4U; ++index) {
        uint16_t x = (uint16_t)((index % 2U) * 8U);
        uint16_t y = (uint16_t)((index / 2U) * 8U);
        CHECK(av2h_cdef_filter_block(
                  &expected, &source.plane[0], x, y, 8U, 8U, 0U,
                  0U, 2U, frame.cdef_damping, 0U, 0U) == AV2H_OK);
    }
    CHECK(av2h_cdef_filter_rows(
        &destination, &source, NULL, &frame, NULL, 0U, SIZE_MAX) == AV2H_OK);
    CHECK(av2h_memory_compare(
              destination_y, expected_y, sizeof(expected_y)) == 0);
}

static void test_gdf_frame(void) {
    static const uint8_t expected[64] = {
        2U, 18U, 33U, 50U, 68U, 85U, 103U, 118U,
        29U, 48U, 66U, 86U, 108U, 130U, 150U, 170U,
        57U, 80U, 102U, 125U, 149U, 172U, 195U, 223U,
        86U, 112U, 139U, 165U, 191U, 220U, 243U, 12U,
        115U, 145U, 175U, 201U, 233U, 4U, 31U, 60U,
        145U, 179U, 207U, 242U, 15U, 51U, 80U, 109U,
        176U, 208U, 245U, 21U, 59U, 91U, 128U, 163U,
        203U, 244U, 22U, 58U, 97U, 139U, 177U, 212U
    };
    uint8_t source_data[64];
    uint8_t cdef_data[64];
    uint8_t destination_data[64];
    uint8_t overlap_data[65];
    uint8_t interleaved_data[32];
    uint8_t interleaved_destination_data[16];
    uint8_t gdf_flag = 0U;
    Av2hFilterPlane source = { source_data, 8U, 8U, 8U };
    Av2hFilterPlane cdef = { cdef_data, 8U, 8U, 8U };
    Av2hFilterPlane destination = { destination_data, 8U, 8U, 8U };
    Av2hFilterPlane overlap_source = { overlap_data, 8U, 8U, 8U };
    Av2hFilterPlane overlap_destination = {
        overlap_data + 1U, 8U, 8U, 8U
    };
    Av2hFilterPlane interleaved_cdef = {
        interleaved_data, 8U, 4U, 4U
    };
    Av2hFilterPlane interleaved_deblocked = {
        interleaved_data + 4U, 8U, 4U, 4U
    };
    Av2hFilterPlane interleaved_destination = {
        interleaved_destination_data, 4U, 4U, 4U
    };
    Av2hFrameState frame;
    Av2hGdfControlMap gdf_controls = {
        &gdf_flag, 1U, 1U, 1U, 8U
    };
    size_t row;
    size_t column;
    av2h_memory_fill(&frame, 0U, sizeof(frame));
    av2h_memory_fill(overlap_data, 33U, sizeof(overlap_data));
    av2h_memory_fill(interleaved_data, 44U, sizeof(interleaved_data));
    for (row = 0U; row < 8U; ++row) {
        for (column = 0U; column < 8U; ++column) {
            source_data[row * 8U + column] = (uint8_t)(
                column * 17U + row * 29U + column * row * 3U);
            cdef_data[row * 8U + column] = source_data[row * 8U + column];
            destination_data[row * 8U + column] = 0U;
        }
    }
    frame.gdf_mode = 1U;
    frame.gdf_qp_index = 3U;
    frame.gdf_scale_index = 3U;
    CHECK(av2h_gdf_filter_frame(
        &destination, &cdef, &cdef, &source, NULL, &frame, NULL) == AV2H_OK);
    for (row = 0U; row < 64U; ++row) {
        CHECK(destination_data[row] == expected[row]);
    }
    CHECK(av2h_gdf_filter_frame(
        &source, &source, &source, &source, NULL, &frame, NULL) ==
          AV2H_INVALID_ARGUMENT);
    CHECK(source_data[0] == 0U);
    cdef_data[0] = 255U;
    CHECK(av2h_gdf_filter_frame(
        &source, &cdef, &cdef, &source, NULL, &frame, NULL) ==
          AV2H_INVALID_ARGUMENT);
    CHECK(source_data[0] == 0U);
    CHECK(av2h_gdf_filter_frame(
        &overlap_destination, &overlap_source, &overlap_source, &source, NULL,
        &frame, NULL) == AV2H_INVALID_ARGUMENT);
    CHECK(overlap_data[1] == 33U);
    destination_data[0] = 77U;
    CHECK(av2h_gdf_filter_frame(
        &destination, &source, &source, &source, NULL, &frame, NULL) ==
          AV2H_INVALID_ARGUMENT);
    CHECK(destination_data[0] == 77U);
    frame.gdf_mode = 0U;
    CHECK(av2h_gdf_filter_frame(
        &interleaved_destination, &interleaved_cdef, &interleaved_cdef,
        &interleaved_deblocked, NULL, &frame, NULL) == AV2H_OK);
    CHECK(interleaved_destination_data[0] == 44U);
    frame.gdf_mode = 2U;
    frame.width = 8U;
    frame.height = 8U;
    frame.gdf_block_size = 8U;
    frame.gdf_block_columns = 1U;
    frame.gdf_block_rows = 1U;
    destination_data[0] = 77U;
    CHECK(av2h_gdf_filter_frame(
        &destination, &source, &source, &source, NULL, &frame, NULL) ==
          AV2H_INVALID_ARGUMENT);
    CHECK(destination_data[0] == 77U);
    cdef_data[0] = source_data[0];
    CHECK(av2h_gdf_filter_frame(
        &destination, &cdef, &cdef, &source, NULL, &frame, &gdf_controls) == AV2H_OK);
    CHECK(av2h_memory_compare(
              destination_data, cdef_data, sizeof(cdef_data)) == 0);
    gdf_flag = 1U;
    CHECK(av2h_gdf_filter_frame(
        &destination, &cdef, &cdef, &source, NULL, &frame, &gdf_controls) == AV2H_OK);
    CHECK(av2h_memory_compare(
              destination_data, expected, sizeof(expected)) == 0);
    gdf_flag = 2U;
    destination_data[0] = 77U;
    CHECK(av2h_gdf_filter_frame(
        &destination, &cdef, &cdef, &source, NULL, &frame, &gdf_controls) == AV2H_INVALID_ARGUMENT);
    CHECK(destination_data[0] == 77U);
}

static void test_gdf_frame_u16(void) {
    static const uint16_t expected[64] = {
        9U, 70U, 132U, 202U, 272U, 341U, 410U, 473U,
        116U, 193U, 266U, 345U, 433U, 520U, 600U, 678U,
        227U, 319U, 410U, 501U, 596U, 687U, 782U, 891U,
        344U, 449U, 556U, 660U, 764U, 879U, 973U, 48U,
        462U, 579U, 700U, 804U, 933U, 16U, 126U, 242U,
        581U, 714U, 828U, 968U, 62U, 205U, 322U, 435U,
        704U, 832U, 980U, 86U, 237U, 364U, 512U, 653U,
        813U, 974U, 88U, 234U, 387U, 555U, 706U, 850U
    };
    uint16_t source_data[64];
    uint16_t cdef_data[64];
    uint16_t destination_data[64];
    Av2hFilterPlaneU16 source = { source_data, 8U, 8U, 8U };
    Av2hFilterPlaneU16 cdef = { cdef_data, 8U, 8U, 8U };
    Av2hFilterPlaneU16 destination = {
        destination_data, 8U, 8U, 8U
    };
    Av2hFrameState frame;
    size_t row;
    size_t column;
    av2h_memory_fill(&frame, 0U, sizeof(frame));
    for (row = 0U; row < 8U; ++row) {
        for (column = 0U; column < 8U; ++column) {
            uint8_t source_8bit = (uint8_t)(
                column * 17U + row * 29U + column * row * 3U);
            source_data[row * 8U + column] = (uint16_t)source_8bit * 4U;
            cdef_data[row * 8U + column] =
                source_data[row * 8U + column];
            destination_data[row * 8U + column] = 0U;
        }
    }
    frame.gdf_mode = 1U;
    frame.gdf_qp_index = 3U;
    frame.gdf_scale_index = 3U;
    CHECK(av2h_gdf_filter_frame_u16(
        &destination, &cdef, &source, NULL, &frame, NULL, &av2h_sample_domain_10bit) == AV2H_OK);
    for (row = 0U; row < 64U; ++row) {
        CHECK(destination_data[row] == expected[row]);
    }
    CHECK(av2h_gdf_filter_frame_u16(
        &source, &source, &source, NULL, &frame, NULL, &av2h_sample_domain_10bit) ==
          AV2H_INVALID_ARGUMENT);
}

static void test_gdf_8bit_matches_scalar_wide(void) {
    enum { width = 20, height = 12, stride = 23 };
    static const uint16_t base_q[] = {128U, 152U, 200U};
    uint8_t cdef8[stride * height];
    uint8_t deblocked8[stride * height];
    uint8_t output8[stride * height];
    uint16_t cdef16[stride * height];
    uint16_t deblocked16[stride * height];
    uint16_t output16[stride * height];
    Av2hFilterPlane cdef = {cdef8, stride, width, height};
    Av2hFilterPlane deblocked = {deblocked8, stride, width, height};
    Av2hFilterPlane destination = {output8, stride, width, height};
    Av2hFilterPlaneU16 cdef_wide = {cdef16, stride, width, height};
    Av2hFilterPlaneU16 deblocked_wide = {deblocked16, stride, width, height};
    Av2hFilterPlaneU16 destination_wide = {output16, stride, width, height};
    Av2hFrameState frame = {0};
    frame.width = width;
    frame.height = height;
    frame.gdf_mode = 1U;
    for (size_t y = 0U; y < height; ++y) {
        for (size_t x = 0U; x < stride; ++x) {
            size_t i = y * stride + x;
            cdef16[i] = cdef8[i] =
                (uint8_t)(((x + y) % 3U == 0U) ? 255U : (x * 53U + y * 29U + x * y * 7U));
            deblocked16[i] = deblocked8[i] = (uint8_t)(x * 13U + y * 41U);
        }
    }
    /* Wide storage can use the same 8-bit sample domain and independent scalar math. */
    for (size_t q = 0U; q < sizeof(base_q) / sizeof(base_q[0]); ++q) {
        frame.base_q_index = base_q[q];
        for (uint8_t offset = 0U; offset <= 3U; offset += 3U) {
            frame.gdf_qp_index = offset;
            frame.gdf_scale_index = offset;
            memset(output8, 0xa5, sizeof(output8));
            CHECK(av2h_gdf_filter_frame(
                      &destination, &cdef, &cdef, &deblocked, NULL, &frame, NULL) == AV2H_OK);
            CHECK(av2h_gdf_filter_frame_u16(
                      &destination_wide, &cdef_wide, &deblocked_wide, NULL, &frame, NULL,
                      &av2h_sample_domain_8bit) == AV2H_OK);
            for (size_t y = 0U; y < height; ++y) {
                for (size_t x = 0U; x < width; ++x) {
                    size_t i = y * stride + x;
                    CHECK(output8[i] == output16[i]);
                }
                CHECK(buffer_is_value(output8 + y * stride + width, stride - width, 0xa5U));
            }
        }
    }
}

static void test_gdf_u16_tile_stripe_corner(void) {
    /* Scalar output inside the enabled tile and at its right edge, just below the stripe. */
    static const uint16_t interior[4][4] = {
        {356U, 535U, 748U, 960U}, {428U, 599U, 822U, 1015U},
        {482U, 695U, 871U, 21U}, {546U, 724U, 937U, 79U}
    };
    static const uint16_t edge[4][4] = {
        {456U, 644U, 864U, 2U}, {665U, 876U, 26U, 218U},
        {915U, 59U, 244U, 429U}, {76U, 285U, 457U, 654U}
    };
    uint16_t cdef_data[130U * 64U];
    uint16_t deblocked_data[131U * 64U];
    uint16_t output[135U * 64U];
    Av2hFilterPlaneU16 cdef = { cdef_data, 130U, 128U, 64U };
    Av2hFilterPlaneU16 deblocked = { deblocked_data, 131U, 128U, 64U };
    Av2hFilterPlaneU16 destination = { output, 135U, 128U, 64U };
    const uint8_t flags[2] = { 1U, 0U };
    Av2hGdfControlMap controls = { flags, 2U, 2U, 1U, 64U };
    Av2hSequenceState sequence = {0};
    Av2hFrameState frame = {0};
    sequence.superblock_size = 64U;
    sequence.disable_loopfilters_across_tiles = 1U;
    frame.width = 128U;
    frame.height = 64U;
    frame.tile_column_count = 2U;
    frame.tile_row_count = 1U;
    frame.tile_column_start_sb[1] = 1U;
    frame.tile_column_start_sb[2] = 2U;
    frame.tile_row_start_sb[1] = 1U;
    frame.base_q_index = 220U;
    frame.gdf_mode = 2U;
    frame.gdf_qp_index = 3U;
    frame.gdf_scale_index = 3U;
    frame.gdf_block_size = 64U;
    frame.gdf_block_columns = 2U;
    frame.gdf_block_rows = 1U;
    for (size_t y = 0U; y < 64U; ++y) {
        for (size_t x = 0U; x < 128U; ++x) {
            cdef_data[y * 130U + x] =
                (uint16_t)((x * 17U + y * 29U + x * y * 3U + (x ^ y) * 7U) & 1023U);
            deblocked_data[y * 131U + x] =
                (uint16_t)((x * 41U + y * 13U + x * y * 5U) & 1023U);
        }
    }
    CHECK(av2h_gdf_filter_frame_u16(
        &destination, &cdef, &deblocked, &sequence, &frame, &controls,
        &av2h_sample_domain_10bit) == AV2H_OK);
    for (size_t y = 0U; y < 4U; ++y) {
        CHECK(memcmp(output + (56U + y) * 135U + 8U, interior[y], sizeof(interior[y])) == 0);
        CHECK(memcmp(output + (56U + y) * 135U + 60U, edge[y], sizeof(edge[y])) == 0);
        CHECK(memcmp(output + (56U + y) * 135U + 64U, cdef_data + (56U + y) * 130U + 64U,
                     64U * sizeof(uint16_t)) == 0);
    }
}

static void test_gdf_stripe_boundary_sources(void) {
    uint8_t cdef_data[8U * 128U];
    uint8_t cdef_changed[8U * 128U];
    uint8_t deblocked_data[8U * 128U];
    uint8_t deblocked_changed[8U * 128U];
    uint8_t baseline_data[8U * 128U];
    uint8_t cdef_result[8U * 128U];
    uint8_t deblocked_result[8U * 128U];
    Av2hFilterPlane cdef = { cdef_data, 8U, 8U, 128U };
    Av2hFilterPlane changed_cdef = { cdef_changed, 8U, 8U, 128U };
    Av2hFilterPlane deblocked = { deblocked_data, 8U, 8U, 128U };
    Av2hFilterPlane changed_deblocked = {
        deblocked_changed, 8U, 8U, 128U
    };
    Av2hFilterPlane baseline = { baseline_data, 8U, 8U, 128U };
    Av2hFilterPlane cdef_destination = { cdef_result, 8U, 8U, 128U };
    Av2hFilterPlane deblocked_destination = {
        deblocked_result, 8U, 8U, 128U
    };
    Av2hFrameState frame;
    size_t row;
    size_t column;
    int deblocked_difference = 0;
    av2h_memory_fill(&frame, 0U, sizeof(frame));
    for (row = 0U; row < 128U; ++row) {
        for (column = 0U; column < 8U; ++column) {
            uint8_t value = (uint8_t)(
                row * 13U + column * 29U + row * column * 3U);
            cdef_data[row * 8U + column] = value;
            cdef_changed[row * 8U + column] = value;
            deblocked_data[row * 8U + column] = value;
            deblocked_changed[row * 8U + column] = value;
        }
    }
    for (column = 0U; column < 8U; ++column) {
        cdef_changed[55U * 8U + column] ^= 255U;
        deblocked_changed[55U * 8U + column] ^= 255U;
    }
    frame.gdf_mode = 1U;
    frame.gdf_qp_index = 3U;
    frame.gdf_scale_index = 3U;
    CHECK(av2h_gdf_filter_frame(
        &baseline, &cdef, &cdef, &deblocked, NULL, &frame, NULL) == AV2H_OK);
    CHECK(av2h_gdf_filter_frame(
        &cdef_destination, &changed_cdef, &changed_cdef, &deblocked, NULL,
        &frame, NULL) == AV2H_OK);
    CHECK(av2h_gdf_filter_frame(
        &deblocked_destination, &cdef, &cdef, &changed_deblocked, NULL, &frame,
        NULL) == AV2H_OK);
    for (row = 56U; row < 60U; ++row) {
        for (column = 0U; column < 8U; ++column) {
            size_t index = row * 8U + column;
            CHECK(cdef_result[index] == baseline_data[index]);
            if (deblocked_result[index] != baseline_data[index]) {
                deblocked_difference = 1;
            }
        }
    }
    CHECK(deblocked_difference != 0);
}

static void test_gdf_control_row_offset(void) {
    uint8_t cdef_data[8U * 136U];
    uint8_t deblocked_data[8U * 136U];
    uint8_t always_data[8U * 136U];
    uint8_t controlled_data[8U * 136U];
    uint8_t flags[2U] = { 0U, 1U };
    Av2hFilterPlane cdef = { cdef_data, 8U, 8U, 136U };
    Av2hFilterPlane deblocked = { deblocked_data, 8U, 8U, 136U };
    Av2hFilterPlane always = { always_data, 8U, 8U, 136U };
    Av2hFilterPlane controlled = { controlled_data, 8U, 8U, 136U };
    Av2hGdfControlMap controls = { flags, 1U, 1U, 2U, 128U };
    Av2hFrameState frame;
    size_t index;
    int saw_filtered_sample = 0;
    av2h_memory_fill(&frame, 0U, sizeof(frame));
    for (index = 0U; index < sizeof(cdef_data); ++index) {
        cdef_data[index] = (uint8_t)(index * 29U + index / 7U);
        deblocked_data[index] = cdef_data[index];
    }
    frame.width = 8U;
    frame.height = 136U;
    frame.gdf_mode = 1U;
    frame.gdf_qp_index = 3U;
    frame.gdf_scale_index = 3U;
    CHECK(av2h_gdf_filter_frame(
        &always, &cdef, &cdef, &deblocked, NULL, &frame, NULL) == AV2H_OK);
    frame.gdf_mode = 2U;
    frame.gdf_block_size = 128U;
    frame.gdf_block_columns = 1U;
    frame.gdf_block_rows = 2U;
    CHECK(av2h_gdf_filter_frame(
        &controlled, &cdef, &cdef, &deblocked, NULL, &frame, &controls) == AV2H_OK);
    for (index = 0U; index < 8U * 120U; ++index) {
        CHECK(controlled_data[index] == cdef_data[index]);
    }
    for (; index < sizeof(controlled_data); ++index) {
        CHECK(controlled_data[index] == always_data[index]);
        if (always_data[index] != cdef_data[index]) saw_filtered_sample = 1;
    }
    CHECK(saw_filtered_sample);
}

static void test_band_only_and_control(void) {
    uint8_t y[64];
    uint8_t reference[64];
    uint8_t u[16];
    uint8_t v[16];
    uint8_t control = 1U;
    Av2hFilterPlanes planes;
    Av2hFrameState frame;
    Av2hFrameSyntaxStorage syntax_storage = {0};
    Av2hCcsoControlMap controls;
    size_t index;
    av2h_memory_fill(&frame, 0U, sizeof(frame));
    av2h_frame_syntax_storage_bind(&frame, &syntax_storage);
    av2h_memory_fill(&controls, 0U, sizeof(controls));
    for (index = 0U; index < 64U; ++index) {
        y[index] = 100U;
        reference[index] = 100U;
    }
    for (index = 0U; index < 16U; ++index) {
        u[index] = index == 0U ? 254U : 100U;
        v[index] = 77U;
    }
    initialize_planes(&planes, y, u, v);
    frame.width = 8U;
    frame.height = 8U;
    frame.ccso[1].enabled = 1U;
    frame.ccso[1].band_only = 1U;
    frame.ccso[1].offset_count = 1U;
    frame.ccso[1].filter_offset[0] = 3;
    controls.plane[1] = &control;
    controls.stride_units[1] = 1U;
    controls.columns = 1U;
    controls.rows = 1U;
    CHECK(av2h_ccso_filter_rows(
        &planes, reference, 8U, NULL, &frame, &controls, 0U, SIZE_MAX) == AV2H_OK);
    CHECK(u[0] == 255U);
    for (index = 1U; index < 16U; ++index) CHECK(u[index] == 103U);
    for (index = 0U; index < 16U; ++index) CHECK(v[index] == 77U);

    control = 0U;
    CHECK(av2h_ccso_filter_rows(
        &planes, reference, 8U, NULL, &frame, &controls, 0U, SIZE_MAX) == AV2H_OK);
    CHECK(u[1] == 103U);
}

static void test_ccso_u16(void) {
    uint16_t y[64];
    uint16_t reference[64];
    uint16_t u[16];
    uint16_t v[16];
    uint8_t control = 1U;
    Av2hFilterPlanesU16 planes;
    Av2hFrameState frame;
    Av2hFrameSyntaxStorage syntax_storage = {0};
    Av2hCcsoControlMap controls;
    size_t index;
    av2h_memory_fill(&frame, 0U, sizeof(frame));
    av2h_frame_syntax_storage_bind(&frame, &syntax_storage);
    av2h_memory_fill(&controls, 0U, sizeof(controls));
    for (index = 0U; index < 64U; ++index) {
        y[index] = 1000U;
        reference[index] = index == 1U ? 900U : 700U;
    }
    for (index = 0U; index < 16U; ++index) {
        u[index] = index == 0U ? 1022U : 400U;
        v[index] = 300U;
    }
    planes.plane[0] = (Av2hFilterPlaneU16){ y, 8U, 8U, 8U };
    planes.plane[1] = (Av2hFilterPlaneU16){ u, 4U, 4U, 4U };
    planes.plane[2] = (Av2hFilterPlaneU16){ v, 4U, 4U, 4U };
    frame.width = 8U;
    frame.height = 8U;
    frame.ccso[1].enabled = 1U;
    frame.ccso[1].band_only = 1U;
    frame.ccso[1].max_band_log2 = 1U;
    frame.ccso[1].offset_count = 2U;
    frame.ccso[1].filter_offset[16] = 3;
    controls.plane[1] = &control;
    controls.stride_units[1] = 1U;
    controls.columns = 1U;
    controls.rows = 1U;
    CHECK(av2h_ccso_filter_rows_u16(
        &planes, reference, 8U, NULL, &frame, &controls, 0U, SIZE_MAX, &av2h_sample_domain_10bit) == AV2H_OK);
    CHECK(u[0] == 1023U);
    CHECK(u[1] == 403U);

    frame.ccso[1].band_only = 0U;
    frame.ccso[1].extended_filter_support = 1U;
    frame.ccso[1].max_band_log2 = 0U;
    frame.ccso[1].offset_count = 9U;
    frame.ccso[1].filter_offset[6] = -5;
    frame.ccso[1].filter_offset[9] = 7;
    u[0] = 3U;
    u[1] = 400U;
    reference[0] = 700U;
    reference[1] = 900U;
    CHECK(av2h_ccso_filter_rows_u16(
        &planes, reference, 8U, NULL, &frame, &controls, 0U, SIZE_MAX, &av2h_sample_domain_10bit) == AV2H_OK);
    CHECK(u[0] == 0U);
    CHECK(u[1] == 407U);
}

static void test_ccso_multi_unit_chroma(void) {
    uint8_t y[128U * 64U];
    uint8_t reference[128U * 64U];
    uint8_t u[64U * 32U];
    uint8_t v[64U * 32U];
    uint8_t control[2] = { 1U, 1U };
    Av2hFilterPlanes planes;
    Av2hFrameState frame;
    Av2hFrameSyntaxStorage syntax_storage = {0};
    Av2hCcsoControlMap controls;
    size_t row;
    size_t column;
    av2h_memory_fill(&frame, 0U, sizeof(frame));
    av2h_frame_syntax_storage_bind(&frame, &syntax_storage);
    av2h_memory_fill(&controls, 0U, sizeof(controls));
    av2h_memory_fill(y, 0U, sizeof(y));
    av2h_memory_fill(u, 100U, sizeof(u));
    av2h_memory_fill(v, 77U, sizeof(v));
    for (row = 0U; row < 64U; ++row) {
        for (column = 0U; column < 128U; ++column) {
            reference[row * 128U + column] =
                column < 64U ? 0U : 255U;
        }
    }
    planes.plane[0] = (Av2hFilterPlane){ y, 128U, 128U, 64U };
    planes.plane[1] = (Av2hFilterPlane){ u, 64U, 64U, 32U };
    planes.plane[2] = (Av2hFilterPlane){ v, 64U, 64U, 32U };
    frame.width = 128U;
    frame.height = 64U;
    frame.ccso[1].enabled = 1U;
    frame.ccso[1].band_only = 1U;
    frame.ccso[1].max_band_log2 = 1U;
    frame.ccso[1].offset_count = 2U;
    frame.ccso[1].filter_offset[0] = 3;
    frame.ccso[1].filter_offset[16] = -4;
    controls.plane[1] = control;
    controls.stride_units[1] = 2U;
    controls.columns = 2U;
    controls.rows = 1U;
    CHECK(av2h_ccso_filter_rows(
        &planes, reference, 128U, NULL, &frame, &controls, 0U, SIZE_MAX) == AV2H_OK);
    for (row = 0U; row < 32U; ++row) {
        for (column = 0U; column < 64U; ++column) {
            CHECK(u[row * 64U + column] ==
                  (column < 32U ? 103U : 96U));
        }
    }
    av2h_memory_fill(u, 100U, sizeof(u));
    control[1] = 0U;
    CHECK(av2h_ccso_filter_rows(
        &planes, reference, 128U, NULL, &frame, &controls, 0U, SIZE_MAX) == AV2H_OK);
    for (row = 0U; row < 32U; ++row) {
        for (column = 0U; column < 64U; ++column) {
            CHECK(u[row * 64U + column] ==
                  (column < 32U ? 103U : 100U));
        }
    }
}

static void test_edge_classes(void) {
    uint8_t y[64];
    uint8_t reference[64];
    uint8_t u[16];
    uint8_t v[16];
    uint8_t control = 1U;
    Av2hFilterPlanes planes;
    Av2hFrameState frame;
    Av2hFrameSyntaxStorage syntax_storage = {0};
    Av2hCcsoControlMap controls;
    size_t index;
    av2h_memory_fill(&frame, 0U, sizeof(frame));
    av2h_frame_syntax_storage_bind(&frame, &syntax_storage);
    av2h_memory_fill(&controls, 0U, sizeof(controls));
    for (index = 0U; index < 64U; ++index) {
        y[index] = 100U;
        reference[index] = 100U;
    }
    for (index = 0U; index < 16U; ++index) {
        u[index] = 0U;
        v[index] = 0U;
    }
    reference[0] = 50U;
    initialize_planes(&planes, y, u, v);
    frame.width = 8U;
    frame.height = 8U;
    frame.ccso[0].enabled = 1U;
    frame.ccso[0].extended_filter_support = 1U;
    frame.ccso[0].offset_count = 9U;
    frame.ccso[0].filter_offset[1] = -7;
    frame.ccso[0].filter_offset[6] = 5;
    controls.plane[0] = &control;
    controls.stride_units[0] = 1U;
    controls.columns = 1U;
    controls.rows = 1U;
    CHECK(av2h_ccso_filter_rows(
        &planes, reference, 8U, NULL, &frame, &controls, 0U, SIZE_MAX) == AV2H_OK);
    CHECK(y[0] == 105U);
    CHECK(y[1] == 93U);
    CHECK(y[2] == 100U);
}

static void test_ccso_validation(void) {
    uint8_t y[64];
    uint8_t reference[64];
    uint8_t u[16];
    uint8_t v[16];
    uint8_t control = 1U;
    Av2hFilterPlanes planes;
    Av2hFrameState frame;
    Av2hFrameSyntaxStorage syntax_storage = {0};
    Av2hCcsoControlMap controls;
    av2h_memory_fill(y, 100U, sizeof(y));
    av2h_memory_fill(reference, 100U, sizeof(reference));
    av2h_memory_fill(u, 100U, sizeof(u));
    av2h_memory_fill(v, 100U, sizeof(v));
    av2h_memory_fill(&frame, 0U, sizeof(frame));
    av2h_frame_syntax_storage_bind(&frame, &syntax_storage);
    av2h_memory_fill(&controls, 0U, sizeof(controls));
    initialize_planes(&planes, y, u, v);
    frame.width = 8U;
    frame.height = 8U;
    frame.ccso[0].enabled = 1U;
    frame.ccso[0].band_only = 1U;
    frame.ccso[0].filter_offset[0] = 3;
    controls.plane[0] = &control;
    controls.stride_units[0] = 1U;
    controls.columns = 1U;
    controls.rows = 1U;

    CHECK(av2h_ccso_filter_rows(
        &planes, reference, 8U, NULL, &frame, &controls, 0U, SIZE_MAX) ==
          AV2H_INVALID_ARGUMENT);
    CHECK(y[0] == 100U);
    frame.ccso[0].offset_count = 1U;
    control = 2U;
    CHECK(av2h_ccso_filter_rows(
        &planes, reference, 8U, NULL, &frame, &controls, 0U, SIZE_MAX) ==
          AV2H_INVALID_ARGUMENT);
    CHECK(y[0] == 100U);
    control = 1U;
    frame.ccso[0].band_only = 2U;
    CHECK(av2h_ccso_filter_rows(
        &planes, reference, 8U, NULL, &frame, &controls, 0U, SIZE_MAX) ==
          AV2H_INVALID_ARGUMENT);
    CHECK(y[0] == 100U);
    frame.ccso[0].band_only = 0U;
    frame.ccso[0].max_band_log2 = 4U;
    frame.ccso[0].offset_count = 144U;
    CHECK(av2h_ccso_filter_rows(
        &planes, reference, 8U, NULL, &frame, &controls, 0U, SIZE_MAX) ==
          AV2H_INVALID_ARGUMENT);
    CHECK(y[0] == 100U);
}

static void test_fail_closed(void) {
    uint8_t y[64];
    uint8_t u[16];
    uint8_t v[16];
    uint8_t cdef_strength = 1U;
    uint8_t deblocked_y[64];
    uint8_t deblocked_u[16];
    uint8_t deblocked_v[16];
    uint8_t cdef_y[64];
    uint8_t cdef_u[16];
    uint8_t cdef_v[16];
    uint8_t control = 1U;
    uint8_t restoration_control = AV2H_RESTORE_WIENER_NONSEP;
    int16_t restoration_taps[AV2H_WIENER_NONSEP_MAX_TAPS] = { 0 };
    Av2hDeblockCell y_cells[4];
    Av2hDeblockCell u_cell;
    Av2hDeblockCell v_cell;
    Av2hFilterPlanes planes;
    Av2hSequenceState sequence;
    Av2hFrameState frame;
    Av2hFrameSyntaxStorage syntax_storage = {0};
    Av2hCcsoControlMap controls;
    Av2hFilterWorkspace workspace;
    size_t index;
    av2h_memory_fill(y, 91U, sizeof(y));
    av2h_memory_fill(u, 92U, sizeof(u));
    av2h_memory_fill(v, 93U, sizeof(v));
    av2h_memory_fill(&sequence, 0U, sizeof(sequence));
    av2h_memory_fill(&frame, 0U, sizeof(frame));
    av2h_frame_syntax_storage_bind(&frame, &syntax_storage);
    av2h_memory_fill(&controls, 0U, sizeof(controls));
    av2h_memory_fill(&workspace, 0U, sizeof(workspace));
    initialize_planes(&planes, y, u, v);
    initialize_planes(
        &workspace.deblocked, deblocked_y, deblocked_u, deblocked_v);
    initialize_planes(&workspace.cdef, cdef_y, cdef_u, cdef_v);
    for (index = 0U; index < 4U; ++index) {
        uint16_t row = (uint16_t)(index / 2U);
        uint16_t column = (uint16_t)(index % 2U);
        y_cells[index] = (Av2hDeblockCell){
            column, row, column, row, 4U, 4U, 128U, 0U, 0U
        };
    }
    u_cell = (Av2hDeblockCell){ 0U, 0U, 0U, 0U,
                                4U, 4U, 128U, 0U, 0U };
    v_cell = u_cell;
    workspace.deblock_map.plane[0] = y_cells;
    workspace.deblock_map.plane[1] = &u_cell;
    workspace.deblock_map.plane[2] = &v_cell;
    workspace.deblock_map.stride_cells[0] = 2U;
    workspace.deblock_map.stride_cells[1] = 1U;
    workspace.deblock_map.stride_cells[2] = 1U;
    workspace.deblock_map.columns[0] = 2U;
    workspace.deblock_map.columns[1] = 1U;
    workspace.deblock_map.columns[2] = 1U;
    workspace.deblock_map.rows[0] = 2U;
    workspace.deblock_map.rows[1] = 1U;
    workspace.deblock_map.rows[2] = 1U;
    frame.width = 8U;
    frame.height = 8U;
    frame.ccso[0].enabled = 1U;
    frame.ccso[0].band_only = 1U;
    frame.ccso[0].offset_count = 1U;
    frame.ccso[0].filter_offset[0] = 9;
    controls.plane[0] = &control;
    controls.stride_units[0] = 1U;
    controls.columns = 1U;
    controls.rows = 1U;
    workspace.ccso_controls = controls;
    sequence.enable_ccso = 1U;

    sequence.enable_restoration = 1U;
    CHECK(av2h_filter_frame(&planes, &sequence, &frame, &workspace, NULL) ==
            AV2H_OK);
        CHECK(y[0] == 100U);
        av2h_memory_fill(y, 91U, sizeof(y));
    sequence.enable_restoration = 0U;
    sequence.enable_cdef = 1U;
    frame.cdef_strength_count = 2U;
    frame.cdef_on_skip_transform = 1U;
    frame.cdef_damping = 5U;
    workspace.cdef_controls.strengths = &cdef_strength;
    workspace.cdef_controls.columns = 1U;
    workspace.cdef_controls.rows = 1U;
    CHECK(av2h_filter_frame(&planes, &sequence, &frame, &workspace, NULL) ==
            AV2H_OK);
        CHECK(y[0] == 100U);
        av2h_memory_fill(y, 91U, sizeof(y));
    sequence.enable_cdef = 0U;
    frame.cdef_strength_count = 1U;
    frame.cdef_on_skip_transform = 1U;
    frame.cdef_damping = 5U;
    CHECK(av2h_filter_frame(&planes, &sequence, &frame, &workspace, NULL) ==
          AV2H_INVALID_ARGUMENT);
    CHECK(y[0] == 91U);
    frame.cdef_strength_count = 0U;
    sequence.enable_ccso = 0U;
    CHECK(av2h_filter_frame(&planes, &sequence, &frame, &workspace, NULL) ==
          AV2H_INVALID_ARGUMENT);
    CHECK(y[0] == 91U);
    sequence.enable_ccso = 1U;
    CHECK(av2h_filter_frame(&planes, &sequence, &frame, &workspace, NULL) ==
          AV2H_OK);
    CHECK(y[0] == 100U);
    y[0] = 91U;
    controls.columns = 2U;
    CHECK(av2h_ccso_filter_rows(
        &planes, y, 8U, NULL, &frame, &controls, 0U, SIZE_MAX) == AV2H_INVALID_ARGUMENT);
    CHECK(y[0] == 91U);

        controls.columns = 1U;
        frame.ccso[0].enabled = 0U;
        sequence.enable_restoration = 1U;
        frame.restoration_type[1] = AV2H_RESTORE_WIENER_NONSEP;
        frame.restoration_unit_columns[1] = 1U;
        frame.restoration_unit_rows[1] = 1U;
        frame.restoration_unit_count[1] = 1U;
        frame.restoration_unit_size[1] = 8U;
        workspace.restoration_controls.unit_flags[1] = &restoration_control;
        workspace.restoration_controls.unit_taps[1] = restoration_taps;
        workspace.restoration_controls.unit_columns[1] = 1U;
        workspace.restoration_controls.unit_rows[1] = 2U;
        workspace.restoration_controls.unit_size[1] = 8U;
        CHECK(av2h_filter_frame(&planes, &sequence, &frame, &workspace, NULL) ==
            AV2H_INVALID_ARGUMENT);
        CHECK(y[0] == 91U);
        CHECK(u[0] == 92U);
        workspace.restoration_controls.unit_rows[1] = 1U;
        restoration_control = AV2H_RESTORE_PC_WIENER;
        CHECK(av2h_filter_frame(&planes, &sequence, &frame, &workspace, NULL) ==
            AV2H_INVALID_ARGUMENT);
        CHECK(y[0] == 91U);
        CHECK(u[0] == 92U);
}

/* Wiener nonseparable parameter tables: coefficient counts, subset masks and
   the symmetric-pair split must match the normative luma/chroma filter
   configurations. */
static void test_wienerns_parameters(void) {
    const Av2hWienerNonsepParameters *luma = av2h_wienerns_parameters(0U);
    const Av2hWienerNonsepParameters *chroma = av2h_wienerns_parameters(1U);
    unsigned int index;

    CHECK(luma != 0);
    CHECK(chroma != 0);
    CHECK(luma->coefficient_count == AV2H_WIENER_NONSEP_LUMA_TAPS);
    CHECK(chroma->coefficient_count == AV2H_WIENER_NONSEP_CHROMA_TAPS);
    CHECK(luma->subset_count == 4U);
    CHECK(chroma->subset_count == 3U);
    /* Luma has no cross component taps, so every coefficient participates in
       the symmetric pairing. Chroma pairs only the first six. */
    CHECK(luma->symmetric_first == AV2H_WIENER_NONSEP_LUMA_TAPS);
    CHECK(chroma->symmetric_first == 6U);
    /* Signalled subsets, mirroring wienerns_subsetcfg_large_y and
       wienerns_subsetcfg_uv. They are not nested, and the final subset of
       each plane covers every coefficient. */
    CHECK(luma->subset_mask[0U] == 0x0000003fU);
    CHECK(luma->subset_mask[1U] == 0x00000fc3U);
    CHECK(luma->subset_mask[2U] == 0x00000fffU);
    CHECK(luma->subset_mask[3U] == 0x0000ffffU);
    CHECK(chroma->subset_mask[0U] == 0x0000003fU);
    CHECK(chroma->subset_mask[1U] == 0x000003ffU);
    CHECK(chroma->subset_mask[2U] == 0x0003ffffU);
    CHECK(luma->subset_mask[luma->subset_count - 1U] ==
          (uint32_t)((1U << AV2H_WIENER_NONSEP_LUMA_TAPS) - 1U));
    CHECK(chroma->subset_mask[chroma->subset_count - 1U] ==
          (uint32_t)((1U << AV2H_WIENER_NONSEP_CHROMA_TAPS) - 1U));
    /* Every signalled coefficient must have a decodable range. */
    for (index = 0U; index < luma->coefficient_count; ++index) {
        CHECK(luma->bits[index] > 0U);
        CHECK(luma->minimum[index] < 0);
    }
    for (index = 0U; index < chroma->coefficient_count; ++index) {
        CHECK(chroma->bits[index] > 0U);
        CHECK(chroma->minimum[index] < 0);
    }
}

/* Frame filter match indices select a predictor: slot zero is the all zero
   filter, slots below the class count refer to previously decoded classes of
   the same plane, and higher slots pick a shuffled pre-computed Wiener
   filter (luma only). */
static void test_wienerns_frame_predictor(void) {
    int16_t decoded[AV2H_WIENER_NONSEP_MAX_CLASSES]
                   [AV2H_WIENER_NONSEP_MAX_TAPS];
    int16_t taps[AV2H_WIENER_NONSEP_MAX_TAPS];
    unsigned int index;

    for (index = 0U; index < AV2H_WIENER_NONSEP_MAX_CLASSES; ++index) {
        unsigned int tap;
        for (tap = 0U; tap < AV2H_WIENER_NONSEP_MAX_TAPS; ++tap) {
            decoded[index][tap] = (int16_t)((int)index + 1);
        }
    }

    /* Match index zero yields the zero filter. */
    CHECK(av2h_wienerns_frame_predictor(0U, 0U, 1U, 2U, decoded, taps) ==
          AV2H_OK);
    for (index = 0U; index < AV2H_WIENER_NONSEP_MAX_TAPS; ++index) {
        CHECK(taps[index] == 0);
    }

    /* Match index one on class one copies class zero. */
    CHECK(av2h_wienerns_frame_predictor(0U, 1U, 1U, 2U, decoded, taps) ==
          AV2H_OK);
    for (index = 0U; index < AV2H_WIENER_NONSEP_MAX_TAPS; ++index) {
        CHECK(taps[index] == 1);
    }

    /* Referring to a class that has not been decoded yet is invalid. */
    CHECK(av2h_wienerns_frame_predictor(0U, 1U, 0U, 2U, decoded, taps) ==
          AV2H_INVALID_DATA);

    /* Chroma has no pre-computed filter bank. */
    CHECK(av2h_wienerns_frame_predictor(1U, 1U, 0U, 1U, decoded, taps) ==
          AV2H_INVALID_DATA);

    /* Luma pre-computed slots decode and stay inside the signalled range. */
    CHECK(av2h_wienerns_frame_predictor(0U, 5U, 0U, 1U, decoded, taps) ==
          AV2H_OK);
    {
        const Av2hWienerNonsepParameters *luma = av2h_wienerns_parameters(0U);
        for (index = 0U; index < luma->coefficient_count; ++index) {
            int maximum = luma->minimum[index] + (1 << luma->bits[index]) - 1;
            CHECK(taps[index] >= luma->minimum[index]);
            CHECK(taps[index] <= maximum);
        }
    }

    /* Out of range match indices and arguments fail closed. */
    CHECK(av2h_wienerns_frame_predictor(0U, 64U, 0U, 1U, decoded, taps) ==
          AV2H_INVALID_DATA);
    CHECK(av2h_wienerns_frame_predictor(0U, 0U, 0U, 0U, decoded, taps) ==
          AV2H_INVALID_ARGUMENT);
    CHECK(av2h_wienerns_frame_predictor(0U, 0U, 2U, 2U, decoded, 0) ==
          AV2H_INVALID_ARGUMENT);
}

/* The multi class map folds the 25 pre-computed Wiener classifier buckets
   onto the signalled class count. */
static void test_wienerns_class_map(void) {
    static const unsigned int counts[] = { 1U, 2U, 3U, 4U, 6U, 8U, 12U, 16U };
    unsigned int count_index;
    unsigned int set_index;

    for (set_index = 0U; set_index < 4U; ++set_index) {
        for (count_index = 0U;
             count_index < sizeof(counts) / sizeof(counts[0]);
             ++count_index) {
            unsigned int count = counts[count_index];
            const uint8_t *map = av2h_wienerns_class_map(count, set_index);
            unsigned int index;
            unsigned int seen = 0U;
            CHECK(map != 0);
            if (map == 0) continue;
            for (index = 0U; index < 256U; ++index) {
                CHECK(map[index] < count);
                if (map[index] < count) seen |= 1U << map[index];
            }
            CHECK(seen == (unsigned int)((1U << count) - 1U));
        }
    }
    /* Unsupported counts fall back to the single class map. */
    CHECK(av2h_wienerns_class_map(5U, 0U) ==
          av2h_wienerns_class_map(1U, 0U));
}

/* Multi class luma Wiener nonseparable restoration needs the transform skip
   map for classification, single class does not. Neither does the separable
   Wiener path. */
static void test_restoration_tx_skip_requirement(void) {
    Av2hFrameState frame = { 0 };

    CHECK(av2h_frame_restoration_needs_tx_skip(0) == 0);

    frame.restoration_type[0] = AV2H_RESTORE_NONE;
    CHECK(av2h_frame_restoration_needs_tx_skip(&frame) == 0);

    frame.restoration_type[0] = AV2H_RESTORE_PC_WIENER;
    CHECK(av2h_frame_restoration_needs_tx_skip(&frame) == 1);

    frame.restoration_type[0] = AV2H_RESTORE_WIENER_NONSEP;
    frame.restoration_num_filter_classes[0] = 1U;
    CHECK(av2h_frame_restoration_needs_tx_skip(&frame) == 0);

    frame.restoration_num_filter_classes[0] = 2U;
    CHECK(av2h_frame_restoration_needs_tx_skip(&frame) == 1);

    /* A chroma-only Wiener nonseparable plane never pulls in the map. */
    frame.restoration_type[0] = AV2H_RESTORE_NONE;
    frame.restoration_type[1] = AV2H_RESTORE_WIENER_NONSEP;
    frame.restoration_num_filter_classes[1] = 16U;
    CHECK(av2h_frame_restoration_needs_tx_skip(&frame) == 0);
}

static void test_restoration_format_and_switchable_dispatch(void) {
    uint8_t source_data[3U][64U];
    uint8_t deblocked_data[3U][64U];
    uint8_t destination_data[3U][64U];
    uint8_t unit_type[3U] = {
        AV2H_RESTORE_WIENER_NONSEP,
        AV2H_RESTORE_WIENER_NONSEP,
        AV2H_RESTORE_WIENER_NONSEP
    };
    uint8_t tx_skip[4U] = { 0U, 0U, 0U, 0U };
    int16_t taps[3U][AV2H_WIENER_NONSEP_MAX_TAPS] = { { 0 } };
    Av2hFilterPlanes source = { 0 };
    Av2hFilterPlanes deblocked = { 0 };
    Av2hFilterPlanes destination = { 0 };
    Av2hRestorationControlMap controls = { 0 };
    Av2hSequenceState sequence = { 0 };
    Av2hFrameState frame = { 0 };
    unsigned int plane;
    size_t index;

    for (plane = 0U; plane < 3U; ++plane) {
        for (index = 0U; index < 64U; ++index) {
            source_data[plane][index] = (uint8_t)(16U + plane + index);
            deblocked_data[plane][index] = source_data[plane][index];
            destination_data[plane][index] = 0U;
        }
        source.plane[plane] = (Av2hFilterPlane){
            source_data[plane], 8U, 8U, 8U
        };
        deblocked.plane[plane] = (Av2hFilterPlane){
            deblocked_data[plane], 8U, 8U, 8U
        };
        destination.plane[plane] = (Av2hFilterPlane){
            destination_data[plane], 8U, 8U, 8U
        };
        controls.unit_flags[plane] = &unit_type[plane];
        controls.unit_taps[plane] = taps[plane];
        controls.unit_columns[plane] = 1U;
        controls.unit_rows[plane] = 1U;
        controls.unit_size[plane] = 8U;
        frame.restoration_num_filter_classes[plane] = 1U;
    }
    controls.tx_skip = tx_skip;
    controls.tx_skip_stride = 2U;

    frame.chroma_format_idc = 1U;
    frame.restoration_type[0] = AV2H_RESTORE_WIENER_NONSEP;
    CHECK(av2h_wiener_nonsep_filter_rows(
              &destination, &source, &deblocked, &sequence, &frame,
              &controls, 0U, SIZE_MAX) == AV2H_OK);
    CHECK(memcmp(destination_data[0], source_data[0], 64U) == 0);

    frame.chroma_format_idc = 2U;
    frame.restoration_type[1] = AV2H_RESTORE_WIENER_NONSEP;
    frame.restoration_type[2] = AV2H_RESTORE_WIENER_NONSEP;
    for (plane = 0U; plane < 3U; ++plane) {
        frame.restoration_unit_columns[plane] = 1U;
        frame.restoration_unit_rows[plane] = 1U;
        frame.restoration_unit_count[plane] = 1U;
        frame.restoration_unit_size[plane] = 8U;
    }
    CHECK(av2h_wiener_nonsep_filter_rows(
              &destination, &source, &deblocked, &sequence, &frame,
              &controls, 0U, SIZE_MAX) == AV2H_OK);
    for (plane = 0U; plane < 3U; ++plane) {
        CHECK(memcmp(destination_data[plane], source_data[plane], 64U) == 0);
    }

    frame.restoration_type[0] = AV2H_RESTORE_SWITCHABLE;
    unit_type[0] = AV2H_RESTORE_PC_WIENER;
    CHECK(av2h_pc_wiener_filter_rows(
              &destination.plane[0], &source.plane[0], &deblocked.plane[0],
              &frame, &controls, 0U, SIZE_MAX) == AV2H_OK);
}

static void test_wienerns_i444_stripe_and_frame_edges(void) {
    enum { width = 13, height = 60, stride = 17 };
    static const uint8_t flags[] = {AV2H_RESTORE_WIENER_NONSEP};
    static const int16_t luma_taps[AV2H_WIENER_NONSEP_MAX_TAPS] = {[12] = 32};
    static const int16_t chroma_taps[AV2H_WIENER_NONSEP_MAX_TAPS] = {[5] = 32, [14] = 32};
    static const struct {
        size_t row, column;
        uint8_t luma, chroma;
    } expected[] = {
        {0U, 0U, 81U, 32U}, {0U, 4U, 85U, 43U},
        {55U, 0U, 125U, 22U}, {55U, 4U, 129U, 33U}, {55U, 12U, 137U, 55U},
        {56U, 0U, 126U, 32U}, {56U, 4U, 130U, 43U}, {56U, 12U, 138U, 65U},
        {59U, 4U, 132U, 42U}, {59U, 12U, 140U, 65U},
    };
    uint8_t source_data[2][stride * height];
    uint8_t deblocked_data[2][stride * height];
    uint8_t output_data[2][stride * height];
    Av2hFilterPlanes source = {0};
    Av2hFilterPlanes deblocked = {0};
    Av2hFilterPlanes destination = {0};
    Av2hRestorationControlMap controls = {0};
    Av2hSequenceState sequence = {0};
    Av2hFrameState frame = {0};
    frame.chroma_format_idc = 2U;
    memset(output_data, 0xa5, sizeof(output_data));
    for (size_t y = 0U; y < height; ++y) {
        for (size_t x = 0U; x < stride; ++x) {
            size_t index = y * stride + x;
            source_data[0][index] = (uint8_t)(80U + y + x);
            deblocked_data[0][index] = (uint8_t)(40U + y + x);
            source_data[1][index] = deblocked_data[1][index] = (uint8_t)(30U + 3U * x);
        }
    }
    for (unsigned int plane = 0U; plane < 2U; ++plane) {
        source.plane[plane] = (Av2hFilterPlane){source_data[plane], stride, width, height};
        deblocked.plane[plane] = (Av2hFilterPlane){deblocked_data[plane], stride, width, height};
        destination.plane[plane] = (Av2hFilterPlane){output_data[plane], stride, width, height};
        controls.unit_flags[plane] = flags;
        controls.unit_taps[plane] = plane == 0U ? luma_taps : chroma_taps;
        controls.unit_columns[plane] = 1U;
        controls.unit_rows[plane] = 1U;
        controls.unit_size[plane] = 64U;
        frame.restoration_type[plane] = AV2H_RESTORE_WIENER_NONSEP;
        frame.restoration_num_filter_classes[plane] = 1U;
    }
    CHECK(av2h_wiener_nonsep_filter_rows(&destination, &source, &deblocked, &sequence, &frame,
                                        &controls, 0U, SIZE_MAX) == AV2H_OK);
    for (size_t i = 0U; i < sizeof(expected) / sizeof(expected[0]); ++i) {
        size_t index = expected[i].row * stride + expected[i].column;
        CHECK(output_data[0][index] == expected[i].luma);
        CHECK(output_data[1][index] == expected[i].chroma);
    }
    for (unsigned int plane = 0U; plane < 2U; ++plane) {
        for (size_t y = 0U; y < height; ++y)
            CHECK(buffer_is_value(output_data[plane] + y * stride + width, stride - width, 0xa5U));
    }
}

static void test_wienerns_i420_cache_edges(void) {
    enum { luma_width = 133, luma_height = 67, uv_width = 67, uv_height = 34 };
    static uint8_t luma[luma_width * luma_height], deblock[luma_width * luma_height];
    static uint8_t chroma[uv_width * uv_height], uv_deblock[uv_width * uv_height];
    static uint8_t output[uv_width * uv_height];
    static const uint8_t flags[] = {AV2H_RESTORE_WIENER_NONSEP};
    static const int16_t taps[AV2H_WIENER_NONSEP_MAX_TAPS] = {[14] = 32, [16] = 32};
    static const struct {
        size_t y, x;
        uint8_t expected[3];
    } samples[] = {
        {0U, 0U, {106U, 106U, 106U}}, {0U, 66U, {101U, 101U, 101U}},
        {27U, 63U, {17U, 17U, 17U}}, {27U, 64U, {77U, 139U, 139U}},
        {28U, 64U, {37U, 100U, 100U}}, {33U, 66U, {100U, 100U, 100U}},
    };
    Av2hFilterPlanes input = {.plane = {{luma, luma_width, luma_width, luma_height},
                                       {chroma, uv_width, uv_width, uv_height}}};
    Av2hFilterPlanes deblocked = {.plane = {{deblock, luma_width, luma_width, luma_height},
                                           {uv_deblock, uv_width, uv_width, uv_height}}};
    Av2hFilterPlanes destination = {.plane = {[1] = {output, uv_width, uv_width, uv_height}}};
    Av2hRestorationControlMap controls = {.unit_flags = {[1] = flags},
                                         .unit_taps = {[1] = taps},
                                         .unit_columns = {[1] = 1U},
                                         .unit_rows = {[1] = 1U},
                                         .unit_size = {[1] = 64U}};
    Av2hSequenceState sequence = {0};
    Av2hFrameState frame = {.restoration_type = {[1] = AV2H_RESTORE_WIENER_NONSEP},
                            .restoration_num_filter_classes = {[1] = 1U}};
    for (size_t y = 0U; y < luma_height; ++y) {
        for (size_t x = 0U; x < luma_width; ++x) {
            luma[y * luma_width + x] = (uint8_t)(65U + y + 3U * x + 9U * (x % 3U));
            deblock[y * luma_width + x] = (uint8_t)(112U + 3U * y + 5U * x + 7U * (x % 3U));
        }
    }
    memset(chroma, 100, sizeof(chroma));
    memset(uv_deblock, 100, sizeof(uv_deblock));
    for (uint8_t filter = 0U; filter < 3U; ++filter) {
        sequence.cfl_downsample_filter_index = filter;
        CHECK(av2h_wiener_nonsep_filter_rows(&destination, &input, &deblocked, &sequence, &frame,
                                            &controls, 0U, SIZE_MAX) == AV2H_OK);
        for (size_t i = 0U; i < sizeof(samples) / sizeof(samples[0]); ++i)
            CHECK(output[samples[i].y * uv_width + samples[i].x] == samples[i].expected[filter]);
    }
}

static int reference_rows_overlap(uintptr_t left, size_t left_stride, size_t left_width,
                                  size_t left_height, uintptr_t right, size_t right_stride,
                                  size_t right_width, size_t right_height, size_t sample_bytes) {
    size_t a = 0U;
    size_t b = 0U;
    while (a < left_height && b < right_height) {
        size_t lo, ro, lw, rw;
        uintptr_t ls, rs;
        if (!av2h_size_multiply(a, left_stride, &lo) ||
            !av2h_size_multiply(lo, sample_bytes, &lo) ||
            !av2h_size_multiply(b, right_stride, &ro) ||
            !av2h_size_multiply(ro, sample_bytes, &ro) ||
            !av2h_size_multiply(left_width, sample_bytes, &lw) ||
            !av2h_size_multiply(right_width, sample_bytes, &rw) ||
            lo > UINTPTR_MAX || ro > UINTPTR_MAX ||
            left > UINTPTR_MAX - lo || right > UINTPTR_MAX - ro)
            return 1;
        ls = left + lo;
        rs = right + ro;
        if (lw > UINTPTR_MAX - ls || rw > UINTPTR_MAX - rs)
            return 1;
        if (ls < rs + rw && rs < ls + lw)
            return 1;
        if (ls + lw <= rs) ++a;
        else ++b;
    }
    return 0;
}

static void test_plane_overlap_bounds(void) {
    static const uintptr_t addresses[] = {0U, 1U, 16U, 128U, UINTPTR_MAX - 128U,
                                          UINTPTR_MAX - 16U, UINTPTR_MAX};
    static const size_t strides[] = {0U, 1U, 4U, 8U, 17U, SIZE_MAX / 2U, SIZE_MAX};
    uint32_t random = 0x94a71c35U;
    size_t index;
    for (index = 0U; index < 12000U; ++index) {
        uintptr_t a;
        uintptr_t b;
        size_t as, bs;
        uint16_t aw, bw, ah, bh;
        random = random * 1664525U + 1013904223U;
        a = addresses[(random >> 24U) % 7U];
        b = addresses[(random >> 16U) % 7U];
        as = strides[(random >> 8U) % 7U];
        bs = strides[random % 7U];
        random = random * 1664525U + 1013904223U;
        aw = (uint16_t)((random >> 24U) % 9U);
        bw = (uint16_t)((random >> 16U) % 9U);
        ah = (uint16_t)((random >> 8U) % 5U);
        bh = (uint16_t)(random % 5U);
        Av2hFilterPlane left = {(uint8_t *)a, as, aw, ah};
        Av2hFilterPlane right = {(uint8_t *)b, bs, bw, bh};
        Av2hFilterPlaneU16 left16 = {(uint16_t *)a, as, aw, ah};
        Av2hFilterPlaneU16 right16 = {(uint16_t *)b, bs, bw, bh};
        CHECK(filter_plane_rows_overlap(&left, &right) ==
              reference_rows_overlap(a, as, aw, ah, b, bs, bw, bh, 1U));
        CHECK(filter_plane_rows_overlap_u16(&left16, &right16) ==
              reference_rows_overlap(a, as, aw, ah, b, bs, bw, bh, 2U));
    }
    {
        Av2hFilterPlane left = {(uint8_t *)(uintptr_t)0x10000U, 16U, 8U, UINT16_MAX};
        Av2hFilterPlane right = {(uint8_t *)(uintptr_t)0x200000U, 16U, 8U, UINT16_MAX};
        Av2hFilterPlaneU16 left16 = {(uint16_t *)(uintptr_t)0x10000U, 16U, 8U, UINT16_MAX};
        Av2hFilterPlaneU16 right16 = {(uint16_t *)(uintptr_t)0x400000U, 16U, 8U, UINT16_MAX};
        CHECK(!filter_plane_rows_overlap(&left, &right));
        CHECK(!filter_plane_rows_overlap_u16(&left16, &right16));
        left = (Av2hFilterPlane){(uint8_t *)(uintptr_t)128U, 8U, 4U, 8U};
        right = (Av2hFilterPlane){(uint8_t *)(uintptr_t)132U, 8U, 4U, 8U};
        CHECK(!filter_plane_rows_overlap(&left, &right));
        right.data = (uint8_t *)(uintptr_t)131U;
        CHECK(filter_plane_rows_overlap(&left, &right));
    }
}

static Av2hStatus reference_filter_pipeline(Av2hFilterPlanes *planes,
    Av2hFilterPlanesU16 *wide, const Av2hSequenceState *sequence, const Av2hFrameState *frame,
    Av2hFilterWorkspace *work, const Av2hSampleDomain *domain) {
    Av2hStatus status;
    unsigned int plane;
    if (wide != NULL) {
        status = av2h_deblock_stage_u16(wide, sequence, frame, work, domain);
        if (status != AV2H_OK) return status;
        status = av2h_cdef_filter_rows_u16(&work->cdef_u16, &work->deblocked_u16,
                                            sequence, frame, &work->cdef_controls, 0U, SIZE_MAX, domain);
        if (status != AV2H_OK) return status;
        status = av2h_ccso_filter_rows_u16(&work->cdef_u16,
            work->deblocked_u16.plane[0].data, work->deblocked_u16.plane[0].stride_samples,
            sequence, frame, &work->ccso_controls, 0U, SIZE_MAX, domain);
        if (status != AV2H_OK) return status;
        status = av2h_gdf_filter_frame_u16(&wide->plane[0], &work->cdef_u16.plane[0],
            &work->deblocked_u16.plane[0], sequence, frame, &work->gdf_controls, domain);
        if (status != AV2H_OK) return status;
        for (plane = 1U; plane < av2h_frame_plane_count(frame); ++plane)
            filter_copy_plane_u16(&wide->plane[plane], &work->cdef_u16.plane[plane]);
        return AV2H_OK;
    }
    for (plane = 0U; plane < av2h_frame_plane_count(frame); ++plane)
        filter_copy_plane(&work->deblocked.plane[plane], &planes->plane[plane]);
    status = av2h_deblock_filter_frame(&work->deblocked, sequence, frame, &work->deblock_map);
    if (status != AV2H_OK) return status;
    status = av2h_cdef_filter_rows(&work->cdef, &work->deblocked, sequence, frame,
                                    &work->cdef_controls, 0U, SIZE_MAX);
    if (status != AV2H_OK) return status;
    status = av2h_ccso_filter_rows(&work->cdef, work->deblocked.plane[0].data,
        work->deblocked.plane[0].stride_samples, sequence, frame, &work->ccso_controls, 0U, SIZE_MAX);
    if (status != AV2H_OK) return status;
    if (frame->restoration_type[0] != AV2H_RESTORE_NONE) {
        Av2hFilterPlanes restored = *planes;
        restored.plane[0] = work->restoration;
        status = av2h_wiener_nonsep_filter_rows(&restored, &work->cdef, &work->deblocked,
                                                  sequence, frame, &work->restoration_controls, 0U, SIZE_MAX);
        if (status != AV2H_OK) return status;
    }
    status = av2h_gdf_filter_frame(&planes->plane[0],
        frame->restoration_type[0] != AV2H_RESTORE_NONE ? &work->restoration : &work->cdef.plane[0],
        &work->cdef.plane[0], &work->deblocked.plane[0], sequence, frame, &work->gdf_controls);
    if (status != AV2H_OK) return status;
    for (plane = 1U; plane < av2h_frame_plane_count(frame); ++plane) {
        if (frame->restoration_type[plane] == AV2H_RESTORE_NONE)
            filter_copy_plane(&planes->plane[plane], &work->cdef.plane[plane]);
    }
    return AV2H_OK;
}

static void test_accepted_filter_aliases(void) {
    unsigned int alias;
    unsigned int features;
    for (alias = 0U; alias < 3U; ++alias)
    for (features = 0U; features < 16U; ++features) {
        _Alignas(16) uint8_t memory[2][4096];
        uint8_t pixels[2][96];
        Av2hFilterPlanes planes[2];
        Av2hFilterWorkspace work[2];
        Av2hFilterWorkspaceStorage storage[2];
        Av2hFilterWorkspaceLayout layout;
        Av2hFrameState frame = {0};
        Av2hFrameSyntaxStorage syntax = {0};
        Av2hSequenceState sequence = {0};
        unsigned int copy, plane;
        size_t index;
        av2h_frame_syntax_storage_bind(&frame, &syntax);
        frame.width = 8U;
        frame.height = 8U;
        frame.base_q_index = 173U;
        sequence.info.bit_depth_idc = 1U;
        sequence.superblock_size = 64U;
        sequence.enable_cdef = 1U;
        sequence.enable_ccso = 1U;
        sequence.enable_gdf = 1U;
        frame.cdef_strength_count = (features & 2U) != 0U;
        frame.cdef_on_skip_transform = 1U;
        frame.cdef_damping = 5U;
        frame.cdef_y_strength[0] = 42U;
        frame.cdef_uv_strength[0] = 28U;
        frame.gdf_mode = (features & 8U) != 0U;
        for (index = 0U; index < 4U; ++index)
            frame.deblock_enabled[index] = (uint8_t)(features & 1U);
        for (plane = 0U; plane < 3U; ++plane) {
            frame.ccso[plane].enabled = (features & 4U) != 0U;
            frame.ccso[plane].band_only = 1U;
            frame.ccso[plane].offset_count = 1U;
            frame.ccso[plane].filter_offset[0] = (int8_t)(plane + 1U);
        }
        CHECK(av2h_filter_workspace_query(&frame, 1U, &layout) == AV2H_OK);
        for (copy = 0U; copy < 2U; ++copy) {
            for (index = 0U; index < sizeof(pixels[copy]); ++index)
                pixels[copy][index] = (uint8_t)(index * 17U + 37U);
            initialize_planes(&planes[copy], pixels[copy], pixels[copy] + 64U,
                              pixels[copy] + 80U);
            CHECK(av2h_filter_workspace_init(&frame, 1U, memory[copy], sizeof(memory[copy]),
                &work[copy], &storage[copy]) == AV2H_OK);
            populate_workspace_maps(&layout, &storage[copy], frame.base_q_index);
            for (plane = 0U; plane < 3U; ++plane)
                storage[copy].ccso_controls[plane][0] = 1U;
            if (alias == 0U) {
                planes[copy].plane[1].data = pixels[copy] + 16U;
                planes[copy].plane[2].data = pixels[copy] + 32U;
            } else if (alias == 1U) {
                work[copy].deblocked.plane[1].data = work[copy].deblocked.plane[0].data + 16U;
            } else {
                work[copy].cdef.plane[1].data = work[copy].cdef.plane[0].data + 16U;
            }
        }
        CHECK(reference_filter_pipeline(&planes[0], NULL, &sequence, &frame, &work[0],
                                        &av2h_sample_domain_10bit) == AV2H_OK);
        CHECK(av2h_filter_frame(&planes[1], &sequence, &frame, &work[1], NULL) == AV2H_OK);
        CHECK(memcmp(pixels[0], pixels[1], sizeof(pixels[0])) == 0);
    }
}

static int filter_reverse_dispatch(void *context, size_t count, size_t min_chunk,
    Av2hParallelBody body, void *argument) {
    size_t index = count;
    (void)context;
    (void)min_chunk;
    while (index != 0U) {
        int status;
        --index;
        status = body(index, index + 1U, (unsigned int)(index % 4U), argument);
        if (status != 0)
            return status;
    }
    return 0;
}

static void test_active_filter_stages(const Av2hExecution *execution) {
    uint64_t transcript = UINT64_C(14695981039346656037);
    size_t cases = 0U;
    unsigned int bytes, format, geometry, features;
    for (bytes = 1U; bytes <= 2U; ++bytes)
    for (format = 0U; format < 3U; ++format)
    for (geometry = 0U; geometry < 2U; ++geometry)
    for (features = 0U; features < (bytes == 1U ? 32U : 16U); ++features) {
        Av2hFrameState frame = {0};
        Av2hFrameSyntaxStorage syntax = {0};
        Av2hSequenceState sequence = {0};
        Av2hFilterWorkspace work[3];
        Av2hFilterWorkspaceStorage storage[3];
        Av2hFilterWorkspaceLayout layout;
        Av2hFilterPlanes planes[3] = {0};
        Av2hFilterPlanesU16 wide[3] = {0};
        const Av2hSampleDomain *domain = &av2h_sample_domain_10bit;
        void *memory[3];
        void *pixels[3][3] = {{0}};
        uint8_t cdef_flags[4] = {0U, 1U, 1U, 0U};
        uint8_t gdf_flags[4] = {1U, 0U, 1U, 1U};
        uint8_t restoration_flags[3][4] = {{0}};
        int16_t restoration_taps[3][4][AV2H_WIENER_NONSEP_MAX_TAPS] = {{{0}}};
        unsigned int copy, plane;
        uint32_t random = 37U + features + 71U * format + 997U * geometry + 10007U * bytes;
        av2h_frame_syntax_storage_bind(&frame, &syntax);
        frame.width = geometry == 0U ? 63U : 128U;
        frame.height = geometry == 0U ? 65U : 128U;
        frame.plane_count = format == 0U ? 1U : 3U;
        frame.chroma_format_idc = format == 2U ? 2U : 0U;
        frame.base_q_index = bytes == 1U ? 173U : 221U;
        frame.deblock_enabled[(format + geometry) % 4U] = (uint8_t)(features & 1U);
        sequence.info.bit_depth_idc = bytes == 1U ? 1U : 0U;
        sequence.superblock_size = 64U;
        sequence.enable_cdef = 1U;
        sequence.enable_ccso = 1U;
        sequence.enable_gdf = 1U;
        sequence.enable_restoration = bytes == 1U;
        sequence.disable_loopfilters_across_tiles = (uint8_t)geometry;
        frame.tile_column_count = geometry == 0U ? 1U : 2U;
        frame.tile_row_count = geometry == 0U ? 1U : 2U;
        frame.tile_column_start_sb[1] = 1U;
        frame.tile_column_start_sb[2] = 2U;
        frame.tile_row_start_sb[1] = 1U;
        frame.tile_row_start_sb[2] = 2U;
        frame.cdef_strength_count = (features & 2U) != 0U ? 2U : 0U;
        frame.cdef_on_skip_transform = 1U;
        frame.cdef_damping = 5U;
        frame.cdef_y_strength[0] = 42U;
        frame.cdef_y_strength[1] = 58U;
        frame.cdef_uv_strength[0] = 28U;
        frame.cdef_uv_strength[1] = 45U;
        for (plane = 0U; plane < av2h_frame_plane_count(&frame); ++plane) {
            frame.ccso[plane].enabled = (features & 4U) != 0U &&
                                        plane == (format + geometry) % av2h_frame_plane_count(&frame);
            frame.ccso[plane].band_only = 1U;
            frame.ccso[plane].offset_count = 1U;
            frame.ccso[plane].filter_offset[0] = 3;
            if ((features & 16U) != 0U) {
                frame.restoration_type[plane] = AV2H_RESTORE_WIENER_NONSEP;
                frame.restoration_unit_size[plane] = 64U;
                frame.restoration_unit_columns[plane] =
                    (av2h_frame_plane_dimension(&frame, plane, frame.width) + 63U) / 64U;
                frame.restoration_unit_rows[plane] =
                    (av2h_frame_plane_dimension(&frame, plane, frame.height) + 63U) / 64U;
                frame.restoration_unit_count[plane] = frame.restoration_unit_columns[plane] *
                                                      frame.restoration_unit_rows[plane];
                frame.restoration_num_filter_classes[plane] = 1U;
            }
        }
        frame.gdf_mode = (features & 8U) != 0U ? (uint8_t)(geometry + 1U) : 0U;
        frame.gdf_qp_index = (uint8_t)(features % 4U);
        frame.gdf_scale_index = (uint8_t)((features / 4U) % 4U);
        frame.gdf_block_size = 64U;
        frame.gdf_block_columns = (frame.width + 63U) / 64U;
        frame.gdf_block_rows = (frame.height + 63U) / 64U;
        CHECK(av2h_filter_workspace_query(&frame, bytes, &layout) == AV2H_OK);
        for (copy = 0U; copy < 3U; ++copy) {
            memory[copy] = malloc(layout.size_bytes);
            CHECK(memory[copy] != NULL);
            if (memory[copy] == NULL) exit(1);
            av2h_memory_fill(memory[copy], 0xa5U, layout.size_bytes);
            CHECK(av2h_filter_workspace_init(&frame, bytes, memory[copy], layout.size_bytes,
                &work[copy], &storage[copy]) == AV2H_OK);
            populate_workspace_maps(&layout, &storage[copy], frame.base_q_index);
            for (plane = 0U; plane < av2h_frame_plane_count(&frame); ++plane) {
                void *db = bytes == 1U ? (void *)work[copy].deblocked.plane[plane].data
                                       : (void *)work[copy].deblocked_u16.plane[plane].data;
                void *cdf = bytes == 1U ? (void *)work[copy].cdef.plane[plane].data
                                        : (void *)work[copy].cdef_u16.plane[plane].data;
                av2h_memory_fill(db, 0xa5U, layout.stage_plane_bytes[plane]);
                av2h_memory_fill(cdf, 0xa5U, layout.stage_plane_bytes[plane]);
            }
            work[copy].cdef_controls = (Av2hCdefControlMap){cdef_flags,
                ((size_t)frame.width + 63U) / 64U, ((size_t)frame.height + 63U) / 64U};
            work[copy].gdf_controls = (Av2hGdfControlMap){gdf_flags, frame.gdf_block_columns,
                frame.gdf_block_columns, frame.gdf_block_rows, 64U};
            for (plane = 0U; plane < av2h_frame_plane_count(&frame); ++plane) {
                size_t index;
                pixels[copy][plane] = malloc(layout.stage_plane_bytes[plane]);
                CHECK(pixels[copy][plane] != NULL);
                if (pixels[copy][plane] == NULL) exit(1);
                planes[copy].plane[plane] = (Av2hFilterPlane){pixels[copy][plane],
                    layout.plane_width[plane], layout.plane_width[plane], layout.plane_height[plane]};
                wide[copy].plane[plane] = (Av2hFilterPlaneU16){pixels[copy][plane],
                    layout.plane_width[plane], layout.plane_width[plane], layout.plane_height[plane]};
                for (index = 0U; index < layout.stage_plane_bytes[plane] / bytes; ++index) {
                    if (copy == 0U) {
                        random = random * 1664525U + 1013904223U;
                        if (bytes == 1U) planes[copy].plane[plane].data[index] = (uint8_t)(random >> 24U);
                        else wide[copy].plane[plane].data[index] = (uint16_t)((random >> 16U) & 1023U);
                    }
                }
                if (copy != 0U) memcpy(pixels[copy][plane], pixels[0][plane],
                                       layout.stage_plane_bytes[plane]);
                av2h_memory_fill(storage[copy].ccso_controls[plane], 1U, layout.ccso_control_count);
                for (index = 0U; index < 4U; ++index) {
                    restoration_flags[plane][index] = AV2H_RESTORE_WIENER_NONSEP;
                    restoration_taps[plane][index][0] = -3;
                    restoration_taps[plane][index][1] = 7;
                }
                work[copy].restoration_controls.unit_flags[plane] = restoration_flags[plane];
                work[copy].restoration_controls.unit_taps[plane] = &restoration_taps[plane][0][0];
                work[copy].restoration_controls.unit_columns[plane] = frame.restoration_unit_columns[plane];
                work[copy].restoration_controls.unit_rows[plane] = frame.restoration_unit_rows[plane];
                work[copy].restoration_controls.unit_size[plane] = frame.restoration_unit_size[plane];
            }
        }
        CHECK((bytes == 1U ?
            av2h_cdef_filter_rows(&planes[1], &work[1].deblocked, &sequence, &frame,
                &work[1].cdef_controls, 1U, SIZE_MAX) :
            av2h_cdef_filter_rows_u16(&wide[1], &work[1].deblocked_u16, &sequence, &frame,
                &work[1].cdef_controls, 1U, SIZE_MAX, domain)) == AV2H_INVALID_ARGUMENT);
        CHECK((bytes == 1U ?
            av2h_ccso_filter_rows(&planes[1], planes[1].plane[0].data,
                planes[1].plane[0].stride_samples, &sequence, &frame,
                &work[1].ccso_controls, 64U, 0U) :
            av2h_ccso_filter_rows_u16(&wide[1], wide[1].plane[0].data,
                wide[1].plane[0].stride_samples, &sequence, &frame,
                &work[1].ccso_controls, 64U, 0U, domain)) == AV2H_INVALID_ARGUMENT);
        CHECK(reference_filter_pipeline(&planes[0], bytes == 2U ? &wide[0] : NULL,
            &sequence, &frame, &work[0], domain) == AV2H_OK);
        {
            Av2hStatus status = bytes == 1U ?
                av2h_filter_frame(&planes[1], &sequence, &frame, &work[1], NULL) :
                av2h_filter_stage_u16(&wide[1], &sequence, &frame, &work[1], domain, NULL);
            if (status != AV2H_OK)
                fprintf(stderr, "staging bytes=%u format=%u geometry=%u features=%u status=%d\n",
                        bytes, format, geometry, features, (int)status);
            CHECK(status == AV2H_OK);
        }
        CHECK((bytes == 1U ?
            av2h_filter_frame(&planes[2], &sequence, &frame, &work[2], execution) :
            av2h_filter_stage_u16(&wide[2], &sequence, &frame, &work[2], domain,
                                             execution)) == AV2H_OK);
        for (plane = 0U; plane < av2h_frame_plane_count(&frame); ++plane) {
            size_t index;
            CHECK(memcmp(pixels[0][plane], pixels[1][plane], layout.stage_plane_bytes[plane]) == 0);
            CHECK(memcmp(pixels[0][plane], pixels[2][plane], layout.stage_plane_bytes[plane]) == 0);
            for (index = 0U; index < layout.stage_plane_bytes[plane] / bytes; ++index) {
                uint16_t sample = bytes == 1U ? planes[0].plane[plane].data[index]
                                               : wide[0].plane[plane].data[index];
                transcript = (transcript ^ (sample & 255U)) * UINT64_C(1099511628211);
                if (bytes == 2U)
                    transcript = (transcript ^ (sample >> 8U)) * UINT64_C(1099511628211);
            }
            if (frame.cdef_strength_count == 0U && frame.ccso[plane].enabled == 0U) {
                const void *unused = bytes == 1U ? (void *)work[1].cdef.plane[plane].data
                                                 : (void *)work[1].cdef_u16.plane[plane].data;
                CHECK(buffer_is_value(unused, layout.stage_plane_bytes[plane], 0xa5U));
            }
            if ((plane == 0U ? frame.deblock_enabled[0] == 0U &&
                               frame.deblock_enabled[1] == 0U
                             : frame.deblock_enabled[plane + 1U] == 0U) &&
                (plane != 0U || frame.gdf_mode == 0U) &&
                (plane == 0U || frame.restoration_type[plane] == AV2H_RESTORE_NONE)) {
                const void *unused = bytes == 1U ? (void *)work[1].deblocked.plane[plane].data
                                                 : (void *)work[1].deblocked_u16.plane[plane].data;
                CHECK(buffer_is_value(unused, layout.stage_plane_bytes[plane], 0xa5U));
            }
            free(pixels[0][plane]);
            free(pixels[1][plane]);
            free(pixels[2][plane]);
        }
        free(memory[0]);
        free(memory[1]);
        free(memory[2]);
        ++cases;
    }
    printf("filter staging: %zu cases, %016llx\n", cases, (unsigned long long)transcript);
    CHECK(cases == 288U && transcript == UINT64_C(0xcd102d5953a1827e));
}

int main(void) {
    test_plane_overlap_bounds();
    {
        Av2hExecution reverse = {NULL, filter_reverse_dispatch, 4U};
        Av2hTestPool pool;
        Av2hExecution concurrent;
        test_active_filter_stages(&reverse);
        av2h_test_pool_init(&pool, 4U);
        concurrent = av2h_test_pool_execution(&pool);
        test_active_filter_stages(&concurrent);
        CHECK((pool.workers_used & ~1U) != 0U);
        av2h_test_pool_destroy(&pool);
    }
    test_accepted_filter_aliases();
    test_workspace_model();
    test_wide_q_index_handoff();
    test_quantizer_threshold_domains();
    test_frame_decode_workspace_model();
    test_frame_workspace_prepare_rejection(1U);
    test_frame_workspace_prepare_rejection(2U);
    test_filter_pipeline();
    test_disabled_filters_no_op();
    test_visible_i420_crop();
    test_deblock_edge();
    test_deblock_edge_u16();
    test_deblock_asymmetric_lengths();
    test_deblock_frame();
    test_deblock_frame_u16();
    test_deblock_stage_u16_odd_noop();
    test_deblock_skip_and_lossless();
    test_i444_deblock_superblock_cadence();
    test_cdef();
    test_cdef_u16();
    test_cdef_interior();
    test_cdef_vector_rows();
    test_cdef_u16_odd_geometry();
    test_cdef_rounding_and_parameters();
    test_cdef_frame();
    test_gdf_frame();
    test_gdf_frame_u16();
    test_gdf_8bit_matches_scalar_wide();
    test_gdf_u16_tile_stripe_corner();
    test_gdf_stripe_boundary_sources();
    test_gdf_control_row_offset();
    test_band_only_and_control();
    test_ccso_u16();
    test_ccso_multi_unit_chroma();
    test_edge_classes();
    test_ccso_validation();
    test_fail_closed();
    test_wienerns_parameters();
    test_wienerns_frame_predictor();
    test_wienerns_class_map();
    test_restoration_tx_skip_requirement();
    test_restoration_format_and_switchable_dispatch();
    test_wienerns_i444_stripe_and_frame_edges();
    test_wienerns_i420_cache_edges();
    if (failures != 0) {
        fprintf(stderr, "%d filter checks failed\n", failures);
        return 1;
    }
    puts("filter unit: pass");
    return 0;
}
