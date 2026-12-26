/*
 * Copyright (c) 2026 SVT-AV1-Tritium contributors.
 *
 * This source code is subject to the terms of the BSD 2 Clause License and
 * the Alliance for Open Media Patent License 1.0.
 */

#include <cstdint>
#include <cstring>

#include "archive_source.h"
#include "gtest/gtest.h"
#include "object.h"

namespace {

EbErrorType create_test_picture(EbPictureBufferDesc** picture, EbBitDepth bit_depth, bool split_mode,
                                 EbColorFormat color_format = EB_YUV420,
                                 uint16_t width = 18, uint16_t height = 14) {
    EbPictureBufferDescInitData init_data = {};
    init_data.max_width = width;
    init_data.max_height = height;
    init_data.bit_depth = bit_depth;
    init_data.color_format = color_format;
    init_data.buffer_enable_mask = PICTURE_BUFFER_DESC_FULL_MASK;
    init_data.border = 0;
    init_data.split_mode = split_mode;
    EB_NEW(*picture, svt_picture_buffer_desc_ctor, (EbPtr)&init_data);
    return EB_ErrorNone;
}

void fill_picture(EbPictureBufferDesc* picture) {
    const uint32_t ss_x = picture->color_format == EB_YUV444 ? 0 : 1;
    const uint32_t ss_y = picture->color_format >= EB_YUV422 ? 0 : 1;
    const size_t bytes_per_sample =
        (picture->bit_depth == EB_EIGHT_BIT || picture->buffer_bit_inc[0] != nullptr) ? 1 : 2;

    for (uint32_t plane = 0; plane < MAX_PLANES; ++plane) {
        if (!picture->buffer[plane]) {
            continue;
        }
        const uint32_t plane_ss_x = plane ? ss_x : 0;
        const uint32_t plane_ss_y = plane ? ss_y : 0;
        const uint32_t width = (picture->width + ((1u << plane_ss_x) - 1u)) >> plane_ss_x;
        const uint32_t height = (picture->height + ((1u << plane_ss_y) - 1u)) >> plane_ss_y;
        for (uint32_t y = 0; y < height; ++y) {
            uint8_t* row = picture->buffer[plane] + (size_t)y * picture->stride[plane] * bytes_per_sample;
            for (uint32_t x = 0; x < width * bytes_per_sample; ++x) {
                row[x] = static_cast<uint8_t>((plane * 47 + y * 13 + x * 7) & 0xff);
            }
        }
        if (picture->buffer_bit_inc[plane]) {
            const uint32_t bit_inc_stride = picture->stride_bit_inc[plane] >> 2;
            const size_t row_bytes = (width + 3u) / 4u;
            for (uint32_t y = 0; y < height; ++y) {
                uint8_t* row = picture->buffer_bit_inc[plane] + (size_t)y * bit_inc_stride;
                for (size_t x = 0; x < row_bytes; ++x) {
                    row[x] = static_cast<uint8_t>((plane * 29 + y * 11 + x * 3) & 0xff);
                }
            }
        }
    }
}

void expect_picture_equal(const EbPictureBufferDesc* a, const EbPictureBufferDesc* b) {
    const uint32_t ss_x = a->color_format == EB_YUV444 ? 0 : 1;
    const uint32_t ss_y = a->color_format >= EB_YUV422 ? 0 : 1;
    const size_t bytes_per_sample =
        (a->bit_depth == EB_EIGHT_BIT || a->buffer_bit_inc[0] != nullptr) ? 1 : 2;

    ASSERT_EQ(a->width, b->width);
    ASSERT_EQ(a->height, b->height);
    for (uint32_t plane = 0; plane < MAX_PLANES; ++plane) {
        if (!a->buffer[plane]) {
            EXPECT_EQ(b->buffer[plane], nullptr);
            continue;
        }
        const uint32_t plane_ss_x = plane ? ss_x : 0;
        const uint32_t plane_ss_y = plane ? ss_y : 0;
        const uint32_t width = (a->width + ((1u << plane_ss_x) - 1u)) >> plane_ss_x;
        const uint32_t height = (a->height + ((1u << plane_ss_y) - 1u)) >> plane_ss_y;
        for (uint32_t y = 0; y < height; ++y) {
            EXPECT_EQ(std::memcmp(a->buffer[plane] + (size_t)y * a->stride[plane] * bytes_per_sample,
                                  b->buffer[plane] + (size_t)y * b->stride[plane] * bytes_per_sample,
                                  (size_t)width * bytes_per_sample),
                      0);
        }
        if (a->buffer_bit_inc[plane]) {
            ASSERT_NE(b->buffer_bit_inc[plane], nullptr);
            const size_t row_bytes = (width + 3u) / 4u;
            const uint32_t a_stride = a->stride_bit_inc[plane] >> 2;
            const uint32_t b_stride = b->stride_bit_inc[plane] >> 2;
            for (uint32_t y = 0; y < height; ++y) {
                EXPECT_EQ(std::memcmp(a->buffer_bit_inc[plane] + (size_t)y * a_stride,
                                      b->buffer_bit_inc[plane] + (size_t)y * b_stride,
                                      row_bytes),
                          0);
            }
        }
    }
}

} // namespace

TEST(ArchiveSourceSnapshotTest, CopiesEveryPlaneAtEightBit) {
    EbPictureBufferDesc* source = nullptr;
    ASSERT_EQ(create_test_picture(&source, EB_EIGHT_BIT, false), EB_ErrorNone);
    ASSERT_NE(source, nullptr);
    fill_picture(source);

    EbPictureBufferDesc* snapshot = nullptr;
    ASSERT_EQ(svt_av1_archive_source_snapshot(source, &snapshot), EB_ErrorNone);
    ASSERT_NE(snapshot, nullptr);
    EXPECT_NE(snapshot, source);
    expect_picture_equal(source, snapshot);

    EB_DELETE(source);
    EB_DELETE(snapshot);
}

TEST(ArchiveSourceSnapshotTest, CopiesBaseAndBitIncrementPlanesAtTenBit) {
    EbPictureBufferDesc* source = nullptr;
    ASSERT_EQ(create_test_picture(&source, EB_TEN_BIT, true), EB_ErrorNone);
    ASSERT_NE(source, nullptr);
    fill_picture(source);

    EbPictureBufferDesc* snapshot = nullptr;
    ASSERT_EQ(svt_av1_archive_source_snapshot(source, &snapshot), EB_ErrorNone);
    ASSERT_NE(snapshot, nullptr);
    EXPECT_NE(snapshot, source);
    expect_picture_equal(source, snapshot);

    EB_DELETE(source);
    EB_DELETE(snapshot);
}


TEST(ArchiveSourceSnapshotTest, CopiesPackedTenBitPlanes) {
    EbPictureBufferDesc* source = nullptr;
    ASSERT_EQ(create_test_picture(&source, EB_TEN_BIT, false), EB_ErrorNone);
    ASSERT_NE(source, nullptr);
    fill_picture(source);

    EbPictureBufferDesc* snapshot = nullptr;
    ASSERT_EQ(svt_av1_archive_source_snapshot(source, &snapshot), EB_ErrorNone);
    ASSERT_NE(snapshot, nullptr);
    EXPECT_EQ(source->buffer_bit_inc[0], nullptr);
    EXPECT_NE(snapshot, source);
    expect_picture_equal(source, snapshot);

    EB_DELETE(source);
    EB_DELETE(snapshot);
}

TEST(ArchiveSourceSnapshotTest, CopiesOdd420SplitTenBitChromaEdges) {
    EbPictureBufferDesc* source = nullptr;
    ASSERT_EQ(create_test_picture(&source, EB_TEN_BIT, true, EB_YUV420, 19, 15), EB_ErrorNone);
    ASSERT_NE(source, nullptr);
    fill_picture(source);

    EbPictureBufferDesc* snapshot = nullptr;
    ASSERT_EQ(svt_av1_archive_source_snapshot(source, &snapshot), EB_ErrorNone);
    ASSERT_NE(snapshot, nullptr);
    EXPECT_EQ(snapshot->u_buffer[(size_t)7 * snapshot->u_stride + 9],
              source->u_buffer[(size_t)7 * source->u_stride + 9]);
    EXPECT_EQ(snapshot->v_buffer[(size_t)7 * snapshot->v_stride + 9],
              source->v_buffer[(size_t)7 * source->v_stride + 9]);
    EXPECT_EQ(snapshot->u_buffer_bit_inc[(size_t)7 * (snapshot->u_stride_bit_inc >> 2) + 2],
              source->u_buffer_bit_inc[(size_t)7 * (source->u_stride_bit_inc >> 2) + 2]);
    expect_picture_equal(source, snapshot);

    EB_DELETE(source);
    EB_DELETE(snapshot);
}

TEST(ArchiveSourceSnapshotTest, CopiesOdd422PackedTenBitChromaEdges) {
    EbPictureBufferDesc* source = nullptr;
    ASSERT_EQ(create_test_picture(&source, EB_TEN_BIT, false, EB_YUV422, 19, 15), EB_ErrorNone);
    ASSERT_NE(source, nullptr);
    fill_picture(source);

    EbPictureBufferDesc* snapshot = nullptr;
    ASSERT_EQ(svt_av1_archive_source_snapshot(source, &snapshot), EB_ErrorNone);
    ASSERT_NE(snapshot, nullptr);
    expect_picture_equal(source, snapshot);
    EXPECT_EQ(std::memcmp(snapshot->v_buffer + (size_t)14 * snapshot->v_stride,
                          source->v_buffer + (size_t)14 * source->v_stride,
                          (size_t)10 * 2), 0);

    EB_DELETE(source);
    EB_DELETE(snapshot);
}

TEST(ArchiveSourceSnapshotTest, CopiesOdd444EightBitLumaAndChromaEdges) {
    EbPictureBufferDesc* source = nullptr;
    ASSERT_EQ(create_test_picture(&source, EB_EIGHT_BIT, false, EB_YUV444, 19, 15), EB_ErrorNone);
    ASSERT_NE(source, nullptr);
    fill_picture(source);

    EbPictureBufferDesc* snapshot = nullptr;
    ASSERT_EQ(svt_av1_archive_source_snapshot(source, &snapshot), EB_ErrorNone);
    ASSERT_NE(snapshot, nullptr);
    expect_picture_equal(source, snapshot);
    EXPECT_EQ(snapshot->v_buffer[(size_t)14 * snapshot->v_stride + 18],
              source->v_buffer[(size_t)14 * source->v_stride + 18]);

    EB_DELETE(source);
    EB_DELETE(snapshot);
}

TEST(ArchiveSourceSnapshotTest, RefreshesExistingStorageWithoutAliasingSource) {
    EbPictureBufferDesc* source = nullptr;
    ASSERT_EQ(create_test_picture(&source, EB_EIGHT_BIT, false), EB_ErrorNone);
    ASSERT_NE(source, nullptr);
    fill_picture(source);

    EbPictureBufferDesc* snapshot = nullptr;
    ASSERT_EQ(svt_av1_archive_source_snapshot(source, &snapshot), EB_ErrorNone);
    ASSERT_NE(snapshot, nullptr);
    EbPictureBufferDesc* const first_allocation = snapshot;

    source->y_buffer[0] ^= 0xff;
    ASSERT_EQ(svt_av1_archive_source_snapshot(source, &snapshot), EB_ErrorNone);
    EXPECT_EQ(snapshot, first_allocation);
    EXPECT_EQ(snapshot->y_buffer[0], source->y_buffer[0]);
    EXPECT_NE(snapshot->y_buffer[0], 0);

    EB_DELETE(source);
    EB_DELETE(snapshot);
}
