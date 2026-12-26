/*
 * Copyright (c) 2026 SVT-AV1-Tritium contributors.
 *
 * This source code is subject to the terms of the BSD 2 Clause License and
 * the Alliance for Open Media Patent License 1.0.
 */

#ifndef SVT_AV1_ARCHIVE_PRM_H
#define SVT_AV1_ARCHIVE_PRM_H

#include <stdint.h>

#include "pic_buffer_desc.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SVT_AV1_ARCHIVE_PRM_CELL_SIZE 16

enum SvtAv1ArchivePrmFeatureFlags {
    SVT_AV1_ARCHIVE_PRM_LUMA_VALID    = 1u << 0,
    SVT_AV1_ARCHIVE_PRM_EDGE_VALID    = 1u << 1,
    SVT_AV1_ARCHIVE_PRM_TEXTURE_VALID = 1u << 2,
    SVT_AV1_ARCHIVE_PRM_CHROMA_VALID  = 1u << 3,
    /* Temporal risk is intentionally not marked valid by a single-frame pass. */
    SVT_AV1_ARCHIVE_PRM_TEMPORAL_VALID = 1u << 4,
    SVT_AV1_ARCHIVE_PRM_SHADOW_VALID   = 1u << 5
};

/*
 * Raw source statistics and provisional normalized risk indicators.
 * Risk thresholds are not perceptually calibrated and must not directly
 * drive quantizer decisions until subjective calibration and validation.
 */
typedef struct SvtAv1ArchivePrmCell {
    uint16_t mean_luma; /* raw input code values */
    uint16_t mean_abs_gradient;
    uint16_t mean_abs_laplacian;
    uint16_t mean_abs_chroma_gradient;
    uint16_t mean_abs_chroma_deviation;
    uint8_t  normalized_mean_luma; /* normalized to 0..255 active luma range */
    uint8_t  reserved0;
    uint32_t luma_variance;
    uint32_t chroma_variance;
    uint8_t  shadow_risk;
    uint8_t  texture_risk;
    uint8_t  edge_risk;
    uint8_t  chroma_risk;
    uint8_t  temporal_risk;
    uint8_t  confidence; /* geometric confidence from sample coverage only */
    uint8_t  valid_features;
    uint8_t  reserved;
    uint8_t  p10_luma;
    uint8_t  dark_pixel_fraction;
    uint8_t  shadow_gradient;
} SvtAv1ArchivePrmCell;

typedef enum SvtAv1ArchivePrmAxis {
    SVT_AV1_ARCHIVE_PRM_AXIS_SHADOW = 0,
    SVT_AV1_ARCHIVE_PRM_AXIS_TEXTURE,
    SVT_AV1_ARCHIVE_PRM_AXIS_EDGE,
    SVT_AV1_ARCHIVE_PRM_AXIS_CHROMA,
    SVT_AV1_ARCHIVE_PRM_AXIS_TEMPORAL,
    SVT_AV1_ARCHIVE_PRM_AXIS_COUNT
} SvtAv1ArchivePrmAxis;

/*
 * A dimension-specific frame summary. Percentiles are computed over valid
 * spatial cells only. tail_count_above_p99 counts cells strictly above p99;
 * max_value_count preserves the multiplicity of the most extreme value.
 */
typedef struct SvtAv1ArchivePrmAxisSummary {
    uint32_t valid_cell_count;
    uint32_t tail_count_above_p99;
    uint32_t max_value_count;
    uint8_t  mean_risk;
    uint8_t  p95;
    uint8_t  p99;
    uint8_t  p999;
    uint8_t  max_risk;
    uint8_t  reserved[3];
} SvtAv1ArchivePrmAxisSummary;

typedef struct SvtAv1ArchivePrmSummary {
    uint8_t valid_axes;
    uint8_t reserved[3];
    SvtAv1ArchivePrmAxisSummary axis[SVT_AV1_ARCHIVE_PRM_AXIS_COUNT];
} SvtAv1ArchivePrmSummary;

typedef struct SvtAv1ArchivePrmMap {
    uint16_t cell_size;
    uint16_t columns;
    uint16_t rows;
    uint16_t reserved;
    uint32_t cell_count;
    uint8_t  source_color_range;
    uint8_t  color_range_provided;
    uint16_t reserved_range;
    SvtAv1ArchivePrmCell* cells;
    SvtAv1ArchivePrmSummary summary;
} SvtAv1ArchivePrmMap;

typedef struct SvtAv1ArchivePrmMetadata {
    EbColorRange color_range;
    bool color_range_provided;
} SvtAv1ArchivePrmMetadata;

/*
 * Quarter-resolution native-depth luma retained per PCS for ordered temporal
 * analysis. It stores about W*H/4 uint16 samples, or one quarter of a
 * full-resolution 16-bit luma plane's storage.
 * A full immutable YUV source snapshot is separate and only retained when
 * archive_quality_preserve_source is enabled.
 */
typedef struct SvtAv1ArchivePrmTemporalSamples {
    uint16_t* samples;
    uint32_t  source_width;
    uint32_t  source_height;
    uint32_t  sample_width;
    uint32_t  sample_height;
    uint8_t   bit_depth;
    uint8_t   color_range;
    uint8_t   color_range_provided;
    uint8_t   reserved;
} SvtAv1ArchivePrmTemporalSamples;

/*
 * Add a compact local block-matched temporal residual proxy to a spatial map.
 * This does not use AV1 motion vectors and is not a validated motion model.
 * The opaque history object is owned by EncodeContext. Non-consecutive frames
 * or changes in layout re-prime history but leave temporal risk invalid.
 */
EbErrorType svt_av1_archive_prm_prepare_temporal_samples(
    const EbPictureBufferDesc* source, const SvtAv1ArchivePrmMetadata* metadata,
    SvtAv1ArchivePrmTemporalSamples* samples);
void svt_av1_archive_prm_temporal_samples_deinit(SvtAv1ArchivePrmTemporalSamples* samples);
EbErrorType svt_av1_archive_prm_analyze_temporal_samples_with_metadata(
    const SvtAv1ArchivePrmTemporalSamples* samples, SvtAv1ArchivePrmMap* risk_map,
    void** history, uint64_t picture_number, const SvtAv1ArchivePrmMetadata* metadata);
EbErrorType svt_av1_archive_prm_analyze_temporal_with_metadata(
    const EbPictureBufferDesc* source, SvtAv1ArchivePrmMap* risk_map, void** history,
    uint64_t picture_number, const SvtAv1ArchivePrmMetadata* metadata);
EbErrorType svt_av1_archive_prm_analyze_temporal(const EbPictureBufferDesc* source,
                                                 SvtAv1ArchivePrmMap* risk_map,
                                                 void** history,
                                                 uint64_t picture_number);
void svt_av1_archive_prm_history_deinit(void** history);

/*
 * Analyze a source frame into a 16x16 spatial risk map. For split HBD input,
 * this reconstructs native-depth samples before calculating statistics.
 * Temporal risk remains explicitly unavailable in this single-frame pass.
 */
EbErrorType svt_av1_archive_prm_analyze_with_metadata(
    const EbPictureBufferDesc* source, const SvtAv1ArchivePrmMetadata* metadata,
    SvtAv1ArchivePrmMap* risk_map);
EbErrorType svt_av1_archive_prm_analyze(const EbPictureBufferDesc* source,
                                        SvtAv1ArchivePrmMap* risk_map);
void svt_av1_archive_prm_summarize(const SvtAv1ArchivePrmMap* risk_map,
                                  SvtAv1ArchivePrmSummary* summary);
void svt_av1_archive_prm_deinit(SvtAv1ArchivePrmMap* risk_map);

#ifdef __cplusplus
}
#endif

#endif // SVT_AV1_ARCHIVE_PRM_H
