/*
 * Copyright (c) 2026 SVT-AV1-Tritium contributors.
 *
 * This source code is subject to the terms of the BSD 2 Clause License and
 * the Alliance for Open Media Patent License 1.0.
 */

#include "archive_source.h"

#include <string.h>

#include "object.h"

static bool archive_snapshot_layout_matches(const EbPictureBufferDesc* src,
                                            const EbPictureBufferDesc* dst) {
    if (!dst || dst->max_width != src->width || dst->max_height != src->height ||
        dst->bit_depth != src->bit_depth || dst->color_format != src->color_format ||
        dst->buffer_enable_mask != src->buffer_enable_mask) {
        return false;
    }

    for (uint32_t plane = 0; plane < MAX_PLANES; ++plane) {
        if ((dst->buffer[plane] != NULL) != (src->buffer[plane] != NULL) ||
            (dst->buffer_bit_inc[plane] != NULL) != (src->buffer_bit_inc[plane] != NULL)) {
            return false;
        }
    }
    return true;
}

EbErrorType svt_av1_archive_source_snapshot(const EbPictureBufferDesc* src,
                                            EbPictureBufferDesc** snapshot) {
    if (!src || !snapshot || src->width == 0 || src->height == 0) {
        return EB_ErrorBadParameter;
    }

    if (!archive_snapshot_layout_matches(src, *snapshot)) {
        EB_DELETE(*snapshot);

        EbPictureBufferDescInitData init_data = {0};
        init_data.max_width          = src->width;
        init_data.max_height         = src->height;
        init_data.bit_depth          = src->bit_depth;
        init_data.color_format       = src->color_format;
        init_data.buffer_enable_mask = src->buffer_enable_mask;
        init_data.border             = 0;
        init_data.split_mode         = src->buffer_bit_inc[0] != NULL;

        EB_NEW(*snapshot, svt_picture_buffer_desc_ctor, (EbPtr)&init_data);
    }

    EbPictureBufferDesc* dst = *snapshot;
    const uint32_t ss_x = src->color_format == EB_YUV444 ? 0 : 1;
    const uint32_t ss_y = src->color_format >= EB_YUV422 ? 0 : 1;
    const size_t bytes_per_sample =
        (src->bit_depth == EB_EIGHT_BIT || src->buffer_bit_inc[0] != NULL) ? 1 : 2;

    for (uint32_t plane = 0; plane < MAX_PLANES; ++plane) {
        if (!src->buffer[plane]) {
            continue;
        }
        if (!dst->buffer[plane]) {
            return EB_ErrorBadParameter;
        }

        const uint32_t plane_ss_x = plane ? ss_x : 0;
        const uint32_t plane_ss_y = plane ? ss_y : 0;
        /* Chroma planes use ceil-divided dimensions for odd source sizes. */
        const uint32_t width = (src->width + ((1u << plane_ss_x) - 1u)) >> plane_ss_x;
        const uint32_t height = (src->height + ((1u << plane_ss_y) - 1u)) >> plane_ss_y;
        const size_t row_bytes = (size_t)width * bytes_per_sample;
        for (uint32_t y = 0; y < height; ++y) {
            memcpy(dst->buffer[plane] + (size_t)y * dst->stride[plane] * bytes_per_sample,
                   src->buffer[plane] + (size_t)y * src->stride[plane] * bytes_per_sample,
                   row_bytes);
        }

        if (src->buffer_bit_inc[plane]) {
            if (!dst->buffer_bit_inc[plane]) {
                return EB_ErrorBadParameter;
            }
            const size_t bit_inc_row_bytes = (width + 3u) / 4u;
            const uint32_t src_bit_inc_stride = src->stride_bit_inc[plane] >> 2;
            const uint32_t dst_bit_inc_stride = dst->stride_bit_inc[plane] >> 2;
            for (uint32_t y = 0; y < height; ++y) {
                memcpy(dst->buffer_bit_inc[plane] + (size_t)y * dst_bit_inc_stride,
                       src->buffer_bit_inc[plane] + (size_t)y * src_bit_inc_stride,
                       bit_inc_row_bytes);
            }
        }
    }

    return EB_ErrorNone;
}
