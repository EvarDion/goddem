# Goddem -- Bone VAT Animation System (Experimental Specification & Plan)

**Branch:** `BoneVATAnimations` in `W:\Work\Godot\goddem` and
`W:\Work\Godot\2dogMT` (created 2026-12-27 from `SATShadows` HEAD).  
**Baseline for engine work:** `goddem` `b4bfdabf05b6bd` (post-pin
`2026-12-27.1` documentation tip on `SATShadows`; official SAT workstream
complete). The release tag `goddem-sat-2026-12-27` remains pinned at
`9965507f58c885`; baseline tag `goddem-gdr-2026-12-26` and the stable BC4
branches/tags remain untouched.  
**Status:** EXPERIMENTAL -- active workstream. This is not a replacement for
the existing animation system. Existing functionality remains the default;
all experimental paths are opt-in and measured before any production
integration is considered.  
**Coding standard:** `docs/GodemCodingStandard.md` (single source of truth).
All new text/source files use UTF-8 with BOM for Windows/Visual Studio
compatibility.  
**Review gates:** Stop after every milestone below for owner review before
starting the next milestone.

**Milestones 1-6 complete, post-M6 10K benchmark prototype run, and
follow-up 10K attribution controls + 100-10K crossover sweep complete.
Option A (engine-native dual-path VAT animation) adopted as the integration
plan on 2026-12-28; Milestone 8 engine runtime foundation implemented and
M9/M10 partially implemented (section 24.6).**
Milestone 1 delivered the Bone VAT asset format, C# baker, skeleton asset /
compatibility signature, CPU reference validation, real-avatar bakes and
retargeting CPU tests. Milestone 2 delivered an isolated GDScript/RenderingDevice
GPU compute reconstruction + vertex-shader skinning prototype with rendered A/B
validation against stock AnimationPlayer on Vulkan. Milestone 3 delivered the
shared pose grouping/cache, per-pose batched multi-skeleton compute dispatch,
persistent palette/pose buffers, multi-mesh/material sharing and scenarios A-D
crowd validation (including synthetic reference-pose Model C). Milestone 4
delivered the compact quantised `bvat_quantized_v1` bitstream format
(smallest-three quaternion, range-quantised translation/scale, constant-track
elimination, C# baker/decoder/tests, CPU and GPU decode validation) with
measured storage and visual-error results (payload 4.52x / total animation
asset 2.38x smaller than RGBA16F baseline). Milestone 5 delivered configurable
phase quantisation for the shared-pose crowd path with exact-time control,
16/32/64-bucket sweeps at 100/500 characters, unique-pose reduction,
phase/palette/silhouette quality metrics and timing results. Milestone 6
delivered the common animation state/timebase API, a C# temporal signed-
distance-field SAT prototype and validator with yaw/elevation rows kept
separate, and a Vulkan GPU proof of concept driving Bone VAT skinning and a
linearly interpolated temporal SAT shadow from the same shared state. After
owner authorization to continue beyond milestone gates for an indication, a
10K MultiMesh VAT benchmark mode was added to the existing benchmark scene and
compared with the optimized built-in animation arm with SAT shadows (section
22). Follow-up attribution controls and a 100-10K crossover sweep were then
added and measured (section 23). No engine C++ or production animation/render
defaults were changed through section 23. Option A now moves the workstream
from prototype harnesses into the engine animation/render pipeline: keep
existing `AnimationPlayer`/`AnimationMixer`, `Skeleton3D` and skinned
`MeshInstance3D` nodes, add a VAT resolver behind the existing animator and a
global/per-entity switch, with external baking retained. See section 24 for
the updated architecture, decisions and M8-M11 roadmap.

---

# Specification

## 1. Objective

Implement an experimental GPU-driven skeletal animation system using Bone
Vertex Animation Textures (Bone VAT).

Instead of storing animated vertex positions, the system stores compact
per-bone transform data in GPU textures.

At runtime:

1. The GPU reads the animation data for a character's current animation time.
2. It reconstructs the animated bone transforms relative to the skeleton's
   reference pose.
3. It builds the required bone transformation palette.
4. The vertex shader uses that palette to skin the character's mesh.
5. Multiple characters using the same effective animation pose share the
   reconstructed bone palette.

The primary objective is to determine whether this architecture can
substantially reduce CPU animation overhead and support very large animated
crowds.

This began as an experiment, not an immediate replacement for the existing
animation system. Preserve existing functionality and establish measurable
comparisons before considering production integration. Following the
post-M6 attribution/crossover results and the downstream C# SurvivorDemo
review, Option A (section 24) is now adopted: VAT becomes an opt-in,
engine-native dual-path resolver inside the existing animation/render
pipeline rather than a replacement scene object or separate animator.

## 2. Core design

### 2.1 Reference pose

Every skeleton has a reference pose, normally its bind/rest pose.

All animation transforms are stored as offsets relative to this pose.

For each bone, store:

- Rotation relative to the reference rotation.
- Translation offset relative to the reference translation.
- Optional scale offset.

The reference pose is not duplicated in every animation frame.

For a bone with reference local transform:

`T_reference = (R_reference, P_reference, S_reference)`

And an animated transform:

`T_animated = (R_animated, P_animated, S_animated)`

Store the relative values:

- `R_delta = inverse(R_reference) * R_animated`
- `P_delta = P_animated - P_reference`
- `S_delta = S_animated / S_reference`

Reconstruct at runtime:

- `R_animated = R_reference * R_delta`
- `P_animated = P_reference + P_delta`
- `S_animated = S_reference * S_delta`

Use quaternion rotations. Do not interpolate Euler angles.

The implementation must use a consistent transform convention throughout the
baker, texture layout, reconstruction shader and skinning shader. Validate the
multiplication order against Godot's existing skeleton and bind-pose
conventions.

### 2.2 Animation keyframes

The initial implementation should use uniformly sampled animation frames.

Each animation clip contains:

- Clip identifier.
- Duration.
- Looping information.
- Sample rate.
- Bone count.
- Reference skeleton identifier.
- Bone transform data for each sample.

For each keyframe, store the relative transform of every bone.

At runtime, calculate:

`frame_position = animation_time * sample_rate`

Then:

- Determine the preceding and following samples.
- Calculate the interpolation fraction.
- Interpolate the two bone transforms.
- Reconstruct the final bone transform relative to the reference pose.

Interpolation:

- Rotation: quaternion SLERP, or NLERP where its visual error is acceptable.
- Translation: linear interpolation.
- Scale: linear interpolation where required.

Support looping correctly, including interpolation across the final-to-first
frame boundary.

Do not perform a search through arbitrary keyframes for every vertex. The
initial uniform sampling layout should allow direct frame indexing.

### 2.3 Texture representation

Store animation data in GPU-readable textures.

The first implementation should prioritise correctness and predictable
performance over extreme compression.

Recommended initial representation:

**RGBA16F, two texels per bone per keyframe.**

Texel A:
- Quaternion delta X.
- Quaternion delta Y.
- Quaternion delta Z.
- Quaternion delta W.

Texel B:
- Translation delta X.
- Translation delta Y.
- Translation delta Z.
- Uniform scale delta.

This provides a simple 32-bit-float-equivalent transform representation using
16 bytes per bone per sample.

The scale channel can be treated as 1.0 for skeletons that do not animate
scale.

Texture layout must provide deterministic addressing using:

- Skeleton identifier.
- Animation clip identifier.
- Keyframe index.
- Bone index.

Avoid requiring expensive dynamic texture searches or CPU-side lookups at
runtime.

The texture layout should support packing multiple clips and skeletons into
atlases or texture arrays where practical.

Document the addressing scheme and ensure it is compatible with Godot's
supported rendering backends, particularly WebGPU.

### 2.4 Compression experiment

Once the initial implementation works, add a second representation using
compact quantised bone transforms.

Investigate:

- Smallest-three quaternion encoding.
- Quantised translation offsets using per-track minimum and maximum ranges.
- Quantised scale offsets.
- Constant-track elimination.
- Per-bone translation and rotation ranges.
- Optional variable bit rates based on an error tolerance.

A target of approximately 16 bytes per bone per keyframe is a useful initial
compressed format, but do not compromise correctness to hit that number.

Measure actual storage and visual error against the uncompressed reference.

Keep the original RGBA16F representation available as a correctness baseline.

## 3. GPU animation reconstruction

### 3.1 Pose reconstruction

Implement a GPU compute path that reconstructs bone poses.

The compute shader should:

1. Receive a list of unique animation states.
2. Identify the clip and current animation time.
3. Fetch the required keyframe data.
4. Interpolate the relative bone transforms.
5. Reconstruct local bone transforms using the reference pose.
6. Calculate the final hierarchical bone transforms.
7. Generate the skinning palette using the inverse bind transforms.

The result should be a contiguous GPU buffer containing reconstructed bone
palettes.

Each palette must be addressable by a pose identifier.

The vertex shader should be able to retrieve a character's palette using its
assigned pose identifier.

Do not dispatch one compute job per character.

Batch reconstruction across all unique poses in the frame.

### 3.2 GPU skinning

Implement normal skeletal GPU skinning in the vertex shader.

Each vertex should use its existing:

- Bone indices.
- Bone weights.
- Vertex position.
- Vertex normal.
- Other required vertex attributes.

Use the reconstructed palette to perform weighted skinning.

Support the normal multi-bone influence configuration used by Godot meshes.

The implementation must correctly handle:

- Position deformation.
- Normal deformation.
- Multiple bone influences.
- Different meshes using the same skeleton.
- Different materials and textures using the same animation pose.

Do not assume that sharing a bone palette means sharing the skinned vertex
output.

Different meshes or skin weights still need their own skinning calculations.

However, they should be able to reuse the same reconstructed bone palette.

### 3.3 Optional shared skinned geometry experiment

After the basic vertex-shader skinning implementation is working, investigate
a further optimisation.

If multiple characters use:

- The same mesh.
- The same skin weights.
- The same skeleton.
- The same effective pose.

It may be possible to skin the mesh once into a shared GPU vertex buffer and
render multiple instances using that result.

This is an optional second-stage experiment.

Do not make it a prerequisite for the initial implementation.

Measure whether the additional compute and buffer-management costs are
worthwhile.

## 4. Shared animation poses

This is one of the most important parts of the experiment.

The system must not assume that 10,000 characters represent 10,000 independent
animation calculations.

In a crowd, many characters will be playing the same animation.

For example:

- 3,000 characters walking.
- 2,000 characters standing idle.
- 1,500 characters running.
- 1,000 characters turning.
- The remaining characters playing other clips.

Characters may have different meshes, materials, textures, colours and world
transforms while sharing the same skeleton animation.

### 4.1 Pose grouping

Group characters by their effective animation state.

A compatible pose group must have matching:

- Skeleton hierarchy and reference pose.
- Animation clip.
- Animation time or phase.
- Playback speed.
- Animation blend state.
- Any other parameter that changes the resulting bone transforms.

Characters with different mesh geometry or materials may still share the same
bone palette.

Characters with different IK, ragdoll, physics or procedural bone
modifications must not incorrectly share a palette.

### 4.2 Pose reconstruction cache

Create a pose cache for the current frame.

Each unique animation state receives a pose identifier.

The GPU reconstructs each unique pose once.

Characters then reference the resulting palette.

The intended architecture is:

`Character instances -> Animation state grouping -> Unique pose list -> GPU pose reconstruction -> Shared bone palettes -> Character GPU skinning`

The pose grouping should be efficient and avoid excessive CPU-side sorting or
allocation.

Reuse persistent buffers where possible.

Avoid allocating new resources for every frame.

### 4.3 Animation phase sharing

Exact animation time will prevent characters with slightly different phases
from sharing a pose.

Investigate optional phase quantisation.

For example:

- 16 phase buckets.
- 32 phase buckets.
- 64 phase buckets.

Characters playing the same looping clip can be assigned to the nearest phase
bucket.

This allows many characters to share a reconstructed pose while retaining
enough animation variation to avoid an obviously synchronised crowd.

Make phase quantisation configurable.

Test it independently so that its performance and visual consequences are
measurable.

For close-up characters, retain exact animation time if necessary.

For distant characters, phase quantisation may be acceptable.

Do not assume that phase quantisation is automatically beneficial. Measure the
number of unique poses it eliminates and its effect on animation quality.

## 5. Shared animation timeline and SAT shadows

The animation system should be designed so that it can eventually drive the
SAT shadow system using the same animation clock.

The objective is to prevent skeletal animation and animated shadow data from
becoming desynchronised.

Each character should have a common animation state containing:

- Clip identifier.
- Animation time.
- Playback speed.
- Looping state.
- Phase.
- Blend state.

The skeletal animation and SAT animation systems should evaluate this same
state.

### 5.1 SAT integration preparation

Do not make the first Bone VAT implementation dependent on SAT changes.

However, design the clip and animation-time interfaces so that SAT can use
them later.

The eventual SAT implementation should support temporal SDF samples
associated with the same animation timeline.

For example:

- Reference shadow SDF.
- Subsequent shadow SDF samples.
- Matching animation clip duration and timebase.

The shadow system may use fewer samples than the skeletal animation system if
its visual interpolation error remains acceptable.

The key requirement is a shared timebase, not necessarily identical sample
counts.

### 5.2 Future SDF interpolation

A future experiment should interpolate between two SDF samples:

`D(t) = D0 + (D1 - D0) * alpha`

The result should be compared against shadows baked from the actual
intermediate skeletal poses.

Do not assume that linearly interpolating two distance fields always
produces an accurate signed distance field.

Measure silhouette error, particularly when limbs cross, separate or change
the topology of the projected silhouette.

The SAT system also has yaw and elevation dimensions. Preserve these as
separate sampling dimensions rather than mixing angular interpolation into
the first Bone VAT implementation.

## 6. Animation baking tool

Implement a baker that converts existing Godot skeletal animation clips into
Bone VAT textures.

The baker should:

1. Load a skeleton and its reference pose.
2. Load the selected animation clips.
3. Sample each clip at the configured sample rate.
4. Evaluate every bone at each sample.
5. Convert each bone transform into a delta relative to its reference pose.
6. Encode the data into the selected texture format.
7. Generate metadata describing clips, skeletons, durations, bone counts and
   texture offsets.
8. Validate that the generated data can be reconstructed.

The baker must support multiple clips per skeleton.

Initial test clips should include:

- Idle.
- Walk.
- Run.
- Turn.
- At least one clip with significant upper-body and lower-body movement.

The baker should also be able to export a reference animation for visual
comparison.

Provide a configurable sample rate.

Start with 30 samples per second, then test lower and higher rates.

Do not assume 30 FPS is sufficient for every animation.

## 7. Reference and correctness testing

Before performance optimisation, verify that the GPU reconstruction matches
the original animation.

Create a comparison mode that renders:

- Original Godot skeletal animation.
- Bone VAT animation.

Use identical:

- Mesh.
- Skeleton.
- Camera.
- Animation clip.
- Animation time.
- Material.
- Lighting.

Test at multiple animation times, including between keyframes.

Measure and report:

- Maximum vertex position error.
- Mean vertex position error.
- Maximum vertex normal error where practical.
- Bone transform error.
- Visual silhouette differences.

Test foot contact and ground penetration carefully.

The system should not introduce visible discontinuities when looping.

Check that different mesh variants using the same skeleton produce correct
results.

## 8. Performance benchmark

The primary purpose is to measure whether GPU Bone VAT can outperform the
existing animation pipeline.

Create repeatable benchmark scenes with:

- 100 characters.
- 500 characters.
- 1,000 characters.
- 2,500 characters.
- 5,000 characters.
- 10,000 characters.

If practical, test beyond 10,000.

Use the same character models and animation clips across all implementations.

Include both:

1. Identical mesh instances.
2. Multiple visually different meshes using the same skeleton and animation
   clips.

The second test is particularly important because the system must support
different character appearances without recalculating the same bone pose
unnecessarily.

### 8.1 Comparison implementations

Compare:

- Existing AnimationPlayer.
- Existing PerformanceAnimator.
- Bone VAT with GPU pose reconstruction and GPU skinning.
- Bone VAT with shared pose reconstruction.
- Bone VAT with shared pose reconstruction and phase quantisation.

If practical, include a CPU-generated shared-pose palette as an intermediate
baseline.

### 8.2 Benchmark configurations

Test at least these scenarios:

**Scenario A -- Worst case**

Every character has an independent animation state and phase.

This measures the cost of the system when pose sharing is unavailable.

**Scenario B -- Common crowd**

Characters share a small collection of clips but have varied animation phases.

This measures the benefits of grouping and phase quantisation.

**Scenario C -- Highly shared crowd**

Large groups of characters use the same clip and phase.

This measures the maximum benefit of shared pose reconstruction.

**Scenario D -- Mixed character models**

Different meshes, materials and textures share compatible skeletons and
animation states.

This verifies that appearance differences do not prevent bone palette reuse.

### 8.3 Metrics

Record:

- Average FPS.
- Frame time.
- CPU frame time.
- GPU frame time where available.
- Animation evaluation time.
- Pose grouping time.
- GPU reconstruction time.
- Skinning/rendering time where measurable.
- Number of unique poses.
- Number of characters sharing each pose.
- Number of GPU compute dispatches.
- Bone palette memory.
- Animation texture memory.
- Total animation asset size.
- Upload and buffer update costs.

Do not report FPS alone.

The most important result is how the animation cost scales as the number of
characters increases.

## 9. Performance optimisation requirements

Avoid the following:

- One compute dispatch per character.
- CPU evaluation of every bone every frame.
- Repeated reconstruction of identical poses.
- Dynamic allocation of pose buffers every frame.
- Per-vertex searches through animation keyframes.
- Unnecessary CPU-to-GPU uploads.
- Repeated texture reads for the same bone data where a shared palette can be
  used.
- Excessive synchronisation between CPU and GPU.
- Unnecessary conversion between transform formats.

Use persistent GPU buffers and batch work.

Keep the animation data compact and GPU-friendly.

Measure the cost of pose reconstruction separately from vertex skinning.

Do not assume that compute reconstruction is faster than direct
vertex-shader reconstruction. Implement the compute-palette approach first,
then optionally benchmark direct vertex-shader reconstruction for comparison.

## 10. Platform requirements

The implementation must be compatible with Goddem's target rendering
platforms.

Prioritise:

- Vulkan desktop.
- WebGPU.
- Android/WebGPU where supported.

Do not depend on features that are unavailable in the WebGPU target path.

Avoid relying on hardware ray tracing or specialised GPU features.

Use standard texture sampling, storage buffers and compute functionality
supported by the intended backends.

If a platform does not support the preferred texture or buffer format, provide
an appropriate fallback.

## 11. Suggested implementation stages

### Stage 1 -- Basic Bone VAT

- Implement the animation baker.
- Store reference-relative bone transforms in RGBA16F textures.
- Implement GPU interpolation.
- Reconstruct bone palettes.
- Implement GPU vertex skinning.
- Verify against the original Godot animation.

Deliverable: a working animated character using Bone VAT.

### Stage 2 -- Shared pose reconstruction

- Add animation-state grouping.
- Build a unique pose list.
- Reconstruct each unique pose once.
- Allow multiple character instances to reference the same palette.
- Test multiple meshes and materials.

Deliverable: a crowd using shared bone palettes.

### Stage 3 -- Quantisation and compression

- Add compact quaternion encoding.
- Add quantised translation and scale.
- Add constant-track elimination.
- Measure memory and visual error.

Deliverable: compressed Bone VAT assets with measured quality and memory
costs.

### Stage 4 -- Phase quantisation

- Add configurable phase buckets.
- Test 16, 32 and 64 phase buckets.
- Compare unique pose counts and performance.
- Assess visual synchronisation and animation quality.

Deliverable: an optional crowd animation optimisation.

### Stage 5 -- SAT timeline integration

- Expose the common animation state to SAT.
- Prototype temporally sampled SDF shadow data.
- Interpolate SDF samples using the shared animation time.
- Compare against shadows generated from actual intermediate poses.

Deliverable: a proof of concept for synchronised skeletal and SAT animation.

### Stage 6 -- Optional shared skinned geometry

- Investigate skinning identical mesh/weight/pose combinations once.
- Store the resulting geometry in a reusable GPU buffer.
- Render multiple instances from that result.
- Compare against ordinary vertex-shader skinning.

Deliverable: measured results showing whether shared skinning is worthwhile.

## 12. Acceptance criteria

The experiment is successful when:

1. A character can be animated entirely from Bone VAT data without CPU bone
   evaluation every frame.
2. The reconstructed animation is visually equivalent to the original within
   a documented error tolerance.
3. Different meshes using the same compatible skeleton can share reconstructed
   bone palettes.
4. Multiple characters using the same effective animation pose do not trigger
   duplicate pose reconstruction.
5. The system supports multiple animation clips and correct looping.
6. The implementation works on the intended WebGPU and Vulkan paths.
7. Performance is measured against AnimationPlayer and PerformanceAnimator at
   identical crowd sizes.
8. Animation texture storage, GPU palette memory and CPU/GPU costs are
   reported separately.
9. The experiment identifies the point at which GPU reconstruction, pose
   sharing or skinning becomes the bottleneck.

Do not integrate the experimental implementation into the production animation
path until the benchmark results demonstrate a meaningful advantage.

## 13. Important architectural principle

Keep these operations separate:

- Animation asset storage.
- Animation-time evaluation.
- Pose grouping.
- Bone transform reconstruction.
- Skinning.
- Instance rendering.
- SAT shadow reconstruction.

This separation is important because the biggest performance improvement may
not come from compression alone.

Compression reduces animation storage and bandwidth.

GPU reconstruction removes CPU animation evaluation.

Shared pose reconstruction eliminates redundant bone calculations.

Shared skinned geometry may eliminate redundant vertex deformation for
identical meshes.

Measure these gains independently so that we know which optimisations are
actually responsible for the performance improvement.

**The primary hypothesis to test is that a crowd of 10,000 characters may
require only a relatively small number of unique GPU bone-pose reconstructions
per frame, even though it contains 10,000 independently positioned and
rendered character instances.**

## 14. Additional Requirement: Animation Retargeting Across Compatible Skeletons

### Objective

A single Bone VAT animation asset must be reusable across multiple character
skeletons that share a compatible bone hierarchy, even when their
reference/bind-pose bone transforms and proportions differ.

The system must not assume that an animation asset belongs to one specific
skeleton instance.

### 1. Separate animation data from skeleton data

Animation assets must contain:

- Ordered bone transform tracks.
- Relative rotation deltas.
- Relative translation deltas.
- Optional scale deltas.
- Animation timing and interpolation information.
- A skeleton compatibility identifier.

Skeleton assets must independently contain:

- Bone hierarchy.
- Bone ordering.
- Reference/rest-pose local transforms.
- Inverse bind transforms.
- Bone names or stable bone identifiers.
- Optional retargeting metadata.

The animation asset must not contain absolute transforms that assume one
particular character's reference pose.

### 2. Skeleton compatibility

Support reuse when skeletons have:

- The same bone count.
- The same bone ordering or an explicitly defined mapping.
- The same compatible parent-child hierarchy.
- Matching semantic bone identities.
- Compatible local coordinate conventions.

Bone count alone is not sufficient to establish compatibility.

Create a skeleton compatibility signature based on bone identities, ordering
and hierarchy.

Different reference-pose transforms and bone proportions must not invalidate
an otherwise compatible animation.

### 3. Per-skeleton reconstruction

For each skeleton, reconstruct animated local transforms using its own
reference pose and the shared animation deltas.

For example:

`AnimatedLocalTransform = SkeletonReferenceTransform * AnimationDelta`

Implement the correct transform composition for Godot's local transform
conventions.

Calculate the final hierarchical transforms using that skeleton's own
hierarchy and reference data.

Generate skinning palettes using that skeleton's own inverse bind transforms.

This ensures that the same animation can produce different final bone matrices
for different character proportions.

### 4. Translation adaptation

Implement direct translation-delta application as the initial default.

Add optional per-skeleton translation adaptation parameters for later testing.

Investigate:

- Uniform translation scaling.
- Per-bone translation scaling.
- Parent-relative scaling.
- Semantic retargeting rules for limbs and torso.

Do not require retargeting for compatible skeletons with sufficiently similar
proportions.

### 5. Shared-pose grouping

Pose reconstruction sharing must account for the skeleton's reference-pose
identity.

Characters may share an animation asset and animation time but must not share a
reconstructed bone palette when their reference transforms differ.

Group reconstruction jobs by:

- Skeleton reference-pose identity.
- Animation asset and clip.
- Animation time or phase.
- Playback speed.
- Blend state.
- Retargeting/adaptation parameters.
- Procedural modifications.

Characters with the same effective skeleton pose may share a palette,
regardless of mesh material or texture.

Characters with different reference poses must reconstruct separate palettes,
even when using the same animation asset.

### 6. Required test

Create at least three character models:

- Model A: standard Mixamo proportions.
- Model B: same Mixamo bone hierarchy but different limb and torso proportions.
- Model C: same Mixamo hierarchy with a substantially different reference pose.

Apply the same Bone VAT animation asset to all three.

Verify:

- Correct animation playback.
- Correct local bone reconstruction.
- Correct skinning using each model's inverse bind transforms.
- No dependence on the original model's absolute reference transforms.
- No unexpected bone displacement or deformation.

Also test a skeleton with a different bone ordering and verify that the
compatibility system rejects it or applies an explicit mapping.

### Acceptance criterion

One baked animation asset must be usable by multiple compatible skeletons
without rebaking the animation for each model.

Each skeleton must reconstruct its own correct bone palette from the shared
relative animation data.

---

# 15. Critical review, architecture findings and milestone plan

## 15.1 Repository findings (verified before coding)

These findings are based on the actual tree at the branch point, not
assumptions.

1. **Existing GPU animation is GDR track evaluation, not Bone VAT.**
   `core/goddem/gdr/` provides stage switches and animation-LOD scheduling.
   `servers/rendering/renderer_rd/shaders/gdr_animation.glsl` evaluates raw
   position/rotation/scale tracks per skeleton instance in a compute pass and
   writes skin matrices into the skeleton atlas
   (`servers/rendering/renderer_rd/storage_rd/mesh_storage.cpp`). It does not
   store reference-relative Bone VAT textures and does not share reconstructed
   poses between instances. Existing GDR behaviour remains the default and is
   not modified by this experiment.
2. **Existing GPU skinning is M4 batched compute skinning.**
   `shaders/skeleton.glsl` reads bone transforms from the skeleton atlas and
   skins vertices (position/normal/tangent, 4 or 8 influences) into a shared
   vertex pool. The new Bone VAT runtime must be a separate, opt-in path; the
   existing M4/mesh pipeline remains untouched unless a later milestone
   explicitly integrates it.
3. **Transform convention to validate:** Godot stores row-major affine rows
   (`12` floats per bone) and composes `global = parent_global * local`
   (`compose_affine(global, local)` in `gdr_animation.glsl` and
   `Skeleton3D::_skeleton_compose_affine`). glTF parsing in the existing
   toolkit uses column-vector `Matrix * vector` with the same local=parent*local
   composition; quaternions are XYZW in both. The baker and CPU reference must
   pin `R_delta = inverse(R_ref) * R_anim` and `local_anim = (R_ref*R_delta,
   P_ref+P_delta, S_ref*S_delta)`.
4. **Reusable C# glTF infrastructure exists in `2dogMT/twodog.sat/Gltf/`:**
   `GltfDocument` parses nodes, skins, meshes and animations;
   `ClipSampler` samples local/world matrices; `GltfGeometry` performs CPU
   linear-blend skinning. The new `twodog.bonevat` project reuses these files
   through assembly friendship rather than duplicating the parser. Minimal
   additions are needed for optional normals and explicit glTF interpolation
   mode metadata; existing SAT behaviour remains unchanged.
5. **Real avatar assets:** all four benchmark avatars
   (`dwarf-berserker`, `dwarf-knight`, `elf-hunter`, `human-priest`) have
   exactly 22 joints named and ordered identically, with the same parent
   hierarchy and reference rotations. Their rest translations/proportions
   differ (for example dwarf vs elf/human), which supplies Model A/B coverage
   without rebaking. Their clips are `Idle` (2.5 s), `Walk` (1.3333 s) and
   `Run` (0.9333 s), all exact multiples of 1/30 s. **No `Turn` or dedicated
   upper/lower-body clip exists in the current assets**; synthetic clips in
   tests cover those cases until authored assets exist.
6. **Model C (different reference pose)** is not present in the asset set.
   Milestone 1 synthesizes a compatible skeleton variant with changed rest
   transforms and recomputed inverse bind matrices in CPU tests; visual
   validation in Milestone 2 uses the same generated variant.
7. **DDS RGBA16F is a valid Godot texture path:** the fork's DDS loader
   accepts legacy FourCC `DDFCC_RGBA16F` (113) and DX10
   `DXGI_R16G16B16A16_FLOAT`, so the baker can emit an RGBA16F DDS directly
   (`DDFCC_RGBA16F`, 8 bytes/texel) without custom runtime decode. Texture
   layout is 2D and small enough for WebGPU limits: `width = 2 * bone_count`
   (44 for current assets), `height = sum(clip frame_count)` (143 for all three
   clips at 30 Hz).
8. **PerformanceAnimator is retired in this tree** (owner decision
   2026-12-18, recorded in `Plans/projectplan.md` and `benchmarks.md`). It is
   not an available comparison implementation. The benchmark arm will compare
   stock `AnimationPlayer`, the existing GDR GPU animation path (as the
   engine-native GPU baseline), and Bone VAT arms; if a legacy
   PerformanceAnimator binary/asset is required, it is an explicit follow-up
   gap rather than something reimplemented here.
9. **GPU coordination:** all GPU runs/benchmarks must go through
   `gpu-lock` (`--access exclusive` for benchmarks). Milestone 1 is pure
   managed C# (no GPU use).

## 15.2 Settled initial design decisions

1. **Animation asset vs skeleton asset are separate files.** The animation
   asset holds only clip timing, texture addressing, relative bone deltas and
   a skeleton compatibility signature. It never stores rest transforms or
   inverse bind matrices. Each model has a skeleton asset with hierarchy,
   reference local TRS and inverse bind matrices. One animation asset is
   reused by all compatible skeletons with the same signature.
2. **Skeleton compatibility signature** is a SHA-256 over the ordered list of
   `index:bone_name:parent_index` records (with explicit version prefix). It
   intentionally excludes reference/rest transforms and proportions. A
   different bone count, ordering, name or parent hierarchy changes the
   signature and rejects reuse unless an explicit mapping is added later.
3. **RGBA16F layout:** 2D texture, `width = 2 * bone_count`, each keyframe is
   one row. Clip `row_offset` gives the first row; frame `f` is row
   `row_offset + f`; bone `b` uses column `b * 2` for quaternion delta XY ZW
   and column `b * 2 + 1` for translation delta XYZ + uniform scale delta.
   Addressing is deterministic texel fetch: no binary key search and no
   per-vertex clip lookup.
4. **Uniform sampling:** `frame_count = max(2, round(duration * sample_rate))`
   for looping clips; sample times are `i / sample_rate` and the effective
   looping period is `frame_count / sample_rate`. For non-looping clips,
   `frame_count = max(2, ceil(duration * sample_rate) + 1)` with clamping at
   the last sample. Metadata records both the source duration and effective
   duration. Runtime interpolation:
   - looping: `p = mod(time * sample_rate, frame_count)`, `i0 = floor(p)`,
     `i1 = (i0 + 1) % frame_count`, `alpha = p - i0`;
   - non-looping: `p = clamp(time * sample_rate, 0, frame_count - 1)`,
     `i0 = floor(p)`, `i1 = min(i0 + 1, frame_count - 1)`, `alpha = p - i0`.
   Rotation interpolation uses shortest-path SLERP in the CPU reference
   (shader may use NLERP if measured error is acceptable); translation and
   scale are linearly interpolated. Sign-flipped quaternion keys are handled
   by the interpolation shortest-path dot check.
5. **Scale delta** is stored as one scalar: the mean per-axis ratio
   `S_anim / S_ref`; current assets have identity/no scale channels. This is
   exact for uniform scale; non-uniform animated scale is documented as a
   limitation for the initial RGBA16F baseline.
6. **Rounding/half-float quantization** is part of the measured error. The
   CPU reference decodes the baked RGBA16F half data before interpolation so
   validation measures what the GPU will see, not idealized float32 data.
7. **Retargeting initial mode** is direct translation-delta application:
   `P_anim = P_ref_skeleton + P_delta` using each skeleton's own rest pose
   and hierarchy. Optional translation scaling/adaptation parameters are
   deferred to the retargeting milestone after the direct baseline is measured.
8. **Do not touch production animation or renderer defaults** until measured
   results justify integration. Milestone 1 adds no engine binary/runtime
   changes.

## 15.3 Milestones and review gates

Each milestone ends here for owner review before the next starts.

- [x] **Milestone 1 -- Bone VAT asset format + baker + CPU reference (Stage 1A).**
  Completed (commit `2dogMT` `24e59da6`, `goddem` `d30510552861d3`; details section 16).
  RGBA16F layout/DDS writer, animation + skeleton metadata schemas, skeleton
  compatibility signature, baker for glTF clips (configurable sample rate,
  looping, multiple clips), CPU sampler/reconstructor/palette reference,
  validation metrics against direct glTF sampling, synthetic and real-avatar
  tests, retargeting tests for compatible skeleton A/B/C and rejection of
  incompatible ordering, baked sample assets for Idle/Walk/Run. Deliverable:
  reproducible baked assets + tests/reports; no GPU runtime yet.
- [x] **Milestone 2 -- GPU compute reconstruction + GPU skinning + equivalence
  (Stage 1B).** Opt-in engine/rendering path (or isolated experimental path)
  that loads the Milestone 1 texture/skeleton data, batched compute
  reconstruction into a palette buffer, GPU skinning, rendered A/B comparison
  against stock AnimationPlayer, error/silhouette report, Vulkan desktop first
  and WebGPU compatibility check. Deliverable: one working animated character
  and measured correctness on Vulkan.
- [x] **Milestone 3 -- Shared pose reconstruction + multi-mesh/material
  (Stage 2).** Unique animation-state grouping, per-frame pose cache,
  persistent buffers, palette identifiers, duplicate-reconstruction counters,
  multi-model sharing, pose grouping including skeleton reference-pose
  identity (retargeting requirement tests). Deliverable: crowd using shared
  bone palettes.
- [x] **Milestone 4 -- Quantisation and compression (Stage 3).** Smallest-three
  quaternion, quantized translation/scale with track ranges, constant-track
  elimination, error-vs-size measurements against RGBA16F baseline.
- [x] **Milestone 5 -- Phase quantisation (Stage 4).** Configurable 16/32/64
  buckets, unique-pose reduction and visual quality/performance measurements.
- [x] **Milestone 6 -- SAT timeline integration (Stage 5).** Shared animation
  state/timebase API; temporal SDF prototype and interpolation error vs
  actual intermediate poses; yaw/elevation remain separate dimensions.
- [x] **Post-M6 10K benchmark prototype indication (owner-authorized extension).**
  Completed (`goddem` `78de3597e1d43a`; details section 22): 10,000 Walk avatars
  with SAT single96 shadows, VAT MultiMesh prototype vs optimized built-in arm,
  3 alternating pairs. Not the full matrix below and not isolated VAT-vs-batching.
- [ ] **Milestone 7 -- Optional shared skinned geometry (Stage 6).** Measure
  shared skinning vs ordinary GPU skinning; keep only if beneficial. Deferred:
  evaluate under Milestone 9 engine-managed VAT rendering only if it remains
  useful; superseded in priority by the Option A engine integration milestones
  below.
- [x] **Post-M6 attribution controls + crowd-size crossover (2026-12-28).**
  Completed: 10K 7-arm attribution matrix (original/frozen/flat parity/VAT
  frozen/plain MultiMesh floor) and 100-10K original vs VAT crossover, 3
  repetitions each; results in `tests/bonevat/benchmark_attrib/` and section 23.
- [x] **Milestone 8 -- Engine VAT runtime foundation (Option A Phase 1).**
  Implemented (details sections 24.4/24.6, `tests/bonevat/engine_vat/`):
  external baked asset loader + signature validation, global project
  setting/Engine API switch, per-entity override, dual-path
  `AnimationMixer`/`AnimationPlayer` VAT resolver via existing GDR GPU
  animation path, stock `MeshInstance3D`/material/SAT rendering preserved,
  preserved skeleton bones with legacy fallback/escalation, diagnostics.
  Validation: 4/4 skeleton binding, Idle/Walk, mixed override, SAT shadows
  runner, counter_ok=true; visual A/B near-match.
- [ ] **Milestone 9 -- Engine-managed VAT batch rendering + hybrid escalation
  (Option A Phase 2).** PARTIAL: engine-managed rendering now uses the stock
  GDR skeleton atlas/skinning/materials/props/shadows/culling with
  moving-root/terrain compatibility and explicit/automatic legacy escalation
  for modifiers/overrides/blends/CPU attachments; **dedicated engine
  MultiMesh/instancing batching is not implemented** and 10K engine-path
  performance is currently slower than legacy (19.2 FPS engine VAT vs ~33.5
  optimized legacy; 100k draws/4 GB VRAM). Batching/performance follow-up
  remains before M9 completion.
- [ ] **Milestone 10 -- SAT/temporal shadow asset + shared timeline integration
  (Option A Phase 3).** PARTIAL: shared animation/shadow timeline is preserved
  because `AnimationPlayer` still owns playback time/events while VAT resolves
  poses; existing SAT shadow path runs with engine VAT (counter_ok=true in
  harness). Engine-side external SAT/temporal SDF asset runtime/API and
  engine-managed shadow path are not implemented; survivor `LivingShadowField`
  can continue to consume its existing SAT assets/phase via AnimationPlayer
  state.
- [ ] **Milestone 11 -- SurvivorDemo adoption, parity validation and release pin
  (Option A Phase 4).** Add VAT choice to SurvivorDemo's existing animation
  switch, bind external baked assets, validate workers/animals/gameplay
  overrides/ragdolls/moving units/SAT shadows/performance, then build/tag/pin
  the engine release for downstream testing. Details section 24.4.
- [ ] **Benchmark validation (across Milestones 3-11):** 100/500/1K/2.5K/5K/10K
  scenes, Scenario A-D, all metrics in section 8.3, compared against
  AnimationPlayer and GDR GPU animation; GPU lock always exclusive. Partial:
  10K Walk + SAT-shadow indication and 100-10K crossover for original vs VAT
  measured; Scenario A-D, engine-integrated VAT arms and SurvivorDemo acceptance
  remain open.

---

# 16. Milestone 1 status and results

**Status:** MILESTONE 1 IMPLEMENTED -- READY FOR OWNER REVIEW. No engine C++
or GPU runtime files were modified in this milestone; the next milestone
(Milestone 2: GPU compute reconstruction + GPU skinning + visual equivalence)
must wait for review.

## 16.1 Deliverables implemented

### 2dogMT `twodog.bonevat` (new project)

- `twodog.bonevat.csproj` -- net10.0 library referencing `twodog.sat` (friend
  assembly reuse of the existing glTF parser/sampler/geometry; no duplicated
  parser).
- `BoneVatModels.cs` -- bake options, animation metadata (`bvat_animation_v1`),
  skeleton metadata (`bvat_skeleton_v1`), retargeting metadata, validation
  report, bake result and metadata/skeleton/DDS writer.
- `BoneVatMath.cs` -- XYZW quaternion algebra, stable relative-angle metric,
  SLERP, delta reconstruction formulas, matrix conversion, affine inverse.
- `BoneVatSkeleton.cs` -- separate skeleton asset with ordered bone
  identities/hierarchy, reference local TRS, inverse bind matrices (row-major
  in JSON), glTF skin ingestion, multi-skin compatibility checks, versioned
  SHA-256 compatibility signature (bone names/order/parents only), JSON
  save/load and `IsCompatible`.
- `BoneVatDds.cs` -- single-level RGBA16F DDS writer (legacy FourCC 113,
  tightly packed 8-byte texels, pitch = width * 8).
- `BoneVatCpuReference.cs` -- direct-indexed frame addressing (looping wrap and
  non-loop clamp), half-float texel fetch, SLERP/linear delta interpolation,
  reference-relative local reconstruction, hierarchical FK world matrices,
  inverse-bind skin palettes, rest-pose world matrices.
- `BoneVatValidator.cs` -- compares reconstructed local/world bone transforms
  and skinned vertex positions/normals against direct glTF sampling,
  including between-keyframe times and loop-boundary wrap.
- `BoneVatBaker.cs` -- configurable clips/sample rate/looping; uniform sample
  rows; delta encoding (`R_delta = inv(R_ref) * R_anim`, `P_delta = P - P_ref`,
  uniform scale ratio); packs all selected clips into one RGBA16F texture
  (`width = 2 * bones`, rows = concatenated clip frames); runs validation and
  returns/writes animation + skeleton assets.

### 2dogMT `twodog.bonevat.tests` (new project)

- `twodog.bonevat.tests.csproj` and `BoneVatTests.cs`: 8 regular tests + 1
  environment-gated real-bake/sample-rate sweep test (9 total). Coverage:
  synthetic GLB layout/deltas/DDS, loop wrap/non-loop clamp, sample-rate frame
  counts, failure cases (missing/duplicate clip, no animations, invalid rate),
  skeleton signature invariance/rejection/reparenting, skeleton JSON roundtrip,
  real avatar full Idle/Walk/Run bake validation, shared-animation retargeting
  across Model A/B/C, incompatible ordering rejection, and env-gated output.
- `twodog.sat/Gltf/ClipSampler.cs` -- added `GltfLocalTransform` /
  `SampleLocalTransform` (normalized TRS), STEP support and explicit
  CUBICSPLINE rejection; existing SAT world sampling semantics preserved.
- `twodog.sat/Gltf/GltfDocument.cs` -- parse optional `NORMAL` accessor and
  glTF sampler interpolation mode.
- `twodog.sat/Gltf/GltfGeometry.cs` -- retain optional normals; added internal
  `WorldPositions(Mat4[] world)` and `WorldNormals(Mat4[] world)` overloads
  reusing the existing linear-blend skinning path for validation.
- `twodog.sat/twodog.sat.csproj` -- friend assembly entries for
  `twodog.bonevat` and `twodog.bonevat.tests`; `2dog.slnx` lists the two new
  projects.

### Generated Milestone 1 assets (non-git harness directory)

`W:\Work\Godot\animation-bench-webgpu\bonevat\`:

- `human-priest_all.bvat.json` / `.bvat.dds` -- canonical animation asset for
  Idle/Walk/Run at 30 Hz: 44 x 143 RGBA16F texels = 50,336 bytes payload
  (50,464-byte DDS including 128-byte header). Animation JSON carries only
  clip timing/addressing and skeleton signature (no reference transforms).
- `human-priest_all.skeleton.json` -- reference pose + inverse binds for
  human-priest.
- `dwarf-berserker.skeleton.json`, `dwarf-knight.skeleton.json`,
  `elf-hunter.skeleton.json` -- compatible skeleton assets sharing the same
  signature `bvat-sk-v1:0f0e25d22a7d1847592f48b63425f2c2086e1369d008e1eacf915c2220f04257`.
- `human-priest_all.validation.json` -- validation metrics.
- `human-priest_Walk.sample_rates.json` -- 15/30/60/120 Hz Walk sweep.

## 16.2 Verification results

### Automated tests

- `dotnet test W:\Work\Godot\2dogMT\twodog.bonevat.tests\twodog.bonevat.tests.csproj --nologo -v minimal`
  (normal run): **8 passed, 0 failed, 1 environment-gated skipped**
  (`BONEVAT_BAKE_OUT` unset).
- Same test project with `BONEVAT_BAKE_OUT=W:\Work\Godot\animation-bench-webgpu\bonevat`
  and filter `WriteRealBake`: **1 passed, 0 failed**; generated files above.
- SAT regression after shared glTF edits:
  `dotnet test ...\twodog.sat.tests\twodog.sat.tests.csproj`: **21 passed,
  0 failed, 2 environment-gated skipped** (same as pin 2026-12-27.1).
- Build warnings: **0 warnings / 0 errors** for `twodog.bonevat.tests` and
  its project references.
- Godot DDS loader check (pinned `godot.windows.editor.x86_64.mono.console.exe`
  `--headless`, gpu-lock exclusive): `Image.load_dds_from_buffer` returned
  OK (`err=0`), size `(44, 143)`, format `15` (RGBAH), non-zero quaternion
  texels verified; no shader/GPU rendering path touched in M1.
- Encoding check: all new/modified `.cs`, `.MD`, `.csproj` and `.slnx` source
  files are UTF-8 with BOM (generated JSON metadata is UTF-8 without BOM, as
  engine metadata).

### Real avatar validation (30 Hz, all three clips)

`human-priest_all.validation.json` (54 sample times covering 0, between-frame
times and loop boundary; 1,045,710 vertex comparisons):

| Metric | Value |
|---|---:|
| max bone position error | 0.01275 m |
| mean bone position error | 0.000674 m |
| max rotation error | 0.06747 rad (3.87 deg) |
| max scale error | 0 |
| max vertex position error | 0.01434 m |
| mean vertex position error | 0.000489 m |
| max vertex normal error | 0.03344 rad (1.92 deg) |

The largest errors are at the fast Run clip; Walk-only at 30 Hz is much lower
(max vertex 0.00302 m, max rotation 0.01247 rad). These are the documented
initial 30 Hz resampling + half-float quantization tolerances for Milestone 2
rendered comparison; 60/120 Hz remain configurable for higher fidelity.

### Walk sample-rate sweep (storage vs reconstruction error)

| Rate | Frames | Texture bytes | Max vertex error | Mean vertex error | Max rotation error | Max normal error |
|---:|---:|---:|---:|---:|---:|---:|
| 15 Hz | 20 | 7,040 | 0.01755 m | 0.001119 m | 0.09990 rad | 0.06268 rad |
| 30 Hz | 40 | 14,080 | 0.00302 m | 0.000232 m | 0.01270 rad | 0.00804 rad |
| 60 Hz | 80 | 28,160 | 0.000683 m | 0.0000527 m | 0.00285 rad | 0.00166 rad |
| 120 Hz | 160 | 56,320 | 0.000250 m | 0.0000261 m | 0.000449 rad | 0.000846 rad |

Storage is exactly 16 bytes per bone per keyframe (44 texels * 8 bytes = 352
bytes per frame for 22 bones). Error drops roughly as expected with sample
rate; 30 Hz is a reasonable initial default, 60 Hz lowers error ~4.4x at 2x
storage.

### Retargeting required test (CPU side, Milestone 1)

- All four real avatars have identical geometry-independent skeleton
  signatures and are accepted as compatible. Model A = human-priest, Model B =
  dwarf-knight (different rest translations/proportions).
- Model C is a synthetic compatible reference-pose variant of human-priest
  (LeftArm rest rotation +0.6 rad, Hips rest translation +0.08 m, inverse bind
  matrices recomputed as `inv(newRestWorld) * oldRestWorld * oldIBM`). It keeps
  the same signature and shares the same animation asset.
- For A/B/C at the same clip time, tests verify:
  `P_local = P_ref + P_delta`, `R_local = R_ref * R_delta`, scale formula;
  hierarchical FK; skinning with each skeleton's own inverse bind transforms;
  finite plausible posed vertices; different reference proportions/pose
  produce different skinned output while animation asset/texture is identical.
- Reordered bone identities/parents produce a different signature and are
  rejected (`IsCompatibleWith == false`).
- Limitation: no explicit bone-mapping/retargeting UI yet; incompatible
  ordering is rejected per requirement for this milestone. Optional
  translation-scaling/adaptation parameters are represented in skeleton
  metadata defaults only (direct translation delta, scale 1.0) and deferred
  to the retargeting milestone.

## 16.3 Known limitations / follow-ups for review

1. Current real assets have only `Idle`, `Walk`, `Run`; no `Turn` or dedicated
   upper/lower-body clip. Synthetic test clips cover rotation/translation/
   looping/non-looping and failure paths; authored clips remain an asset
   follow-up (flagged in 15.1 item 5).
2. GPU compute pose reconstruction, shared pose cache, vertex-shader skinning
   and rendered A/B comparison are Milestone 2; this branch currently has no
   engine runtime behaviour change.
3. Scale delta is a single uniform scalar (mean per-axis ratio); exact for
   uniform scale and current assets (all rest/animated scales are 1), not for
   anisotropic scale tracks.
4. Model C is a synthetic CPU reference-pose variant, not a separately
   authored DCC character; visual validation should add/reuse one if desired.
5. The DDS path was validated through Godot's image loader (headless); Vulkan
   and WebGPU texture uploads will be validated in Milestone 2.
6. PerformanceAnimator is retired in this tree (15.1 item 8); benchmark arms
   remain AnimationPlayer vs GDR GPU animation vs Bone VAT.
7. The baker rejects glTF joints that have non-identity ancestors outside the
   skin joint set (current avatar assets have an identity `body` mesh node as
   ancestor and pass). General armature-parent transforms are a follow-up if
   needed.

## 16.4 Milestone 1 code review / compliance checklist

Reviewed against `goddem/docs/GodemCodingStandard.md` (single responsibility,
guard clauses/early returns, small functions, explicit ownership, XML
documentation, failure-path tests, UTF-8 BOM, measured verification).

- [x] `twodog.bonevat/BoneVatModels.cs` [compliant] -- schema DTOs/options
  documented; no runtime/engine coupling; JSON names/format explicit.
- [x] `twodog.bonevat/BoneVatMath.cs` [compliant] -- pure math helpers, XML
  docs, stable rotation metric, no shared mutable state.
- [x] `twodog.bonevat/BoneVatSkeleton.cs` [compliant] -- skeleton data kept
  separate from animation; validation/cycle checks; signature excludes
  reference transforms; JSON load rejects tampered/invalid signatures.
- [x] `twodog.bonevat/BoneVatDds.cs` [compliant] -- validated RGBA16F DDS
  writer with documented layout/limitations.
- [x] `twodog.bonevat/BoneVatCpuReference.cs` [compliant] -- mirrors runtime
  formulas using decoded half data; direct frame addressing; no per-vertex
  keyframe search; bounded loops/allocations documented.
- [x] `twodog.bonevat/BoneVatValidator.cs` [compliant] -- explicit mapping of
  reconstructed bone worlds to glTF node indices; accumulators isolate stats;
  reports measured errors.
- [x] `twodog.bonevat/BoneVatBaker.cs` [compliant] -- validated options/input;
  deterministic layout/addressing; validation result included; no GPU use.
- [x] `twodog.bonevat.tests/BoneVatTests.cs` [compliant - new tests] --
  synthetic + real success/failure/loop/sample-rate/retargeting coverage.
- [x] `twodog.sat/Gltf/ClipSampler.cs` [compliant - fork extension] -- added
  local TRS sampling and explicit interpolation modes; existing SAT semantics
  preserved and SAT suite re-run.
- [x] `twodog.sat/Gltf/GltfDocument.cs` [compliant - fork extension] -- optional
  normals/interpolation parsing; no breaking changes.
- [x] `twodog.sat/Gltf/GltfGeometry.cs` [compliant - fork extension] --
  extracted shared skinning helpers and added normal/world-matrix overloads;
  existing public methods delegate to the same code path.
- [x] `twodog.sat/twodog.sat.csproj`, `twodog.bonevat.csproj`,
  `twodog.bonevat.tests.csproj`, `2dog.slnx` [compliant] -- friend assembly and
  solution wiring only.
- [x] `goddem/Plans/BoneVATAnimationSystem.MD` [compliant] -- specification,
  critical review, milestones, results and limitations documented; UTF-8 BOM.

**Review gate:** Milestone 1 stops here. Awaiting owner review before
starting Milestone 2 (GPU compute reconstruction + GPU skinning + rendered
equivalence).


---

# 17. Milestone 2 status and results

**Status:** MILESTONE 2 IMPLEMENTED -- READY FOR OWNER REVIEW. Variant name:
**GPU compute palette reconstruction + vertex-shader skinning equivalence**.
The implementation is an isolated experimental path in the GDScript validation
harness; **no engine C++ files, renderer defaults, stock AnimationPlayer/GDR
paths or production assets were modified**. Milestone 3 (shared pose grouping /
cache / multi-mesh crowd palettes) must wait for owner review.

## 17.1 Delivered path

Live harness files in `W:\Work\Godot\animation-bench-webgpu\bonevat\`
(snapshot committed under `goddem/tests/bonevat/harness_m2/`):

- `bonevat_palette_compute.glsl` -- GLSL 450 compute shader
  (`layout(local_size_x = 64)`): one workgroup reconstructs one unique pose
  (currently pose_count = 1; dispatch count = 1 for the frame). Per bone it:
  1. Reads two RGBA16F texels from the Milestone 1 animation texture with
     `texelFetch` (`sampler2D` + nearest sampler), using direct frame indexing
     with the same looping-wrap and non-loop clamp rules as the baker/CPU
     reference.
  2. Interpolates quaternion delta with shortest-path NLERP (GPU cheap path;
     CPU reference used SLERP) plus linear translation/scale.
  3. Reconstructs `R = R_ref * R_delta`, `P = P_ref + P_delta`,
     `S = S_ref * S_delta`.
  4. Builds the local affine (Godot row-major 3x4 convention) and performs
     hierarchical FK through shared memory (`local_affine[MAX_BONES*12]`,
     one workgroup barrier).
  5. Multiplies world affine by the skeleton's row-major inverse-bind matrix
     and writes three affine rows (`vec4` each) to an RGBA32F storage image
     (`imageStore`) at `(bone*3 + row, pose_id)`.
  Bindings: set 0 binding 0 = animation `sampler2D` from the DDS payload
  (RD `R16G16B16A16_SFLOAT` texture, no CPU per-frame animation evaluation);
  bindings 1-5 = storage buffers (rest pose BoneRef, parent ints, inverse
  binds, clip descriptors, pose items); binding 6 = write-only RGBA32F palette
  image. Palette texture is 66 x 1 for 22 bones = 1,056 bytes.
- `bonevat_vertex_skin.gdshader` -- spatial shader using Godot's existing
  `BONE_INDICES` / `BONE_WEIGHTS` mesh attributes (4 influences per vertex) and
  `texelFetch` from the RGBA32F palette (`Texture2DRD`). It performs weighted
  position and normal skinning in `vertex()`. The Bone VAT instance clears its
  `Skin` and `Skeleton` binding so the engine does not pre-skin the mesh; the
  skinned mesh keeps its raw bone/weight vertex buffers. Six skinned surfaces
  (body, robe, belt, hair, sandals, stole) render from the same reconstructed
  palette.
- `bonevat_validate.gd` + `bonevat_validate.tscn` -- A/B validation harness:
  instantiates the same GLB twice (stock AnimationPlayer arm and Bone VAT arm),
  hides non-skinned BoneAttachment props in both arms, uses identical camera,
  clip, sample times and flat unshaded material/color. For each sample time it
  captures isolated stock/VAT 960x540 PNGs, computes silhouette-mask IoU and
  pixel-channel differences in GDScript, and reads back the GPU palette texture
  (`texture_get_data`, validation-only copy usage) to compare every bone's skin
  matrix with stock `Skeleton3D.get_bone_global_pose(bone) * Skin.get_bind_pose()`.
  A side-by-side capture (`side_by_side_<Clip>.png`) and JSON report are written.

Snapshot: `W:\Work\Godot\goddem\tests\bonevat\harness_m2\` contains the
four source files byte-identical to the live harness plus `README.md` and the
three result JSON files (`result_Idle.json`, `result_Walk.json`,
`result_Run.json`). Live baked inputs remain in
`W:\Work\Godot\animation-bench-webgpu\bonevat\` (generated by the
Milestone 1 env-gated bake test).

## 17.2 Verification results (Vulkan Forward+, RTX 3060, 960x540)

Commands run via `gpu-lock run --session ... --access exclusive` with the
pinned native binary `4.8.stable.mono.2dog.b52.9965507f5`:

```powershell
godot.exe --path W:\Work\Godot\animation-bench-webgpu res://bonevat/bonevat_validate.tscn `
  --rendering-method forward_plus --rendering-driver vulkan --resolution 960x540 --disable-vsync -- `
  --clip=<Idle|Walk|Run> --samples=6 --shot_dir=W:\temp\bonevat_m2_<clip>
```

All three clip runs exited with code 0 and no engine/RD errors. Each run
validated 6 sample times including t=0, between-keyframe times and a near-end
loop-boundary time:

| Clip | Max GPU palette position error | Max palette basis error | Max palette row error | Min silhouette IoU | Max mask diff px | Max pixels diff >16/255 | Sample count |
|---|---:|---:|---:|---:|---:|---:|---:|
| Idle | 0.002988 m | 0.002203 | 0.002778 | 0.997712 | 83 | 83 | 6 |
| Walk | 0.000366 m | 0.000365 | 0.000360 | 0.999765 | 8 | 8 | 6 |
| Run | 0.000903 m | 0.002102 | 0.002040 | 0.998961 | 33 | 33 | 6 |

Notes on measurements:
- Palette errors are GPU RGBA32F palette readback vs stock
  `Skeleton3D.get_bone_global_pose() * Skin.get_bind_pose()` (same skeleton/
  clip/time). They combine 30 Hz asset resampling, RGBA16F quantization, GPU
  NLERP vs stock interpolation, and floating-point matrix composition. Walk is
  below 0.4 mm; Idle's maxima occur around 1.4 s at ~3 mm / 0.0022 basis error.
- Rendered silhouette masks compare isolated stock vs Bone VAT captures with
  identical camera/time/clip/material. Walk character coverage is ~34k pixels;
  maximum differing pixels is 8 (edge antialiasing), Idle maximum 83 (~0.23%
  of ~36k character pixels), Run maximum 33. The single-pixel max channel
  difference 189/255 occurs at anti-aliased silhouette edges; background and
  interior pixels match closely (see `result_*.json` for per-sample metrics).
- Headless GDScript parse check (`--headless --check-only --script
  res://bonevat/bonevat_validate.gd`, via gpu-lock) passed.
- WebGPU runtime check: the pinned native binary reports `WebGPU is not
  included in this runtime`, so WebGPU execution/validation is not available
  with this pin (shader path uses standard sampler/storage-image/texelFetch and
  `BONE_INDICES`/`BONE_WEIGHTS`; needs a WebGPU-enabled build for validation).
- Existing suites unchanged: no 2dogMT or engine C++ files were modified in
  Milestone 2; Milestone 1 tests/SAT regression remain valid.

Artifacts:
- `W:\temp\bonevat_m2_idle\`, `W:\temp\bonevat_m2_walk\`,
  `W:\temp\bonevat_m2_run\`: `stock_<Clip>_NN.png`, `vat_<Clip>_NN.png`,
  `side_by_side_<Clip>.png`, `bonevat_m2_report_<Clip>.json`.
- Logs: `W:\Work\Godot\.tmp\bonevat-m2-idle.log`,
  `bonevat-m2-walk.log`, `bonevat-m2-run.log`.

## 17.3 Milestone 2 compliance checklist

- [x] `tests/bonevat/harness_m2/bonevat_palette_compute.glsl` [compliant] --
  documented compute layout/addressing/FK/inverse-bind palette; no dynamic
  allocations inside dispatch; one workgroup per unique pose.
- [x] `tests/bonevat/harness_m2/bonevat_vertex_skin.gdshader` [compliant] --
  documented palette layout, 4-influence vertex position/normal skinning via
  existing engine bone/weight attributes.
- [x] `tests/bonevat/harness_m2/bonevat_validate.gd` [compliant] --
  `##` docs on class/functions, explicit resource lifetime/cleanup ordering,
  validation-only readback, deterministic captures and metrics; UTF-8 BOM.
- [x] `tests/bonevat/harness_m2/bonevat_validate.tscn` + `README.md` +
  `result_*.json` [compliant] -- runnable fixture/snapshot and recorded results.
- [x] No engine C++/production animation path changed; all experimental code is
  isolated in the non-production harness path and opt-in script/scene.

## 17.4 Known limitations / follow-ups for Milestone 2 review

1. Harness-level experimental path (GDScript + RenderingDevice + spatial shader)
   rather than engine-native C++; this keeps production animation defaults
   untouched as required. Engine integration remains a later decision after
   performance measurements.
2. GPU compute currently reconstructs one pose per frame (single character
   validation); shared pose grouping/cache and multi-character dispatch are
   Milestone 3 (the compute palette already supports `height = pose_count` /
   per-pose rows).
3. Non-skinned BoneAttachment props (prayer beads/censer) are hidden in both
   validation arms; supporting attachment transforms from the GPU palette/global
   pose mirror is a follow-up (could add a global-pose palette row or use
   palette transforms).
4. Validation uses a flat unshaded material to isolate shape/silhouette;
   textured materials, lighting/shadows, motion vectors and skinned AABB/culling
   are not yet part of the Bone VAT path (culling/shadow integration follows
   in later stages).
5. WebGPU execution is unverified with the current native pin (no WebGPU
   runtime); Vulkan Forward+ is verified. The shader uses standard WebGPU-
   compatible features (RGBA16F sampling, RGBA32F storage image, texelFetch,
   BONE_INDICES/BONE_WEIGHTS) pending a WebGPU-capable build check.
6. GPU used NLERP for rotation; CPU reference uses SLERP. Measured palette and
   pixel errors include this difference; if stricter parity is needed, add a
   SLERP variant and compare.
7. Performance benchmarks (100..10K, unique pose counts, CPU/GPU timings) are
   deferred to after shared-pose reconstruction; Milestone 2 is correctness and
   rendered equivalence only.

**Review gate:** Milestone 2 stops here. Awaiting owner review before
Milestone 3 (shared pose grouping/cache, multi-character crowd palettes,
multi-mesh/material sharing and benchmarks).


---

# 18. Milestone 3 status and results

**Status:** MILESTONE 3 IMPLEMENTED -- READY FOR OWNER REVIEW.
Variant name: **shared pose grouping/cache + multi-mesh/material crowd**. The
implementation is the isolated experimental harness path in
`animation-bench-webgpu/bonevat/`; no engine C++ files, stock AnimationPlayer/GDR
paths, production animation defaults or 2dogMT files were modified in this
milestone. Milestone 4 (quantisation/compression) must wait for owner review.

## 18.1 Delivered shared-pose path

Live files: `W:\Work\Godot\animation-bench-webgpu\bonevat\`; committed
snapshot: `W:\Work\Godot\goddem\tests\bonevat\harness_m3\`.

- `bonevat_crowd_compute.glsl` -- extended compute pass for multiple skeleton
  reference-pose setups in one dispatch:
  - Unified storage buffers: `SkeletonInfo` (ref/parent/bind offsets + bone
    count), `BoneRef` rest transforms, parent indices, inverse-bind matrices,
    clip descriptors, and per-pose `PoseItem { clip_index, time, sample_rate,
    skeleton_index }`.
  - Workgroup x = unique pose id; one workgroup (64 invocations) reconstructs
    one unique pose; shared memory FK + inverse-bind compose as in Milestone 2.
  - Writes the skin palette to a persistent RGBA32F storage image sized to
    `pose_capacity` (`width = max_bones * 3`, `height = max(count, 16)`).
    `palette_memory_bytes = 66 * 100 * 16 = 105,600` for 100 characters.
  - One `compute_list_dispatch(unique_pose_count, 1, 1)` per frame covers all
    unique poses; there is no per-character dispatch.
- `bonevat_crowd_skin.gdshader` -- vertex-shader skinning from the shared
  palette with per-material `albedo_tex` / `tint`; four texture/tint appearance
  variants exercise multi-material sharing. Pose id is an instance uniform;
  each character's skinned meshes use the same pose id and palette row.
- `bonevat_crowd.gd` + `.tscn` -- crowd validation harness:
  - Pose grouping key includes skeleton reference-pose identity (distinct
    skeleton setup index), clip index, time tick (`round(time * 1e6)`), playback
    speed, blend-state id and procedural/override flag. Mesh/material/appearance
    are deliberately excluded so different meshes/materials can share a
    palette when the effective skeleton pose matches.
  - Persistent pose buffer (`pose_capacity * 16` bytes) and persistent palette
    texture are allocated once; each frame only the active pose bytes are
    uploaded and the reused grouping dictionary/arrays are refilled. Pose-id
    instance parameters are only written when a character's assigned pose
    changes.
  - Scenario A (worst case: unique state per character), B (common crowd:
    3 clips x phase slots), C (highly shared: all characters one clip/time),
    D (mixed models/materials: human-priest A, dwarf-knight B, synthetic
    reference-pose variant C, elf-hunter D with four material/texture variants).
  - Palette readback validates finite values; scenario D checks that different
    materials of the same skeleton/state share a pose id and that different
    skeleton reference poses use distinct palette rows whose matrices differ.
  - JSON report includes characters, unique poses, max/min share, duplicates
    avoided, dispatch/workgroup counts, mesh instances, grouping time, upload
    bytes, palette memory, per-skeleton unique pose counts and readback checks.

## 18.2 Verification results (Vulkan Forward+, RTX 3060)

100-character runs at 1280x720, 3 sample phases (`--phases=8`), all exit 0
with `assertions_ok=true` and no engine/RD errors:

| Scenario | Characters | Unique poses | Workgroups | Max share | Min share | Duplicates avoided | Dispatches | Grouping ms |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| A worst case | 100 | 100 | 100 | 1 | 1 | 0 | 1 | ~0.5-0.9 |
| B common crowd | 100 | 24 | 24 | 5 | 4 | 76 | 1 | ~0.5-0.8 |
| C highly shared | 100 | 1 | 1 | 100 | 100 | 99 | 1 | ~0.5-0.7 |
| D mixed models | 100 | 28 | 28 | 4 | 1 | 72 | 1 | ~0.5-0.7 |

Scenario D detail:
- 4 skeleton reference-pose setups (human-priest, dwarf-knight, synthetic
  human reference-pose variant, elf-hunter) x 7 present phase slots = 28
  unique poses; `unique_by_skeleton = {0:7, 1:7, 2:7, 3:7}`.
- 4 material/texture variants; characters of the same skeleton/phase with
  different materials shared one pose id (`max_share=4`), while different
  skeleton reference-pose identities at the same clip/time produced distinct
  pose ids. Readback comparison between human-priest and the synthetic
  reference-pose variant gave `max_matrix_diff = 0.440`, confirming separate
  palettes from one shared animation asset.
- Palette readback: 0 non-finite values; max absolute palette value ~1.3-1.5
  across scenarios.

Scaling runs (1 sample, 960x540):
- Scenario C, 500 characters: 1 unique pose, max share 500, duplicates avoided
  499, one dispatch/workgroup, grouping ~5.7 ms, assertions true.
- Scenario A, 500 characters: 500 unique poses, workgroups 500, one dispatch,
  grouping ~6.6 ms, assertions true.
- Scenario C, 1000 characters: individual-MeshInstance prototype hit the
  engine default shader instance-variable buffer limit (4096 mesh instances;
  1000 characters x ~6 meshes ~= 6000), so 1000+ runs are not claimed in this
  milestone. Full 10K crowd benchmarking needs a MultiMesh/custom GPU
  instance-data path or an increased instance-uniform buffer; tracked as a
  follow-up (future benchmark/render-path milestone).

Artifacts:
- `W:\temp\bonevat_m3_a\`, `bonevat_m3_b\`, `bonevat_m3_c\`,
  `bonevat_m3_d\`: `crowd_<Scenario>_00..02.png` and
  `bonevat_m3_report_<Scenario>.json`.
- `W:\temp\bonevat_m3_scale_A_500\`, `bonevat_m3_scale_C_500\`: scaling
  reports/screenshots.
- Logs: `W:\Work\Godot\.tmp\bonevat-m3-{a,b,c,d}.log`,
  `bonevat-m3-scale-{A,C}-500.log`.
- Snapshot/result copies: `goddem/tests/bonevat/harness_m3/`.

## 18.3 Milestone 3 compliance checklist

- [x] `tests/bonevat/harness_m3/bonevat_crowd_compute.glsl` [compliant] --
  multi-skeleton unified buffers, one workgroup per unique pose, single batched
  dispatch, persistent palette image addressing documented.
- [x] `tests/bonevat/harness_m3/bonevat_crowd_skin.gdshader` [compliant] --
  shared palette + material albedo texture/tint; vertex skinning documented.
- [x] `tests/bonevat/harness_m3/bonevat_crowd.gd` [compliant] -- `##` docs,
  explicit grouping key/cache, persistent buffers, assertions/readback/report,
  ordered resource cleanup.
- [x] `tests/bonevat/harness_m3/bonevat_crowd.tscn`, `README.md`,
  `result_*.json` [compliant] -- runnable scene, run/result documentation and
  recorded Vulkan results.
- [x] No engine C++/production defaults/2dogMT changes; isolated harness path
  only.

## 18.4 Known limitations / follow-ups for Milestone 3 review

1. Grouping uses exact time ticks (`round(time*1e6)`); scenario B/D use
   discrete phase slots to exercise sharing. Configurable continuous phase
   quantisation (16/32/64 buckets) and visual quality assessment are Milestone 5.
2. `instance uniform int pose_id` plus individual MeshInstance3D meshes hits
   the engine's default global shader instance-variable buffer at >4096 mesh
   instances (~682 characters). 100/500-character validation passes; full
   100..10K benchmarks require MultiMesh / custom instance-data or a raised
   project instance-uniform buffer, and are deferred with the performance
   benchmark workstream.
3. Pose grouping uses a GDScript Dictionary with per-character string key
   allocation each frame (reused across frames, `clear()` each frame); a
   persistent integer-packed key / sorting-free bucket cache would reduce CPU
   overhead in a later optimisation pass.
4. Material variation uses simple generated textures/colors; full GLB
   material/texture preservation is not yet part of the Bone VAT shader path.
5. Non-skinned BoneAttachment props remain hidden; lighting/shadows, skinned
   AABBs/culling and motion vectors remain outside this M3 harness path.
6. WebGPU execution remains unavailable with the current native pin (same as
   Milestone 2); Vulkan Forward+ is verified.
7. Retargeting translation adaptation parameters remain future work; direct
   translation-delta application and the synthetic Model C reference-pose
   variant are validated. Full FPS/frame-time/GPU-time benchmarks against stock
   AnimationPlayer and GDR at 100..10K are not yet recorded.

**Review gate:** Milestone 3 stops here. Awaiting owner review before
Milestone 4 (quantisation and compression).


---

# 19. Milestone 4 status and results

**Status:** MILESTONE 4 IMPLEMENTED -- READY FOR OWNER REVIEW.
Variant name: **compact quantised Bone VAT (`bvat_quantized_v1`) + compression
measurements**. The RGBA16F baseline remains the correctness reference and is
unchanged. No engine C++ or production animation/render defaults were changed;
the compressed format is implemented in `2dogMT/twodog.bonevat` and validated
on CPU (C#) and GPU (isolated harness). Milestone 5 (phase quantisation) must
wait for owner review.

## 19.1 Compressed representation

Format `bvat_quantized_v1` (metadata `.bvatq.json` + raw payload `.bvatq`):

1. **Rotation delta: 32-bit smallest-three quaternion.**
   - Normalize quaternion delta, choose largest absolute component, canonicalize
     its sign positive.
   - Store 2-bit largest-component index + three 10-bit unsigned codes.
   - The remaining components are bounded by `1/sqrt(2)`; they are quantized
     over `[-1/sqrt(2), +1/sqrt(2)]` (better accuracy than mapping [-1,1]).
   - Dropped component reconstructed as positive `sqrt(max(0, 1 - sum_others^2))`,
     then quaternion normalized.
2. **Translation delta: per-clip, per-bone, per-component min/max range.**
   - Configurable `translation_bits` (default 10; supported 4..16; sweep
     6/8/10/12/16 measured).
   - `translation_min[3]`/`translation_max[3]` stored once per track in metadata;
     each frame stores 3 unsigned codes.
3. **Scale delta: per-clip, per-bone range quantisation** (`scale_bits`, default
   8). Current avatar assets are constant scale 1.0 and are eliminated to 0 bits.
4. **Constant-track elimination:** per bone/clip, rotation/translation/scale
   tracks constant within configured tolerances (0.0005 rad / 1e-5 / 1e-6) are
   stored once in metadata (`rotation_const`/`translation_const`/`scale_const`)
   and consume 0 bits per frame. A fully constant bone consumes 0 bits.
   `ConstantTrackElimination=false` keeps fixed-width active fields for A/B
   measurement (chosen translation/scale bits; rotation always 32 bits).
5. **Bitstream layout:** clips byte-aligned in payload; per clip
   `data_byte_offset`, `frame_bits`, frame count; per bone `bit_offset` and
   active field order rotation -> translation -> scale; LSB-first packing across
   bytes. Frame bit base = `data_byte_offset * 8 + frame * frame_bits`; bone
   field base = frame base + `bit_offset`. Direct-indexed, no per-vertex search.
6. **Compact metadata:** metadata JSON uses compact encoding (no indentation,
   nullable unused fields omitted, default false/zero flags omitted) so the
   per-bone ranges/layout do not dominate asset size (10,467 bytes for 3 clips
   / 66 tracks; measured in total compression ratio).

### C# implementation (`2dogMT/twodog.bonevat`)

- `BoneVatQuantizationOptions`: translation/scale bit widths, constant-track
  tolerances/toggle, clip/sample-rate/loop options, output name.
- `BoneVatQuantizedModels.cs`: `bvat_quantized_v1` metadata, per-bone track
  layout/ranges/constants, storage stats, quantisation error report, result
  write/load helpers.
- `BoneVatQuantizedCodec.cs`: LSB-first bit writer/reader, smallest-three
  encoder/decoder, unsigned range quantise/dequantise, payload bounds checking.
- `BoneVatQuantizedBaker.cs`: samples glTF clips with the same frame rule as
  baseline, computes deltas using shared `BoneVatBaker.ComputeDeltas`, analyzes
  constant tracks/ranges, packs clips, computes storage stats and validation.
- `BoneVatQuantizedDecoder.cs`: CPU bitstream decoder with same direct frame
  addressing/interpolation as baseline CPU reference.
- `BoneVatQuantizedValidator.cs`: validation against RGBA16F baseline
  (quantisation-only error) and direct glTF sampling/skinning (end-to-end error).
- Shared helpers in `BoneVatCpuReference.cs` / `BoneVatSkeleton.ToJson()` for
  reusable local-bone reconstruction and skeleton metadata sizing.
- Tests in `twodog.bonevat.tests/BoneVatTests.cs`: 4 new regular quantisation
  tests + 1 env-gated real-asset bake/sweep test (total suite 12 passed,
  2 env-gated skipped). Coverage: smallest-three/range decode roundtrip,
  constant elimination on/off layout/size, invalid bit widths/tolerances,
  real avatar bit-rate sweep, env-gated `.bvatq`/JSON write/reload/bake.

### GPU decode harness (`animation-bench-webgpu/bonevat/`, snapshot `harness_m4/`)

- `bonevat_quantized_compute.glsl`: decodes the compressed bitstream directly in
  the compute shader (bit reader over uint payload buffer, QClip/QTrack
  metadata storage buffers, smallest-three/range decode, constant metadata),
  reconstructs reference-relative local transforms/FK/inverse-bind palette into
  the same RGBA32F palette layout as M2. One workgroup per pose.
- `bonevat_quantized_validate.gd` + `.tscn`: loads `.bvatq`/`.bvatq.json`/
  skeleton, uploads payload/clip/track/skeleton buffers, renders with the
  reusable M2 vertex skin shader, compares isolated A/B captures and GPU palette
  readback against stock AnimationPlayer.
- Snapshot: `goddem/tests/bonevat/harness_m4/` includes source, sample compressed
  assets (`assets/human-priest_all_q10.*`), Walk bit-rate sweep, README and
  `result_{Idle,Walk,Run}_q10.json`.

## 19.2 Measured results (human-priest Idle/Walk/Run, 30 Hz, q10 default)

### Storage / compression

Generated asset `human-priest_all_q10` (all 3 clips, 66 tracks total):

| Measure | RGBA16F baseline | Quantised q10 | Ratio |
|---|---:|---:|---:|
| Texture/bitstream payload | 50,336 B | 11,125 B | **4.52x smaller** |
| Animation metadata | 1,087 B | 10,467 B | 0.10x (metadata grows) |
| Total animation asset (payload + metadata) | 51,423 B | 21,592 B | **2.38x smaller** |
| Per bone per keyframe (payload) | 16.00 B | **3.54 B** | 4.52x |

Skeleton metadata (12,484 B) is shared between representations and excluded
from the animation-asset total. Track elimination counts (66 clip-bone tracks):
rotation constant **9**, translation constant **63**, scale constant **66**,
fully constant bones **9**. Constant-track elimination is a major contributor
for this rig (most bone translations/scales are static; only Hips translation
and rotations are animated).

RGBA16F baseline validation (M1) remains max vertex error 0.01434 m / max
rotation 0.06747 rad vs direct source; the compressed format adds a small
quantisation-only error on top.

### CPU quantisation quality (C# validation, 54 sample times, 1,045,710 vertices)

Quantised vs RGBA16F baseline (isolates quantisation):

| Metric | Value |
|---|---:|
| max bone position error | 0.003158 m |
| mean bone position error | 0.000739 m |
| max rotation error | 0.002394 rad (0.137 deg) |
| max scale error | 0 |
| max vertex position error | 0.003393 m |
| mean vertex position error | 0.000699 m |
| max vertex normal error | 0.006748 rad (0.387 deg) |

Quantised vs direct glTF source (end-to-end): max vertex position 0.015568 m,
mean 0.000991 m, max rotation 0.068746 rad, max normal 0.035613 rad. These are
close to the RGBA16F baseline (0.014339 m / 0.067466 rad), confirming the
compressed format does not compromise correctness materially.

### Walk translation-bit sweep (30 Hz, scale bits 8, constant elimination on)

| Translation bits | Payload B | Metadata B | Total B | Quant-vs-baseline max vertex | Max rotation | Quant-vs-source max vertex |
|---:|---:|---:|---:|---:|---:|---:|
| 6 | 3,450 | 3,896 | 7,346 | 0.003148 m | 0.002394 rad | 0.004244 m |
| 8 | 3,480 | 3,896 | 7,376 | 0.003448 m | 0.002394 rad | 0.004173 m |
| 10 | 3,510 | 3,898 | 7,408 | 0.003393 m | 0.002394 rad | 0.004210 m |
| 12 | 3,540 | 3,899 | 7,439 | 0.003405 m | 0.002394 rad | 0.004208 m |
| 16 | 3,600 | 3,899 | 7,499 | 0.003403 m | 0.002394 rad | 0.004210 m |

Rotation quantisation (fixed 32-bit smallest-three) dominates residual error;
translation bits have only a small effect on this rig because constant-track
elimination removes almost all translation tracks except Hips. 6 bits is
already sufficient for Walk within ~0.25 mm; default 10 bits leaves margin for
future assets with larger translation deltas. Metadata is ~3.9 KB for the
single-clip test and dominates small single-clip total size, while for
multi-clip/multi-clip production assets the payload saving dominates
(4.52x payload, 2.38x total on all three clips).

### GPU compressed-decode visual validation (Vulkan Forward+, RTX 3060, 960x540)

Compressed q10 asset decoded in `bonevat_quantized_compute.glsl` and compared to
stock AnimationPlayer (same mesh/camera/clip/time/flat material; 6 samples/clip):

| Clip | Max GPU palette pos error | Max palette basis error | Min silhouette IoU | Max mask diff px |
|---|---:|---:|---:|---:|
| Idle | 0.008519 m | 0.006476 | 0.995923 | 148 |
| Walk | 0.005903 m | 0.005008 | 0.995577 | 151 |
| Run | 0.005925 m | 0.004615 | 0.994415 | 177 |

All runs exit 0 with no engine/RD errors; GPU palette readback matches stock
within the compressed-format error envelope. For comparison, M2 uncompressed
GPU validation gave min IoU 0.9998/0.9977/0.9990 (Walk/Idle/Run); compression
reduces IoU slightly (still ~0.994-0.996) while cutting payload 4.52x. Headless
GDScript parse check passed. RGBA16F baseline M1 tests/SAT regression still pass;
2dogMT SAT suite 21 passed / 2 env-gated skipped.

Artifacts:
- Compressed assets: `W:\Work\Godot\animation-bench-webgpu\bonevat\human-priest_all_q10.*`
  and `human-priest_Walk_quant_sweep.json`.
- GPU A/B captures/reports: `W:\temp\bonevat_m4_{idle,walk,run}\`
  (`bonevat_m4_report_<Clip>.json`, `stock_*`, `vat_q_*`, side-by-side PNGs).
- Logs: `W:\Work\Godot\.tmp\bonevat-m4-*.log`, `bonevat-m4-bake.log`.
- Snapshot incl. assets/results: `goddem/tests/bonevat/harness_m4/`.

## 19.3 Milestone 4 compliance checklist

- [x] `twodog.bonevat/BoneVatQuantizationOptions` / `BoneVatQuantizedModels.cs`
  [compliant] -- metadata DTOs/compact JSON, nullable unused constants omitted,
  storage/error reports and write/load; XML docs; UTF-8 BOM.
- [x] `twodog.bonevat/BoneVatQuantizedCodec.cs` [compliant] -- bit pack/unpack,
  bounds checks, smallest-three/range quantisation pure helpers.
- [x] `twodog.bonevat/BoneVatQuantizedBaker.cs` [compliant] -- configurable
  quantisation, constant-track analysis, deterministic bitstream packing,
  validation/storage reporting; guard clauses/option validation.
- [x] `twodog.bonevat/BoneVatQuantizedDecoder.cs` [compliant] -- CPU decoder
  sharing frame addressing/reconstruction helpers; validates missing metadata.
- [x] `twodog.bonevat/BoneVatQuantizedValidator.cs` [compliant] -- quant-vs-
  baseline and quant-vs-source local/world/vertex/normal reports.
- [x] `twodog.bonevat.tests/BoneVatTests.cs` [compliant - new tests] -- 4 new
  regular tests + env-gated bake/sweep; failure conditions covered.
- [x] `tests/bonevat/harness_m4/bonevat_quantized_compute.glsl` [compliant] --
  GPU decode of bvat_quantized_v1 with documented structs/bit layout; one
  workgroup per pose; UTF-8 BOM.
- [x] `tests/bonevat/harness_m4/bonevat_quantized_validate.gd` / `.tscn`,
  `README.md`, `assets/*`, `result_*.json` [compliant] -- A/B GPU validation,
  bitstream metadata upload, capture/readback assertions, snapshot/results.
- [x] No engine C++ or production defaults changed; RGBA16F baseline preserved.

## 19.4 Known limitations / follow-ups for Milestone 4 review

1. Rotation is still fixed 32-bit smallest-three (10 bits/component); no
   per-bone adaptive rotation bit rate yet. Translation/scale bit widths and
   constant elimination are configurable. Future work: per-track error-driven
   variable bit rate / separate constant-track table binary packing.
2. Metadata JSON is compact but still ~10.5 KB for 3 clips (mostly per-track
   ranges/flags). A binary track table could reduce total size further; measured
   total is already 2.38x smaller than baseline. GPU harness keeps both JSON
   (tooling) and payload; runtime could ship only binary metadata.
3. Translation sweep shows rotation quantisation dominates this rig; larger
   translation assets should re-run the sweep and may prefer 12 bits.
4. Compressed GPU decode is validated on Vulkan only; WebGPU runtime remains
   absent from the current native pin (same as M2/M3).
5. GPU compressed validation uses the single-human-priest M2 harness path; M3
   shared-pose crowd currently uses the RGBA16F path. Extending crowd/shared
   pose and phase quantisation to the compressed format is follow-up work
   (M5+ / benchmark integration).
6. Non-skinned props hidden; flat unshaded material; no lighting/shadow/
   culling/motion-vector integration yet; RGBA16F baseline retained for
   correctness and fallback.

**Review gate:** Milestone 4 stops here. Awaiting owner review before
Milestone 5 (phase quantisation).


---

# 20. Milestone 5 status and results

**Status:** MILESTONE 5 IMPLEMENTED -- READY FOR OWNER REVIEW.
Variant name: **configurable phase quantisation for shared-pose crowds**.
Implemented in the isolated experimental harness
`animation-bench-webgpu/bonevat/bonevat_phase.gd` + `.tscn` (committed snapshot
`goddem/tests/bonevat/harness_m5/`), reusing the Milestone 3 compute/skin shaders
and Milestone 1 RGBA16F assets. No engine C++ or production animation/render
defaults were changed; no `2dogMT` files were modified in this milestone.
Milestone 6 (SAT timeline integration) must wait for owner review.

## 20.1 Delivered phase-quantisation path

Live files: `W:\Work\Godot\animation-bench-webgpu\bonevat\`; committed
snapshot: `W:\Work\Godot\goddem\tests\bonevat\harness_m5\`.

- `bonevat_phase.gd` + `bonevat_phase.tscn` -- Milestone 5 crowd harness built
  from the Milestone 3 shared-pose path:
  - **Continuous phases per character** with deterministic stratified phase
    distribution (`slot + hash jitter` divided by slot count), so exact phases
    are unique within each clip/skeleton group while varying independently
    across characters. Scenario A uses one clip and unique phases; B uses
    Idle/Walk/Run with continuous phases; C keeps one shared phase; D mixes 4
    skeleton reference-pose setups and 4 material variants with continuous
    phases per skeleton.
  - **Configurable phase quantisation:** `--buckets=N` (default 16; supports
    `0` for exact time and `1..4096`). For looping clips, phase is mapped to the
    nearest bucket centre `bucket = floor(phase * buckets + 0.5) % buckets`,
    effective phase `bucket / buckets`, and effective clip time
    `fposmod(effective_phase * duration, duration)`. Circular phase error is
    recorded in cycles and seconds. Non-looping clips and `buckets=0` retain
    exact time. Grouping key remains skeleton reference-pose identity, clip,
    effective time tick (`round(time * 1e6)`), speed, blend state and
    procedural flag; mesh/material remain excluded.
  - Persistent pose/palette buffers and one batched compute dispatch per frame
    (one workgroup per unique pose) are unchanged from Milestone 3. CPU
    grouping/dispatch preparation time and mesh `pose_id` binding time are
    measured separately for fair exact-vs-quantised comparison.
  - Validation runs an **exact-time pass and a quantised pass** over the same
    crowd state per sample, captures isolated images plus a hidden-crowd
    background reference, reads back both GPU RGBA32F palettes, and reports:
    unique-pose reduction and ratios, workgroups, pose upload bytes, grouping
    and assignment timings, circular phase error, per-clip bucket population,
    exact-vs-quantised skin-palette matrix/bone-position error, rendered
    silhouette IoU/mask differences, palette finiteness, scenario D
    material-sharing and distinct reference-pose palette checks, and all
    assertion errors. `--buckets=0` is the exact-time control.
- `bonevat_crowd_compute.glsl` / `bonevat_crowd_skin.gdshader` -- unchanged
  Milestone 3 shared-palette compute and vertex-skinning shaders (copies
  included in the `harness_m5/` snapshot).
- `result_*.json` in the snapshot -- 13 recorded Vulkan runs: B and D at
  100 characters (3 samples) and 500 characters (1 sample) for 16/32/64
  buckets, plus B/100 buckets=0 exact control.

## 20.2 Verification results (Vulkan Forward+, RTX 3060, 1280x720)

All 13 runs exited 0 with `assertions_ok=true`, one compute dispatch per frame,
workgroups = unique poses, zero non-finite palette values and no engine/RD/
script errors logged.

### Unique-pose reduction and performance

| Scenario | Count | Buckets | Exact unique | Quantised unique (per sample) | Reduction ratio | Group ms exact/quant | Phase error max cycles / sec | Palette max elem | Min mask IoU | Max mask diff px |
|---|---:|---:|---:|---|---:|---:|---:|---:|---:|---:|
| B | 100 | 0 | 100 | 100 (control) | 1.00 | 1.316 / 1.105 | 0.000000 / 0.0000 | 0.000000 | 1.000000 | 0 |
| B | 100 | 16 | 100 | 48, 48, 48 | 2.08 | 1.190 / 1.090 | 0.031117 / 0.0769 | 0.552156 | 0.976111 | 5922 |
| B | 100 | 32 | 100 | 86, 85, 87 | 1.16 | 1.220 / 1.149 | 0.015496 / 0.0387 | 0.245822 | 0.985651 | 3542 |
| B | 100 | 64 | 100 | 96, 96, 94 | 1.05 | 1.165 / 1.196 | 0.007783 / 0.0190 | 0.176049 | 0.992209 | 1917 |
| B | 500 | 16 | 500 | 48 | 10.42 | 5.594 / 5.179 | 0.031176 / 0.0778 | 0.527409 | 0.979949 | 5087 |
| B | 500 | 32 | 500 | 96 | 5.21 | 5.633 / 5.294 | 0.015619 / 0.0390 | 0.291574 | 0.989544 | 2639 |
| B | 500 | 64 | 500 | 192 | 2.60 | 6.144 / 5.805 | 0.007792 / 0.0194 | 0.170634 | 0.994432 | 1402 |
| D | 100 | 16 | 100 | 63, 63, 64 | 1.58 | 1.161 / 1.160 | 0.031196 / 0.0780 | 0.021121 | 0.995058 | 1189 |
| D | 100 | 32 | 100 | 90, 90, 85 | 1.13 | 1.266 / 1.241 | 0.015610 / 0.0390 | 0.010715 | 0.997703 | 552 |
| D | 100 | 64 | 100 | 99, 98, 98 | 1.02 | 1.220 / 1.283 | 0.007783 / 0.0195 | 0.006876 | 0.998934 | 256 |
| D | 500 | 16 | 500 | 64 | 7.81 | 5.611 / 5.288 | 0.031045 / 0.0776 | 0.019903 | 0.996060 | 980 |
| D | 500 | 32 | 500 | 128 | 3.91 | 6.236 / 5.672 | 0.015581 / 0.0390 | 0.010473 | 0.997948 | 510 |
| D | 500 | 64 | 500 | 256 | 1.95 | 6.236 / 6.356 | 0.007802 / 0.0195 | 0.006786 | 0.998881 | 278 |

Key findings:

1. **Reduction scales with characters per clip/skeleton.** At 500 characters
   the quantised pose count reaches the bucket limit: scenario B `3 x buckets`
   (48/96/192), scenario D `4 x buckets` (64/128/256), reducing compute
   workgroups and palette writes by 10.42x/5.21x/2.60x (B) and
   7.81x/3.91x/1.95x (D). Pose upload drops from 8000 B to 768/1536/3072 B
   (B) and 1024/2048/4096 B (D). At 100 characters, 64 buckets have more phase
   slots than characters per clip/skeleton group, so reduction is modest
   (B ~100 -> ~94, D ~100 -> ~98).
2. **CPU grouping cost is roughly unchanged.** Quantisation adds a small
   per-character mapping cost while reduced unique poses lower key insertion
   and upload work; measured grouping time differences are within run noise.
   Mesh pose-id binding time is unchanged because assignment changes are
   inherent to alternating exact/quantised validation passes. GPU compute work
   reduction is reflected directly in workgroups/palette writes; total frame
   time is deferred to the benchmark workstream.
3. **Phase error matches bucket geometry:** max circular error ~0.031 cycle
   (16), ~0.0156 (32), ~0.0078 (64), i.e. half a bucket. Max time error is
   clip-duration dependent (up to ~0.078 s on 2.5 s Idle at 16 buckets).
4. **Quality trade-off is measurable and bucket-dependent.** Scenario D (Idle
   only) stays visually close even at 16 buckets: min silhouette IoU 0.995,
   palette max element error 0.021. Scenario B includes fast Walk/Run phases
   and shows a clearer cost at 16 buckets: min IoU 0.976, palette max element
   error 0.55 (max bone position difference ~0.40 m on fast limb bones); 32
   buckets ~0.986 IoU, 64 buckets ~0.992+ IoU. Recommendation: 32 or 64
   buckets for visible fast clips; 16 buckets only for distant crowds or
   lower-motion clips; `buckets=0` exact-time mode remains available for
   close-ups (per-character distance/importance policy is runtime integration
   follow-up).
5. **Scenario D sharing/skeleton separation intact:** cross-material shared
   phase groups were found at every setting (`material_shared_groups`
   34/10/1 at 100 chars and 64/128/207 at 500 chars for 16/32/64 buckets) and
   distinct skeleton reference-pose identities always used distinct pose ids
   (`distinct_skeleton_state_groups` checked with zero errors). Exact control
   B/100/b0 produced identical palettes and images (`max_palette_err=0`,
   `min_mask_iou=1.0`).

Artifacts:
- Snapshot/source/results: `goddem/tests/bonevat/harness_m5/`
  (`bonevat_phase.gd/.tscn`, unchanged M3 shader copies, `README.md`, 13
  `result_*.json`).
- Live run outputs: `W:\temp\bonevat_m5_{b,d}_{100,500}_{0,16,32,64}\`
  (exact/quant PNGs, background, report JSONs).
- Log: `W:\Work\Godot\.tmp\bonevat-m5-runs.log`.

## 20.3 Milestone 5 compliance checklist

- [x] `tests/bonevat/harness_m5/bonevat_phase.gd` [compliant] -- `##` docs on
  script and every function, guard clauses, explicit persistent resource
  ownership/cleanup order, continuous stratified phase generation, configurable
  nearest-bucket quantisation with exact control, separated grouping/assignment
  timing, palette/readback/image/quality metrics and assertions; UTF-8 BOM.
- [x] `tests/bonevat/harness_m5/bonevat_phase.tscn`, `README.md`,
  `result_*.json` [compliant] -- runnable isolate scene snapshot, documented
  options/measurements, recorded Vulkan results.
- [x] `tests/bonevat/harness_m5/bonevat_crowd_compute.glsl`,
  `bonevat_crowd_skin.gdshader` [compliant - unchanged M3 snapshot copies] --
  byte-identical to live/Milestone 3; no shader changes required for phase
  quantisation because effective time is quantised on CPU before pose upload.
- [x] No engine C++/production animation/render defaults changed; Milestone 1
  RGBA16F baseline and Milestone 3/4 snapshots/assets remain untouched;
  `2dogMT` unchanged in this milestone.

## 20.4 Known limitations / follow-ups for Milestone 5 review

1. Phase quantisation is implemented in the isolated GDScript/RenderingDevice
   crowd harness, not engine runtime. No per-character distance/importance
   policy yet; global `--buckets=N` (or `0` exact) selects the optimisation.
2. Crowd path uses the Milestone 1 RGBA16F animation asset (isolating phase
   error from compression error). Decoding `bvat_quantized_v1` directly in the
   shared-pose crowd harness is follow-up integration/benchmark work.
3. Grouping still uses a per-frame GDScript string-key Dictionary (as M3);
   integer-packed keys/sorting-free bucket tables remain a CPU optimisation
   follow-up.
4. Scenario B palette error at 16 buckets is dominated by fast Walk/Run limb
   bones; 16 buckets may be too aggressive for close/visible fast clips. 32/64
   buckets are the safer quality choices; exact mode remains for close-ups.
5. Full frame-time/GPU timing benchmarks and 1000+ character runs remain in
   the benchmark workstream; individual MeshInstance path still hits the engine
   default 4096 shader instance-variable cap (MultiMesh/custom instance data
   needed).
6. Vulkan Forward+ verified; WebGPU runtime remains absent from the current
   native pin; flat unshaded material, hidden non-skinned props, and no
   lighting/shadow/culling integration remain as in M2-M4.

**Review gate:** Milestone 5 stops here. Awaiting owner review before
Milestone 6 (SAT timeline integration).


---

# 21. Milestone 6 status and results

**Status:** MILESTONE 6 IMPLEMENTED -- READY FOR OWNER REVIEW.
Variant name: **shared animation timeline/timebase + temporal SAT SDF
prototype**. Implemented in `2dogMT/twodog.bonevat` (C# shared state/timeline,
temporal SDF baker, validator, tests) and in the isolated GPU proof harness
`animation-bench-webgpu/bonevat/bonevat_sat_timeline_validate.gd` + `.tscn` +
`bonevat_sat_shadow.gdshader` (committed snapshot
`goddem/tests/bonevat/harness_m6/`). No engine C++ or production animation/
render/SAT defaults were changed; the existing SAT production path, RGBA16F
Bone VAT baseline and compressed format remain untouched. Milestone 7 (optional
shared skinned geometry) must wait for owner review.

## 21.1 Delivered shared timeline and temporal SDF prototype

### Shared animation state/timebase API (`2dogMT/twodog.bonevat`)

- `BoneVatAnimationTimeline.cs`:
  - `BoneVatAnimationState` is the common mutable state exposed to skeletal
    Bone VAT and SAT: clip id, clip index, local time, duration, playback
    speed, looping flag, derived normalized phase, blend state and procedural
    override flag. `SetPhase()` maps phase to time with looping wrap / non-loop
    clamp; `Clone()` is explicit.
  - `BoneVatAnimationTimeline` builds from `BoneVatClipMetadata`/animation
    metadata or an explicit clip descriptor, creates/advances/seeks state, and
    maps state to temporal sample indices/alpha via `BoneVatTimelineSample`
    (`Index0`, `Index1`, `Alpha`, `Phase`, `TimeSeconds`).
  - Looping convention matches SAT temporal baking: sample i is at phase
    `i / sampleCount`, interpolation wraps from the final sample to sample 0.
    Non-looping clips sample both endpoints at `i / (sampleCount - 1)` and
    clamp at the final sample. Yaw/orientation and elevation bands are never
    mixed into the temporal interpolation.
- `BoneVatTemporalSdfModels.cs`, `BoneVatTemporalSdfBaker.cs`,
  `BoneVatTemporalSdfValidator.cs`:
  - Format `bvat_temporal_sdf_v1` metadata + grayscale R8 PNG atlas;
    `layout = temporal_grid_v1` uniform cells: `row = band * orientations +
    orientation`, cell `(frame, row)` at pixel `[frame * tile, row * tile,
    tile, tile]`. Frames carry normalized `sample_phases`; `kind` distinguishes
    temporal keys (`temporal`) from ground-truth actual poses (`actual`).
  - Baker samples glTF geometry with the shared timeline, projects each pose
    for independent yaw orientations and solar-elevation bands, computes a
    conservative per-band ground radius over dense clip samples, rasterizes
    supersampled silhouettes, and converts binary coverage to a normalized
    signed distance field using exact 2D Euclidean distance transforms.
    Encoding: byte `0.5 +/- 0.5` maps to signed distance
    `-PixelRange/2 .. +PixelRange/2` texels (`PixelRange` default 8).
  - Validator maps each interior evaluation phase through the shared timeline,
    rasterizes the actual intermediate pose with the identical projection/SDF
    path, and compares linearly interpolated `D(t) = D0 + (D1 - D0) * alpha`
    (within one row) against the actual SDF. Reports silhouette IoU, mask diff
    pixels, false positives/negatives, mean/max field error in texels and a
    nearest-lower-frame baseline, per evaluation, per row and overall.
  - `BoneVatTemporalSdfAtlas` writes PNG + metadata and exposes cell copies;
    tests cover timeline math/wrap, deterministic synthetic bakes, quality
    comparison, row separation, invalid options/indices, real avatar quality,
    and an env-gated `BONEVAT_SAT_OUT` writer for the GPU assets/sweep.

### GPU proof of concept (`animation-bench-webgpu/bonevat/`, snapshot `harness_m6/`)

- `bonevat_sat_timeline_validate.gd` + `.tscn`:
  - Maintains one GDScript shared animation state mirroring the C# API and
    drives both the Milestone 2 Bone VAT compute palette + vertex-skinning path
    and the temporal SAT shadow shader from the exact same state/phase/time.
  - Loads `human-priest_Walk_temporal16` (16 temporal SDF frames) and
    `human-priest_Walk_actual16` (16 actual midpoint-pose frames at phases
    `(k+0.5)/16`) with identical layout/radius/timeline (2 elevation bands x 4
    yaw orientations = 8 rows, 96 px tiles, 1536x768).
  - Per sample, captures shadow-only linear-interpolated, nearest-lower-frame
    and actual ground-truth arms plus a combined VAT character + interpolated
    shadow image, compares masks against a hidden-shadow background reference,
    checks palette finite readback, timeline mapping (`index0 = actual_frame`,
    midpoint `alpha = 0.5`) and shared-state advance/wrap self-checks.
  - `--row=N` selects one row (yaw/elevation pair) independently; no row mixing.
- `bonevat_sat_shadow.gdshader`:
  - Samples one logical row from the `temporal_grid_v1` atlas; mode 0 mixes two
    adjacent temporal SDF frames with `timeline_phase`, mode 1 displays the
    lower frame (nearest baseline), mode 2 displays a fixed actual-pose frame.
    Coverage is `clamp((field - 0.5) * pixel_range + 0.5, 0, 1)`; yaw/elevation
    remain external row selection dimensions.
- Unchanged Milestone 2 compute/skinning shaders are copied into the snapshot
  for a self-contained proof.

## 21.2 Verification results

### CPU temporal SDF quality sweep (human-priest, 64 px tiles, 2 yaw rows, 20-60 deg band)

Sweep evaluates 1 interior midpoint per interval per row against actual
intermediate-pose SDFs; 8/16/32 temporal samples per clip:

| Clip | Samples | Worst IoU | Mean IoU | Max diff px | Worst nearest IoU | Mean nearest IoU | Mean gain vs nearest | Worst mean field err (texels) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Idle | 8 | 0.9718 | 0.9839 | 5 | 0.9771 | 0.9877 | -0.0039 | 0.0078 |
| Idle | 16 | 0.9771 | 0.9919 | 4 | 0.9771 | 0.9911 | +0.0008 | 0.0043 |
| Idle | 32 | 0.9828 | 0.9965 | 3 | 0.9828 | 0.9964 | +0.0001 | 0.0032 |
| Walk | 8 | 0.9038 | 0.9394 | 15 | 0.8961 | 0.9389 | +0.0006 | 0.0207 |
| Walk | 16 | 0.9404 | 0.9675 | 9 | 0.9400 | 0.9646 | +0.0030 | 0.0128 |
| Walk | 32 | 0.9595 | 0.9835 | 6 | 0.9600 | 0.9834 | +0.0001 | 0.0081 |
| Run | 8 | 0.7986 | 0.8835 | 28 | 0.6968 | 0.8442 | +0.0392 | 0.0429 |
| Run | 16 | 0.8507 | 0.9200 | 20 | 0.8134 | 0.9091 | +0.0109 | 0.0270 |
| Run | 32 | 0.9023 | 0.9569 | 13 | 0.8692 | 0.9500 | +0.0068 | 0.0185 |

Full Walk GPU asset quality (96 px, 8 rows = 2 bands x 4 yaws, 16 samples, 2
interior points per interval -> 256 comparisons): worst linear IoU 0.89375,
mean 0.96470, max mask diff 45 px; worst nearest IoU 0.81657, mean 0.94086,
mean linear gain +0.02384; worst mean field error 0.0373 texels, worst max
field error 3.42 texels. Per-row means range 0.9418-0.9818; orientation 1/3
rows have the larger errors and gains vs nearest, confirming yaw rows remain
independent and that linear interpolation helps most when silhouettes change
quickly. Run (limb crossing/fast motion) shows the largest error; 32 temporal
samples reduces worst IoU from 0.799 to 0.902. Linear SDF interpolation is not
an exact signed distance field and can add/remove small silhouette regions;
this is measured via false-positive/negative pixels and mask diff rather than
assumed away.

### GPU proof of concept (Vulkan Forward+, RTX 3060, 1280x720, 8 samples)

Bone VAT character skinned from the compute palette and temporal SAT shadow
quad driven by the same shared state/phase; shadow masks compared against
actual midpoint-pose SDF frames:

| Row | Band / yaw | Radius (m) | Min interp IoU | Mean interp IoU | Min nearest IoU | Mean nearest IoU | Mean gain | Max diff px |
|---:|---|---:|---:|---:|---:|---:|---:|---:|
| 0 | 0 / 0 | 6.571 | 0.966747 | 0.981012 | 0.970871 | 0.980364 | +0.000649 | 1505 |
| 4 | 1 / 0 | 1.351 | 0.965565 | 0.972686 | 0.947540 | 0.958448 | +0.014238 | 397 |
| 5 | 1 / 1 | 1.351 | 0.944283 | 0.957922 | 0.879463 | 0.925120 | +0.032801 | 460 |

All three GPU runs exited 0 with `assertions_ok=true`, finite palette
readback, timeline mapping `index0 = actual_frame` with midpoint `alpha = 0.5`,
and no engine/RD/script errors. Row 4 vs row 5 differ only in yaw orientation;
row 0 vs row 4 differ in elevation band (and radius), proving the harness
renders independent yaw/elevation rows while interpolating only time. Combined
character+shadow screenshots show the skeleton pose and SAT shadow advancing
from the identical shared state. `BONEVAT_SAT_OUT` env-gated C# test generated
the temporal/actual assets, quality report and sweep report.

Artifacts:
- C# implementation/tests: `2dogMT/twodog.bonevat/BoneVatAnimationTimeline.cs`,
  `BoneVatTemporalSdfModels.cs`, `BoneVatTemporalSdfBaker.cs`,
  `BoneVatTemporalSdfValidator.cs`; tests in
  `2dogMT/twodog.bonevat.tests/BoneVatTests.cs`.
- Committed snapshot: `goddem/tests/bonevat/harness_m6/` (harness source,
  shaders, generated `assets/*.png/.json`, `result_Walk_row{0,4,5}.json`,
  `README.md`).
- Live generated assets:
  `W:\Work\Godot\animation-bench-webgpu\bonevat\sat_m6\`.
- GPU run outputs: `W:\temp\bonevat_m6_walk_row{0,4,5}\` (PNG captures and
  reports); log `W:\Work\Godot\.tmp\bonevat-m6-runs.log`.

## 21.3 Milestone 6 compliance checklist

- [x] `2dogMT/twodog.bonevat/BoneVatAnimationTimeline.cs` [compliant - new] --
  XML docs, guard clauses, explicit state/timebase API, deterministic
  looping/non-looping temporal sample mapping; UTF-8 BOM.
- [x] `2dogMT/twodog.bonevat/BoneVatTemporalSdfModels.cs` [compliant - new] --
  options, `bvat_temporal_sdf_v1` metadata, atlas I/O, evaluation/quality
  report DTOs; explicit JSON property names and docs.
- [x] `2dogMT/twodog.bonevat/BoneVatTemporalSdfBaker.cs` [compliant - new] --
  shared-timeline pose sampling, independent yaw/elevation rows, supersampled
  rasterization, exact EDT signed-distance encoding, deterministic grid atlas,
  PNG/JSON writing, option validation.
- [x] `2dogMT/twodog.bonevat/BoneVatTemporalSdfValidator.cs` [compliant - new] --
  actual intermediate-pose rasterization vs linear temporal interpolation,
  silhouette/field metrics, nearest baseline, row aggregation, input/metadata
  validation.
- [x] `2dogMT/twodog.bonevat.tests/BoneVatTests.cs` [compliant - new tests] --
  5 new tests (timeline, synthetic bake/determinism, synthetic quality, invalid
  options/indices, real-avatar sample-count quality) + env-gated real asset
  and sweep writer; total suite 17 passed / 3 env-gated skipped.
- [x] `tests/bonevat/harness_m6/bonevat_sat_timeline_validate.gd` [compliant -
  new] -- `##` docs, shared-state helpers matching C# API, Bone VAT + SAT
  capture arms, background-mask metrics, timeline/palette assertions, ordered
  cleanup; UTF-8 BOM.
- [x] `tests/bonevat/harness_m6/bonevat_sat_shadow.gdshader` [compliant - new] --
  documented temporal SDF shader with linear/nearest/fixed-frame modes and
  fixed row selection; no cross-row blending; UTF-8 BOM.
- [x] `tests/bonevat/harness_m6/bonevat_sat_timeline_validate.tscn`,
  `README.md`, `assets/*`, `result_*.json`, unchanged M2 shader copies
  [compliant] -- runnable scene, generated temporal/actual assets, quality
  reports and recorded Vulkan results.
- [x] No engine C++/production animation/render/SAT defaults changed; M1-M5
  baselines/assets remain intact; no `twodog.sat` source edits (reused existing
  glTF/rasterizer/band helpers through the existing friend assembly).

## 21.4 Known limitations / follow-ups for Milestone 6 review

1. Prototype-level integration only: C# API/validator and harness-side GPU
   proof; no engine C++ SAT runtime/manager changes and no production animation
   or shadow default changes.
2. Linear SDF interpolation is an approximation, not an exact signed distance
   field. Fast Run motion/limb crossings have the largest silhouette error
   (worst ~0.80 IoU at 8 samples, ~0.85 at 16, ~0.90 at 32 on the 64 px CPU
   sweep; ~0.89 worst on the full 96 px Walk asset), and interpolation can add
   or remove small regions. Topology-aware or higher-order interpolation is not
   attempted yet.
3. Yaw/elevation are preserved as separate row dimensions; no angular
   interpolation or runtime band selection/LOD policy yet. The generated GPU
   asset uses 4 yaw orientations x 2 elevation bands (96 px tiles) and uniform
   grid cells (`temporal_grid_v1`) rather than production 16 yaw x 9 bands
   packed SAT atlases; production layout/LOD integration is future work.
4. GPU proof validates one selected row at a time on generated Walk assets;
   Idle/Run and temporal sample sweeps are CPU-validated only. Full crowd SAT
   shadow integration, phase quantisation of SAT time, and benchmark timing
   remain follow-up toward the benchmark/milestone 7 work.
5. WebGPU runtime remains absent from the current native pin; Vulkan Forward+
   only. Flat unshaded harness materials, hidden non-skinned props, and no
   lighting/shadow-map/culling integration remain as in M2-M5.

**Review gate:** Milestone 6 stops here. Awaiting owner review before
Milestone 7 (optional shared skinned geometry).


---

# 22. Post-M6 10K MultiMesh VAT benchmark prototype and results

**Status:** 10K BENCHMARK PROTOTYPE RUN COMPLETE -- INDICATION AVAILABLE.
Owner requested continuing past the milestone review gates just far enough to
run the original 10,000-character benchmark with shadows in both the VAT
animation mode and the optimized built-in animation mode, reporting frame-rate,
RuntimeProfiler frame-time and memory (especially VRAM) differences. Full M7
optional shared-skinned-geometry exploration and engine production integration
were not required for this indication. No engine C++ or production defaults
were changed; the existing `main.gd` benchmark was left untouched.

## 22.1 Prototype implementation

Live files: `W:\Work\Godot\animation-bench-webgpu\bonevat\bonevat_bench_10k.gd`,
`bonevat_bench_10k.tscn`, `bonevat_multimesh_skin.gdshader`,
`bonevat/run_bench_vram.ps1`; committed snapshot
`goddem/tests/bonevat/benchmark_10k/` plus `results_summary.json` and README.

- `bonevat_bench_10k.gd` extends `res://main.gd` as an opt-in benchmark arm,
  reusing the existing 10,000-avatar grid, camera, environment, official SAT
  single96 shadow atlas pipeline, RuntimeProfiler, memory/VRAM counters, HUD
  and `ANIM_BENCH_*` reporting:
  - creates 10,000 lightweight placeholder `Node3D` roots for the shared SAT
    shadow layout (no per-avatar skeleton/mesh scene trees);
  - loads the shared M1 RGBA16F human-priest animation asset and the four
    compatible model skeleton JSONs (all matching signature);
  - builds one batched palette with `models * vat_buckets` = `4 x 64 = 256`
    rows (`width = 66` texels RGBA32F = 270,336 B palette) using the unchanged
    M3 `bonevat_crowd_compute.glsl`; pose descriptors for every
    `(skeleton, bucket)` row are uploaded once and one compute dispatch with
    256 workgroups runs per frame;
  - instantiates each source model once to extract its skinned
    `MeshInstance3D` mesh parts and creates 33 `MultiMeshInstance3D` nodes
    (one per skinned mesh part across the four models, 2,500 instances each at
    10K) with custom data storing each instance's initial normalized phase
    offset;
  - `bonevat_multimesh_skin.gdshader` computes
    `phase = fract(shared_timeline_phase + instance_offset)`, selects
    `pose_id = skeleton_row_base + round(phase * buckets) % buckets`
    (M5 nearest-bucket quantisation) and skins 4 influences directly from the
    palette texture; no CPU bone evaluation occurs;
  - a shared VAT clock advances `timeline_phase` and drives the existing SAT
    `sat_phase_offset` uniforms from the same timeline so VAT meshes and SAT
    shadows remain synchronized; `--vat_buckets=N` configures bucket count
    (default 64).
- `bonevat_multimesh_skin.gdshader`: per-model MultiMesh skinning shader with
  per-instance phase offset custom data, shared palette lookup, flat unshaded
  per-model tint albedo.
- `run_bench_vram.ps1`: runner around the pinned native Godot executable with
  fixed 10K/SAT benchmark arguments and 100 ms `nvidia-smi` polling for actual
  GPU peak VRAM/utilization alongside engine-reported counters.

### Benchmark configuration (identical for both arms except scene script)

- RTX 3060 12 GB, Vulkan Forward+, 1280x720, uncapped, pinned native release
  `4.8.stable.mono.2dog.b52.9965507f5` (`2026-12-27.1`).
- `count=10000`, `clip=Walk`, `anim=1`, `models=4`, `shadows=1`, `sat=1`,
  `sat_rep=sdf`, `sat_dir=res://sat/single96`, `sat_shadow_map=0,0,0,0`
  (pure SAT atlas for all 10,000 shadows), `gdr=enabled`,
  `gdr_anim_lod_profile=balanced`, `gdr_anim_scheduler=phase_buckets`,
  `gdr_anim_lod_buckets=4`, `gdr_anim_lod_lod0=bucket`, `profile=1`,
  `profile_nodes=64`, `sample_seconds=5`, `hud=0`, `quit=1`.
- Arms: **original_opt** = existing `main.tscn` stock scene-tree
  `AnimationPlayer`/`Skeleton3D`/skinned meshes on the optimized GDR build;
  **vat_b64** = `bonevat_bench_10k.tscn` MultiMesh VAT prototype at 64 phase
  buckets. Three alternating pairs were run; all exit code 0 and
  `counter_ok=true`. The VAT arm logged no errors/warnings; the original arm
  emitted one existing engine shutdown error at process exit
  (`Found open draw list at the end of the frame`, `RenderingDevice::_end_frame`)
  after reporting in all three runs; metrics were unaffected.

## 22.2 Measured results (median of 3 alternating 10K pairs, 5 s sample)

| Metric | original_opt (built-in optimized) | vat_b64 (VAT prototype) | Difference |
|---|---:|---:|---:|
| Average FPS (verified wall) | **33.75** (33.85/33.08/33.75) | **92.20** (92.20/92.21/92.04) | **+58.45 FPS / 2.73x / +173.2%** |
| Average wall frame time | 29.63 ms | 10.85 ms | -18.78 ms / -63.4% |
| Median wall frame time | 25.70 ms | 10.77 ms | -14.93 ms / -58.1% |
| p95 / p99 wall frame time | 35.06 / 144.50 ms | 11.38 / 11.75 ms | -23.68 / -132.75 ms |
| RuntimeProfiler frame time | **26.135 ms** (28.81/26.14/25.71) | **10.726 ms** (10.73/10.71/10.75) | **-15.41 ms / -59.0%** |
| RuntimeProfiler CPU/process | 26.106 ms | 10.716 ms | -15.39 ms |
| RuntimeProfiler render GPU | 16.792 ms | 10.698 ms | -6.09 ms |
| RuntimeProfiler scene_tree_process | 16.099 ms (AnimationMixer 7.57 ms) | 0.048 ms (no mixer) | -16.05 ms |
| RuntimeProfiler render CPU submit | 9.106 ms | 0.183 ms | -8.92 ms |
| Engine VRAM peak | **4,103.57 MB** | **104.33 MB** | **-3,999.24 MB / -97.5% / 39.3x lower** |
| Engine buffer peak | 3,758.3 MB | 23.5 MB | -3,734.8 MB |
| Actual GPU VRAM peak (`nvidia-smi`) | **5,694 MiB** | **2,019 MiB** | **-3,675 MiB / -64.5%** |
| Actual GPU VRAM delta from idle | **4,107 MiB** | **432 MiB** | **-3,675 MiB / -89.5% / 9.51x lower** |
| Engine system RAM delta | 2,157.6 MB | 200.2 MB | -1,957.5 MB / -90.7% |
| Draws | 100,009 | 40 | -99.96% |
| Primitives | 22,027,671 | 334,452 | -98.5% |
| Mean GPU utilization | 20.0% | 77.2% | +57.2 points |
| Peak GPU utilization | 73-100% | 100% | same peak |

## 22.3 Interpretation and caveats

- The baseline is CPU-bound: RuntimeProfiler CPU frame ~26.1 ms vs render GPU
  ~16.8 ms, mean GPU utilization ~20%, with ~100k draws and ~3.76 GB of engine
  buffers. The VAT prototype is GPU-bound: CPU frame ~10.7 ms, render GPU
  ~10.7 ms, mean GPU utilization ~77%, with 40 draws; opaque/depth passes
  consume ~5.7/4.9 ms GPU. VAT palette compute is cheap (~3-9 us CPU dispatch
  record per frame, 270 KB palette).
- This is a working-prototype comparison, not an isolated VAT-animation
  measurement. The VAT arm removes per-avatar `AnimationPlayer`/`Skeleton3D`
  evaluation and skinning uploads AND collapses tens of thousands of
  individual skinned draw calls into 33 MultiMesh draws; that render batching
  and instancing contributes heavily to the CPU/frame-time/draw/VRAM gains.
  The spec's optional shared-skinned-geometry stage and engine-native
  integration were not completed/isolated.
- VAT arm uses 64-bucket phase quantisation and a persistent shared palette;
  baseline advances exact per-avatar phases. VAT hides non-skinned attachment
  props and uses flat unshaded per-model tint materials; baseline keeps full
  GLB materials/props. The result is therefore an upper-bound indication of
  the architecture's potential, not a final render-quality parity benchmark.
- VAT benchmark currently supports static camera/sun/move=0 and the baked
  Walk/Idle/Run human-priest asset; moving-root/spin, terrain, runtime
  clip-switching and full M7 shared-skinned-geometry measurements remain
  follow-ups. Both arms use the same pure SAT atlas map `0,0,0,0` so shadows
  are present in both and animation mode differences dominate.

Artifacts:
- Snapshot: `goddem/tests/bonevat/benchmark_10k/` (`bonevat_bench_10k.gd/.tscn`,
  `bonevat_multimesh_skin.gdshader`, unchanged `bonevat_crowd_compute.glsl`
  copy, `run_bench_vram.ps1`, `results_summary.json`, `README.md`).
- Raw logs/VRAM JSON: `W:\Work\Godot\.tmp\bonevat-10k-bench\`.
- Screenshots: `W:\temp\bonevat_10k_{orig,vat}_p{1,2,3}.png`.

## 22.4 Compliance / follow-ups

- [x] New benchmark prototype isolated in `bonevat/bonevat_bench_10k.gd/.tscn`
  + `bonevat_multimesh_skin.gdshader` + runner script; existing `main.gd` and
  engine/C++ defaults unchanged; UTF-8 BOM source files.
- [x] Results captured with RuntimeProfiler, engine memory counters and
  external `nvidia-smi` VRAM/utilization polling; alternating 3 pairs stable.
- Follow-ups: isolate animation savings from MultiMesh batching (M7 / shared
  skinned geometry), preserve GLB materials/props or compare geometry parity,
  profile GPU-bound VAT opaque/depth cost (~10.7 ms) for further optimization,
  move-root/terrain/clip-switch support, WebGPU validation, engine-native VAT
  integration after performance justification.

**Current stopping point:** 10K indication delivered per owner request; no
further milestone/optimisation work started pending owner direction.


---

# 23. Post-M6 attribution controls and crowd-size crossover (2026-12-28)

**Status:** ATTRIBUTION CONTROLS AND 100-10K CROSSOVER SWEEP COMPLETE.

Follow-up to section 22 to separate built-in animation cost, material/prop
parity and MultiMesh batching, and to find the crowd-size crossover point.
All controls are opt-in benchmark fixtures; `main.gd` and engine C++/production
defaults remain unchanged.

## 23.1 Delivered controls

Live files: `W:\Work\Godot\animation-bench-webgpu\bonevat\`;

committed snapshot: `goddem/tests/bonevat/benchmark_attrib/` (scripts, shaders,
`results_attribution.json`, `results_crossover.json`, `README.md`).

- `bonevat_flat_parity.gdshader`: flat unshaded per-model tint matching the VAT
  arm output without palette lookup or Compute.
- `bonevat_builtin_flat.gd` + `.tscn`: stock built-in optimized scene tree
  (`AnimationPlayer`/`Skeleton3D`/per-avatar skinned `MeshInstance3D`) with
  VAT-parity rendering: skinned meshes use the flat unshaded per-model tint and
  non-skinned attachment props are hidden (`ANIM_BENCH_BUILTIN_FLAT` reports
  `flat_meshes=82500 hidden_props=20000` at 4 models/10K). This is an
  attribution control, not a production rendering mode.
- `bonevat_bench_10k.gd` updated backward-compatibly with opt-in
  `--vat_plain_mm=1`: same 33 MultiMeshes/source meshes/flat tints but a plain
  flat shader, no VAT assets/Compute pipeline/palette dispatch/palette vertex
  skinning (**static rendering floor**). Default `--vat_plain_mm=0` preserves
  the original VAT prototype; READY/RESULT lines append `dispatch_per_frame=`
  and `plain_mm=`.
- `run_bench_vram.ps1`: added `-Anim`, `-Clip`, `-Models`, `-VatPlainMm`
  switches; defaults preserve the previous fixed 10K workload.
- `run_attribution.ps1` / `run_crossover.ps1`: reproducible 3-repetition
  matrix/sweep orchestration (run under exclusive GPU lock).

## 23.2 10K attribution results (median of 3 repetitions, 21 runs)

| Arm | Avg FPS | Median wall ms | Profiler frame ms | CPU ms | Render GPU ms | Render CPU submit ms | Draws | Engine VRAM MB | Actual GPU peak/delta MiB | Mean GPU util |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `original_opt` | 33.50 | 26.23 | 27.083 | 27.054 | 17.384 | 9.180 | 100,009 | 4,135.6 | 5,172 / 4,108 | 19.7% |
| `original_frozen` (`anim=0`) | 79.50 | 12.01 | 11.994 | 11.991 | 11.937 | 7.983 | 100,009 | 4,028.3 | 5,172 / 4,108 | 30.0% |
| `builtin_flat` | 31.57 | 27.71 | 27.058 | 27.026 | 11.568 | 12.345 | 82,507 | 4,135.0 | 5,172 / 4,108 | 15.8% |
| `builtin_flat_frozen` | 97.16 | 9.84 | 10.107 | 10.091 | 7.290 | 8.264 | 82,507 | 4,027.5 | 5,172 / 4,108 | 23.9% |
| `vat_b64` | 90.48 | 10.87 | 11.124 | 11.114 | 11.080 | 0.201 | 40 | 104.3 | 1,497 / 433 | 77.3% |
| `vat_b64_frozen` (`anim=0`) | 90.47 | 10.82 | 10.730 | 10.698 | 10.708 | 0.248 | 40 | 104.3 | 1,463 / 432 | 76.1% |
| `vat_plain_mm` (static floor) | 111.86 | 8.72 | 9.051 | 9.035 | 9.018 | 0.160 | 40 | 104.0 | 1,463 / 263 | 78.0% |

Attribution findings:

- **Built-in active animation is the dominant original-arm cost.** Freezing the
  stock arm (`anim=1 -> 0`) gives 33.50 -> 79.50 FPS and 27.083 -> 11.994 ms
  profiler frame (~15.1 ms/frame active animation cost; mixer ~7.15 ms,
  scene-tree process 15.5 -> 2.8 ms, render GPU 17.4 -> 11.9 ms). Flat parity
  shows the same pattern: 27.058 -> 10.107 ms (~17.0 ms/frame) and GPU
  11.6 -> 7.3 ms.
- **Material/prop parity is GPU-only at 10K.** `original_opt -> builtin_flat`
  cuts draws 100,009 -> 82,507, primitives ~22.03M -> ~18.17M and render GPU
  17.384 -> 11.568 ms (~5.8 ms), while CPU/frame stays ~27 ms (still
  animation-bound). Engine/actual VRAM stays ~4.1 GB because full GLB resources
  are still instantiated; this control isolates rendering workload, not memory.
- **VAT removes the built-in animation/submission bottleneck.** `vat_b64` vs
  `original_opt`: 33.50 -> 90.48 FPS (+170.1%), profiler frame 27.083 ->
  11.124 ms, CPU submit 9.180 -> 0.201 ms, draws 100,009 -> 40, engine VRAM
  4,135.6 -> 104.3 MB, actual GPU VRAM delta 4,108 -> 433 MiB. Against
  `builtin_flat`: 31.57 -> 90.48 FPS (+186.6%), render GPU 11.568 -> 11.080 ms.
- **Active VAT animation is cheap at 10K.** `vat_b64` vs `vat_b64_frozen`
  changes profiler frame by only ~0.39 ms (11.124 vs 10.730 ms; GPU +0.37 ms;
  ~90.5 FPS both); earlier palette dispatch CPU record was ~3-9 us.
- **VAT palette/skin path costs ~1.7 ms GPU over the plain MultiMesh floor.**
  `vat_b64_frozen` vs `vat_plain_mm` (same 33 MultiMeshes/draws/flat tints, no
  palette compute/palette vertex skinning) is 10.708 vs 9.018 ms render GPU
  and 10.730 vs 9.051 ms profiler frame. At 10K roughly ~9.0 ms is the
  instanced rendering floor and ~1.7 ms is the VAT palette/vertex-skin path,
  plus ~0.4 ms active phase motion.

## 23.3 Crowd-size crossover (median of 3 repetitions per size, 36 runs)

| Count | Arm | Avg FPS | Median wall ms | Profiler frame ms | Render GPU ms | Draws | Engine VRAM MB | Actual GPU peak/delta MiB | VAT vs original |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 100 | original | 1,119.76 | 0.86 | 0.851 | 0.784 | 1,011 | 131.7 | 1,417 / 357* | - |
| 100 | vat_b64 | 1,242.54 | 0.78 | 0.750 | 0.706 | 42 | 92.2 | 1,493 / 433* | **+11.0%** |
| 500 | original | 530.04 | 1.86 | 1.907 | 1.775 | 5,011 | 291.2 | 1,873 / 779* | - |
| 500 | vat_b64 | 474.44 | 2.05 | 2.052 | 1.987 | 42 | 92.7 | 1,493 / 433* | **-10.5%** |
| 1,000 | original | 338.28 | 2.95 | 2.755 | 2.758 | 10,010 | 492.0 | 1,846 / 582* | - |
| 1,000 | vat_b64 | 319.40 | 3.05 | 3.053 | 2.996 | 41 | 93.2 | 1,493 / 433* | **-5.6%** |
| 2,500 | original | 161.09 | 6.06 | 5.834 | 5.480 | 25,009 | 1,106.7 | 2,423 / 1,126 | - |
| 2,500 | vat_b64 | 230.87 | 4.24 | 4.227 | 4.164 | 40 | 95.2 | 1,493 / 433 | **+43.3%** |
| 5,000 | original | 74.54 | 12.42 | 12.186 | 9.537 | 50,009 | 2,131.6 | 3,379 / 2,319 | - |
| 5,000 | vat_b64 | 138.56 | 7.07 | 7.059 | 6.994 | 40 | 98.2 | 1,493 / 433 | **+85.9%** |
| 10,000 | original | 31.59 | 28.53 | 30.785 | 17.484 | 100,009 | 4,135.6 | 5,168 / 4,104 | - |
| 10,000 | vat_b64 | 90.88 | 10.80 | 10.863 | 10.823 | 40 | 104.3 | 1,493 / 433 | **+187.7%** |

`*` Small-count actual GPU VRAM delta is noisy due to process-start snapshot
and driver allocation reuse; use engine VRAM peak for small-count comparisons.

- VAT is **slower at 500 / 1,000** (-10.5% / -5.6% FPS) and slightly faster at
  100 (+11.0%, lower draws/engine VRAM); it becomes clearly faster by **2,500**
  (+43.3%) and scales strongly at **5,000** (+85.9%) and **10,000** (+187.7%).
- VAT engine VRAM stays ~92-104 MB at all sizes; stock grows to ~4.14 GB at 10K.
- 10K values differ slightly from section 22 (original ~31.6 vs 33.75 FPS, VAT
  ~90.9 vs 92.2 FPS), reflecting normal run-to-run variance; compare medians
  within a dataset.

## 23.4 Compliance / caveats / follow-ups

- [x] New files use UTF-8 BOM; controls are opt-in benchmark fixtures with
  `main.gd` and engine C++/defaults unchanged.
- [x] All 57 runs (21 attribution + 36 crossover) exit 0 with `counter_ok=true`;
  original stock arms log only the known shutdown error; new/VAT arms log none.
- [x] Results captured in `benchmark_attrib/results_attribution.json` and
  `results_crossover.json` with per-run/median data, README and reproducible
  orchestration scripts; raw logs/VRAM JSON in
  `W:\Work\Godot\.tmp\bonevat-attrib\{attrib,crossover}\`.
- Caveats: flat-parity controls intentionally change appearance/hide props;
  `vat_plain_mm` is a static rendering floor; engine `TOTAL_PRIMITIVES_IN_FRAME`
  for MultiMesh instancing is not directly comparable to per-instance mesh
  primitive counts; VAT still uses 64 phase buckets, static camera/sun/move=0
  path and baked human-priest clips; small-count actual GPU VRAM deltas noisy.
- Follow-ups: profile/optimise VAT opaque/depth GPU-bound ~10.7 ms (roughly
  ~9.0 ms instanced floor + ~1.7 ms VAT palette/vertex-skin path), full
  Scenario A-D / remaining matrix arms, M7 shared skinned geometry if useful,
  move-root/terrain/clip switching, WebGPU validation, engine-native
  integration only after measurable justification.

**Current stopping point (2026-12-28):** Option A M8 engine runtime foundation
implemented and validated; M9/M10 partial (functionally drop-in stock-scene
rendering + per-entity fallback + shared animator timeline; engine batching
performance and engine SAT/temporal runtime remain follow-ups). Stop here for
owner review/integration-agent handoff.


---

# 24. Option A -- Engine-native dual-path VAT animation plan (adopted 2026-12-28)

**Status:** PLAN ADOPTED -- implementation starts with Milestone 8. This
section supersedes prototype-only assumptions in earlier sections for the
production integration path; sections 1-23 remain the validated specification
and measured prototype history. No engine C++ or production defaults have been
changed yet.

## 24.1 Decisions (locked for Option A)

1. **Engine-native, not a GDExtension addon.** GDExtension cannot transparently
   replace `AnimationMixer`/`AnimationPlayer` evaluation or engine
   `MeshInstance3D` skinning/draw submission, requires scene/node changes, and
   would lose the fork's SAT/GDR engine APIs. Since we own `goddem` and the
   measured bottleneck is core animation/skinning, VAT belongs in the engine.
   A GDExtension remains an optional future tooling/baker/preview layer only.
2. **Keep the existing objects and animator.** Scenes continue to use
   `AnimationPlayer` / `AnimationMixer`, `Skeleton3D`, skinned
   `MeshInstance3D`, `BoneAttachment3D`, materials and props. No replacement
   `VatMesh`/`VatSkeleton`/separate animator object is required. The existing
   animator gains a second pose-resolution path.
3. **External baking remains external for now.** `twodog.bonevat` / `twodog.sat`
   (C#) continues to bake animation textures, skeleton metadata and SAT/temporal
   SDF assets. The engine consumes, validates, binds and renders those baked
   assets. An in-engine/editor import/bake hook is deferred.
4. **Single global switch plus per-entity override.** VAT is opt-in and stock
   legacy remains the default. Planned switch surface:
   - project setting / engine singleton/API, e.g.
     `rendering/animation/backend="default"|"vat"` and
     `Engine.set_animation_backend("default"|"vat")` / getter;
   - `AnimationMixer` / `AnimationPlayer` per-instance resolver override
     (`inherit` / `legacy` / `vat`) for explicit per-entity control;
   - effective mode is resolved per entity at frame boundaries; unsupported
     assets/features automatically fall back to legacy with a diagnostic.
   Exact property/API names may be refined in Milestone 8, but the global switch
   + per-entity override contract is fixed.
5. **Bones stay on the entities.** VAT drives rendering without deleting or
   replacing `Skeleton3D` nodes or bone hierarchy. Entities that need IK, aim,
   kneel/procedural poses, physics/ragdolls, blending during transitions or
   CPU bone queries can escalate to the legacy skeleton resolver on demand (and
   return to VAT later). Default policy: large/far/crowd entities use VAT;
   active/near/overridden entities use legacy skeleton path. This hybrid
   escalation is a required feature, not an optional add-on.
6. **Rendering stays transparent to scene authors.** The engine renderer owns
   VAT palette reconstruction and engine-managed instancing/batching of the
   existing meshes/materials while preserving transforms, culling, LODs,
   materials/surfaces, attachments/props and shadows. VAT entities disable the
   conflicting GDR GPU-animation resolution stage for that skeleton; reuse GDR
   instance/culling/LOD/shadow-bounds infrastructure rather than building a
   parallel renderer. The current benchmark's hardcoded MultiMesh takeover is a
   prototype reference, not the production scene API.
7. **First supported animation scope and fallbacks.**
   - Primary animator: `AnimationPlayer` under `AnimationMixer`; VAT supports
     clip play/seek/pause/speed/loop, one-shot completion events/signals and
     clip switches (initially cross-fade during a blend by switching that
     entity to legacy until the blend completes; add dual-pose VAT blending
     later if measured worthwhile).
   - `AnimationTree`, complex blend trees, runtime-modified tracks, procedural
     bone overrides/IK, physics/ragdoll driving, morph/blend shapes and
     non-skinned attachment assumptions that require CPU bone poses fall back
     to legacy skeleton resolution until separately implemented.
   - Keep `RGBA16F` baseline as correctness reference first; quantised
     `bvat_quantized_v1` support is an opt-in follow-up after the baseline
     engine path passes. Default phase buckets 64 (configurable 16/32/64/512
     as validated in M5); engine bone capacity limited by GPU texture width,
     not the prototype's 64-bone test clamp.
   - WebGPU/unsupported backends fall back to legacy; Vulkan desktop Forward+
     is the first engine validation target.
8. **SAT shares the VAT timeline.** External SAT/temporal atlas assets are
   accepted by the engine; VAT animation state/time drives shadow phase, clip
   selection and mode handoff from one timeline. Existing SurvivorDemo
   `LivingShadowField` must be able to consume the same phase/state initially;
   engine-managed living-creature SAT shadow integration follows in M10.
9. **Downstream acceptance target is C# SurvivorDemo** (`W:\Work\Visual
   Studio\AlphiSoft\AlphiSoft.Simulation.SurvivorDemo`), but the engine feature
   remains generic. SurvivorDemo keeps its existing backend switch and default;
   VAT is added as an opt-in selection that binds external baked assets and
   requires no per-entity script/node rewrite.
10. **Pinned release stays untouched until M11.** Do not tag/pin VAT as a
    drop-in release until engine integration, SurvivorDemo adoption, parity
    tests and performance checks pass the M11 gate.

## 24.2 Engine architecture

### 24.2.1 Baked asset and binding layer

- Engine-side resource/loader for external `bvat_animation_v1` metadata + DDS
  texture and `bvat_skeleton_v1` metadata (rest/ref/inverse-bind data), with
  format validation, clip table, sample rate, looping and texture format checks.
- Compute/validate the skeleton compatibility signature in engine against the
  target `Skeleton3D` (bone names, order, parents) and reject mismatches with
  fallback to legacy. Support multiple compatible skeleton reference poses
  (M3 grouping) and later `bvat_quantized_v1` metadata/bitstreams.
- Binding contract: engine accepts a baked animation asset explicitly per
  rig/model (prototype resource/property/asset library configured once) and/or
  via a conventional sidecar/manifest lookup; no runtime baking inside the
  engine. The engine must expose diagnostics for missing/incompatible assets.
- SAT/temporal assets: metadata + DDS/PNG atlas resources reusable by engine
  SAT shadow materials; temporal SDF metadata accepted as optional later.

### 24.2.2 Dual-path `AnimationMixer` / `AnimationPlayer` resolver

- `AnimationMixer`/`AnimationPlayer` owns clip state and time as today. A
  resolver interface selects legacy pose evaluation or VAT timeline evaluation.
- VAT path:
  - advances shared/grouped timeline state, selects clip/frame/phase bucket,
    updates per-entity palette row selection, dispatches batched palette
    compute (or bound per-entity palette views) once per active group;
  - emits animation events / `AnimationFinished` for one-shots and updates
    `CurrentAnimation`, `CurrentAnimationPosition`, `IsPlaying`, speed/pause
    queries consistently;
  - avoids per-track sampling and per-entity `Skeleton3D` pose uploads for VAT
    entities.
- Legacy path remains byte-for-byte stock behavior; is used for fallback,
  active/scaled entities, blends/overrides/IK/ragdoll and unsupported cases.
- Per-entity escalation API and automatic policy:
  - API to request legacy/VAT per entity and query effective resolver/mode;
  - automatic triggers: asset missing/incompatible, active/near override,
    blend in progress, procedural pose override/IK/ragdoll, morph/blend shape,
    moving/visibility/LOD conditions requiring skeleton pose, and CPU bone
    query/attachment handoff;
  - handoff preserves clip, normalized time/phase, speed and blend intent;
    short cross-fade/pose match where needed; VAT-to-legacy seeds the skeleton
    from the current VAT pose/time (CPU/GPU palette query on demand) before
    physics/IK takes over; legacy?VAT captures pose/time and returns at the
    matching phase bucket. Avoid needing every bone updated every frame while
    on VAT.
  - attachments/props: either updated from on-demand bone transforms or moved by
    engine VAT attachment support; if an entity needs active attachment bone
    queries it can remain/escalate legacy.
- `AnimationTree` and advanced blending: documented legacy fallback initially;
  revisit only after M8-M9 measurements justify it.

### 24.2.3 Engine-managed VAT rendering

- Engine renderer registers VAT-driven skinned `MeshInstance3D` surfaces from
  VAT-resolved skeletons into internal VAT batches keyed by compatible
  skeleton/shader/material/mesh-part; renders them with palette-texture
  vertex skinning in the engine's standard forward/material pipeline
  (preserving albedo, textures, PBR, normals/tangents, shadows and per-surface
  materials) rather than prototype flat unshaded tints or hidden props.
- Scene nodes remain intact; when an entity is VAT, its normal per-node skinned
  draw is suppressed and the engine batch draw is used; on escalation to
  legacy, remove it from the VAT batch and restore normal `MeshInstance3D`
  drawing. Attachments/non-skinned props remain visible and follow the mode.
- Preserve moving roots, rotation/spin, terrain placement, visibility ranges,
  LOD/culling and dynamic AABBs; integrate with GDR instance metadata,
  GPU culling/LOD/indirect draws and shadow bounds; VAT entities opt out of
  the GDR GPU-animation stage to avoid duplicate work.
- Palette cache keyed by compatible skeleton reference pose + clip + phase
  bucket; support multi-model/multi-clip/multi-material groups, engine-managed
  buffers/uniform sets and ordered cleanup. Shared palettes per pose group
  (M3) and phase-bucket quantisation (M5) carry over; engine owner owns buffer
  lifetime and streaming/preload.
- Fallback to legacy MeshInstance3D path if backend features
  (RGBA16F/RGBA32F storage/sampling, compute, vertex texelFetch, shader
  injection) are unavailable.

### 24.2.4 SAT integration

- Use one animation state/timebase for VAT animation and SAT shadow phase;
  clip switches, blends, pause/speed and per-entity legacy escalation must keep
  shadow phase/presentation synchronized.
- Engine accepts external baked SAT single96 SDF atlases and metadata (existing
  official SAT path) plus optional temporal SDF assets from M6; current
  SurvivorDemo `LivingShadowField` exposes/consumes shared clip phase and stays
  visually compatible; later engine-managed living-creature SAT shadow path
  removes the need for consumer-owned quad management.
- When an entity escalates legacy/VAT, shadow LOD/native-vs-atlas state and
  phase hand off consistently; moving roots/camera/terrain updates included.

## 24.3 Supported / unsupported matrix for the first engine pass

| Feature | M8/M9 VAT behavior |
|---|---|
| `AnimationPlayer` clip play/looping/seek/pause/speed | Supported (VAT resolver) |
| Clip switch / one-shot completion signals | Supported; blends fallback legacy during transition |
| `AnimationTree` / complex blend trees | Legacy fallback initially |
| Procedural bone overrides (aim, kneel, bob), IK | Per-entity legacy escalation (or global legacy) |
| Ragdoll/physics bones | Per-entity legacy escalation with pose handoff |
| Skinned meshes/materials/props/attachments | Preserved through engine rendering; active attachment bone queries may escalate |
| Moving roots, spin, terrain placement | Supported in M9 engine-managed instances |
| Morph/blend shapes, non-uniform animated scale, unsupported skeleton signature | Legacy fallback |
| SAT shadows / temporal SDF assets | Shared timeline M10; discrete sat official path first |
| Quantised `bvat_quantized_v1` | Optional follow-up after RGBA16F baseline |
| WebGPU / unsupported GPU features | Legacy fallback |

## 24.4 Updated milestones and review gates (stop after each for owner review)

### Milestone 8 -- Engine VAT runtime foundation (Option A Phase 1)

Deliverables:

1. Engine-side external baked asset loader/resource (`bvat_animation_v1` +
   `bvat_skeleton_v1`, RGBA16F DDS first), signature validation and binding
   API/diagnostic, plus optional sidecar/manifest convention.
2. Global switch (project setting + `Engine.set_animation_backend`/CLI hook) and
   per-instance resolver override; default remains legacy.
3. `AnimationMixer`/`AnimationPlayer` dual-path resolver for VAT timeline:
   play/seek/pause/speed/loop/clip switch, one-shot `AnimationFinished`/event
   emission, state getters; fallback during unsupported cases (blends/overrides
   initially legacy).
4. Engine palette compute + VAT skinned rendering for existing
   `MeshInstance3D`s for correctness/single-entity and small crowd tests
   (engine-owned compute/buffers/shader path; no replacement scene nodes); keep
   `Skeleton3D` bones present.
5. Per-entity escalation API/handoff skeleton (VAT-to-legacy) with clip/time/phase
   preservation and on-demand pose query/sync; tests for loop/seek/clip
   switch/signal/fallback/asset mismatch.
6. Vulkan Forward+ validation scene: existing `AnimationPlayer` avatar scene
   toggled by the global switch + per-entity override; A/B correctness vs
   legacy and CPU/GPU timing report; no production defaults changed.

Review gate: stop after M8 for owner review.

### Milestone 9 -- Engine-managed VAT batch rendering + hybrid escalation (Phase 2)

Deliverables:

1. Transparent engine-managed VAT instancing/batching of VAT-driven
   `MeshInstance3D` surfaces with full material/normal/shadow parity,
   attachments/props, moving roots/rotation, terrain placement, visibility/
   culling/LOD and dynamic bounds.
2. Integration with GDR instance/render-list/culling/animation-LOD/shadow-bound
   infrastructure; VAT entities opt out of conflicting GDR GPU animation.
3. Automatic hybrid escalation policy + explicit per-entity API: IK/aim/kneel/
   ragdoll/blends/CPU-bone queries/unsupported features switch entity to legacy
   and back seamlessly; diagnostics/instrumentation.
4. 10K + 100-10K crossover benchmark through the engine-native switch/scene
   (not the prototype subclass), VRAM/draw/frame-time comparison; re-check
   medium-count crossover/policy; optional M7 shared-skinned-geometry
   evaluation if still relevant.
5. Multi-model/multi-clip/multi-material loading/lifetime tests and worker
   stress tests; no production default changes.

Review gate: stop after M9 for owner review.

### Milestone 10 -- SAT/temporal asset + shared timeline integration (Phase 3)

Deliverables:

1. Engine acceptance of external SAT single96 SDF atlas assets/metadata and
   optional `bvat_temporal_sdf_v1` assets; binding/validation/fallback.
2. Shared VAT/SAT timeline phase/clip/pause/speed/escalation synchronization;
   engine API for survivor-style shadow fields to query the same state; validate
   moving-root/terrain/camera/clip-switch/fallback sync.
3. Engine-managed living-creature SAT shadow integration path (or documented
   minimal API for consumer shadow field if engine-managed path is staged
   later); temporal SDF interpolation/quality/performance comparison against
   discrete SAT frames.
4. Visual/sync tests and diagnostics; default remains legacy/discrete SAT until
   accepted.

Review gate: stop after M10 for owner review.

### Milestone 11 -- SurvivorDemo adoption, parity validation and release pin (Phase 4)

Deliverables:

1. Integrate VAT into SurvivorDemo's existing animation switch (add opt-in
   `Vat`/`AnimatorMethod` option; default unchanged); pass/bind external baked
   animation and SAT assets; keep existing meshes/animator/node graph.
2. Validate worker and animal rigs, locomotion/actions, clip switches, aim/
   kneel/bow overrides, ragdoll escalation/handoff, attachments/props, moving
   units, terrain and SAT shadows; C# unit suite + GPU validation.
3. Measure before/after frame time, CPU/GPU, VRAM, draw counts and correctness;
   update plan/code_review/handover/benchmarks docs; verify stock defaults
   unchanged unless separately justified.
4. Build/tag/pin new engine release (final naming in release task) and hand to
   downstream test agent; keep existing `2026-12-27.1` pin untouched.

Review gate: stop after M11 for owner review.

## 24.5 Known risks and validation requirements

- Renderer batching in the engine is the largest implementation risk
  (transparently batching existing `MeshInstance3D`s while preserving
  materials/shadows/culling/LOD/attachments). De-risk in M8 with engine-owned
  compute/palette + simple per-node rendering and tests before M9 batching.
- `AnimationMixer` signal/clip/blend semantics and VAT-to-legacy handoff are the
  second risk; validate clip state getters, `AnimationFinished`, phase
  preservation and pose continuity with unit/integration tests.
- Keep the stock legacy path untouched and default; every VAT failure must fall
  back to legacy with a clear diagnostic.
- Keep external baking out of scope through M11; `twodog.bonevat` output formats
  stay compatible with the engine loader.
- Do not copy benchmark prototype shortcuts into production: no hardcoded asset
  paths/tints/four-model assumptions, no hidden props or flat-only materials, no
  static-only transforms, no benchmark-only SAT overrides.
- Deferred: in-engine baking/import plugin, GDExtension distribution,
  comprehensive `AnimationTree` VAT path, morph/blend shapes, WebGPU/mobile
  path, full quantised/temporal production rollout, full Scenario A-D matrix.

**Immediate M8 starting slice:** define and implement the engine asset resource +
signature validation, global switch API + per-entity override enum, dual-path
`AnimationPlayer`/`AnimationMixer` VAT timeline resolver, and a minimal engine
palette/skinning path validated on an existing `AnimationPlayer` avatar scene
with legacy fallback intact.


## 24.6 Implementation status (2026-12-28)

**M8 engine runtime foundation implemented; M9/M10 partial -- stopped for owner
review/Integration-agent handoff.** Engine changes are on branch
`BoneVATAnimations` in `goddem`; stock defaults remain legacy and no release has
been pinned.

Implemented:

- `core/goddem/bonevat/bonevat.h/.cpp`: backend/resolver mode parsing, project
  setting init, external `.bvat.json` + RGBA16F DDS loader, signature
  computation/validation, shared asset cache and float32 texel payload.
- `core/core_bind.*`, `core/register_core_types.cpp`, `main/main.cpp`:
  `goddem/animation/backend` setting and `Engine.set_animation_backend` /
  `get_animation_backend`.
- `scene/3d/skeleton_3d.*`: `bonevat_set_asset_path`,
  `bonevat_set_resolver_mode`, effective resolver/queue/status diagnostics,
  shared renderer asset RID cache, VAT GPU setup using skeleton rest/parents/
  bind data and preserved bones.
- `scene/animation/animation_mixer.*` / `animation_player.*`: VAT resolution
  branch in the existing single-animation fast path with normal playback time,
  clip name, lifecycle and signals; GDR LOD early-skip bypassed for VAT;
  per-entity legacy override/fallback.
- `servers/rendering/...`: new VAT asset/clip/texel renderer API and buffers;
  `gdr_animation.glsl` branch samples baked delta texels, applies
  reference-relative pose reconstruction/FK/bind compose into the skeleton
  atlas; existing engine skinning/materials/shadows/bounds continue.
- Harness/snapshot: `animation-bench-webgpu/bonevat/bonevat_engine_harness.gd/.tscn`,
  `goddem/tests/bonevat/engine_vat/` (README, results, harness copy);
  integration guide `goddem/docs/bonevat_engine_integration.md`.

Validation summary:

- 4-avatar stock scene (no mesh/animator replacement), Walk static-phase
  screenshots legacy vs VAT near-match (mean pixel delta 1.54/255); all 4
  skeletons bound and queued every frame.
- Idle/Walk clip runs, mixed per-entity override (alternating VAT/legacy),
  SAT-shadow runner and `counter_ok=true` all pass with no script/engine errors.
- 1,000 avatars engine VAT: 249.2 FPS / 4.07 ms median / 10,010 draws / 489.5 MB
  engine VRAM.
- 10,000 avatars engine VAT: 19.2 FPS / 51.47 ms median / 53.35 ms profiler
  frame / 100,009 draws / 4,056 MB engine VRAM. This is **slower than the
  optimized legacy arm** because per-node draws/VRAM remain and one model
  (human-priest) has CPU attachment-bone fallback; dedicated engine
  MultiMesh/batching is the main remaining performance work for M9.
- SAT shared timeline: existing SAT shadow path remains driven by the same
  `AnimationPlayer` clock; no engine SAT/temporal asset runtime yet (M10 partial).

### 24.6.1 Remaining gaps (detailed handoff list)

**A. M9 -- engine-managed VAT batch/instancing renderer (largest gap).**
- Current engine path reuses the stock skeleton-atlas/GDR GPU animation and
  standard per-node `MeshInstance3D` draw submission. It preserves materials,
  normals, props, shadows, culling and bones, but it does **not** batch draws.
- At 10K this leaves 100,009 draws and ~4,056 MB engine VRAM; measured engine
  VAT is 19.2 FPS / 51.47 ms median / 53.35 ms profiler frame (27.34 ms render
  GPU, 18.63 ms animation mixer, 36.82 ms scene-tree process) versus ~33.5 FPS
  optimized legacy and ~90 FPS prototype MultiMesh at 10K.
- Required work: transparent engine-side instancing/batching of VAT-driven
  skinned `MeshInstance3D` surfaces while preserving per-surface materials,
  props/attachments, moving roots/rotation, terrain placement, visibility
  ranges/LOD/culling, dynamic bounds and shadows; suppress duplicate per-node
  draws while keeping original nodes/bones intact for logic/IK/ragdoll; restore
  normal node drawing on per-entity legacy escalation.
- Must integrate with GDR render-list/instance/culling/animation-LOD/shadow
  bounds rather than creating a second disconnected renderer; VAT entities must
  opt out of conflicting GDR GPU-animation stage work. Re-run 1K/2.5K/5K/10K
  and 100-10K crossover through the engine switch and compare with prototype
  MultiMesh numbers; optional M7 shared skinned geometry can be evaluated here.
- Root cause to preserve in design: benchmark prototype's speed came from
  33 MultiMesh draws + ~270 KB palette + reduced scene VRAM (~104 MB), not from
  animation evaluation alone (attribution section 23: built-in active animation
  ~15.1 ms/frame; material/prop parity ~5.8 ms GPU; VAT palette/skin ~1.7 ms GPU;
  active VAT motion ~0.39 ms). The engine path currently gets the animation GPU
  win but not the batching/memory win.

**B. CPU attachment fallback cost (blocks clean 10K engine scaling).**
- `human-priest` has two attachments under `BoneAttachment3D` whose props are
  `Node3D` wrappers (`attach-held-prayer-bead-strand`,
  `attach-held-swinging-censer`) containing MeshInstance children. Engine GDR
  attachment classification treats them as CPU-required; diagnostics show
  `cpu_bones=8`, `gpu_attach=false` for those skeletons (other three models:
  `cpu_bones=0`, `gpu_attach=true`).
- This adds CPU attachment-bone sampling/FK for 2,500 avatars at 10K and
  partially explains why engine VAT is slower than legacy at that scale.
  Options: extend `_gdr_check_attachment_prop_gpu_eligible`/collector to wrapper
  subtrees; let VAT engine handle attachment transforms from the skeleton
  global-pose mirror/palette; or, when attachment props remain CPU-owned,
  preserve an exact lightweight CPU path without dragging the whole skeleton
  into the generic CPU blend path. Add tests for wrapper/child prop structures.

**C. M10 -- engine SAT/temporal asset runtime (partial).**
- The engine currently only provides SAT shadow LOD configuration
  (`core/goddem/sat/sat_shadow_config.*`, `Engine.get/set_sat_shadow_lod_*`);
  SAT atlases/quads are still consumer-side (`LivingShadowField` in SurvivorDemo
  / harness shader). There is no engine SAT asset resource/loader/manager or
  engine-managed living-creature SAT shadow rendering, and temporal SDF
  (`bvat_temporal_sdf_v1`) is C#/prototype-only (`2dogMT/twodog.bonevat` +
  `harness_m6`).
- What works now: VAT preserves the normal `AnimationPlayer` playback clock and
  clip state, so existing SAT phase consumers driven by that clock remain
  synchronized; SAT-shadow harness runs with engine VAT exit 0 `counter_ok`.
- Remaining work: engine-side external SAT atlas/metadata resource/API;
  optional temporal SDF asset loading/interpolation; shared VAT/SAT timeline
  API (phase/clip/pause/speed/fallback transitions); optional engine-managed
  living-creature SAT shadow path or documented minimal state query API for
  consumer shadow fields; sync/quality/perf validation on moving roots, terrain,
  camera cuts, clip switches, pause/speed and VAT-to-legacy transitions.

**D. Animator/feature fallbacks not yet native VAT.**
- `AnimationTree`/blend trees and true multi-clip VAT blending (current blends
  fall back to legacy via generic mixer path); one-shots/clip switching work
  through normal `AnimationPlayer` lifecycle but VAT only resolves the current
  single clip.
- Runtime-modified tracks, procedural pose overrides/IK, morph/blend shapes,
  non-uniform animated scale and physics/ragdoll-driven bones: automatic legacy
  fallback via modifier/override/rest/signal checks; verify each explicitly in
  SurvivorDemo (BowDraw, Kneel, aim, ragdoll start/stop, attachment props).
- Quantised `bvat_quantized_v1` engine decode is not implemented (RGBA16F
  baseline only); coefficient/quantisation quality stays M4-validated in C#/GPU
  harness only.
- WebGPU/mobile/other backends fall back legacy; only Vulkan Forward+ desktop
  was validated. No in-engine/import-plugin baking; external C# baker required.
- No typed GodotSharp/C# methods were added; C# calls existing `Engine.Call`/
  `GodotObject.Call`; asset binding is currently explicit per `Skeleton3D`
  (`bonevat_set_asset_path`). A project-level asset manifest/auto-discovery and
  prototype-level binding convenience are not implemented.
- Diagnostic `ObjectDB`/RID leak warnings from early builds were fixed
  (`BoneVAT::clear_asset_cache` in `Main::cleanup`; shared renderer asset RID
  refcount released in `~Skeleton3D`); keep leak checks in future runs.

**E. M11 -- SurvivorDemo integration/validation/release pin (next workflow).**
- Add opt-in VAT selection to SurvivorDemo's existing animation switch
  (`AnimatorMethod`/`AnimationBackend`), bind external baked assets per
  prototype/model, preserve default legacy; validate workers/animals, clips,
  overrides/ragdolls/moving roots/terrain/SAT/attachments/perf, run C# test suite,
  then build/tag/pin a new engine release. Do not overwrite pinned `2026-12-27.1`.
- Current engine API and C# sketch are documented in
  `docs/bonevat_engine_integration.md`.

### 24.7 Suggested benchmarking before continuing M9/M10

Owner intends to run additional benchmarking before resuming milestones. Useful
measurements on the new engine binary (Vulkan Forward+, RTX 3060, exclusive GPU
lock, same SAT/workload as M6/10K benchmarks):

1. Engine VAT vs legacy at 100/500/1K/2.5K/5K/10K with the stock-scene engine
   harness (`bonevat_engine_harness.tscn`), capturing FPS, median frame,
   RuntimeProfiler frame/CPU/GPU/submit, animation mixer/scene-tree breakdown,
   draws, engine VRAM, actual GPU peak/util and `counter_ok`.
2. Repeat with `models=1` per model (elf-hunter, dwarf-knight, dwarf-berserker,
   human-priest) to isolate the human-priest CPU attachment fallback cost and
   per-model scaling.
3. Compare engine VAT vs prototype MultiMesh (`bonevat_bench_10k.tscn`) at the
   same counts to quantify the remaining batching/VRAM gap and establish M9
   acceptance targets.
4. Enable SAT shadows and run moving-root/spin/terrain variants once harness
   support is added; measure mesh/material parity and SAT phase sync.
5. Only after these numbers are recorded should M9 batching design (and M10
   SAT/temporal engine runtime) be prioritized/scoped.

**Benchmarking stop point:** implementation is paused at M8 complete + partial
M9/M10 so benchmarking can proceed before the next milestone. No production
defaults changed; pinned release untouched.

### 24.8 100K irregular-terrain manual benchmark - full-detail baseline (2026-12-28)

Separate manual stress level outside the 100..10K sweep on pinned
`2026-12-27.1`. Owner rejected the earlier chunk-cull prototype because
avatars disappeared on zoom and flat tints hid detail; the demo was rebuilt as
an **unoptimised full-detail baseline**: all 100,000 avatars stay visible at
every zoom, with source meshes, original vertex colours under Forward+ PBR and
all rigid props. No decimation, no render-distance cull, no LOD simplification
yet. Live files: `animation-bench-webgpu/bonevat/bonevat_bench_100k_terrain.gd/.tscn`,
`bonevat_multimesh_pbr.gdshader`, `bonevat_multimesh_pbr_alpha.gdshader`,
`run_100k_terrain.ps1`; updated terrain placement/alpha hook in
`bonevat_bench_10k.gd`; restored no-cull `bonevat_multimesh_skin.gdshader` and
`sat/sat_shadow_terrain_distance.gdshader`. Snapshot/results/README:
`goddem/tests/bonevat/benchmark_100k_terrain/`.

- Workload: 100,000 avatars on `main.gd`'s irregular terrain (827.37 m, 160
  cells, 5.0 m amplitude, -7.84..2.01 m), 4 models, Walk, VAT 64 buckets, SAT
  single96 SDF terrain-conforming shadows, 1280x720 uncapped, RTX 3060.
- Full detail: 33 skinned source mesh parts with original vertex colours
  (`vertex_color_use_as_albedo`, linear/sRGB false; roughness 0.85, metallic
  0, specular 0.5, double-sided) + 8 rigid props converted to rest-model space
  and bound weight 1.0 to their `BoneAttachment3D` bone (bows, tower shield,
  maul, greataxe, prayer-bead strand, censer ring/body, alpha-blended smoke).
  41 VAT MultiMeshes total; no flat tint, no hidden props, no distance cull.
- Measured performance hit (both runs exit 0, `counter_ok=true`, no script or
  shader errors):
  - Overview 100K full detail: **5.98 FPS / 166.88 ms median** (profiler
    166.53 ms; depth 65.85 ms + opaque 96.84 ms + transparent/SAT 3.74 ms;
    48 draws, 322.4 MB engine VRAM, 507.0 MB static peak).
  - Close preset 100K full detail (all 100K still submitted): **1.69 FPS /
    591.52 ms median** (depth 224.06 ms + opaque 365.13 ms + transparent/SAT
    2.54 ms; 47 draws, 318.4 MB engine VRAM, 506.6 MB static peak).
  - Reference: previous 10K flat prototype 92.2 FPS / 10.77 ms / 40 draws /
    104.3 MB; previous 100K flat unshaded overview 18.25 FPS / 53.34 ms.
    Full detail costs ~3.05x the flat 100K overview frame time and ~15.4x the
    10K flat prototype at overview. GPU-bound in depth prepass + opaque pass.
- Owner direction: do not pre-optimise before seeing the hit; no mesh
  decimation (intermediate LODs should extend LOD levels, e.g. expanding the
  planned LOD2 into LODs 2-3 and 4), and SAT-style billboarding is the final
  LOD in a later milestone. Next step is to design/implement those extended
  LOD levels after this baseline is reviewed.
- `models` is forced to 4 above 30,000 avatars due to base terrain SAT
  slot-state texture axis limit; sun changes use the base slow 100K SAT
  scan/rebuild path; camera movement triggers only the incremental tier-rebuild
  path (camera/LOD rebuild; it does not rebuild SAT rows/transforms). Pinned
  release and production defaults unchanged; M9/M10 remain open.
- **Spiral profiling 2026-12-28 (RuntimeProfiler + Tracy):** 50 s flyby
  (8/14/8/20 s settle/descent/closeup/ascent): overall 4.71 FPS (236 frames,
  median 158.8 ms, p95 594.1 ms, 47 draws, 117.0M primitives, 318.4 MB VRAM).
  Phase FPS: top_settle 6.37 (median 156.2 ms; GPU depth 61.9 + opaque 91.8 +
  SAT 3.8), spiral_down 5.61 (median 157.0), closeup_hold **1.68 FPS** (median
  594.2 ms; depth 224.2 + opaque 366.9 + SAT 2.5), spiral_up 4.62 (median
  168.8). Tracy overview: fence wait 154.75 ms of 156.25 ms (99% GPU wait; CPU
  process 0.44 ms). Tracy closeup: fence wait 580.83 ms of 595.31 ms (97.6%);
  SceneTree process 13.27 ms of which `_sat_update`/`_sat_maybe_rebuild`
  12.71 ms (camera-moving 100K SAT tier scan/rebuild; max 15.65 ms).
  **Red flag confirmed:** draws stay 47 and primitives ~117M in all phases;
  a steep-down fixed camera with only ~13 avatar origins in frustum still runs
  1.69 FPS / 591.54 ms / 47 draws / 117,021,022 primitives ? zooming does not
  reduce submission because 41 full-grid VAT MultiMeshes have no per-instance
  visibility culling. SAT transparent pass is only 2.5-3.8 ms. Bottleneck is
  submitted full-detail 100K skinning/geometry plus close-up overdraw, not SAT
  or CPU. Artifacts: `tests/bonevat/benchmark_100k_terrain/
  results_100k_spiral_profile.json`, `bonevat_bench_100k_profile.gd/.tscn`,
  `capture_tracy_100k_spiral.ps1`, CSV/trace copies; raw logs in
  `W:\Work\Godot\.tmp\bonevat-100k-profile\`. Next: implement real
  per-instance/spatial LOD+culling while keeping in-view avatars visible
  (extended LOD levels, later SAT billboard final LOD); reduce moving-camera
  SAT tier-scan CPU cost as secondary.
- **Quick win implemented 2026-12-28: spatial chunk frustum culling.** Split
  the 41 full-grid VAT MultiMeshes into spatial chunks (default
  `chunk_axis=16` => 256 chunks, 10,496 MultiMesh nodes, ~20x20 avatars/chunk,
  conservative per-chunk AABB). All chunks stay visible and are frustum-culled
  by Godot; no distance cull, no hiding, no decimation/LOD change; no avatar
  disappears on zoom. Results (GDR disabled; manual runner default):
  steep-down camera with ~13 origins in frustum **1.69 -> 54.64 FPS / 591.5 ->
  18.20 ms**, 117.0M -> 16.7M primitives, 375 draws, depth 6.16 + opaque 10.23
  + SAT 1.64 ms; `close` preset 1.69 -> **14.40 FPS / 69.22 ms** (2958 draws,
  43.5M prims, depth 26.67 + opaque 40.27 + SAT 2.07); 50 s spiral overall
  4.71 -> **16.05 FPS** (805 frames, median 40.7 ms, p95 157.9 ms), closeup_hold
  1.68 -> **14.84 FPS / 67.4 ms**, spiral_down 5.61 -> 15.65, spiral_up 4.62 ->
  20.60, motion 4.41 -> 17.86. Overview/top settle unchanged 6.2-6.35 FPS
  / 156-160 ms (all 256 chunks in frustum; 10,502 draws hidden under GPU wait).
  Axis sweep few-visible: 8 -> 25.19, 10 -> 38.26, 12 -> 45.99, 16 -> 54.64 FPS;
  build ~3.5-3.6 s; +~47 MB VRAM, +~94 MB static vs full-grid. Caveat:
  `--gdr=enabled` stalls on 10k MultiMesh chunk nodes (GDR follow-up); manual
  runner does not enable GDR. Artifacts: `results_100k_chunk_frustum_cull.json`,
  updated `bonevat_bench_100k_terrain.gd`, logs under
  `W:\Work\Godot\.tmp\bonevat-100k-profile\` (`chunk*_few_visible_nogdr.log`,
  `runtime_profile_spiral_chunk16.log`), screenshots
  `W:\temp\bonevat_100k_chunk8_few_visible_nogdr.png`,
  `W:\temp\bonevat_100k_chunk16_close.png`.
- **Animation-LOD pipeline status:** not built in the VAT 100K path. Stock GDR
  has animation LOD profiles for engine skeletons (`Balanced` `{0,30,15,8,4,2}`
  Hz) but they do not apply to these MultiMeshes and palette update is ~0.04 ms
  CPU; per-LOD animation-frequency halving, extended LOD levels (no decimation;
  LOD2 -> LODs 2-3 and 4) and SAT billboarding remain the next milestone after
  this culling quick win.
- F1 SAT debug tint fix (shared harness `main.gd` `_sat_rebuild_tier_changes`):
  with pure-atlas map `0,0,0,0` all tiers share one atlas entry, so camera-tier
  changes previously skipped fixed-slot rewrites and terrain shaders kept a
  stale packed tier (all shadows stayed blue on zoom). Slots are now refreshed
  whenever tier changes for non-BC4 maps; verified on a 5K overview->close zoom
  (`tier_counts [0,153,1142,3705]`, red/green/blue near-to-far bands in
  `W:\temp\bonevat_100k_tint_zoom_test2.png`). 100K HUD shows the F1 legend.


### 24.9 M9 first slice - engine-managed VAT batch renderer (2026-12-28, partial)

Started M9 after the 100K scene quick win; this is an engine-side slice, not the
scene chunk optimization. Implemented `scene/3d/bonevat_batch.h/.cpp` and
`Skeleton3D` integration (+ harness diagnostics): engine-owned RenderingServer
MultiMesh instances, cached 64-bucket palette ImageTextures computed from baked
VAT asset + skeleton rest/bind data, vertex-colour PBR batch shader, original
MeshInstance3D RS instances hidden while batched and restored on legacy/fallback
or unregister. Nodes/bones/props remain; `bonevat_is_batched()` /
`bonevat_get_batch_status()` diagnostics added; shared batch shader/palette
cache; buffers flushed once per frame via `frame_pre_draw`. Main cleanup calls
`BoneVatBatch::shutdown()`.

Validation/results (`tests/bonevat/engine_vat/results_m9_batch_slice.json`):
- 4 avatars: legacy 51 draws / 24,004 prims / 94.1 MB / 1,946 FPS vs engine VAT
  batched 51 draws / 24,004 prims / 93.1 MB / 1,962 FPS (33 groups/33 instances,
  visual matches legacy); `engine_vat_mix` batches 2 VAT skeletons (19 bindings)
  and keeps 2 legacy overrides per-node.
- 10K engine VAT: 17,542 draws (was 100,009), 4.19M primitives (was 22.0M),
  **312.1 MB engine VRAM** (was 4,056 MB), render GPU 18.55 ms (was 27.34 ms),
  but profiler frame 55.98 ms / 14.33 FPS (was 53.35 ms / 19.2 FPS),
  `counter_ok=true`, no errors. 33 batch groups / 82,500 batched instances.

Status: **M9 partial**, not complete. Batching currently supports only
single-surface opaque vertex-colour BaseMaterial3D skinned meshes; textured/
custom/transparent materials and rigid props remain on M8 per-node draws (most
of the 17,542 remaining draws are props/attachments). AnimationPlayer/M8 queue +
batch sync CPU (~56 ms) keeps FPS slightly below M8 despite huge VRAM/draw/GPU
wins. Remaining M9: batch props/attachments; reduce queue/sync/GDR overhead;
full visibility/LOD/culling/GDR integration and stress/lifetime tests; complete
hybrid escalation policy. Defaults/pin unchanged.


### 24.10 M10 first slice - SAT/temporal assets + shared timeline (2026-12-28, partial)

Owner moved on after reviewing the 100K 4K full-screen spiral (mesh and shadow
animations smooth). Started M10 engine SAT/temporal acceptance and shared
timeline API while keeping M9 partial gaps documented.

Implemented:
- `core/goddem/bonevat/bonevat_sat.h/.cpp` (added to `core/goddem/SCsub`):
  shared `TimelineState`/`TimelineSample` phase/sample math matching
  `twodog.bonevat.BoneVatAnimationState`/`BoneVatAnimationTimeline`; external
  SAT `packed_v1` SDF metadata+DDS/PNG loader with dimensions/bands/rects
  validation; `bvat_temporal_sdf_v1` metadata+PNG loader with grid/rows/frames/
  sample phases validation; cached images + metadata info dictionaries.
- `Engine` bindings/APIs: `bonevat_timeline_phase`,
  `bonevat_compute_timeline_sample`, `bonevat_validate_sat_asset`,
  `bonevat_validate_temporal_sat_asset`.
- `Skeleton3D`: `bonevat_set_sat_asset_path` /
  `bonevat_set_temporal_sat_asset_path` (validation against bound VAT
  asset/clip/duration/looping where present, failed status + no texture on
  rejection, shared atlas `ImageTexture`), status/info/texture getters,
  `bonevat_get_timeline_state`, `bonevat_get_timeline_phase`,
  `bonevat_sample_timeline`, `bonevat_query_shadow_timeline` (timeline state +
  SAT discrete frame + temporal sample index0/index1/alpha + clip_mismatch
  fallback signal).
- `AnimationMixer`/`AnimationPlayer`: shared timeline updated on VAT and
  legacy/fallback resolution, speed/playing/paused/clip/duration/capability
  from the normal animator clock; pause/stop/speed sync notifications to the
  bound skeleton; timeline tracking gated to assets/SAT bound so pure stock
  legacy hot path keeps near-zero extra work.
- `Main::cleanup` clears SAT/temporal caches; harness `--m10=1` validation
  covers engine math, asset accept/reject, bindings, phase/sample parity through
  pause/resume/2x speed/seek/clip switch/runtime resolver escalation; optional
  `--m10_negative=1` invalid-binding recovery test.

Results (`tests/bonevat/engine_vat/results_m10_sat_timeline.json`):
- `m10_validate` (4 avatars, models=1, SAT+shadows): validation ok,
  sat_bound=4/temporal_bound=4, **11,393 checks, 0 failures**, max phase error
  **0.000025**, all steps clean, `counter_ok=true`, exit 0.
- `m10_mix_move_terrain_sat` (`engine_vat_mix`, moving roots, terrain, sun
  orbit, SAT+shadows): 2 VAT + 2 legacy skeletons, 8,784 checks, 0 failures,
  max phase error 0.000025, exit 0.
- `m10_bind_negative`: wrong-format SAT/temporal bindings rejected (`failed:`
  status, no texture) then recovered to bound; 11,327 checks 0 failures;
  expected 2 `ERR_PRINT` lines (exit 1 intentional).

Status: **M10 partial**. Engine accepts/binds external SAT single96 and
temporal SDF assets and exposes the shared timeline + clip-mismatch fallback
state for consumer shadow fields; engine-managed SAT shadow mesh rendering,
temporal interpolation shader/renderer path, multi-clip temporal bindings and
stop/reset timeline clearing remain. M9 first slice is still partial (props/
attachments not batched, CPU queue/sync overhead); M11 SurvivorDemo integration
and release pin remain open. Defaults and pinned `2026-12-27.1` unchanged.


### 24.11 M11 handover readiness (2026-12-28)

Prepared for handoff to the next agent to start **M11 - SurvivorDemo adoption,
parity validation and release pin**. No SurvivorDemo source, no production
default and no pinned release were changed in this readiness pass.

Readiness artifacts:
- `Plans/M11_HANDOVER.md` - complete M11 handover: branch/commit/binary state,
  build/Tracy notes, engine API cheat sheet, M11 deliverable checklist,
  read-only SurvivorDemo entry points (`AnimationBackend.cs`,
  `SurvivorDemoView.cs/Menu.cs`, `SurvivorSettings.cs`, host `Main.cs`,
  `WorkerAvatarView.cs`, `AnimalActorView.cs`, `LivingShadowField.cs`,
  `AnimationCatalog.cs`, `RigRagdoll.cs`, `RigMeshVariants.cs`,
  `AvatarModelLoader.cs`), external baking/action-clip caveats, validation
  commands, recommended order and owner decisions.
- `docs/bonevat_engine_integration.md` updated with accurate M9/M10 partial
  status, M10 APIs and M11 pointer; `tests/bonevat/engine_vat/README.md`
  updated with accurate limitations/reproduce commands.
- Raw M10 validation logs copied durably to
  `tests/bonevat/engine_vat/raw/m10_*.log.txt`; `results_m10_sat_timeline.json`
  references durable copies.
- Current tested engine binary: `goddem/bin/godot.windows.editor.x86_64.mono.exe`
  / `.console.exe` (M10 code, built 2026-12-28 08:15); Tracy binary is older
  and must be rebuilt before profiling.

M11 start sequence:
1. Re-read `Plans/M11_HANDOVER.md`, `Plans/handover.md`, SurvivorDemo
   `AGENTS.md`/`handover.md`; check dirty SurvivorDemo/2dogMT trees and do not
   disturb unrelated changes.
2. Bake/validate VAT assets for SurvivorDemo models (action clips merged at
   runtime from `Assets/Animations` need merged/mirrored baking or documented
   legacy fallback).
3. Add opt-in VAT selection to SurvivorDemo's existing animation switch
   (`AnimationBackend`/`AnimatorMethod`/menu/host) with default/index 4
   unchanged; bind per skeleton and use resolver `"vat"`, keeping global
   default legacy.
4. Integrate worker/animal views with AnimationPlayer active, procedural
   aim/kneel/bow/ragdoll escalation to legacy and back, attachments/props,
   moving units/terrain, and LivingShadowField consumption of M10 shared
   timeline/fallback state.
5. Run C# suite + GPU validation/parity/perf, update plan/code_review/handover/
   benchmarks; build/tag/pin only on explicit owner request and keep existing
   pinned `2026-12-27.1` untouched.

Status: **Ready for M11 handoff** (M9/M10 remain partial; M11 not started).


### 24.12 Release pin 2026-12-28 - BoneVAT engine release for M11 (2026-12-28)

Owner requested pinning the release after M11 handover readiness; an engine-side
attachment prop bug found during pin review was fixed before the pin was
finalized (see `Plans/M11_HANDOVER.md` "Attachment prop correctness fix" and
`tests/bonevat/engine_vat/raw/fix_vat_props_gdr_disabled.log.txt`).

- label: `2026-12-28`
- tag: `goddem-vat-2026-12-28`
- commit: `e05b4b462599a2` (`docs(bonevat): document VAT attachment prop
  fallback fix and prop check`; includes fix `dba4d820c35e3a`)
- version: `4.8.stable.mono.2dog.b54.e05b4b462`
- pin dir: `W:\Work\Godot\pinned\goddem-gdr\2026-12-28\`
- `pinned\goddem-gdr\current` junction repointed to `2026-12-28`
  (old `2026-12-27.1` preserved unchanged).
- native payload: `godot.windows.editor.x86_64.mono.exe`,
  `.console.exe`, and `GodotSharp\`; hashes in `PIN.txt` there.
- docs copied in pin: `PIN.txt`, `BoneVATEngineIntegration.md`,
  `SatShadowBakingInstructions.md`, `M11_HANDOVER.md`.
- build: `build_number.txt` set to 53 for build -> SConstruct stamped b54;
  version-stamped objects force-rebuilt; restored to 49 afterward. Built from
  clean tree at `e05b4b462599a2` (ancestor includes SATShadows
  `2026-12-27.1`).
- attachment prop fix: VAT BoneAttachment props now stay on exact CPU
  attachment-chain updates when the GDR GPU attachment transform pass is
  unavailable (e.g. `--gdr=disabled`/not ready) and return to GPU ownership
  when active; prevents props such as the elf-hunter bow from freezing at
  rest while hands animate. Harness `--prop_check=1` added; GDR-disabled
  4-model run reported `moved_origin=0.91662 moved_basis=1.04942
  gpu_owned=false cpu_bones=8` and `ENGINE_PROP_CHECK ok=1`.
- binary validation: `--version` prints `4.8.stable.mono.2dog.b54.e05b4b462`.
  Pinned binary is revalidated with M10 timeline + prop check; prior
  pre-fix-code-build M10 results remain in `results_m10_sat_timeline.json`.
- pinned release carries M8 runtime + M9/M10 first slices + attachment prop
  fix; M9/M10 remain partial, default backend remains legacy, no SurvivorDemo
  code changed and M11 remains not started. No push performed; branch
  `BoneVATAnimations` records the pin in a follow-up docs commit.

---

# 25. Goddem -- Unified Skeletal Animation and Dynamic Pose System

**Status:** PROPOSED ADDITIONAL REQUIREMENTS SPECIFICATION (added 2026-12-28 for
owner/second-opinion review; not yet implemented; not a performance-fix
acceptance change by itself).
**Scope:** Extension to the Bone VAT animation system.
**Applies to:** Goddem 4.8 fork.
**Primary objective:** Support dynamically switching individual characters
between baked animation, procedural animation, IK, and physics-driven skeletal
animation.

## 25.1 Additional requirements specification (verbatim proposal)

### 1. Core Architectural Principle

Goddem must separate the source of an animation pose from the skeletal
representation used to deform and render a character.

A character must retain a consistent skeletal representation regardless
of whether its current pose originates from:

- Baked Animations (Bone VAT).
- Traditional animation evaluation.
- Blended animations.
- Inverse Kinematics (IK).
- Procedural bone manipulation.
- Physics simulation.
- Ragdoll simulation.
- Combinations of the above.

All pose sources must ultimately produce compatible skeletal transforms
that can be consumed by the common skeletal deformation and rendering
pipeline.

Bone VAT is not a replacement for the skeleton or skeletal animation
capabilities. It is an alternative, highly efficient source of base poses.

The system must preserve the ability to use the full skeletal feature set
without requiring every character to pay the computational cost of those
features continuously.

### 2. Unified Pose Representation

Introduce a common internal skeletal pose representation.

A pose must be capable of representing, at minimum:

- Local bone translation.
- Local bone rotation.
- Local bone scale, including non-uniform scale where supported.
- Global bone transforms derived through forward kinematics.
- Final skinning transforms incorporating inverse bind transforms.

Pose sources must be able to produce or modify this representation.

The representation must not depend on whether the source is CPU animation,
Bone VAT, IK, procedural animation, or physics.

The runtime must be able to transfer between pose sources without changing
the character's skeleton, mesh, skinning weights, or gameplay identity.

### 3. Multiple Pose Sources

The animation architecture must support the following pose sources.

#### 3.1 Baked Animation

The default high-performance animation source for large crowds.

- Reads baked Bone VAT animation data.
- Reconstructs skeletal transforms using GPU processing.
- Supports arbitrary animation time and playback speed.
- Supports looping and non-looping animations.
- Supports animation blending.
- Supports skeleton reference-pose differences where compatible.
- Supports shared pose reconstruction between instances.
- Must not require continuous CPU evaluation of every character.

#### 3.2 Traditional Animation

Supports conventional animation evaluation for characters requiring
dynamic animation capabilities.

- Can evaluate existing animation resources.
- Produces the common skeletal pose representation.
- Can be used independently or combined with baked animation.
- Must preserve compatibility with existing Godot animation workflows
  where practical.

#### 3.3 Inverse Kinematics

IK must be able to modify a baked or dynamically evaluated base pose.

Examples include:

- Foot placement on uneven terrain.
- Hand placement on objects.
- Looking at targets.
- Reaching for weapons or equipment.
- Interaction with environmental geometry.

IK must operate on selected characters and selected bones rather than
requiring every character in a crowd to run IK continuously.

#### 3.4 Procedural Animation

Procedural modifiers must be able to modify selected bones or groups
of bones.

Examples include:

- Head tracking.
- Upper-body aiming.
- Secondary motion.
- Spine adjustments.
- Weapon handling.
- Muscle and tendon-like effects.
- Character reactions.

Procedural modifiers must be composable with the base pose.

#### 3.5 Physics and Ragdoll

Physics-driven animation must be supported as another pose source.

A character must be promotable from baked animation into physics-driven
animation without losing its current pose.

The system must support:

- Partial ragdolls.
- Full ragdolls.
- Physics-driven bone transforms.
- Blending between animation and physics.
- Returning from physics to animation.
- Secondary physical effects.

Physics must not require every crowd character to maintain a continuously
simulated skeletal physics representation.

### 4. Pose Source Composition

The system must support a pipeline in which a base pose is generated
and subsequently modified by optional pose modifiers.

Example:

```
Bone VAT base pose
      |
      v
Animation blending
      |
      v
Procedural modifications
      |
      v
IK
      |
      v
Physics modifications
      |
      v
Final skeletal pose
      |
      v
Skinning and rendering
```

This is an illustrative composition. The implementation must allow
modifiers to be enabled, disabled, ordered, and selectively applied.

Not every character needs every stage.

The system must avoid running unnecessary modifiers.

For example, a distant walking character should not execute IK,
procedural animation, or physics simply because those systems exist.

### 5. Shared Base Poses and Per-Instance Modifications

A central optimisation requirement is the ability to share reconstructed
base poses between characters.

Characters with compatible:

- Skeleton reference poses.
- Animation assets.
- Animation playback times.
- Playback speeds.
- Blend states.
- Retargeting parameters.

may share reconstructed bone palettes.

However, a shared palette must never be modified in place by an
individual character's IK, procedural animation, or physics.

When a character requires individual modifications, the system must
provide a private pose or palette, or an equivalent per-instance
overlay mechanism.

The initial implementation should favour a private pose/palette for
promoted characters because it is straightforward and safe.

Future implementations may investigate more efficient GPU overlays.

Characters that share the same base pose must continue sharing that
base pose even when other characters using it are promoted.

### 6. Dynamic Character Promotion and Demotion

Characters must be able to move between animation complexity levels
at runtime.

Promotion means enabling more sophisticated animation capabilities
for an individual character.

Demotion means returning to a cheaper animation representation.

The transition must preserve the character's current pose.

The character must not:

- Snap to its reference pose.
- Restart its animation.
- Jump to an unrelated keyframe.
- Lose its animation phase.
- Discontinue root motion.
- Visibly pop between different pose representations.

#### 6.1 Suggested Animation Complexity Levels

Level 0 -- Shared Baked Animation
- Bone VAT base animation.
- Shared GPU pose reconstruction.
- GPU skinning.
- No individual CPU skeletal evaluation.
- No individual IK or physics.

Level 1 -- Baked Animation with Modifiers
- Bone VAT base pose.
- Selected procedural modifications.
- Optional head tracking or other inexpensive effects.
- Optional selected-bone IK.
- Individual pose overlay or palette.

Level 2 -- Dynamic Skeletal Animation
- Individually evaluated skeletal animation.
- Full access to procedural animation.
- IK and gameplay bone queries.
- Optional animation blending and retargeting.

Level 3 -- Physics-Driven Animation
- Partial or full ragdoll.
- Physics-driven skeletal transforms.
- Animation-to-physics blending.
- Physics-to-animation recovery.

These levels are conceptual. The implementation must allow independent
capability flags rather than assuming every character follows a rigid
four-level progression.

#### 6.2 Promotion

When promoting a character:

1. Read its authoritative animation state.
2. Determine its current simulation time and animation phase.
3. Reconstruct its current base pose on the CPU if required.
4. Initialise the new animation or physics representation from that pose.
5. Enable the requested modifiers.
6. Preserve world transform, root motion and gameplay state.

The initial promoted pose must correspond to the character's current
animation state, not the beginning of the animation.

#### 6.3 Demotion

When demoting a character:

1. Determine the current resulting pose.
2. Identify whether that pose can be represented by the baked base
   animation and its remaining supported parameters.
3. Preserve the current animation phase where possible.
4. If the pose contains modifications that cannot be represented by
   the base animation, blend those modifications out or transition
   to a compatible baked animation.
5. Return the character to shared pose reconstruction when compatible.

The transition must be visually continuous.

### 7. CPU and GPU Responsibilities

The CPU remains authoritative for gameplay and simulation state.

The GPU is responsible for reconstructing and rendering visual poses.

The GPU must not become the sole source of truth for character simulation.

#### 7.1 CPU Responsibilities

- Character world transforms.
- Animation identities and timing.
- Playback speed and blend parameters.
- Gameplay state.
- Collision and interaction.
- Physics simulation.
- Character promotion and demotion.
- On-demand skeletal pose reconstruction.
- Gameplay bone queries.

#### 7.2 GPU Responsibilities

- Bone VAT sample retrieval.
- Bone transform interpolation.
- Bone palette reconstruction.
- GPU skinning.
- GPU attachment transforms where appropriate.
- Rendering.

#### 7.3 No Routine GPU-to-CPU Pose Readback

The system must not require GPU bone palette readback for ordinary
gameplay operations.

The CPU must be able to reconstruct a base pose independently from
the baked animation assets and authoritative animation state.

For time-addressable baked animation, the CPU must be able to evaluate
a pose at an arbitrary simulation time without replaying every preceding
animation frame.

When gameplay needs only selected bones, the CPU should be able to
reconstruct only the required bone hierarchy where practical.

CPU and GPU floating-point results do not need to be bitwise identical.
The CPU is authoritative for gameplay; the GPU result is a visual
representation.

### 8. Deterministic and Stateful Animation

The base baked animation system must be time-addressable.

Given the same:

- Animation asset.
- Skeleton reference pose.
- Simulation time.
- Playback speed.
- Blend parameters.
- Retargeting parameters.

the CPU and GPU must independently reconstruct equivalent poses
within defined numerical tolerances.

The base animation should not depend on previous rendered frames.

Stateful modifiers require separate state management.

Examples include:

- Spring simulations.
- Physics.
- Stateful procedural motion.
- Collision-dependent IK.
- Muscle simulations.

For stateful modifiers, the system may use:

- Continuously maintained simulation state.
- Periodic checkpoints.
- Deterministic replay.
- Stored simulation history.

The implementation must not assume that every procedural or physical
effect can be reconstructed from animation time alone.

### 9. CPU Pose Queries

Introduce an on-demand CPU pose-query mechanism.

The system must support requests for:

- Individual bone world positions.
- Individual bone transforms.
- Selected bone groups.
- Complete CPU skeletal poses when necessary.

A query should use the character's authoritative animation state and
reconstruct the required transforms without GPU readback.

Queries should support background execution where safe.

The system should cache reconstructed poses within a simulation tick so multiple
gameplay systems do not repeatedly evaluate the same pose.

If multiple bone queries require overlapping hierarchies, the system
should reuse intermediate transforms.

### 10. Root Motion

Root motion must be handled independently from shared bone palettes
where practical.

The system must preserve:

- Animation root motion.
- Character world transform.
- Movement and navigation state.
- Promotion and demotion continuity.

Root motion must not be accidentally applied multiple times when
switching between animation backends.

### 11. Bone Attachments and Equipment

The architecture must support equipment and props attached to bones.

Examples:

- Weapons.
- Shields.
- Helmets.
- Hair.
- Backpacks.
- Quivers.
- Tools.

Attachments must follow the final relevant bone transform, including
applicable animation and procedural modifications.

The rendering architecture should support separate geometry batches
for equipment rather than requiring every equipment combination to
become a unique character mesh.

GPU attachment-transform generation should be supported where
appropriate.

Gameplay-critical attachment queries must remain available through
the CPU pose-query system.

### 12. Performance and Allocation Requirements

The system must avoid allocating a separate full skeletal animation
pipeline for every crowd character.

Requirements:

- Shared base animation assets.
- Shared base pose reconstruction.
- Batched GPU processing.
- Reusable GPU buffers.
- Reusable CPU pose storage.
- No per-character GPU dispatches.
- No unnecessary CPU/GPU synchronisation.
- No routine GPU-to-CPU readback.
- Minimal allocation during promotion and demotion.
- Efficient handling of characters returning to shared animation.

The cost of promoting a character must be proportional to the
additional capabilities requested, not the total crowd size.

### 13. Testing Requirements

The implementation must include tests for:

1. Bone VAT to IK promotion.
2. Bone VAT to procedural animation promotion.
3. Bone VAT to partial ragdoll promotion.
4. Bone VAT to full ragdoll promotion.
5. Ragdoll to baked animation recovery.
6. Dynamic animation to Bone VAT demotion.
7. Promotion during an animation blend.
8. Promotion during root motion.
9. Different skeleton reference poses.
10. Multiple characters sharing a base pose while one is modified.
11. CPU pose queries at arbitrary simulation times.
12. CPU/GPU reconstruction equivalence.
13. Equipment following animated and modified bones.
14. Repeated promotion and demotion without visual popping.
15. No GPU readback required for normal CPU gameplay queries.

### 14. Benchmark Requirements

Benchmark at:

- 100 characters.
- 500 characters.
- 1,000 characters.
- 2,500 characters.
- 5,000 characters.
- 10,000 characters.

Measure different proportions of promoted characters:

- 0% promoted.
- 1% promoted.
- 5% promoted.
- 10% promoted.
- 25% promoted.
- 100% promoted.

Record:

- CPU animation time.
- CPU pose-query time.
- CPU IK time.
- CPU physics time.
- GPU pose reconstruction time.
- GPU skinning time.
- GPU attachment processing time.
- Draw calls.
- GPU memory.
- CPU memory.
- Promotion and demotion cost.
- Frame-time percentiles.

The objective is to demonstrate that the majority of characters can
remain on shared baked animation while a small number use expensive
dynamic animation capabilities.

### 15. Implementation Stages

Stage 1:
- Establish common pose representation.
- Confirm CPU arbitrary-time pose reconstruction.
- Confirm GPU Bone VAT reconstruction.
- Preserve shared palette architecture.

Stage 2:
- Add private poses/palettes for promoted characters.
- Add Bone VAT to dynamic-pose promotion.
- Add continuous pose handover.

Stage 3:
- Add procedural modifiers and selected-bone IK.
- Add CPU pose queries.
- Add GPU attachment transforms.

Stage 4:
- Add physics and ragdoll integration.
- Add physics-to-animation recovery.
- Add dynamic demotion.

Stage 5:
- Optimise modifier overlays and shared processing.
- Benchmark crowd promotion ratios.
- Investigate GPU-driven modifier processing.

### 16. Acceptance Criteria

The architecture is accepted when:

- Bone VAT remains the efficient default for large crowds.
- Individual characters can dynamically acquire IK, procedural
  animation and physics capabilities.
- Characters can transition between baked and dynamic animation
  without losing their current pose.
- Shared base palettes remain safe from individual modifications.
- CPU gameplay can reconstruct required bone positions without
  GPU readback.
- Equipment and attachments follow the final skeletal pose.
- The system does not require every character to run expensive
  animation features.
- Existing skeleton and skinning functionality remains available.

The fundamental design rule is:

**Animation source and skeletal capability must be independent.**

A character may use baked animation for its base pose while retaining
the ability to become fully procedural, interactive or physics-driven
at any point during gameplay.

## 25.2 Review notes and relationship to the performance regression

The additional requirements are technically feasible on the Goddem 4.8 fork
with staged work, but **as written they do not by themselves address the
10K/100K performance regression** documented in
`W:\Work\Godot\VATReggressionIssues.MD` and §22-24 of this plan:

- The specification is a pose-source/capability architecture (baked VAT,
  traditional animation, procedural modifiers, IK, physics/ragdoll,
  promotion/demotion, CPU pose queries, equipment following final pose). Its
  acceptance criteria are qualitative and contain no frame-rate, frame-time,
  draw-call, primitive, VRAM, or CPU-budget thresholds.
- §14 requires benchmarking counts and promoted ratios but does not fix the
  workload (flat unshaded vs full-detail PBR/props, varied terrain, shadows,
  SAT shadows, moving roots, region chunking) and does not require matching
  the historical prototype's 10K ~90 FPS or 100K ~6 FPS results.
- It does not require restoring the shared-palette all-MultiMesh crowd
  renderer: no per-avatar `AnimationPlayer`/`Skeleton3D` hot path at Level 0,
  batching of all skinned parts and props/equipment, engine-side
  culling/LOD/spatial batching without app-side region chunks, or GDR
  MultiMesh LOD/culling integration. The existing Option A M8/M9 stock-scene
  path could satisfy the letter of "shared base animation" / "batched GPU
  processing" / "no per-character GPU dispatch" while still running at the
  current 10K terrain/SAT VAT performance (6.39 FPS vs 39.24 FPS non-VAT GDR
  in the working-tree comparison).
- Naive promotion rendering can worsen performance: promoted characters
  using the stock per-node skinned-mesh path at 1-25% of 10K/100K would add
  draw/submission cost, and private CPU poses/physics/IK must scale only with
  promoted count and preserve instanced rendering for promoted characters.
- Existing M8/M9 building blocks are reusable (external VAT asset/loader,
  CPU reference sampler in `2dogMT/twodog.bonevat`, shared palette concept,
  M9 batch palette, M10 timeline, skeleton local/global SoA), but missing
  engine work includes an on-demand C++ CPU pose reconstructor for VAT,
  private pose/palette allocation and safe sharing, deterministic CPU/GPU
  equivalence, promotion/demotion handover across blends/root motion/physics,
  GPU attachment transforms for equipment, and engine-managed crowd rendering.

**Recommended companion requirements before accepting this specification as a
performance/architecture fix:**

1. **Stage 0 / parallel Level 0 crowd renderer and performance contract:**
   - engine-managed shared-base VAT crowd rendering with no per-avatar
     `AnimationPlayer`/`Skeleton3D` hot path for purely visual crowd
     characters (lightweight gameplay facade or on-demand skeleton promotion),
   - shared palette reconstruction per compatible `(skeleton reference pose,
     asset, clip, phase/quantisation)` instead of per-skeleton redundant GDR
     VAT evaluation where palette sharing applies,
   - full-detail PBR skinned MultiMesh/batches for body parts and
     props/equipment,
   - engine-side spatial culling/LOD and GDR integration; works without
     app-side region chunking; supports moving roots, varied terrain and SAT
     shadows,
   - promoted characters keep an instanced/batched/private-palette rendering
     path; no per-node draw explosion.
2. **Quantitative acceptance gates** added to §16: same-build/same-workload
   comparisons for 10K/100K full-detail avatars with varied terrain, SAT
   shadows and no region chunking; Level 0 (0% promoted) must match or beat the
   non-VAT GDR baseline and approach the prototype-class targets; 1/5/10/25/100%
   promotion scaling must be measured and bounded; define draw/VRAM/CPU/GPU
   budgets and frame-time percentiles.
3. **Explicit Level 0 CPU/GPU budget:** no per-character CPU skeletal evaluation,
   no per-character GPU dispatch, no per-frame per-skeleton batch sync/flush for
   static phases, shared base palettes read-only, promotion/demotion O(1) in
   crowd size.
4. **Tests/benchmarks** covering 10K flat and 10K full-detail terrain/SAT with
   no chunking, 100K full-detail and prototype comparison, promotion percentages,
   GDR MultiMesh LOD/culling and shadow readiness, plus the 15 functional tests
   in §13.

**Status:** Requirements recorded for second-opinion review. No implementation
or acceptance decision made; existing Option A M8/M9/M10 behavior, defaults,
pins and pinned releases are unchanged by adding this proposal.

---

# 26. Performance Recovery and Crowd Renderer Architecture (feedback-integrated plan)

**Status:** PROPOSED PLAN ADDITION (2026-12-28). Integrates the external
feedback on Bone VAT performance recovery with the review in section 25.2 and
`W:\Work\Godot\VATReggressionIssues.MD`. No implementation/default/pin changes
in this documentation pass.

## 26.1 Critique of the feedback

The feedback is largely aligned with the investigation and should be adopted as
the primary recovery plan. Its strongest useful additions are:

- baseline-first discipline with pinned/current/working-tree separation and no
  speculative scheduler/cache/renderer changes before the existing path is
  understood;
- explicit mutually exclusive animation ownership modes (`Legacy`,
  `CrowdBaked`, `Dynamic`, `Transition`) and prohibition of redundant
  conventional/GDR animation work for fully batched entities;
- centralised per-entity lightweight animation state and a common simulation
  clock instead of one independently processed AnimationPlayer/Skeleton3D per
  crowd entity;
- explicit shared immutable palettes and unique/private output palettes for
  promoted/modified characters;
- completing the engine MultiMesh renderer for full PBR/textured materials,
  attachments/equipment, moving transforms, spatial partition/culling/LOD and
  legacy fallback;
- avoiding excessive tiny MultiMesh node counts given known GDR stalls around
  ~10k MultiMesh nodes;
- stable reusable instanced slots instead of swap-remove compaction, while
  measuring real inactive-instance cost;
- 10K/25K/50K/100K benchmark matrix, flat and full-detail quality profiles,
  overview/close/flyover/spiral/chunk-crossing camera tests, and the full
  metric list including queues, actual compute dispatches, unique palette
  count, batch sync and upload volume;
- architectural acceptance criteria and small-commit/one-subsystem-at-a-time
  development discipline; never treating lower draws/VRAM as proof of FPS.

The following points require clarification or correction before acceptance:

1. **90 FPS is a flat-reference target, not a universal full-detail target.**
   The 92/90 FPS prototype was flat unshaded with hidden props, no terrain,
   static camera. The 100K full-detail PBR/props/terrain baseline is ~5.98 FPS
   overview / 1.69 FPS close-up before chunking, and flat 100K overview is
   ~18.25 FPS. Acceptance must set per-workload targets and compare equivalent
   visual quality; do not imply full PBR/terrain/SAT 10K or 100K must hit 90
   FPS without defining equivalent scope/LOD.
2. **"No per-entity AnimationPlayer/Skeleton3D" must be reconciled with keeping
   bones on entities for gameplay/physics/IK/ragdoll.** The requirement should
   forbid per-entity *per-frame conventional animation processing/queueing* for
   fully batched crowd entities, not remove bones/identity. Use lightweight
   per-entity state and lazy/materialised `Skeleton3D` (or equivalent skeleton
   binding) on promotion or gameplay query; avoid per-frame idle
   AnimationPlayer/Skeleton3D process for CrowdBaked entities while preserving
   entity identity, physics/IK handoff and scene compatibility.
3. **Shared palette key must be complete and canonical.** Include skeleton
   reference profile/compatible retargeting identity, animation asset/clip,
   quantised time/phase bucket (or exact-time mode), playback state needed for
   pose, blend state/weights, and shared procedural modifier state. Playback
   speed affects advancement; include it in the timeline/state key where it
   changes sampled pose discretisation, but do not make palettes unique by
   irrelevant fields. Use deterministic numeric keys/hashes, not per-frame
   string-key dictionaries; keep exact-time and quantised modes explicit
   (64-bucket is a quality choice, not free).
4. **"No redundant GDR work" needs a consumer audit.** A CrowdBaked entity can
   skip GDR skeleton-atlas/animation only when every consumer is satisfied:
   batched skinned body/props/equipment, SAT timeline (shared state, not
   skeleton atlas), attachments/equipment batched, and no per-frame gameplay
   skeleton query needing atlas data. Any remaining consumer must either use
   CPU on-demand pose reconstruction, be batched, or force explicit promotion/
   fallback; prevent double root-motion/transform application when ownership
   changes.
5. **Full PBR/textured material batching needs a concrete material strategy.**
   The prototype PBR path is vertex-colour only. MultiMesh cannot vary textures
   arbitrarily per instance without material batches/texture atlases/extra
   instance data. Batch keys must include material/shader/texture binding
   groups; benchmark resulting material-group batching and equipment variants.
   Do not create a unique character mesh per equipment combination.
6. **Spatial partitioning must integrate with GDR.** Current GDR GPU LOD marks
   MultiMesh elements unsafe when LODs exist, and the prototype chunked 100K
   scene ran with GDR disabled because ~10k MultiMesh nodes stalled GDR. The
   plan must benchmark batch/chunk counts (not blindly replicate 10,496 nodes)
   and either make GDR handle spatial MultiMesh batches/LOD or define bounded
   engine spatial buckets/culling that work without app-side region chunking.
7. **Stable slots need real inactive-cost validation.** Standard MultiMesh
   visibility/compaction semantics differ from per-instance hiding; define a
   stable slot pool and entity↔slot maps, avoid per-frame swap-remove and full
   buffer rebuilds, and measure GPU/CPU cost of inactive slots or zero-scale/
   hidden transforms versus compaction on the selected renderer.
8. **Baseline hygiene must include our uncommitted working-tree patch.** Current
   working tree has uncommitted scheduler/batch/cull changes separate from
   pinned release `2026-12-28` (`e05b4b462599a2` / b54) and HEAD
   `90dca0216736c1`. Baseline arms must keep pinned release, clean HEAD and
   experimental working tree distinct; freeze/revert experimental changes for
   the control arms so the existing-path investigation is not confounded.
   Record engine commit/version, Debug/Release, resolution, GPU lock and
   hardware. Treat `gpu_anim_ready_shadow_false` as an input diagnostic only;
   instrument actual `is_gpu_animation_ready`, `ready_scene`/
   `gdr_gpu_culling_scene_active` and scheduler gates directly.
9. **Feedback's promotion section is a subset of section 25.** Keep the full
   section 25 requirements for unified pose representation, CPU arbitrary-time
   reconstruction, no routine GPU readback, deterministic/stateful modifiers,
   CPU pose queries/caching, root motion, equipment/attachments, promotion/
   demotion continuity, 15 functional tests and stateful physics handoff.
10. **Do not promise 25/50/100K performance before baseline.** Add those counts
    to the benchmark matrix as required scale targets, but compare against
    equivalent prototype/legacy baselines and report explicit per-profile
    targets decided after the baseline runs.
11. **"Animation ownership" and existing backend/resolver APIs must be mapped
    explicitly.** Define how new modes relate to
    `Engine.set_animation_backend("legacy"/"vat")` and
    `Skeleton3D.bonevat_set_resolver_mode("vat"/"legacy")` without breaking
    current defaults/legacy fallback; add an authoritative per-entity ownership
    state enum/transition rules and failure rollback (one writer per entity at
    any time).

## 26.2 Integrated requirements

### A. Explicit animation ownership

Per entity, exactly one owner of pose/render output at a time:

- **Legacy:** existing `AnimationPlayer`/`Skeleton3D`/GDR path, full Godot
  semantics and legacy fallback.
- **CrowdBaked:** engine crowd renderer owns base palette, skinned body,
  attachments/equipment and timeline advancement; no conventional
  per-entity AnimationPlayer/Skeleton3D processing or GDR skeleton-atlas work
  unless a named consumer requires it.
- **Dynamic:** individually evaluated skeleton/pose with procedural/IK/physics
  or conventional animation; private pose/output palette as needed.
- **Transition:** temporary single-owner migration with a captured
  authoritative snapshot and explicit source/target mode; no dual writers.

Requirements:
- ownership flags independent of conceptual Levels 0-3; no rigid four-level
  assumption;
- no entity runs two animation sources/render representations simultaneously;
- ownership transition preserves clip/time/phase/root motion/world transform/
  gameplay state and has rollback if promotion fails;
- disabled/unsupported cases fall back to Legacy cleanly;
- no production default/legacy fallback removal without explicit owner
  approval.

### B. Centralised crowd animation (CrowdBaked)

- Lightweight per-entity animation state: entity identity, animation ID/clip,
  skeleton compatibility/retarget profile, start time, playback speed, phase
  offset, blend state, flags/state; authoritative gameplay root/world state
  remains in simulation entities.
- One common simulation clock/timebase shared with SAT/temporal shadows;
  pause/seek/speed/root motion are explicit authoritative state; rendering
  cannot be sole truth.
- Unique-pose palette cache keyed by canonical numeric tuple:
  `(skeleton reference profile/retarget parameters, VAT asset/clip,
  quantised phase bucket or exact time, blend state/weights, shared modifier
  state, required timing parameters)`. Reconstruct each unique pose once per
  frame/update; never one palette per character when states match.
- Base palettes are immutable/read-only. Promoted/modified characters receive
  private output palettes or per-instance overlays; shared base palette remains
  untouched for other users; private palette lifetime and demotion release are
  tracked with minimal allocation.
- CPU on-demand pose reconstruction from baked assets and authoritative state:
  arbitrary simulation time without replaying history, partial bone hierarchy
  where practical, per-tick query caching, no routine GPU→CPU readback,
  defined CPU/GPU tolerances (section 25.2).
- If full output is consolidated into the crowd renderer, skip conventional
  animation/GDR skeleton-atlas queueing for CrowdBaked entities; audit
  attachments, equipment, SAT/timeline, shadow and gameplay-query consumers
  first.

### C. Complete MultiMesh crowd renderer

Extend prototype architecture into the engine (not merely finish the narrow M9
subset):

- Batch compatible skinned body meshes **and** rigid attachments/equipment by
  geometry + material/shader/texture binding + skeleton compatibility/profile
  + animation/clip/phase-group constraints as applicable; full PBR and
  textured material support, vertex-colour support, alpha/transparent groups
  where supported.
- Attachment transforms derived from entity transform, shared/private bone
  palette and attachment-local transform; equipment variants share batches by
  compatible geometry/material; gameplay-critical attachment transforms remain
  available through CPU pose query.
- Multiple skeleton reference profiles/clips/independent phases; moving entity
  transforms/root motion; varied terrain placement; SAT shadows; visibility
  ranges/LOD and legacy fallback.
- Engine-side spatial partitioning/culling (no requirement for app-side region
  chunks); bounded MultiMesh node/batch counts; benchmark chunk sizes/active
  batch counts and avoid GDR ~10k-MultiMesh-node stalls; integrate with GDR
  GPU LOD/culling or document/enable a bounded alternative.
- Stable reusable instance slots and entity↔slot mappings; no per-frame
  swap-remove compaction; validate inactive-instance hiding cost vs
  `visible_instances`/compaction/renderer path; minimize full buffer uploads
  (phase/custom/transform incremental or shader-side where possible).
- Allocation independent of simulation identity; promotion/demotion does not
  rebuild unrelated batches; demoted entities return to shared slots/palettes
  efficiently.

### D. Dynamic promotion retained from section 25

- Promotion from CrowdBaked to procedural/IK/physics/ragdoll preserves current
  pose/time/phase/root motion/world transform/gameplay state; CPU reconstructs
  base pose if needed; private output palette initialized from promoted state;
  modifiers enabled incrementally.
- Demotion returns to shared CrowdBaked lane when pose is compatible or blends
  out non-representable modifications smoothly; no snapping/restart/phase loss;
  minimal allocation.
- Physics/ragdoll can be partial/full and recover back to animation; only
  promoted entities pay physics/IK/procedural cost; bones/attachments/equipment
  follow final modified pose.
- Root motion is applied once by the entity/authoritative state, independent of
  palette ownership; transitions never double-apply or drop root motion.

### E. Baseline, instrumentation and benchmark matrix

Before further scheduler/cache/renderer changes:

1. Freeze/isolate uncommitted working-tree experiments.
2. Build/record separate arms:
   - pinned release `2026-12-28` (`e05b4b462599a2` / b54),
   - clean branch HEAD `90dca0216736c1`,
   - experimental working-tree patches separately,
   - original standalone prototype reference (`bonevat_bench_10k`,
     `bonevat_bench_100k_terrain`),
   - conventional non-VAT GDR/latest `main.tscn` baseline.
   Record commit/version/hash/build config/resolution/vsync/GPU lock; use same
   binary for A/B where comparing engine paths.
3. Instrument at minimum:
   - VAT queue calls per frame, actual palette compute dispatches, palette
     cache hits/misses/unique pose counts;
   - animation scheduler check/evaluate/skip/forced and fallback reasons;
   - actual `is_gpu_animation_ready`, `ready_scene`, `gdr_gpu_culling_scene_active`
     (not shadow counter inference);
   - skeleton dirty updates/deferred updates and attachment CPU masks;
   - GDR animation evaluations/dispatches/skinning dispatches;
   - batch sync time, MultiMesh buffer upload bytes/counts, visible/culled
     instance counts;
   - per-entity/per-batch draw calls, CPU/GPU frame breakdown, wall frame time
     percentiles (median/P95/P99), engine/static/system RAM and VRAM.
4. Benchmark required counts: **10K, 25K, 50K, 100K**.
   Quality profiles:
   - flat/unshaded reference (prototype-equivalent hidden props/flat ground);
   - full PBR, attachments, varied terrain, SAT shadows (full-detail).
   Camera/workload cases: overview, close-up, flyover, spiral, moving entities
   crossing spatial boundaries/chunks, no app-side region chunking unless
   explicitly testing engine spatial policy.
   Promotion ratios: 0%, 1%, 5%, 10%, 25%, 100% promoted; include CPU/GPU
   timing per subsystem and promotion/demotion cost/frame percentiles.
5. Capture Tracy/RuntimeProfiler traces and durable logs/results under
   `tests/bonevat/`; keep prototype references intact and never modify/remove
   them.

### F. Acceptance criteria (extended from section 25 §16 and feedback §8)

Required architectural checks:

1. Fully batched CrowdBaked entities run no per-entity conventional
   AnimationPlayer/Skeleton3D evaluation and no redundant GDR animation/atlas
   work.
2. Shared palette reconstruction: unique palette count scales with unique
   compatible pose states, not character count; cache hits/misses and palette
   memory reported.
3. No per-entity attachment/equipment rendering requirement; attachments batched
   by compatible geometry/material and follow final pose; CPU queries available.
4. No animation discontinuity across chunk/spatial boundaries, ownership
   transitions, promotion/demotion or renderer representation changes; root
   motion applied exactly once.
5. Multiple skeleton reference profiles, clips, independent phases, moving
   roots/terrain and SAT shadows correct; legacy fallback preserved.
6. Performance approaching original prototype **under equivalent workload and
   visual quality**:
   - flat/unshaded 10K reference: target prototype class (~90 FPS; exact gate
     after baseline),
   - flat 100K reference: prototype class (~18 FPS overview; after baseline),
   - 10K full-detail PBR/props/terrain/SAT: must substantially beat current
     engine VAT 6.39 FPS and approach/match or beat same-build non-VAT GDR
     baseline (~39 FPS in working-tree test; targets and quality profile
     recorded before optimization),
   - 100K full-detail overview: approach prototype full-detail baseline
     (~5.98 FPS) and improve close-up/spiral via engine spatial culling/LOD
     while preserving visibility requirements (no decimation without approval);
   - benchmark all counts/ratios/cameras with median/P95/P99 and CPU/GPU split,
     draw calls, primitives, VRAM, unique palettes, batch sync/upload volume,
     visible/culled instances.
7. Conventional Godot animation remains available for compatibility/dynamic
   entities; defaults/pins untouched until explicit approval.
8. CPU/GPU equivalence and no routine GPU readback verified by section 25 tests;
   promotion/demotion minimal allocation and cost proportional to promoted
   capabilities, not crowd size.

### G. Staged implementation and development discipline

- **Stage 0 — baseline/instrumentation:** implement measurements and freeze
  experimental changes; reproduce pinned/clean/working/prototype/non-VAT
  baselines on identical workloads; explain scheduler/VAT queue behavior and
  actual palette/GDR work before optimizing.
- **Stage 1 — ownership + central state + CPU pose/palette foundation:** explicit
  ownership state machine; lightweight CrowdBaked state/common clock; canonical
  palette key/cache/immutability; C++ CPU arbitrary-time reconstruction and
  equivalence; tests/no GPU readback.
- **Stage 2 — CrowdBaked MultiMesh renderer:** port prototype batching into
  engine for skinned parts + rigid props/equipment, full PBR/textured material
  groups, moving roots/terrain/SAT, stable slots, spatial culling/LOD/GDR
  integration; validate flat 10K prototype parity first, then full-detail and
  scale tests; tune chunk/batch counts vs GDR constraints.
- **Stage 3 — promotion/demotion + procedural/IK/CPU queries/attachments:**
  private output palettes, continuous handoff, equipment following modified
  pose, CPU query cache.
- **Stage 4 — physics/ragdoll:** partial/full physics promotion/recovery and
  demotion continuity.
- **Stage 5 — optimization:** modifier overlays/GPU-driven processing,
  promoted-ratio scaling and final acceptance benchmarks.

Rules:
- one independent subsystem per small commit; each with reproducible benchmark
  result/before-after; do not change multiple performance subsystems at once;
- no production default removal/legacy fallback removal without explicit owner
  approval;
- do not claim an improvement from draw-call/VRAM reduction alone; primary
  metric is frame time and predictable scaling;
- retain prototype reference unchanged; compare equivalent workloads only.

## 26.3 Open decisions for reviewer / second opinion

1. Confirm per-profile numeric performance targets after Stage 0 baseline
   (especially full-detail 10K/100K and 25K/50K counts), and whether prototype
   chunking-like spatial partitions should be engine-internal only (no app-side
   region chunking).
2. Decide lightweight ghost skeleton/gameplay facade model for CrowdBaked
   entities versus materialized `Skeleton3D` on demand, given physics/IK/
   selection/gameplay queries and existing scene compatibility.
3. Approve material group/texture batching strategy for full PBR/textured
   equipment and supported alpha/transparent cases.
4. Approve spatial batch/chunk policy and GDR MultiMesh LOD/culling approach
   after baseline measurements, including maximum MultiMesh node/batch counts.
5. Decide isolation of current uncommitted scheduler/batch/cull work (baseline
   freeze vs keep as separate experimental arm) before implementation resumes.

**Status:** Feedback reviewed and integrated as proposed plan section 26; no
implementation/defaults/pins changed by this documentation update.

## 26.4 Implementation progress (2026-12-28, working tree)

Stage 0 diagnosis and first performance recovery slices are implemented and
runtime validated on the working tree (not committed to the pin; defaults
remain legacy):

- **Root cause confirmed by instrumentation/profile:** GDR's GPU-LOD element
  safety check rejected regular MultiMesh elements with LOD surfaces, so
  opaque GPU-LOD layout reuse stayed inactive, `is_gpu_animation_ready()`
  stayed false, every hidden source skinned instance was dirty-updated every
  frame, VAT BoneAttachment props stayed on CPU, and the animation-LOD early
  skip was bypassed. Fixing MultiMesh indirect-stream eligibility (one
  GPU-selected LOD and AABB cull per MultiMesh, instance count carried in the
  command template) restored readiness and GPU attachment ownership.
- **BoneVAT batch fast path:** shared timeline shader uniform + per-instance
  phase-offset/rate/clip custom data removed per-frame MultiMesh buffer
  uploads; transform/visibility changes use notifications; steady-state
  skeleton sync is O(1) with cached clip resolution and StringName timeline
  source; skipped VAT and legacy-fallback callbacks keep shared SAT/VAT
  timelines synchronized.
- **Measured same-workload results** (10K, 4 models, Walk, 1280x720 Vulkan
  Forward+, GDR enabled, terrain, shadows, SAT, no region chunking):
  - pinned `2026-12-28` b54 VAT: **6.90 FPS / 144.90 ms avg / 143.98 ms
    median**;
  - working VAT: **50.55 FPS / 19.78 ms avg / 16.89 ms median / 26.85 ms p95
    / 43.27 ms p99**, 17,564 draws, 5.48M primitives, 336.5 MB VRAM;
  - same-build non-VAT GDR: **41.84 FPS / 23.90 ms avg / 21.31 ms median /
    24.42 ms p95**, 100,031 draws, 23.24M primitives, 4,149.2 MB VRAM.
  - 25K VAT terrain/SAT smoke: 17.20 FPS avg / 44.35 ms median / 113.73 ms p95
    / 330.73 ms p99 (spike source not isolated yet; 50K/100K pending).
- **Validation:** 4-avatar M10 GDR run `ENGINE_M10_SUMMARY ok=1 checks=10888
  failures=0 max_phase_error=0.000025`; frozen VAT vs legacy screenshot
  pixel-identical; animation phase change verified by screenshot diff;
  `--prop_check=1` passed with `gpu_owned=true cpu_bones=0`.
- **Still open from section 26:** full Stage 0 baseline matrix (clean HEAD,
  pinned vs working separation/commit, 10K/25K/50K/100K all cameras/profiles),
  explicit ownership state machine/centralised CrowdBaked state without
  per-entity AnimationPlayer callbacks, complete MultiMesh renderer for rigid
  props/attachments/materials/equipment, engine spatial culling/LOD chunks with
  GDR constraints, stable slot pool, CPU pose queries/reconstruction, and
  Stage 3-5 promotion/demotion/procedural/IK/physics work. Detailed results
  recorded in `docs/bonevat_engine_integration.md` and
  `tests/bonevat/engine_vat/results_stage0_perf_recovery.json`.

## 26.5 Passive VAT timeline driver progress (2026-12-28, working tree)

Implemented the first centralised CrowdBaked-style callback reduction slice on
the working tree (defaults remain legacy; pinned `2026-12-28` unchanged):

- Eligible linear-loop VAT `AnimationPlayer`s register in a central passive
  list after a successful GDR animation-LOD skip and disable per-node internal
  process callbacks. `SceneTree::process()` runs one central advance pass before
  node processing. Wake hooks cover play/stop/seek/queue/speed/section/advance,
  animation edits, node exit/destruction and skeleton exit/resolver/asset
  changes, with central state/cache/generation validation as fallback.
- Shared batch shader timeline drives rendering. Skipped passive frames update
  only timeline query fields; due frames use a lightweight skeleton GPU queue
  path with cached clip index and frame-cached LOD profile/max-level/snapshot
  epoch. CPU attachment-chain tracks are sampled through the extracted
  `AnimationMixer::_apply_fast_single_animation_cpu_tracks()` helper so
  human-priest's CPU smoke-prop chain stays exact.
- 10K terrain/SAT/shadows full-detail benchmark: **69.34 FPS avg / 14.42 ms
  avg / 13.14 ms median / 15.11 ms p95** (repeat 68.64 FPS / 13.12 ms median),
  up from 50.55 FPS before this slice and 6.90 FPS on pinned b54; same-build
  non-VAT GDR legacy is 39.18 FPS / 22.58 ms median. Draws 17,564, VRAM 336.3 MB.
- Validation: mixed 4-model M10 GDR run 5,776 checks / 0 failures (max phase
  error 0.000023), GDR-disabled mixed run 6,235 checks / 0 failures, prop
  check `ok=1` (`moved_origin=0.88190 gpu_owned=true cpu_bones=0`), frozen
  phase-0.5 VAT screenshot pixel-identical to legacy (0 changed pixels).
- Correction: the multi-minute 50K/100K startup stall root cause was
  `Animation::set_loop_mode()` emitting `changed` unconditionally on shared
  imported Animation resources during per-avatar setup (O(N^2) fan-out).
  Early-return when unchanged fixed it; the harness append cleanup is minor.
- Still open from section 26: rigid prop/equipment batching, full explicit
  ownership state machine and CrowdBaked state without per-entity
  `Skeleton3D` update for due CPU-mask cases, render CPU/GPU optimization and
  draw-call reduction, spatial culling/LOD chunks with GDR constraints, stable
  slot pool, CPU pose queries/reconstruction, full 10K-100K camera matrix and
  Stage 3-5 promotion/demotion/procedural/IK/physics work. Results recorded in
  `tests/bonevat/engine_vat/results_stage0_passive_vat_10k.json`.

---

## 26.6 Passive fast scheduler and validation trim (2026-12-28, working tree)

- Added `GDR::animation_scheduler_should_skip_passive()` with exact fallback on
  forced/clip/profile/level/due/diagnostic paths and a compact bucket-mismatch
  fast path using frame-cached LOD0 policy; central pass reads LOD profile/max
  level/snapshot epoch once per frame and uses trimmed wake-covered validation.
- 10K terrain/SAT/shadows full-detail benchmark: **71.98-72.36 FPS avg /
  13.82-13.89 ms avg / 12.80-12.81 ms median / 14.02-14.39 ms p95**, 17,564
  draws, 336.5 MB VRAM; same-build non-VAT GDR legacy 42.30 FPS / 21.10 ms
  median. Validation: mixed 4-model M10 GDR run 6,213 checks / 0 failures,
  GDR-disabled 6,457 checks / 0 failures, prop check ok, frozen phase-0.5 VAT
  screenshot pixel-identical to legacy.
- Prototyped rigid prop MultiMesh batching (33->40 batch groups, 17,564->5,069
  draws, 336->281 MB VRAM, pixel-identical screenshots) but left uncommitted:
  whole-batch AABB LOD selection raised GPU cost enough to offset draw savings
  at 10K; defer until engine spatial LOD/culling buckets can keep per-chunk LOD
  selection accurate. Results recorded in
  `tests/bonevat/engine_vat/results_stage0_passive_scheduler_10k.json`.

---

## 26.7 50K/100K scale results and Animation loop_mode spawn fix (2026-12-28)

- Fixed `Animation::set_loop_mode()` to early-return when the mode is unchanged,
  removing O(N^2) `changed` signal fan-out from shared imported Animation
  resources during per-avatar setup. 50K/100K full-detail VAT now complete total
  startup+sample in ~46 s / ~100 s instead of many minutes.
- 50K terrain/SAT/shadows: **14.23 FPS avg / 67.86 ms median / 72.00 ms p95**,
  87,564 draws, 813.3 MB VRAM, 6,568 MB static peak.
- 100K terrain/SAT/shadows: **6.67 FPS avg / 149.90 ms median / 155.16 ms p95**,
  175,064 draws, 1,410.8 MB VRAM, 12,995 MB static peak. This exceeds the
  historical ~5.98 FPS standalone full-detail 100K prototype overview on the
  engine Option A path.
- Validation after fix: mixed 4-model M10 GDR 5,884 checks / 0 failures,
  GDR-disabled 6,013 checks / 0 failures, prop check ok, frozen screenshot
  pixel-identical to legacy. Results in
  `tests/bonevat/engine_vat/results_stage0_50k_100k_scale.json`.


## 26.8 10K/100K full Tracy + RuntimeProfiler profile (2026-12-28)

Instrumentation:
- Fixed a RuntimeProfiler reporting gap: `publish_frame()` now snapshots the
  complete subsystem table. Previously the harness queried a blob mid-frame
  after the next frame had already reset process-side accumulators, so earlier
  stages could be omitted from the breakdown.
- Added durable RuntimeProfiler/Tracy scopes for passive VAT driver total,
  `Skeleton3D::bonevat_passive_queue_gpu_frame`,
  `BoneVatBatch::sync_skeleton` and `BoneVatBatch::flush`.
- Harness emits per-phase RuntimeProfiler snapshots during `flyby=1` when
  `profile=1` (external harness edit, SurvivorDemo untouched).

Fixed-overview results (clean / instrumented 3 s profile+gpu_txn):
- 10K clean VAT: 70.25-70.74 FPS avg, 12.93-12.96 ms median; legacy 38.85 FPS /
  22.64 ms median. Instrumented 10K: 60.15 FPS avg / 14.06 ms median;
  frame 13.99 ms, CPU process 13.98 ms, GPU 12.58 ms.
- 100K clean VAT: 6.46 FPS avg / 153.97 ms median / 163.59 ms p95.
  Instrumented 100K: 5.69 FPS avg / 175.69 ms median; frame 174.48 ms,
  CPU process 174.44 ms, GPU 71.36 ms. CPU is ~2.4x the GPU frame.
- GPU stages (10K -> 100K overview): depth 4.36 -> 24.12 ms, opaque
  7.41 -> 40.79 ms, transparent 0.41 -> 3.51 ms, setup 0.31 -> 2.85 ms.
- CPU scaling 10K -> 100K: passive driver 4.82 -> 65.21 ms (13.5x, ~43 ms is
  loop/validation/scheduler overhead vs 10.2 ms queue+sync); scene groups
  4.62 -> 55.49 ms; render CPU submit 3.71 -> 41.99 ms (fill_render_list
  1.45 -> 17.84 ms, fill_instance_data 0.48 -> 6.96 ms). Tracy 100K confirms
  GDR refresh cached pending events ~17.4 ms, dirty_instances ~10.6 ms,
  skeleton update ~16.4 ms (BoneAttachment3D callbacks ~14.8 ms), flush
  transforms ~12.4 ms, batch flush only ~0.03 ms.
- 10K vs 100K GPU scales ~5.7x while draws/primitives scale ~10x/9.2x (camera
  framing lowers selected LOD at 100K); CPU scales ~11-13.5x.

50 s spiral (8 s settle / 14 s descent / 8 s closeup / 20 s ascent):
- 10K clean: overall 52.39 FPS avg / 13.31 ms median / 52.11 ms p95; phase FPS
  top 74.14, descent 60.79, closeup 19.13 (52.3 ms), ascent 51.22.
- 100K clean: overall 3.28 FPS avg / 168.10 ms median / 515.64 ms p95 /
  5004.57 ms max; phase FPS top 5.67, descent 0.49, closeup 1.96 (509.8 ms),
  ascent 4.80.
- Closeup is pure GPU fill: 10K GPU 52.54 ms (depth 19.52 + opaque 32.34);
  100K GPU 510.71 ms (depth 189.53 + opaque 316.07), ~9.7x linear.
- Descent collapse at 100K is not SAT geometry rebuild: moving-camera SAT
  updates are ~10-18 ms/frame (initial rebuild 1.79 s is a sticky diagnostic
  value, not per-frame). Tracy captured a transient GDR GPU-animation
  readiness drop at camera-motion start that woke all 100K passive players.
  Re-registration produced 5 consecutive full-rate AnimationMixer storms
  (100k/82.5k/63.1k/35k/16.9k calls; 4.04 + 2.31 + 1.70 + 0.52 + 0.29 s).
- Proposed next steps (priority order): (1) never wake all passive players on
  transient readiness/layout loss; keep central passive entries and queue/sync
  through the next ready frame or batch-re-register without per-node
  AnimationMixer callbacks; (2) move the passive driver to compact immutable
  arrays and remove per-entry AnimationPlayer/Skeleton pointer validity/
  scheduler overhead (65 ms at 100K); (3) reduce due-frame CPU attachment and
  skeleton update cost (BoneAttachment3D/flush transforms); (4) cut render CPU
  pending-event/dirty-instance cost and batch rigid props with spatial buckets;
  (5) spatial LOD/impostor/occlusion for closeup GPU fill and moving-camera
  shadow tiers; (6) reduce 100K draw count / indirect command count.
- Validation after instrumentation: mixed 4-model M10 GDR 5,756 checks / 0
  failures (max phase error 0.000023), GDR-disabled 5,927 checks / 0 failures
  (0.000025), prop check ok, frozen phase-0.5 screenshot pixel-identical.
  Results in `tests/bonevat/engine_vat/results_stage0_profile_10k_100k.json`.

---
---

## 26.9 Passive readiness resilience and compact dense driver (2026-12-28)

Implemented commit `3e6a8dc576f68d` on `BoneVATAnimations` (defaults remain
legacy; pinned `2026-12-28` / `e05b4b462599a2` unchanged):

- **Transient readiness resilience:** `advance_passive_vat_players()` no longer
  wakes all passive players when GDR GPU-animation readiness drops for a frame.
  Stage/scheduler disable, API/lifecycle changes and due-frame queue failures
  still wake with reason counters (`PASSIVE_VAT_WAKE_DRIVER_DISABLED`,
  `INVALID_ENTRY`, `QUEUE_FAILED`, `API`, `SKELETON`, `DESTROY`). New GDR
  diagnostics report live passive entries, wake totals/reasons, unready frames
  and preserved-entry count. On the 100K 50 s spiral the transient layout drop
  preserved all 100K entries in one unready frame with 0 wakes (previously woke
  all 100K into five AnimationMixer re-registration frames ~9 s).
- **Compact dense driver:** passive entries now own the hot playhead, cached
  speed/duration, GDR schedule state and LOD slot/handle. Skipped frames advance
  contiguous entry state and call
  `GDR::animation_scheduler_should_skip_passive_lod()` without dereferencing or
  writing AnimationPlayer/Skeleton3D objects; due frames queue GPU work, and
  object playback/timeline state is synchronized lazily on wake or API query.
  AnimationMixer cache/root-motion/capture/library mutations and skeleton
  structural/batch invalidation now wake passive entries explicitly.
- **Clean full-detail results** (terrain, SAT, shadows, 4 models, Walk, GDR on,
  1280x720 Vulkan Forward+, RTX 3060, no region chunking):
  - 10K VAT: **78.16-78.20 FPS / 12.75-12.77 ms median / 13.53-13.54 ms p95**;
    same-build legacy 40.04 FPS / 21.94 ms median. Draws 17,564 / VRAM 336.5 MB.
  - 50K VAT: **17.27 FPS / 55.87 ms median / 62.13 ms p95**, 87,541 draws,
    815.2 MB VRAM.
  - 100K VAT: **7.92 FPS / 126.43 ms median / 134.10 ms p95 / 135.87 ms max**,
    175,041 draws, 1,406.2 MB VRAM (prior 6.46 FPS / 153.97 ms median).
- **Clean 50 s spiral:** 10K 60.10 FPS avg / 11.23 ms median / 51.65 ms p95
  (top 99.84, descent 68.06, closeup 19.25, ascent 55.00 FPS); 100K 5.51 FPS
  avg / 139.61 ms median / 509.05 ms p95 / 517.71 ms max (top 7.53, descent
  6.42, closeup 1.96, ascent 5.53 FPS). Prior 100K spiral was 3.28 FPS avg /
  168.10 ms median / 5004.57 ms max with descent 0.49 FPS.
- **Instrumented 100K overview** (`profile=1 gpu_txn=1`): frame 148.32 ms, CPU
  148.28 ms, render CPU submit 43.22 ms, render GPU 72.75 ms; passive VAT
  driver **35.03 ms** (down from 65.21 ms), `bonevat_queue_gpu` 17.31 ms over
  32,176 calls; scene process groups 57.48 ms (skeleton update 16.24 ms,
  flush transforms 11.78 ms, blend process 8.90 ms, global pose 10.68 ms);
  fill_render_list 18.25 ms, fill_instance_data 6.97 ms, dirty instances
  7.08 ms, skeleton upload 2.94 ms. Frame-time median 145.90 ms / 6.85 FPS
  (prior instrumented 174.48 ms / 5.69 FPS).
- **Validation:** M10 GDR 6,086 checks / 0 failures (max phase error 0.000023),
  GDR-disabled 6,365 checks / 0 failures (0.000025), prop check ok
  (`moved_origin=0.89824 gpu_owned=true cpu_bones=0`), frozen phase-0.5 VAT
  screenshot pixel-identical to legacy (0/921600 changed), phase-0.5 vs 0.0
  screenshot differs as expected (172,202 pixels). Results recorded in
  `tests/bonevat/engine_vat/results_stage0_passive_resilience_dense.json`.
- **Next bottlenecks:** due-frame CPU now dominates (scene process groups
  ~57 ms, render CPU submit ~44 ms at 100K); next slices target
  BoneAttachment/skeleton update and flush-transform cost, then GDR pending
  event/dirty-instance/render-list CPU, rigid prop batching with spatial
  buckets, and closeup GPU fill/spatial LOD. Passive driver can also be split
  into bucket-indexed SoA arrays to avoid scheduling every entry every frame.
---

## 26.10 GDR cached-fill stale event cleanup (2026-12-28)

Commit `e9fa8486f06c3c` on `BoneVATAnimations` (defaults legacy; pin
`2026-12-28` unchanged):

- **Root cause:** `_gdr_refresh_cached_render_list_frame()` walked
  `gdr_pending_transform_list` every frame, but entries from old persistent-layout
  epochs or already-settled transforms were never unlinked. At 100K the list had
  grown to **840,024 entries walked per frame** while only ~6,800 were actually
  processed, costing ~15 ms/frame inside cached fill. Stale epoch/settled/bounds
  entries are now pruned; the walk is ~15K entries (current + prior frame active
  transforms).
- Added GDR diagnostic counters in `get_animation_lod_stats()`:
  `gdr_transform_events_walked/processed`, `gdr_bounds_events_walked/processed`,
  `gdr_dirty_instances_collected`, `gdr_dirty_bounds_collected`; added
  `SUB_SKELETON_EMIT_UPDATED` scope on the GPU-active skeleton attachment path.
- **Instrumented 100K overview:** `rendering_fill_render_list` **18.25 -> 4.82
  ms**, render CPU submit **43.22 -> 25.75 ms**, frame **143.54 -> 132.74 ms**
  at equal `profile=1 gpu_txn=0` (probe to fix: 6.97 -> 7.51 FPS); emitted
  subsystem profile now shows `skeleton_emit_updated` 13.94 ms, flush transforms
  11.86 ms, passive driver 35.25 ms (queue 17.91 + CPU track sampling/apply
  11.73 + self 5.6), skeleton update 16.38 ms, global pose 9.91 ms.
- **Clean full-detail results** (terrain/SAT/shadows, 4 models, Walk, GDR on,
  1280x720 Vulkan Forward+, RTX 3060, no region chunking):
  - 10K VAT: 76.68-77.34 FPS / 12.94-13.01 ms median vs legacy 39.36 FPS /
    22.41 ms median (run-to-run environment drift vs 78.2 prior; both runs
    above prior legacy).
  - 50K VAT: **19.48 FPS / 49.20 ms median / 54.51 ms p95** (prior 17.27 /
    55.87 / 62.13).
  - 100K VAT: **8.75 FPS / 114.89 ms median / 121.72 ms p95 / 124.60 ms max**
    (prior 7.92 / 126.43 / 134.10). Draws 175,041, VRAM 1,406.2 MB.
- **Clean 50 s spiral:** 10K 60.51 FPS avg / 11.11 ms median / 51.99 ms p95
  (top 102.72, descent 68.36, closeup 19.12, ascent 54.73 FPS); 100K 5.76 FPS
  avg / 134.32 ms median / 509.80 ms p95 / 525.62 ms max (top 8.27, descent
  6.57, closeup 1.94, ascent 5.66 FPS). Transient readiness drop preserved
  100K entries with 0 wakes (1 unready frame).
- **Validation:** M10 GDR 5,576 checks / 0 failures (max phase error 0.000023),
  GDR-disabled 5,792 / 0 (0.000025), prop check ok
  (`moved_origin=0.90130 gpu_owned=true cpu_bones=0`), frozen phase-0.5 VAT vs
  legacy screenshot 0/921600 changed. Results:
  `tests/bonevat/engine_vat/results_stage0_gdr_cached_event_cleanup.json`.
- **Remaining scene CPU at 100K:** skeleton attachment emit-updated 13.94 ms +
  flush transforms 11.86 ms from human-priest's CPU alpha smoke leaf (exact
  sorting retained), passive queue 17.91 ms, CPU track sampling/apply 11.73 ms,
  dirty instances 6.89 ms, fill_instance_data 6.90 ms. Closeup remains GPU fill
  bound (100K ~510 ms GPU). Next: batch/cut CPU attachment transform flush, cut
  GDR dirty metadata collection and passive queue cost, then spatial LOD /
  impostor and prop batching.
---

## 26.11 Cached CPU attachment fast path and bulk transform upload (2026-12-28)

Commit `13b32b9977bec2` on `BoneVATAnimations` (defaults legacy; pin
`2026-12-28` unchanged):

- **Root cause:** GPU-active mixed BoneAttachments (human-priest RightHand with
  an alpha-blended smoke leaf) routed every due frame through generic
  `Node3D::set_transform` propagation, queued the smoke MeshInstance3D in
  SceneTree's transform-change list, and then flushed one
  `instance_set_transform` command per smoke (25-50K leaves/frame) on the render
  command queue. Instrumented 100K framing was `skeleton_emit_updated` 13.94 ms
  plus `flush_transforms` 11.86 ms = 25.80 ms.
- **Cached composed plan:** `BoneAttachment3D` now builds and caches a plan of
  exact script-free Node3D wrappers and MeshInstance3D leaves only. Each entry
  stores its composed transform from the attachment and local-mutation serial.
  Per update, CPU-only visual leaves compute
  `skeleton_world * bone_pose * composed_local` directly and publish the exact
  cached global, while wrappers/GPU-owned leaves are only marked globally
  dirty. Script/subclass/editor-gizmo/scale-disabled nodes fall back to exact
  generic propagation. Descendant local changes invalidate through the serial;
  child-order/tree-exiting changes invalidate through signal connections.
- **Bulk upload:** collected visible leaf transforms are packed into a
  double-buffered 12-float-per-instance batch and submitted with one
  `RenderingServer::instance_set_transforms_bulk()` call from
  `SceneTree::flush_transform_notifications()` before the generic
  notification list. Later generic transform edits in the same frame still
  flush afterwards and win. Node3D local-transform serials are bumped by every
  local setter (`set_transform`, position/rotation/scale/quaternion/order/edit
  mode) so unobserved wrapper/leaf edits are detected exactly.
- **Instrumented 100K overview (`profile=1 gpu_txn=0`):** frame **132.74 ->
  126.73 ms**; `skeleton_emit_updated` **13.94 -> 17.52 ms** (now includes
  direct leaf composition and batch queueing); `flush_transforms` **11.86 ->
  2.28 ms**; combined emit+flush **25.80 -> 19.80 ms** (6.0 ms saved); render
  CPU submit 25.75 -> 26.39 ms; GPU 72.11 -> 72.55 ms.
- **Clean full-detail results** (terrain/SAT/shadows, 4 models, Walk, GDR on,
  1280x720 Vulkan Forward+, RTX 3060, no region chunking):
  - 10K VAT: 77.47-77.49 FPS / 12.86-12.92 ms median vs same-build legacy
    39.77 FPS / 22.04 ms median (10K stays near GPU bound; prior 76.68-77.34).
  - 50K VAT: **20.63 FPS / 46.07 ms median / 49.80 ms p95** (prior 19.48 /
    49.20 / 54.51).
  - 100K VAT: final **9.31 FPS / 107.13 ms median / 115.98 ms p95**; earlier
    same-slice run 9.52 / 105.39 / 112.12 (prior 8.75 / 114.89 / 121.72).
    Draws 175,041, VRAM 1,406.2 MB.
- **Clean 50 s spiral:** 10K 60.97 FPS avg / 11.01 ms median / 52.14 ms p95
  (prior 60.51 / 11.11 / 51.99); 100K **6.22 FPS avg / 119.91 ms median /
  512.12 ms p95 / 527.07 ms max** (prior 5.76 / 134.32 / 509.80 / 525.62;
  top 9.10, descent 7.15, closeup 1.94, ascent 6.09 FPS). Closeup remains GPU
  fill bound at ~517 ms; transient readiness loss still preserved entries with
  0 wakes.
- **Validation (final binary):** M10 GDR 5,722 checks / 0 failures (max phase
  error 0.000023), GDR-disabled 5,885 / 0 (0.000025), prop check ok
  (`moved_origin=0.90145 gpu_owned=true cpu_bones=0`), frozen phase-0.5 VAT vs
  legacy screenshot **0/921600 changed**. Results:
  `tests/bonevat/engine_vat/results_stage0_attachment_chain_fast_path.json`.
- **Remaining CPU at 100K:** passive driver ~35.7 ms (due queue 18.4 ms +
  track sampling/apply), `skeleton_emit_updated` 17.5 ms, skeleton global pose
  10.4 ms, GDR dirty instances ~6.7 ms + fill_instance_data ~7.6 ms, skeleton
  upload ~3.0 ms. Closeup remains ~512 ms GPU fill. Next: passive due-frame
  queue/CPU masked tracks, GDR dirty metadata/fill, then spatial LOD/impostor
  and moving-camera SAT tier culling.
---

## 26.12 GDR MultiMesh batch draw correction and direct passive GPU attachment completion (2026-12-28)

Commits `27b7732e1b51a3` (`fix(gdr): keep MultiMesh batch draw instance
range`) and `9856a31c0afc0c` (`perf(bonevat): complete passive GPU attachment
updates directly`) on `BoneVATAnimations` (defaults legacy; pin `2026-12-28` /
`e05b4b462599a2` unchanged):

- **Correctness correction (invalidates prior animated full-detail numbers):**
  Animated BoneVatBatch avatars were missing from the GDR color/shadow draw
  stream after the MultiMesh indirect-draw change (`82fe098e96faab`), while
  non-batched attachment props remained visible. Frozen `anim=0` screenshots
  used source MeshInstance3D draws and did not expose it. Prior slice 3/4
  reported 8.75-9.52 FPS / 105-115 ms at 100K and ~20 FPS at 50K were collected
  with animated batched avatars omitted from the GDR color pass and MUST NOT be
  used as full-detail avatar-rendered baselines.
  - Root cause: regular MultiMesh indirect commands were appended with the
    element base index as `first_instance`, and the cached element/opaque-bin
    fast paths passed `repeat` (usually 1) as `instance_count` instead of the
    batch visible count. The nonzero first_instance offset the MultiMesh
    transform lookup and collapsed the batch to one/zero valid instance.
  - Fix: `_gdr_append_indirect_item` takes an `is_multimesh` flag and forces
    `first_instance = 0` for regular MultiMesh batches while retaining culling
    templates; all three indirect append paths now use
    `_compute_draw_instance_count(owner)` for MultiMesh instance count.
  - Visual verification: animated overview screenshot (`anim_check6.png`) and
    10 s flyby PNG sequence (`spiral_shots_fixed`) render all avatar bodies and
    shadows, not only props. Instrumented 100K GPU frame rose 71.86 -> 83.10 ms
    because the missing batched avatars are now actually drawn.
- **Passive direct GPU completion:** passive entries mark
  `gdr_gpu_update_direct_pending` and complete GPU animation + CPU
  attachment-chain emits synchronously in `flush_pending_pose_updates()` after
  GPU evaluation and chain globals instead of queueing one deferred skeleton
  notification per due skeleton. VAT attachment GPU readiness is frame-cached
  once per passive driver pass instead of per skeleton.
- **Corrected clean full-detail results** (terrain/SAT/shadows, 4 models, Walk,
  animated VAT avatars+props rendered, GDR on, 1280x720 Vulkan Forward+,
  RTX 3060, no region chunking):
  - 10K VAT: **64.15 / 64.12 FPS, 15.59 / 15.58 ms median, 16.42 / 16.45 ms
    p95** vs same-build legacy 39.90 FPS / 22.18 ms median / 26.67 ms p95.
    Draws 17,564, VRAM 336.3 MB.
  - 50K VAT: **19.43 FPS / 49.91 ms median / 56.38 ms p95** (max 139.60 ms
    outlier, 59 frames), 87,541 draws, 815.2 MB VRAM.
  - 100K VAT: **9.75 FPS / 103.40 ms median / 107.60 ms p95 / 107.76 ms max**,
    175,041 draws, 1,406.2 MB VRAM.
- **Corrected clean 50 s spiral:** 10K **54.22 FPS avg / 13.12 ms median /
  52.21 ms p95 / 56.28 ms max** (top 89.33, descent 60.79, closeup 19.05,
  ascent 49.72 FPS); 100K **6.33 FPS avg / 114.27 ms median / 509.60 ms p95 /
  523.92 ms max** (top 9.21, descent 7.42, closeup 1.94, ascent 6.26 FPS).
- **Instrumented 100K overview (`profile=1 gpu_txn=0`):** frame 122.30 ms, CPU
  122.23 ms, GPU **83.10 ms**, render CPU submit 30.93 ms, `scene_tree_process_groups`
  56.39 ms, `skeleton_global_pose` 29.79 ms (includes direct attachment emit),
  `skeleton_emit_updated` 18.59 ms, `flush_transforms` 2.10 ms, passive driver
  35.83 ms (queue 18.01 ms), `rendering_dirty_instances` 8.90 ms,
  `fill_instance_data` 7.07 ms, skeleton upload 2.97 ms, animation blend
  process 8.78 ms + apply 3.06 ms. Direct passive completion saved ~3 ms CPU
  versus pre-fix instrumented CPU (GPU grew only because avatars are now drawn).
- **Validation (corrected binaries):** M10 GDR 5,653 checks / 0 failures (max
  phase error 0.000023), GDR-disabled 5,867 / 0 (0.000025), prop check ok
  (`moved_origin=0.90141 gpu_owned=true cpu_bones=0`), frozen phase-0.5 VAT vs
  legacy screenshot **0/921600 changed**. Results:
  `tests/bonevat/engine_vat/results_stage0_multimesh_batch_draw_fix_and_passive_direct.json`.
- **Next bottlenecks (corrected):** passive driver 35.8 ms (queue 18.0 + masked
  CPU tracks ~12 + loop), skeleton emit/global pose ~30 ms, GDR dirty/fill
  metadata ~16 ms, closeup GPU fill ~510 ms (100K), spatial LOD/impostor/SAT
  moving-camera tiers. M11 SurvivorDemo integration remains pending.

## 26.13 VAT attachment prop cadence fix (2026-12-28, commit `177509c8e4cc56`)

- **Root cause:** batched BoneVatBatch avatars render every frame from the
  shared VAT timeline, while GDR animation LOD evaluates full skeletons only
  on due frames (4 buckets). GPU attachment props read `skeleton_global`, so
  they stepped at the LOD cadence and lagged their avatars; alpha-blended props
  forced CPU attachment chains updated only on due frames too.
- **Fix:** passive VAT driver sends current clip times for all GPU attachment
  instances every frame; new `gdr_attachment_pose.glsl` compute pass samples
  only masked BoneAttachment bone chains from the VAT asset and writes them to
  the skeleton global-pose mirror. Attachment bone mask is stored as lo/hi
  uint32 fields in `GdrAnimInstanceInfo`. Alpha-blended BaseMaterial3D props
  use GPU attachment transforms; CPU fallback chains stay full-rate.
- **10K-only results:** clean **67.18-67.31 FPS / 15.11-15.15 ms median /
  16.26-16.38 ms p95** vs `2026-12-28.1` **64.02-64.08 FPS / 15.56-15.64 ms**;
  HUD=1 **65.94 FPS / 15.35 ms** vs prior interactive 58.49 FPS. 17,541 draws,
  VRAM 314.4 MB, static peak 1,475.0 MB (baseline 1,474.0 MB). All four sample
  models `gpu_attach=true cpu_bones=0`; prop check ok; `vat_attachment_updates=
  201`, `vat_attachment_instances=2,010,000` (10,000/frame), 0 wakes.
- **RAM vs old pin:** old `2026-12-28` 10K static peak 1,370 MB vs current
  1,475 MB = +105 MB at 10K (~+1.05 GB linear at 100K, consistent with ~15 GB
  reported); vs `2026-12-28.1` +1 MB only. No 50K/100K runs executed.
- **Results:** `tests/bonevat/engine_vat/results_stage0_prop_cadence_fix.json`.
