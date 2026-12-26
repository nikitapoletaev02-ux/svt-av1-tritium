# Archival AV1 Encoder Development Plan

**Project:** SVT-AV1-Tritium archival-quality development  
**Working branch:** `archive-quality-dev`  
**Baseline branch:** `main`  
**Baseline commit:** `6ef3d8769a394ef14d9518dc49409b59b84cbc0e`  
**Status:** P0.1 ROI grouping implementation is present on `archive-quality-dev` and under draft PR review. Focused utility compilation has passed; full repository build, integrated unit tests, E2E tests, and subjective validation remain pending.

This document is the project specification and implementation checklist. It is intentionally conservative: correctness, reproducibility, and preservation of source appearance take priority over bitrate reduction or encoding speed.

---

## 1. Product objective

Develop Tritium into a general-purpose archival AV1 encoder that:

1. Accepts materially different source types through one encoder and, eventually, one primary user-facing `QUALITY` control.
2. Adapts coding decisions to local image content, color, temporal structure, and uncertainty.
3. Minimizes bitrate **subject to** calibrated perceptual-preservation constraints.
4. Preserves shadows, gradients, texture, grain, fine edges, chroma detail, and temporal detail when those properties are present in the input.
5. Is allowed to produce a larger file—or no size saving—when that is required to preserve the source.
6. Produces ordinary standards-compliant AV1 bitstreams decodable by independent AV1 decoders.
7. Keeps a reliable path to compare the decoded output against the immutable input.

### 1.1 Optimization model

The intended controller objective is:

\[
\min \operatorname{Bitrate}
\quad \text{subject to} \quad
R_k(\text{decoded},\text{source}) \le T_k(Q)
\quad \forall k
\]

where:

- \(Q\) is the user-facing quality requirement;
- \(R_k\) is a risk measure for a distinct visual dimension;
- \(T_k(Q)\) is the permitted risk threshold at quality setting \(Q\).

The dimensions must remain independently constrained. An excellent average score must not compensate for a severe local loss in one small but important region.

**Important limitation:** no finite set of objective metrics can prove that every observer on every display will find every difference invisible. The operational target must be calibrated through controlled subjective testing, supported by automated analysis and regression tests.

### 1.2 Non-goals and explicit exclusions

- Do not introduce non-standard AV1 syntax or require a custom decoder.
- Do not treat lossless coding as the universal fallback. Lossless coding preserves decoded samples; it does not reconstruct information already absent from the decoded source and can increase file size substantially.
- Do not enable aggressive pre-denoising or film-grain synthesis as a default archival strategy. Synthetic grain is not the original grain realization.
- Do not optimize for a fixed target file size at the expense of required quality.
- Do not replace existing metrics or tools wholesale before controlled A/B evaluation.
- Do not claim perceptual transparency from PSNR, SSIM, VMAF, or any single metric alone.

---

## 2. Engineering principles and invariants

These requirements apply to every phase.

### 2.1 Source integrity

- The original input samples must remain immutable and available until all quality checks for the relevant frames are complete.
- Any denoising, temporal filtering, resizing, format conversion, or analysis preprocessing must operate on a separate working buffer or be explicitly reversible.
- Metrics must compare against the correct source representation, with bit depth, range, chroma siting, subsampling, matrix, transfer, and primaries accounted for.
- Never compare against a buffer that has already been modified by an encoder preprocessing stage and call it the original.

### 2.2 Bitstream compatibility

- Keep the output within the AV1 specification.
- Encoder-internal heuristics may change freely when they do not change normative syntax or decoder requirements.
- Validate output with independent decoders, not only the encoder's internal reconstruction.
- Check metadata and side-data preservation separately from pixel reconstruction.

### 2.3 Quantizer correctness

For the intended lossy archival path:

\[
1 \le Q_{\text{effective}} \le 255
\]

The invariant must be checked for the actual block quantizer after all relevant contributions, including frame base Q-index, SB delta-Q, ROI segment ALT_Q, TPL/Variance Boost adjustments, and any recode update. A base-Q-only check is insufficient.

Q-index 0 must not be introduced accidentally in a lossy frame. Any deliberately supported coded-lossless mode must be explicit and tested as a separate behavior.

### 2.4 Risk aggregation

- Do not average away rare, high-risk regions.
- Preserve per-dimension risk and uncertainty.
- Use upper-tail statistics, explicit rare-event protection, and worst-case guards where appropriate.
- In ambiguous cases, prefer conservative protection until tests demonstrate that the feature is safely ignorable.

### 2.5 Evidence discipline

Every engineering claim must be tagged as one of:

- **Runtime-confirmed:** reproduced by an automated test, build, or encode/decode experiment.
- **Static-code finding:** follows from inspected control flow or data transformations but has not yet been reproduced at runtime.
- **Hypothesis:** plausible risk or proposed improvement requiring an experiment.

A static finding must not be presented as a proven visual defect.

---

## 3. Target architecture

The intended end-to-end design is:

1. **Input normalization and metadata capture**
2. **Immutable source-frame storage**
3. **Source analysis**
4. **Perceptual Risk Map (PRM)**
5. **Perceptual Risk Controller**
6. **Existing AV1 coding tools, guided by the controller**
7. **Standard AV1 bitstream**
8. **Independent AV1 decode**
9. **Post-decode quality guard**
10. **Localized corrective encode/recode or explicit failure to meet the requested target**

### 3.1 Perceptual Risk Map

The PRM is an analysis layer, not a direct QP-setting mechanism. It provides features and confidence to a separate controller.

Minimum risk dimensions:

| Dimension | Required observations | Examples of protected content |
|---|---|---|
| Tonal / shadow | Luma level, local contrast, gradient slope, dark-region structure, banding likelihood | Shadow detail, smooth ramps, low-contrast tonal changes |
| Texture / grain | Multi-scale spatial spectrum, local residual structure, temporal persistence, coherence | Film grain, hair, fabric, foliage, skin texture |
| Geometry / edges | Edge strength, orientation, continuity, thin structures, line density | Text, subtitles, wires, diagonals, animation outlines |
| Chroma | Cb/Cr gradients, chroma edges, hue transitions, saturation, subsampling sensitivity | Colored fine detail, saturated lights, 4:4:4 material |
| Temporal | Motion-compensated residual, MV consistency, occlusion, temporal coherence | Moving fine detail, grain stability, thin moving edges |
| Confidence | Reliability of each feature estimate and ambiguity between texture/noise/edge classes | Conservative handling of uncertain content |

The representation should support multiple spatial scales. The first implementation must not prematurely lock the project to a single cell size. Candidate resolutions should be evaluated against memory use, analysis cost, and detection of small rare structures.

### 3.2 Controller

The controller maps PRM features and QUALITY target into tool-specific decisions. It should be deterministic for a given input, configuration, and build.

Potential actuators include:

- ROI segment map and ALT_Q;
- SB Q-index / Delta-Q;
- lambda modulation and RD decision thresholds;
- mode-decision candidate pruning;
- partition search;
- deblocking / ALT_LF;
- CDEF global strength-set selection and local strength choice;
- restoration global mode and local-unit choices;
- temporal-filter weights and confidence;
- optional prefilter/denoise decisions, with a conservative archival default.

The controller must not blindly apply identical protection to every tool. Each actuator has different semantics and constraints.

### 3.3 Quality guard

The quality guard operates on frames decoded from the completed bitstream. It must see the result after the normative in-loop filtering that a normal decoder applies.

It must:
- inspect every displayed frame;
- compare with the correct immutable source frame;
- retain a per-frame and per-region diagnostic record;
- detect decoder/reconstruction mismatches;
- report the affected dimensions and locations;
- recommend or trigger localized correction only when the correction mechanism can be justified;
- avoid an infinite recode loop;
- report failure when the target cannot be met within configured limits.

A quality guard is not a proof of invisibility. It is a measurable safety and regression layer.

---

## 4. Implementation phases and acceptance gates

Work proceeds in the order below. A phase is not complete merely because code compiles.

## Phase 0 — Baseline, reproducibility, and repository hygiene

**Goal:** make every later result comparable to a known starting point.

Tasks:
- [ ] Record baseline commit and source provenance.
- [ ] Inspect repository build instructions and existing CI workflows.
- [ ] Identify supported build configurations, optional features, compiler versions, and platform matrix.
- [ ] Build Debug and Release on at least one supported Linux environment.
- [ ] Run existing unit, API, and end-to-end tests.
- [ ] Record all pre-existing failures without attributing them to new work.
- [ ] Record current encoder CLI/API behavior and defaults.
- [ ] Create a deterministic test invocation and log format.
- [ ] Record baseline encode size, encode time, memory, and independent decode status for a small representative corpus.
- [ ] Preserve build logs, test logs, command lines, and exact source hashes.

**Acceptance gate:**
- Baseline can be rebuilt and tested from the recorded commit.
- Known failures are documented.
- No implementation change is mixed into baseline setup.

**Deliverables:** baseline report, reproducible build/test commands, corpus manifest.

## Phase 1 — ROI and quantizer correctness (P0)

**Goal:** make ROI protection deterministic and safe before building new quality logic on top of it.

Primary source areas:
- `Source/App/app_context.c`
- `Source/Lib/Codec/segmentation.c`
- `Source/Lib/Codec/rc_process.c`
- `Source/Lib/Codec/rc_aq.c`
- `Source/Lib/Codec/md_config_process.c`
- recode paths in rate-control implementation.

### 1.1 ROI offset reduction to at most eight segments

Tasks:
- [ ] Extract the current grouping logic into a testable helper if practical.
- [ ] Verify exact preservation when the input contains no more than eight distinct offsets.
- [ ] Construct maps with more than eight distinct offsets and highly skewed histograms.
- [ ] Include rare, strongly negative protective offsets surrounded by a dominant zero offset.
- [ ] Include rare positive offsets, equally populated classes, repeated offsets, and boundary offsets (-255/+255).
- [ ] Specify the error/priority objective before selecting a replacement grouping algorithm.
- [ ] Ensure rare protective values cannot silently collapse to an unprotected representative.
- [ ] Compare candidate algorithms: weighted quantiles, constrained clustering, explicit extreme preservation, and conservative group representatives.
- [ ] Bound worst-case bitrate inflation caused by conservative representatives.
- [ ] Verify deterministic output independent of input traversal order.

A candidate conservative rule is that a group representative must not be less protective than the most protective member of that group. This is a safety starting point, not a final algorithm: it may overprotect many cells and must be evaluated against alternative constrained approaches.

### 1.2 Segment priority and block-boundary behavior

Tasks:
- [ ] Document the semantic order of segment IDs.
- [ ] Trace all code paths that assign, merge, and interpret segment IDs.
- [ ] Resolve the interaction between ascending/descending QP-offset order and `MIN(segment_id)` aggregation.
- [ ] Prefer an explicit semantic selector (most protective effective QP delta) where it is clearer than numeric ID ordering.
- [ ] Add tests for coding blocks that overlap both protected and unprotected ROI cells.
- [ ] Investigate whether high-risk ROI boundaries should encourage partition splits; do not force splits until rate/distortion benefit is measured.

Required outcome: a block crossing multiple ROI cells must receive the documented protective policy. The result must not depend on an accidental relationship between segment numbering and `MIN` or `MAX`.

### 1.3 Effective Q-index after all adjustments

Tasks:
- [ ] Trace the exact order of frame base Q-index, SB Q-index, Delta-Q, ROI ALT_Q, TPL, Variance Boost, and mode-decision use.
- [ ] Define one authoritative helper or assertion for effective lossy Q-index validation, if architecture permits.
- [ ] Check the actual effective block quantizer, not just frame base Q-index.
- [ ] Confirm limits [1,255] for the intended lossy path.
- [ ] Ensure ROI's ALT_Q clamp is computed against the quantizer that is actually in force.
- [ ] Check CBR's special AQ/cyclic-refresh path separately from VBR/CRF paths.
- [ ] Check all combinations of ROI, Variance Boost, TPL, and AQ mode that are supported.

### 1.4 Recode correctness

Tasks:
- [ ] Enumerate every recode path that can change frame base Q-index or other quantization inputs.
- [ ] Verify that ROI segmentation and dependent lossless flags are recomputed or re-clamped after every relevant change.
- [ ] Verify that no segment becomes accidentally lossless within a lossy frame.
- [ ] Verify quantization-matrix and filter behavior for any deliberately supported lossless path.
- [ ] Test the final reconstructed output with an independent decoder.

### 1.5 Phase 1 test matrix

| Test | Required assertion |
|---|---|
| 4K 16x16 map with eight rare negative offsets and dominant zero | All rare protective cells remain protected or are conservatively overprotected |
| <=8 distinct offsets | Exact offset-to-segment semantic preservation |
| >8 distinct offsets, skewed populations | Deterministic bounded reduction; no silent loss of rare protection |
| Block crossing protected/unprotected ROI cells | Documented most-protective selection |
| ROI offsets at -255 and +255 | Correct clipping; no overflow/undefined behavior |
| ROI + Variance Boost | Effective lossy qindex remains in [1,255] |
| ROI + TPL | Effective lossy qindex remains in [1,255] |
| ROI + CBR/cyclic refresh | Explicitly verified behavior |
| ROI + recode changing base Q-index | ROI and lossless state remain correct after recode |
| Mixed segment lossless detection | No unintended segmentation disablement |
| Independent decode | Decoded frames match encoder reconstruction exactly where expected |

**Acceptance gate:**
- All tests pass in Debug and Release.
- No invalid segment ID, qindex 0, out-of-range qindex, or unexpected segmentation disablement occurs in the tested lossy paths.
- Existing non-ROI tests remain green.
- Encode/decode results are independently validated.

## Phase 2 — Immutable source and Perceptual Risk Map (P1)

**Goal:** implement a deterministic source-based analysis layer.

Tasks:
- [ ] Identify input-buffer ownership and lifetime through the complete pipeline.
- [ ] Define the immutable-source guarantee and document buffer ownership.
- [ ] Audit all denoise, enhancement, and temporal-preprocessing stages for in-place mutation.
- [ ] Introduce an explicit source snapshot or immutable reference where the existing lifetime model cannot guarantee preservation.
- [ ] Define PRM structures, feature units, ranges, spatial scale, and confidence representation.
- [ ] Implement luma tonal/shadow features.
- [ ] Implement multi-scale texture and grain-related features without assuming all high-frequency content is noise.
- [ ] Implement edge/geometry/line features, including low-contrast thin structures.
- [ ] Implement native chroma features.
- [ ] Implement temporal confidence features using available motion/residual/occlusion information.
- [ ] Include uncertainty and conservative fallback behavior.
- [ ] Use deterministic fixed-point or otherwise reproducible calculations where practical.
- [ ] Measure memory and runtime overhead.
- [ ] Add debug dumps/visualizations for PRM maps and per-dimension values.

Minimum synthetic content:
- flat fields;
- luma ramps and low-amplitude gradients;
- dark gradients and shadow patches;
- low-contrast one-pixel/thin lines;
- oriented diagonals;
- text and subtitle-like structures;
- multi-scale textures;
- deterministic grain and stochastic noise;
- foliage-like fine detail;
- chroma-only edges and gradients;
- moving thin edges and occlusions.

**Acceptance gate:**
- PRM is deterministic and source-based.
- Rare high-risk structures survive spatial aggregation.
- Confidence is explicit.
- The map is tested independently from encoder decisions.
- Memory and runtime costs are measured.

## Phase 3 — Perceptual controller and quantization/RD integration (P2)

**Goal:** feed PRM into coding decisions without coupling analysis to one specific actuator.

Tasks:
- [ ] Define controller inputs/outputs and configuration contract.
- [ ] Define the meaning and internal range of QUALITY, initially experimental and not yet public/stable.
- [ ] Keep per-dimension constraints separate; do not collapse PRM to one unqualified average.
- [ ] Integrate first with ROI/ALT_Q and SB quantizer assignment.
- [ ] Evaluate interaction with Variance Boost, TPL, lambda modulation, and rate control.
- [ ] Add risk-aware lambda/RD adjustments in a separate experiment.
- [ ] Review Daala distortion behavior for luma/chroma and native bit depth.
- [ ] Test the HBD scoring path for low-order gradient/detail sensitivity.
- [ ] Review mode-decision candidate pruning, including DC-only safety logic, against low-contrast thin structures.
- [ ] Trace partition search and introduce PRM influence only after its decision path is fully understood.
- [ ] Expose debug telemetry showing which risk feature changed which coding decision.
- [ ] Compare each actuator independently against baseline and against the combination.

**Acceptance gate:**
- Each controller action is explainable in telemetry.
- No severe regression in any protected content class.
- Bitrate changes are reported alongside visual results.
- QUALITY remains experimental until subjective calibration.

## Phase 4 — Risk-aware in-loop filters and temporal processing (P3)

**Goal:** make filters locally sensitive to content instead of using purely global decisions where local differences matter.

### 4.1 Deblocking / ALT_LF
- [ ] Separate local filter sensitivity from QP-derived filter level.
- [ ] Protect fine edges and low-contrast lines where filtering causes measurable damage.
- [ ] Preserve filtering where it removes coding artifacts.
- [ ] Test luma and chroma independently.

### 4.2 CDEF
- [ ] Trace global candidate-set selection and local SB strength selection.
- [ ] Add risk-aware candidate-set evaluation so rare critical regions can retain an appropriate candidate.
- [ ] Ensure local selection can use suitable candidates where AV1 syntax/implementation allows.
- [ ] Test large-block strength propagation behavior.
- [ ] Preserve chroma-sensitive behavior and compare SSE/Daala choices.
- [ ] Do not globally disable CDEF as a workaround.

### 4.3 Restoration
- [ ] Trace the final runtime restoration-unit sizing and signaling path.
- [ ] Verify global restoration-type selection and local switchable-unit availability.
- [ ] Test whether a small critical region can opt out of an otherwise useful frame-level filter.
- [ ] Evaluate smaller units only where supported and justified by quality gains versus syntax overhead.
- [ ] Include chroma restoration paths in testing.

### 4.4 Temporal filtering and denoise
- [ ] Reuse temporal confidence from motion consistency, occlusion, residuals, and thin-edge protection where valid.
- [ ] Make temporal filtering conservative in ambiguous high-risk areas.
- [ ] Test grain/texture temporal behavior separately from random noise.
- [ ] Keep motion-compensated denoise disabled by default for archival mode until it passes dedicated tests.
- [ ] Do not use synthesized film grain as a replacement for the original noise/grain realization in the default archival path.

**Acceptance gate:**
- Filter changes are assessed after full AV1 decode.
- No filter is disabled globally merely to protect one content type.
- Per-tool and combined regressions are measured.

## Phase 5 — Independent decode and post-filter quality guard (P4)

**Goal:** evaluate the final displayed AV1 reconstruction.

Tasks:
- [ ] Select and integrate an independent AV1 decoder (e.g. dav1d and/or libaom) into the validation harness.
- [ ] Decode the completed bitstream, not only internal reconstructed buffers.
- [ ] Ensure every displayed frame is checked, including non-reference frames.
- [ ] Compare encoder-internal reconstruction with independent-decoder output.
- [ ] Compare decoded output with immutable source at correct bit depth and color interpretation.
- [ ] Produce per-frame/per-region diagnostics for tonal, texture, edge, chroma, and temporal risks.
- [ ] Add objective screening metrics without treating any metric as a universal perceptual oracle.
- [ ] Detect likely banding, texture loss, edge discontinuity, chroma loss, and temporal instability.
- [ ] Define correction scope: local re-encode, frame re-encode, or full pass, based on what the current pipeline can safely support.
- [ ] Ensure recode/retry has deterministic termination criteria and a documented failure state.
- [ ] Report when the requested quality target cannot be met within the available encoder/tool constraints.

Potential metrics and references:
- PSNR / SSE for exact numerical diagnostics;
- SSIM-family metrics and VMAF as screening/regression tools;
- SSIMULACRA2 or other perceptual metrics as additional signals;
- BT.2124 ΔE_ITP for appropriate HDR/WCG color-difference analysis;
- controlled subjective testing for calibration.

**Acceptance gate:**
- Independent decoder accepts the bitstream.
- Encoder reconstruction and independent decoder output are checked for agreement.
- Every displayed frame is covered.
- Quality guard results are reproducible and retained as artifacts.

## Phase 6 — Single user-facing QUALITY (P5)

**Goal:** expose one understandable quality target only after the controller and quality guard are useful.

Tasks:
- [ ] Define stable QUALITY semantics: higher values mean stricter perceptual constraints.
- [ ] Keep implementation-level thresholds private/internal and versioned.
- [ ] Calibrate threshold curves with a curated corpus and controlled subjective tests.
- [ ] Include SDR, HDR PQ, HLG, animation, grain, texture, low-light, chroma-rich, and high-motion material.
- [ ] Test multiple observers, calibrated displays, controlled viewing conditions, and randomized blind A/B or 2AFC presentation.
- [ ] Use BT.500 and P.910-style methodology where applicable.
- [ ] Ensure every quality dimension has a non-compensable guard or a justified aggregation rule.
- [ ] Verify monotonicity: stricter QUALITY must not knowingly permit more risk under otherwise identical conditions.
- [ ] Document expected bitrate variability and that higher quality may yield no bitrate saving or a larger file.
- [ ] Preserve advanced expert overrides separately, but do not require them for ordinary use.

**Acceptance gate:**
- QUALITY produces a stable, interpretable perceptual target across content classes.
- Thresholds have subjective evidence.
- No claim of universal mathematical invisibility is made.

## Phase 7 — Input formats, bit depth, and metadata (P6)

**Goal:** broaden archival source support without silently changing sample interpretation.

Tasks:
- [ ] Trace public validation and all downstream paths for 12-bit.
- [ ] Audit all high-bit-depth arithmetic, clipping, shifts, masks, metric scaling, and SIMD paths.
- [ ] Verify 4:2:2 end-to-end support.
- [ ] Verify 4:4:4 behavior independently.
- [ ] Correctly ingest and propagate full/limited color range.
- [ ] Preserve chroma sample position/siting.
- [ ] Preserve matrix coefficients, color primaries, transfer characteristics, and bit depth.
- [ ] Preserve applicable static and dynamic HDR metadata.
- [ ] Test HDR10+, HLG, and supported Dolby Vision RPU/T.35 side-data paths without claiming unsupported metadata passthrough.
- [ ] Validate metadata in the bitstream and after independent decode where decoder APIs expose it.

**Acceptance gate:**
- Each claimed format has end-to-end tests.
- No format is considered supported merely because the parser recognizes its label.
- Pixel values and metadata interpretation are verified.

## Phase 8 — Benchmarking, hardening, and release

**Goal:** prove quality, stability, compatibility, and practical usability.

Tasks:
- [ ] Maintain a versioned test corpus with source hashes, licenses/usage permissions, and test descriptions.
- [ ] Run complete automated regression suites.
- [ ] Run blind subjective comparisons for every major perceptual-controller release.
- [ ] Produce bitrate-quality curves by content class and resolution.
- [ ] Track encode speed, decode speed, memory, and quality-guard overhead.
- [ ] Test multithreaded determinism and repeatability.
- [ ] Run sanitizers and fuzzing where appropriate.
- [ ] Test long sequences, scene cuts, overlays/alt-ref, variable frame rates where supported, and metadata transitions.
- [ ] Document CLI/API behavior and safe defaults.
- [ ] Publish a limitations statement and reproducibility report.

**Release gate:** no known P0 correctness defect; independent decode passes; critical content classes pass agreed subjective/regression requirements; all claimed formats are tested; performance and compatibility are documented.

---

## 5. Test strategy

Tests must be layered.

### 5.1 Unit tests

Test pure helper functions, histogram/grouping logic, Q-index clipping, risk feature extraction, aggregation, confidence handling, and deterministic behavior.

### 5.2 Integration tests

Cover combinations of:
- ROI + base Q-index;
- ROI + Variance Boost;
- ROI + TPL;
- ROI + CBR/cyclic refresh;
- ROI + recode;
- ROI + filters;
- PRM + AQ/lambda;
- PRM + CDEF/restoration/temporal filtering;
- source snapshot + denoise/preprocessing.

### 5.3 End-to-end tests

For each relevant test source:
1. encode;
2. validate bitstream;
3. decode with independent decoder;
4. compare decoder output with encoder reconstruction;
5. compare decoder output with the original immutable source;
6. retain metrics, logs, and diagnostic maps.

### 5.4 Corpus composition

The corpus must deliberately include:
- smooth SDR gradients;
- near-black/shadow gradients;
- PQ and HLG HDR ramps;
- fine grain and different noise types;
- skin, hair, fabric, foliage, water, smoke;
- thin low-contrast lines and diagonals;
- text, UI, and subtitles;
- chroma-only patterns and saturated lights;
- motion, occlusion, camera movement, and scene cuts;
- 4:2:0, 4:2:2, and 4:4:4 where supported;
- 8-, 10-, and 12-bit where supported.

Synthetic patterns are required for controlled diagnosis. Real clips are required for perceptual validity.

### 5.5 Regression policy

A change must report:
- exact baseline and candidate commit;
- build configuration;
- command lines;
- input hashes;
- output bitstream hashes;
- encoded sizes;
- encode/decode times;
- per-frame and per-region metrics;
- independent decoder result;
- subjective test result where relevant.

Never accept a global average improvement that hides a severe regression in a rare region or content class.

---

## 6. Development workflow

Use small, reviewable changes.

For every implementation issue:
1. Read all relevant call sites and data ownership paths.
2. Record expected behavior and invariants.
3. Add a failing test or a test that demonstrates the missing guarantee.
4. Make the smallest coherent implementation change.
5. Run focused tests, then the relevant integration suite.
6. Build Debug and Release where possible.
7. Inspect the diff for unrelated changes and API/ABI impacts.
8. Record evidence and limitations.
9. Commit the change separately.
10. Open a PR with tests, risk, compatibility notes, and measured results.

### Branch and merge policy

- `main` remains the baseline/stable branch.
- Development occurs on `archive-quality-dev` and feature branches.
- Do not push experimental multi-subsystem rewrites directly to `main`.
- Each P0 issue should have its own focused commit/PR.
- Merge only after the acceptance gate and review.
- Never claim runtime or subjective validation unless it was actually executed.

### Required PR description template

- Problem statement
- Evidence classification (runtime/static/hypothesis)
- Root cause or rationale
- Implementation
- Tests added
- Tests executed and exact results
- Bitstream/API compatibility
- Performance and memory impact
- Known limitations
- Follow-up items

---

## 7. Initial P0 issue breakdown

The first implementation sequence should be:

1. **P0.1 — ROI grouping regression harness**
   - Build synthetic ROI maps and assert segment representatives and per-cell mapping.
   - Reproduce or disprove rare protective-offset collapse.
2. **P0.2 — ROI segment priority regression harness**
   - Test blocks intersecting multiple map cells.
   - Assert semantic most-protective selection.
3. **P0.3 — Effective qindex audit and tests**
   - Trace current qindex semantics at block coding.
   - Add assertions/tests for lossy qindex bounds across supported RC/AQ paths.
4. **P0.4 — Recode state consistency**
   - Enumerate recode paths and verify ROI/lossless/filter state recomputation.
5. **P0.5 — ROI integration matrix**
   - Exercise the combinations above in end-to-end tests.
6. **P0.6 — Implement the smallest proven correctness fixes**
   - Keep algorithmic redesign separate from bug fixes where practical.

Do not start PRM integration until P0 acceptance criteria are met.

---

## 8. External tools and project resources

Required:
- Git repository with branch and PR write access;
- reproducible CMake-based build environment and project CI;
- at least one independent AV1 decoder (dav1d and/or libaom);
- storage for test clips and test artifacts.

Strongly recommended:
- Linux build/test runner with sufficient RAM and CPU;
- HDR-capable calibrated display for HDR subjective work;
- SDR reference display and controlled viewing environment;
- a small set of legally usable source clips covering the corpus categories;
- automated artifact retention for logs, decoded frames, metrics, and PRM visualizations.

No credentials, access tokens, or passwords should be committed to the repository or shared in chat.

---

## 9. Known static-code observations to verify first

These are investigation targets, not yet runtime-confirmed defects:

1. **ROI rare-offset grouping:** the current weighted-quantile grouping should be tested with highly skewed maps containing rare negative protective offsets.
2. **ROI segment ordering:** the relationship between segment ID assignment and the block-level `MIN(segment_id)` selection should be verified against the intended protection semantics.
3. **ROI clamp timing:** ROI segmentation setup occurs before SB qindex generation in the inspected rate-control path; verify whether subsequent Variance Boost/TPL changes can invalidate assumptions used by ALT_Q.
4. **Lossless detection:** inspect whether the frame/segment lossless bookkeeping reflects the actual effective block qindex after all local adjustments.
5. **Recode:** identify every path that changes the base quantizer and determine whether ROI-related state is refreshed consistently.
6. **CDEF candidate set:** verify whether global strength-set selection can exclude a candidate needed by a rare high-risk block.
7. **Restoration selection:** verify the runtime global/local restoration mode path and whether a critical unit can opt out.
8. **Source mutation:** audit preprocessing/denoise stages to ensure the original comparison source remains immutable.
9. **HBD metrics:** test native bit-depth precision in perceptual scoring, particularly subtle gradients and low-amplitude texture.
10. **Input formats/metadata:** trace 12-bit, 4:2:2, range, chroma siting, and HDR metadata through the complete public API and bitstream path.

No source-level observation above is sufficient by itself to claim a visible defect.

---

## 10. Success criteria

The project is successful when:

- one user-facing QUALITY setting expresses a stable, empirically calibrated visual-preservation target;
- the encoder adapts decisions locally and by visual dimension;
- rare, small, high-risk structures are not averaged away;
- the decoded AV1 result is independently validated;
- source grain, texture, shadows, gradients, edges, chroma, and temporal structure are protected to the calibrated target;
- the encoder is willing to spend more bits when necessary;
- all claimed input formats and metadata paths are verified;
- output remains standard AV1;
- quality claims are supported by reproducible tests and subjective evidence.

The project is not complete merely because it produces smaller files, scores higher on one metric, or compiles successfully.


---

## 11. Implementation progress (2026-12-26)

### P0.1 — ROI rare-offset grouping

**Code:** draft PR [#1](https://github.com/nikitapoletaev02-ux/svt-av1-tritium/pull/1)  
**Branch:** `archive-quality-dev`

Implemented:
- Extracted histogram compression into `Source/App/roi_map_utils.c` and `.h`.
- Replaced weighted-quantile grouping with deterministic dynamic programming over sorted QP offsets.
- Uses each group's minimum offset as its representative. A compressed class therefore never weakens the protection of any original offset assigned to it.
- Added GoogleTest coverage for exact mapping with at most eight distinct offsets, the 4K rare-protective-offset case, conservative mapping, determinism, and empty input.
- Registered the utility in the application, unit-test, and E2E source lists.

Validation evidence:
- The actual `roi_map_utils.c` compiled with GCC using `-std=c11 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined`.
- A focused executable using the actual utility passed the 4K rare-offset regression and an all-511-offset conservative-mapping check.
- A separate standalone harness for the algorithm also passed exact-value, 4K rare-offset, conservative-mapping, determinism, and empty-input checks.
- The full repository CMake build and GoogleTest/E2E suites have not yet run. No successful full-project CI result has been observed at this point.

Not included in P0.1:
- Segment-ID direction and overlap priority in `segmentation.c` remain unchanged. This is P0.2 and must be handled independently with a regression test.
- ROI effective-Q-index invariants after Variance Boost, TPL, delta-Q and recode remain P0.3/P0.4.

P0.1 must not be marked complete until the integrated build/tests pass and the PR has been reviewed.

### P0.2 — ROI overlap priority (independent review)

**Code:** draft PR [#2](https://github.com/nikitapoletaev02-ux/svt-av1-tritium/pull/2)  
**Branch:** `p0-2-roi-overlap-priority` (based directly on `main`; not included in PR #1)

Implemented:
- Added a small inline selection helper that compares the effective `ALT_Q` deltas rather than assuming segment-ID ordering.
- Changed the ROI block mapping loop to select the most protective delta among every ROI cell overlapped by the coding block.
- Invalid segment IDs are ignored defensively; equal deltas use a deterministic tie-break.
- Added dedicated unit tests for reversed ID/delta relationships, ties, and sentinel handling.

Validation:
- The exact helper logic compiled locally with GCC, strict warnings, and AddressSanitizer/UBSan; seven focused assertions passed.
- Full Tritium build, GoogleTest, and E2E remain pending. GitHub Actions has not yet returned a workflow run for PR #2.

Limitations:
- A coding block still receives one segment ID. This change does not force partition splits at ROI boundaries.
- At P0.2 alone, the historical fallback still walked lower IDs. The stacked P0.3 change replaces that with selection among overlapping, actually-valid segment candidates using the effective SB/frame base qindex plus ALT_Q.
- Effective Q-index consistency after all rate-control and recode adjustments is addressed by P0.3 below; integrated runtime verification is still pending.


### P0.3 — ROI effective Q-index guard after AQ and recode

**Code:** draft stacked PR [#3](https://github.com/nikitapoletaev02-ux/svt-av1-tritium/pull/3)  
**Branch:** `p0-3-roi-qindex-guard`, based on the P0.2 branch `p0-2-roi-overlap-priority`

Static finding:
- The ROI ALT_Q clamp was initially relative to frame `base_q_idx`.
- The actual block quantizer uses the SB qindex when `delta_q_present` is active, then adds the segment ALT_Q.
- Variance Boost, TPL and delta-Q normalization can change SB qindices after the first ROI clamp. Recode can also change the frame base and regenerate SB qindices.
- Frame lossless bookkeeping checks `base_q_idx + ALT_Q`; without a second guard, it does not reflect a lower effective SB base.

Implemented in the stacked branch:
- Rebuild ROI segmentation after initial SB qindex generation. On recode, rerun finalization after `mdc_init_qp_update()` and `svt_aom_init_enc_dec_segement()`, immediately before the new EncDec tasks are queued.
- Clamp each segment only against the lowest effective base qindex among SBs where that segment occurs, while also respecting the frame base used by lossless bookkeeping. This avoids globally weakening all ROI classes because of unrelated SBs.
- Recompute ALT_LF values after ALT_Q changes.
- During block segment selection, compare candidates by actual ALT_Q and ignore candidates that would result in qindex zero.
- Clear stale ROI feature flags for segment IDs not used by the current ROI event; set unused feature-data slots to a non-lossless value for frame-level bookkeeping.

Validation:
- The clamp helper passed seven focused standalone C cases compiled with GCC `-std=c11 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined`.
- GoogleTest cases were added and registered, but have not yet been executed.
- Full CMake, integrated encoder tests, independent decode, and ROI tests across resize/super-resolution remain pending. GitHub Actions has not returned runs for these draft PRs.

P0.3 is not complete until the integrated build and tests pass. The P0.3 branch is intentionally stacked on P0.2; merge/rebase order must be preserved.


### P0.4 — Recode and base-Q state audit (static inventory)

Reviewed paths:
- Initial frame base Q is assigned in CQP/CRF (`rc_crf_cqp.c`), VBR/capped-VBR (`rc_vbr_cbr.c`), and RTC-CBR (`rc_rtc_cbr.c`). These paths converge on `rc_process.c` and `generate_sb_qindex()`; the P0.3 finalizer runs after the SB AQ/TPL/normalization stage.
- RTC-CBR post-encode recode updates `base_q_idx` in `svt_av1_rc_recode_decision_rtc_cbr()`. The EncDec recode controller resets SB qindices; ROI finalization is performed after mode-decision and EncDec-segment reinitialization, immediately before re-encoding tasks are queued.
- Generic VBR/capped-CRF recode updates the frame base in `enc_dec_process.c::recode_loop_decision_maker()`, then reconstructs SB qindices and applies Variance Boost/TPL/Delta-Q normalization. ROI finalization follows the downstream state reinitialization, just before the new EncDec tasks are queued.
- Super-resolution recode re-enters the RC input path as `RC_INPUT_SUPERRES_RECODE`; it re-runs rate-control/SB-qindex generation and the P0.3 finalizer before MD.
- The inspected `super_res.c` path does not itself assign a frame base Q-index. `md_config_process.c` has lossless-state transitions but no frame-base Q reassignment in the inspected path.

Status:
- All identified initial and recode paths in this static inventory now have an ROI finalization point after their effective SB qindices are established.
- This is not proof that every asynchronous task ordering or resize/super-resolution geometry is correct at runtime. The full build, AQ × ROI × RC integration matrix, recode tests, independent decode, and bitstream inspection remain required.
- No runtime test result is claimed for P0.4.


### P0.5 — ROI map API E2E coverage

**Code:** draft stacked PR [#4](https://github.com/nikitapoletaev02-ux/svt-av1-tritium/pull/4)  
**Branch:** `p0-5-roi-e2e-coverage`, based on P0.3; merge order is P0.2 → P0.3 → P0.5.

Implemented in the E2E test harness:
- Inject the real public `ROI_MAP_EVENT` payload, including map geometry, segment IDs, and QP deltas.
- Retain every map and event object until encoder handle deinitialization. The API passes ROI payloads by pointer, so the test must not free or relocate them while the encoder may still read them.
- Add a harness-only `EnableRoiMap` switch that sets the API configuration field; keep this pseudo-setting out of the CLI reproduction string.
- Use a synthetic 640×480 source to avoid external clip downloads.

Coverage added:
1. 16×16 dense four-class ROI with low QP, AQ/TPL mode, and Variance Boost.
2. 64×64 ROI with a rare protective island and low QP.
3. RTC-CBR ROI with post-encode recode enabled.
4. Capped-CRF ROI with recode.
5. Mid-stream ROI event replacement: four active classes on frame 0, then two active classes from frame 30. This targets stale ALT_Q/ALT_LF feature flags when picture state is reused.

All cases enable reconstruction plus an independent AV1 reference decoder; the E2E framework compares decoded output against the encoder reconstruction.

Static validation:
- Event node shape matches `resource_coordination_process.c::update_roi_map_event()`: ROI_MAP_EVENT, pointer-size node payload, and a live `SvtAv1RoiMapEvt`.
- The first event is attached to input frame index 0; later ROI event payloads remain owned through full encoder teardown.
- The test harness's private `EnableRoiMap` key is excluded from CLI reproduction strings.

Still pending:
- The E2E target has not been built or run in this environment.
- No GitHub Actions workflow run has been returned for these draft PRs.
- The decoder conformance checks, ASan/UBSan integration run, and full ROI × AQ × RC × recode matrix remain required before P0.5 is accepted.


### P0.6 — ROI DP arithmetic bound (implemented in P0.1 branch)

A final arithmetic audit of the ROI histogram DP found that its prefix sums and signed cost expression assumed realistic map sizes but did not enforce that assumption for the utility API itself.

Implemented:
- Bound total histogram weight by `INT64_MAX / 510^2`, the largest conservative squared offset distance in the supported domain.
- Reject a histogram before prefix arithmetic if adding its count would exceed the bound.
- This keeps signed prefix sums, prefix squares, and the signed group-cost expression representable; normal ROI maps are many orders of magnitude below the bound.
- Add a boundary test: exactly the largest safe total weight is accepted; adding one additional count is rejected.

Validation:
- A standalone C harness compiled with GCC `-std=c11 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined` passed the rare-offset, exact-boundary, over-limit rejection, and single-value cases.
- The GoogleTest boundary case is registered but has not been run inside the full repository build.

The fix is committed on `archive-quality-dev` and included in draft PR #1; it does not change the public API, ROI file format, or normal-map DP result.


### P1.0 — Immutable source snapshot foundation

**Code:** draft stacked PR [#5](https://github.com/nikitapoletaev02-ux/svt-av1-tritium/pull/5)  
**Branch:** `p1-0-immutable-source-snapshot`, based on P0.5; merge order P0.2 → P0.3 → P0.5 → P1.0.

Static investigation confirmed in-place preprocessing paths:
- Film-grain denoise can write the denoised output into the same source descriptor buffers.
- VMAF unsharp preprocessing writes sharpened luma back into the source plane.
- Motion-compensated denoising writes the filtered picture back into `enhanced_pic`.
- Temporal filtering replaces the center picture with filtered pixels. The existing `saved_src_pic` is allocated only for selected metric/chroma-grid/super-resolution cases and is not a universal source snapshot.

Initial P1.0 implementation (PR #5):
- Added an opt-in `archive_quality` API/configuration flag and per-PCS `archive_source_pic`.
- Captured the native-depth source before MCD, VMAF unsharp, film-grain denoise, and other in-place preprocessing.
- Preserved all enabled Y/U/V planes and split high-bit-depth bit-increment planes.
- Added 8-bit, split/packed 10-bit, storage-reuse unit coverage and an E2E snapshot case.

The original per-PCS full-frame retention was subsequently optimized in P1.8:
- `archive_quality` now computes spatial PRM directly from the pristine input at Picture Analysis start and retains compact quarter-resolution native-depth luma samples for ordered temporal analysis.
- Full `archive_source_pic` retention is now controlled separately by `archive_quality_preserve_source` / `archive-quality-preserve-source`, default off. It is reserved for a future post-decode quality guard.
- This keeps the full-frame snapshot available when required, without imposing that memory cost on the ordinary PRM path.

Validation:
- Static ownership and call-order review completed.
- Snapshot and compact-temporal unit/E2E tests are registered but not run; full C/C++ build, ASan/UBSan integration, independent decoder checks, and high-resolution memory profiling remain pending.

### P1.1 — Source-derived multi-axis PRM features

**Code:** draft stacked PR [#6](https://github.com/nikitapoletaev02-ux/svt-av1-tritium/pull/6)  
**Branch:** `p1-1-perceptual-risk-map`, based on P1.0.

Implemented:
- Build a 16×16 source-derived PRM map at the beginning of Picture Analysis from the immutable native-depth source.
- Record mean luma, luma variance, absolute gradient, absolute Laplacian response, chroma variance, and mean U/V chroma gradient.
- Preserve lower-tail shadow structure using normalized p10 luma, dark-pixel fraction, and gradient measured specifically where either edge endpoint lies in a dark region.
- Extend luma gradient/Laplacian and chroma-gradient neighborhoods across PRM cell boundaries; edges aligned to a cell boundary remain visible.
- Store independent provisional shadow, texture, edge, and chroma risks, geometric confidence, and per-axis validity.
- Split 10-bit input is reconstructed with the existing SVT packer; packed HBD is read directly. Scratch layout is border-aware and allocation arithmetic is guarded.
- Add tests for all-black p10, sparse dark detail in a bright cell, thin edges at cell boundaries, flat fields, gradients, checkerboard texture, chroma activity, HBD, and map-buffer reuse.

Limits:
- Risk multipliers are engineering heuristics, not calibrated human-visibility thresholds.
- PRM is diagnostic only; it does not affect QP, lambda, partitioning, filters, or recode.
- Temporal risk is unavailable in the single-frame pass and remains invalid.

Validation:
- Static source/call-order/ownership review completed.
- Unit tests are registered but not run. Full C/C++ build, GoogleTest, ASan/UBSan, E2E, high-resolution memory profiling, and subjective calibration remain pending.

### P1.2 — Tail-aware independent PRM summaries

**Code:** draft stacked PR [#7](https://github.com/nikitapoletaev02-ux/svt-av1-tritium/pull/7)  
**Branch:** `p1-2-prm-tail-aware-summary`, based on P1.1 and explicitly merged with the latest P1.1 spatial refinements.

Implemented:
- Add separate frame summaries for shadow, texture, edge, chroma, and temporal axes.
- For each valid axis record valid-cell count, mean, p95, p99, p99.9, maximum, strict count above p99, and multiplicity of the maximum.
- Compute percentiles from exact 256-bin histograms with ceiling-rank semantics.
- Only cells whose per-axis validity bit is set contribute. Axes are not combined into a scalar.
- Temporal summary remains invalid when temporal data has not been measured.
- Retain P1.1 lower-tail shadow features, cross-cell spatial neighborhoods, chroma-gradient measurements, and their regression tests.
- Add synthetic coverage proving that one extreme cell among 100 low-risk cells survives p99.9/max/tail count despite a low mean.

Limits:
- Summaries are diagnostic only; no encoder decision changes.
- Percentiles are cell-based rather than pixel-count weighted. Per-cell confidence remains available for later weighting studies.
- All risk features still need blinded subjective calibration and a held-out corpus.

Validation:
- Static source/merge review completed; full C/C++ build and GoogleTest have not run.
- E2E, high-resolution memory profiling, and subjective calibration remain pending.

### P1.3 — Compact block-matched temporal PRM proxy

**Code:** draft stacked PR [#8](https://github.com/nikitapoletaev02-ux/svt-av1-tritium/pull/8)  
**Branch:** `p1-3-temporal-prm-proxy`, based on P1.2.

Implemented:
- Keep a compact previous-source luma history per EncodeContext: one native-depth sample per 2×2 source region.
- Each 16×16 PRM cell performs local block matching within a ±4 source-pixel search and records a provisional best mean-absolute residual.
- Re-prime on POC gaps and geometry/bit-depth changes. First frame and re-prime frames leave temporal risk invalid.
- Recompute independent axis summaries after temporal values are attached.
- Retain P1.1/P1.2 spatial features and independent summaries.

Concurrency correction:
- An initial PA-stage history update was unsafe: Picture Analysis is multi-threaded and can finish pictures out of display order. A mutex alone did not guarantee POC order.
- History is now updated only in the serialized Picture Decision reorder path, immediately after the next display-order POC is assigned. PA computes only the source snapshot and spatial PRM.
- The PD error path releases the current results wrapper before propagating a temporal-history error.

Regression coverage:
- Unit case sends POC 10 → 12 → 11 → 13 and requires temporal validity to remain unset across out-of-order/gapped transitions.
- E2E case uses archival mode with five-way picture parallelism, reconstruction, and an independent AV1 decoder.
- Static-frame, scene-change, small-translation, split-HBD, resolution-change, and POC-gap cases remain.

Limits:
- This is a local block-matching proxy, not AV1 motion estimation. Large motion, occlusion, scene cuts, repeated texture, and aliasing can affect it.
- Temporal features remain diagnostic-only.

Validation:
- Static call-order, ownership, lock, and error-path review completed.
- Unit/E2E tests have not run. Full build, sanitizers, independent decoder, high-resolution memory profiling, and subjective calibration remain pending.

### P1.4 — Color-range-aware PRM normalization

**Code:** draft stacked PR [#9](https://github.com/nikitapoletaev02-ux/svt-av1-tritium/pull/9)  
**Branch:** `p1-4-color-range-aware-prm`, based on P1.3.

Implemented:
- Pass `EbColorRange` and explicit/default provenance into spatial and temporal PRM analysis.
- Normalize luma level/activity/variance using the active range: studio Y 16–235 scaled to bit depth, full range 0..(2^bit_depth−1).
- Normalize chroma variance, gradients, and neutral excursion using the corresponding active code span.
- Preserve raw mean luma and raw U/V spatial gradient, with normalized features stored separately.
- Calculate p10 luma, dark-pixel fraction, and dark-region gradient in normalized active-range space. This prevents frame-average brightness from hiding a small structured shadow region.
- Keep per-cell confidence geometric; color-range provenance is recorded separately.
- Re-prime temporal history when actual color-range metadata changes.
- Retain luma/chroma cross-cell halos and the ordered-PD temporal-history correction from P1.3.
- Add tests for full/studio normalization, sparse dark features under both ranges, exact-black p10, and range-change re-prime; E2E range cases are included.

Interpretation:
- Range is taken from metadata, not inferred from pixels. Missing explicit metadata remains distinguishable from user-provided range.
- This changes internal PRM features only; it does not perform color conversion or add bitstream signaling.
- Risk values remain provisional and diagnostic-only.

Validation:
- Static API/config propagation and code-range arithmetic reviewed.
- Unit/E2E tests have not run; full build, sanitizers, independent decoding, memory/performance profiling, and subjective calibration remain pending.

### P1.5 — PRM feature sensitivity corpus and calibration protocol

**Code:** draft stacked PR [#10](https://github.com/nikitapoletaev02-ux/svt-av1-tritium/pull/10)  
**Branch:** `p1-5-prm-sensitivity-corpus`, based on P1.4.

Implemented:
- Add deterministic paired synthetic source/degradation tests for luma texture, dark-gradient banding, and chroma smoothing.
- Verify feature direction and axis isolation; these are sensitivity regressions, not human-visibility thresholds.
- Add `Docs/PRM_CALIBRATION_PROTOCOL.md`: implementation freeze, paired corpus design, blind A/B judgments, axis-specific threshold calibration, held-out validation, reproducibility manifests, and acceptance gates.
- Carry P1.1–P1.4 refinements, including lower-tail shadow metrics, cross-cell neighborhoods, temporal POC ordering, and color-range normalization.

Limits:
- No numeric perceptual threshold, per-axis quality limit, or QUALITY-to-QP mapping is introduced.
- No encoder tool or bit-allocation decision is modified.
- Human-rated source/degradation pairs have not yet been collected.

Validation:
- CMake/test structure reviewed statically.
- GoogleTest and any human study have not run; full build, sanitizers, E2E, independent decode, and performance profiling remain pending.

### P1.6 — Chroma excursion and spatial-edge PRM features

**Code:** draft stacked PR [#11](https://github.com/nikitapoletaev02-ux/svt-av1-tritium/pull/11)  
**Branch:** `p1-6-chroma-spatial-prm`, based on P1.5.

Implemented:
- Store raw mean absolute U/V gradient and raw mean absolute deviation from the range-specific neutral chroma code per PRM cell.
- Compute U/V gradients with a one-chroma-sample halo across PRM cell boundaries.
- Normalize gradient and neutral excursion using bit-depth- and range-specific values: studio neutral 128×scale/nominal half-range 112×scale; full range uses the midpoint and half of its exact code span.
- Compose provisional chroma risk as the maximum response from variance, spatial gradient, and neutral excursion; keep raw measurements separately.
- Preserve P1.1 lower-tail shadow features, P1.2 independent tail summaries, and P1.3 ordered-PD temporal history.
- Add tests for flat neutral chroma, uniform saturated chroma with low local variance, chroma smoothing, and a boundary-aligned chroma transition.

Limits:
- This represents source chroma information, not chroma reconstruction error or a color-difference metric.
- The max-of-components mapping remains provisional and diagnostic-only; it does not change chroma QP or other encoder decisions.
- Human-rated saturated-color and chroma-boundary pairs are still required.

Validation:
- Static source review completed.
- Tests have not run; full build, sanitizers, E2E, decoder checks, profiling, and subjective calibration remain pending.

### P1.7 — Odd-dimension chroma preservation in immutable snapshots

**Code:** draft stacked PR [#12](https://github.com/nikitapoletaev02-ux/svt-av1-tritium/pull/12)  
**Branch:** `p1-7-odd-dimension-source-snapshot`, based on P1.6.

Finding:
- Snapshot copy previously used floor division for subsampled chroma plane dimensions, while SVT descriptors use ceil-divided dimensions. Odd-sized 4:2:0/4:2:2 sources could lose the final chroma row/column.

Implemented:
- Compute each plane's visible dimensions using ceil division by its subsampling factors.
- Preserve the final split 10-bit bit-increment byte for odd chroma widths.
- Add tests for odd 19×15 4:2:0 split 10-bit (including final chroma/bit-increment sample), 4:2:2 packed 10-bit, and 4:4:4 8-bit.
- Carry P1.1–P1.6 features, including ordered temporal history, range-aware shadow metrics, chroma gradient/excursion, and percentile tails.

Validation:
- Static copy-boundary review against the SVT picture-buffer descriptor geometry completed.
- Tests have not run; full build, GoogleTest, ASan/UBSan, E2E, odd-resolution memory profiling, and subjective calibration remain pending.

### P1.8 — Compact temporal source retention and optional full-source snapshot

**Code:** draft stacked PR [#14](https://github.com/nikitapoletaev02-ux/svt-av1-tritium/pull/14)  
**Branch:** `p1-8-compact-prm-source-retention`, based on P1.7.

Implemented:
- Compute spatial PRM directly from `enhanced_pic` at the beginning of Picture Analysis, before MCD/VMAF/denoise operations can modify the source.
- Capture quarter-resolution native-depth luma samples (one sample per 2×2 input region) into a reusable per-PCS buffer. Ordered PD temporal analysis consumes this compact buffer rather than a full YUV frame.
- Keep the single previous-frame history in EncodeContext. The per-PCS current sample plane is reused with its PCS object.
- Add `archive_quality_preserve_source` / CLI `archive-quality-preserve-source`. It implies `archive_quality` and retains the full immutable YUV source in each PCS only when explicitly requested for a future post-decode quality guard.
- Default compact mode does not allocate or retain a full YUV source snapshot.
- Preserve the P1.3 rule: temporal history is advanced only in ordered PD after display-order POC assignment; PA never updates shared history.
- Add unit coverage for compact sample non-aliasing/reuse, split and packed 10-bit native precision, odd 19×15 quarter-grid geometry, and temporal analysis from compact samples.
- Add E2E coverage for both compact mode and explicit full-source-preservation mode.

Memory model:
- Compact sample storage per PCS is `2 × ceil(width/2) × ceil(height/2)` bytes, plus the small PRM cell map. This is one quarter of a full-resolution 16-bit luma plane's storage.
- Full source retention remains substantially more expensive and can approach one native-depth YUV input frame per object in the PCS pool. The encoder warns when this opt-in mode is enabled.
- No measured peak-memory or throughput reduction is claimed until profiling is run.

Validation:
- Static call-order, ownership, and error-path review completed.
- Unit and E2E tests are registered but have not been built or run.
- Full C/C++ build, GoogleTest, ASan/UBSan, independent decoder, high-resolution memory profiling, and subjective calibration remain pending.


### Cross-stage validation status (2026-12-26)

- P1.0–P1.8 are represented by draft stacked PRs #5–#14. Their branch ancestry has been synchronized so each downstream branch includes the latest preceding branch head.
- At the last GitHub status check, PR #5 and #6 were `mergeable=true / clean`; PR #7–#12 returned `mergeable=unknown`. PR #14 returned `mergeable=true / clean` before the final packed-10-bit test commit; its updated head should be rechecked. `unknown` is neither a conflict result nor a successful mergeability check.
- No `pull_request` GitHub Actions workflow runs were returned for the inspected P1 PR head commits. CI has not been shown to pass.
- None of the new GoogleTest/E2E targets, full C/C++ builds, integrated ASan/UBSan, independent decoder checks, high-resolution memory profiles, or blinded subjective studies have been executed in the current environment.
- Main remains unchanged. All P1 changes remain on feature branches and open draft PRs.
