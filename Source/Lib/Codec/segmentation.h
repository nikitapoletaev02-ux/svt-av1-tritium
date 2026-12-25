/*
* Copyright(c) 2019 Intel Corporation
* Copyright (c) 2016, Alliance for Open Media. All rights reserved
*
* This source code is subject to the terms of the BSD 2 Clause License and
* the Alliance for Open Media Patent License 1.0. If the BSD 2 Clause License
* was not distributed with this source code in the LICENSE file, you can
* obtain it at https://www.aomedia.org/license/software-license. If the Alliance for Open
* Media Patent License 1.0 was not distributed with this source code in the
* PATENTS file, you can obtain it at https://www.aomedia.org/license/patent-license.
*/

#ifndef SVT_AV1_EBSEGMENTATION_H
#define SVT_AV1_EBSEGMENTATION_H

#include "definitions.h"
#include "pcs.h"
#include "sequence_control_set.h"
#include "rc_process.h"
#include "utility.h"

/*
 * Select the segment that provides the strongest ROI protection.
 *
 * A lower ALT_Q delta means a lower effective Q-index and therefore stronger
 * protection. Segment IDs are deliberately not used as a proxy for quality:
 * their numeric ordering is an implementation detail of the ROI map encoder.
 *
 * MAX_SEGMENTS is the sentinel for "no segment selected yet".
 */
static INLINE uint8_t svt_aom_roi_map_choose_more_protective_segment_id(
    uint8_t current_segment_id, int16_t current_qp_delta,
    uint8_t candidate_segment_id, int16_t candidate_qp_delta) {
    if (candidate_segment_id >= MAX_SEGMENTS) {
        return current_segment_id;
    }
    if (current_segment_id >= MAX_SEGMENTS) {
        return candidate_segment_id;
    }
    if (candidate_qp_delta < current_qp_delta) {
        return candidate_segment_id;
    }
    if (candidate_qp_delta > current_qp_delta) {
        return current_segment_id;
    }
    return current_segment_id < candidate_segment_id ? current_segment_id : candidate_segment_id;
}

/*
 * Keep an ROI QP delta from producing qindex zero in any superblock that
 * contains this segment. min_base_qindex includes the frame base qindex as
 * well as the minimum effective superblock qindex for this segment.
 */
static INLINE int16_t svt_aom_roi_map_clamp_qp_delta(int16_t qp_delta, int min_base_qindex) {
    const int min_qp_delta = 1 - min_base_qindex;
    return qp_delta < min_qp_delta ? (int16_t)min_qp_delta : qp_delta;
}

void svt_aom_apply_segmentation_based_quantization(PictureControlSet* pcs, SuperBlock* sb_ptr, BlkStruct* blk_ptr,
                                                   const BlockSize bsize, const int org_x, const int org_y);

void svt_aom_setup_segmentation(PictureControlSet* pcs, SequenceControlSet* scs);

void svt_aom_finalize_roi_map_segmentation(PictureControlSet* pcs, SequenceControlSet* scs);

void find_segment_qps(SegmentationParams* segmentation_params, PictureControlSet* pcs);

void temporally_update_qps(int32_t* segment_qp_ptr, int32_t* prev_segment_qp_ptr, bool temporal_update);

void calculate_segmentation_data(SegmentationParams* segmentation_params);

#endif //SVT_AV1_EBSEGMENTATIONS_H
