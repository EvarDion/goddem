/**************************************************************************/
/*  multimesh_animator_renderer.cpp                                       */
/**************************************************************************/
/* Project Goddem - MultiMeshAnimator population renderer.                */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#include "scene/3d/multimesh_animator_renderer.h"

#include "core/goddem/gdr/gdr.h"
#include "core/io/image.h"
#include "core/math/math_funcs.h"
#include "core/os/os.h"
#include "scene/resources/3d/multimesh_animator_rig.h"
#include "scene/resources/image_texture.h"
#include "servers/rendering/rendering_server.h"

namespace {

constexpr int PHASE_BUCKETS = 64;
constexpr int PALETTE_TEXELS_PER_BONE = 6;
constexpr int PALETTE_SKIN_TEXEL_OFFSET = 3;
constexpr int SKIN_CACHE_TEXELS_PER_VERTEX = 2;
constexpr int SKIN_CACHE_MAX_TEXTURE_WIDTH = 16384;
constexpr int SPATIAL_SHARD_MAX_COUNT = 512;
constexpr int SPATIAL_SHARD_AUTO_TARGET_AXIS_CELLS = 14;
// Spatial shard cell size is configurable through MultiMeshAnimator3D::spatial_shard_cell_size.

uint64_t _spatial_shard_cell_key(const Transform3D &p_transform, float p_cell_size) {
	const float half_cell = p_cell_size * 0.5f;
	const int cell_x = int(Math::floor((p_transform.origin.x + half_cell) / p_cell_size));
	const int cell_z = int(Math::floor((p_transform.origin.z + half_cell) / p_cell_size));
	return (uint64_t(uint32_t(cell_x)) << 32) | uint64_t(uint32_t(cell_z));
}

enum AlphaMode {
	ALPHA_MODE_NONE = 0,
	ALPHA_MODE_BLEND = 1,
	ALPHA_MODE_SCISSOR = 2,
	ALPHA_MODE_DEPTH_PRE_PASS = 3,
};

const char *BATCH_SHADER_TEMPLATE = R"(
shader_type spatial;
render_mode __CULL_MODE____RENDER_MODE_EXTRA__;

uniform sampler2D palette_tex : filter_nearest, repeat_disable;
uniform sampler2D skin_cache_tex : filter_nearest, repeat_disable;
uniform int phase_buckets = 64;
uniform float timeline_time = 0.0;
uniform vec4 albedo_color : source_color = vec4(1.0);
uniform sampler2D albedo_tex : source_color, filter_linear_mipmap, repeat_enable;
uniform bool has_albedo_tex = false;
uniform bool use_vertex_color = false;
uniform bool srgb_vertex_color = false;
uniform float roughness : hint_range(0.0, 1.0) = 0.85;
uniform float metallic : hint_range(0.0, 1.0) = 0.0;
uniform float specular : hint_range(0.0, 1.0) = 0.5;
uniform vec3 emission_color : source_color = vec3(0.0);
uniform sampler2D emission_tex : source_color, filter_linear_mipmap, repeat_enable;
uniform bool has_emission_tex = false;
uniform bool emission_enabled = false;
uniform float emission_energy = 1.0;
uniform sampler2D normal_tex : hint_normal, filter_linear_mipmap, repeat_enable;
uniform bool has_normal_tex = false;
uniform float normal_scale = 1.0;
uniform float alpha_scissor_threshold = 0.5;
uniform vec3 uv1_scale = vec3(1.0);
uniform vec3 uv1_offset = vec3(0.0);
uniform int attachment_bone = 0;
uniform vec4 attachment_row0 = vec4(1.0, 0.0, 0.0, 0.0);
uniform vec4 attachment_row1 = vec4(0.0, 1.0, 0.0, 0.0);
uniform vec4 attachment_row2 = vec4(0.0, 0.0, 1.0, 0.0);
uniform bool lod_debug_tint_enabled = false;
uniform vec3 lod_debug_color_0 = vec3(1.0, 0.15, 0.15);
uniform vec3 lod_debug_color_1 = vec3(0.15, 0.9, 0.3);
uniform vec3 lod_debug_color_2 = vec3(0.2, 0.4, 1.0);
uniform vec3 lod_debug_color_3 = vec3(0.95, 0.85, 0.15);
uniform vec3 lod_debug_color_4 = vec3(0.9, 0.2, 0.9);
uniform vec3 lod_debug_color_5 = vec3(0.15, 0.9, 0.9);
uniform vec3 lod_debug_color_6 = vec3(1.0, 0.5, 0.1);
uniform vec3 lod_debug_color_7 = vec3(1.0, 1.0, 1.0);
uniform vec3 lod_debug_color_8 = vec3(0.65, 0.3, 1.0);
varying float v_transition_alpha;
varying float v_debug_level;

vec3 apply_rows3(vec4 r0, vec4 r1, vec4 r2, vec3 v) {
	return vec3(dot(r0.xyz, v), dot(r1.xyz, v), dot(r2.xyz, v));
}

vec3 apply_rows4(vec4 r0, vec4 r1, vec4 r2, vec3 v) {
	return apply_rows3(r0, r1, r2, v) + vec3(r0.w, r1.w, r2.w);
}

vec3 lod_debug_pick(float p_level) {
	int level = clamp(int(floor(p_level + 0.5)), 0, 8);
	if (level == 0) { return lod_debug_color_0; }
	if (level == 1) { return lod_debug_color_1; }
	if (level == 2) { return lod_debug_color_2; }
	if (level == 3) { return lod_debug_color_3; }
	if (level == 4) { return lod_debug_color_4; }
	if (level == 5) { return lod_debug_color_5; }
	if (level == 6) { return lod_debug_color_6; }
	if (level == 7) { return lod_debug_color_7; }
	return lod_debug_color_8;
}

void vertex() {
	float packed_clip = INSTANCE_CUSTOM.y;
	float clip_row = floor(packed_clip + 0.5);
	float frac = packed_clip - floor(packed_clip);
	int lod_code = int(floor(frac * 512.0 + 0.5));
	int anim_lod = int(mod(float(lod_code), 16.0));
	int debug_level = int(floor(float(lod_code) / 16.0));
	v_debug_level = float(debug_level);
	float phase = fract(INSTANCE_CUSTOM.x + timeline_time * INSTANCE_CUSTOM.z);
	int bucket = int(floor(phase * float(phase_buckets) + 0.5)) % phase_buckets;
	int stride = int(pow(2.0, float(min(anim_lod, 5))));
	bucket = int(floor(float(bucket) / float(stride))) * stride;
	int palette_row = int(clip_row) * phase_buckets + bucket;
	v_transition_alpha = floor(clamp(fract(INSTANCE_CUSTOM.w) / 0.499, 0.0, 1.0) * 255.0 + 0.5) / 255.0;
__VERTEX_TRANSFORM__
	UV = UV * uv1_scale.xy + uv1_offset.xy;
	if (srgb_vertex_color && !OUTPUT_IS_SRGB) {
		COLOR.rgb = mix(
				pow((COLOR.rgb + vec3(0.055)) * (1.0 / 1.055), vec3(2.4)),
				COLOR.rgb * (1.0 / 12.92),
				lessThan(COLOR.rgb, vec3(0.04045)));
	}
}

void fragment() {
__FRAGMENT_BODY__
__FRAGMENT_ALPHA__
	if (v_transition_alpha < 0.999) {
		const vec3 magic = vec3(0.06711056, 0.00583715, 52.9829189);
		float dither = fract(magic.z * fract(dot(FRAGCOORD.xy, magic.xy)));
		// VAT keeps dither < alpha; the SDF impostor keeps the complementary half.
		if (v_transition_alpha < 0.001 || dither >= v_transition_alpha) {
			discard;
		}
	}
}
)";

void _quat_mul(const float p_a[4], const float p_b[4], float r_out[4]) {
	const float ax = p_a[0];
	const float ay = p_a[1];
	const float az = p_a[2];
	const float aw = p_a[3];
	const float bx = p_b[0];
	const float by = p_b[1];
	const float bz = p_b[2];
	const float bw = p_b[3];
	r_out[0] = aw * bx + ax * bw + ay * bz - az * by;
	r_out[1] = aw * by - ax * bz + ay * bw + az * bx;
	r_out[2] = aw * bz + ax * by - ay * bx + az * bw;
	r_out[3] = aw * bw - ax * bx - ay * by - az * bz;
}

void _normalize_quat(float r_q[4]) {
	const float len = Math::sqrt(r_q[0] * r_q[0] + r_q[1] * r_q[1] + r_q[2] * r_q[2] + r_q[3] * r_q[3]);
	if (len <= 1e-8f) {
		return;
	}
	const float inv = 1.0f / len;
	for (int i = 0; i < 4; i++) {
		r_q[i] *= inv;
	}
}

void _build_local_affine(const Vector3 &p_pos, const float p_q[4], const Vector3 &p_scale, float r_rows[12]) {
	const float qx = p_q[0];
	const float qy = p_q[1];
	const float qz = p_q[2];
	const float qw = p_q[3];
	const float d = qx * qx + qy * qy + qz * qz + qw * qw;
	const float quat_scale = d > 1e-8f ? 2.0f / d : 0.0f;
	const float xs = qx * quat_scale;
	const float ys = qy * quat_scale;
	const float zs = qz * quat_scale;
	const float wx = qw * xs;
	const float wy = qw * ys;
	const float wz = qw * zs;
	const float xx = qx * xs;
	const float xy = qx * ys;
	const float xz = qx * zs;
	const float yy = qy * ys;
	const float yz = qy * zs;
	const float zz = qz * zs;
	r_rows[0] = (1.0f - (yy + zz)) * p_scale.x;
	r_rows[1] = (xy - wz) * p_scale.y;
	r_rows[2] = (xz + wy) * p_scale.z;
	r_rows[3] = p_pos.x;
	r_rows[4] = (xy + wz) * p_scale.x;
	r_rows[5] = (1.0f - (xx + zz)) * p_scale.y;
	r_rows[6] = (yz - wx) * p_scale.z;
	r_rows[7] = p_pos.y;
	r_rows[8] = (xz - wy) * p_scale.x;
	r_rows[9] = (yz + wx) * p_scale.y;
	r_rows[10] = (1.0f - (xx + yy)) * p_scale.z;
	r_rows[11] = p_pos.z;
}

void _compose_affine(const float p_a[12], const float p_b[12], float r_out[12]) {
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

float _sample_texel(const BoneVAT::BoneVatAsset &p_asset, int p_x, int p_y, int p_component) {
	const int index = (p_y * p_asset.width + p_x) * 4 + p_component;
	if (index < 0 || index >= p_asset.texels.size()) {
		return 0.0f;
	}
	return p_asset.texels[index];
}

void _sample_delta(const BoneVAT::BoneVatAsset &p_asset, int p_row0, int p_row1, float p_alpha, int p_bone,
		float r_delta_rot[4], Vector3 &r_delta_pos, float &r_delta_scale) {
	const int base_x = p_bone * 2;
	float q0[4];
	float q1[4];
	for (int c = 0; c < 4; c++) {
		q0[c] = _sample_texel(p_asset, base_x, p_row0, c);
		q1[c] = _sample_texel(p_asset, base_x, p_row1, c);
	}
	const float dot = q0[0] * q1[0] + q0[1] * q1[1] + q0[2] * q1[2] + q0[3] * q1[3];
	if (dot < 0.0f) {
		for (int c = 0; c < 4; c++) {
			q1[c] = -q1[c];
		}
	}
	for (int c = 0; c < 4; c++) {
		r_delta_rot[c] = q0[c] + (q1[c] - q0[c]) * p_alpha;
	}
	_normalize_quat(r_delta_rot);
	const float trs0x = _sample_texel(p_asset, base_x + 1, p_row0, 0);
	const float trs0y = _sample_texel(p_asset, base_x + 1, p_row0, 1);
	const float trs0z = _sample_texel(p_asset, base_x + 1, p_row0, 2);
	const float trs0w = _sample_texel(p_asset, base_x + 1, p_row0, 3);
	const float trs1x = _sample_texel(p_asset, base_x + 1, p_row1, 0);
	const float trs1y = _sample_texel(p_asset, base_x + 1, p_row1, 1);
	const float trs1z = _sample_texel(p_asset, base_x + 1, p_row1, 2);
	const float trs1w = _sample_texel(p_asset, base_x + 1, p_row1, 3);
	r_delta_pos = Vector3(trs0x + (trs1x - trs0x) * p_alpha, trs0y + (trs1y - trs0y) * p_alpha, trs0z + (trs1z - trs0z) * p_alpha);
	r_delta_scale = trs0w + (trs1w - trs0w) * p_alpha;
}

void _clip_sample_rows(const BoneVAT::Clip &p_clip, float p_sample_rate, double p_duration, int p_bucket, int &r_row0, int &r_row1, float &r_alpha) {
	const double time = Math::fposmod((double(p_bucket) / double(PHASE_BUCKETS)) * p_duration, p_duration);
	const float position = float(time) * p_sample_rate;
	r_row0 = p_clip.row_offset;
	r_row1 = p_clip.row_offset;
	r_alpha = 0.0f;
	if (p_clip.looping) {
		const float frame_count = float(p_clip.frame_count);
		const float wrapped = position - Math::floor(position / frame_count) * frame_count;
		int index0 = int(Math::floor(wrapped));
		if (index0 >= p_clip.frame_count) {
			index0 = 0;
		}
		const int index1 = (index0 + 1) % p_clip.frame_count;
		r_row0 = p_clip.row_offset + index0;
		r_row1 = p_clip.row_offset + index1;
		r_alpha = wrapped - Math::floor(wrapped);
		return;
	}
	const float frame_count = float(p_clip.frame_count);
	const float clamped = CLAMP(position, 0.0f, MAX(frame_count - 1.0f, 0.0f));
	const int index0 = CLAMP(int(Math::floor(clamped)), 0, MAX(p_clip.frame_count - 1, 0));
	const int index1 = MIN(index0 + 1, MAX(p_clip.frame_count - 1, 0));
	r_row0 = p_clip.row_offset + index0;
	r_row1 = p_clip.row_offset + index1;
	r_alpha = clamped - Math::floor(clamped);
}

void _build_palette_clip_rows(const BoneVAT::BoneVatAsset &p_asset, const BoneVAT::Clip &p_clip, int p_clip_index,
		int p_bone_count, const PackedInt32Array &p_parents, const PackedFloat32Array &p_rest_pose,
		const PackedFloat32Array &p_bind_pose, int p_width, float *p_out) {
	const double duration = p_clip.duration > 0.0 ? p_clip.duration : 1.0;
	const float sample_rate = float(p_asset.sample_rate > 0.0 ? p_asset.sample_rate : p_clip.sample_rate);
	LocalVector<float> local_rows;
	local_rows.resize(p_bone_count * 12);
	LocalVector<float> global_rows;
	global_rows.resize(p_bone_count * 12);
	for (int bucket = 0; bucket < PHASE_BUCKETS; bucket++) {
		int row0 = p_clip.row_offset;
		int row1 = p_clip.row_offset;
		float alpha = 0.0f;
		_clip_sample_rows(p_clip, sample_rate, duration, bucket, row0, row1, alpha);
		for (int b = 0; b < p_bone_count; b++) {
			float delta_rot[4];
			Vector3 delta_pos;
			float delta_scale = 1.0f;
			_sample_delta(p_asset, row0, row1, alpha, b, delta_rot, delta_pos, delta_scale);
			const int rest_base = b * 10;
			const Vector3 rest_pos(p_rest_pose[rest_base + 0], p_rest_pose[rest_base + 1], p_rest_pose[rest_base + 2]);
			float rest_rot[4] = { p_rest_pose[rest_base + 3], p_rest_pose[rest_base + 4], p_rest_pose[rest_base + 5], p_rest_pose[rest_base + 6] };
			const Vector3 rest_scale(p_rest_pose[rest_base + 7], p_rest_pose[rest_base + 8], p_rest_pose[rest_base + 9]);
			float animated_rot[4];
			_quat_mul(rest_rot, delta_rot, animated_rot);
			_normalize_quat(animated_rot);
			const Vector3 animated_pos = rest_pos + delta_pos;
			const Vector3 animated_scale = rest_scale * delta_scale;
			_build_local_affine(animated_pos, animated_rot, animated_scale, local_rows.ptr() + b * 12);
		}
		for (int b = 0; b < p_bone_count; b++) {
			int chain[GDR::ANIMATION_MAX_BONES];
			int chain_len = 0;
			int current = b;
			while (current >= 0 && current < p_bone_count && chain_len < int(GDR::ANIMATION_MAX_BONES)) {
				chain[chain_len++] = current;
				current = p_parents[current];
			}
			float composed[12] = {};
			if (chain_len > 0) {
				const float *root_local = local_rows.ptr() + chain[chain_len - 1] * 12;
				for (int i = 0; i < 12; i++) {
					composed[i] = root_local[i];
				}
				for (int c = chain_len - 1; c > 0; c--) {
					const float *child_local = local_rows.ptr() + chain[c - 1] * 12;
					float next[12];
					_compose_affine(composed, child_local, next);
					for (int i = 0; i < 12; i++) {
						composed[i] = next[i];
					}
				}
			}
			for (int i = 0; i < 12; i++) {
				global_rows.ptr()[b * 12 + i] = composed[i];
			}
		}
		const int palette_row = p_clip_index * PHASE_BUCKETS + bucket;
		for (int b = 0; b < p_bone_count; b++) {
			const float *global = global_rows.ptr() + b * 12;
			const int global_base = b * PALETTE_TEXELS_PER_BONE;
			for (int row = 0; row < 3; row++) {
				float *global_texel = p_out + ((palette_row * p_width + global_base + row) * 4);
				global_texel[0] = global[row * 4 + 0];
				global_texel[1] = global[row * 4 + 1];
				global_texel[2] = global[row * 4 + 2];
				global_texel[3] = global[row * 4 + 3];
			}
			const float *bind = p_bind_pose.ptr() + b * 12;
			float skin[12];
			_compose_affine(global, bind, skin);
			const int skin_base = global_base + PALETTE_SKIN_TEXEL_OFFSET;
			for (int row = 0; row < 3; row++) {
				float *skin_texel = p_out + ((palette_row * p_width + skin_base + row) * 4);
				skin_texel[0] = skin[row * 4 + 0];
				skin_texel[1] = skin[row * 4 + 1];
				skin_texel[2] = skin[row * 4 + 2];
				skin_texel[3] = skin[row * 4 + 3];
			}
		}
	}
}

Ref<Texture2D> _build_palette_texture(const MultiMeshAnimatorRig &p_rig, Vector<uint8_t> &r_palette_data,
		int &r_palette_width, int &r_palette_height, float &r_max_bone_origin, float &r_max_bone_scale, String &r_error) {
	const Ref<BoneVAT::BoneVatAsset> &asset_ref = p_rig.get_vat_asset_data();
	const PackedInt32Array &parents = p_rig.get_bone_parents_data();
	const PackedFloat32Array &rest_pose = p_rig.get_rest_pose_data();
	const PackedFloat32Array &bind_pose = p_rig.get_bind_pose_data();
	const int bone_count = parents.size();
	if (asset_ref.is_null() || asset_ref->clips.is_empty() || bone_count <= 0 ||
			rest_pose.size() != bone_count * 10 || bind_pose.size() != bone_count * 12) {
		r_error = "rig has no valid VAT asset/clips for palette construction";
		return Ref<Texture2D>();
	}
	const int width = bone_count * PALETTE_TEXELS_PER_BONE;
	const int height = asset_ref->clips.size() * PHASE_BUCKETS;
	r_palette_data.resize(width * height * 16);
	float *out = reinterpret_cast<float *>(r_palette_data.ptrw());
	const BoneVAT::BoneVatAsset &asset = *asset_ref.ptr();
	for (int clip_index = 0; clip_index < asset.clips.size(); clip_index++) {
		_build_palette_clip_rows(asset, asset.clips[clip_index], clip_index, bone_count,
				parents, rest_pose, bind_pose, width, out);
	}
	r_palette_width = width;
	r_palette_height = height;
	r_max_bone_origin = 0.0f;
	r_max_bone_scale = 1.0f;
	for (int palette_row = 0; palette_row < height; palette_row++) {
		for (int bone = 0; bone < bone_count; bone++) {
			const float *row0 = out + ((palette_row * width + bone * PALETTE_TEXELS_PER_BONE) * 4);
			const float *row1 = row0 + 4;
			const float *row2 = row1 + 4;
			const Vector3 origin(row0[3], row1[3], row2[3]);
			r_max_bone_origin = MAX(r_max_bone_origin, origin.length());
			const Vector3 axis_x(row0[0], row0[1], row0[2]);
			const Vector3 axis_y(row1[0], row1[1], row1[2]);
			const Vector3 axis_z(row2[0], row2[1], row2[2]);
			r_max_bone_scale = MAX(r_max_bone_scale, MAX(axis_x.length(), MAX(axis_y.length(), axis_z.length())));
		}
	}
	Ref<Image> image = Image::create_from_data(width, height, false, Image::FORMAT_RGBAF, r_palette_data);
	if (image.is_null()) {
		r_error = "failed to create palette image";
		return Ref<Texture2D>();
	}
	Ref<Texture2D> texture = ImageTexture::create_from_image(image);
	if (texture.is_null()) {
		r_error = "failed to create palette texture";
	}
	return texture;
}

bool _extract_skin_cache_arrays(const Ref<Mesh> &p_mesh, Vector<Vector3> &r_vertices, Vector<Vector3> &r_normals,
		Vector<int> &r_bones, Vector<float> &r_weights, int &r_stride) {
	if (p_mesh.is_null() || p_mesh->get_surface_count() != 1) {
		return false;
	}
	const Array arrays = p_mesh->surface_get_arrays(0);
	if (arrays.is_empty()) {
		return false;
	}
	r_vertices = arrays[Mesh::ARRAY_VERTEX];
	r_normals = arrays[Mesh::ARRAY_NORMAL];
	r_bones = arrays[Mesh::ARRAY_BONES];
	r_weights = arrays[Mesh::ARRAY_WEIGHTS];
	const int vertex_count = int(r_vertices.size());
	if (vertex_count <= 0 || int(r_normals.size()) != vertex_count) {
		return false;
	}
	if (int(r_bones.size()) == vertex_count * 4 && int(r_weights.size()) == vertex_count * 4) {
		r_stride = 4;
		return true;
	}
	if (int(r_bones.size()) == vertex_count * 8 && int(r_weights.size()) == vertex_count * 8) {
		r_stride = 8;
		return true;
	}
	return false;
}

void _skin_cache_vertex(const float *p_palette, int p_palette_width, int p_palette_row, int p_bone_count,
		const int *p_bones, const float *p_weights, const Vector3 &p_vertex, const Vector3 &p_normal, uint16_t r_texels[8]) {
	float rows[12] = {};
	for (int i = 0; i < 4; i++) {
		const float weight = p_weights[i];
		if (weight <= 0.0f) {
			continue;
		}
		const int bone = p_bones[i];
		if (bone < 0 || bone >= p_bone_count) {
			continue;
		}
		const int base_x = bone * PALETTE_TEXELS_PER_BONE + PALETTE_SKIN_TEXEL_OFFSET;
		for (int row = 0; row < 3; row++) {
			const float *texel = p_palette + ((p_palette_row * p_palette_width + base_x + row) * 4);
			float *dst = rows + row * 4;
			dst[0] += texel[0] * weight;
			dst[1] += texel[1] * weight;
			dst[2] += texel[2] * weight;
			dst[3] += texel[3] * weight;
		}
	}
	const Vector3 position(
			rows[0] * p_vertex.x + rows[1] * p_vertex.y + rows[2] * p_vertex.z + rows[3],
			rows[4] * p_vertex.x + rows[5] * p_vertex.y + rows[6] * p_vertex.z + rows[7],
			rows[8] * p_vertex.x + rows[9] * p_vertex.y + rows[10] * p_vertex.z + rows[11]);
	Vector3 normal(
			rows[0] * p_normal.x + rows[1] * p_normal.y + rows[2] * p_normal.z,
			rows[4] * p_normal.x + rows[5] * p_normal.y + rows[6] * p_normal.z,
			rows[8] * p_normal.x + rows[9] * p_normal.y + rows[10] * p_normal.z);
	if (normal.length_squared() > 1e-20f) {
		normal.normalize();
	} else {
		normal = Vector3();
	}
	r_texels[0] = Math::make_half_float(position.x);
	r_texels[1] = Math::make_half_float(position.y);
	r_texels[2] = Math::make_half_float(position.z);
	r_texels[3] = 0;
	r_texels[4] = Math::make_half_float(normal.x);
	r_texels[5] = Math::make_half_float(normal.y);
	r_texels[6] = Math::make_half_float(normal.z);
	r_texels[7] = 0;
}

bool _extract_attachment_cache_arrays(const Ref<Mesh> &p_mesh, Vector<Vector3> &r_vertices, Vector<Vector3> &r_normals) {
	if (p_mesh.is_null() || p_mesh->get_surface_count() != 1) {
		return false;
	}
	const Array arrays = p_mesh->surface_get_arrays(0);
	if (arrays.is_empty()) {
		return false;
	}
	r_vertices = arrays[Mesh::ARRAY_VERTEX];
	r_normals = arrays[Mesh::ARRAY_NORMAL];
	const int vertex_count = int(r_vertices.size());
	return vertex_count > 0 && int(r_normals.size()) == vertex_count;
}

bool _can_build_skin_cache(const Ref<Mesh> &p_mesh) {
	Vector<Vector3> vertices;
	Vector<Vector3> normals;
	Vector<int> bones;
	Vector<float> weights;
	int stride = 0;
	if (!_extract_skin_cache_arrays(p_mesh, vertices, normals, bones, weights, stride)) {
		return false;
	}
	return int(vertices.size()) * SKIN_CACHE_TEXELS_PER_VERTEX <= SKIN_CACHE_MAX_TEXTURE_WIDTH;
}

bool _can_build_attachment_skin_cache(const Ref<Mesh> &p_mesh) {
	Vector<Vector3> vertices;
	Vector<Vector3> normals;
	if (!_extract_attachment_cache_arrays(p_mesh, vertices, normals)) {
		return false;
	}
	return int(vertices.size()) * SKIN_CACHE_TEXELS_PER_VERTEX <= SKIN_CACHE_MAX_TEXTURE_WIDTH;
}

void _attachment_cache_vertex(const float *p_palette, int p_palette_width, int p_palette_row, int p_attachment_bone,
		const Vector4 &p_row0, const Vector4 &p_row1, const Vector4 &p_row2,
		const Vector3 &p_vertex, const Vector3 &p_normal, uint16_t r_texels[8]) {
	const Vector3 bone_position(
			p_row0.x * p_vertex.x + p_row0.y * p_vertex.y + p_row0.z * p_vertex.z + p_row0.w,
			p_row1.x * p_vertex.x + p_row1.y * p_vertex.y + p_row1.z * p_vertex.z + p_row1.w,
			p_row2.x * p_vertex.x + p_row2.y * p_vertex.y + p_row2.z * p_vertex.z + p_row2.w);
	const Vector3 bone_normal(
			p_row0.x * p_normal.x + p_row0.y * p_normal.y + p_row0.z * p_normal.z,
			p_row1.x * p_normal.x + p_row1.y * p_normal.y + p_row1.z * p_normal.z,
			p_row2.x * p_normal.x + p_row2.y * p_normal.y + p_row2.z * p_normal.z);
	const int base_x = p_attachment_bone * PALETTE_TEXELS_PER_BONE;
	const float *g0 = p_palette + ((p_palette_row * p_palette_width + base_x + 0) * 4);
	const float *g1 = p_palette + ((p_palette_row * p_palette_width + base_x + 1) * 4);
	const float *g2 = p_palette + ((p_palette_row * p_palette_width + base_x + 2) * 4);
	const Vector3 position(
			g0[0] * bone_position.x + g0[1] * bone_position.y + g0[2] * bone_position.z + g0[3],
			g1[0] * bone_position.x + g1[1] * bone_position.y + g1[2] * bone_position.z + g1[3],
			g2[0] * bone_position.x + g2[1] * bone_position.y + g2[2] * bone_position.z + g2[3]);
	Vector3 normal(
			g0[0] * bone_normal.x + g0[1] * bone_normal.y + g0[2] * bone_normal.z,
			g1[0] * bone_normal.x + g1[1] * bone_normal.y + g1[2] * bone_normal.z,
			g2[0] * bone_normal.x + g2[1] * bone_normal.y + g2[2] * bone_normal.z);
	if (normal.length_squared() > 1e-20f) {
		normal.normalize();
	} else {
		normal = Vector3();
	}
	r_texels[0] = Math::make_half_float(position.x);
	r_texels[1] = Math::make_half_float(position.y);
	r_texels[2] = Math::make_half_float(position.z);
	r_texels[3] = 0;
	r_texels[4] = Math::make_half_float(normal.x);
	r_texels[5] = Math::make_half_float(normal.y);
	r_texels[6] = Math::make_half_float(normal.z);
	r_texels[7] = 0;
}

Ref<Texture2D> _build_skin_cache_texture(const Vector<uint8_t> &p_palette_data, int p_palette_width, int p_palette_height,
		const LocalVector<int> &p_cached_clips, const Ref<Mesh> &p_mesh, int &r_vertex_count, int &r_bytes, double &r_build_ms) {
	Vector<Vector3> vertices;
	Vector<Vector3> normals;
	Vector<int> bones;
	Vector<float> weights;
	int stride = 0;
	if (!_extract_skin_cache_arrays(p_mesh, vertices, normals, bones, weights, stride)) {
		return Ref<Texture2D>();
	}
	const int vertex_count = int(vertices.size());
	const int width = vertex_count * SKIN_CACHE_TEXELS_PER_VERTEX;
	if (width > SKIN_CACHE_MAX_TEXTURE_WIDTH) {
		return Ref<Texture2D>();
	}
	const int bone_count = p_palette_width / PALETTE_TEXELS_PER_BONE;
	const int clip_count = p_palette_height / PHASE_BUCKETS;
	const int height = int(p_cached_clips.size()) * PHASE_BUCKETS;
	if (bone_count <= 0 || clip_count <= 0 || height <= 0 || int(p_palette_data.size()) != p_palette_width * p_palette_height * 16) {
		return Ref<Texture2D>();
	}
	for (uint32_t i = 0; i < p_cached_clips.size(); i++) {
		if (p_cached_clips[i] < 0 || p_cached_clips[i] >= clip_count) {
			return Ref<Texture2D>();
		}
	}
	const uint64_t start_usec = OS::get_singleton()->get_ticks_usec();
	const int bytes = width * height * 8;
	Vector<uint8_t> data;
	data.resize(bytes);
	uint16_t *out = reinterpret_cast<uint16_t *>(data.ptrw());
	const float *palette = reinterpret_cast<const float *>(p_palette_data.ptr());
	const int *bone_ptr = bones.ptr();
	const float *weight_ptr = weights.ptr();
	const Vector3 *vertex_ptr = vertices.ptr();
	const Vector3 *normal_ptr = normals.ptr();
	for (int cache_row = 0; cache_row < height; cache_row++) {
		const int clip_index = p_cached_clips[cache_row / PHASE_BUCKETS];
		const int palette_row = clip_index * PHASE_BUCKETS + (cache_row % PHASE_BUCKETS);
		uint16_t *row_out = out + cache_row * width * 4;
		for (int vertex_index = 0; vertex_index < vertex_count; vertex_index++) {
			uint16_t texels[8];
			_skin_cache_vertex(palette, p_palette_width, palette_row, bone_count,
					bone_ptr + vertex_index * stride, weight_ptr + vertex_index * stride,
					vertex_ptr[vertex_index], normal_ptr[vertex_index], texels);
			memcpy(row_out + vertex_index * 8, texels, sizeof(texels));
		}
	}
	Ref<Image> image = Image::create_from_data(width, height, false, Image::FORMAT_RGBAH, data);
	if (image.is_null()) {
		return Ref<Texture2D>();
	}
	Ref<Texture2D> texture = ImageTexture::create_from_image(image);
	if (texture.is_null()) {
		return Ref<Texture2D>();
	}
	r_vertex_count = vertex_count;
	r_bytes = bytes;
	r_build_ms = double(OS::get_singleton()->get_ticks_usec() - start_usec) / 1000.0;
	return texture;
}

Ref<Texture2D> _build_attachment_skin_cache_texture(const Vector<uint8_t> &p_palette_data, int p_palette_width, int p_palette_height,
		const LocalVector<int> &p_cached_clips, const Ref<Mesh> &p_mesh, int p_attachment_bone,
		const Transform3D &p_attachment_transform, int &r_vertex_count, int &r_bytes, double &r_build_ms) {
	Vector<Vector3> vertices;
	Vector<Vector3> normals;
	if (!_extract_attachment_cache_arrays(p_mesh, vertices, normals)) {
		return Ref<Texture2D>();
	}
	const int vertex_count = int(vertices.size());
	const int width = vertex_count * SKIN_CACHE_TEXELS_PER_VERTEX;
	if (width > SKIN_CACHE_MAX_TEXTURE_WIDTH) {
		return Ref<Texture2D>();
	}
	const int bone_count = p_palette_width / PALETTE_TEXELS_PER_BONE;
	const int clip_count = p_palette_height / PHASE_BUCKETS;
	const int height = int(p_cached_clips.size()) * PHASE_BUCKETS;
	if (p_attachment_bone < 0 || p_attachment_bone >= bone_count || clip_count <= 0 || height <= 0 ||
			int(p_palette_data.size()) != p_palette_width * p_palette_height * 16) {
		return Ref<Texture2D>();
	}
	for (uint32_t i = 0; i < p_cached_clips.size(); i++) {
		if (p_cached_clips[i] < 0 || p_cached_clips[i] >= clip_count) {
			return Ref<Texture2D>();
		}
	}
	const Basis &basis = p_attachment_transform.basis;
	const Vector3 &origin = p_attachment_transform.origin;
	const Vector4 row0(basis.rows[0][0], basis.rows[0][1], basis.rows[0][2], origin.x);
	const Vector4 row1(basis.rows[1][0], basis.rows[1][1], basis.rows[1][2], origin.y);
	const Vector4 row2(basis.rows[2][0], basis.rows[2][1], basis.rows[2][2], origin.z);
	const uint64_t start_usec = OS::get_singleton()->get_ticks_usec();
	const int bytes = width * height * 8;
	Vector<uint8_t> data;
	data.resize(bytes);
	uint16_t *out = reinterpret_cast<uint16_t *>(data.ptrw());
	const float *palette = reinterpret_cast<const float *>(p_palette_data.ptr());
	const Vector3 *vertex_ptr = vertices.ptr();
	const Vector3 *normal_ptr = normals.ptr();
	for (int cache_row = 0; cache_row < height; cache_row++) {
		const int clip_index = p_cached_clips[cache_row / PHASE_BUCKETS];
		const int palette_row = clip_index * PHASE_BUCKETS + (cache_row % PHASE_BUCKETS);
		uint16_t *row_out = out + cache_row * width * 4;
		for (int vertex_index = 0; vertex_index < vertex_count; vertex_index++) {
			uint16_t texels[8];
			_attachment_cache_vertex(palette, p_palette_width, palette_row, p_attachment_bone,
					row0, row1, row2, vertex_ptr[vertex_index], normal_ptr[vertex_index], texels);
			memcpy(row_out + vertex_index * 8, texels, sizeof(texels));
		}
	}
	Ref<Image> image = Image::create_from_data(width, height, false, Image::FORMAT_RGBAH, data);
	if (image.is_null()) {
		return Ref<Texture2D>();
	}
	Ref<Texture2D> texture = ImageTexture::create_from_image(image);
	if (texture.is_null()) {
		return Ref<Texture2D>();
	}
	r_vertex_count = vertex_count;
	r_bytes = bytes;
	r_build_ms = double(OS::get_singleton()->get_ticks_usec() - start_usec) / 1000.0;
	return texture;
}

float _aabb_max_origin_radius(const AABB &p_aabb) {
	const Vector3 start = p_aabb.position;
	const Vector3 end = p_aabb.position + p_aabb.size;
	float max_radius_squared = 0.0f;
	for (int corner = 0; corner < 8; corner++) {
		const Vector3 point(
				(corner & 1) ? end.x : start.x,
				(corner & 2) ? end.y : start.y,
				(corner & 4) ? end.z : start.z);
		max_radius_squared = MAX(max_radius_squared, point.length_squared());
	}
	return Math::sqrt(max_radius_squared);
}

float _transform_max_scale(const Transform3D &p_transform) {
	const Basis &basis = p_transform.basis;
	float squared_sum = 0.0f;
	for (int column = 0; column < 3; column++) {
		for (int row = 0; row < 3; row++) {
			const float value = basis.rows[row][column];
			squared_sum += value * value;
		}
	}
	return Math::sqrt(squared_sum);
}

void _compute_bind_bounds(const PackedFloat32Array &p_bind_pose, float &r_max_origin, float &r_max_scale) {
	r_max_origin = 0.0f;
	r_max_scale = 1.0f;
	const int bone_count = p_bind_pose.size() / 12;
	for (int bone = 0; bone < bone_count; bone++) {
		const float *rows = p_bind_pose.ptr() + bone * 12;
		const Vector3 origin(rows[3], rows[7], rows[11]);
		r_max_origin = MAX(r_max_origin, origin.length());
		const Vector3 row0(rows[0], rows[1], rows[2]);
		const Vector3 row1(rows[4], rows[5], rows[6]);
		const Vector3 row2(rows[8], rows[9], rows[10]);
		r_max_scale = MAX(r_max_scale, MAX(row0.length(), MAX(row1.length(), row2.length())));
	}
}

struct MaterialSpec {
	Ref<BaseMaterial3D> source;
	int cull_mode = BaseMaterial3D::CULL_BACK;
	int alpha_mode = ALPHA_MODE_NONE;
	bool unshaded = false;
	bool vertex_color = false;
	bool srgb_vertex_color = false;
	bool has_albedo_tex = false;
	bool has_emission_tex = false;
	bool has_normal_tex = false;
	bool emission_enabled = false;
	float alpha_scissor_threshold = 0.5f;
	Ref<Texture2D> albedo_tex;
	Ref<Texture2D> emission_tex;
	Ref<Texture2D> normal_tex;
	Vector3 uv1_scale = Vector3(1.0, 1.0, 1.0);
	Vector3 uv1_offset;
};

bool _is_allowed_material_flag(BaseMaterial3D::Flags p_flag) {
	if (p_flag == BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR) {
		return true;
	}
	if (p_flag == BaseMaterial3D::FLAG_SRGB_VERTEX_COLOR) {
		return true;
	}
	return p_flag == BaseMaterial3D::FLAG_USE_TEXTURE_REPEAT;
}

bool _is_allowed_material_feature(BaseMaterial3D::Feature p_feature) {
	return p_feature == BaseMaterial3D::FEATURE_EMISSION || p_feature == BaseMaterial3D::FEATURE_NORMAL_MAPPING;
}

bool _is_allowed_material_texture(int p_texture) {
	return p_texture == BaseMaterial3D::TEXTURE_ALBEDO ||
			p_texture == BaseMaterial3D::TEXTURE_EMISSION ||
			p_texture == BaseMaterial3D::TEXTURE_NORMAL;
}

bool _validate_material_mode(const Ref<BaseMaterial3D> &p_base, String &r_error) {
	const BaseMaterial3D::Transparency transparency = p_base->get_transparency();
	if (transparency == BaseMaterial3D::TRANSPARENCY_ALPHA_HASH) {
		r_error = "alpha-hash materials are unsupported by Stage 3 batches";
		return false;
	}
	const BaseMaterial3D::ShadingMode shading_mode = p_base->get_shading_mode();
	if (shading_mode == BaseMaterial3D::SHADING_MODE_PER_VERTEX) {
		r_error = "per-vertex lighting materials are unsupported by Stage 3 batches";
		return false;
	}
	if (p_base->get_blend_mode() != BaseMaterial3D::BLEND_MODE_MIX) {
		r_error = "non-mix blend modes are unsupported by Stage 3 batches";
		return false;
	}
	if (p_base->get_depth_draw_mode() != BaseMaterial3D::DEPTH_DRAW_OPAQUE_ONLY) {
		r_error = "custom depth-draw modes are unsupported by Stage 3 batches";
		return false;
	}
	if (p_base->get_depth_test() != BaseMaterial3D::DEPTH_TEST_DEFAULT) {
		r_error = "custom depth-test modes are unsupported by Stage 3 batches";
		return false;
	}
	if (p_base->get_diffuse_mode() != BaseMaterial3D::DIFFUSE_BURLEY) {
		r_error = "non-Burley diffuse modes are unsupported by Stage 3 batches";
		return false;
	}
	if (p_base->get_specular_mode() != BaseMaterial3D::SPECULAR_SCHLICK_GGX) {
		r_error = "non-GGX specular modes are unsupported by Stage 3 batches";
		return false;
	}
	if (p_base->get_alpha_antialiasing() != BaseMaterial3D::ALPHA_ANTIALIASING_OFF) {
		r_error = "alpha-antialiasing materials are unsupported by Stage 3 batches";
		return false;
	}
	if (p_base->get_billboard_mode() != BaseMaterial3D::BILLBOARD_DISABLED) {
		r_error = "billboard materials are unsupported by Stage 3 batches";
		return false;
	}
	if (p_base->get_distance_fade() != BaseMaterial3D::DISTANCE_FADE_DISABLED) {
		r_error = "distance-fade materials are unsupported by Stage 3 batches";
		return false;
	}
	if (p_base->is_proximity_fade_enabled()) {
		r_error = "proximity-fade materials are unsupported by Stage 3 batches";
		return false;
	}
	if (p_base->is_grow_enabled()) {
		r_error = "grown materials are unsupported by Stage 3 batches";
		return false;
	}
	if (p_base->get_stencil_mode() != BaseMaterial3D::STENCIL_MODE_DISABLED) {
		r_error = "stencil materials are unsupported by Stage 3 batches";
		return false;
	}
	if (p_base->get_emission_operator() != BaseMaterial3D::EMISSION_OP_ADD) {
		r_error = "emission multiply operator is unsupported by Stage 3 batches";
		return false;
	}
	return true;
}

bool _validate_material_flags_and_features(const Ref<BaseMaterial3D> &p_base, String &r_error) {
	for (int flag = 0; flag < BaseMaterial3D::FLAG_MAX; flag++) {
		const BaseMaterial3D::Flags material_flag = BaseMaterial3D::Flags(flag);
		if (p_base->get_flag(material_flag) && !_is_allowed_material_flag(material_flag)) {
			r_error = vformat("unsupported BaseMaterial3D flag %d", flag);
			return false;
		}
	}
	for (int feature = 0; feature < BaseMaterial3D::FEATURE_MAX; feature++) {
		const BaseMaterial3D::Feature material_feature = BaseMaterial3D::Feature(feature);
		if (p_base->get_feature(material_feature) && !_is_allowed_material_feature(material_feature)) {
			r_error = vformat("unsupported BaseMaterial3D feature %d", feature);
			return false;
		}
	}
	bool uses_textures = false;
	for (int texture = 0; texture < BaseMaterial3D::TEXTURE_MAX; texture++) {
		const BaseMaterial3D::TextureParam texture_param = BaseMaterial3D::TextureParam(texture);
		if (p_base->get_texture(texture_param).is_null()) {
			continue;
		}
		uses_textures = true;
		if (!_is_allowed_material_texture(texture)) {
			r_error = vformat("unsupported BaseMaterial3D texture slot %d", texture);
			return false;
		}
	}
	if (!uses_textures) {
		return true;
	}
	if (p_base->get_texture_filter() != BaseMaterial3D::TEXTURE_FILTER_LINEAR_WITH_MIPMAPS) {
		r_error = "textured Stage 3 batches require linear-with-mipmaps texture filtering";
		return false;
	}
	if (!p_base->get_flag(BaseMaterial3D::FLAG_USE_TEXTURE_REPEAT)) {
		r_error = "textured Stage 3 batches require repeat texture addressing";
		return false;
	}
	return true;
}

bool _resolve_batch_material(const Ref<Mesh> &p_mesh, const Ref<Material> &p_material, MaterialSpec &r_spec, String &r_error) {
	if (p_mesh.is_null()) {
		r_error = "mesh part has no mesh";
		return false;
	}
	if (p_mesh->get_surface_count() != 1) {
		r_error = "Stage 3 batches require single-surface meshes";
		return false;
	}
	Ref<Material> material = p_material;
	if (material.is_null()) {
		material = p_mesh->surface_get_material(0);
	}
	Ref<BaseMaterial3D> base = material;
	if (base.is_null()) {
		r_error = "mesh part material is not a BaseMaterial3D (custom/unsupported materials require explicit promoted fallback)";
		return false;
	}
	if (!_validate_material_mode(base, r_error) || !_validate_material_flags_and_features(base, r_error)) {
		return false;
	}
	const BaseMaterial3D::Transparency transparency = base->get_transparency();
	MaterialSpec spec;
	spec.source = base;
	spec.cull_mode = int(base->get_cull_mode());
	if (transparency == BaseMaterial3D::TRANSPARENCY_ALPHA) {
		spec.alpha_mode = ALPHA_MODE_BLEND;
	} else if (transparency == BaseMaterial3D::TRANSPARENCY_ALPHA_SCISSOR) {
		spec.alpha_mode = ALPHA_MODE_SCISSOR;
	} else if (transparency == BaseMaterial3D::TRANSPARENCY_ALPHA_DEPTH_PRE_PASS) {
		spec.alpha_mode = ALPHA_MODE_DEPTH_PRE_PASS;
	}
	spec.unshaded = base->get_shading_mode() == BaseMaterial3D::SHADING_MODE_UNSHADED;
	spec.vertex_color = base->get_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR);
	spec.srgb_vertex_color = base->get_flag(BaseMaterial3D::FLAG_SRGB_VERTEX_COLOR);
	spec.albedo_tex = base->get_texture(BaseMaterial3D::TEXTURE_ALBEDO);
	spec.emission_tex = base->get_texture(BaseMaterial3D::TEXTURE_EMISSION);
	spec.normal_tex = base->get_texture(BaseMaterial3D::TEXTURE_NORMAL);
	spec.has_albedo_tex = spec.albedo_tex.is_valid();
	spec.has_emission_tex = spec.emission_tex.is_valid();
	spec.has_normal_tex = spec.normal_tex.is_valid();
	spec.emission_enabled = base->get_feature(BaseMaterial3D::FEATURE_EMISSION);
	spec.alpha_scissor_threshold = base->get_alpha_scissor_threshold();
	spec.uv1_scale = base->get_uv1_scale();
	spec.uv1_offset = base->get_uv1_offset();
	r_spec = spec;
	return true;
}

Ref<ShaderMaterial> _create_batch_material(const MaterialSpec &p_spec, const Ref<Texture2D> &p_palette,
		const Ref<Texture2D> &p_skin_cache, const Ref<Shader> &p_shader,
		int p_attachment_bone, const Transform3D &p_attachment_transform) {
	if (p_spec.source.is_null() || p_palette.is_null() || p_shader.is_null()) {
		return Ref<ShaderMaterial>();
	}
	const Ref<BaseMaterial3D> &source = p_spec.source;
	Ref<ShaderMaterial> material;
	material.instantiate();
	material->set_shader(p_shader);
	material->set_shader_parameter("palette_tex", p_palette);
	if (p_skin_cache.is_valid()) {
		material->set_shader_parameter("skin_cache_tex", p_skin_cache);
	}
	material->set_shader_parameter("phase_buckets", PHASE_BUCKETS);
	material->set_shader_parameter("timeline_time", 0.0);
	material->set_shader_parameter("albedo_color", source->get_albedo());
	material->set_shader_parameter("has_albedo_tex", p_spec.has_albedo_tex);
	if (p_spec.has_albedo_tex) {
		material->set_shader_parameter("albedo_tex", p_spec.albedo_tex);
	}
	material->set_shader_parameter("use_vertex_color", p_spec.vertex_color);
	material->set_shader_parameter("srgb_vertex_color", p_spec.srgb_vertex_color);
	material->set_shader_parameter("roughness", source->get_roughness());
	material->set_shader_parameter("metallic", source->get_metallic());
	material->set_shader_parameter("specular", source->get_specular());
	material->set_shader_parameter("emission_enabled", p_spec.emission_enabled);
	material->set_shader_parameter("emission_color", source->get_emission());
	material->set_shader_parameter("emission_energy", source->get_emission_energy_multiplier());
	material->set_shader_parameter("has_emission_tex", p_spec.has_emission_tex);
	if (p_spec.has_emission_tex) {
		material->set_shader_parameter("emission_tex", p_spec.emission_tex);
	}
	material->set_shader_parameter("has_normal_tex", p_spec.has_normal_tex);
	if (p_spec.has_normal_tex) {
		material->set_shader_parameter("normal_tex", p_spec.normal_tex);
		material->set_shader_parameter("normal_scale", source->get_normal_scale());
	}
	material->set_shader_parameter("alpha_scissor_threshold", p_spec.alpha_scissor_threshold);
	material->set_shader_parameter("uv1_scale", p_spec.uv1_scale);
	material->set_shader_parameter("uv1_offset", p_spec.uv1_offset);
	if (p_attachment_bone >= 0) {
		const Basis &basis = p_attachment_transform.basis;
		const Vector3 &origin = p_attachment_transform.origin;
		material->set_shader_parameter("attachment_bone", p_attachment_bone);
		material->set_shader_parameter("attachment_row0", Vector4(basis.rows[0][0], basis.rows[0][1], basis.rows[0][2], origin.x));
		material->set_shader_parameter("attachment_row1", Vector4(basis.rows[1][0], basis.rows[1][1], basis.rows[1][2], origin.y));
		material->set_shader_parameter("attachment_row2", Vector4(basis.rows[2][0], basis.rows[2][1], basis.rows[2][2], origin.z));
	}
	return material;
}

} // namespace

MultiMeshAnimatorRenderer::MultiMeshAnimatorRenderer() {
	for (int i = 0; i < 9; i++) {
		lod_debug_colors[i] = Color(1.0f, 1.0f, 1.0f);
	}
	active = true;
}

MultiMeshAnimatorRenderer::~MultiMeshAnimatorRenderer() {
	shutdown();
}

Ref<Shader> MultiMeshAnimatorRenderer::_get_shader_variant(bool p_attachment, int p_cull_mode, bool p_unshaded, int p_alpha_mode, bool p_normal_map,
		bool p_has_albedo_tex, bool p_vertex_color, bool p_emission_enabled, bool p_has_emission_tex, bool p_use_skin_cache) {
	const bool use_skin_cache = p_use_skin_cache && !p_normal_map;
	const String key = vformat("%d|%d|%d|%d|%d|%d|%d|%d|%d|%d",
			p_attachment ? 1 : 0, p_cull_mode, p_unshaded ? 1 : 0, p_alpha_mode, p_normal_map ? 1 : 0,
			p_has_albedo_tex ? 1 : 0, p_vertex_color ? 1 : 0, p_emission_enabled ? 1 : 0, p_has_emission_tex ? 1 : 0,
			use_skin_cache ? 1 : 0);
	Ref<Shader> *found = shader_variants.getptr(key);
	if (found != nullptr) {
		return *found;
	}
	String code = String(BATCH_SHADER_TEMPLATE);
	String cull_mode = "cull_back";
	if (p_cull_mode == BaseMaterial3D::CULL_FRONT) {
		cull_mode = "cull_front";
	} else if (p_cull_mode == BaseMaterial3D::CULL_DISABLED) {
		cull_mode = "cull_disabled";
	}
	code = code.replace("__CULL_MODE__", cull_mode);
	String render_mode_extra;
	if (p_unshaded) {
		render_mode_extra += ", unshaded";
	}
	if (p_alpha_mode == ALPHA_MODE_DEPTH_PRE_PASS) {
		render_mode_extra += ", depth_prepass_alpha";
	}
	code = code.replace("__RENDER_MODE_EXTRA__", render_mode_extra);
	String vertex_transform;
	if (use_skin_cache) {
		vertex_transform += "\tint cache_clip = int(floor(INSTANCE_CUSTOM.w + 0.5));\n";
		vertex_transform += "\tint cache_row = cache_clip * phase_buckets + bucket;\n";
		vertex_transform += "\tint skin_x = VERTEX_ID * 2;\n";
		vertex_transform += "\tvec4 skin_position = texelFetch(skin_cache_tex, ivec2(skin_x, cache_row), 0);\n";
		vertex_transform += "\tvec4 skin_normal = texelFetch(skin_cache_tex, ivec2(skin_x + 1, cache_row), 0);\n";
		vertex_transform += "\tVERTEX = skin_position.xyz;\n";
		vertex_transform += "\tNORMAL = normalize(skin_normal.xyz);\n";
	} else if (p_attachment) {
		vertex_transform += "\tint base_x = attachment_bone * 6;\n";
		vertex_transform += "\tvec4 g0 = texelFetch(palette_tex, ivec2(base_x + 0, palette_row), 0);\n";
		vertex_transform += "\tvec4 g1 = texelFetch(palette_tex, ivec2(base_x + 1, palette_row), 0);\n";
		vertex_transform += "\tvec4 g2 = texelFetch(palette_tex, ivec2(base_x + 2, palette_row), 0);\n";
		vertex_transform += "\tvec3 bone_position = apply_rows4(attachment_row0, attachment_row1, attachment_row2, VERTEX);\n";
		vertex_transform += "\tvec3 bone_normal = apply_rows3(attachment_row0, attachment_row1, attachment_row2, NORMAL);\n";
		if (p_normal_map) {
			vertex_transform += "\tvec3 bone_tangent = apply_rows3(attachment_row0, attachment_row1, attachment_row2, TANGENT);\n";
			vertex_transform += "\tvec3 bone_binormal = apply_rows3(attachment_row0, attachment_row1, attachment_row2, BINORMAL);\n";
		}
		vertex_transform += "\tVERTEX = apply_rows4(g0, g1, g2, bone_position);\n";
		vertex_transform += "\tNORMAL = normalize(apply_rows3(g0, g1, g2, bone_normal));\n";
		if (p_normal_map) {
			vertex_transform += "\tTANGENT = normalize(apply_rows3(g0, g1, g2, bone_tangent));\n";
			vertex_transform += "\tBINORMAL = normalize(apply_rows3(g0, g1, g2, bone_binormal));\n";
		}
	} else {
		vertex_transform += "\tuvec4 bones = BONE_INDICES;\n";
		vertex_transform += "\tvec4 weights = BONE_WEIGHTS;\n";
		vertex_transform += "\tvec4 r0 = vec4(0.0);\n";
		vertex_transform += "\tvec4 r1 = vec4(0.0);\n";
		vertex_transform += "\tvec4 r2 = vec4(0.0);\n";
		vertex_transform += "\tfor (int i = 0; i < 4; i++) {\n";
		vertex_transform += "\t\tfloat weight = weights[i];\n";
		vertex_transform += "\t\tif (weight <= 0.0) {\n";
		vertex_transform += "\t\t\tcontinue;\n";
		vertex_transform += "\t\t}\n";
		vertex_transform += "\t\tuint bone = bones[i];\n";
		vertex_transform += "\t\tint base_x = int(bone) * 6 + 3;\n";
		vertex_transform += "\t\tr0 += texelFetch(palette_tex, ivec2(base_x + 0, palette_row), 0) * weight;\n";
		vertex_transform += "\t\tr1 += texelFetch(palette_tex, ivec2(base_x + 1, palette_row), 0) * weight;\n";
		vertex_transform += "\t\tr2 += texelFetch(palette_tex, ivec2(base_x + 2, palette_row), 0) * weight;\n";
		vertex_transform += "\t}\n";
		vertex_transform += "\tVERTEX = apply_rows4(r0, r1, r2, VERTEX);\n";
		vertex_transform += "\tNORMAL = normalize(apply_rows3(r0, r1, r2, NORMAL));\n";
		if (p_normal_map) {
			vertex_transform += "\tTANGENT = normalize(apply_rows3(r0, r1, r2, TANGENT));\n";
			vertex_transform += "\tBINORMAL = normalize(apply_rows3(r0, r1, r2, BINORMAL));\n";
		}
	}
	code = code.replace("__VERTEX_TRANSFORM__", vertex_transform);
	String fragment_body;
	if (!p_unshaded && p_cull_mode != BaseMaterial3D::CULL_BACK) {
		fragment_body += "\tif (!FRONT_FACING) {\n\t\tNORMAL = -NORMAL;\n\t}\n";
	}
	if (p_has_albedo_tex) {
		fragment_body += "\tvec4 albedo_texel = texture(albedo_tex, UV);\n";
	} else {
		fragment_body += "\tvec4 albedo_texel = vec4(1.0);\n";
	}
	if (p_vertex_color) {
		fragment_body += "\talbedo_texel *= COLOR;\n";
	}
	fragment_body += "\tvec4 albedo = albedo_color * albedo_texel;\n";
	fragment_body += "\tif (lod_debug_tint_enabled) { albedo.rgb = mix(albedo.rgb, lod_debug_pick(v_debug_level), 0.85); }\n";
	fragment_body += "\tALBEDO = albedo.rgb;\n";
	if (!p_unshaded) {
		fragment_body += "\tROUGHNESS = roughness;\n\tMETALLIC = metallic;\n\tSPECULAR = specular;\n";
	}
	if (p_emission_enabled) {
		if (p_has_emission_tex) {
			fragment_body += "\tEMISSION = (emission_color.rgb + texture(emission_tex, UV).rgb) * emission_energy;\n";
		} else {
			fragment_body += "\tEMISSION = emission_color.rgb * emission_energy;\n";
		}
	}
	if (p_normal_map) {
		fragment_body += "\tNORMAL_MAP = texture(normal_tex, UV).rgb;\n\tNORMAL_MAP_DEPTH = normal_scale;\n";
	}
	code = code.replace("__FRAGMENT_BODY__", fragment_body);
	String fragment_alpha;
	if (p_alpha_mode != ALPHA_MODE_NONE) {
		fragment_alpha += "\tALPHA *= albedo.a;\n";
	}
	if (p_alpha_mode == ALPHA_MODE_SCISSOR) {
		fragment_alpha += "\tALPHA_SCISSOR_THRESHOLD = alpha_scissor_threshold;\n";
	}
	code = code.replace("__FRAGMENT_ALPHA__", fragment_alpha);
	Ref<Shader> shader;
	shader.instantiate();
	shader->set_code(code);
	shader_variants[key] = shader;
	return shader;
}

MultiMeshAnimatorRenderer::RigState *MultiMeshAnimatorRenderer::_get_state(ObjectID p_rig_id) const {
	RigState *const *found = rig_states.getptr(p_rig_id);
	return found != nullptr ? *found : nullptr;
}

int MultiMeshAnimatorRenderer::_batch_shadow_setting(const Batch &p_batch) const {
	if (!shadow_casting_enabled) {
		return int(RSE::SHADOW_CASTING_SETTING_OFF);
	}
	return p_batch.cast_shadows;
}

RID MultiMeshAnimatorRenderer::_create_shard_instance(const Batch &p_batch, const RID &p_multimesh) const {
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs == nullptr || !p_multimesh.is_valid()) {
		return RID();
	}
	RID instance = rs->instance_create2(p_multimesh, scenario);
	if (!instance.is_valid()) {
		return RID();
	}
	rs->instance_geometry_set_cast_shadows_setting(instance, RSE::ShadowCastingSetting(_batch_shadow_setting(p_batch)));
	if (p_batch.material.is_valid()) {
		rs->instance_geometry_set_material_override(instance, p_batch.material->get_rid());
	}
	rs->instance_set_visible(instance, active);
	return instance;
}

bool MultiMeshAnimatorRenderer::_create_and_add_batch(RigState *p_state, const Ref<Mesh> &p_mesh,
		const Ref<Material> &p_material, const Transform3D &p_local_transform, int p_cast_shadows, bool p_attachment,
		int p_attachment_bone, const Transform3D &p_attachment_transform, String &r_error) {
	MaterialSpec spec;
	if (!_resolve_batch_material(p_mesh, p_material, spec, r_error)) {
		return false;
	}
	const bool allow_skin_cache = !spec.has_normal_tex &&
			OS::get_singleton()->get_environment("MMA_DISABLE_SKIN_CACHE") != "1";
	const int bone_count = p_state->palette_width / PALETTE_TEXELS_PER_BONE;
	bool use_skin_cache = false;
	if (allow_skin_cache && p_attachment) {
		use_skin_cache = p_attachment_bone >= 0 && p_attachment_bone < bone_count && _can_build_attachment_skin_cache(p_mesh);
	} else if (allow_skin_cache) {
		use_skin_cache = _can_build_skin_cache(p_mesh);
	}
	Ref<Shader> shader = _get_shader_variant(p_attachment, spec.cull_mode, spec.unshaded, spec.alpha_mode, spec.has_normal_tex,
			spec.has_albedo_tex, spec.vertex_color, spec.emission_enabled, spec.has_emission_tex, use_skin_cache);
	if (shader.is_null()) {
		r_error = "failed to create batch shader variant";
		return false;
	}
	const AABB mesh_aabb = p_mesh->get_aabb();
	float local_radius = 0.0f;
	if (p_attachment) {
		local_radius = _aabb_max_origin_radius(p_attachment_transform.xform(mesh_aabb));
	} else {
		float max_bind_origin = 0.0f;
		float max_bind_scale = 1.0f;
		_compute_bind_bounds(p_state->rig->get_bind_pose_data(), max_bind_origin, max_bind_scale);
		local_radius = max_bind_origin + max_bind_scale * _aabb_max_origin_radius(mesh_aabb);
	}
	Batch batch;
	batch.mesh_rid = p_mesh->get_rid();
	batch.local_transform = p_attachment ? Transform3D() : p_local_transform;
	batch.local_transform_identity = batch.local_transform == Transform3D();
	batch.attachment_transform = p_attachment ? p_attachment_transform : Transform3D();
	batch.cast_shadows = p_cast_shadows;
	batch.is_attachment = p_attachment;
	batch.attachment_bone = p_attachment_bone;
	batch.cull_radius = p_state->max_bone_origin + p_state->max_bone_scale * local_radius + 0.05f;
	batch.skin_cache_mesh = use_skin_cache ? p_mesh : Ref<Mesh>();
	batch.skin_cache_capable = use_skin_cache;
	batch.use_skin_cache = use_skin_cache;
	batch.skin_cache_fallback.cull_mode = spec.cull_mode;
	batch.skin_cache_fallback.alpha_mode = spec.alpha_mode;
	batch.skin_cache_fallback.unshaded = spec.unshaded;
	batch.skin_cache_fallback.has_albedo_tex = spec.has_albedo_tex;
	batch.skin_cache_fallback.vertex_color = spec.vertex_color;
	batch.skin_cache_fallback.emission_enabled = spec.emission_enabled;
	batch.skin_cache_fallback.has_emission_tex = spec.has_emission_tex;
	batch.material = _create_batch_material(spec, p_state->palette, Ref<Texture2D>(), shader,
			p_attachment ? p_attachment_bone : -1, p_attachment ? p_attachment_transform : Transform3D());
	if (batch.material.is_null()) {
		r_error = "failed to create batch material";
		return false;
	}
	_apply_lod_debug_material(batch.material);
	p_state->batches.push_back(batch);
	return true;
}

bool MultiMeshAnimatorRenderer::acquire_rig(ObjectID p_rig_id, const Ref<MultiMeshAnimatorRig> &p_rig, String &r_error) {
	if (p_rig.is_null()) {
		r_error = "rig is null";
		return false;
	}
	if (_get_state(p_rig_id) != nullptr) {
		return true;
	}
	RigState *state = memnew(RigState);
	state->rig_id = p_rig_id;
	state->rig = p_rig;
	const LocalVector<MultiMeshAnimatorRig::MeshPart> &body_parts = p_rig->get_compiled_mesh_parts();
	const LocalVector<MultiMeshAnimatorRig::AttachmentPart> &attachment_parts = p_rig->get_compiled_attachment_parts();
	if (body_parts.is_empty() && attachment_parts.is_empty()) {
		rig_states[p_rig_id] = state;
		rig_state_list.push_back(state);
		return true;
	}
	state->palette = _build_palette_texture(*p_rig.ptr(), state->palette_data, state->palette_width, state->palette_height,
			state->max_bone_origin, state->max_bone_scale, r_error);
	if (state->palette.is_null()) {
		memdelete(state);
		return false;
	}
	const int clip_count = state->palette_height / PHASE_BUCKETS;
	state->clip_cache_slots.resize(clip_count);
	for (int i = 0; i < clip_count; i++) {
		state->clip_cache_slots[i] = -1;
	}
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs == nullptr) {
		r_error = "RenderingServer is unavailable";
		_free_state(state);
		return false;
	}
	for (uint32_t i = 0; i < body_parts.size(); i++) {
		const MultiMeshAnimatorRig::MeshPart &part = body_parts[i];
		if (!_create_and_add_batch(state, part.mesh, part.material, part.local_transform, part.cast_shadows,
					false, -1, Transform3D(), r_error)) {
			r_error = vformat("body mesh part '%s': %s", String(part.name), r_error);
			_free_state(state);
			return false;
		}
	}
	for (uint32_t i = 0; i < attachment_parts.size(); i++) {
		const MultiMeshAnimatorRig::AttachmentPart &part = attachment_parts[i];
		if (!_create_and_add_batch(state, part.mesh, part.material, Transform3D(), part.cast_shadows,
					true, part.bone_index, part.local_transform, r_error)) {
			r_error = vformat("attachment mesh part '%s': %s", String(part.name), r_error);
			_free_state(state);
			return false;
		}
	}
	rig_states[p_rig_id] = state;
	rig_state_list.push_back(state);
	return true;
}

void MultiMeshAnimatorRenderer::_free_state(RigState *p_state) {
	if (p_state == nullptr) {
		return;
	}
	RenderingServer *rs = RenderingServer::get_singleton();
	for (uint32_t i = 0; i < p_state->batches.size(); i++) {
		Batch &batch = p_state->batches[i];
		for (uint32_t s = 0; s < batch.shards.size(); s++) {
			SpatialShard &shard = batch.shards[s];
			if (rs != nullptr) {
				if (shard.instance.is_valid()) {
					rs->free_rid(shard.instance);
				}
				if (shard.multimesh.is_valid()) {
					rs->free_rid(shard.multimesh);
				}
			}
			shard.instance = RID();
			shard.multimesh = RID();
		}
	}
	memdelete(p_state);
}

void MultiMeshAnimatorRenderer::_fallback_skin_cache_batch(Batch &r_batch) {
	r_batch.skin_cache_capable = false;
	r_batch.use_skin_cache = false;
	r_batch.skin_cache_texture = Ref<Texture2D>();
	r_batch.skin_cache_vertices = 0;
	r_batch.skin_cache_bytes = 0;
	if (r_batch.material.is_null()) {
		return;
	}
	const SkinCacheFallback &fallback = r_batch.skin_cache_fallback;
	Ref<Shader> shader = _get_shader_variant(r_batch.is_attachment, fallback.cull_mode, fallback.unshaded, fallback.alpha_mode, false,
			fallback.has_albedo_tex, fallback.vertex_color, fallback.emission_enabled, fallback.has_emission_tex, false);
	if (shader.is_valid()) {
		r_batch.material->set_shader(shader);
	}
}

int MultiMeshAnimatorRenderer::_ensure_skin_cache_clip(RigState *p_state, int p_clip_index) {
	if (p_state == nullptr) {
		return 0;
	}
	const int clip_count = p_state->palette_height / PHASE_BUCKETS;
	if (p_clip_index < 0 || p_clip_index >= clip_count || int(p_state->clip_cache_slots.size()) != clip_count) {
		return 0;
	}
	bool has_capable_batch = false;
	for (uint32_t i = 0; i < p_state->batches.size(); i++) {
		if (p_state->batches[i].skin_cache_capable && p_state->batches[i].use_skin_cache) {
			has_capable_batch = true;
			break;
		}
	}
	if (!has_capable_batch) {
		return 0;
	}
	const int existing_slot = p_state->clip_cache_slots[p_clip_index];
	if (existing_slot >= 0) {
		return existing_slot;
	}
	const int new_slot = int(p_state->cached_skin_clips.size());
	p_state->cached_skin_clips.push_back(p_clip_index);
	p_state->clip_cache_slots[p_clip_index] = new_slot;
	for (uint32_t i = 0; i < p_state->batches.size(); i++) {
		Batch &batch = p_state->batches[i];
		if (!batch.skin_cache_capable || !batch.use_skin_cache || batch.skin_cache_mesh.is_null() || batch.material.is_null()) {
			continue;
		}
		int vertex_count = 0;
		int bytes = 0;
		double build_ms = 0.0;
		Ref<Texture2D> texture;
		if (batch.is_attachment) {
			texture = _build_attachment_skin_cache_texture(p_state->palette_data, p_state->palette_width, p_state->palette_height,
					p_state->cached_skin_clips, batch.skin_cache_mesh, batch.attachment_bone, batch.attachment_transform,
					vertex_count, bytes, build_ms);
		} else {
			texture = _build_skin_cache_texture(p_state->palette_data, p_state->palette_width, p_state->palette_height,
					p_state->cached_skin_clips, batch.skin_cache_mesh, vertex_count, bytes, build_ms);
		}
		if (texture.is_null()) {
			_fallback_skin_cache_batch(batch);
			continue;
		}
		batch.skin_cache_texture = texture;
		batch.skin_cache_vertices = vertex_count;
		batch.skin_cache_bytes = bytes;
		batch.skin_cache_build_ms += build_ms;
		batch.material->set_shader_parameter("skin_cache_tex", texture);
	}
	return new_slot;
}

int MultiMeshAnimatorRenderer::_resolve_spatial_shard(RigState *p_state, uint64_t p_shard_key) {
	if (p_state == nullptr) {
		return -1;
	}
	int *existing = p_state->spatial_shard_lookup.getptr(p_shard_key);
	if (existing != nullptr) {
		return *existing;
	}
	if (int(p_state->spatial_shard_lookup.size()) >= SPATIAL_SHARD_MAX_COUNT) {
		p_state->spatial_shard_overflowed = true;
		return p_state->spatial_shard_lookup.is_empty() ? -1 : 0;
	}
	if (!p_state->free_shard_indices.is_empty()) {
		const int reuse_index = p_state->free_shard_indices[p_state->free_shard_indices.size() - 1];
		p_state->free_shard_indices.resize(p_state->free_shard_indices.size() - 1);
		if (reuse_index < 0 || reuse_index >= int(p_state->batches[0].shards.size())) {
			return _ensure_spatial_shard(p_state, p_shard_key);
		}
		for (uint32_t b = 0; b < p_state->batches.size(); b++) {
			SpatialShard &shard = p_state->batches[b].shards[reuse_index];
			shard.entries.clear();
			shard.active_count = 0;
			shard.buffer_dirty = true;
			shard.bounds_dirty = true;
			shard.visible_count_dirty = true;
			shard.cached_bounds = AABB();
			shard.has_cached_bounds = false;
		}
		p_state->spatial_shard_lookup[p_shard_key] = reuse_index;
		return reuse_index;
	}
	return _ensure_spatial_shard(p_state, p_shard_key);
}

void MultiMeshAnimatorRenderer::_release_shard_if_empty(RigState *p_state, int p_shard_index, uint64_t p_cell_key) {
	if (p_state == nullptr || p_state->batches.is_empty()) {
		return;
	}
	if (p_shard_index < 0 || p_shard_index >= int(p_state->batches[0].shards.size())) {
		return;
	}
	if (!p_state->batches[0].shards[p_shard_index].entries.is_empty()) {
		return;
	}
	int *found = p_state->spatial_shard_lookup.getptr(p_cell_key);
	if (found != nullptr && *found == p_shard_index) {
		p_state->spatial_shard_lookup.erase(p_cell_key);
	}
	for (int i = 0; i < int(p_state->free_shard_indices.size()); i++) {
		if (p_state->free_shard_indices[i] == p_shard_index) {
			return;
		}
	}
	p_state->free_shard_indices.push_back(p_shard_index);
}

int MultiMeshAnimatorRenderer::_ensure_spatial_shard(RigState *p_state, uint64_t p_shard_key) {
	if (p_state == nullptr) {
		return -1;
	}
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs == nullptr) {
		return -1;
	}
	const int new_index = int(p_state->spatial_shard_lookup.size());
	uint32_t created_batches = 0;
	bool failed = false;
	for (uint32_t i = 0; i < p_state->batches.size(); i++) {
		Batch &batch = p_state->batches[i];
		SpatialShard shard;
		shard.multimesh = rs->multimesh_create();
		if (!shard.multimesh.is_valid()) {
			failed = true;
			break;
		}
		shard.instance = _create_shard_instance(batch, shard.multimesh);
		if (!shard.instance.is_valid()) {
			rs->free_rid(shard.multimesh);
			failed = true;
			break;
		}
		batch.shards.push_back(shard);
		created_batches++;
	}
	if (failed) {
		for (uint32_t i = 0; i < created_batches; i++) {
			Batch &batch = p_state->batches[i];
			SpatialShard &shard = batch.shards[batch.shards.size() - 1];
			if (shard.instance.is_valid()) {
				rs->free_rid(shard.instance);
			}
			if (shard.multimesh.is_valid()) {
				rs->free_rid(shard.multimesh);
			}
			batch.shards.resize(batch.shards.size() - 1);
		}
		return -1;
	}
	p_state->spatial_shard_lookup[p_shard_key] = new_index;
	return new_index;
}

void MultiMeshAnimatorRenderer::release_rig(ObjectID p_rig_id) {
	RigState **found = rig_states.getptr(p_rig_id);
	if (found == nullptr) {
		return;
	}
	RigState *state = *found;
	rig_states.erase(p_rig_id);
	for (uint32_t i = 0; i < rig_state_list.size(); i++) {
		if (rig_state_list[i] == state) {
			rig_state_list.remove_at(i);
			break;
		}
	}
	_free_state(state);
}

void MultiMeshAnimatorRenderer::_ensure_entity_local_slots(RigState *p_state, uint32_t p_local_index) {
	if (p_state == nullptr) {
		return;
	}
	if (p_local_index < uint32_t(p_state->entity_shard_indices.size())) {
		return;
	}
	const uint32_t old_size = p_state->entity_shard_indices.size();
	const uint32_t new_capacity = p_local_index + 1;
	p_state->entity_shard_indices.resize(new_capacity);
	p_state->entity_cell_keys.resize(new_capacity);
	p_state->entity_dense_slots.resize(new_capacity);
	for (uint32_t i = old_size; i < new_capacity; i++) {
		p_state->entity_shard_indices[i] = -1;
		p_state->entity_cell_keys[i] = 0;
		p_state->entity_dense_slots[i] = -1;
	}
}

int32_t MultiMeshAnimatorRenderer::_find_dense(const LocalVector<int32_t> &p_dense_slots, uint32_t p_local_index) const {
	if (p_local_index >= uint32_t(p_dense_slots.size())) {
		return -1;
	}
	return p_dense_slots[p_local_index];
}

void MultiMeshAnimatorRenderer::_activate_dense(SpatialShard &r_shard, LocalVector<int32_t> &r_dense_slots, int32_t p_dense) {
	if (p_dense < 0 || p_dense >= int(r_shard.entries.size())) {
		return;
	}
	if (r_shard.entries[p_dense].active) {
		return;
	}
	const int target = r_shard.active_count;
	if (p_dense != target) {
		BatchEntry temp = r_shard.entries[target];
		r_shard.entries[target] = r_shard.entries[p_dense];
		r_shard.entries[p_dense] = temp;
		r_dense_slots[r_shard.entries[target].local_index] = target;
		r_dense_slots[r_shard.entries[p_dense].local_index] = p_dense;
	}
	r_shard.entries[target].active = true;
	r_shard.active_count++;
	r_shard.visible_count_dirty = true;
	r_shard.buffer_dirty = true;
	r_shard.bounds_dirty = true;
}

void MultiMeshAnimatorRenderer::_deactivate_dense(SpatialShard &r_shard, LocalVector<int32_t> &r_dense_slots, int32_t p_dense) {
	if (p_dense < 0 || p_dense >= int(r_shard.entries.size())) {
		return;
	}
	if (!r_shard.entries[p_dense].active) {
		return;
	}
	const int last_active = r_shard.active_count - 1;
	if (p_dense != last_active) {
		BatchEntry temp = r_shard.entries[last_active];
		r_shard.entries[last_active] = r_shard.entries[p_dense];
		r_shard.entries[p_dense] = temp;
		r_dense_slots[r_shard.entries[last_active].local_index] = last_active;
		r_dense_slots[r_shard.entries[p_dense].local_index] = p_dense;
	}
	r_shard.entries[last_active].active = false;
	r_shard.active_count--;
	r_shard.visible_count_dirty = true;
	r_shard.buffer_dirty = true;
	r_shard.bounds_dirty = true;
}

void MultiMeshAnimatorRenderer::_remove_entry_dense(SpatialShard &r_shard, LocalVector<int32_t> &r_dense_slots, int32_t p_dense, uint32_t p_local_index) {
	if (p_dense < 0 || p_dense >= int(r_shard.entries.size())) {
		return;
	}
	const bool was_active = r_shard.entries[p_dense].active;
	if (was_active) {
		const int last_active = r_shard.active_count - 1;
		if (p_dense != last_active) {
			BatchEntry temp = r_shard.entries[last_active];
			r_shard.entries[last_active] = r_shard.entries[p_dense];
			r_shard.entries[p_dense] = temp;
			r_dense_slots[r_shard.entries[last_active].local_index] = last_active;
			r_dense_slots[r_shard.entries[p_dense].local_index] = p_dense;
		}
		r_shard.entries[last_active].active = false;
		r_shard.active_count--;
		p_dense = last_active;
	}
	const int last = int(r_shard.entries.size()) - 1;
	if (p_dense != last) {
		r_shard.entries[p_dense] = r_shard.entries[last];
		r_dense_slots[r_shard.entries[p_dense].local_index] = p_dense;
	}
	r_shard.entries.resize(last);
	r_dense_slots[p_local_index] = -1;
	r_shard.buffer_dirty = true;
	r_shard.visible_count_dirty = true;
	r_shard.bounds_dirty = true;
}

uint32_t MultiMeshAnimatorRenderer::add_entity(ObjectID p_rig_id, const Transform3D &p_transform,
		float p_phase_offset, float p_clip_row, float p_phase_rate, bool p_visible, String &r_error) {
	RigState *state = _get_state(p_rig_id);
	if (state == nullptr) {
		r_error = "rig render state not acquired";
		return UINT32_MAX;
	}
	const uint64_t cell_key = _spatial_shard_cell_key(p_transform, spatial_shard_cell_size);
	const int shard_index = _resolve_spatial_shard(state, cell_key);
	if (shard_index < 0) {
		r_error = "failed to create spatial shard";
		return UINT32_MAX;
	}
	uint32_t local_index = 0;
	if (state->free_local_indices.is_empty()) {
		local_index = state->next_local_index++;
	} else {
		local_index = state->free_local_indices[state->free_local_indices.size() - 1];
		state->free_local_indices.resize(state->free_local_indices.size() - 1);
	}
	_ensure_entity_local_slots(state, local_index);
	state->entity_shard_indices[local_index] = shard_index;
	state->entity_cell_keys[local_index] = cell_key;
	LocalVector<int32_t> &dense_slots = state->entity_dense_slots;
	const int clip_index = int(Math::floor(p_clip_row + 0.5));
	const int skin_cache_slot = _ensure_skin_cache_clip(state, clip_index);
	for (uint32_t i = 0; i < state->batches.size(); i++) {
		Batch &batch = state->batches[i];
		SpatialShard &shard = batch.shards[shard_index];
		BatchEntry entry;
		entry.local_index = local_index;
		entry.transform = batch.local_transform_identity ? p_transform : p_transform * batch.local_transform;
		entry.phase_offset = p_phase_offset;
		entry.clip_row = p_clip_row;
		entry.phase_rate = p_phase_rate;
		entry.transition_alpha = 1.0f;
		entry.skin_cache_slot = skin_cache_slot;
		entry.active = false;
		const int dense = int(shard.entries.size());
		shard.entries.push_back(entry);
		dense_slots[local_index] = dense;
		shard.buffer_dirty = true;
		shard.visible_count_dirty = true;
		if (p_visible) {
			_activate_dense(shard, dense_slots, dense);
		}
	}
	return local_index;
}

void MultiMeshAnimatorRenderer::remove_entity(ObjectID p_rig_id, uint32_t p_local_index) {
	RigState *state = _get_state(p_rig_id);
	if (state == nullptr) {
		return;
	}
	if (p_local_index >= uint32_t(state->entity_shard_indices.size())) {
		return;
	}
	const int shard_index = state->entity_shard_indices[p_local_index];
	if (shard_index < 0) {
		return;
	}
	if (state->batches.is_empty() || shard_index >= int(state->batches[0].shards.size())) {
		return;
	}
	const uint64_t old_cell_key = state->entity_cell_keys[p_local_index];
	const int32_t dense = _find_dense(state->entity_dense_slots, p_local_index);
	if (dense < 0) {
		return;
	}
	for (uint32_t i = 0; i < state->batches.size(); i++) {
		Batch &batch = state->batches[i];
		if (shard_index < int(batch.shards.size())) {
			_remove_entry_dense(batch.shards[shard_index], state->entity_dense_slots, dense, p_local_index);
		}
	}
	_release_shard_if_empty(state, shard_index, old_cell_key);
	state->entity_shard_indices[p_local_index] = -1;
	state->entity_cell_keys[p_local_index] = 0;
	state->free_local_indices.push_back(p_local_index);
}

void MultiMeshAnimatorRenderer::_apply_entity_transform(RigState *p_state, uint32_t p_local_index, const Transform3D &p_transform) {
	if (p_state == nullptr) {
		return;
	}
	if (p_local_index >= uint32_t(p_state->entity_shard_indices.size())) {
		return;
	}
	const int old_shard_index = p_state->entity_shard_indices[p_local_index];
	if (old_shard_index < 0) {
		return;
	}
	if (p_state->batches.is_empty() || old_shard_index >= int(p_state->batches[0].shards.size())) {
		return;
	}
	const uint64_t old_cell_key = p_state->entity_cell_keys[p_local_index];
	int new_shard_index = old_shard_index;
	const uint64_t cell_key = _spatial_shard_cell_key(p_transform, spatial_shard_cell_size);
	if (cell_key != old_cell_key) {
		const int resolved_shard = _resolve_spatial_shard(p_state, cell_key);
		if (resolved_shard >= 0) {
			new_shard_index = resolved_shard;
			p_state->entity_cell_keys[p_local_index] = cell_key;
		}
	}
	const int32_t dense = _find_dense(p_state->entity_dense_slots, p_local_index);
	if (dense < 0) {
		return;
	}
	LocalVector<int32_t> &dense_slots = p_state->entity_dense_slots;
	if (new_shard_index == old_shard_index) {
		for (uint32_t i = 0; i < p_state->batches.size(); i++) {
			Batch &batch = p_state->batches[i];
			if (old_shard_index >= int(batch.shards.size())) {
				continue;
			}
			SpatialShard &shard = batch.shards[old_shard_index];
			shard.entries[dense].transform = batch.local_transform_identity ? p_transform : p_transform * batch.local_transform;
			shard.buffer_dirty = true;
			shard.bounds_dirty = true;
		}
		return;
	}
	if (new_shard_index >= int(p_state->batches[0].shards.size())) {
		return;
	}
	for (uint32_t i = 0; i < p_state->batches.size(); i++) {
		Batch &batch = p_state->batches[i];
		if (old_shard_index >= int(batch.shards.size()) || new_shard_index >= int(batch.shards.size())) {
			continue;
		}
		SpatialShard &old_shard = batch.shards[old_shard_index];
		BatchEntry entry = old_shard.entries[dense];
		const bool was_active = entry.active;
		entry.transform = batch.local_transform_identity ? p_transform : p_transform * batch.local_transform;
		entry.active = false;
		_remove_entry_dense(old_shard, dense_slots, dense, p_local_index);
		SpatialShard &new_shard = batch.shards[new_shard_index];
		const int new_dense = int(new_shard.entries.size());
		new_shard.entries.push_back(entry);
		dense_slots[p_local_index] = new_dense;
		new_shard.buffer_dirty = true;
		new_shard.visible_count_dirty = true;
		new_shard.bounds_dirty = true;
		if (was_active) {
			_activate_dense(new_shard, dense_slots, new_dense);
		}
	}
	p_state->entity_shard_indices[p_local_index] = new_shard_index;
	_release_shard_if_empty(p_state, old_shard_index, old_cell_key);
}

void MultiMeshAnimatorRenderer::_maybe_auto_coarsen_spatial_shards() {
	bool overflowed = false;
	for (uint32_t i = 0; i < rig_state_list.size(); i++) {
		if (rig_state_list[i]->spatial_shard_overflowed) {
			overflowed = true;
			break;
		}
	}
	if (!overflowed) {
		return;
	}
	float max_span = 0.0f;
	for (uint32_t i = 0; i < rig_state_list.size(); i++) {
		RigState *state = rig_state_list[i];
		state->spatial_shard_overflowed = false;
		bool any = false;
		int32_t min_cx = 0;
		int32_t max_cx = 0;
		int32_t min_cz = 0;
		int32_t max_cz = 0;
		const uint32_t count = uint32_t(state->entity_shard_indices.size());
		for (uint32_t e = 0; e < count; e++) {
			if (state->entity_shard_indices[e] < 0) {
				continue;
			}
			const uint64_t key = state->entity_cell_keys[e];
			const int32_t cx = int32_t(uint32_t(key >> 32));
			const int32_t cz = int32_t(uint32_t(key & 0xffffffffu));
			if (!any) {
				min_cx = max_cx = cx;
				min_cz = max_cz = cz;
				any = true;
			} else {
				min_cx = MIN(min_cx, cx);
				max_cx = MAX(max_cx, cx);
				min_cz = MIN(min_cz, cz);
				max_cz = MAX(max_cz, cz);
			}
		}
		if (!any) {
			continue;
		}
		const float span_x = float(max_cx - min_cx + 1) * spatial_shard_cell_size;
		const float span_z = float(max_cz - min_cz + 1) * spatial_shard_cell_size;
		max_span = MAX(max_span, MAX(span_x, span_z));
	}
	if (!(max_span > 0.0f)) {
		return;
	}
	float candidate = max_span / float(SPATIAL_SHARD_AUTO_TARGET_AXIS_CELLS);
	candidate = Math::ceil(candidate / 4.0f) * 4.0f;
	candidate = MIN(candidate, MAX_SPATIAL_SHARD_CELL_SIZE);
	if (candidate <= spatial_shard_cell_size + 0.01f) {
		return;
	}
	spatial_shard_cell_size = candidate;
	spatial_shard_auto_coarsen_count++;
	for (uint32_t i = 0; i < rig_state_list.size(); i++) {
		_rebin_rig_spatial_shards(rig_state_list[i]);
	}
}

void MultiMeshAnimatorRenderer::_rebin_rig_spatial_shards(RigState *p_state) {
	if (p_state == nullptr || p_state->batches.is_empty()) {
		return;
	}
	struct SavedEntity {
		uint32_t local_index = 0;
		Transform3D entity_transform;
		BatchEntry entry;
		bool active = false;
	};
	LocalVector<SavedEntity> saved_entities;
	Batch &reference_batch = p_state->batches[0];
	for (uint32_t s = 0; s < reference_batch.shards.size(); s++) {
		const SpatialShard &old_shard = reference_batch.shards[s];
		for (uint32_t e = 0; e < old_shard.entries.size(); e++) {
			const BatchEntry &entry = old_shard.entries[e];
			SavedEntity saved;
			saved.local_index = entry.local_index;
			saved.entity_transform = reference_batch.local_transform_identity ? entry.transform : entry.transform * reference_batch.local_transform.affine_inverse();
			saved.entry = entry;
			saved.entry.active = false;
			saved.active = entry.active;
			saved_entities.push_back(saved);
		}
	}
	RenderingServer *rs = RenderingServer::get_singleton();
	for (uint32_t b = 0; b < p_state->batches.size(); b++) {
		Batch &batch = p_state->batches[b];
		if (rs != nullptr) {
			for (uint32_t s = 0; s < batch.shards.size(); s++) {
				SpatialShard &shard = batch.shards[s];
				if (shard.instance.is_valid()) {
					rs->free_rid(shard.instance);
				}
				if (shard.multimesh.is_valid()) {
					rs->free_rid(shard.multimesh);
				}
			}
		}
		batch.shards.clear();
	}
	p_state->spatial_shard_lookup.clear();
	p_state->free_shard_indices.clear();
	for (uint32_t i = 0; i < p_state->entity_shard_indices.size(); i++) {
		p_state->entity_shard_indices[i] = -1;
		p_state->entity_cell_keys[i] = 0;
		p_state->entity_dense_slots[i] = -1;
	}
	for (uint32_t i = 0; i < saved_entities.size(); i++) {
		SavedEntity &saved = saved_entities[i];
		const uint64_t cell_key = _spatial_shard_cell_key(saved.entity_transform, spatial_shard_cell_size);
		const int shard_index = _resolve_spatial_shard(p_state, cell_key);
		if (shard_index < 0 || p_state->batches.is_empty() || shard_index >= int(p_state->batches[0].shards.size())) {
			continue;
		}
		_ensure_entity_local_slots(p_state, saved.local_index);
		if (saved.local_index < uint32_t(p_state->entity_shard_indices.size())) {
			p_state->entity_shard_indices[saved.local_index] = shard_index;
			p_state->entity_cell_keys[saved.local_index] = cell_key;
		}
		for (uint32_t b = 0; b < p_state->batches.size(); b++) {
			Batch &batch = p_state->batches[b];
			SpatialShard &shard = batch.shards[shard_index];
			BatchEntry entry = saved.entry;
			entry.transform = batch.local_transform_identity ? saved.entity_transform : saved.entity_transform * batch.local_transform;
			const int dense = int(shard.entries.size());
			shard.entries.push_back(entry);
			p_state->entity_dense_slots[saved.local_index] = dense;
			shard.buffer_dirty = true;
			shard.visible_count_dirty = true;
			shard.bounds_dirty = true;
			if (saved.active) {
				_activate_dense(shard, p_state->entity_dense_slots, dense);
			}
		}
	}
}

void MultiMeshAnimatorRenderer::set_spatial_shard_cell_size(float p_cell_size) {
	if (!Math::is_finite(p_cell_size)) {
		ERR_PRINT("MultiMeshAnimatorRenderer: spatial shard cell size must be finite.");
		return;
	}
	if (p_cell_size < MIN_SPATIAL_SHARD_CELL_SIZE || p_cell_size > MAX_SPATIAL_SHARD_CELL_SIZE) {
		ERR_PRINT(vformat("MultiMeshAnimatorRenderer: spatial shard cell size %.2f is outside [%.1f, %.1f] metres.", p_cell_size, MIN_SPATIAL_SHARD_CELL_SIZE, MAX_SPATIAL_SHARD_CELL_SIZE));
		return;
	}
	if (spatial_shard_cell_size == p_cell_size) {
		return;
	}
	spatial_shard_cell_size = p_cell_size;
	spatial_shard_auto_coarsen_count = 0;
	for (uint32_t i = 0; i < rig_state_list.size(); i++) {
		rig_state_list[i]->spatial_shard_overflowed = false;
		_rebin_rig_spatial_shards(rig_state_list[i]);
	}
}

void MultiMeshAnimatorRenderer::set_entity_transform(ObjectID p_rig_id, uint32_t p_local_index, const Transform3D &p_transform) {
	_apply_entity_transform(_get_state(p_rig_id), p_local_index, p_transform);
}

void MultiMeshAnimatorRenderer::set_entity_transforms(ObjectID p_rig_id, const uint32_t *p_local_indices, const Transform3D *p_transforms, int p_count) {
	if (p_count <= 0 || p_local_indices == nullptr || p_transforms == nullptr) {
		return;
	}
	RigState *state = _get_state(p_rig_id);
	if (state == nullptr) {
		return;
	}
	for (int i = 0; i < p_count; i++) {
		_apply_entity_transform(state, p_local_indices[i], p_transforms[i]);
	}
}

void MultiMeshAnimatorRenderer::set_entity_visibility(ObjectID p_rig_id, uint32_t p_local_index, bool p_visible) {
	RigState *state = _get_state(p_rig_id);
	if (state == nullptr) {
		return;
	}
	if (p_local_index >= uint32_t(state->entity_shard_indices.size())) {
		return;
	}
	const int shard_index = state->entity_shard_indices[p_local_index];
	if (shard_index < 0) {
		return;
	}
	const int32_t dense = _find_dense(state->entity_dense_slots, p_local_index);
	if (dense < 0) {
		return;
	}
	for (uint32_t i = 0; i < state->batches.size(); i++) {
		Batch &batch = state->batches[i];
		if (shard_index >= int(batch.shards.size())) {
			continue;
		}
		SpatialShard &shard = batch.shards[shard_index];
		if (p_visible) {
			_activate_dense(shard, state->entity_dense_slots, dense);
		} else {
			_deactivate_dense(shard, state->entity_dense_slots, dense);
		}
	}
}

void MultiMeshAnimatorRenderer::_apply_lod_debug_material(const Ref<ShaderMaterial> &p_material) const {
	if (p_material.is_null()) {
		return;
	}
	p_material->set_shader_parameter("lod_debug_tint_enabled", lod_debug_enabled);
	for (int i = 0; i < 9; i++) {
		p_material->set_shader_parameter(String("lod_debug_color_") + itos(i), lod_debug_colors[i]);
	}
}

void MultiMeshAnimatorRenderer::set_lod_debug_tint(bool p_enabled, const Color *p_colors) {
	lod_debug_enabled = p_enabled;
	if (p_colors != nullptr) {
		for (int i = 0; i < 9; i++) {
			lod_debug_colors[i] = p_colors[i];
		}
	}
	for (RigState *state : rig_state_list) {
		for (uint32_t i = 0; i < state->batches.size(); i++) {
			_apply_lod_debug_material(state->batches[i].material);
		}
	}
}

void MultiMeshAnimatorRenderer::set_entity_lod(ObjectID p_rig_id, uint32_t p_local_index,
		int p_animation_lod, int p_debug_level) {
	RigState *state = _get_state(p_rig_id);
	if (state == nullptr || p_local_index >= uint32_t(state->entity_shard_indices.size())) {
		return;
	}
	const int shard_index = state->entity_shard_indices[p_local_index];
	if (shard_index < 0) {
		return;
	}
	const int32_t dense = _find_dense(state->entity_dense_slots, p_local_index);
	if (dense < 0) {
		return;
	}
	const uint8_t animation_lod = uint8_t(CLAMP(p_animation_lod, 0, 8));
	const uint8_t debug_level = uint8_t(CLAMP(p_debug_level, 0, 8));
	for (uint32_t i = 0; i < state->batches.size(); i++) {
		Batch &batch = state->batches[i];
		if (shard_index >= int(batch.shards.size())) {
			continue;
		}
		BatchEntry &entry = batch.shards[shard_index].entries[dense];
		if (entry.animation_lod == animation_lod && entry.debug_lod_level == debug_level) {
			continue;
		}
		entry.animation_lod = animation_lod;
		entry.debug_lod_level = debug_level;
		batch.shards[shard_index].buffer_dirty = true;
	}
}

void MultiMeshAnimatorRenderer::set_entity_animation(ObjectID p_rig_id, uint32_t p_local_index,
		float p_phase_offset, float p_clip_row, float p_phase_rate) {
	RigState *state = _get_state(p_rig_id);
	if (state == nullptr) {
		return;
	}
	if (p_local_index >= uint32_t(state->entity_shard_indices.size())) {
		return;
	}
	const int shard_index = state->entity_shard_indices[p_local_index];
	if (shard_index < 0) {
		return;
	}
	const int32_t dense = _find_dense(state->entity_dense_slots, p_local_index);
	if (dense < 0) {
		return;
	}
	const int clip_index = int(Math::floor(p_clip_row + 0.5));
	const int skin_cache_slot = _ensure_skin_cache_clip(state, clip_index);
	for (uint32_t i = 0; i < state->batches.size(); i++) {
		Batch &batch = state->batches[i];
		if (shard_index >= int(batch.shards.size())) {
			continue;
		}
		SpatialShard &shard = batch.shards[shard_index];
		shard.entries[dense].phase_offset = p_phase_offset;
		shard.entries[dense].clip_row = p_clip_row;
		shard.entries[dense].phase_rate = p_phase_rate;
		shard.entries[dense].skin_cache_slot = skin_cache_slot;
		shard.buffer_dirty = true;
	}
}

void MultiMeshAnimatorRenderer::set_entity_transition_alpha(ObjectID p_rig_id, uint32_t p_local_index, float p_alpha) {
	RigState *state = _get_state(p_rig_id);
	if (state == nullptr || p_local_index >= uint32_t(state->entity_shard_indices.size())) {
		return;
	}
	const int shard_index = state->entity_shard_indices[p_local_index];
	if (shard_index < 0) {
		return;
	}
	const int32_t dense = _find_dense(state->entity_dense_slots, p_local_index);
	if (dense < 0) {
		return;
	}
	const float alpha = CLAMP(p_alpha, 0.0f, 1.0f);
	for (uint32_t i = 0; i < state->batches.size(); i++) {
		Batch &batch = state->batches[i];
		if (shard_index >= int(batch.shards.size())) {
			continue;
		}
		SpatialShard &shard = batch.shards[shard_index];
		shard.entries[dense].transition_alpha = alpha;
		shard.buffer_dirty = true;
	}
}

void MultiMeshAnimatorRenderer::set_scenario(RID p_scenario) {
	if (scenario == p_scenario) {
		return;
	}
	scenario = p_scenario;
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs == nullptr) {
		return;
	}
	for (uint32_t i = 0; i < rig_state_list.size(); i++) {
		RigState *state = rig_state_list[i];
		for (uint32_t b = 0; b < state->batches.size(); b++) {
			for (uint32_t s = 0; s < state->batches[b].shards.size(); s++) {
				SpatialShard &shard = state->batches[b].shards[s];
				if (shard.instance.is_valid()) {
					rs->instance_set_scenario(shard.instance, scenario);
				}
			}
		}
	}
}

void MultiMeshAnimatorRenderer::set_active(bool p_active) {
	if (active == p_active) {
		return;
	}
	active = p_active;
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs == nullptr) {
		return;
	}
	for (uint32_t i = 0; i < rig_state_list.size(); i++) {
		RigState *state = rig_state_list[i];
		for (uint32_t b = 0; b < state->batches.size(); b++) {
			for (uint32_t s = 0; s < state->batches[b].shards.size(); s++) {
				SpatialShard &shard = state->batches[b].shards[s];
				if (shard.instance.is_valid()) {
					rs->instance_set_visible(shard.instance, active);
				}
			}
		}
	}
}

void MultiMeshAnimatorRenderer::set_shadow_casting_enabled(bool p_enabled) {
	if (shadow_casting_enabled == p_enabled) {
		return;
	}
	shadow_casting_enabled = p_enabled;
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs == nullptr) {
		return;
	}
	for (uint32_t i = 0; i < rig_state_list.size(); i++) {
		RigState *state = rig_state_list[i];
		for (uint32_t b = 0; b < state->batches.size(); b++) {
			Batch &batch = state->batches[b];
			for (uint32_t s = 0; s < batch.shards.size(); s++) {
				SpatialShard &shard = batch.shards[s];
				if (shard.instance.is_valid()) {
					rs->instance_geometry_set_cast_shadows_setting(shard.instance, RSE::ShadowCastingSetting(_batch_shadow_setting(batch)));
				}
			}
		}
	}
}

void MultiMeshAnimatorRenderer::_apply_shard_bounds(SpatialShard &r_shard, bool p_has_bounds, const AABB &p_bounds) {
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs == nullptr || !r_shard.multimesh.is_valid() || !r_shard.instance.is_valid()) {
		return;
	}
	if (!p_has_bounds) {
		if (!r_shard.has_cached_bounds) {
			return;
		}
		rs->multimesh_set_custom_aabb(r_shard.multimesh, AABB());
		rs->instance_set_custom_aabb(r_shard.instance, AABB());
		r_shard.cached_bounds = AABB();
		r_shard.has_cached_bounds = false;
		return;
	}
	if (!r_shard.has_cached_bounds) {
		r_shard.cached_bounds = p_bounds;
		r_shard.has_cached_bounds = true;
		rs->multimesh_set_custom_aabb(r_shard.multimesh, p_bounds);
		rs->instance_set_custom_aabb(r_shard.instance, p_bounds);
		return;
	}
	if (r_shard.cached_bounds.encloses(p_bounds)) {
		return;
	}
	AABB merged = r_shard.cached_bounds;
	merged.merge_with(p_bounds);
	const Vector3 inner = p_bounds.size;
	const Vector3 outer = merged.size;
	const bool horizontally_bloated = outer.x > inner.x * 2.0f + 1.0f && outer.z > inner.z * 2.0f + 1.0f;
	const bool vertically_bloated = outer.y > inner.y * 2.0f + 8.0f;
	if (horizontally_bloated || vertically_bloated) {
		merged = p_bounds;
	}
	r_shard.cached_bounds = merged;
	rs->multimesh_set_custom_aabb(r_shard.multimesh, merged);
	rs->instance_set_custom_aabb(r_shard.instance, merged);
}

void MultiMeshAnimatorRenderer::_flush_shard(const Batch &p_batch, SpatialShard &r_shard) {
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs == nullptr || !r_shard.multimesh.is_valid() || !r_shard.instance.is_valid()) {
		return;
	}
	if (r_shard.topology_dirty) {
		rs->multimesh_set_mesh(r_shard.multimesh, p_batch.mesh_rid);
		rs->instance_set_base(r_shard.instance, r_shard.multimesh);
		if (p_batch.material.is_valid()) {
			rs->instance_geometry_set_material_override(r_shard.instance, p_batch.material->get_rid());
		}
		rs->instance_geometry_set_cast_shadows_setting(r_shard.instance, RSE::ShadowCastingSetting(_batch_shadow_setting(p_batch)));
		rs->instance_set_visible(r_shard.instance, active);
		r_shard.topology_dirty = false;
		r_shard.visible_count_dirty = true;
		r_shard.bounds_dirty = true;
		r_shard.buffer_dirty = true;
	}
	const int count = int(r_shard.entries.size());
	if (count > r_shard.multimesh_capacity) {
		int new_capacity = MAX(r_shard.multimesh_capacity, 4);
		while (new_capacity < count) {
			new_capacity *= 2;
		}
		rs->multimesh_allocate_data(r_shard.multimesh, new_capacity, RSE::MULTIMESH_TRANSFORM_3D, false, true);
		rs->multimesh_set_mesh(r_shard.multimesh, p_batch.mesh_rid);
		r_shard.multimesh_capacity = new_capacity;
		r_shard.buffer_dirty = true;
		r_shard.visible_count_dirty = true;
	}
	if (r_shard.visible_count_dirty) {
		rs->multimesh_set_visible_instances(r_shard.multimesh, r_shard.active_count);
		r_shard.visible_count_dirty = false;
	}
	const bool pack_buffer = r_shard.buffer_dirty;
	const bool bounds_in_pack = pack_buffer && r_shard.bounds_dirty && r_shard.active_count > 0;
	AABB packed_bounds;
	bool has_packed_bounds = false;
	if (pack_buffer) {
		const int capacity = r_shard.multimesh_capacity;
		r_shard.buffer.resize(capacity * 16);
		float *out = r_shard.buffer.ptrw();
		for (int i = 0; i < r_shard.active_count; i++) {
			const BatchEntry &entry = r_shard.entries[i];
			const Transform3D &t = entry.transform;
			float *dst = out + i * 16;
			dst[0] = t.basis.rows[0][0];
			dst[1] = t.basis.rows[0][1];
			dst[2] = t.basis.rows[0][2];
			dst[3] = t.origin.x;
			dst[4] = t.basis.rows[1][0];
			dst[5] = t.basis.rows[1][1];
			dst[6] = t.basis.rows[1][2];
			dst[7] = t.origin.y;
			dst[8] = t.basis.rows[2][0];
			dst[9] = t.basis.rows[2][1];
			dst[10] = t.basis.rows[2][2];
			dst[11] = t.origin.z;
			dst[12] = entry.phase_offset;
			const int lod_code = int(entry.animation_lod) + int(entry.debug_lod_level) * 16;
			dst[13] = entry.clip_row + float(lod_code) / 512.0f;
			dst[14] = entry.phase_rate;
			dst[15] = float(entry.skin_cache_slot) + CLAMP(entry.transition_alpha, 0.0f, 1.0f) * 0.499f;
			if (bounds_in_pack) {
				const float radius = p_batch.cull_radius * _transform_max_scale(t);
				const Vector3 extent(radius, radius, radius);
				const AABB instance_bounds(t.origin - extent, extent * 2.0f);
				if (!has_packed_bounds) {
					packed_bounds = instance_bounds;
					has_packed_bounds = true;
				} else {
					packed_bounds.merge_with(instance_bounds);
				}
			}
		}
		for (int i = r_shard.active_count; i < capacity; i++) {
			float *dst = out + i * 16;
			for (int j = 0; j < 16; j++) {
				dst[j] = 0.0f;
			}
		}
		if (bounds_in_pack) {
			_apply_shard_bounds(r_shard, has_packed_bounds, packed_bounds);
			r_shard.bounds_dirty = false;
		}
		if (capacity > 0) {
			rs->multimesh_set_buffer(r_shard.multimesh, r_shard.buffer);
		}
		r_shard.buffer_dirty = false;
	}
	if (r_shard.bounds_dirty) {
		if (r_shard.active_count <= 0) {
			_apply_shard_bounds(r_shard, false, AABB());
		} else {
			bool has_bounds = false;
			AABB bounds;
			for (int i = 0; i < r_shard.active_count; i++) {
				const Transform3D &transform = r_shard.entries[i].transform;
				const float radius = p_batch.cull_radius * _transform_max_scale(transform);
				const Vector3 extent(radius, radius, radius);
				const AABB instance_bounds(transform.origin - extent, extent * 2.0f);
				if (!has_bounds) {
					bounds = instance_bounds;
					has_bounds = true;
				} else {
					bounds.merge_with(instance_bounds);
				}
			}
			_apply_shard_bounds(r_shard, has_bounds, bounds);
		}
		r_shard.bounds_dirty = false;
	}
}

void MultiMeshAnimatorRenderer::_flush_batch(Batch &r_batch, double p_timeline_time) {
	for (uint32_t s = 0; s < r_batch.shards.size(); s++) {
		_flush_shard(r_batch, r_batch.shards[s]);
	}
	if (r_batch.material.is_valid()) {
		r_batch.material->set_shader_parameter("timeline_time", float(p_timeline_time));
	}
}

void MultiMeshAnimatorRenderer::flush(double p_timeline_time) {
	_maybe_auto_coarsen_spatial_shards();
	for (uint32_t i = 0; i < rig_state_list.size(); i++) {
		RigState *state = rig_state_list[i];
		for (uint32_t b = 0; b < state->batches.size(); b++) {
			_flush_batch(state->batches[b], p_timeline_time);
		}
	}
}

Dictionary MultiMeshAnimatorRenderer::get_statistics() const {
	Dictionary stats;
	int batch_count = 0;
	int body_batch_count = 0;
	int attachment_batch_count = 0;
	int palette_count = 0;
	int entry_count = 0;
	int active_entry_count = 0;
	int attachment_entry_count = 0;
	int active_attachment_entry_count = 0;
	int upload_bytes = 0;
	int dirty_batches = 0;
	int spatial_shards = 0;
	int skin_cache_textures = 0;
	int skin_cache_vertices = 0;
	int skin_cache_bytes = 0;
	double skin_cache_build_ms = 0.0;
	for (uint32_t i = 0; i < rig_state_list.size(); i++) {
		const RigState *state = rig_state_list[i];
		if (state->palette.is_valid()) {
			palette_count++;
		}
		for (uint32_t b = 0; b < state->batches.size(); b++) {
			const Batch &batch = state->batches[b];
			batch_count++;
			bool batch_dirty = false;
			for (uint32_t s = 0; s < batch.shards.size(); s++) {
				const SpatialShard &shard = batch.shards[s];
				spatial_shards++;
				entry_count += int(shard.entries.size());
				active_entry_count += shard.active_count;
				upload_bytes += int(shard.entries.size()) * 16 * int(sizeof(float));
				if (shard.buffer_dirty) {
					batch_dirty = true;
				}
				if (batch.is_attachment) {
					attachment_entry_count += int(shard.entries.size());
					active_attachment_entry_count += shard.active_count;
				}
			}
			if (batch_dirty) {
				dirty_batches++;
			}
			if (batch.skin_cache_texture.is_valid()) {
				skin_cache_textures++;
				skin_cache_vertices += batch.skin_cache_vertices;
				skin_cache_bytes += batch.skin_cache_bytes;
				skin_cache_build_ms += batch.skin_cache_build_ms;
			}
			if (batch.is_attachment) {
				attachment_batch_count++;
			} else {
				body_batch_count++;
			}
		}
	}
	stats["rig_states"] = int(rig_state_list.size());
	stats["palette_textures"] = palette_count;
	stats["shader_variants"] = int(shader_variants.size());
	stats["batches"] = batch_count;
	stats["body_batches"] = body_batch_count;
	stats["attachment_batches"] = attachment_batch_count;
	stats["spatial_shards"] = spatial_shards;
	stats["spatial_shard_cell_size"] = spatial_shard_cell_size;
	stats["spatial_shard_auto_coarsen_count"] = spatial_shard_auto_coarsen_count;
	stats["batch_entries"] = entry_count;
	stats["active_batch_entries"] = active_entry_count;
	stats["attachment_batch_entries"] = attachment_entry_count;
	stats["active_attachment_batch_entries"] = active_attachment_entry_count;
	stats["batch_buffer_bytes"] = upload_bytes;
	stats["dirty_batches"] = dirty_batches;
	stats["skin_cache_textures"] = skin_cache_textures;
	stats["skin_cache_vertices"] = skin_cache_vertices;
	stats["skin_cache_bytes"] = skin_cache_bytes;
	stats["skin_cache_build_ms"] = skin_cache_build_ms;
	stats["shadow_casting_enabled"] = shadow_casting_enabled;
	return stats;
}

void MultiMeshAnimatorRenderer::shutdown() {
	for (uint32_t i = 0; i < rig_state_list.size(); i++) {
		_free_state(rig_state_list[i]);
	}
	rig_state_list.clear();
	rig_states.clear();
	shader_variants.clear();
}
