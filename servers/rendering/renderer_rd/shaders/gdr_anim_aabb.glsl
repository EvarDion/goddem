#[compute]

#version 450

#VERSION_DEFINES

// GPU-side skinned AABB and BoneAttachment transform update pass.
//
// Purpose: Computes world-space bounds for GDR-skinned instances and attached
// props from the GPU-written skeleton atlas so shadow/secondary caster culling
// can stay on the CPU without reading back full skin matrices.
// Bindings: set 0 bindings 0..6 are read buffers (skeleton atlas, instance
// meta, AABB info, surface profiles, bone entries, attachments, global poses);
// binding 7 is the write-only shadow-bounds mirror.
// Workgroup: one invocation per instance (local_size_x = 64), with each
// invocation owning its own instance meta and shadow-bounds slots. No
// inter-invocation synchronization is required.
// Performance: O(instances * (surface_count + bone_count)) buffer reads, no
// atomics. Paths with no bound data return early.
// Limitations: Mirrors the CPU mesh_get_aabb()/attachment math; layout changes
// must be kept in sync with render_forward_clustered.h.

layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;

// Mirrors GdrInstanceMeta in render_forward_clustered.h (196 bytes).
struct InstanceMeta {
	float transform[12];
	float prev_transform[12];
	uint layer_mask;
	uint instance_uniforms_ofs;
	float lightmap_uv_scale[4];
	uint store_transform_cache;
	float aabb_min[4];
	float aabb_max[4];
	float world_aabb_min[4];
	float world_aabb_max[4];
	uint cull_flags;
	float lod_model_scale;
};

// Per-GDR-instance static data used to compute skinned local AABBs and GPU
// BoneAttachment prop transforms.
struct InstanceAabbInfo {
	uint atlas_offset;
	uint surface_offset;
	uint surface_count;
	uint flags;
	float extra_margin;
	float pad[3];
};

// Per-instance GPU BoneAttachment prop mapping (128 bytes, mirrors
// RenderForwardClustered::GdrAttachmentInfo).
struct AttachmentInfo {
	uint flags;
	int bone_index;
	uint atlas_offset;
	uint pad0;
	float skeleton_world[12];
	float mesh_local[12];
	float lod_bias;
	float pad[3];
};

// Per-mesh-surface static AABB profile (96 bytes).
struct SurfaceAabbProfile {
	uint bone_offset;
	uint bone_count;
	uint mode; // 0 = bone entries, 1 = static surface AABB.
	uint pad0;
	float skeleton_to_mesh[12];
	float static_min[3];
	float pad1;
	float static_max[3];
	float pad2;
};

// Per-active-bone AABB entry in skeleton space (32 bytes).
struct BoneAabbEntry {
	int bone_index;
	float aabb_min[3];
	float aabb_max[3];
	uint pad;
};

layout(set = 0, binding = 0, std430) readonly buffer SkeletonAtlasBuffer {
	float data[];
} skeleton_atlas;

layout(set = 0, binding = 1, std430) buffer InstanceMetaBuffer {
	InstanceMeta data[];
} instance_meta;

layout(set = 0, binding = 2, std430) readonly buffer InstanceAabbInfoBuffer {
	InstanceAabbInfo data[];
} instance_aabb_info;

layout(set = 0, binding = 3, std430) readonly buffer SurfaceAabbProfileBuffer {
	SurfaceAabbProfile data[];
} surface_profiles;

layout(set = 0, binding = 4, std430) readonly buffer BoneAabbEntryBuffer {
	BoneAabbEntry data[];
} bone_entries;

layout(set = 0, binding = 5, std430) readonly buffer InstanceAttachmentBuffer {
	AttachmentInfo data[];
} instance_attachment;

layout(set = 0, binding = 6, std430) readonly buffer SkeletonGlobalBuffer {
	float data[];
} skeleton_global;

// GPU-computed world-space skinned AABB per GDR instance id, mirrored back to the
// CPU for shadow/secondary caster culling when GPU animation owns the skeleton.
// 6 floats per instance: [min.x, min.y, min.z, max.x, max.y, max.z]. A sentinel
// (min = 1e30) marks instances the AABB pass did not cover this frame.
layout(set = 0, binding = 7, std430) writeonly buffer ShadowBoundsBuffer {
	float data[];
} shadow_bounds;

layout(push_constant, std430) uniform Params {
	uint count;
	uint pad0;
	uint pad1;
	uint pad2;
} params;

/**
 * Transforms an AABB by a transposed 3x4 affine transform.
 *
 * Purpose: Replicates Transform3D::xform(AABB) arithmetic used by the CPU
 * mesh_get_aabb() path so GPU and CPU skinned bounds stay identical.
 * Parameters: p_local_min/p_local_max - input AABB; p_transform - 12 floats in
 * row-major [m00 m01 m02 tx; m10 m11 m12 ty; m20 m21 m22 tz] order.
 * Returns: Nothing; writes r_out_min/r_out_max.
 * Side effects: None.
 * Thread safety: Pure function over read-only inputs.
 * Performance: 36 multiplies/adds per call.
 * Limitations: Assumes affine (non-projective) transforms.
 */
void xform_aabb(vec3 p_local_min, vec3 p_local_max, float p_transform[12], out vec3 r_out_min, out vec3 r_out_max) {
	vec3 origin = vec3(p_transform[3], p_transform[7], p_transform[11]);
	vec3 tmin = origin;
	vec3 tmax = origin;
	for (int i = 0; i < 3; i++) {
		for (int j = 0; j < 3; j++) {
			float b = p_transform[i * 4 + j];
			float e = b * p_local_min[j];
			float f = b * p_local_max[j];
			if (e < f) {
				tmin[i] += e;
				tmax[i] += f;
			} else {
				tmin[i] += f;
				tmax[i] += e;
			}
		}
	}
	r_out_min = tmin;
	r_out_max = tmax;
}

/**
 * Computes world-space bounds from local bounds and the instance transform.
 *
 * Purpose: Mirrors instance_prep.glsl's spatial world-AABB derivation so the
 * culling/LOD shader consumes the same values as the CPU spatial path.
 * Parameters: p_local_min/p_local_max - local bounds; p_transform - instance
 * transform; r_out_min/r_out_max - world bounds.
 * Returns: Nothing; writes output bounds.
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: Same cost as xform_aabb.
 * Limitations: None.
 */
void compute_world_aabb(vec3 p_local_min, vec3 p_local_max, float p_transform[12], out vec3 r_out_min, out vec3 r_out_max) {
	xform_aabb(p_local_min, p_local_max, p_transform, r_out_min, r_out_max);
}

/**
 * Composes two row-major 3x4 affine transforms with exact operand order.
 *
 * Purpose: Mirrors Transform3D multiplication / gdr_animation.glsl
 * compose_affine() for skeleton_world * bone_global_pose * mesh_local prop
 * transforms. Arrays store rows [m00 m01 m02 tx; m10 m11 m12 ty; m20 m21 m22 tz].
 * Parameters: p_a - left affine; p_b - right affine; r_out - composed affine.
 * Returns: Nothing; writes r_out.
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: 36 multiplies/adds matching Skeleton3D's compose order.
 * Limitations: Affine transforms only (bottom row [0 0 0 1]).
 */
void compose_affine_rows(const float p_a[12], const float p_b[12], out float r_out[12]) {
	r_out[0] = (p_a[0] * p_b[0] + p_a[1] * p_b[4]) + p_a[2] * p_b[8];
	r_out[1] = (p_a[0] * p_b[1] + p_a[1] * p_b[5]) + p_a[2] * p_b[9];
	r_out[2] = (p_a[0] * p_b[2] + p_a[1] * p_b[6]) + p_a[2] * p_b[10];
	r_out[3] = ((p_a[0] * p_b[3] + p_a[1] * p_b[7]) + p_a[2] * p_b[11]) + p_a[3];
	r_out[4] = (p_a[4] * p_b[0] + p_a[5] * p_b[4]) + p_a[6] * p_b[8];
	r_out[5] = (p_a[4] * p_b[1] + p_a[5] * p_b[5]) + p_a[6] * p_b[9];
	r_out[6] = (p_a[4] * p_b[2] + p_a[5] * p_b[6]) + p_a[6] * p_b[10];
	r_out[7] = ((p_a[4] * p_b[3] + p_a[5] * p_b[7]) + p_a[6] * p_b[11]) + p_a[7];
	r_out[8] = (p_a[8] * p_b[0] + p_a[9] * p_b[4]) + p_a[10] * p_b[8];
	r_out[9] = (p_a[8] * p_b[1] + p_a[9] * p_b[5]) + p_a[10] * p_b[9];
	r_out[10] = (p_a[8] * p_b[2] + p_a[9] * p_b[6]) + p_a[10] * p_b[10];
	r_out[11] = ((p_a[8] * p_b[3] + p_a[9] * p_b[7]) + p_a[10] * p_b[11]) + p_a[11];
}

/**
 * Updates io_im with the GPU-attached prop transform when the instance has an
 * active attachment override.
 *
 * Purpose: Derives skeleton_world * bone_global_pose * mesh_local from the
 * GPU-written global-pose mirror for visual-only attached props.
 * Parameters: p_instance_idx - GDR instance index; io_im - instance meta
 * updated in place when an attachment is active.
 * Returns: Nothing; leaves io_im untouched when no attachment applies.
 * Side effects: Reads the attachment and skeleton-global buffers; mutates io_im.
 * Thread safety: Invocation-local; reads only buffers not written by this pass.
 * Performance: 24 affine multiplies plus 12 buffer reads when active.
 * Limitations: Assumes io_im has not yet been stored back to instance_meta.
 */
void apply_attachment_override(uint p_instance_idx, inout InstanceMeta io_im) {
	AttachmentInfo att = instance_attachment.data[p_instance_idx];
	if ((att.flags & 1u) == 0u || att.bone_index < 0) {
		return;
	}
	float global_pose[12];
	uint global_base = att.atlas_offset * 4u + uint(att.bone_index) * 12u;
	for (uint k = 0u; k < 12u; k++) {
		global_pose[k] = skeleton_global.data[global_base + k];
	}
	float world_pose[12];
	compose_affine_rows(att.skeleton_world, global_pose, world_pose);
	float final_transform[12];
	compose_affine_rows(world_pose, att.mesh_local, final_transform);
	for (uint k = 0u; k < 12u; k++) {
		io_im.prev_transform[k] = io_im.transform[k];
		io_im.transform[k] = final_transform[k];
	}
	io_im.store_transform_cache = 1u;
	// Match RenderGeometryInstanceBase::set_transform()'s model scale.
	vec3 col0 = vec3(final_transform[0], final_transform[4], final_transform[8]);
	vec3 col1 = vec3(final_transform[1], final_transform[5], final_transform[9]);
	vec3 col2 = vec3(final_transform[2], final_transform[6], final_transform[10]);
	float max_scale = max(length(col0), max(length(col1), length(col2)));
	io_im.lod_model_scale = max_scale * att.lod_bias;
}

/**
 * Computes an instance's local-space AABB from its surface profiles.
 *
 * Purpose: Unions either static surface bounds or skinned per-bone bounds
 * transformed by the skeleton atlas, then applies the configured margin.
 * Parameters: p_info - per-instance AABB descriptor; r_local_min / r_local_max
 * - local bounds excluding the instance transform.
 * Returns: True when at least one surface produced bounds; false otherwise.
 * Side effects: None.
 * Thread safety: Invocation-local; read-only buffer access.
 * Performance: Linear over surfaces and active bones; no allocations.
 * Limitations: Returns false when all surfaces are unsupported/empty, matching
 * the CPU fallback path.
 */
bool compute_local_bounds(InstanceAabbInfo p_info, out vec3 r_local_min, out vec3 r_local_max) {
	vec3 local_min = vec3(1.0e30);
	vec3 local_max = vec3(-1.0e30);
	bool found = false;
	for (uint s = 0; s < p_info.surface_count; s++) {
		SurfaceAabbProfile prof = surface_profiles.data[p_info.surface_offset + s];
		vec3 surface_min;
		vec3 surface_max;
		bool surface_valid = false;
		if (prof.mode == 1u) {
			surface_min = vec3(prof.static_min[0], prof.static_min[1], prof.static_min[2]);
			surface_max = vec3(prof.static_max[0], prof.static_max[1], prof.static_max[2]);
			surface_valid = true;
		} else if (prof.bone_count > 0u) {
			vec3 bone_min = vec3(1.0e30);
			vec3 bone_max = vec3(-1.0e30);
			for (uint b = 0; b < prof.bone_count; b++) {
				BoneAabbEntry entry = bone_entries.data[prof.bone_offset + b];
				uint base = p_info.atlas_offset * 4u + uint(entry.bone_index) * 12u;
				float skin_transform[12];
				for (uint k = 0; k < 12u; k++) {
					skin_transform[k] = skeleton_atlas.data[base + k];
				}
				vec3 transformed_min;
				vec3 transformed_max;
				xform_aabb(vec3(entry.aabb_min[0], entry.aabb_min[1], entry.aabb_min[2]), vec3(entry.aabb_max[0], entry.aabb_max[1], entry.aabb_max[2]), skin_transform, transformed_min, transformed_max);
				bone_min = min(bone_min, transformed_min);
				bone_max = max(bone_max, transformed_max);
			}
			float surface_transform[12];
			for (uint k = 0; k < 12u; k++) {
				surface_transform[k] = prof.skeleton_to_mesh[k];
			}
			xform_aabb(bone_min, bone_max, surface_transform, surface_min, surface_max);
			surface_valid = true;
		}
		if (!surface_valid) {
			continue;
		}
		if (!found) {
			local_min = surface_min;
			local_max = surface_max;
			found = true;
		} else {
			local_min = min(local_min, surface_min);
			local_max = max(local_max, surface_max);
		}
	}

	if (!found) {
		return false;
	}
	if (p_info.extra_margin != 0.0f) {
		vec3 margin = vec3(p_info.extra_margin);
		local_min -= margin;
		local_max += margin;
	}
	r_local_min = local_min;
	r_local_max = local_max;
	return true;
}

/**
 * Entry point: updates one instance's local/world AABBs and publishes shadow
 * bounds.
 *
 * Purpose: Uses an early-out per instance; writes the sentinel bounds first so
 * skipped or invalid instances are treated as "no override" by the CPU mirror.
 * Parameters: None (uses gl_GlobalInvocationID.x and push constants).
 * Returns: Nothing.
 * Side effects: May mutate instance_meta and always writes shadow_bounds for
 * covered instance slots.
 * Thread safety: Each invocation owns disjoint output elements; no barriers.
 * Performance: One instance per invocation; early-outs avoid unnecessary
 * buffer reads.
 * Limitations: Instances with info.flags low bits unset or no surfaces only
 * publish the invalid sentinel.
 */
void main() {
	uint idx = gl_GlobalInvocationID.x;
	if (idx >= params.count) {
		return;
	}
	// Mark this instance's shadow-bounds slot invalid until world bounds are
	// produced below; the CPU mirror treats the sentinel as "no override".
	uint sb = idx * 6u;
	shadow_bounds.data[sb + 0u] = 1.0e30;
	shadow_bounds.data[sb + 1u] = 1.0e30;
	shadow_bounds.data[sb + 2u] = 1.0e30;
	shadow_bounds.data[sb + 3u] = -1.0e30;
	shadow_bounds.data[sb + 4u] = -1.0e30;
	shadow_bounds.data[sb + 5u] = -1.0e30;
	InstanceAabbInfo info = instance_aabb_info.data[idx];
	if ((info.flags & 3u) == 0u || info.surface_count == 0u) {
		return;
	}
	InstanceMeta im = instance_meta.data[idx];
	if ((info.flags & 2u) != 0u) {
		apply_attachment_override(idx, im);
	}

	vec3 local_min;
	vec3 local_max;
	if (!compute_local_bounds(info, local_min, local_max)) {
		return;
	}

	im.aabb_min[0] = local_min.x;
	im.aabb_min[1] = local_min.y;
	im.aabb_min[2] = local_min.z;
	im.aabb_min[3] = 0.0f;
	im.aabb_max[0] = local_max.x;
	im.aabb_max[1] = local_max.y;
	im.aabb_max[2] = local_max.z;
	im.aabb_max[3] = 0.0f;

	vec3 world_min;
	vec3 world_max;
	compute_world_aabb(local_min, local_max, im.transform, world_min, world_max);
	im.world_aabb_min[0] = world_min.x;
	im.world_aabb_min[1] = world_min.y;
	im.world_aabb_min[2] = world_min.z;
	im.world_aabb_min[3] = 0.0f;
	im.world_aabb_max[0] = world_max.x;
	im.world_aabb_max[1] = world_max.y;
	im.world_aabb_max[2] = world_max.z;
	im.world_aabb_max[3] = 0.0f;
	instance_meta.data[idx] = im;

	// Publish the world bounds for CPU shadow caster culling.
	shadow_bounds.data[sb + 0u] = world_min.x;
	shadow_bounds.data[sb + 1u] = world_min.y;
	shadow_bounds.data[sb + 2u] = world_min.z;
	shadow_bounds.data[sb + 3u] = world_max.x;
	shadow_bounds.data[sb + 4u] = world_max.y;
	shadow_bounds.data[sb + 5u] = world_max.z;
}
