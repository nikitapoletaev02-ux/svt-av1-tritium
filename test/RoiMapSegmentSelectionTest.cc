/*
 * Copyright (c) 2026 SVT-AV1-Tritium contributors.
 *
 * This source code is subject to the terms of the BSD 2 Clause License and
 * the Alliance for Open Media Patent License 1.0.
 */

#include <cstdint>

#include "gtest/gtest.h"
#include "segmentation.h"

TEST(RoiMapSegmentSelectionTest, ChoosesProtectionByQpDeltaNotSegmentId) {
    // Segment 0 is neutral; segment 7 is strongly protective.
    EXPECT_EQ(svt_aom_roi_map_choose_more_protective_segment_id(0, 0, 7, -24), 7);
    EXPECT_EQ(svt_aom_roi_map_choose_more_protective_segment_id(7, -24, 0, 0), 7);

    // A lower numeric segment ID may still be more protective when the
    // configured ALT_Q deltas say so.
    EXPECT_EQ(svt_aom_roi_map_choose_more_protective_segment_id(6, 12, 2, -8), 2);
}

TEST(RoiMapSegmentSelectionTest, EqualProtectionUsesStableLowestId) {
    EXPECT_EQ(svt_aom_roi_map_choose_more_protective_segment_id(5, -12, 2, -12), 2);
    EXPECT_EQ(svt_aom_roi_map_choose_more_protective_segment_id(2, -12, 5, -12), 2);
}

TEST(RoiMapSegmentSelectionTest, HandlesNoSegmentSentinelAndInvalidCandidate) {
    EXPECT_EQ(svt_aom_roi_map_choose_more_protective_segment_id(MAX_SEGMENTS, 0, 7, -24), 7);
    EXPECT_EQ(svt_aom_roi_map_choose_more_protective_segment_id(7, -24, MAX_SEGMENTS, 0), 7);
    EXPECT_EQ(
        svt_aom_roi_map_choose_more_protective_segment_id(MAX_SEGMENTS, 0, MAX_SEGMENTS, 0),
        MAX_SEGMENTS);
}
