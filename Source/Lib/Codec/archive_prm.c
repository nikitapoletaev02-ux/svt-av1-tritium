/*
 * Copyright (c) 2026 SVT-AV1-Tritium contributors.
 *
 * This source code is subject to the terms of the BSD 2 Clause License and
 * the Alliance for Open Media Patent License 1.0.
 */

#include "archive_prm.h"

#include <limits.h>
#include <string.h>

#include "object.h"
#include "pic_operators.h"

typedef struct ArchivePrmHistory {
    uint32_t width;
    uint32_t height;
    uint32_t sample_width;
    uint32_t sample_height;
    uint8_t  bit_depth;
    uint8_t  color_range;
    bool     valid;
    uint64_t picture_number;
    uint16_t* samples;
} ArchivePrmHistory;

/* Search +/- two half-resolution samples (four source pixels) per axis. */
#define ARCHIVE_PRM_TEMPORAL_SEARCH_RADIUS 2

typedef struct ArchivePrmFrameView {
    const uint8_t*  y8;
    const uint8_t*  u8;
    const uint8_t*  v8;
    const uint16_t* y16;
    const uint16_t* u16;
    const uint16_t* v16;
    uint32_t        y_stride;
    uint32_t        u_stride;
    uint32_t        v_stride;
    uint32_t        visible_width;
    uint32_t        visible_height;
    uint32_t        chroma_visible_width;
    uint32_t        chroma_visible_height;
    uint8_t         bit_depth;
    uint8_t         color_range;
    uint32_t        luma_black_code;
    uint32_t        luma_code_range;
    uint32_t        chroma_code_range;
    uint32_t        chroma_center_code;
    uint32_t        chroma_excursion_range;
} ArchivePrmFrameView;

static uint16_t archive_prm_load(const uint8_t* p8, const uint16_t* p16,
                                 uint32_t stride, uint32_t x, uint32_t y) {
    return p16 ? p16[(size_t)y * stride + x] : p8[(size_t)y * stride + x];
}

static uint8_t archive_prm_clamp_risk(uint64_t value) {
    return (uint8_t)(value > 255 ? 255 : value);
}

static uint32_t archive_prm_abs_diff(uint16_t a, uint16_t b) {
    return a > b ? (uint32_t)(a - b) : (uint32_t)(b - a);
}

static uint32_t archive_prm_variance(const uint64_t sum, const uint64_t sum_sq, uint32_t count) {
    if (!count) {
        return 0;
    }
    const uint64_t mean = sum / count;
    const uint64_t mean_sq = sum_sq / count;
    const uint64_t variance = mean_sq > mean * mean ? mean_sq - mean * mean : 0;
    return variance > UINT32_MAX ? UINT32_MAX : (uint32_t)variance;
}

static uint32_t archive_prm_normalize_level(uint32_t value, uint32_t black_code, uint32_t code_range) {
    if (value <= black_code) {
        return 0;
    }
    if (value >= black_code + code_range) {
        return 255;
    }
    return (uint32_t)(((uint64_t)(value - black_code) * 255 + code_range / 2) / code_range);
}

static uint32_t archive_prm_normalize_activity(uint64_t activity, uint32_t code_range) {
    if (!code_range) {
        return 0;
    }
    const uint64_t normalized = (activity * 255 + code_range / 2) / code_range;
    return normalized > UINT32_MAX ? UINT32_MAX : (uint32_t)normalized;
}

static uint32_t archive_prm_normalize_variance(uint32_t variance, uint32_t code_range) {
    if (!code_range) {
        return 0;
    }
    const uint64_t denominator = (uint64_t)code_range * code_range;
    const uint64_t normalized = ((uint64_t)variance * 65025 + denominator / 2) / denominator;
    return normalized > UINT32_MAX ? UINT32_MAX : (uint32_t)normalized;
}


static void archive_prm_analyze_luma_cell(const ArchivePrmFrameView* view,
                                          uint32_t x0, uint32_t y0,
                                          uint32_t x1, uint32_t y1,
                                          SvtAv1ArchivePrmCell* cell) {
    uint64_t sum = 0, sum_sq = 0, gradient_sum = 0, laplacian_sum = 0;
    uint64_t shadow_gradient_sum = 0;
    uint32_t sample_count = 0, gradient_count = 0, laplacian_count = 0, shadow_gradient_count = 0;
    uint32_t luma_histogram[256] = {0};

    for (uint32_t y = y0; y < y1; ++y) {
        for (uint32_t x = x0; x < x1; ++x) {
            const uint16_t value = archive_prm_load(view->y8, view->y16, view->y_stride, x, y);
            sum += value;
            sum_sq += (uint64_t)value * value;
            ++sample_count;
            const uint32_t normalized_value =
                archive_prm_normalize_level(value, view->luma_black_code, view->luma_code_range);
            ++luma_histogram[normalized_value];

            /* Include the neighbor across a 16x16 PRM cell boundary. */
            if (x + 1 < view->visible_width) {
                const uint16_t right = archive_prm_load(view->y8, view->y16, view->y_stride, x + 1, y);
                const uint32_t gradient = archive_prm_abs_diff(value, right);
                gradient_sum += gradient;
                ++gradient_count;
                const uint32_t normalized_right =
                    archive_prm_normalize_level(right, view->luma_black_code, view->luma_code_range);
                if (normalized_value < 96 || normalized_right < 96) {
                    shadow_gradient_sum += gradient;
                    ++shadow_gradient_count;
                }
            }
            /* Include the neighbor across a 16x16 PRM cell boundary. */
            if (y + 1 < view->visible_height) {
                const uint16_t down = archive_prm_load(view->y8, view->y16, view->y_stride, x, y + 1);
                const uint32_t gradient = archive_prm_abs_diff(value, down);
                gradient_sum += gradient;
                ++gradient_count;
                const uint32_t normalized_down =
                    archive_prm_normalize_level(down, view->luma_black_code, view->luma_code_range);
                if (normalized_value < 96 || normalized_down < 96) {
                    shadow_gradient_sum += gradient;
                    ++shadow_gradient_count;
                }
            }

            /* Use a one-pixel halo so edge responses survive PRM cell boundaries. */
            if (x > 0 && x + 1 < view->visible_width &&
                y > 0 && y + 1 < view->visible_height) {
                const uint16_t left  = archive_prm_load(view->y8, view->y16, view->y_stride, x - 1, y);
                const uint16_t right = archive_prm_load(view->y8, view->y16, view->y_stride, x + 1, y);
                const uint16_t up    = archive_prm_load(view->y8, view->y16, view->y_stride, x, y - 1);
                const uint16_t down  = archive_prm_load(view->y8, view->y16, view->y_stride, x, y + 1);
                const int32_t laplacian = (int32_t)(4u * value) - left - right - up - down;
                laplacian_sum += (uint32_t)(laplacian < 0 ? -laplacian : laplacian);
                ++laplacian_count;
            }
        }
    }

    if (!sample_count) {
        return;
    }

    const uint32_t mean = (uint32_t)(sum / sample_count);
    const uint32_t variance = archive_prm_variance(sum, sum_sq, sample_count);
    const uint32_t mean_gradient = gradient_count ? (uint32_t)(gradient_sum / gradient_count) : 0;
    const uint32_t mean_laplacian = laplacian_count ? (uint32_t)(laplacian_sum / laplacian_count) : 0;
    const uint32_t mean8 =
        archive_prm_normalize_level(mean, view->luma_black_code, view->luma_code_range);
    const uint32_t variance8 = archive_prm_normalize_variance(variance, view->luma_code_range);
    const uint32_t gradient8 = archive_prm_normalize_activity(mean_gradient, view->luma_code_range);
    const uint32_t laplacian8 = archive_prm_normalize_activity(mean_laplacian, view->luma_code_range);

    cell->mean_luma = mean > UINT16_MAX ? UINT16_MAX : (uint16_t)mean;
    cell->normalized_mean_luma = (uint8_t)mean8;
    cell->luma_variance = variance;
    cell->mean_abs_gradient = mean_gradient > UINT16_MAX ? UINT16_MAX : (uint16_t)mean_gradient;
    cell->mean_abs_laplacian = mean_laplacian > UINT16_MAX ? UINT16_MAX : (uint16_t)mean_laplacian;

    cell->edge_risk = archive_prm_clamp_risk((uint64_t)gradient8 * 8);
    cell->texture_risk = archive_prm_clamp_risk((uint64_t)laplacian8 * 12 + variance8 / 128);

    const uint32_t p10_rank = (sample_count * 10u + 99u) / 100u;
    uint32_t dark_pixel_count = 0;
    for (uint32_t value = 0; value < 96; ++value) {
        dark_pixel_count += luma_histogram[value];
    }
    uint32_t cumulative = 0, p10_luma = 0;
    for (uint32_t value = 0; value < 256; ++value) {
        cumulative += luma_histogram[value];
        if (cumulative >= p10_rank) {
            p10_luma = value;
            break;
        }
    }
    const uint32_t dark_pixel_fraction = dark_pixel_count * 255 / sample_count;
    const uint32_t shadow_gradient = shadow_gradient_count
        ? archive_prm_normalize_activity(shadow_gradient_sum / shadow_gradient_count,
                                         view->luma_code_range)
        : 0;
    const uint32_t shadow_gradient_risk = archive_prm_clamp_risk((uint64_t)shadow_gradient * 16);
    const uint32_t p10_darkness = p10_luma < 96 ? (96 - p10_luma) * 255 / 96 : 0;

    cell->p10_luma = (uint8_t)p10_luma;
    cell->dark_pixel_fraction = (uint8_t)dark_pixel_fraction;
    cell->shadow_gradient = (uint8_t)shadow_gradient_risk;
    cell->shadow_risk = (uint8_t)(((uint64_t)p10_darkness * dark_pixel_fraction *
                                   shadow_gradient_risk + 32512u) / 65025u);
    cell->confidence =
        (uint8_t)(sample_count * 255 / (SVT_AV1_ARCHIVE_PRM_CELL_SIZE * SVT_AV1_ARCHIVE_PRM_CELL_SIZE));
    cell->valid_features |= SVT_AV1_ARCHIVE_PRM_LUMA_VALID |
        SVT_AV1_ARCHIVE_PRM_EDGE_VALID | SVT_AV1_ARCHIVE_PRM_TEXTURE_VALID |
        SVT_AV1_ARCHIVE_PRM_SHADOW_VALID;
}

static void archive_prm_analyze_chroma_cell(const ArchivePrmFrameView* view,
                                            uint32_t ss_x, uint32_t ss_y,
                                            uint32_t x0, uint32_t y0,
                                            uint32_t x1, uint32_t y1,
                                            SvtAv1ArchivePrmCell* cell) {
    if (!view->u8 && !view->u16) {
        return;
    }
    if (!view->v8 && !view->v16) {
        return;
    }

    const uint32_t cx0 = x0 >> ss_x;
    const uint32_t cy0 = y0 >> ss_y;
    const uint32_t cx1 = (x1 + ((1u << ss_x) - 1)) >> ss_x;
    const uint32_t cy1 = (y1 + ((1u << ss_y) - 1)) >> ss_y;
    uint64_t sum_u = 0, sum_sq_u = 0, sum_v = 0, sum_sq_v = 0;
    uint64_t gradient_sum = 0, excursion_sum = 0;
    uint32_t count = 0, gradient_count = 0, excursion_count = 0;

    for (uint32_t y = cy0; y < cy1; ++y) {
        for (uint32_t x = cx0; x < cx1; ++x) {
            const uint16_t u = archive_prm_load(view->u8, view->u16, view->u_stride, x, y);
            const uint16_t v = archive_prm_load(view->v8, view->v16, view->v_stride, x, y);
            sum_u += u;
            sum_sq_u += (uint64_t)u * u;
            sum_v += v;
            sum_sq_v += (uint64_t)v * v;
            excursion_sum += archive_prm_abs_diff(u, (uint16_t)view->chroma_center_code);
            excursion_sum += archive_prm_abs_diff(v, (uint16_t)view->chroma_center_code);
            excursion_count += 2;
            ++count;

            /* Chroma gradients also cross PRM cell boundaries through a one-sample halo. */
            if (x + 1 < view->chroma_visible_width) {
                const uint16_t u_right =
                    archive_prm_load(view->u8, view->u16, view->u_stride, x + 1, y);
                const uint16_t v_right =
                    archive_prm_load(view->v8, view->v16, view->v_stride, x + 1, y);
                gradient_sum += archive_prm_abs_diff(u, u_right);
                gradient_sum += archive_prm_abs_diff(v, v_right);
                gradient_count += 2;
            }
            if (y + 1 < view->chroma_visible_height) {
                const uint16_t u_down =
                    archive_prm_load(view->u8, view->u16, view->u_stride, x, y + 1);
                const uint16_t v_down =
                    archive_prm_load(view->v8, view->v16, view->v_stride, x, y + 1);
                gradient_sum += archive_prm_abs_diff(u, u_down);
                gradient_sum += archive_prm_abs_diff(v, v_down);
                gradient_count += 2;
            }
        }
    }

    if (!count || !excursion_count) {
        return;
    }

    const uint32_t variance_u = archive_prm_variance(sum_u, sum_sq_u, count);
    const uint32_t variance_v = archive_prm_variance(sum_v, sum_sq_v, count);
    const uint64_t chroma_variance = ((uint64_t)variance_u + variance_v) / 2;
    cell->chroma_variance = chroma_variance > UINT32_MAX ? UINT32_MAX : (uint32_t)chroma_variance;

    const uint32_t mean_gradient = gradient_count ? (uint32_t)(gradient_sum / gradient_count) : 0;
    const uint32_t mean_excursion = (uint32_t)(excursion_sum / excursion_count);
    cell->mean_abs_chroma_gradient =
        mean_gradient > UINT16_MAX ? UINT16_MAX : (uint16_t)mean_gradient;
    cell->mean_abs_chroma_deviation =
        mean_excursion > UINT16_MAX ? UINT16_MAX : (uint16_t)mean_excursion;

    const uint32_t chroma_variance8 =
        archive_prm_normalize_variance(cell->chroma_variance, view->chroma_code_range);
    const uint32_t chroma_gradient8 =
        archive_prm_normalize_activity(mean_gradient, view->chroma_code_range);
    const uint32_t chroma_excursion8 =
        archive_prm_normalize_activity(mean_excursion, view->chroma_excursion_range);
    const uint32_t variance_risk = chroma_variance8 / 32;
    const uint32_t edge_risk = chroma_gradient8 * 8;
    const uint32_t saturation_risk = chroma_excursion8;
    const uint32_t chroma_risk = MAX(variance_risk, MAX(edge_risk, saturation_risk));
    cell->chroma_risk = archive_prm_clamp_risk(chroma_risk);
    cell->valid_features |= SVT_AV1_ARCHIVE_PRM_CHROMA_VALID;
}

static EbErrorType archive_prm_prepare_view(const EbPictureBufferDesc* src,
                                            const SvtAv1ArchivePrmMetadata* metadata,
                                            ArchivePrmFrameView* view,
                                            uint16_t** scratch_ptr) {
    if (!metadata || (metadata->color_range != EB_CR_STUDIO_RANGE &&
                      metadata->color_range != EB_CR_FULL_RANGE)) {
        return EB_ErrorBadParameter;
    }
    memset(view, 0, sizeof(*view));
    *scratch_ptr = NULL;

    view->y_stride = src->y_stride;
    view->u_stride = src->u_stride;
    view->v_stride = src->v_stride;
    view->visible_width = src->width;
    view->visible_height = src->height;
    view->bit_depth = (uint8_t)src->bit_depth;
    view->color_range = (uint8_t)metadata->color_range;

    const uint32_t scale = src->bit_depth > 8 ? (1u << (src->bit_depth - 8)) : 1u;
    const uint32_t ss_x = src->color_format == EB_YUV444 ? 0 : 1;
    const uint32_t ss_y = src->color_format == EB_YUV444 || src->color_format == EB_YUV422 ? 0 : 1;
    view->chroma_visible_width = (src->width + ss_x) >> ss_x;
    view->chroma_visible_height = (src->height + ss_y) >> ss_y;
    if (metadata->color_range == EB_CR_FULL_RANGE) {
        const uint32_t full_code_range = (1u << src->bit_depth) - 1u;
        view->luma_black_code = 0;
        view->luma_code_range = full_code_range;
        view->chroma_code_range = full_code_range;
        view->chroma_center_code = (full_code_range + 1u) / 2u;
        view->chroma_excursion_range = (full_code_range + 1u) / 2u;
    } else {
        view->luma_black_code = 16u * scale;
        view->luma_code_range = 219u * scale;
        view->chroma_code_range = 224u * scale;
        view->chroma_center_code = 128u * scale;
        view->chroma_excursion_range = 112u * scale;
    }

    if (src->bit_depth == EB_EIGHT_BIT) {
        view->y8 = src->y_buffer;
        view->u8 = src->u_buffer;
        view->v8 = src->v_buffer;
        return EB_ErrorNone;
    }

    if (src->buffer_bit_inc[0]) {
        if (src->bit_depth != EB_TEN_BIT) {
            return EB_ErrorBadParameter;
        }
        for (uint32_t plane = 0; plane < MAX_PLANES; ++plane) {
            if (src->buffer[plane] && !src->buffer_bit_inc[plane]) {
                return EB_ErrorBadParameter;
            }
        }
        const uint32_t ss_x = src->color_format == EB_YUV444 ? 0 : 1;
        const uint32_t ss_y = src->color_format == EB_YUV444 || src->color_format == EB_YUV422 ? 0 : 1;
        const size_t padded_height = (size_t)src->height + 2u * src->border;
        const size_t chroma_height = (padded_height + ss_y) >> ss_y;
        if ((src->y_stride && padded_height > SIZE_MAX / src->y_stride) ||
            (src->u_buffer && src->u_stride && chroma_height > SIZE_MAX / src->u_stride) ||
            (src->v_buffer && src->v_stride && chroma_height > SIZE_MAX / src->v_stride)) {
            return EB_ErrorInsufficientResources;
        }
        const size_t y_count = (size_t)src->y_stride * padded_height;
        const size_t u_count = src->u_buffer ? (size_t)src->u_stride * chroma_height : 0;
        const size_t v_count = src->v_buffer ? (size_t)src->v_stride * chroma_height : 0;
        if (y_count > SIZE_MAX - u_count || y_count + u_count > SIZE_MAX - v_count) {
            return EB_ErrorInsufficientResources;
        }

        const size_t total = y_count + u_count + v_count;
        if (total > SIZE_MAX / sizeof(uint16_t)) {
            return EB_ErrorInsufficientResources;
        }
        EB_MALLOC_ARRAY(*scratch_ptr, total);
        uint16_t* const y_base = *scratch_ptr;
        uint16_t* const u_base = src->u_buffer ? y_base + y_count : NULL;
        uint16_t* const v_base = src->v_buffer ? y_base + y_count + u_count : NULL;
        uint16_t* packed[3] = {y_base, u_base, v_base};
        svt_aom_pack_highbd_pic(src, packed, ss_x, ss_y);

        view->y16 = y_base + src->border + (size_t)src->y_stride * src->border;
        view->u16 = u_base ? u_base + (src->border >> ss_x) +
            (size_t)src->u_stride * (src->border >> ss_y) : NULL;
        view->v16 = v_base ? v_base + (src->border >> ss_x) +
            (size_t)src->v_stride * (src->border >> ss_y) : NULL;
    } else {
        view->y16 = (const uint16_t*)src->y_buffer;
        view->u16 = (const uint16_t*)src->u_buffer;
        view->v16 = (const uint16_t*)src->v_buffer;
    }

    return EB_ErrorNone;
}

static uint8_t archive_prm_percentile(const uint32_t histogram[256], uint32_t count,
                                         uint32_t numerator, uint32_t denominator) {
    if (!count) {
        return 0;
    }

    uint64_t rank = ((uint64_t)count * numerator + denominator - 1) / denominator;
    if (rank == 0) {
        rank = 1;
    }

    uint64_t cumulative = 0;
    for (uint32_t value = 0; value < 256; ++value) {
        cumulative += histogram[value];
        if (cumulative >= rank) {
            return (uint8_t)value;
        }
    }
    return 255;
}

void svt_av1_archive_prm_summarize(const SvtAv1ArchivePrmMap* risk_map,
                                  SvtAv1ArchivePrmSummary* summary) {
    if (!summary) {
        return;
    }
    memset(summary, 0, sizeof(*summary));
    if (!risk_map || !risk_map->cells || !risk_map->cell_count) {
        return;
    }

    uint32_t histogram[SVT_AV1_ARCHIVE_PRM_AXIS_COUNT][256] = {{0}};
    uint64_t sum[SVT_AV1_ARCHIVE_PRM_AXIS_COUNT] = {0};
    uint32_t count[SVT_AV1_ARCHIVE_PRM_AXIS_COUNT] = {0};

    for (uint32_t cell_index = 0; cell_index < risk_map->cell_count; ++cell_index) {
        const SvtAv1ArchivePrmCell* cell = &risk_map->cells[cell_index];
        const uint8_t risks[SVT_AV1_ARCHIVE_PRM_AXIS_COUNT] = {
            cell->shadow_risk, cell->texture_risk, cell->edge_risk,
            cell->chroma_risk, cell->temporal_risk
        };
        const uint8_t flags[SVT_AV1_ARCHIVE_PRM_AXIS_COUNT] = {
            SVT_AV1_ARCHIVE_PRM_SHADOW_VALID, SVT_AV1_ARCHIVE_PRM_TEXTURE_VALID,
            SVT_AV1_ARCHIVE_PRM_EDGE_VALID, SVT_AV1_ARCHIVE_PRM_CHROMA_VALID,
            SVT_AV1_ARCHIVE_PRM_TEMPORAL_VALID
        };

        for (uint32_t axis = 0; axis < SVT_AV1_ARCHIVE_PRM_AXIS_COUNT; ++axis) {
            if (!(cell->valid_features & flags[axis])) {
                continue;
            }
            ++histogram[axis][risks[axis]];
            ++count[axis];
            sum[axis] += risks[axis];
        }
    }

    for (uint32_t axis = 0; axis < SVT_AV1_ARCHIVE_PRM_AXIS_COUNT; ++axis) {
        SvtAv1ArchivePrmAxisSummary* axis_summary = &summary->axis[axis];
        if (!count[axis]) {
            continue;
        }

        summary->valid_axes |= (uint8_t)(1u << axis);
        axis_summary->valid_cell_count = count[axis];
        axis_summary->mean_risk = (uint8_t)(sum[axis] / count[axis]);
        axis_summary->p95 = archive_prm_percentile(histogram[axis], count[axis], 95, 100);
        axis_summary->p99 = archive_prm_percentile(histogram[axis], count[axis], 99, 100);
        axis_summary->p999 = archive_prm_percentile(histogram[axis], count[axis], 999, 1000);
        axis_summary->max_risk = archive_prm_percentile(histogram[axis], count[axis], 100, 100);
        axis_summary->max_value_count = histogram[axis][axis_summary->max_risk];

        uint64_t above_p99 = 0;
        for (uint32_t value = (uint32_t)axis_summary->p99 + 1; value < 256; ++value) {
            above_p99 += histogram[axis][value];
        }
        axis_summary->tail_count_above_p99 = above_p99 > UINT32_MAX ? UINT32_MAX : (uint32_t)above_p99;
    }
}

void svt_av1_archive_prm_deinit(SvtAv1ArchivePrmMap* risk_map) {
    if (!risk_map) {
        return;
    }
    EB_FREE_ARRAY(risk_map->cells);
    memset(risk_map, 0, sizeof(*risk_map));
}

EbErrorType svt_av1_archive_prm_prepare_temporal_samples(
    const EbPictureBufferDesc* source, const SvtAv1ArchivePrmMetadata* metadata,
    SvtAv1ArchivePrmTemporalSamples* samples) {
    if (!source || !samples || !source->y_buffer || source->width == 0 || source->height == 0 ||
        source->bit_depth < EB_EIGHT_BIT || source->bit_depth > EB_SIXTEEN_BIT || !metadata ||
        (metadata->color_range != EB_CR_STUDIO_RANGE && metadata->color_range != EB_CR_FULL_RANGE)) {
        return EB_ErrorBadParameter;
    }

    const uint32_t sample_width = (source->width + 1u) >> 1;
    const uint32_t sample_height = (source->height + 1u) >> 1;
    if (sample_width && sample_height > SIZE_MAX / sample_width) {
        return EB_ErrorInsufficientResources;
    }
    const size_t sample_count = (size_t)sample_width * sample_height;
    if (sample_count > SIZE_MAX / sizeof(uint16_t)) {
        return EB_ErrorInsufficientResources;
    }

    ArchivePrmFrameView view;
    uint16_t* scratch = NULL;
    const EbErrorType view_err = archive_prm_prepare_view(source, metadata, &view, &scratch);
    if (view_err != EB_ErrorNone) {
        return view_err;
    }

    const bool same_layout = samples->samples && samples->source_width == source->width &&
        samples->source_height == source->height && samples->sample_width == sample_width &&
        samples->sample_height == sample_height;
    if (!same_layout) {
        uint16_t* new_samples = NULL;
        EB_MALLOC_ARRAY_NO_CHECK(new_samples, sample_count);
        if (!new_samples) {
            if (scratch) {
                EB_FREE_ARRAY(scratch);
            }
            return EB_ErrorInsufficientResources;
        }
        EB_FREE_ARRAY(samples->samples);
        samples->samples = new_samples;
    }

    for (uint32_t y = 0; y < sample_height; ++y) {
        for (uint32_t x = 0; x < sample_width; ++x) {
            samples->samples[(size_t)y * sample_width + x] =
                archive_prm_load(view.y8, view.y16, view.y_stride, x * 2u, y * 2u);
        }
    }

    samples->source_width = source->width;
    samples->source_height = source->height;
    samples->sample_width = sample_width;
    samples->sample_height = sample_height;
    samples->bit_depth = (uint8_t)source->bit_depth;
    samples->color_range = (uint8_t)metadata->color_range;
    samples->color_range_provided = metadata->color_range_provided ? 1 : 0;

    if (scratch) {
        EB_FREE_ARRAY(scratch);
    }
    return EB_ErrorNone;
}

void svt_av1_archive_prm_temporal_samples_deinit(SvtAv1ArchivePrmTemporalSamples* samples) {
    if (!samples) {
        return;
    }
    EB_FREE_ARRAY(samples->samples);
    memset(samples, 0, sizeof(*samples));
}

static uint32_t archive_prm_temporal_luma_code_range(
    uint8_t bit_depth, const SvtAv1ArchivePrmMetadata* metadata) {
    const uint32_t scale = bit_depth > 8 ? (1u << (bit_depth - 8)) : 1u;
    return metadata->color_range == EB_CR_FULL_RANGE
        ? ((1u << bit_depth) - 1u)
        : 219u * scale;
}

static void archive_prm_history_store_current(const SvtAv1ArchivePrmTemporalSamples* current,
                                              const SvtAv1ArchivePrmMetadata* metadata,
                                              ArchivePrmHistory* history) {
    const size_t sample_count = (size_t)current->sample_width * current->sample_height;
    memcpy(history->samples, current->samples, sample_count * sizeof(uint16_t));
    history->width = current->source_width;
    history->height = current->source_height;
    history->sample_width = current->sample_width;
    history->sample_height = current->sample_height;
    history->bit_depth = current->bit_depth;
    history->color_range = (uint8_t)metadata->color_range;
}

static uint8_t archive_prm_temporal_cell_residual(
    const SvtAv1ArchivePrmTemporalSamples* current, const ArchivePrmHistory* history,
    uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1, uint32_t luma_code_range) {
    const uint32_t sx0 = x0 >> 1;
    const uint32_t sy0 = y0 >> 1;
    const uint32_t sx1 = (x1 + 1u) >> 1;
    const uint32_t sy1 = (y1 + 1u) >> 1;
    const uint32_t block_width = sx1 - sx0;
    const uint32_t block_height = sy1 - sy0;
    const uint32_t sample_count = block_width * block_height;
    if (!sample_count) {
        return 0;
    }

    uint32_t best_sad = UINT32_MAX;
    for (int32_t dy = -ARCHIVE_PRM_TEMPORAL_SEARCH_RADIUS;
         dy <= ARCHIVE_PRM_TEMPORAL_SEARCH_RADIUS; ++dy) {
        for (int32_t dx = -ARCHIVE_PRM_TEMPORAL_SEARCH_RADIUS;
             dx <= ARCHIVE_PRM_TEMPORAL_SEARCH_RADIUS; ++dx) {
            const int32_t candidate_x = (int32_t)sx0 + dx;
            const int32_t candidate_y = (int32_t)sy0 + dy;
            if (candidate_x < 0 || candidate_y < 0 ||
                (uint64_t)candidate_x + block_width > history->sample_width ||
                (uint64_t)candidate_y + block_height > history->sample_height) {
                continue;
            }

            uint32_t sad = 0;
            for (uint32_t by = 0; by < block_height; ++by) {
                for (uint32_t bx = 0; bx < block_width; ++bx) {
                    const uint16_t current_sample = current->samples[
                        (size_t)(sy0 + by) * current->sample_width + sx0 + bx];
                    const uint16_t previous_sample = history->samples[
                        (size_t)(candidate_y + by) * history->sample_width + candidate_x + bx];
                    sad += archive_prm_abs_diff(current_sample, previous_sample);
                }
            }
            if (sad < best_sad) {
                best_sad = sad;
            }
        }
    }

    if (best_sad == UINT32_MAX) {
        return 0;
    }

    const uint32_t mean_diff_8bit =
        archive_prm_normalize_activity(best_sad / sample_count, luma_code_range);
    /* Provisional mapping only: 2x normalized residual, no encoder action. */
    return archive_prm_clamp_risk((uint64_t)mean_diff_8bit * 2);
}

void svt_av1_archive_prm_history_deinit(void** history_ptr) {
    if (!history_ptr || !*history_ptr) {
        return;
    }
    ArchivePrmHistory* history = (ArchivePrmHistory*)*history_ptr;
    EB_FREE_ARRAY(history->samples);
    EB_FREE(history);
    *history_ptr = NULL;
}

EbErrorType svt_av1_archive_prm_analyze_temporal_samples_with_metadata(
    const SvtAv1ArchivePrmTemporalSamples* current, SvtAv1ArchivePrmMap* risk_map,
    void** history_ptr, uint64_t picture_number, const SvtAv1ArchivePrmMetadata* metadata) {
    if (!current || !current->samples || !risk_map || !risk_map->cells || !history_ptr || !metadata ||
        current->source_width == 0 || current->source_height == 0 || current->sample_width == 0 ||
        current->sample_height == 0 || current->bit_depth < EB_EIGHT_BIT ||
        current->bit_depth > EB_SIXTEEN_BIT ||
        (metadata->color_range != EB_CR_STUDIO_RANGE && metadata->color_range != EB_CR_FULL_RANGE) ||
        current->color_range != (uint8_t)metadata->color_range ||
        current->color_range_provided != (metadata->color_range_provided ? 1 : 0)) {
        return EB_ErrorBadParameter;
    }

    const uint32_t expected_columns =
        (current->source_width + SVT_AV1_ARCHIVE_PRM_CELL_SIZE - 1) / SVT_AV1_ARCHIVE_PRM_CELL_SIZE;
    const uint32_t expected_rows =
        (current->source_height + SVT_AV1_ARCHIVE_PRM_CELL_SIZE - 1) / SVT_AV1_ARCHIVE_PRM_CELL_SIZE;
    if (risk_map->columns != expected_columns || risk_map->rows != expected_rows ||
        risk_map->cell_count != (uint64_t)expected_columns * expected_rows ||
        current->sample_width != ((current->source_width + 1u) >> 1) ||
        current->sample_height != ((current->source_height + 1u) >> 1) ||
        risk_map->source_color_range != (uint8_t)metadata->color_range ||
        risk_map->color_range_provided != (metadata->color_range_provided ? 1 : 0)) {
        return EB_ErrorBadParameter;
    }

    ArchivePrmHistory* history = (ArchivePrmHistory*)*history_ptr;
    if (!history) {
        EB_MALLOC_OBJECT(history);
        memset(history, 0, sizeof(*history));
        *history_ptr = history;
    }

    if (current->sample_height > SIZE_MAX / current->sample_width) {
        return EB_ErrorInsufficientResources;
    }
    const size_t sample_count = (size_t)current->sample_width * current->sample_height;
    if (sample_count > SIZE_MAX / sizeof(uint16_t)) {
        return EB_ErrorInsufficientResources;
    }

    const bool layout_matches = history->samples && history->width == current->source_width &&
        history->height == current->source_height && history->bit_depth == current->bit_depth &&
        history->color_range == (uint8_t)metadata->color_range &&
        history->sample_width == current->sample_width && history->sample_height == current->sample_height;
    if (!layout_matches) {
        uint16_t* new_samples = NULL;
        EB_MALLOC_ARRAY(new_samples, sample_count);
        EB_FREE_ARRAY(history->samples);
        history->samples = new_samples;
        history->width = current->source_width;
        history->height = current->source_height;
        history->sample_width = current->sample_width;
        history->sample_height = current->sample_height;
        history->valid = false;
    }

    const bool consecutive = layout_matches && history->valid &&
        history->picture_number != UINT64_MAX && picture_number == history->picture_number + 1;
    if (consecutive) {
        const uint32_t luma_code_range =
            archive_prm_temporal_luma_code_range(current->bit_depth, metadata);
        for (uint32_t row = 0; row < risk_map->rows; ++row) {
            const uint32_t y0 = row * SVT_AV1_ARCHIVE_PRM_CELL_SIZE;
            const uint32_t y1 = MIN(y0 + SVT_AV1_ARCHIVE_PRM_CELL_SIZE, current->source_height);
            for (uint32_t col = 0; col < risk_map->columns; ++col) {
                const uint32_t x0 = col * SVT_AV1_ARCHIVE_PRM_CELL_SIZE;
                const uint32_t x1 = MIN(x0 + SVT_AV1_ARCHIVE_PRM_CELL_SIZE, current->source_width);
                SvtAv1ArchivePrmCell* cell = &risk_map->cells[row * risk_map->columns + col];
                cell->temporal_risk = archive_prm_temporal_cell_residual(
                    current, history, x0, y0, x1, y1, luma_code_range);
                cell->valid_features |= SVT_AV1_ARCHIVE_PRM_TEMPORAL_VALID;
            }
        }
    }

    archive_prm_history_store_current(current, metadata, history);
    history->picture_number = picture_number;
    history->valid = true;

    svt_av1_archive_prm_summarize(risk_map, &risk_map->summary);
    return EB_ErrorNone;
}

EbErrorType svt_av1_archive_prm_analyze_temporal_with_metadata(
    const EbPictureBufferDesc* source, SvtAv1ArchivePrmMap* risk_map, void** history_ptr,
    uint64_t picture_number, const SvtAv1ArchivePrmMetadata* metadata) {
    SvtAv1ArchivePrmTemporalSamples current = {0};
    const EbErrorType prepare_err =
        svt_av1_archive_prm_prepare_temporal_samples(source, metadata, &current);
    if (prepare_err != EB_ErrorNone) {
        svt_av1_archive_prm_temporal_samples_deinit(&current);
        return prepare_err;
    }

    const EbErrorType temporal_err = svt_av1_archive_prm_analyze_temporal_samples_with_metadata(
        &current, risk_map, history_ptr, picture_number, metadata);
    svt_av1_archive_prm_temporal_samples_deinit(&current);
    return temporal_err;
}

EbErrorType svt_av1_archive_prm_analyze_with_metadata(
    const EbPictureBufferDesc* source, const SvtAv1ArchivePrmMetadata* metadata,
    SvtAv1ArchivePrmMap* risk_map) {
    if (!source || !risk_map || !source->y_buffer || !metadata ||
        source->width == 0 || source->height == 0 || source->bit_depth < EB_EIGHT_BIT ||
        source->bit_depth > EB_SIXTEEN_BIT ||
        (metadata->color_range != EB_CR_STUDIO_RANGE && metadata->color_range != EB_CR_FULL_RANGE)) {
        return EB_ErrorBadParameter;
    }
    memset(&risk_map->summary, 0, sizeof(risk_map->summary));

    const uint32_t columns = (source->width + SVT_AV1_ARCHIVE_PRM_CELL_SIZE - 1) /
        SVT_AV1_ARCHIVE_PRM_CELL_SIZE;
    const uint32_t rows = (source->height + SVT_AV1_ARCHIVE_PRM_CELL_SIZE - 1) /
        SVT_AV1_ARCHIVE_PRM_CELL_SIZE;
    const uint64_t cell_count64 = (uint64_t)columns * rows;
    if (cell_count64 > UINT32_MAX || cell_count64 > SIZE_MAX / sizeof(SvtAv1ArchivePrmCell)) {
        return EB_ErrorInsufficientResources;
    }
    const uint32_t cell_count = (uint32_t)cell_count64;

    if (!risk_map->cells || risk_map->cell_count != cell_count) {
        EB_FREE_ARRAY(risk_map->cells);
        EB_MALLOC_ARRAY(risk_map->cells, cell_count);
        risk_map->cell_count = cell_count;
    }

    ArchivePrmFrameView view;
    uint16_t* scratch = NULL;
    const EbErrorType view_err = archive_prm_prepare_view(source, metadata, &view, &scratch);
    if (view_err != EB_ErrorNone) {
        return view_err;
    }

    const uint32_t ss_x = source->color_format == EB_YUV444 ? 0 : 1;
    const uint32_t ss_y = source->color_format == EB_YUV444 || source->color_format == EB_YUV422 ? 0 : 1;
    for (uint32_t row = 0; row < rows; ++row) {
        const uint32_t y0 = row * SVT_AV1_ARCHIVE_PRM_CELL_SIZE;
        const uint32_t y1 = MIN(y0 + SVT_AV1_ARCHIVE_PRM_CELL_SIZE, source->height);
        for (uint32_t col = 0; col < columns; ++col) {
            const uint32_t x0 = col * SVT_AV1_ARCHIVE_PRM_CELL_SIZE;
            const uint32_t x1 = MIN(x0 + SVT_AV1_ARCHIVE_PRM_CELL_SIZE, source->width);
            SvtAv1ArchivePrmCell* cell = &risk_map->cells[row * columns + col];
            memset(cell, 0, sizeof(*cell));
            archive_prm_analyze_luma_cell(&view, x0, y0, x1, y1, cell);
            archive_prm_analyze_chroma_cell(&view, ss_x, ss_y, x0, y0, x1, y1, cell);
        }
    }

    risk_map->cell_size = SVT_AV1_ARCHIVE_PRM_CELL_SIZE;
    risk_map->columns = (uint16_t)columns;
    risk_map->rows = (uint16_t)rows;
    risk_map->source_color_range = (uint8_t)metadata->color_range;
    risk_map->color_range_provided = metadata->color_range_provided ? 1 : 0;
    svt_av1_archive_prm_summarize(risk_map, &risk_map->summary);
    if (scratch) {
        EB_FREE_ARRAY(scratch);
    }
    return EB_ErrorNone;
}

EbErrorType svt_av1_archive_prm_analyze(const EbPictureBufferDesc* source,
                                        SvtAv1ArchivePrmMap* risk_map) {
    const SvtAv1ArchivePrmMetadata default_metadata = {EB_CR_STUDIO_RANGE, false};
    return svt_av1_archive_prm_analyze_with_metadata(source, &default_metadata, risk_map);
}

EbErrorType svt_av1_archive_prm_analyze_temporal(const EbPictureBufferDesc* source,
                                                 SvtAv1ArchivePrmMap* risk_map,
                                                 void** history,
                                                 uint64_t picture_number) {
    if (!risk_map) {
        return EB_ErrorBadParameter;
    }
    const SvtAv1ArchivePrmMetadata metadata = {
        (EbColorRange)risk_map->source_color_range,
        risk_map->color_range_provided != 0
    };
    return svt_av1_archive_prm_analyze_temporal_with_metadata(
        source, risk_map, history, picture_number, &metadata);
}
