# PRM calibration and sensitivity protocol

## Current status

The PRM is a diagnostic feature extractor. Its provisional risk mappings are **not** perceptual thresholds and do not control QP, lambda, partition search, CDEF, restoration, or recoding.

The unit tests in `ArchivePrmSensitivityTest.cc` provide deterministic feature-sensitivity checks for three controlled changes:

- removal of high-frequency luma texture;
- quantization of a smooth dark gradient into bands;
- smoothing of spatial chroma variation.

They verify the direction of response, not the point at which a human viewer notices a defect.

## Calibration stages

### 1. Freeze the measurement implementation

For each calibration run, record the repository commit, compiler/build flags, PRM schema version, cell size, bit depth, chroma format, color range, transfer/primaries/matrix metadata, and decoder version. Never compare results from different feature implementations as if they were one metric.

Keep source and decoded frames in their native code representation. Apply the same declared range normalization to both. Do not silently convert to 8-bit before feature extraction.

### 2. Build paired source/degradation material

Each item must contain an immutable source frame or sequence and one or more controlled degraded variants. Record the transformation and parameters, not just a subjective label.

The controlled set should include at least:

- shadow-gradient banding and near-black quantization;
- low-frequency blur and fine texture/grain removal;
- thin-line loss, edge displacement, and edge ringing;
- chroma smoothing, chroma boundary shifts, loss of saturated chroma excursions, and color bias;
- temporal flicker, frame blending, motion smearing, and detail loss around occlusion;

The current chroma feature vector retains separate raw chroma variance, mean absolute U/V gradient (including a one-sample halo across PRM cell boundaries), and mean absolute deviation from the neutral chroma code. The provisional chroma risk is the maximum response across variance, spatial gradient, and chroma excursion; the raw components remain available for diagnosis. These are source-information-presence measures, not estimates of color error against a target.
- combinations where a rare defect occupies only one or a few PRM cells.

Cover live action, animation, CGI, screen content/text, noisy/grainy material, low-key scenes, saturated colors, and high-dynamic-range sources. Include 8/10-bit and supported chroma formats/ranges. Hold out entire source sequences from threshold development to avoid frame leakage.

### 3. Collect blinded human judgments

Use blinded A/B or pairwise comparison with randomized presentation order. Preserve the original source as the reference and ask viewers to identify whether a difference is visible and, separately, whether it is objectionable.

Record viewing distance, display model/calibration, luminance, ambient light, scaling, playback path, and viewing conditions. Include multiple displays/conditions rather than assuming one monitor represents everyone.

Do not collapse the ratings immediately into one average score. Retain per-viewer responses, confidence, disagreement, and content class. Use pre-registered statistical methods and held-out validation before publishing any thresholds.

### 4. Calibrate axes independently

Compare source-side PRM features against decoded-side measurements and human judgments for each axis separately:

- shadow risk against visible shadow/gradient defects;
- texture risk against texture, grain, and banding changes;
- edge risk against line continuity, displacement, and ringing;
- chroma risk against color-boundary and chroma-detail changes;
- temporal risk against flicker, motion smearing, and temporal-detail loss.

Inspect false negatives in rare cells and upper tails. Frame means alone are insufficient. Preserve p95/p99/p99.9/max and the count of cells in the extreme tail. Report uncertainty where an axis is unavailable or where the source metadata is implicit.

### 5. Derive QUALITY constraints

Only after blind validation should per-axis thresholds be related to the user-facing QUALITY setting. The intended control objective is bitrate minimization subject to independently validated per-axis quality constraints, with rare-tail protection. Avoid a single weighted average that allows a severe defect in one dimension to be hidden by good scores elsewhere.

A threshold is not accepted solely because it improves VMAF/PSNR/SSIM or the synthetic unit suite. It must also pass the held-out subjective corpus and decoded-output regression gate.

## Reproducibility manifest

Every future corpus item should record:

- stable item ID and source/degraded file hashes;
- source sequence/frame range and crop/region coordinates;
- bit depth, chroma format, color range plus whether it was explicit, transfer/primaries/matrix metadata;
- degradation type and exact parameters/seed;
- encoder commit, preset, QUALITY, rate-control mode, and all overrides;
- decoder/version, PRM schema/version, per-axis features and tails;
- blinded presentation order and raw viewer responses;
- display/viewing-condition metadata.

Do not store passwords, account identifiers, private content, or other secrets in this manifest.

## Acceptance gates

1. Deterministic feature-sensitivity tests pass.
2. Native-depth and color-range invariance tests pass.
3. Every feature axis has a defined validity/uncertainty state.
4. Rare-tail false negatives are reviewed explicitly.
5. Thresholds are frozen before held-out subjective evaluation.
6. The candidate passes independent decode and decoded-output regression checks.
7. Any encoder-control integration remains opt-in until all above gates pass.
