#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "encoder/ac8x8.h"

static int write_file(const char *path, const void *data, size_t size) {
    FILE *file = fopen(path, "wb");
    int ok = file != NULL && fwrite(data, 1U, size, file) == size;
    if (file != NULL && fclose(file) != 0) ok = 0;
    return ok;
}

int main(int argc, char **argv) {
    FILE *file;
    long input_size;
    unsigned long width;
    unsigned long height;
    unsigned long qindex;
    uint8_t *input = NULL;
    uint8_t *workspace = NULL;
    uint8_t *stream = NULL;
    uint8_t *reconstruction = NULL;
    EncAc8x8YuvWorkspaceLayout layout;
    EncAc8x8YuvResult result;
    EncM3Image8 image = {0};
    EncM3MutableImage8 output = {0};
    size_t plane;
    size_t size = 0U;
    int status = 1;

    if (argc < 7 || argc > 9) return 2;
    width = strtoul(argv[2], NULL, 10);
    height = strtoul(argv[3], NULL, 10);
    qindex = strtoul(argv[4], NULL, 10);
    int partition = argc == 8 && strcmp(argv[7], "partition-rd") == 0;
    int dc = argc == 9 && strcmp(argv[8], "off") == 0;
    int intra = argc == 9 && strcmp(argv[8], "intra") == 0;
    if (argc == 9 && !dc && !intra && strcmp(argv[8], "rd") != 0) return 2;
    if (argc == 7 || partition || strcmp(argv[7], "i400") == 0) image.format = ENC_M3_PIXEL_I400;
    else if (strcmp(argv[7], "i420") == 0) image.format = ENC_M3_PIXEL_I420;
    else if (strcmp(argv[7], "i444") == 0) image.format = ENC_M3_PIXEL_I444;
    else return 2;
    output.format = image.format;
    output.width = image.width = width;
    output.height = image.height = height;
    if (enc_ac8x8_query_yuv8_workspace(
            image.format, width, height, &layout) != ENC_OK) return 2;
    for (plane = 0U; plane < 3U; ++plane) size += layout.plane_size[plane];
    file = fopen(argv[1], "rb");
    if (file == NULL || fseek(file, 0L, SEEK_END) != 0) goto cleanup;
    input_size = ftell(file);
    if (input_size < 0 || fseek(file, 0L, SEEK_SET) != 0 ||
        (size_t)input_size != size) {
        goto cleanup;
    }
    input = malloc((size_t)input_size);
    if (input == NULL ||
        fread(input, 1U, (size_t)input_size, file) != (size_t)input_size) {
        goto cleanup;
    }
    workspace = malloc(layout.size);
    stream = malloc(layout.stream_capacity);
    reconstruction = malloc(size);
    if (workspace == NULL || stream == NULL || reconstruction == NULL) goto cleanup;
    size = 0U;
    for (plane = 0U; plane < 3U && layout.plane_size[plane]; ++plane) {
        image.planes[plane] = (EncM3Plane8){
            input + size, layout.plane_width[plane], layout.plane_size[plane]};
        output.planes[plane] = (EncM3MutablePlane8){
            reconstruction + size, layout.plane_width[plane], layout.plane_size[plane]};
        size += layout.plane_size[plane];
    }
    if (dc || intra) {
        EncM3IntraSearch mode = dc ? ENC_M3_INTRA_SEARCH_OFF : ENC_M3_INTRA_SEARCH_INTRA;
        if (image.format == ENC_M3_PIXEL_I400) {
            EncM3Result mono;
            if (enc_m3_intra_i400_q_workspace(
                    input, width, height, width, (unsigned int)qindex, mode,
                    workspace, layout.size, stream, layout.stream_capacity,
                    reconstruction, size, &mono) != ENC_OK) goto cleanup;
            result.stream_size = mono.stream_size;
        } else {
            EncM3ChromaResult color;
            if (enc_m3_intra_yuv8_q_workspace(
                    &image, (unsigned int)qindex, mode, workspace, layout.size,
                    stream, layout.stream_capacity, &output, &color) != ENC_OK) goto cleanup;
            result.stream_size = color.stream_size;
        }
        result.ac_blocks = 0;
    } else if (enc_ac8x8_yuv8_q_workspace(
            &image, (unsigned int)qindex, argc == 7
                ? ENC_AC8X8_COEFFICIENT_SEARCH_BOUNDED
                : partition ? ENC_AC8X8_COEFFICIENT_SEARCH_PARTITION_RD
                            : ENC_AC8X8_COEFFICIENT_SEARCH_RD,
            workspace, layout.size, stream, layout.stream_capacity, &output, &result) != ENC_OK)
        goto cleanup;
    if (!write_file(argv[5], stream, result.stream_size) ||
        !write_file(argv[6], reconstruction, size)) {
        goto cleanup;
    }
    if (argc == 8) printf("%zu %llu %zu %llu\n",
        result.stream_size, (unsigned long long)result.squared_error[0U],
        result.candidate_stream_size, (unsigned long long)result.candidate_squared_error[0U]);
    if (argc == 9) printf("%zu\n", result.ac_blocks);
    status = 0;

cleanup:
    if (file != NULL) fclose(file);
    free(reconstruction);
    free(stream);
    free(workspace);
    free(input);
    return status;
}
