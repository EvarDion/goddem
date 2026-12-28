#[compute]

#version 450

#VERSION_DEFINES

// Per-frame VAT attachment-bone pose pass.
//
// Purpose: Recomputes only BoneAttachment-driven bone global poses from the
// VAT asset at the current clip time, writing them into the skeleton
// global-pose mirror used by the GDR attachment transform path. Batched VAT
// avatars render every frame from the shared VAT timeline; this pass keeps
// their attached props moving at the same cadence even when animation LOD
// skips full skeleton evaluation.
// Bindings: set 0 bindings 0..6 are the shared GPU animation setup buffers
// (instance info, setup ints, setup floats), VAT clip/texel buffers, the
// skeleton global-pose mirror and per-instance current clip times.
// Workgroup: local_size_x = 32; one invocation handles one animation instance
// and iterates only its masked attachment bones.
// Limitations: VAT instances only; masks cover bones 0..63 matching the GPU
// animation skeleton bone cap. Output layout must match gdr_animation.glsl and
// MeshStorage's skeleton_global_buffer.

layout(local_size_x = 32, local_size_y = 1, local_size_z = 1) in;

const uint MAX_BONES = 64u;

/** Mirrors MeshStorage::GdrAnimInstanceInfo (40 bytes). */
struct InstanceInfo {
	uint parent_offset;
	uint track_offset;
	uint pose_offset;
	uint clip_index;
	uint bone_count;
	uint atlas_offset;
	uint bind_pose_offset;
	uint vat_clip_index;
	uint attachment_mask_lo;
	uint attachment_mask_hi;
};

/** Mirrors MeshStorage::GdrVatClipInfo (32 bytes). */
struct VatClipInfo {
	uint texel_offset;
	uint width;
	uint height;
	uint row_offset;
	uint frame_count;
	float sample_rate;
	uint looping;
	uint pad;
};

layout(set = 0, binding = 0, std430) readonly buffer InstanceInfoBuffer {
	InstanceInfo data[];
} instance_info;

layout(set = 0, binding = 1, std430) readonly buffer SetupIntBuffer {
	uint data[];
} setup_ints;

layout(set = 0, binding = 2, std430) readonly buffer SetupFloatBuffer {
	float data[];
} setup_floats;

layout(set = 0, binding = 3, std430) readonly buffer VatClipBuffer {
	VatClipInfo data[];
} vat_clips;

layout(set = 0, binding = 4, std430) readonly buffer VatTexelBuffer {
	float data[];
} vat_texels;

layout(set = 0, binding = 5, std430) buffer SkeletonGlobalBuffer {
	float data[];
} skeleton_global;

layout(set = 0, binding = 6, std430) readonly buffer AttachmentTimeBuffer {
	float data[];
} attachment_times;

layout(push_constant, std430) uniform Params {
	uint count;
	uint pad0;
	uint pad1;
	uint pad2;
} params;

/** Returns one VAT animation texel as vec4 from the flat float buffer. */
vec4 vat_texel(VatClipInfo p_clip, uint p_x, uint p_y) {
	uint base = p_clip.texel_offset + (p_y * p_clip.width + p_x) * 4u;
	return vec4(vat_texels.data[base + 0u], vat_texels.data[base + 1u],
			vat_texels.data[base + 2u], vat_texels.data[base + 3u]);
}

/** Resolves VAT frame rows and interpolation alpha for one clip time. */
void vat_frame_and_alpha(VatClipInfo p_clip, float p_time, out uint r_row0, out uint r_row1, out float r_alpha) {
	float frame_count = float(p_clip.frame_count);
	float position = p_time * p_clip.sample_rate;
	if (p_clip.looping != 0u) {
		position = position - floor(position / frame_count) * frame_count;
		uint index0 = uint(floor(position));
		if (index0 >= p_clip.frame_count) {
			index0 = 0u;
		}
		uint index1 = (index0 + 1u) % p_clip.frame_count;
		r_row0 = p_clip.row_offset + index0;
		r_row1 = p_clip.row_offset + index1;
		r_alpha = position - floor(position);
		return;
	}
	position = clamp(position, 0.0, frame_count - 1.0);
	uint index0 = uint(floor(position));
	uint index1 = min(index0 + 1u, p_clip.frame_count - 1u);
	r_row0 = p_clip.row_offset + index0;
	r_row1 = p_clip.row_offset + index1;
	r_alpha = position - floor(position);
}

/** Samples one bone's reference-relative delta from the VAT texture. */
void vat_sample_delta(VatClipInfo p_clip, uint p_row0, uint p_row1, float p_alpha, uint p_bone,
		out vec4 r_delta_rot, out vec3 r_delta_pos, out float r_delta_scale) {
	uint base_x = p_bone * 2u;
	vec4 quat0 = vat_texel(p_clip, base_x, p_row0);
	vec4 quat1 = vat_texel(p_clip, base_x, p_row1);
	if (dot(quat0, quat1) < 0.0) {
		quat1 = -quat1;
	}
	r_delta_rot = normalize(mix(quat0, quat1, p_alpha));
	vec4 trs0 = vat_texel(p_clip, base_x + 1u, p_row0);
	vec4 trs1 = vat_texel(p_clip, base_x + 1u, p_row1);
	vec4 trs = mix(trs0, trs1, p_alpha);
	r_delta_pos = trs.xyz;
	r_delta_scale = trs.w;
}

/** Multiplies two XYZW quaternions in the VAT/Godot local rotation convention. */
vec4 vat_quat_multiply(vec4 a, vec4 b) {
	return vec4(
			a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
			a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
			a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
			a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z);
}

/** Composes two affine rows (same operand order as gdr_animation.glsl). */
void compose_affine(const float p_a[12], const float p_b[12], out float r_out[12]) {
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

/** Builds a local affine using Skeleton3D's quaternion basis rule. */
void build_local_affine(vec3 p_pos, vec4 p_quat, vec3 p_scale, out float r_out[12]) {
	float qx = p_quat.x;
	float qy = p_quat.y;
	float qz = p_quat.z;
	float qw = p_quat.w;
	float d = qx * qx + qy * qy + qz * qz + qw * qw;
	float quat_scale = 2.0 / d;
	float xs = qx * quat_scale;
	float ys = qy * quat_scale;
	float zs = qz * quat_scale;
	float wx = qw * xs;
	float wy = qw * ys;
	float wz = qw * zs;
	float xx = qx * xs;
	float xy = qx * ys;
	float xz = qx * zs;
	float yy = qy * ys;
	float yz = qy * zs;
	float zz = qz * zs;
	r_out[0] = (1.0 - (yy + zz)) * p_scale.x;
	r_out[1] = (xy - wz) * p_scale.y;
	r_out[2] = (xz + wy) * p_scale.z;
	r_out[3] = p_pos.x;
	r_out[4] = (xy + wz) * p_scale.x;
	r_out[5] = (1.0 - (xx + zz)) * p_scale.y;
	r_out[6] = (yz - wx) * p_scale.z;
	r_out[7] = p_pos.y;
	r_out[8] = (xz - wy) * p_scale.x;
	r_out[9] = (yz + wx) * p_scale.y;
	r_out[10] = (1.0 - (xx + yy)) * p_scale.z;
	r_out[11] = p_pos.z;
}

/** Computes one bone's global affine at the VAT clip time. */
void compute_bone_global(InstanceInfo p_info, VatClipInfo p_clip, uint p_row0, uint p_row1, float p_alpha,
		uint p_bone, out float r_global[12]) {
	uint chain[MAX_BONES];
	uint chain_len = 0u;
	int current = int(p_bone);
	while (current >= 0 && chain_len < MAX_BONES) {
		chain[chain_len++] = uint(current);
		current = int(setup_ints.data[p_info.parent_offset + uint(current)]);
	}
	bool has_global = false;
	for (int c = int(chain_len) - 1; c >= 0; c--) {
		uint bone = chain[c];
		uint pose_base = p_info.pose_offset + bone * 10u;
		vec3 init_pos = vec3(setup_floats.data[pose_base + 0u], setup_floats.data[pose_base + 1u], setup_floats.data[pose_base + 2u]);
		vec4 init_rot = vec4(setup_floats.data[pose_base + 3u], setup_floats.data[pose_base + 4u], setup_floats.data[pose_base + 5u], setup_floats.data[pose_base + 6u]);
		vec3 init_scale = vec3(setup_floats.data[pose_base + 7u], setup_floats.data[pose_base + 8u], setup_floats.data[pose_base + 9u]);
		vec4 delta_rot;
		vec3 delta_pos;
		float delta_scale;
		vat_sample_delta(p_clip, p_row0, p_row1, p_alpha, bone, delta_rot, delta_pos, delta_scale);
		vec4 animated_rot = normalize(vat_quat_multiply(init_rot, delta_rot));
		vec3 animated_pos = init_pos + delta_pos;
		vec3 animated_scale = init_scale * delta_scale;
		float local_rows[12];
		build_local_affine(animated_pos, animated_rot, animated_scale, local_rows);
		if (!has_global) {
			for (uint i = 0u; i < 12u; i++) {
				r_global[i] = local_rows[i];
			}
			has_global = true;
		} else {
			float next_rows[12];
			compose_affine(r_global, local_rows, next_rows);
			for (uint i = 0u; i < 12u; i++) {
				r_global[i] = next_rows[i];
			}
		}
	}
	if (!has_global) {
		for (uint i = 0u; i < 12u; i++) {
			r_global[i] = 0.0;
		}
	}
}

/**
 * Updates attachment bones for the animation instance assigned to this
 * invocation.
 */
void main() {
	uint instance_index = gl_GlobalInvocationID.x;
	if (instance_index >= params.count) {
		return;
	}
	InstanceInfo info = instance_info.data[instance_index];
	if ((info.attachment_mask_lo == 0u && info.attachment_mask_hi == 0u) || info.vat_clip_index == 0xFFFFFFFFu) {
		return;
	}
	VatClipInfo clip = vat_clips.data[info.vat_clip_index];
	uint row0;
	uint row1;
	float alpha;
	vat_frame_and_alpha(clip, attachment_times.data[instance_index], row0, row1, alpha);
	uint bone_count = min(info.bone_count, 64u);
	for (uint bone = 0u; bone < bone_count; bone++) {
		bool masked = bone < 32u ? ((info.attachment_mask_lo >> bone) & 1u) != 0u : ((info.attachment_mask_hi >> (bone - 32u)) & 1u) != 0u;
		if (!masked) {
			continue;
		}
		float global_rows[12];
		compute_bone_global(info, clip, row0, row1, alpha, bone, global_rows);
		uint base = info.atlas_offset * 4u + bone * 12u;
		for (uint i = 0u; i < 12u; i++) {
			skeleton_global.data[base + i] = global_rows[i];
		}
	}
}
