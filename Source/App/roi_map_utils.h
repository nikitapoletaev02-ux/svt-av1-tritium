/*
 * Copyright (c) 2026 SVT-AV1-Tritium contributors.
 *
 * This source code is subject to the terms of the BSD 2 Clause License and
 * the Alliance for Open Media Patent License 1.0.
 */

#ifndef SVT_AV1_ROI_MAP_UTILS_H
#define SVT_AV1_ROI_MAP_UTILS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SVT_AV1_ROI_MAX_SEGMENTS 8
#define SVT_AV1_ROI_QP_OFFSET_COUNT 511

/*
 * Compress a histogram of ROI QP offsets into at most eight AV1 segments.
 *
 * Segment IDs intentionally retain the current application ordering for this
 * change: the highest ID is the most protective (lowest QP offset). The
 * segment-overlap priority rule is addressed separately by P0.2.
 *
 * Each group is represented by its minimum QP offset. A source value is
 * therefore never mapped to a less protective (larger) QP offset.
 *
 * Returns false for invalid pointers or an empty histogram.
 */
bool svt_av1_roi_map_compress_histogram(
    const size_t histogram[SVT_AV1_ROI_QP_OFFSET_COUNT],
    int16_t segment_qp[SVT_AV1_ROI_MAX_SEGMENTS],
    uint8_t offset_to_segment[SVT_AV1_ROI_QP_OFFSET_COUNT],
    uint8_t *segment_count);

#endif /* SVT_AV1_ROI_MAP_UTILS_H */
