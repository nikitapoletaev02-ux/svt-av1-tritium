/*
 * Copyright (c) 2026 SVT-AV1-Tritium contributors.
 *
 * This source code is subject to the terms of the BSD 2 Clause License and
 * the Alliance for Open Media Patent License 1.0.
 */

#include <cstdint>

#include "archive_prm.h"
#include "gtest/gtest.h"
#include "object.h"

namespace {

EbErrorType create_sensitivity_picture(EbPictureBufferDesc** picture, uint16_t width, uint16_t height) {
    EbPictureBufferDescInitData init_data = {};
    init_data.max_width = width;
    init_data.max_height = height;
    init_data.bit_depth = EB_EIGHT_BIT;
    init_data.color_format = EB_YUV420;
    init_data.buffer_enable_mask = PICTURE_BUFFER_DESC_FULL_MASK;
    init_data.border = 0;
    init_data.split_mode = false;
    EB_NEW(*picture, svt_picture_buffer_desc_ctor, (EbPtr)&init_data);
    return EB_ErrorNone;
}

void fill_flat_luma(EbPictureBufferDesc* picture, uint8_t value) {
    for (uint32_t y = 0; y < picture->height; ++y) {
        for (uint32_t x = 0; x < picture->width; ++x) {
            picture->y_buffer[(size_t)y * picture->y_stride + x] = value;
        }
    }
}

void fill_checkerboard(EbPictureBufferDesc* picture) {
    for (uint32_t y = 0; y < picture->height; ++y) {
        for (uint32_t x = 0; x < picture->width; ++x) {
            picture->y_buffer[(size_t)y * picture->y_stride + x] =
                ((x + y) & 1) ? 224 : 32;
        }
    }
}

void fill_smooth_gradient(EbPictureBufferDesc* picture, bool banded) {
    for (uint32_t y = 0; y < picture->height; ++y) {
        for (uint32_t x = 0; x < picture->width; ++x) {
            const uint32_t smooth = 24 + 3 * x;
            const uint32_t value = banded ? (smooth / 8) * 8 : smooth;
            picture->y_buffer[(size_t)y * picture->y_stride + x] = (uint8_t)value;
        }
    }
}

void fill_chroma_checker(EbPictureBufferDesc* picture, bool detailed) {
    for (uint32_t plane = 1; plane <= 2; ++plane) {
        uint8_t* buffer = picture->buffer[plane];
        const uint32_t stride = picture->stride[plane];
        const uint32_t width = picture->width / 2;
        const uint32_t height = picture->height / 2;
        for (uint32_t y = 0; y < height; ++y) {
            for (uint32_t x = 0; x < width; ++x) {
                buffer[(size_t)y * stride + x] =
                    detailed ? (((x + y) & 1) ? 224 : 32) : 128;
            }
        }
    }
}

void fill_uniform_chroma(EbPictureBufferDesc* picture, uint8_t u_value, uint8_t v_value) {
    const uint32_t width = picture->width / 2;
    const uint32_t height = picture->height / 2;
    for (uint32_t y = 0; y < height; ++y) {
        for (uint32_t x = 0; x < width; ++x) {
            picture->u_buffer[(size_t)y * picture->u_stride + x] = u_value;
            picture->v_buffer[(size_t)y * picture->v_stride + x] = v_value;
        }
    }
}


SvtAv1ArchivePrmSummary analyze(EbPictureBufferDesc* picture) {
    const SvtAv1ArchivePrmMetadata studio = {EB_CR_STUDIO_RANGE, true};
    SvtAv1ArchivePrmMap map = {};
    const EbErrorType error = svt_av1_archive_prm_analyze_with_metadata(picture, &studio, &map);
    EXPECT_EQ(error, EB_ErrorNone);
    const SvtAv1ArchivePrmSummary summary = map.summary;
    svt_av1_archive_prm_deinit(&map);
    return summary;
}

void destroy_picture(EbPictureBufferDesc*& picture) {
    EB_DELETE(picture);
}

} // namespace

/*
 * These are deterministic feature-sensitivity checks, not human-quality
 * thresholds. The expected direction is tested; no numeric risk cutoff is
 * calibrated or used for encoder decisions.
 */
TEST(ArchivePrmSensitivityTest, RemovingHighFrequencyTextureReducesTextureAndEdgeAxes) {
    EbPictureBufferDesc* source = nullptr;
    EbPictureBufferDesc* degraded = nullptr;
    ASSERT_EQ(create_sensitivity_picture(&source, 32, 32), EB_ErrorNone);
    ASSERT_EQ(create_sensitivity_picture(&degraded, 32, 32), EB_ErrorNone);
    ASSERT_NE(source, nullptr);
    ASSERT_NE(degraded, nullptr);

    fill_checkerboard(source);
    fill_flat_luma(degraded, 128);

    const SvtAv1ArchivePrmSummary source_summary = analyze(source);
    const SvtAv1ArchivePrmSummary degraded_summary = analyze(degraded);
    EXPECT_GT(source_summary.axis[SVT_AV1_ARCHIVE_PRM_AXIS_TEXTURE].mean_risk,
              degraded_summary.axis[SVT_AV1_ARCHIVE_PRM_AXIS_TEXTURE].mean_risk);
    EXPECT_GT(source_summary.axis[SVT_AV1_ARCHIVE_PRM_AXIS_EDGE].mean_risk,
              degraded_summary.axis[SVT_AV1_ARCHIVE_PRM_AXIS_EDGE].mean_risk);

    destroy_picture(source);
    destroy_picture(degraded);
}

TEST(ArchivePrmSensitivityTest, QuantizedShadowGradientRaisesTextureResponse) {
    EbPictureBufferDesc* source = nullptr;
    EbPictureBufferDesc* banded = nullptr;
    ASSERT_EQ(create_sensitivity_picture(&source, 16, 16), EB_ErrorNone);
    ASSERT_EQ(create_sensitivity_picture(&banded, 16, 16), EB_ErrorNone);
    ASSERT_NE(source, nullptr);
    ASSERT_NE(banded, nullptr);

    fill_smooth_gradient(source, false);
    fill_smooth_gradient(banded, true);

    const SvtAv1ArchivePrmSummary source_summary = analyze(source);
    const SvtAv1ArchivePrmSummary banded_summary = analyze(banded);
    EXPECT_GT(banded_summary.axis[SVT_AV1_ARCHIVE_PRM_AXIS_TEXTURE].mean_risk,
              source_summary.axis[SVT_AV1_ARCHIVE_PRM_AXIS_TEXTURE].mean_risk);
    EXPECT_GT(source_summary.axis[SVT_AV1_ARCHIVE_PRM_AXIS_SHADOW].mean_risk, 0u);
    EXPECT_GT(banded_summary.axis[SVT_AV1_ARCHIVE_PRM_AXIS_SHADOW].mean_risk, 0u);

    destroy_picture(source);
    destroy_picture(banded);
}

TEST(ArchivePrmSensitivityTest, UniformSaturatedChromaHasRiskWithoutSpatialVariance) {
    EbPictureBufferDesc* saturated = nullptr;
    EbPictureBufferDesc* neutral = nullptr;
    ASSERT_EQ(create_sensitivity_picture(&saturated, 16, 16), EB_ErrorNone);
    ASSERT_EQ(create_sensitivity_picture(&neutral, 16, 16), EB_ErrorNone);
    ASSERT_NE(saturated, nullptr);
    ASSERT_NE(neutral, nullptr);

    fill_flat_luma(saturated, 96);
    fill_flat_luma(neutral, 96);
    fill_uniform_chroma(saturated, 224, 128);
    fill_uniform_chroma(neutral, 128, 128);

    const SvtAv1ArchivePrmSummary saturated_summary = analyze(saturated);
    const SvtAv1ArchivePrmSummary neutral_summary = analyze(neutral);
    EXPECT_GT(saturated_summary.axis[SVT_AV1_ARCHIVE_PRM_AXIS_CHROMA].mean_risk,
              neutral_summary.axis[SVT_AV1_ARCHIVE_PRM_AXIS_CHROMA].mean_risk);
    EXPECT_EQ(saturated_summary.axis[SVT_AV1_ARCHIVE_PRM_AXIS_CHROMA].mean_risk, 109);
    EXPECT_EQ(neutral_summary.axis[SVT_AV1_ARCHIVE_PRM_AXIS_CHROMA].mean_risk, 0);

    destroy_picture(saturated);
    destroy_picture(neutral);
}

TEST(ArchivePrmSensitivityTest, ChromaGradientAcrossCellBoundaryIsRetained) {
    EbPictureBufferDesc* source = nullptr;
    ASSERT_EQ(create_sensitivity_picture(&source, 32, 32), EB_ErrorNone);
    ASSERT_NE(source, nullptr);
    fill_flat_luma(source, 96);
    fill_uniform_chroma(source, 128, 128);

    // Chroma width is 16 samples; the U transition lands on the 8-sample
    // boundary corresponding to the 16-pixel PRM cell grid.
    for (uint32_t y = 0; y < source->height / 2; ++y) {
        for (uint32_t x = 0; x < source->width / 2; ++x) {
            source->u_buffer[(size_t)y * source->u_stride + x] = x < 8 ? 32 : 224;
        }
    }

    const SvtAv1ArchivePrmMetadata studio = {EB_CR_STUDIO_RANGE, true};
    SvtAv1ArchivePrmMap map = {};
    ASSERT_EQ(svt_av1_archive_prm_analyze_with_metadata(source, &studio, &map), EB_ErrorNone);
    ASSERT_EQ(map.columns, 2);
    EXPECT_GT(map.cells[0].mean_abs_chroma_gradient, 0);
    EXPECT_GT(map.cells[0].chroma_risk, 0);

    svt_av1_archive_prm_deinit(&map);
    destroy_picture(source);
}

TEST(ArchivePrmSensitivityTest, ChromaSmoothingReducesChromaVarianceRisk) {
    EbPictureBufferDesc* source = nullptr;
    EbPictureBufferDesc* degraded = nullptr;
    ASSERT_EQ(create_sensitivity_picture(&source, 32, 32), EB_ErrorNone);
    ASSERT_EQ(create_sensitivity_picture(&degraded, 32, 32), EB_ErrorNone);
    ASSERT_NE(source, nullptr);
    ASSERT_NE(degraded, nullptr);

    fill_flat_luma(source, 96);
    fill_flat_luma(degraded, 96);
    fill_chroma_checker(source, true);
    fill_chroma_checker(degraded, false);

    const SvtAv1ArchivePrmSummary source_summary = analyze(source);
    const SvtAv1ArchivePrmSummary degraded_summary = analyze(degraded);
    EXPECT_GT(source_summary.axis[SVT_AV1_ARCHIVE_PRM_AXIS_CHROMA].mean_risk,
              degraded_summary.axis[SVT_AV1_ARCHIVE_PRM_AXIS_CHROMA].mean_risk);
    EXPECT_EQ(degraded_summary.axis[SVT_AV1_ARCHIVE_PRM_AXIS_CHROMA].mean_risk, 0);

    destroy_picture(source);
    destroy_picture(degraded);
}
