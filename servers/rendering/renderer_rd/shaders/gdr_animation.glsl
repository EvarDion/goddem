#[compute]

#version 450

#VERSION_DEFINES

// GPU skeletal animation evaluation pass (GDR animation).
//
// Purpose: Evaluates clip tracks on the GPU and writes per-instance skin
// matrices (and a parallel global-pose mirror for BoneAttachment props) into
// the skeleton atlas. Work is linear per bone: one work group per batch item,
// one invocation per bone; bones are transformed in three phases separated by
// a shared-memory barrier (local FK, global compose, bind-pose skin compose).
// Bindings: set 0 bindings 0..5 are read buffers (instance info, setup
// ints/floats, clip info/headers/keys), 6 is the batch item list, 7 is the
// write-only skin atlas, 8 is the write-only global-pose mirror.
// Thread safety: All inter-bone communication goes through shared local_affine
// and the work-group barrier; no cross-group synchronization is used.
// Performance: Fixed-size stack/shared arrays (MAX_BONES <= 64), no atomics,
// binary search per track segment, no dynamic allocation.
// Limitations: Supports linear position/scale keys and linear slerp rotation
// keys only; clip builder must reject unsupported interpolation modes. The
// atlas/global layout must match Skeleton3D and render_forward_clustered's
// GDR helpers.

layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;

const uint MAX_BONES = 64u; // Hard limit for per-work-group shared FK scratch.
const uint KEY_STRIDE = 5u;
const uint KIND_POSITION = 0u;
const uint KIND_ROTATION = 1u;
const uint KIND_SCALE = 2u;
const float CMP_EPSILON = 0.00001;

/**
 * Per-instance animation layout offsets (setup buffers and atlas slot).
 * Parameters: parent_offset - setup_ints offset of the per-bone parent table;
 * track_offset - setup_ints offset of [pos, rot, scale] track ids per bone;
 * pose_offset - setup_floats offset of the 10-float initial TRS pose per bone;
 * clip_index - index into clip_info; bone_count - active bones in this
 * instance; atlas_offset - atlas/base offset (in 4-float vectors) of the skin
 * and global pose slots (12 floats per bone); bind_pose_offset - setup_floats
 * offset of the 12-float bind-pose inverse per bone; pad2 - struct alignment.
 */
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

/**
 * Per-clip storage offsets in the shared clip buffers.
 * Parameters: header_offset - clip_headers offset of 4-uints per track;
 * key_offset - clip_keys base offset of all tracks; track_count - number of
 * tracks in the clip; pad - struct alignment.
 */
struct ClipInfo {
	uint header_offset;
	uint key_offset;
	uint track_count;
	uint pad;
};

/**
 * One GPU animation batch entry (one work group per item).
 * Parameters: instance_index - index into instance_info; output_offset -
 * reserved output slot (layout-compatible debug/inspection field); time -
 * clip sample time in seconds; pad - struct alignment.
 */
struct BatchItem {
	uint instance_index;
	uint output_offset;
	float time;
	uint pad;
};

/** Per-baked-clip layout in the VAT asset buffers. */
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

layout(set = 0, binding = 3, std430) readonly buffer ClipInfoBuffer {
	ClipInfo data[];
} clip_info;

layout(set = 0, binding = 4, std430) readonly buffer ClipHeaderBuffer {
	uint data[];
} clip_headers;

layout(set = 0, binding = 5, std430) readonly buffer ClipKeyBuffer {
	float data[];
} clip_keys;

layout(set = 0, binding = 6, std430) readonly buffer BatchItemBuffer {
	BatchItem data[];
} batch_items;

layout(set = 0, binding = 7, std430) buffer SkeletonAtlasBuffer {
	float data[];
} skeleton_atlas;

layout(set = 0, binding = 8, std430) buffer SkeletonGlobalBuffer {
	float data[];
} skeleton_global;

layout(set = 0, binding = 9, std430) readonly buffer VatClipBuffer {
	VatClipInfo data[];
} vat_clips;

layout(set = 0, binding = 10, std430) readonly buffer VatTexelBuffer {
	float data[];
} vat_texels;


shared float local_affine[MAX_BONES * 12u];

/**
 * Returns the key time stored in the global key buffer.
 *
 * Purpose: Small accessor shared by segment search and interpolation.
 * Parameters: p_key_base - global float offset of the track's first key;
 * p_index - key index.
 * Returns: Key time in seconds.
 * Side effects: None.
 * Thread safety: Read-only storage buffer access.
 * Performance: One buffer read.
 * Limitations: Caller must ensure p_index is in range.
 */
float key_time(uint p_key_base, uint p_index) {
	return clip_keys.data[p_key_base + p_index * KEY_STRIDE];
}

/**
 * Reads one key component from the global key buffer.
 *
 * Purpose: Small accessor for key value components.
 * Parameters: p_key_base - global float offset of the track's first key;
 * p_index - key index; p_component - 1..4 component slot.
 * Returns: Component value.
 * Side effects: None.
 * Thread safety: Read-only storage buffer access.
 * Performance: One buffer read.
 * Limitations: Caller must ensure indices are in range.
 */
float key_component(uint p_key_base, uint p_index, uint p_component) {
	return clip_keys.data[p_key_base + p_index * KEY_STRIDE + p_component];
}

/**
 * Finds the linear interpolation pair for a track at the given time.
 *
 * Purpose: Mirrors the CPU linear track search for keys covering the clip
 * range: returns the bracketing pair (or clamps to the first/last key).
 * Parameters: p_key_base - global key offset; p_key_count - number of keys;
 * p_time - clip time; r_index0 / r_index1 - output key indices;
 * r_weight - interpolation weight in [0, 1].
 * Returns: Nothing; writes output parameters.
 * Side effects: None.
 * Thread safety: Read-only.
 * Performance: Binary search over the track key count.
 * Limitations: Requires p_key_count >= 2 and ascending key times.
 */
void find_key_pair(uint p_key_base, uint p_key_count, float p_time, out uint r_index0, out uint r_index1, out float r_weight) {
	uint lo = 0u;
	uint hi = p_key_count - 1u;
	float first_time = key_time(p_key_base, 0u);
	float last_time = key_time(p_key_base, hi);
	if (p_time <= first_time) {
		r_index0 = 0u;
		r_index1 = 0u;
		r_weight = 0.0;
		return;
	}
	if (p_time >= last_time) {
		r_index0 = hi;
		r_index1 = hi;
		r_weight = 0.0;
		return;
	}
	while (lo + 1u < hi) {
		uint mid = (lo + hi) >> 1u;
		if (key_time(p_key_base, mid) <= p_time) {
			lo = mid;
		} else {
			hi = mid;
		}
	}
	r_index0 = lo;
	r_index1 = hi;
	float t0 = key_time(p_key_base, lo);
	float t1 = key_time(p_key_base, hi);
	float delta = t1 - t0;
	r_weight = abs(delta) < CMP_EPSILON ? 0.0 : (p_time - t0) / delta;
}

/**
 * Samples a Vector3 track at the given time.
 *
 * Purpose: Linear position/scale sampling matching CPU Vector3::lerp().
 * Parameters: p_key_base - global key offset; p_key_count - key count;
 * p_time - clip time; p_init - initial value used when the track is absent.
 * Returns: Sampled value.
 * Side effects: None.
 * Thread safety: Read-only.
 * Performance: One binary search and a few buffer reads.
 * Limitations: Requires linear keys; key count 0 returns p_init.
 */
vec3 sample_vec3(uint p_key_base, uint p_key_count, float p_time, vec3 p_init) {
	if (p_key_count == 0u) {
		return p_init;
	}
	if (p_key_count == 1u) {
		return vec3(key_component(p_key_base, 0u, 1u), key_component(p_key_base, 0u, 2u), key_component(p_key_base, 0u, 3u));
	}
	uint i0;
	uint i1;
	float w;
	find_key_pair(p_key_base, p_key_count, p_time, i0, i1, w);
	if (i0 == i1) {
		return vec3(key_component(p_key_base, i0, 1u), key_component(p_key_base, i0, 2u), key_component(p_key_base, i0, 3u));
	}
	vec3 a = vec3(key_component(p_key_base, i0, 1u), key_component(p_key_base, i0, 2u), key_component(p_key_base, i0, 3u));
	vec3 b = vec3(key_component(p_key_base, i1, 1u), key_component(p_key_base, i1, 2u), key_component(p_key_base, i1, 3u));

	return a + (b - a) * w;
}

/**
 * Samples a Quaternion track at the given time using CPU slerp semantics.
 *
 * Purpose: Reproduces Animation::_interpolate(Quaternion) / Quaternion::slerp()
 * for linear rotation tracks.
 * Parameters: p_key_base - global key offset; p_key_count - key count;
 * p_time - clip time; p_init - initial quaternion when the track is absent.
 * Returns: Sampled quaternion (not yet normalized; caller normalizes).
 * Side effects: None.
 * Thread safety: Read-only.
 * Performance: One binary search plus trigonometric slerp.
 * Limitations: Requires linear keys; key count 0 returns p_init.
 */
vec4 sample_quat(uint p_key_base, uint p_key_count, float p_time, vec4 p_init) {
	if (p_key_count == 0u) {
		return p_init;
	}
	if (p_key_count == 1u) {
		return vec4(key_component(p_key_base, 0u, 1u), key_component(p_key_base, 0u, 2u), key_component(p_key_base, 0u, 3u), key_component(p_key_base, 0u, 4u));
	}
	uint i0;
	uint i1;
	float w;
	find_key_pair(p_key_base, p_key_count, p_time, i0, i1, w);
	if (i0 == i1) {
		return vec4(key_component(p_key_base, i0, 1u), key_component(p_key_base, i0, 2u), key_component(p_key_base, i0, 3u), key_component(p_key_base, i0, 4u));
	}
	vec4 a = vec4(key_component(p_key_base, i0, 1u), key_component(p_key_base, i0, 2u), key_component(p_key_base, i0, 3u), key_component(p_key_base, i0, 4u));
	vec4 b = vec4(key_component(p_key_base, i1, 1u), key_component(p_key_base, i1, 2u), key_component(p_key_base, i1, 3u), key_component(p_key_base, i1, 4u));
	float cosom = dot(a, b);
	vec4 to1;
	if (cosom < 0.0) {
		cosom = -cosom;
		to1 = -b;
	} else {
		to1 = b;
	}
	float scale0;
	float scale1;
	if ((1.0 - cosom) > CMP_EPSILON) {
		float omega = acos(cosom);
		float sinom = sin(omega);
		scale0 = sin((1.0 - w) * omega) / sinom;
		scale1 = sin(w * omega) / sinom;
	} else {
		scale0 = 1.0 - w;
		scale1 = w;
	}
	return scale0 * a + scale1 * to1;
}

/**
 * Reads a track header and samples the track for one component.
 *
 * Purpose: Encapsulates track lookup, kind validation and fallback to the
 * initial pose component when the track index is -1.
 * Parameters: p_clip - clip descriptor; p_track_id - animation track index or
 * -1; p_time - clip time; p_init - initial component value; p_expected_kind -
 * expected track kind; r_key_base / r_key_count - resolved key storage.
 * Returns: True when a keyed track was resolved; false when p_init applies.
 * Side effects: None.
 * Thread safety: Read-only.
 * Performance: Two header reads.
 * Limitations: Invalid kind falls back to p_init (CPU parity would not use
 * mismatched track types; clip builder rejects non-transform tracks).
 */
bool resolve_track(ClipInfo p_clip, int p_track_id, uint p_expected_kind, out uint r_key_base, out uint r_key_count) {
	if (p_track_id < 0 || uint(p_track_id) >= p_clip.track_count) {
		return false;
	}
	uint header_index = p_clip.header_offset + uint(p_track_id) * 4u;
	uint kind = clip_headers.data[header_index + 0u];
	if (kind != p_expected_kind) {
		return false;
	}
	uint relative_key_offset = clip_headers.data[header_index + 1u];
	r_key_count = clip_headers.data[header_index + 2u];
	r_key_base = p_clip.key_offset + relative_key_offset;
	return r_key_count > 0u;
}

/**
 * Composes two affine rows and stores the result in local variables.
 *
 * Purpose: Replicates Skeleton3D::_skeleton_compose_affine() operand order
 * for exact CPU/GPU parity during FK.
 * Parameters: p_a - parent affine (12 floats, rows m00..tz); p_b - local
 * affine (12 floats); r_out - composed affine (12 floats).
 * Returns: Nothing; writes r_out.
 * Side effects: None.
 * Thread safety: Thread-local arrays.
 * Performance: 36 multiplies/adds in the same order as the CPU helper.
 * Limitations: Fixed 3x4 affine layout shared with Skeleton3D.
 */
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

/**
 * Builds the local affine from a pose using Skeleton3D's quaternion basis rule.
 *
 * Purpose: Replicates Skeleton3D::_force_update_bone_children_transforms()
 * local affine construction (normalized quaternion, 2/d scale, row-major
 * basis scaled by pose scale, translation = position).
 * Parameters: p_pos / p_quat / p_scale - local pose components; r_out - local
 * affine (12 floats).
 * Returns: Nothing; writes r_out.
 * Side effects: None.
 * Thread safety: Thread-local arrays.
 * Performance: Same operation count as the CPU fast path.
 * Limitations: Assumes p_quat has non-zero length.
 */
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

/** Returns one VAT animation texel as vec4 from the flat float buffer. */
vec4 vat_texel(VatClipInfo p_clip, uint p_x, uint p_y) {
	uint base = p_clip.texel_offset + (p_y * p_clip.width + p_x) * 4u;
	return vec4(vat_texels.data[base + 0u], vat_texels.data[base + 1u],
			vat_texels.data[base + 2u], vat_texels.data[base + 3u]);
}

/** Resolves the two VAT frame rows and linear alpha for one clip time. */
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

/**
 * Entry point: evaluates the animation batch item assigned to this work group.
 *
 * Purpose: Phase 1 samples position/rotation/scale tracks and builds each
 * bone's local affine in shared memory; all invocations then hit a barrier.
 * Phase 2 walks each bone's parent chain in shared memory to compose the
 * global pose, multiplies by the bind pose, and writes the skin matrix plus
 * the global-pose mirror to the atlas buffers.
 * Parameters: None (uses gl_WorkGroupID.x, gl_LocalInvocationID.x and buffers).
 * Returns: Nothing; inactive invocations exit after the barrier.
 * Side effects: Writes skeleton_atlas and skeleton_global slots for this
 * work group's instance.
 * Thread safety: Shared local_affine is written before the single barrier and
 * read strictly after it; each invocation writes disjoint atlas entries.
 * Performance: O(bones * (track search + parent chain depth)); static arrays.
 * Limitations: Chains longer than MAX_BONES saturate; bone_count must not
 * exceed MAX_BONES (enforced by the CPU clip builder).
 */
void main() {
	uint bone = gl_LocalInvocationID.x;
	BatchItem item = batch_items.data[gl_WorkGroupID.x];
	InstanceInfo info = instance_info.data[item.instance_index];
	ClipInfo clip = clip_info.data[info.clip_index];
	bool bone_active = bone < info.bone_count;

	if (bone_active) {
		uint pose_base = info.pose_offset + bone * 10u;
		vec3 init_pos = vec3(setup_floats.data[pose_base + 0u], setup_floats.data[pose_base + 1u], setup_floats.data[pose_base + 2u]);
		vec4 init_rot = vec4(setup_floats.data[pose_base + 3u], setup_floats.data[pose_base + 4u], setup_floats.data[pose_base + 5u], setup_floats.data[pose_base + 6u]);
		vec3 init_scale = vec3(setup_floats.data[pose_base + 7u], setup_floats.data[pose_base + 8u], setup_floats.data[pose_base + 9u]);

		if (info.vat_clip_index != 0xFFFFFFFFu) {
			VatClipInfo vat_clip = vat_clips.data[info.vat_clip_index];
			uint row0;
			uint row1;
			float alpha;
			vat_frame_and_alpha(vat_clip, item.time, row0, row1, alpha);
			vec4 delta_rot;
			vec3 delta_pos;
			float delta_scale;
			vat_sample_delta(vat_clip, row0, row1, alpha, bone, delta_rot, delta_pos, delta_scale);
			vec4 animated_rot = normalize(vat_quat_multiply(init_rot, delta_rot));
			vec3 animated_pos = init_pos + delta_pos;
			vec3 animated_scale = init_scale * delta_scale;
			float local_rows[12];
			build_local_affine(animated_pos, animated_rot, animated_scale, local_rows);
			for (uint i = 0u; i < 12u; i++) {
				local_affine[bone * 12u + i] = local_rows[i];
			}
		} else {
			uint track_base = info.track_offset + bone * 3u;
			int pos_track = int(setup_ints.data[track_base + 0u]);
			int rot_track = int(setup_ints.data[track_base + 1u]);
			int scale_track = int(setup_ints.data[track_base + 2u]);

			vec3 pos = init_pos;
			uint key_base;
			uint key_count;
			if (resolve_track(clip, pos_track, KIND_POSITION, key_base, key_count)) {
				vec3 sampled = sample_vec3(key_base, key_count, item.time, init_pos);
				pos = init_pos + (sampled - init_pos);
			}

			vec4 rot = init_rot;
			if (resolve_track(clip, rot_track, KIND_ROTATION, key_base, key_count)) {
				vec4 sampled = sample_quat(key_base, key_count, item.time, init_rot);
				float len = sqrt(sampled.x * sampled.x + sampled.y * sampled.y + sampled.z * sampled.z + sampled.w * sampled.w);
				float inv_len = 1.0 / len;
				rot = sampled * inv_len;
			}

			vec3 scale = init_scale;
			if (resolve_track(clip, scale_track, KIND_SCALE, key_base, key_count)) {
				vec3 sampled = sample_vec3(key_base, key_count, item.time, init_scale);
				scale = init_scale + (sampled - init_scale);
			}

			float local_rows[12];
			build_local_affine(pos, rot, scale, local_rows);
			for (uint i = 0u; i < 12u; i++) {
				local_affine[bone * 12u + i] = local_rows[i];
			}
		}
	}
	barrier();
	if (!bone_active) {
		return;
	}

	uint chain[MAX_BONES];
	uint chain_len = 0u;
	int current = int(bone);
	uint parent_base = info.parent_offset;
	while (current >= 0 && chain_len < MAX_BONES) {
		chain[chain_len++] = uint(current);
		current = int(setup_ints.data[parent_base + uint(current)]);
	}

	float global_rows[12];
	if (chain_len == 0u) {
		for (uint i = 0u; i < 12u; i++) {
			global_rows[i] = local_affine[bone * 12u + i];
		}
	} else {
		uint root = chain[chain_len - 1u];
		for (uint i = 0u; i < 12u; i++) {
			global_rows[i] = local_affine[root * 12u + i];
		}
		for (uint c = chain_len - 1u; c > 0u; c--) {
			uint child = chain[c - 1u];
			float next_rows[12];
			float child_local[12];
			for (uint i = 0u; i < 12u; i++) {
				child_local[i] = local_affine[child * 12u + i];
			}
			compose_affine(global_rows, child_local, next_rows);
			for (uint i = 0u; i < 12u; i++) {
				global_rows[i] = next_rows[i];
			}
		}
	}

	float bind_rows[12];
	uint bind_base = info.bind_pose_offset + bone * 12u;
	for (uint i = 0u; i < 12u; i++) {
		bind_rows[i] = setup_floats.data[bind_base + i];
	}
	float skin_rows[12];
	compose_affine(global_rows, bind_rows, skin_rows);
	uint atlas_base = info.atlas_offset * 4u + bone * 12u;
	for (uint i = 0u; i < 12u; i++) {
		skeleton_atlas.data[atlas_base + i] = skin_rows[i];
		// Parallel GPU-only global-pose mirror for BoneAttachment prop
		// transforms (GPU attachment path in instance prep/AABB compute).
		skeleton_global.data[atlas_base + i] = global_rows[i];
	}
}
