/*
 * Copyright (c) 2026 SVT-AV1-Tritium contributors.
 *
 * This source code is subject to the terms of the BSD 2 Clause License and
 * the Alliance for Open Media Patent License 1.0.
 */

#include "roi_map_utils.h"

#include <string.h>

#define ROI_OFFSET_MIN (-255)
#define ROI_OFFSET_MAX 255
#define ROI_DP_GROUPS (SVT_AV1_ROI_MAX_SEGMENTS + 1)
#define ROI_DP_ITEMS (SVT_AV1_ROI_QP_OFFSET_COUNT + 1)
#define ROI_COST_INF UINT64_MAX
/*
 * Bound the total histogram weight so every prefix sum, prefix square, and
 * signed intermediate in roi_group_cost() remains representable. The maximum
 * squared distance between two supported offsets (-255 and +255) is 510^2.
 */
#define ROI_MAX_GROUP_COST_PER_ITEM (UINT64_C(510) * UINT64_C(510))
#define ROI_MAX_TOTAL_WEIGHT ((uint64_t)INT64_MAX / ROI_MAX_GROUP_COST_PER_ITEM)

static uint64_t roi_group_cost(uint16_t start, uint16_t end,
                               const int16_t offsets[SVT_AV1_ROI_QP_OFFSET_COUNT],
                               const uint64_t prefix_weight[ROI_DP_ITEMS],
                               const int64_t prefix_sum[ROI_DP_ITEMS],
                               const uint64_t prefix_square[ROI_DP_ITEMS]) {
    const int64_t weight =
        (int64_t)(prefix_weight[end + 1] - prefix_weight[start]);
    const int64_t sum = prefix_sum[end + 1] - prefix_sum[start];
    const int64_t square_sum =
        (int64_t)(prefix_square[end + 1] - prefix_square[start]);
    const int64_t base = offsets[start];
    const int64_t cost =
        square_sum - 2 * base * sum + base * base * weight;

    return cost < 0 ? 0 : (uint64_t)cost;
}

bool svt_av1_roi_map_compress_histogram(
    const size_t histogram[SVT_AV1_ROI_QP_OFFSET_COUNT],
    int16_t segment_qp[SVT_AV1_ROI_MAX_SEGMENTS],
    uint8_t offset_to_segment[SVT_AV1_ROI_QP_OFFSET_COUNT],
    uint8_t *segment_count) {
    if (histogram == NULL || segment_qp == NULL || offset_to_segment == NULL ||
        segment_count == NULL) {
        return false;
    }

    int16_t offsets[SVT_AV1_ROI_QP_OFFSET_COUNT];
    uint64_t weights[SVT_AV1_ROI_QP_OFFSET_COUNT];
    uint16_t unique_count = 0;
    uint64_t total_weight = 0;

    for (int qp_offset = ROI_OFFSET_MIN; qp_offset <= ROI_OFFSET_MAX;
         ++qp_offset) {
        const size_t count = histogram[qp_offset - ROI_OFFSET_MIN];
        if (count == 0) {
            continue;
        }

        /*
         * roi_group_cost() uses signed 64-bit intermediates and returns a
         * signed cost before converting it to uint64_t. Refuse pathological
         * histograms instead of allowing prefix arithmetic to wrap. Real ROI
         * maps are bounded by the configured frame dimensions and are far
         * below this limit.
         */
        if ((uint64_t)count > ROI_MAX_TOTAL_WEIGHT - total_weight) {
            return false;
        }
        weights[unique_count] = (uint64_t)count;
        total_weight += weights[unique_count];
        offsets[unique_count] = (int16_t)qp_offset;
        ++unique_count;
    }

    if (unique_count == 0) {
        return false;
    }

    uint64_t prefix_weight[ROI_DP_ITEMS] = {0};
    int64_t prefix_sum[ROI_DP_ITEMS] = {0};
    uint64_t prefix_square[ROI_DP_ITEMS] = {0};

    for (uint16_t i = 0; i < unique_count; ++i) {
        const int64_t value = offsets[i];
        prefix_weight[i + 1] = prefix_weight[i] + weights[i];
        prefix_sum[i + 1] =
            prefix_sum[i] + (int64_t)weights[i] * value;
        prefix_square[i + 1] =
            prefix_square[i] + weights[i] * (uint64_t)(value * value);
    }

    const uint8_t groups =
        (uint8_t)(unique_count < SVT_AV1_ROI_MAX_SEGMENTS
                      ? unique_count
                      : SVT_AV1_ROI_MAX_SEGMENTS);
    uint64_t dp[ROI_DP_GROUPS][ROI_DP_ITEMS];
    uint16_t previous[ROI_DP_GROUPS][ROI_DP_ITEMS];

    for (uint8_t g = 0; g < ROI_DP_GROUPS; ++g) {
        for (uint16_t i = 0; i < ROI_DP_ITEMS; ++i) {
            dp[g][i] = ROI_COST_INF;
            previous[g][i] = 0;
        }
    }
    dp[0][0] = 0;

    /*
     * Partition the sorted offsets into contiguous non-empty groups. Each
     * group's representative is its minimum offset, so the objective is the
     * weighted squared cost of conservative over-protection. This prevents a
     * populous value (often zero) from absorbing rare protective offsets just
     * because it dominates a global weighted median.
     *
     * There are at most 511 distinct offsets and eight groups, so the O(8*N^2)
     * dynamic program is bounded and only runs when an ROI event is parsed.
     */
    for (uint8_t g = 1; g <= groups; ++g) {
        for (uint16_t end = g; end <= unique_count; ++end) {
            const uint16_t first_start = (uint16_t)(g - 1);
            const uint16_t last_start = (uint16_t)(end - 1);

            for (uint16_t start = first_start; start <= last_start; ++start) {
                if (dp[g - 1][start] == ROI_COST_INF) {
                    continue;
                }

                const uint64_t group_cost = roi_group_cost(
                    start, (uint16_t)(end - 1), offsets, prefix_weight,
                    prefix_sum, prefix_square);
                if (dp[g - 1][start] > UINT64_MAX - group_cost) {
                    continue;
                }

                const uint64_t candidate = dp[g - 1][start] + group_cost;
                if (candidate < dp[g][end]) {
                    dp[g][end] = candidate;
                    previous[g][end] = start;
                }
            }
        }
    }

    if (dp[groups][unique_count] == ROI_COST_INF) {
        return false;
    }

    uint16_t group_start[SVT_AV1_ROI_MAX_SEGMENTS];
    uint16_t end = unique_count;
    for (uint8_t g = groups; g > 0; --g) {
        const uint16_t start = previous[g][end];
        group_start[g - 1] = start;
        end = start;
    }

    memset(segment_qp, 0, sizeof(int16_t) * SVT_AV1_ROI_MAX_SEGMENTS);
    memset(offset_to_segment, 0, SVT_AV1_ROI_QP_OFFSET_COUNT);

    for (uint8_t group = 0; group < groups; ++group) {
        const uint16_t start = group_start[group];
        const uint16_t finish =
            group + 1 < groups ? group_start[group + 1] : unique_count;
        const uint8_t segment_id = (uint8_t)(groups - group - 1);
        const int16_t representative = offsets[start];

        segment_qp[segment_id] = representative;
        for (uint16_t i = start; i < finish; ++i) {
            offset_to_segment[offsets[i] - ROI_OFFSET_MIN] = segment_id;
        }
    }

    *segment_count = groups;
    return true;
}
