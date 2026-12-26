/*
 * Copyright (c) 2026 SVT-AV1-Tritium contributors.
 *
 * This source code is subject to the terms of the BSD 2 Clause License and
 * the Alliance for Open Media Patent License 1.0.
 */

#include <algorithm>
#include <cstdint>
#include <cstring>

#include "archive_prm.h"
#include "archive_source.h"
#include "gtest/gtest.h"
#include "object.h"

namespace {

EbErrorType create_test_picture(EbPictureBufferDesc** picture, EbBitDepth bit_depth, bool split_mode) {
    EbPictureBufferDescInitData init_data = {};
    init_data.max_width = 32;
    init_data.max_height = 32;
    init_data.bit_depth = bit_depth;
    init_data.color_format = EB_YUV420;
    init_data.buffer_enable_mask = PICTURE_BUFFER_DESC_FULL_MASK;
    init_data.border = 0;
    init_data.split_mode = split_mode;
    EB_NEW(*picture, svt_picture_buffer_desc_ctor, (EbPtr)&init_data);
    return EB_ErrorNone;
}

EbErrorType create_test_picture_size(EbPictureBufferDesc** picture, uint32_t width, uint32_t height,
                                     EbBitDepth bit_depth, bool split_mode) {
    EbPictureBufferDescInitData init_data = {};
    init_data.max_width = (uint16_t)width;
    init_data.max_height = (uint16_t)height;
    init_data.bit_depth = bit_depth;
    init_data.color_format = EB_YUV420;
    init_data.buffer_enable_mask = PICTURE_BUFFER_DESC_FULL_MASK;
    init_data.border = 0;
    init_data.split_mode = split_mode;
    EB_NEW(*picture, svt_picture_buffer_desc_ctor, (EbPtr)&init_data);
    return EB_ErrorNone;
}

void fill_luma(EbPictureBufferDesc* picture, bool checkerboard, bool gradient) {
    const uint32_t scale = picture->bit_depth > 8 ? (1u << (picture->bit_depth - 8)) : 1u;
    const uint32_t max_value = (1u << picture->bit_depth) - 1;
    for (uint32_t y = 0; y < picture->height; ++y) {
        for (uint32_t x = 0; x < picture->width; ++x) {
            uint32_t value = 64 * scale;
            if (checkerboard) {
                value = ((x + y) & 1) ? max_value : 0;
            } else if (gradient) {
                value = (x * 3u) % (80u * scale);
            }
            const size_t offset = (size_t)y * picture->y_stride + x;
            if (picture->bit_depth == EB_EIGHT_BIT) {
                picture->y_buffer[offset] = (uint8_t)value;
            } else if (picture->buffer_bit_inc[0]) {
                picture->y_buffer[offset] = (uint8_t)(value >> 2);
                const uint32_t bit_offset = (x & 3u) * 2u;
                const uint8_t mask = (uint8_t)(3u << bit_offset);
                uint8_t* low_bits = picture->y_buffer_bit_inc + (size_t)y * (picture->y_stride_bit_inc >> 2) + x / 4;
                *low_bits = (uint8_t)((*low_bits & ~mask) | ((value & 3u) << bit_offset));
            } else {
                ((uint16_t*)picture->y_buffer)[offset] = (uint16_t)value;
            }
        }
    }
    for (uint32_t plane = 1; plane <= 2; ++plane) {
        uint8_t* buffer = picture->buffer[plane];
        uint32_t stride = picture->stride[plane];
        const uint32_t chroma_width = picture->width / 2;
        const uint32_t chroma_height = picture->height / 2;
        for (uint32_t y = 0; y < chroma_height; ++y) {
            for (uint32_t x = 0; x < chroma_width; ++x) {
                const uint32_t value = ((x + y + plane) & 1) ? max_value : max_value / 2;
                const size_t offset = (size_t)y * stride + x;
                if (picture->bit_depth == EB_EIGHT_BIT) {
                    buffer[offset] = (uint8_t)value;
                } else if (picture->buffer_bit_inc[plane]) {
                    buffer[offset] = (uint8_t)(value >> 2);
                    const uint32_t bit_offset = (x & 3u) * 2u;
                    const uint8_t mask = (uint8_t)(3u << bit_offset);
                    uint8_t* low_bits =
                        picture->buffer_bit_inc[plane] + (size_t)y * (picture->stride_bit_inc[plane] >> 2) + x / 4;
                    *low_bits = (uint8_t)((*low_bits & ~mask) | ((value & 3u) << bit_offset));
                } else {
                    ((uint16_t*)buffer)[offset] = (uint16_t)value;
                }
            }
        }
    }
}

void destroy_map(SvtAv1ArchivePrmMap* map) {
    svt_av1_archive_prm_deinit(map);
}

void fill_shifted_texture(EbPictureBufferDesc* picture, uint32_t shift_x) {
    for (uint32_t y = 0; y < picture->height; ++y) {
        for (uint32_t x = 0; x < picture->width; ++x) {
            const uint32_t source_x = x >= shift_x ? x - shift_x : 0;
            const uint8_t value = static_cast<uint8_t>((source_x * 7u + y * 3u) % 200u);
            picture->y_buffer[(size_t)y * picture->y_stride + x] = value;
        }
    }
}


} // namespace

TEST(ArchivePrmTest, FlatFrameHasNoEdgeOrTextureRisk) {
    EbPictureBufferDesc* source = nullptr;
    ASSERT_EQ(create_test_picture(&source, EB_EIGHT_BIT, false), EB_ErrorNone);
    ASSERT_NE(source, nullptr);
    fill_luma(source, false, false);
    SvtAv1ArchivePrmMap map = {};
    ASSERT_EQ(svt_av1_archive_prm_analyze(source, &map), EB_ErrorNone);
    ASSERT_GT(map.cell_count, 0u);
    EXPECT_EQ(map.cells[0].edge_risk, 0);
    EXPECT_EQ(map.cells[0].texture_risk, 0);
    EXPECT_EQ(map.cells[0].shadow_risk, 0);
    destroy_map(&map);
    EB_DELETE(source);
}

TEST(ArchivePrmTest, DarkGradientRaisesShadowAndEdgeRisk) {
    EbPictureBufferDesc* source = nullptr;
    ASSERT_EQ(create_test_picture(&source, EB_EIGHT_BIT, false), EB_ErrorNone);
    ASSERT_NE(source, nullptr);
    fill_luma(source, false, true);
    SvtAv1ArchivePrmMap map = {};
    ASSERT_EQ(svt_av1_archive_prm_analyze(source, &map), EB_ErrorNone);
    EXPECT_GT(map.cells[0].shadow_risk, 0);
    EXPECT_GT(map.cells[0].edge_risk, 0);
    EXPECT_LT(map.cells[0].mean_luma, 96);
    EXPECT_EQ(map.cells[0].temporal_risk, 0);
    EXPECT_EQ(map.cells[0].valid_features & SVT_AV1_ARCHIVE_PRM_TEMPORAL_VALID, 0);
    destroy_map(&map);
    EB_DELETE(source);
}

TEST(ArchivePrmTest, CheckerboardRaisesTextureAndEdgeRisk) {
    EbPictureBufferDesc* source = nullptr;
    ASSERT_EQ(create_test_picture(&source, EB_EIGHT_BIT, false), EB_ErrorNone);
    ASSERT_NE(source, nullptr);
    fill_luma(source, true, false);
    SvtAv1ArchivePrmMap map = {};
    ASSERT_EQ(svt_av1_archive_prm_analyze(source, &map), EB_ErrorNone);
    EXPECT_GT(map.cells[0].texture_risk, 0);
    EXPECT_GT(map.cells[0].edge_risk, 0);
    destroy_map(&map);
    EB_DELETE(source);
}

TEST(ArchivePrmTest, ChromaActivityIsMeasuredSeparately) {
    EbPictureBufferDesc* source = nullptr;
    ASSERT_EQ(create_test_picture(&source, EB_EIGHT_BIT, false), EB_ErrorNone);
    ASSERT_NE(source, nullptr);
    fill_luma(source, false, false);
    SvtAv1ArchivePrmMap map = {};
    ASSERT_EQ(svt_av1_archive_prm_analyze(source, &map), EB_ErrorNone);
    EXPECT_NE(map.cells[0].valid_features & SVT_AV1_ARCHIVE_PRM_CHROMA_VALID, 0);
    EXPECT_GT(map.cells[0].chroma_risk, 0);
    destroy_map(&map);
    EB_DELETE(source);
}

TEST(ArchivePrmTest, SplitTenBitIsAnalyzedAtNativePrecision) {
    EbPictureBufferDesc* source = nullptr;
    ASSERT_EQ(create_test_picture(&source, EB_TEN_BIT, true), EB_ErrorNone);
    ASSERT_NE(source, nullptr);
    fill_luma(source, false, false);
    SvtAv1ArchivePrmMap map = {};
    ASSERT_EQ(svt_av1_archive_prm_analyze(source, &map), EB_ErrorNone);
    EXPECT_GT(map.cells[0].mean_luma, 255);
    EXPECT_NE(map.cells[0].valid_features & SVT_AV1_ARCHIVE_PRM_LUMA_VALID, 0);
    destroy_map(&map);
    EB_DELETE(source);
}

TEST(ArchivePrmTest, PackedTenBitIsAnalyzedAtNativePrecision) {
    EbPictureBufferDesc* source = nullptr;
    ASSERT_EQ(create_test_picture(&source, EB_TEN_BIT, false), EB_ErrorNone);
    ASSERT_NE(source, nullptr);
    fill_luma(source, false, false);
    SvtAv1ArchivePrmMap map = {};
    ASSERT_EQ(svt_av1_archive_prm_analyze(source, &map), EB_ErrorNone);
    EXPECT_EQ(source->buffer_bit_inc[0], nullptr);
    EXPECT_GT(map.cells[0].mean_luma, 255);
    destroy_map(&map);
    EB_DELETE(source);
}

TEST(ArchivePrmSummaryTest, PreservesRareHighRiskCellInIndependentAxisTails) {
    SvtAv1ArchivePrmCell cells[100] = {};
    for (auto& cell : cells) {
        cell.valid_features = SVT_AV1_ARCHIVE_PRM_SHADOW_VALID |
            SVT_AV1_ARCHIVE_PRM_TEXTURE_VALID | SVT_AV1_ARCHIVE_PRM_EDGE_VALID |
            SVT_AV1_ARCHIVE_PRM_CHROMA_VALID;
    }

    cells[99].edge_risk = 255;
    cells[98].texture_risk = 180;
    cells[97].chroma_risk = 220;

    SvtAv1ArchivePrmMap map = {};
    map.cells = cells;
    map.cell_count = 100;
    SvtAv1ArchivePrmSummary summary = {};
    svt_av1_archive_prm_summarize(&map, &summary);

    const auto& edge = summary.axis[SVT_AV1_ARCHIVE_PRM_AXIS_EDGE];
    EXPECT_EQ(edge.valid_cell_count, 100u);
    EXPECT_EQ(edge.mean_risk, 2);
    EXPECT_EQ(edge.p99, 0);
    EXPECT_EQ(edge.p999, 255);
    EXPECT_EQ(edge.max_risk, 255);
    EXPECT_EQ(edge.max_value_count, 1u);
    EXPECT_EQ(edge.tail_count_above_p99, 1u);

    const auto& texture = summary.axis[SVT_AV1_ARCHIVE_PRM_AXIS_TEXTURE];
    EXPECT_EQ(texture.max_risk, 180);
    EXPECT_EQ(texture.max_value_count, 1u);
    EXPECT_EQ(texture.tail_count_above_p99, 1u);

    const auto& chroma = summary.axis[SVT_AV1_ARCHIVE_PRM_AXIS_CHROMA];
    EXPECT_EQ(chroma.max_risk, 220);
    EXPECT_EQ(chroma.tail_count_above_p99, 1u);
}

TEST(ArchivePrmSummaryTest, KeepsUnavailableTemporalAxisInvalid) {
    SvtAv1ArchivePrmCell cells[4] = {};
    for (auto& cell : cells) {
        cell.valid_features = SVT_AV1_ARCHIVE_PRM_LUMA_VALID |
            SVT_AV1_ARCHIVE_PRM_SHADOW_VALID | SVT_AV1_ARCHIVE_PRM_EDGE_VALID;
        cell.edge_risk = 4;
    }

    SvtAv1ArchivePrmMap map = {};
    map.cells = cells;
    map.cell_count = 4;
    SvtAv1ArchivePrmSummary summary = {};
    svt_av1_archive_prm_summarize(&map, &summary);

    EXPECT_EQ(summary.axis[SVT_AV1_ARCHIVE_PRM_AXIS_TEMPORAL].valid_cell_count, 0u);
    EXPECT_EQ(summary.valid_axes & (1u << SVT_AV1_ARCHIVE_PRM_AXIS_TEMPORAL), 0);
    EXPECT_NE(summary.valid_axes & (1u << SVT_AV1_ARCHIVE_PRM_AXIS_EDGE), 0);
}

TEST(ArchivePrmTemporalSamplesTest, CapturesQuarterResolutionAndDoesNotAliasInput) {
    EbPictureBufferDesc* source = nullptr;
    ASSERT_EQ(create_test_picture(&source, EB_EIGHT_BIT, false), EB_ErrorNone);
    ASSERT_NE(source, nullptr);
    fill_luma(source, false, false);
    const SvtAv1ArchivePrmMetadata studio = {EB_CR_STUDIO_RANGE, false};

    SvtAv1ArchivePrmTemporalSamples samples = {};
    ASSERT_EQ(svt_av1_archive_prm_prepare_temporal_samples(source, &studio, &samples), EB_ErrorNone);
    ASSERT_EQ(samples.source_width, 32u);
    ASSERT_EQ(samples.source_height, 32u);
    ASSERT_EQ(samples.sample_width, 16u);
    ASSERT_EQ(samples.sample_height, 16u);
    ASSERT_NE(samples.samples, nullptr);

    const uint16_t first_sample = samples.samples[0];
    EXPECT_EQ(first_sample, source->y_buffer[0]);
    source->y_buffer[0] ^= 0xff;
    EXPECT_EQ(samples.samples[0], first_sample);

    uint16_t* const first_allocation = samples.samples;
    fill_luma(source, true, false);
    ASSERT_EQ(svt_av1_archive_prm_prepare_temporal_samples(source, &studio, &samples), EB_ErrorNone);
    EXPECT_EQ(samples.samples, first_allocation);
    EXPECT_NE(samples.samples[0], first_sample);

    svt_av1_archive_prm_temporal_samples_deinit(&samples);
    EB_DELETE(source);
}

TEST(ArchivePrmTemporalSamplesTest, SplitTenBitSamplesRetainNativePrecision) {
    EbPictureBufferDesc* source = nullptr;
    ASSERT_EQ(create_test_picture(&source, EB_TEN_BIT, true), EB_ErrorNone);
    ASSERT_NE(source, nullptr);
    fill_luma(source, false, false);
    const SvtAv1ArchivePrmMetadata studio = {EB_CR_STUDIO_RANGE, false};

    SvtAv1ArchivePrmTemporalSamples samples = {};
    ASSERT_EQ(svt_av1_archive_prm_prepare_temporal_samples(source, &studio, &samples), EB_ErrorNone);
    EXPECT_GT(samples.samples[0], 255u);
    EXPECT_EQ(samples.samples[0], 256u);

    svt_av1_archive_prm_temporal_samples_deinit(&samples);
    EB_DELETE(source);
}

TEST(ArchivePrmTemporalSamplesTest, PackedTenBitSamplesRetainNativePrecision) {
    EbPictureBufferDesc* source = nullptr;
    ASSERT_EQ(create_test_picture(&source, EB_TEN_BIT, false), EB_ErrorNone);
    ASSERT_NE(source, nullptr);
    fill_luma(source, false, false);
    const SvtAv1ArchivePrmMetadata studio = {EB_CR_STUDIO_RANGE, false};

    SvtAv1ArchivePrmTemporalSamples samples = {};
    ASSERT_EQ(svt_av1_archive_prm_prepare_temporal_samples(source, &studio, &samples), EB_ErrorNone);
    EXPECT_EQ(source->buffer_bit_inc[0], nullptr);
    EXPECT_EQ(samples.samples[0], 256u);

    svt_av1_archive_prm_temporal_samples_deinit(&samples);
    EB_DELETE(source);
}

TEST(ArchivePrmTemporalSamplesTest, OddDimensionsUseCeilDividedQuarterResolution) {
    EbPictureBufferDesc* source = nullptr;
    ASSERT_EQ(create_test_picture_size(&source, 19, 15, EB_EIGHT_BIT, false), EB_ErrorNone);
    ASSERT_NE(source, nullptr);
    fill_luma(source, false, false);
    source->y_buffer[(size_t)14 * source->y_stride + 18] = 203;
    const SvtAv1ArchivePrmMetadata studio = {EB_CR_STUDIO_RANGE, false};

    SvtAv1ArchivePrmTemporalSamples samples = {};
    ASSERT_EQ(svt_av1_archive_prm_prepare_temporal_samples(source, &studio, &samples), EB_ErrorNone);
    EXPECT_EQ(samples.sample_width, 10u);
    EXPECT_EQ(samples.sample_height, 8u);
    EXPECT_EQ(samples.samples[(size_t)7 * 10 + 9], 203u);

    svt_av1_archive_prm_temporal_samples_deinit(&samples);
    EB_DELETE(source);
}

TEST(ArchivePrmTemporalSamplesTest, OrderedTemporalAnalysisUsesCompactSamples) {
    EbPictureBufferDesc* source = nullptr;
    ASSERT_EQ(create_test_picture(&source, EB_EIGHT_BIT, false), EB_ErrorNone);
    ASSERT_NE(source, nullptr);
    fill_luma(source, false, false);

    const SvtAv1ArchivePrmMetadata studio = {EB_CR_STUDIO_RANGE, false};
    SvtAv1ArchivePrmMap map = {};
    SvtAv1ArchivePrmTemporalSamples samples = {};
    void* history = nullptr;

    ASSERT_EQ(svt_av1_archive_prm_analyze_with_metadata(source, &studio, &map), EB_ErrorNone);
    ASSERT_EQ(svt_av1_archive_prm_prepare_temporal_samples(source, &studio, &samples), EB_ErrorNone);
    ASSERT_EQ(svt_av1_archive_prm_analyze_temporal_samples_with_metadata(
        &samples, &map, &history, 100, &studio), EB_ErrorNone);
    EXPECT_EQ(map.cells[0].valid_features & SVT_AV1_ARCHIVE_PRM_TEMPORAL_VALID, 0);

    fill_luma(source, true, false);
    ASSERT_EQ(svt_av1_archive_prm_analyze_with_metadata(source, &studio, &map), EB_ErrorNone);
    ASSERT_EQ(svt_av1_archive_prm_prepare_temporal_samples(source, &studio, &samples), EB_ErrorNone);
    ASSERT_EQ(svt_av1_archive_prm_analyze_temporal_samples_with_metadata(
        &samples, &map, &history, 101, &studio), EB_ErrorNone);
    EXPECT_NE(map.cells[0].valid_features & SVT_AV1_ARCHIVE_PRM_TEMPORAL_VALID, 0);
    EXPECT_GT(map.cells[0].temporal_risk, 0);

    svt_av1_archive_prm_history_deinit(&history);
    svt_av1_archive_prm_temporal_samples_deinit(&samples);
    destroy_map(&map);
    EB_DELETE(source);
}

TEST(ArchivePrmTemporalTest, FirstFrameWarmsHistoryAndStaticSuccessorHasZeroResidual) {
    EbPictureBufferDesc* source = nullptr;
    ASSERT_EQ(create_test_picture(&source, EB_EIGHT_BIT, false), EB_ErrorNone);
    ASSERT_NE(source, nullptr);
    fill_luma(source, false, false);

    SvtAv1ArchivePrmMap map = {};
    void* history = nullptr;
    ASSERT_EQ(svt_av1_archive_prm_analyze(source, &map), EB_ErrorNone);
    ASSERT_EQ(svt_av1_archive_prm_analyze_temporal(source, &map, &history, 10), EB_ErrorNone);
    ASSERT_NE(history, nullptr);
    EXPECT_EQ(map.cells[0].valid_features & SVT_AV1_ARCHIVE_PRM_TEMPORAL_VALID, 0);
    EXPECT_EQ(map.summary.valid_axes & (1u << SVT_AV1_ARCHIVE_PRM_AXIS_TEMPORAL), 0);

    ASSERT_EQ(svt_av1_archive_prm_analyze(source, &map), EB_ErrorNone);
    ASSERT_EQ(svt_av1_archive_prm_analyze_temporal(source, &map, &history, 11), EB_ErrorNone);
    EXPECT_NE(map.cells[0].valid_features & SVT_AV1_ARCHIVE_PRM_TEMPORAL_VALID, 0);
    EXPECT_EQ(map.cells[0].temporal_risk, 0);
    EXPECT_NE(map.summary.valid_axes & (1u << SVT_AV1_ARCHIVE_PRM_AXIS_TEMPORAL), 0);

    svt_av1_archive_prm_history_deinit(&history);
    EXPECT_EQ(history, nullptr);
    destroy_map(&map);
    EB_DELETE(source);
}

TEST(ArchivePrmTemporalTest, LargeSourceChangeRaisesTemporalResidual) {
    EbPictureBufferDesc* source = nullptr;
    ASSERT_EQ(create_test_picture(&source, EB_EIGHT_BIT, false), EB_ErrorNone);
    ASSERT_NE(source, nullptr);
    fill_luma(source, false, false);

    SvtAv1ArchivePrmMap map = {};
    void* history = nullptr;
    ASSERT_EQ(svt_av1_archive_prm_analyze(source, &map), EB_ErrorNone);
    ASSERT_EQ(svt_av1_archive_prm_analyze_temporal(source, &map, &history, 20), EB_ErrorNone);

    fill_luma(source, true, false);
    ASSERT_EQ(svt_av1_archive_prm_analyze(source, &map), EB_ErrorNone);
    ASSERT_EQ(svt_av1_archive_prm_analyze_temporal(source, &map, &history, 21), EB_ErrorNone);
    EXPECT_NE(map.cells[0].valid_features & SVT_AV1_ARCHIVE_PRM_TEMPORAL_VALID, 0);
    EXPECT_GT(map.cells[0].temporal_risk, 0);
    EXPECT_NE(map.summary.valid_axes & (1u << SVT_AV1_ARCHIVE_PRM_AXIS_TEMPORAL), 0);

    svt_av1_archive_prm_history_deinit(&history);
    destroy_map(&map);
    EB_DELETE(source);
}

TEST(ArchivePrmTemporalTest, LocalBlockMatchCompensatesSmallTranslation) {
    EbPictureBufferDesc* source = nullptr;
    ASSERT_EQ(create_test_picture(&source, EB_EIGHT_BIT, false), EB_ErrorNone);
    ASSERT_NE(source, nullptr);
    fill_shifted_texture(source, 0);

    SvtAv1ArchivePrmMap map = {};
    void* history = nullptr;
    ASSERT_EQ(svt_av1_archive_prm_analyze(source, &map), EB_ErrorNone);
    ASSERT_EQ(svt_av1_archive_prm_analyze_temporal(source, &map, &history, 40), EB_ErrorNone);

    fill_shifted_texture(source, 2);
    ASSERT_EQ(svt_av1_archive_prm_analyze(source, &map), EB_ErrorNone);
    ASSERT_EQ(svt_av1_archive_prm_analyze_temporal(source, &map, &history, 41), EB_ErrorNone);
    ASSERT_EQ(map.columns, 2);
    EXPECT_EQ(map.cells[1].temporal_risk, 0);

    svt_av1_archive_prm_history_deinit(&history);
    destroy_map(&map);
    EB_DELETE(source);
}

TEST(ArchivePrmTemporalTest, OutOfOrderPictureNumbersNeverMarkTemporalRiskValid) {
    EbPictureBufferDesc* source = nullptr;
    ASSERT_EQ(create_test_picture(&source, EB_EIGHT_BIT, false), EB_ErrorNone);
    ASSERT_NE(source, nullptr);
    fill_luma(source, false, false);

    const SvtAv1ArchivePrmMetadata studio = {EB_CR_STUDIO_RANGE, false};
    SvtAv1ArchivePrmMap map = {};
    void* history = nullptr;

    ASSERT_EQ(svt_av1_archive_prm_analyze_with_metadata(source, &studio, &map), EB_ErrorNone);
    ASSERT_EQ(svt_av1_archive_prm_analyze_temporal_with_metadata(source, &map, &history, 10, &studio), EB_ErrorNone);
    ASSERT_EQ(svt_av1_archive_prm_analyze_with_metadata(source, &studio, &map), EB_ErrorNone);
    ASSERT_EQ(svt_av1_archive_prm_analyze_temporal_with_metadata(source, &map, &history, 12, &studio), EB_ErrorNone);
    ASSERT_EQ(svt_av1_archive_prm_analyze_with_metadata(source, &studio, &map), EB_ErrorNone);
    ASSERT_EQ(svt_av1_archive_prm_analyze_temporal_with_metadata(source, &map, &history, 11, &studio), EB_ErrorNone);
    EXPECT_EQ(map.cells[0].valid_features & SVT_AV1_ARCHIVE_PRM_TEMPORAL_VALID, 0);

    ASSERT_EQ(svt_av1_archive_prm_analyze_with_metadata(source, &studio, &map), EB_ErrorNone);
    ASSERT_EQ(svt_av1_archive_prm_analyze_temporal_with_metadata(source, &map, &history, 13, &studio), EB_ErrorNone);
    EXPECT_EQ(map.cells[0].valid_features & SVT_AV1_ARCHIVE_PRM_TEMPORAL_VALID, 0);

    svt_av1_archive_prm_history_deinit(&history);
    destroy_map(&map);
    EB_DELETE(source);
}

TEST(ArchivePrmTemporalTest, SplitTenBitTemporalHistoryUsesNativeDepthSamples) {
    EbPictureBufferDesc* source = nullptr;
    ASSERT_EQ(create_test_picture(&source, EB_TEN_BIT, true), EB_ErrorNone);
    ASSERT_NE(source, nullptr);
    fill_luma(source, false, false);

    SvtAv1ArchivePrmMap map = {};
    void* history = nullptr;
    ASSERT_EQ(svt_av1_archive_prm_analyze(source, &map), EB_ErrorNone);
    ASSERT_EQ(svt_av1_archive_prm_analyze_temporal(source, &map, &history, 50), EB_ErrorNone);

    ASSERT_EQ(svt_av1_archive_prm_analyze(source, &map), EB_ErrorNone);
    ASSERT_EQ(svt_av1_archive_prm_analyze_temporal(source, &map, &history, 51), EB_ErrorNone);
    EXPECT_EQ(map.cells[0].temporal_risk, 0);
    EXPECT_NE(map.cells[0].valid_features & SVT_AV1_ARCHIVE_PRM_TEMPORAL_VALID, 0);

    svt_av1_archive_prm_history_deinit(&history);
    destroy_map(&map);
    EB_DELETE(source);
}

TEST(ArchivePrmTemporalTest, ResolutionChangeReprimesHistory) {
    EbPictureBufferDesc* source = nullptr;
    ASSERT_EQ(create_test_picture(&source, EB_EIGHT_BIT, false), EB_ErrorNone);
    ASSERT_NE(source, nullptr);
    fill_luma(source, false, false);

    SvtAv1ArchivePrmMap map = {};
    void* history = nullptr;
    ASSERT_EQ(svt_av1_archive_prm_analyze(source, &map), EB_ErrorNone);
    ASSERT_EQ(svt_av1_archive_prm_analyze_temporal(source, &map, &history, 60), EB_ErrorNone);

    // The backing allocation remains large enough; the visible frame geometry changes.
    source->width = 16;
    source->height = 16;
    ASSERT_EQ(svt_av1_archive_prm_analyze(source, &map), EB_ErrorNone);
    ASSERT_EQ(map.cell_count, 1u);
    ASSERT_EQ(svt_av1_archive_prm_analyze_temporal(source, &map, &history, 61), EB_ErrorNone);
    EXPECT_EQ(map.cells[0].valid_features & SVT_AV1_ARCHIVE_PRM_TEMPORAL_VALID, 0);

    ASSERT_EQ(svt_av1_archive_prm_analyze(source, &map), EB_ErrorNone);
    ASSERT_EQ(svt_av1_archive_prm_analyze_temporal(source, &map, &history, 62), EB_ErrorNone);
    EXPECT_NE(map.cells[0].valid_features & SVT_AV1_ARCHIVE_PRM_TEMPORAL_VALID, 0);

    svt_av1_archive_prm_history_deinit(&history);
    destroy_map(&map);
    EB_DELETE(source);
}

TEST(ArchivePrmTemporalTest, PictureNumberGapReprimesHistoryWithoutInventingRisk) {
    EbPictureBufferDesc* source = nullptr;
    ASSERT_EQ(create_test_picture(&source, EB_EIGHT_BIT, false), EB_ErrorNone);
    ASSERT_NE(source, nullptr);
    fill_luma(source, false, false);

    SvtAv1ArchivePrmMap map = {};
    void* history = nullptr;
    ASSERT_EQ(svt_av1_archive_prm_analyze(source, &map), EB_ErrorNone);
    ASSERT_EQ(svt_av1_archive_prm_analyze_temporal(source, &map, &history, 30), EB_ErrorNone);

    fill_luma(source, true, false);
    ASSERT_EQ(svt_av1_archive_prm_analyze(source, &map), EB_ErrorNone);
    ASSERT_EQ(svt_av1_archive_prm_analyze_temporal(source, &map, &history, 32), EB_ErrorNone);
    EXPECT_EQ(map.cells[0].valid_features & SVT_AV1_ARCHIVE_PRM_TEMPORAL_VALID, 0);
    EXPECT_EQ(map.summary.valid_axes & (1u << SVT_AV1_ARCHIVE_PRM_AXIS_TEMPORAL), 0);

    ASSERT_EQ(svt_av1_archive_prm_analyze(source, &map), EB_ErrorNone);
    ASSERT_EQ(svt_av1_archive_prm_analyze_temporal(source, &map, &history, 33), EB_ErrorNone);
    EXPECT_NE(map.cells[0].valid_features & SVT_AV1_ARCHIVE_PRM_TEMPORAL_VALID, 0);

    svt_av1_archive_prm_history_deinit(&history);
    destroy_map(&map);
    EB_DELETE(source);
}

TEST(ArchivePrmColorRangeTest, NormalizesLumaUsingExplicitStudioAndFullRanges) {
    EbPictureBufferDesc* source = nullptr;
    ASSERT_EQ(create_test_picture(&source, EB_EIGHT_BIT, false), EB_ErrorNone);
    ASSERT_NE(source, nullptr);
    fill_luma(source, false, false);

    const SvtAv1ArchivePrmMetadata studio = {EB_CR_STUDIO_RANGE, true};
    const SvtAv1ArchivePrmMetadata full = {EB_CR_FULL_RANGE, true};
    SvtAv1ArchivePrmMap studio_map = {};
    SvtAv1ArchivePrmMap full_map = {};

    ASSERT_EQ(svt_av1_archive_prm_analyze_with_metadata(source, &studio, &studio_map), EB_ErrorNone);
    ASSERT_EQ(svt_av1_archive_prm_analyze_with_metadata(source, &full, &full_map), EB_ErrorNone);

    EXPECT_EQ(studio_map.cells[0].mean_luma, 64);
    EXPECT_EQ(full_map.cells[0].mean_luma, 64);
    EXPECT_EQ(studio_map.cells[0].normalized_mean_luma, 56);
    EXPECT_EQ(full_map.cells[0].normalized_mean_luma, 64);
    EXPECT_EQ(studio_map.cells[0].confidence, 255);
    EXPECT_EQ(studio_map.source_color_range, EB_CR_STUDIO_RANGE);
    EXPECT_EQ(full_map.source_color_range, EB_CR_FULL_RANGE);

    SvtAv1ArchivePrmMap implicit_map = {};
    ASSERT_EQ(svt_av1_archive_prm_analyze(source, &implicit_map), EB_ErrorNone);
    EXPECT_EQ(implicit_map.cells[0].normalized_mean_luma, 56);
    EXPECT_EQ(implicit_map.cells[0].confidence, 255);
    EXPECT_EQ(implicit_map.color_range_provided, 0);

    destroy_map(&studio_map);
    destroy_map(&full_map);
    destroy_map(&implicit_map);
    EB_DELETE(source);
}

TEST(ArchivePrmColorRangeTest, LowerLumaPercentileCanBeExactlyBlack) {
    EbPictureBufferDesc* source = nullptr;
    ASSERT_EQ(create_test_picture(&source, EB_EIGHT_BIT, false), EB_ErrorNone);
    ASSERT_NE(source, nullptr);
    fill_luma(source, false, false);
    std::memset(source->y_buffer, 0, (size_t)source->y_stride * source->height);

    const SvtAv1ArchivePrmMetadata studio = {EB_CR_STUDIO_RANGE, true};
    SvtAv1ArchivePrmMap map = {};
    ASSERT_EQ(svt_av1_archive_prm_analyze_with_metadata(source, &studio, &map), EB_ErrorNone);
    EXPECT_EQ(map.cells[0].p10_luma, 0);
    EXPECT_EQ(map.cells[0].dark_pixel_fraction, 255);
    EXPECT_EQ(map.cells[0].shadow_gradient, 0);
    EXPECT_EQ(map.cells[0].shadow_risk, 0);

    destroy_map(&map);
    EB_DELETE(source);
}

TEST(ArchivePrmColorRangeTest, DetectsSparseDarkDetailAfterRangeNormalization) {
    EbPictureBufferDesc* source = nullptr;
    ASSERT_EQ(create_test_picture(&source, EB_EIGHT_BIT, false), EB_ErrorNone);
    ASSERT_NE(source, nullptr);

    for (uint32_t y = 0; y < source->height; ++y) {
        for (uint32_t x = 0; x < source->width; ++x) {
            source->y_buffer[(size_t)y * source->y_stride + x] =
                (x < 4 && y < 16) ? static_cast<uint8_t>(24 + (x & 1)) : 220;
        }
    }

    const SvtAv1ArchivePrmMetadata studio = {EB_CR_STUDIO_RANGE, true};
    const SvtAv1ArchivePrmMetadata full = {EB_CR_FULL_RANGE, true};
    SvtAv1ArchivePrmMap studio_map = {};
    SvtAv1ArchivePrmMap full_map = {};

    ASSERT_EQ(svt_av1_archive_prm_analyze_with_metadata(source, &studio, &studio_map), EB_ErrorNone);
    ASSERT_EQ(svt_av1_archive_prm_analyze_with_metadata(source, &full, &full_map), EB_ErrorNone);
    EXPECT_LT(studio_map.cells[0].p10_luma, 96);
    EXPECT_GT(studio_map.cells[0].dark_pixel_fraction, 0);
    EXPECT_GT(studio_map.cells[0].shadow_gradient, 0);
    EXPECT_GT(studio_map.cells[0].shadow_risk, 0);
    EXPECT_GT(full_map.cells[0].shadow_risk, 0);

    destroy_map(&studio_map);
    destroy_map(&full_map);
    EB_DELETE(source);
}

TEST(ArchivePrmColorRangeTest, RangeChangeReprimesTemporalHistory) {
    EbPictureBufferDesc* source = nullptr;
    ASSERT_EQ(create_test_picture(&source, EB_EIGHT_BIT, false), EB_ErrorNone);
    ASSERT_NE(source, nullptr);
    fill_luma(source, false, false);

    const SvtAv1ArchivePrmMetadata studio = {EB_CR_STUDIO_RANGE, true};
    const SvtAv1ArchivePrmMetadata full = {EB_CR_FULL_RANGE, true};
    SvtAv1ArchivePrmMap map = {};
    void* history = nullptr;

    ASSERT_EQ(svt_av1_archive_prm_analyze_with_metadata(source, &studio, &map), EB_ErrorNone);
    ASSERT_EQ(svt_av1_archive_prm_analyze_temporal_with_metadata(
        source, &map, &history, 70, &studio), EB_ErrorNone);

    ASSERT_EQ(svt_av1_archive_prm_analyze_with_metadata(source, &full, &map), EB_ErrorNone);
    ASSERT_EQ(svt_av1_archive_prm_analyze_temporal_with_metadata(
        source, &map, &history, 71, &full), EB_ErrorNone);
    EXPECT_EQ(map.cells[0].valid_features & SVT_AV1_ARCHIVE_PRM_TEMPORAL_VALID, 0);

    ASSERT_EQ(svt_av1_archive_prm_analyze_with_metadata(source, &full, &map), EB_ErrorNone);
    ASSERT_EQ(svt_av1_archive_prm_analyze_temporal_with_metadata(
        source, &map, &history, 72, &full), EB_ErrorNone);
    EXPECT_NE(map.cells[0].valid_features & SVT_AV1_ARCHIVE_PRM_TEMPORAL_VALID, 0);

    svt_av1_archive_prm_history_deinit(&history);
    destroy_map(&map);
    EB_DELETE(source);
}

TEST(ArchivePrmBoundaryTest, EdgeAndLaplacianSurviveExactCellBoundary) {
    EbPictureBufferDesc* source = nullptr;
    ASSERT_EQ(create_test_picture(&source, EB_EIGHT_BIT, false), EB_ErrorNone);
    ASSERT_NE(source, nullptr);

    for (uint32_t y = 0; y < source->height; ++y) {
        for (uint32_t x = 0; x < source->width; ++x) {
            source->y_buffer[(size_t)y * source->y_stride + x] = x < 16 ? 0 : 255;
        }
    }

    const SvtAv1ArchivePrmMetadata studio = {EB_CR_STUDIO_RANGE, true};
    SvtAv1ArchivePrmMap map = {};
    ASSERT_EQ(svt_av1_archive_prm_analyze_with_metadata(source, &studio, &map), EB_ErrorNone);
    ASSERT_EQ(map.columns, 2);
    ASSERT_EQ(map.rows, 2);

    // Cell 0 owns the horizontal gradient crossing its right edge.
    EXPECT_GT(map.cells[0].edge_risk, 0);
    // Cell 1's first column sees the left neighbor across the cell boundary.
    EXPECT_GT(map.cells[1].texture_risk, 0);

    destroy_map(&map);
    EB_DELETE(source);
}

TEST(ArchivePrmTest, ReusesCellStorageForSameGeometry) {
    EbPictureBufferDesc* source = nullptr;
    ASSERT_EQ(create_test_picture(&source, EB_EIGHT_BIT, false), EB_ErrorNone);
    ASSERT_NE(source, nullptr);
    fill_luma(source, false, false);
    SvtAv1ArchivePrmMap map = {};
    ASSERT_EQ(svt_av1_archive_prm_analyze(source, &map), EB_ErrorNone);
    SvtAv1ArchivePrmCell* const first_allocation = map.cells;
    fill_luma(source, true, false);
    ASSERT_EQ(svt_av1_archive_prm_analyze(source, &map), EB_ErrorNone);
    EXPECT_EQ(map.cells, first_allocation);
    EXPECT_GT(map.cells[0].texture_risk, 0);
    destroy_map(&map);
    EB_DELETE(source);
}
