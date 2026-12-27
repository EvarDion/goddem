#version 450

// Goddem Bone VAT Milestone 4 compressed-palette compute pass.
//
// Decodes the compact quantised bitstream (bvat_quantized_v1): 32-bit
// smallest-three quaternion deltas, per-track range-quantised translation and
// scale deltas, constant-track metadata, LSB-first frame bitstream. One
// workgroup (64 invocations) reconstructs one pose into the RGBA32F palette
// image, matching the uncompressed Milestone 2 palette layout.

layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;

const uint MAX_BONES = 64u;
const uint FLAG_ROTATION_CONSTANT = 1u;
const uint FLAG_TRANSLATION_CONSTANT = 2u;
const uint FLAG_SCALE_CONSTANT = 4u;

struct QClip {
	uint data_bit_offset;
	uint frame_bits;
	uint frame_count;
	uint looping;
	uint track_offset;
	uint bone_count;
};

struct QTrack {
	uint bit_offset;
	uint flags;
	uint trans_bits;
	uint scale_bits;
	vec4 rot_const;
	vec4 trans_const;
	vec4 trans_min;
	vec4 trans_max;
	float scale_const;
	float scale_min;
	float scale_max;
	float pad;
};

struct BoneRef {
	vec4 rest_pos;
	vec4 rest_rot;
	vec4 rest_scale;
};

struct PoseItem {
	uint clip_index;
	float time;
	float sample_rate;
	uint pad;
};

layout(set = 0, binding = 0, std430) readonly buffer QuantizedPayload {
	uint words[];
} payload_buf;

layout(set = 0, binding = 1, std430) readonly buffer QClips {
	QClip clips[];
} qclips;

layout(set = 0, binding = 2, std430) readonly buffer QTracks {
	QTrack tracks[];
} qtracks;

layout(set = 0, binding = 3, std430) readonly buffer SkeletonRef {
	BoneRef bones[];
} skeleton;

layout(set = 0, binding = 4, std430) readonly buffer Parents {
	int parents[];
} parents_buf;

layout(set = 0, binding = 5, std430) readonly buffer InverseBind {
	vec4 rows[];
} inverse_bind;

layout(set = 0, binding = 6, std430) readonly buffer Poses {
	PoseItem poses[];
} poses_buf;

layout(rgba32f, set = 0, binding = 7) uniform writeonly image2D palette_img;

shared float local_affine[MAX_BONES * 12u];

uint read_bits(uint bit_pos, uint bit_count) {
	uint word_index = bit_pos >> 5u;
	uint shift = bit_pos & 31u;
	uint value = payload_buf.words[word_index] >> shift;
	if (shift + bit_count > 32u) {
		value |= payload_buf.words[word_index + 1u] << (32u - shift);
	}
	if (bit_count < 32u) {
		value &= (1u << bit_count) - 1u;
	}
	return value;
}

vec4 decode_quaternion(uint code) {
	uint largest = code & 3u;
	const float smallest_three_range = 0.7071067811865476;
	float c0 = (float((code >> 2u) & 1023u) / 1023.0 * 2.0 - 1.0) * smallest_three_range;
	float c1 = (float((code >> 12u) & 1023u) / 1023.0 * 2.0 - 1.0) * smallest_three_range;
	float c2 = (float((code >> 22u) & 1023u) / 1023.0 * 2.0 - 1.0) * smallest_three_range;
	float dropped = sqrt(max(0.0, 1.0 - (c0 * c0 + c1 * c1 + c2 * c2)));
	vec4 q;
	if (largest == 0u) {
		q = vec4(dropped, c0, c1, c2);
	} else if (largest == 1u) {
		q = vec4(c0, dropped, c1, c2);
	} else if (largest == 2u) {
		q = vec4(c0, c1, dropped, c2);
	} else {
		q = vec4(c0, c1, c2, dropped);
	}
	return normalize(q);
}

float dequantize(uint code, float min_value, float max_value, uint bits) {
	float span = max_value - min_value;
	if (span <= 1e-30) {
		return min_value;
	}
	float max_code = float((1u << bits) - 1u);
	return min_value + span * (float(code) / max_code);
}

void frame_and_alpha(QClip clip, float time, float sample_rate, out uint frame0, out uint frame1, out float alpha) {
	float frame_count = float(clip.frame_count);
	float position = time * sample_rate;
	if (clip.looping != 0u) {
		position = position - floor(position / frame_count) * frame_count;
		uint index0 = uint(floor(position));
		if (index0 >= clip.frame_count) {
			index0 = 0u;
		}
		frame0 = index0;
		frame1 = (index0 + 1u) % clip.frame_count;
		alpha = position - floor(position);
	} else {
		position = clamp(position, 0.0, frame_count - 1.0);
		uint index0 = uint(floor(position));
		frame0 = index0;
		frame1 = min(index0 + 1u, clip.frame_count - 1u);
		alpha = position - floor(position);
	}
}

void decode_frame(QClip clip, QTrack track, uint frame_index, out vec4 delta_rot, out vec3 delta_pos, out float delta_scale) {
	uint cursor = clip.data_bit_offset + frame_index * clip.frame_bits + track.bit_offset;
	if ((track.flags & FLAG_ROTATION_CONSTANT) != 0u) {
		delta_rot = normalize(track.rot_const);
	} else {
		uint code = read_bits(cursor, 32u);
		delta_rot = decode_quaternion(code);
		cursor += 32u;
	}
	if ((track.flags & FLAG_TRANSLATION_CONSTANT) != 0u) {
		delta_pos = track.trans_const.xyz;
	} else {
		delta_pos.x = dequantize(read_bits(cursor, track.trans_bits), track.trans_min.x, track.trans_max.x, track.trans_bits);
		cursor += track.trans_bits;
		delta_pos.y = dequantize(read_bits(cursor, track.trans_bits), track.trans_min.y, track.trans_max.y, track.trans_bits);
		cursor += track.trans_bits;
		delta_pos.z = dequantize(read_bits(cursor, track.trans_bits), track.trans_min.z, track.trans_max.z, track.trans_bits);
		cursor += track.trans_bits;
	}
	if ((track.flags & FLAG_SCALE_CONSTANT) != 0u) {
		delta_scale = track.scale_const;
	} else {
		delta_scale = dequantize(read_bits(cursor, track.scale_bits), track.scale_min, track.scale_max, track.scale_bits);
	}
}

void sample_quantized(QClip clip, QTrack track, float time, float sample_rate, uint bone, out vec4 delta_rot, out vec3 delta_pos, out float delta_scale) {
	uint frame0;
	uint frame1;
	float alpha;
	frame_and_alpha(clip, time, sample_rate, frame0, frame1, alpha);
	vec4 rot0;
	vec3 pos0;
	float scale0;
	decode_frame(clip, track, frame0, rot0, pos0, scale0);
	vec4 rot1;
	vec3 pos1;
	float scale1;
	decode_frame(clip, track, frame1, rot1, pos1, scale1);
	if (dot(rot0, rot1) < 0.0) {
		rot1 = -rot1;
	}
	delta_rot = normalize(mix(rot0, rot1, alpha));
	delta_pos = mix(pos0, pos1, alpha);
	delta_scale = mix(scale0, scale1, alpha);
}

vec4 quat_multiply(vec4 a, vec4 b) {
	return vec4(
		a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
		a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
		a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
		a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z);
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
	QClip clip = qclips.clips[pose.clip_index];
	uint bone_count = clip.bone_count;
	bool bone_active = bone < bone_count;

	if (bone_active) {
		QTrack track = qtracks.tracks[clip.track_offset + bone];
		BoneRef bone_ref = skeleton.bones[bone];
		vec4 delta_rot;
		vec3 delta_pos;
		float delta_scale;
		sample_quantized(clip, track, pose.time, pose.sample_rate, bone, delta_rot, delta_pos, delta_scale);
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
		current = parents_buf.parents[current];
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

	uint bind_base = bone * 4u;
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
