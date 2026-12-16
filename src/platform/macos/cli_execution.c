#include "platform/macos/cli_execution.h"

#include <dispatch/dispatch.h>

#define AV2H_MACOS_MAX_WORKERS 8U
#define AV2H_MACOS_FILTER_MIN_PIXELS 375000U
#define AV2H_MACOS_TILE_MIN_PIXELS 65536U
#define AV2H_MACOS_SIX_WORKER_MIN_PIXELS 600000U
#define AV2H_MACOS_EIGHT_WORKER_MIN_PIXELS 1000000U

typedef struct {
    Av2hParallelBody body;
    void *argument;
    size_t count;
    size_t chunk_size;
    size_t chunks;
    size_t lanes;
    int results[AV2H_MACOS_MAX_WORKERS];
} Av2hMacosDispatch;

static void run_lane(void *context, size_t lane) {
    Av2hMacosDispatch *work = context;
    size_t chunk = lane;
    int first_error = 0;
    for (;;) {
        size_t begin = chunk * work->chunk_size;
        size_t remaining = work->count - begin;
        size_t length = remaining < work->chunk_size ? remaining : work->chunk_size;
        int status = work->body(begin, begin + length, (unsigned int)lane, work->argument);
        if (first_error == 0)
            first_error = status;
        if (work->chunks - chunk <= work->lanes)
            break;
        chunk += work->lanes;
    }
    work->results[lane] = first_error;
}

static int dispatch_ranges(size_t width, size_t count, size_t min_chunk, Av2hParallelBody body,
                           void *argument) {
    if (count == 0U)
        return 0;
    if (min_chunk == 0U || count <= min_chunk)
        return body(0U, count, 0U, argument);
    size_t chunks = count / min_chunk + (count % min_chunk != 0U);
    size_t lanes = chunks < width ? chunks : width;
    Av2hMacosDispatch work = {body, argument, count, min_chunk, chunks, lanes, {0}};
    /* NULL is DISPATCH_APPLY_AUTO without the SDK's nullability extension. */
    dispatch_apply_f(lanes, NULL, &work, run_lane);
    for (size_t lane = 0U; lane < lanes; ++lane) {
        if (work.results[lane] != 0)
            return work.results[lane];
    }
    return 0;
}

static int dispatch_workers(void *context, size_t count, size_t min_chunk, Av2hParallelBody body,
                            void *argument) {
    const Av2hExecution *execution = context;
    return dispatch_ranges(execution->width, count, min_chunk, body, argument);
}

const Av2hExecution *av2h_cli_macos_execution(const Av2hFrameState *frame) {
    static Av2hExecution two = {&two, dispatch_workers, 2U};
    static Av2hExecution four = {&four, dispatch_workers, 4U};
    static Av2hExecution six = {&six, dispatch_workers, 6U};
    static Av2hExecution eight = {&eight, dispatch_workers, 8U};
    size_t pixels = (size_t)frame->width * frame->height;
    unsigned int tiles = (unsigned int)frame->tile_column_count * frame->tile_row_count;
    const Av2hExecution *filter_workers = &four;
    if (pixels >= AV2H_MACOS_EIGHT_WORKER_MIN_PIXELS)
        filter_workers = &eight;
    else if (pixels >= AV2H_MACOS_SIX_WORKER_MIN_PIXELS)
        filter_workers = &six;
    if (pixels >= AV2H_MACOS_FILTER_MIN_PIXELS && frame->height > 64U) {
        if (frame->gdf_mode != 0U)
            return filter_workers;
        for (unsigned int plane = 0U; plane < av2h_frame_plane_count(frame); ++plane) {
            if (frame->restoration_type[plane] != AV2H_RESTORE_NONE)
                return filter_workers;
        }
    }
    if (pixels >= AV2H_MACOS_TILE_MIN_PIXELS && tiles > 1U)
        return tiles >= 4U ? &four : &two;
    return NULL;
}
