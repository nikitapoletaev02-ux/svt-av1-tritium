/*
 * Copyright (c) 2026 SVT-AV1-Tritium contributors.
 *
 * This source code is subject to the terms of the BSD 2 Clause License and
 * the Alliance for Open Media Patent License 1.0.
 */

#ifndef SVT_AV1_ARCHIVE_SOURCE_H
#define SVT_AV1_ARCHIVE_SOURCE_H

#include "pic_buffer_desc.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Create or refresh an immutable, native-bit-depth copy of a source frame.
 * Existing storage is reused when its layout matches the source descriptor.
 */
EbErrorType svt_av1_archive_source_snapshot(const EbPictureBufferDesc* src,
                                            EbPictureBufferDesc** snapshot);

#ifdef __cplusplus
}
#endif

#endif // SVT_AV1_ARCHIVE_SOURCE_H
