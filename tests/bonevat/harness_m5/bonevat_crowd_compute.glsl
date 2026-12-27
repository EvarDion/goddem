#version 450

// Goddem Bone VAT Milestone 3 crowd/shared-pose compute pass.
//
// One workgroup reconstructs one unique animation pose in a batched dispatch.
// Each pose references a skeleton setup slot (reference pose + inverse binds)
// and a clip/time; multiple skeletons share the same animation texture asset
// because the animation stores only reference-relative deltas. Workgroup x =
// pose_id; palette image height is pose capacity and row pose_id holds the
// reconstructed skin palette (3 affine rows per bone).
//
// Layouts:
//   SkeletonInfo (16 bytes): ref_offset, parent_offset, bind_offset, bone_count
//     Offsets are in bone units into the unified BoneRef/parent/inverse-bind arrays.
//   PoseItem (16 bytes): clip_index(u), time(f), sample_rate(f), skeleton_index(u)
//   ClipInfo (16 bytes): row_offset(u), frame_count(u), looping(u), pad(u)
//   palette_img RGBA32F: width = max_bone_count * 3, height = pose capacity;
//     texel (bone*3 + row, pose_id) is affine row 0..2 (xyz, translation).

layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;

const uint MAX_BONES = 64u;

struct SkeletonInfo {
	uint ref_offset;
	uint parent_offset;
	uint bind_offset;
	uint bone_count;
};

struct BoneRef {
	vec4 rest_pos;
	vec4 rest_rot;
	vec4 rest_scale;
};

struct ClipInfo {
	uint row_offset;
	uint frame_count;
	uint looping;
	uint pad;
};

struct PoseItem {
	uint clip_index;
	float time;
	float sample_rate;
	uint skeleton_index;
};

layout(set = 0, binding = 0) uniform sampler2D anim_tex;

layout(set = 0, binding = 1, std430) readonly buffer SkeletonInfos {
	SkeletonInfo infos[];
} skeletons;

layout(set = 0, binding = 2, std430) readonly buffer SkeletonRef {
	BoneRef bones[];
} skeleton;

layout(set = 0, binding = 3, std430) readonly buffer Parents {
	int parents[];
} parents_buf;

layout(set = 0, binding = 4, std430) readonly buffer InverseBind {
	vec4 rows[];
} inverse_bind;

layout(set = 0, binding = 5, std430) readonly buffer Clips {
	ClipInfo clips[];
} clips_buf;

layout(set = 0, binding = 6, std430) readonly buffer Poses {
	PoseItem poses[];
} poses_buf;

layout(rgba32f, set = 0, binding = 7) uniform writeonly image2D palette_img;

shared float local_affine[MAX_BONES * 12u];

vec4 quat_multiply(vec4 a, vec4 b) {
	return vec4(
		a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
		a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
		a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
		a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z);
}

void frame_and_alpha(ClipInfo clip, float time, float sample_rate, out int row0, out int row1, out float alpha) {
	float frame_count = float(clip.frame_count);
	float position = time * sample_rate;
	if (clip.looping != 0u) {
		position = position - floor(position / frame_count) * frame_count;
		uint index0 = uint(floor(position));
		if (index0 >= clip.frame_count) {
			index0 = 0u;
		}
		uint index1 = (index0 + 1u) % clip.frame_count;
		row0 = int(clip.row_offset + index0);
		row1 = int(clip.row_offset + index1);
		alpha = position - floor(position);
	} else {
		position = clamp(position, 0.0, frame_count - 1.0);
		uint index0 = uint(floor(position));
		uint index1 = min(index0 + 1u, clip.frame_count - 1u);
		row0 = int(clip.row_offset + index0);
		row1 = int(clip.row_offset + index1);
		alpha = position - floor(position);
	}
}

void sample_delta(int row0, int row1, float alpha, uint bone, out vec4 delta_rot, out vec3 delta_pos, out float delta_scale) {
	int base_x = int(bone * 2u);
	vec4 quat0 = texelFetch(anim_tex, ivec2(base_x, row0), 0);
	vec4 quat1 = texelFetch(anim_tex, ivec2(base_x, row1), 0);
	if (dot(quat0, quat1) < 0.0) {
		quat1 = -quat1;
	}
	delta_rot = normalize(mix(quat0, quat1, alpha));
	vec4 trs0 = texelFetch(anim_tex, ivec2(base_x + 1, row0), 0);
	vec4 trs1 = texelFetch(anim_tex, ivec2(base_x + 1, row1), 0);
	vec4 trs = mix(trs0, trs1, alpha);
	delta_pos = trs.xyz;
	delta_scale = trs.w;
}

void build_local_rows(vec3 pos, vec4 quat, vec3 scale, out float rows[12]) {
	float qx = quat.x;
	float qy = quat.y;
	float qz = quat.z;
	float qw = quat.w;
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
	rows[0] = (1.0 - (yy + zz)) * scale.x;
	rows[1] = (xy - wz) * scale.y;
	rows[2] = (xz + wy) * scale.z;
	rows[3] = pos.x;
	rows[4] = (xy + wz) * scale.x;
	rows[5] = (1.0 - (xx + zz)) * scale.y;
	rows[6] = (yz - wx) * scale.z;
	rows[7] = pos.y;
	rows[8] = (xz - wy) * scale.x;
	rows[9] = (yz + wx) * scale.y;
	rows[10] = (1.0 - (xx + yy)) * scale.z;
	rows[11] = pos.z;
}

void compose_affine(const float a[12], const float b[12], out float result[12]) {
	result[0] = (a[0] * b[0] + a[1] * b[4]) + a[2] * b[8];
	result[1] = (a[0] * b[1] + a[1] * b[5]) + a[2] * b[9];
	result[2] = (a[0] * b[2] + a[1] * b[6]) + a[2] * b[10];
	result[3] = ((a[0] * b[3] + a[1] * b[7]) + a[2] * b[11]) + a[3];
	result[4] = (a[4] * b[0] + a[5] * b[4]) + a[6] * b[8];
	result[5] = (a[4] * b[1] + a[5] * b[5]) + a[6] * b[9];
	result[6] = (a[4] * b[2] + a[5] * b[6]) + a[6] * b[10];
	result[7] = ((a[4] * b[3] + a[5] * b[7]) + a[6] * b[11]) + a[7];
	result[8] = (a[8] * b[0] + a[9] * b[4]) + a[10] * b[8];
	result[9] = (a[8] * b[1] + a[9] * b[5]) + a[10] * b[9];
	result[10] = (a[8] * b[2] + a[9] * b[6]) + a[10] * b[10];
	result[11] = ((a[8] * b[3] + a[9] * b[7]) + a[10] * b[11]) + a[11];
}

void main() {
	uint pose_index = gl_WorkGroupID.x;
	uint bone = gl_LocalInvocationID.x;
	PoseItem pose = poses_buf.poses[pose_index];
	ClipInfo clip = clips_buf.clips[pose.clip_index];
	SkeletonInfo info = skeletons.infos[pose.skeleton_index];
	uint bone_count = info.bone_count;
	bool bone_active = bone < bone_count;

	if (bone_active) {
		BoneRef bone_ref = skeleton.bones[info.ref_offset + bone];
		int row0;
		int row1;
		float alpha;
		frame_and_alpha(clip, pose.time, pose.sample_rate, row0, row1, alpha);
		vec4 delta_rot;
		vec3 delta_pos;
		float delta_scale;
		sample_delta(row0, row1, alpha, bone, delta_rot, delta_pos, delta_scale);
		vec4 animated_rot = normalize(quat_multiply(bone_ref.rest_rot, delta_rot));
		vec3 animated_pos = bone_ref.rest_pos.xyz + delta_pos;
		vec3 animated_scale = bone_ref.rest_scale.xyz * delta_scale;
		float rows[12];
		build_local_rows(animated_pos, animated_rot, animated_scale, rows);
		for (uint i = 0u; i < 12u; i++) {
			local_affine[bone * 12u + i] = rows[i];
		}
	}
	barrier();
	if (!bone_active) {
		return;
	}

	uint chain[MAX_BONES];
	uint chain_length = 0u;
	int current = int(bone);
	while (current >= 0 && chain_length < MAX_BONES) {
		chain[chain_length++] = uint(current);
		current = parents_buf.parents[info.parent_offset + uint(current)];
	}

	float global_rows[12];
	if (chain_length == 0u) {
		for (uint i = 0u; i < 12u; i++) {
			global_rows[i] = local_affine[bone * 12u + i];
		}
	} else {
		uint root = chain[chain_length - 1u];
		for (uint i = 0u; i < 12u; i++) {
			global_rows[i] = local_affine[root * 12u + i];
		}
		for (uint c = chain_length - 1u; c > 0u; c--) {
			uint child = chain[c - 1u];
			float child_local[12];
			float next_rows[12];
			for (uint i = 0u; i < 12u; i++) {
				child_local[i] = local_affine[child * 12u + i];
			}
			compose_affine(global_rows, child_local, next_rows);
			for (uint i = 0u; i < 12u; i++) {
				global_rows[i] = next_rows[i];
			}
		}
	}

	uint bind_base = (info.bind_offset + bone) * 4u;
	float bind_rows[12];
	for (uint i = 0u; i < 3u; i++) {
		vec4 row = inverse_bind.rows[bind_base + i];
		bind_rows[i * 4u + 0u] = row.x;
		bind_rows[i * 4u + 1u] = row.y;
		bind_rows[i * 4u + 2u] = row.z;
		bind_rows[i * 4u + 3u] = row.w;
	}
	float skin_rows[12];
	compose_affine(global_rows, bind_rows, skin_rows);
	int x = int(bone * 3u);
	int y = int(pose_index);
	imageStore(palette_img, ivec2(x + 0, y), vec4(skin_rows[0], skin_rows[1], skin_rows[2], skin_rows[3]));
	imageStore(palette_img, ivec2(x + 1, y), vec4(skin_rows[4], skin_rows[5], skin_rows[6], skin_rows[7]));
	imageStore(palette_img, ivec2(x + 2, y), vec4(skin_rows[8], skin_rows[9], skin_rows[10], skin_rows[11]));
}
