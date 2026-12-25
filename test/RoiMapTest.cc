/*
 * Copyright (c) 2026 SVT-AV1-Tritium contributors.
 *
 * This source code is subject to the terms of the BSD 2 Clause License and
 * the Alliance for Open Media Patent License 1.0.
 */

#include <array>
#include <cstddef>
#include <cstdint>

#include "gtest/gtest.h"
#include "roi_map_utils.h"

namespace {

constexpr int kOffsetBias = 255;
using Histogram = std::array<size_t, SVT_AV1_ROI_QP_OFFSET_COUNT>;
using SegmentQps = std::array<int16_t, SVT_AV1_ROI_MAX_SEGMENTS>;
using SegmentMap = std::array<uint8_t, SVT_AV1_ROI_QP_OFFSET_COUNT>;

TEST(RoiMapCompressionTest, PreservesEightOrFewerDistinctOffsetsExactly) {
    Histogram histogram = {};
    const int offsets[] = {-255, -24, -1, 0, 12, 63, 128, 255};

    for (size_t i = 0; i < sizeof(offsets) / sizeof(offsets[0]); ++i) {
        histogram[offsets[i] + kOffsetBias] = i + 1;
    }

    SegmentQps segment_qp = {};
    SegmentMap offset_to_segment = {};
    uint8_t segment_count = 0;

    ASSERT_TRUE(svt_av1_roi_map_compress_histogram(
        histogram.data(), segment_qp.data(), offset_to_segment.data(),
        &segment_count));
    ASSERT_EQ(segment_count, 8);

    for (const int offset : offsets) {
        const uint8_t segment_id = offset_to_segment[offset + kOffsetBias];
        EXPECT_EQ(segment_qp[segment_id], offset);
    }
}

TEST(RoiMapCompressionTest,
     KeepsRareProtectiveOffsetsSeparateFromDominantZeroIn4kMap) {
    // A 3840x2160 picture represented by a 16x16 ROI map.
    constexpr size_t kMapCells = 240 * 135;
    Histogram histogram = {};
    for (int offset = -16; offset <= -9; ++offset) {
        histogram[offset + kOffsetBias] = 1;
    }
    histogram[0 + kOffsetBias] = kMapCells - 8;

    SegmentQps segment_qp = {};
    SegmentMap offset_to_segment = {};
    uint8_t segment_count = 0;

    ASSERT_TRUE(svt_av1_roi_map_compress_histogram(
        histogram.data(), segment_qp.data(), offset_to_segment.data(),
        &segment_count));
    ASSERT_EQ(segment_count, 8);

    const uint8_t zero_segment = offset_to_segment[0 + kOffsetBias];
    EXPECT_EQ(segment_qp[zero_segment], 0);

    for (int offset = -16; offset <= -9; ++offset) {
        const uint8_t segment_id =
            offset_to_segment[offset + kOffsetBias];
        EXPECT_NE(segment_id, zero_segment)
            << "Rare protective offset " << offset
            << " was merged into the dominant zero-offset segment";
        EXPECT_LE(segment_qp[segment_id], offset)
            << "ROI compression weakened protection for offset " << offset;
    }
}

TEST(RoiMapCompressionTest, NeverMapsAnOffsetToLessProtection) {
    Histogram histogram = {};
    for (int offset = -255; offset <= 255; ++offset) {
        histogram[offset + kOffsetBias] =
            static_cast<size_t>((offset + 256) % 13 + 1);
    }
    // Make zero overwhelmingly common without removing the rare values.
    histogram[0 + kOffsetBias] += 1000000;

    SegmentQps segment_qp = {};
    SegmentMap offset_to_segment = {};
    uint8_t segment_count = 0;

    ASSERT_TRUE(svt_av1_roi_map_compress_histogram(
        histogram.data(), segment_qp.data(), offset_to_segment.data(),
        &segment_count));
    ASSERT_EQ(segment_count, SVT_AV1_ROI_MAX_SEGMENTS);

    for (int offset = -255; offset <= 255; ++offset) {
        const uint8_t segment_id =
            offset_to_segment[offset + kOffsetBias];
        EXPECT_LE(segment_qp[segment_id], offset)
            << "QP offset " << offset << " received a less protective "
            << "representative " << segment_qp[segment_id];
    }
}

TEST(RoiMapCompressionTest, IsDeterministic) {
    Histogram histogram = {};
    for (int offset = -31; offset <= 27; ++offset) {
        histogram[offset + kOffsetBias] =
            static_cast<size_t>((offset * offset + 3) % 17 + 1);
    }
    histogram[0 + kOffsetBias] += 10000;

    SegmentQps first_qp = {};
    SegmentQps second_qp = {};
    SegmentMap first_map = {};
    SegmentMap second_map = {};
    uint8_t first_count = 0;
    uint8_t second_count = 0;

    ASSERT_TRUE(svt_av1_roi_map_compress_histogram(
        histogram.data(), first_qp.data(), first_map.data(), &first_count));
    ASSERT_TRUE(svt_av1_roi_map_compress_histogram(
        histogram.data(), second_qp.data(), second_map.data(),
        &second_count));

    EXPECT_EQ(first_count, second_count);
    EXPECT_EQ(first_qp, second_qp);
    EXPECT_EQ(first_map, second_map);
}

TEST(RoiMapCompressionTest, RejectsAnEmptyHistogram) {
    Histogram histogram = {};
    SegmentQps segment_qp = {};
    SegmentMap offset_to_segment = {};
    uint8_t segment_count = 0;

    EXPECT_FALSE(svt_av1_roi_map_compress_histogram(
        histogram.data(), segment_qp.data(), offset_to_segment.data(),
        &segment_count));
}

TEST(RoiMapCompressionTest, BoundsWeightsBeforeSignedCostArithmeticCanOverflow) {
    if (sizeof(size_t) >= sizeof(uint64_t)) {
        constexpr uint64_t kMaxSafeWeight =
            static_cast<uint64_t>(INT64_MAX) / 260100;
        Histogram histogram = {};
        histogram[255 + kOffsetBias] = static_cast<size_t>(kMaxSafeWeight);

        SegmentQps segment_qp = {};
        SegmentMap offset_to_segment = {};
        uint8_t segment_count = 0;

        ASSERT_TRUE(svt_av1_roi_map_compress_histogram(
            histogram.data(), segment_qp.data(), offset_to_segment.data(),
            &segment_count));
        EXPECT_EQ(segment_count, 1);

        // Adding a single map cell crosses the safe arithmetic bound.
        histogram[-255 + kOffsetBias] = 1;
        EXPECT_FALSE(svt_av1_roi_map_compress_histogram(
            histogram.data(), segment_qp.data(), offset_to_segment.data(),
            &segment_count));
    }
}


}  // namespace
