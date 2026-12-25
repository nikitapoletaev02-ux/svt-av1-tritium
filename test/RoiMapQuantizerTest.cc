/*
 * Copyright (c) 2026 SVT-AV1-Tritium contributors.
 *
 * This source code is subject to the terms of the BSD 2 Clause License and
 * the Alliance for Open Media Patent License 1.0.
 */

#include <cstdint>

#include "gtest/gtest.h"
#include "segmentation.h"

TEST(RoiMapQuantizerTest, PreventsLosslessQindexAfterLocalSbBoost) {
    const int16_t adjusted_delta = svt_aom_roi_map_clamp_qp_delta(-48, 42);

    EXPECT_EQ(adjusted_delta, -41);
    EXPECT_GE(42 + adjusted_delta, 1);
    EXPECT_GE(48 + adjusted_delta, 1);
    EXPECT_GE(60 + adjusted_delta, 1);
}

TEST(RoiMapQuantizerTest, PreservesAnOffsetThatIsAlreadySafe) {
    EXPECT_EQ(svt_aom_roi_map_clamp_qp_delta(-12, 40), -12);
    EXPECT_EQ(svt_aom_roi_map_clamp_qp_delta(8, 40), 8);
}

TEST(RoiMapQuantizerTest, UsesFrameBaseAsAnAdditionalLowerBound) {
    // Even if every SB is above the frame base, md_config_process derives
    // frame lossless state from base_q_idx + ALT_Q.
    EXPECT_EQ(svt_aom_roi_map_clamp_qp_delta(-25, 30), -25);
    EXPECT_EQ(svt_aom_roi_map_clamp_qp_delta(-25, 20), -19);
}

TEST(RoiMapQuantizerTest, KeepsZeroBaseFrameInLossyRangeWhenRoiIsActive) {
    EXPECT_EQ(svt_aom_roi_map_clamp_qp_delta(0, 0), 1);
    EXPECT_GE(0 + svt_aom_roi_map_clamp_qp_delta(-10, 0), 1);
}

TEST(RoiMapQuantizerTest, ClampsAgainstTheLowestBaseThatUsesTheSegment) {
    // The segment is used in SBs with effective base qindices 42, 50 and 63.
    const int16_t adjusted_delta = svt_aom_roi_map_clamp_qp_delta(-60, 42);
    EXPECT_EQ(adjusted_delta, -41);
    EXPECT_GE(42 + adjusted_delta, 1);
    EXPECT_GE(50 + adjusted_delta, 1);
    EXPECT_GE(63 + adjusted_delta, 1);
}
