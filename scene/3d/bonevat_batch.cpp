/**************************************************************************/
/*  bonevat_batch.cpp                                                     */
/**************************************************************************/
/* Project Goddem - engine-managed Bone VAT batch renderer.               */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#include "scene/3d/bonevat_batch.h"

#include "core/io/image.h"
#include "core/math/math_funcs.h"
#include "core/math/transform_3d.h"
#include "core/os/os.h"
#include "core/object/callable_mp.h"
#include "core/profiling/profiling.h"
#include "main/runtime_profiler.h"
#include "core/object/class_db.h"
#include "core/object/object.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/skeleton_3d.h"
#include "scene/animation/animation_player.h"
#include "scene/resources/3d/world_3d.h"
#include "scene/main/scene_tree.h"
#include "scene/resources/image_texture.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"
#include "scene/resources/shader.h"
#include "servers/rendering/rendering_server.h"

namespace BoneVatBatch {

namespace {

constexpr int PHASE_BUCKETS = 64;

struct Batch;

struct BatchEntry {
	Skeleton3D *skeleton = nullptr;
	MeshInstance3D *mesh_instance = nullptr;
	Batch *batch = nullptr;
	int batch_index = -1;
	bool original_visible = true;
	bool active = false;
	ObjectID mesh_id;
	Transform3D mesh_local_xform;
	Transform3D xform;
	float phase_offset = 0.0f;
	float phase_rate = 0.0f;
	int clip_index = 0;
};

struct Batch {
	String key;
	RID multimesh;
	RID instance;
	Ref<ShaderMaterial> material;
	Ref<Texture2D> palette;
	int bone_count = 0;
	RID mesh_rid;
	uint64_t mesh_rid_id = 0;
	uint64_t asset_rid_id = 0;
	uint64_t material_rid_id = 0;
	int cast_setting = 0;
	LocalVector<BatchEntry *> entries;
	int active_count = 0;
	Vector<float> buffer;
	bool topology_dirty = true;
	bool visible_count_dirty = true;
	bool buffer_dirty = true;
};

struct Binding {
	Batch *batch = nullptr;
	BatchEntry *entry = nullptr;
};

struct SkeletonState {
	RID asset_rid;
	int clip_index = -1;
	bool active = true;
	Transform3D last_skeleton_xform;
	bool has_last_skeleton_xform = false;
	LocalVector<Binding> bindings;
};

struct PaletteCacheEntry {
	Ref<Texture2D> texture;
	int width = 0;
	int height = 0;
	int bone_count = 0;
};

HashMap<ObjectID, SkeletonState> g_skeleton_states;
HashMap<ObjectID, BatchEntry *> g_entries_by_mesh;
LocalVector<ObjectID> g_pending_visibility_meshes;
LocalVector<ObjectID> g_pending_skeleton_xforms;
LocalVector<ObjectID> g_pending_skeleton_custom;
double g_batch_timeline_time = 0.0;
HashMap<String, Batch *> g_batches;
HashMap<String, PaletteCacheEntry> g_palette_cache;
Ref<Shader> g_batch_shader_cull_back;
Ref<Shader> g_batch_shader_double_sided;
bool g_initialized = false;
/// Set when any VAT skeleton updated its phase/transform this frame so flush()
/// rebuilds all batch buffers once instead of dirtying every binding entry.
bool g_buffers_dirty = false;

void _free_batch(Batch *p_batch) {
	if (p_batch == nullptr) {
		return;
	}
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs != nullptr) {
		if (p_batch->instance.is_valid()) {
			rs->free_rid(p_batch->instance);
		}
		if (p_batch->multimesh.is_valid()) {
			rs->free_rid(p_batch->multimesh);
		}
	}
	for (uint32_t i = 0; i < p_batch->entries.size(); i++) {
		memdelete(p_batch->entries[i]);
	}
	memdelete(p_batch);
}

const char *BATCH_SHADER_CODE = R"(
shader_type spatial;
render_mode __CULL_MODE__;

uniform sampler2D palette_tex : filter_nearest, repeat_disable;
uniform int phase_buckets = 64;
uniform float timeline_time = 0.0;
uniform vec3 tint : source_color = vec3(1.0);
uniform float roughness : hint_range(0.0, 1.0) = 0.85;
uniform float metallic : hint_range(0.0, 1.0) = 0.0;
uniform float specular : hint_range(0.0, 1.0) = 0.5;

void vertex() {
	// Per-instance custom data: x = phase offset, y = clip row,
	// z = normalized phase rate. The shared batch timeline advances the
	// phase without per-frame MultiMesh buffer uploads.
	float phase = fract(INSTANCE_CUSTOM.x + timeline_time * INSTANCE_CUSTOM.z);
	float clip_row = floor(INSTANCE_CUSTOM.y + 0.5);
	int bucket = int(floor(phase * float(phase_buckets) + 0.5)) % phase_buckets;
	int palette_row = int(clip_row) * phase_buckets + bucket;
	uvec4 bones = BONE_INDICES;
	vec4 weights = BONE_WEIGHTS;
	vec4 r0 = vec4(0.0);
	vec4 r1 = vec4(0.0);
	vec4 r2 = vec4(0.0);
	for (int i = 0; i < 4; i++) {
		float weight = weights[i];
		if (weight <= 0.0) {
			continue;
		}
		uint bone = bones[i];
		int base_x = int(bone) * 3;
		r0 += texelFetch(palette_tex, ivec2(base_x + 0, palette_row), 0) * weight;
		r1 += texelFetch(palette_tex, ivec2(base_x + 1, palette_row), 0) * weight;
		r2 += texelFetch(palette_tex, ivec2(base_x + 2, palette_row), 0) * weight;
	}
	vec4 point = vec4(VERTEX, 1.0);
	VERTEX = vec3(dot(r0, point), dot(r1, point), dot(r2, point));
	NORMAL = normalize(vec3(dot(r0.xyz, NORMAL), dot(r1.xyz, NORMAL), dot(r2.xyz, NORMAL)));
}

void fragment() {
	if (!FRONT_FACING) {
		NORMAL = -NORMAL;
	}
	ALBEDO = COLOR.rgb * tint;
	ROUGHNESS = roughness;
	METALLIC = metallic;
	SPECULAR = specular;
}
)";

/** Multiplies two XYZW quaternions in VAT/Godot local rotation convention. */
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
	if (len > 1e-8f) {
		const float inv = 1.0f / len;
		r_q[0] *= inv;
		r_q[1] *= inv;
		r_q[2] *= inv;
		r_q[3] *= inv;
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
	return index >= 0 && index < p_asset.texels.size() ? p_asset.texels[index] : 0.0f;
}

void _sample_delta(const BoneVAT::BoneVatAsset &p_asset, int p_row0, int p_row1, float p_alpha, int p_bone, float r_delta_rot[4], Vector3 &r_delta_pos, float &r_delta_scale) {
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

uint64_t _hash_pose_data(const Vector<int> &p_parents, const Vector<float> &p_rest_pose, const Vector<float> &p_bind_pose) {
	uint64_t hash = 1469598103934665603ULL;
	auto add_bytes = [&hash](const void *p_data, int p_size) {
		const uint8_t *bytes = static_cast<const uint8_t *>(p_data);
		for (int i = 0; i < p_size; i++) {
			hash ^= uint64_t(bytes[i]);
			hash *= 1099511628211ULL;
		}
	};
	add_bytes(p_parents.ptr(), p_parents.size() * int(sizeof(int)));
	add_bytes(p_rest_pose.ptr(), p_rest_pose.size() * int(sizeof(float)));
	add_bytes(p_bind_pose.ptr(), p_bind_pose.size() * int(sizeof(float)));
	return hash;
}

/** Returns the source row pair and interpolation alpha for one VAT clip sample. */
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

/** Builds one clip's 64 phase-bucket global skin matrices into the atlas rows. */
void _build_palette_clip_rows(const BoneVAT::BoneVatAsset &p_asset, const BoneVAT::Clip &p_clip, int p_clip_index, int p_bone_count, const Vector<int> &p_parents, const Vector<float> &p_rest_pose, const Vector<float> &p_bind_pose, int p_width, float *p_out) {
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
			float composed[12];
			if (chain_len == 0) {
				for (int i = 0; i < 12; i++) {
					composed[i] = 0.0f;
				}
			} else {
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
			const float *bind = p_bind_pose.ptr() + b * 12;
			float skin[12];
			_compose_affine(global_rows.ptr() + b * 12, bind, skin);
			for (int row = 0; row < 3; row++) {
				float *texel = p_out + ((palette_row * p_width + b * 3 + row) * 4);
				texel[0] = skin[row * 4 + 0];
				texel[1] = skin[row * 4 + 1];
				texel[2] = skin[row * 4 + 2];
				texel[3] = skin[row * 4 + 3];
			}
		}
	}
}

Ref<Texture2D> _build_palette_texture(const Ref<BoneVAT::BoneVatAsset> &p_asset, int p_bone_count, const Vector<int> &p_parents, const Vector<float> &p_rest_pose, const Vector<float> &p_bind_pose, int &r_width, int &r_height) {
	r_width = 0;
	r_height = 0;
	if (p_asset.is_null() || p_asset->clips.is_empty() || p_bone_count <= 0 ||
			p_parents.size() != p_bone_count || p_rest_pose.size() != p_bone_count * 10 || p_bind_pose.size() != p_bone_count * 12) {
		return Ref<Texture2D>();
	}
	const int width = p_bone_count * 3;
	const int height = p_asset->clips.size() * PHASE_BUCKETS;
	Vector<uint8_t> data;
	data.resize(width * height * 16);
	float *out = reinterpret_cast<float *>(data.ptrw());
	const BoneVAT::BoneVatAsset &asset = *p_asset.ptr();
	for (int clip_index = 0; clip_index < asset.clips.size(); clip_index++) {
		_build_palette_clip_rows(asset, asset.clips[clip_index], clip_index, p_bone_count, p_parents, p_rest_pose, p_bind_pose, width, out);
	}
	Ref<Image> image = Image::create_from_data(width, height, false, Image::FORMAT_RGBAF, data);
	if (image.is_null()) {
		return Ref<Texture2D>();
	}
	r_width = width;
	r_height = height;
	return ImageTexture::create_from_image(image);
}

Ref<ShaderMaterial> _create_batch_material(const Ref<BaseMaterial3D> &p_source, const Ref<Texture2D> &p_palette) {
	if (p_source.is_null() || p_palette.is_null()) {
		return Ref<ShaderMaterial>();
	}
	const bool double_sided = p_source->get_cull_mode() == BaseMaterial3D::CULL_DISABLED;
	Ref<Shader> shader = double_sided ? g_batch_shader_double_sided : g_batch_shader_cull_back;
	if (shader.is_null()) {
		return Ref<ShaderMaterial>();
	}
	Ref<ShaderMaterial> material;
	material.instantiate();
	material->set_shader(shader);
	material->set_shader_parameter("palette_tex", p_palette);
	material->set_shader_parameter("phase_buckets", PHASE_BUCKETS);
	material->set_shader_parameter("timeline_time", 0.0);
	material->set_shader_parameter("tint", p_source->get_albedo());
	material->set_shader_parameter("roughness", p_source->get_roughness());
	material->set_shader_parameter("metallic", p_source->get_metallic());
	material->set_shader_parameter("specular", p_source->get_specular());
	return material;
}

bool _is_mesh_compatible(MeshInstance3D *p_mesh_instance, Ref<BaseMaterial3D> &r_material) {
	if (p_mesh_instance == nullptr || !p_mesh_instance->is_inside_tree() || !p_mesh_instance->is_visible_in_tree()) {
		return false;
	}
	if (p_mesh_instance->get_skin().is_null() || p_mesh_instance->get_mesh().is_null()) {
		return false;
	}
	Ref<Mesh> mesh = p_mesh_instance->get_mesh();
	if (mesh->get_surface_count() != 1) {
		return false;
	}
	Ref<Material> active = p_mesh_instance->get_active_material(0);
	Ref<BaseMaterial3D> base = active;
	if (base.is_null()) {
		return false;
	}
	if (base->get_cull_mode() == BaseMaterial3D::CULL_FRONT) {
		return false;
	}
	if (!base->get_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR) || base->get_texture(BaseMaterial3D::TEXTURE_ALBEDO).is_valid()) {
		return false;
	}
	if (base->get_transparency() != BaseMaterial3D::TRANSPARENCY_DISABLED) {
		return false;
	}
	if (base->get_shading_mode() == BaseMaterial3D::SHADING_MODE_UNSHADED) {
		return false;
	}
	r_material = base;
	return true;
}

void _collect_skinned_meshes(Node *p_node, LocalVector<MeshInstance3D *> &r_meshes) {
	for (int i = 0; i < p_node->get_child_count(); i++) {
		Node *child = p_node->get_child(i);
		MeshInstance3D *mi = Object::cast_to<MeshInstance3D>(child);
		if (mi != nullptr) {
			r_meshes.push_back(mi);
		}
		_collect_skinned_meshes(child, r_meshes);
	}
}

void _set_source_visibility(const BatchEntry *p_entry, bool p_visible) {
	if (p_entry == nullptr || p_entry->mesh_instance == nullptr || !p_entry->mesh_instance->get_instance().is_valid()) {
		return;
	}
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs != nullptr) {
		rs->instance_set_visible(p_entry->mesh_instance->get_instance(), p_visible);
	}
}

void _swap_entry_slots(Batch *p_batch, int p_a, int p_b) {
	if (p_a == p_b) {
		return;
	}
	BatchEntry *entry_a = p_batch->entries[p_a];
	BatchEntry *entry_b = p_batch->entries[p_b];
	p_batch->entries[p_a] = entry_b;
	p_batch->entries[p_b] = entry_a;
	if (entry_a != nullptr) {
		entry_a->batch_index = p_b;
	}
	if (entry_b != nullptr) {
		entry_b->batch_index = p_a;
	}
}

void _activate_entry(BatchEntry *p_entry) {
	if (p_entry == nullptr || p_entry->batch == nullptr || p_entry->active) {
		return;
	}
	Batch *batch = p_entry->batch;
	const int target = batch->active_count;
	if (p_entry->batch_index != target) {
		_swap_entry_slots(batch, p_entry->batch_index, target);
	}
	p_entry->active = true;
	batch->active_count++;
	batch->visible_count_dirty = true;
	batch->buffer_dirty = true;
	_set_source_visibility(p_entry, false);
}

void _deactivate_entry(BatchEntry *p_entry) {
	if (p_entry == nullptr || p_entry->batch == nullptr || !p_entry->active) {
		return;
	}
	Batch *batch = p_entry->batch;
	const int last_active = batch->active_count - 1;
	if (p_entry->batch_index != last_active) {
		_swap_entry_slots(batch, p_entry->batch_index, last_active);
	}
	p_entry->active = false;
	batch->active_count--;
	batch->visible_count_dirty = true;
	batch->buffer_dirty = true;
	const bool restore_visible = p_entry->mesh_instance != nullptr ? p_entry->mesh_instance->is_visible_in_tree() : p_entry->original_visible;
	_set_source_visibility(p_entry, restore_visible);
}

void _remove_entry(BatchEntry *p_entry) {
	if (p_entry == nullptr || p_entry->batch == nullptr) {
		return;
	}
	Batch *batch = p_entry->batch;
	_deactivate_entry(p_entry);
	g_entries_by_mesh.erase(p_entry->mesh_id);
	const int index = p_entry->batch_index;
	const int last = int(batch->entries.size()) - 1;
	if (index != last) {
		_swap_entry_slots(batch, index, last);
	}
	batch->entries.resize(last);
	p_entry->batch = nullptr;
	p_entry->batch_index = -1;
	batch->topology_dirty = true;
	batch->buffer_dirty = true;
}

void _destroy_or_remove_batch_entry(BatchEntry *p_entry) {
	if (p_entry == nullptr || p_entry->batch == nullptr) {
		return;
	}
	Batch *batch = p_entry->batch;
	const String batch_key = batch->key;
	_remove_entry(p_entry);
	memdelete(p_entry);
	if (!batch->entries.is_empty()) {
		return;
	}
	g_batches.erase(batch_key);
	_free_batch(batch);
}


} // namespace

/**
 * Applies queued source-mesh visibility changes before building frame buffers.
 *
 * Purpose: Avoids a per-skeleton, per-mesh visibility walk on the animation
 * hot path while preserving runtime hide/show behavior. Notifications only
 * queue ObjectIDs; the lookup and active-slot update happen once per frame.
 * Parameters: None (consumes g_pending_visibility_meshes).
 * Returns: Nothing.
 * Side effects: Activates/deactivates batch entries and dirties their batches.
 * Thread safety: Main thread only (frame_pre_draw).
 * Performance: O(changed meshes); no work in steady state.
 * Limitations: Requires entries to remain registered until flush.
 */
void _flush_pending_visibility() {
	if (g_pending_visibility_meshes.is_empty()) {
		return;
	}
	for (uint32_t i = 0; i < g_pending_visibility_meshes.size(); i++) {
		const ObjectID mesh_id = g_pending_visibility_meshes[i];
		BatchEntry *entry = g_entries_by_mesh.has(mesh_id) ? g_entries_by_mesh[mesh_id] : nullptr;
		if (entry == nullptr || entry->mesh_instance == nullptr || entry->skeleton == nullptr || entry->batch == nullptr) {
			continue;
		}
		const bool visible = entry->mesh_instance->is_visible_in_tree() && entry->skeleton->is_visible_in_tree();
		if (visible) {
			if (!entry->active) {
				_activate_entry(entry);
			}
		} else if (entry->active) {
			_deactivate_entry(entry);
		}
	}
	g_pending_visibility_meshes.clear();
}

void notify_source_visibility(MeshInstance3D *p_mesh_instance) {
	if (p_mesh_instance == nullptr || g_entries_by_mesh.is_empty()) {
		return;
	}
	const ObjectID mesh_id = p_mesh_instance->get_instance_id();
	if (g_entries_by_mesh.has(mesh_id)) {
		g_pending_visibility_meshes.push_back(mesh_id);
	}
}

void notify_skeleton_transform(Skeleton3D *p_skeleton) {
	if (p_skeleton == nullptr || !p_skeleton->bonevat_is_batch_registered()) {
		return;
	}
	g_pending_skeleton_xforms.push_back(p_skeleton->get_instance_id());
}

/**
 * Applies queued skeleton world-transform changes to cached batch entries.
 *
 * Purpose: Moving roots refresh MultiMesh transforms without a per-callback
 * get_global_transform()/HashMap lookup on the animation hot path.
 * Parameters: None (consumes g_pending_skeleton_xforms).
 * Returns: Nothing.
 * Side effects: Updates entry transforms and dirties affected batches.
 * Thread safety: Main thread only (frame_pre_draw).
 * Performance: O(changed skeletons * entries); no work for static roots.
 * Limitations: Transform notifications must be enabled on the skeleton (they are).
 */
void _flush_pending_skeleton_xforms() {
	if (g_pending_skeleton_xforms.is_empty()) {
		return;
	}
	for (uint32_t i = 0; i < g_pending_skeleton_xforms.size(); i++) {
		const ObjectID skeleton_id = g_pending_skeleton_xforms[i];
		SkeletonState *state = g_skeleton_states.getptr(skeleton_id);
		Skeleton3D *skeleton = ObjectDB::get_instance<Skeleton3D>(skeleton_id);
		if (state == nullptr || skeleton == nullptr) {
			continue;
		}
		const Transform3D skeleton_xform = skeleton->get_global_transform();
		if (state->has_last_skeleton_xform && skeleton_xform == state->last_skeleton_xform) {
			continue;
		}
		state->last_skeleton_xform = skeleton_xform;
		state->has_last_skeleton_xform = true;
		for (uint32_t b = 0; b < state->bindings.size(); b++) {
			BatchEntry *entry = state->bindings[b].entry;
			if (entry == nullptr || entry->batch == nullptr) {
				continue;
			}
			entry->xform = skeleton_xform * entry->mesh_local_xform;
			entry->batch->buffer_dirty = true;
		}
	}
	g_pending_skeleton_xforms.clear();
}

/**
 * Writes queued skeleton phase-offset/rate changes into batch entries.
 *
 * Purpose: Handles seeks, clip switches and playback-speed changes without
 * rebuilding MultiMesh buffers every frame. Normal linear playback changes
 * only the shared material timeline_time uniform.
 * Parameters: None (consumes g_pending_skeleton_custom).
 * Returns: Nothing.
 * Side effects: Updates entry custom data and marks affected batches dirty.
 * Thread safety: Main thread only (frame_pre_draw).
 * Performance: O(changed skeletons * entries); none in steady state.
 * Limitations: None.
 */
void _flush_pending_skeleton_custom() {
	if (g_pending_skeleton_custom.is_empty()) {
		return;
	}
	for (uint32_t i = 0; i < g_pending_skeleton_custom.size(); i++) {
		const ObjectID skeleton_id = g_pending_skeleton_custom[i];
		SkeletonState *state = g_skeleton_states.getptr(skeleton_id);
		Skeleton3D *skeleton = ObjectDB::get_instance<Skeleton3D>(skeleton_id);
		if (state == nullptr || skeleton == nullptr) {
			continue;
		}
		const float phase_offset = skeleton->bonevat_get_batch_phase_offset();
		const float phase_rate = skeleton->bonevat_get_batch_phase_rate();
		const int clip_index = skeleton->bonevat_get_batch_clip_index();
		for (uint32_t b = 0; b < state->bindings.size(); b++) {
			BatchEntry *entry = state->bindings[b].entry;
			if (entry == nullptr || entry->batch == nullptr) {
				continue;
			}
			entry->phase_offset = phase_offset;
			entry->phase_rate = phase_rate;
			entry->clip_index = clip_index;
			entry->batch->buffer_dirty = true;
		}
	}
	g_pending_skeleton_custom.clear();
}

void flush() {
	GodotProfileZone("BoneVatBatch::flush");
	RuntimeProfileZone(RuntimeProfiler::SUB_BONEVAT_BATCH_FLUSH);
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs == nullptr) {
		return;
	}
	SceneTree *tree = SceneTree::get_singleton();
	if (tree != nullptr) {
		g_batch_timeline_time += tree->get_process_time();
	}
	_flush_pending_skeleton_custom();
	_flush_pending_skeleton_xforms();
	_flush_pending_visibility();
	for (HashMap<String, Batch *>::Iterator it = g_batches.begin(); it != g_batches.end(); ++it) {
		Batch *batch = it->value;
		if (batch != nullptr && batch->material.is_valid()) {
			batch->material->set_shader_parameter("timeline_time", float(g_batch_timeline_time));
		}
	}
	if (g_buffers_dirty) {
		for (HashMap<String, Batch *>::Iterator it = g_batches.begin(); it != g_batches.end(); ++it) {
			if (it->value != nullptr) {
				it->value->buffer_dirty = true;
			}
		}
		g_buffers_dirty = false;
	}
	for (HashMap<String, Batch *>::Iterator it = g_batches.begin(); it != g_batches.end(); ++it) {
		Batch *batch = it->value;
		if (batch == nullptr || !batch->multimesh.is_valid() || !batch->instance.is_valid()) {
			continue;
		}
		const int count = int(batch->entries.size());
		if (count <= 0) {
			continue;
		}
		if (batch->topology_dirty) {
			rs->multimesh_allocate_data(batch->multimesh, count, RSE::MULTIMESH_TRANSFORM_3D, false, true);
			rs->multimesh_set_mesh(batch->multimesh, batch->mesh_rid);
			rs->instance_set_base(batch->instance, batch->multimesh);
			if (batch->material.is_valid()) {
				rs->instance_geometry_set_material_override(batch->instance, batch->material->get_rid());
			}
			batch->topology_dirty = false;
			batch->visible_count_dirty = true;
			batch->buffer_dirty = true;
		}
		if (batch->visible_count_dirty) {
			rs->multimesh_set_visible_instances(batch->multimesh, batch->active_count);
			batch->visible_count_dirty = false;
		}
		if (!batch->buffer_dirty) {
			continue;
		}
		batch->buffer.resize(count * 16);
		float *w = batch->buffer.ptrw();
		int cast_setting = 0;
		for (int i = 0; i < batch->active_count; i++) {
			const BatchEntry *entry = batch->entries[i];
			const Transform3D &t = entry->xform;
			float *dst = w + i * 16;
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
			dst[12] = entry->phase_offset;
			dst[13] = float(entry->clip_index);
			dst[14] = entry->phase_rate;
			dst[15] = 0.0f;
			if (entry->mesh_instance != nullptr) {
				const int cast = int(entry->mesh_instance->get_cast_shadows_setting());
				if (cast > cast_setting) {
					cast_setting = cast;
				}
			}
		}
		for (int i = batch->active_count; i < count; i++) {
			float *dst = w + i * 16;
			for (int j = 0; j < 16; j++) {
				dst[j] = 0.0f;
			}
		}
		rs->multimesh_set_buffer(batch->multimesh, batch->buffer);
		if (batch->cast_setting != cast_setting && batch->instance.is_valid()) {
			batch->cast_setting = cast_setting;
			rs->instance_geometry_set_cast_shadows_setting(batch->instance, RSE::ShadowCastingSetting(cast_setting));
		}
		batch->buffer_dirty = false;
	}
}

void initialize() {
	if (g_initialized) {
		return;
	}
	g_initialized = true;
	const String base_code = String(BATCH_SHADER_CODE);
	g_batch_shader_cull_back.instantiate();
	g_batch_shader_cull_back->set_code(base_code.replace("__CULL_MODE__", "cull_back"));
	g_batch_shader_double_sided.instantiate();
	g_batch_shader_double_sided->set_code(base_code.replace("__CULL_MODE__", "cull_disabled"));
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs != nullptr && !rs->is_connected("frame_pre_draw", callable_mp_static(&BoneVatBatch::flush))) {
		rs->connect("frame_pre_draw", callable_mp_static(&BoneVatBatch::flush));
	}
}

void shutdown() {
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs != nullptr && rs->is_connected("frame_pre_draw", callable_mp_static(&BoneVatBatch::flush))) {
		rs->disconnect("frame_pre_draw", callable_mp_static(&BoneVatBatch::flush));
	}
	for (HashMap<String, Batch *>::Iterator it = g_batches.begin(); it != g_batches.end(); ++it) {
		_free_batch(it->value);
	}
	g_batches.clear();
	for (HashMap<ObjectID, SkeletonState>::Iterator it = g_skeleton_states.begin(); it != g_skeleton_states.end(); ++it) {
		it->value.bindings.clear();
	}
	g_skeleton_states.clear();
	g_entries_by_mesh.clear();
	g_pending_visibility_meshes.clear();
	g_pending_skeleton_xforms.clear();
	g_pending_skeleton_custom.clear();
	g_batch_timeline_time = 0.0;
	g_palette_cache.clear();
	g_batch_shader_cull_back.unref();
	g_batch_shader_double_sided.unref();
	g_initialized = false;
}

bool sync_skeleton(Skeleton3D *p_skeleton, RID p_asset_rid, const Ref<BoneVAT::BoneVatAsset> &p_asset, int p_clip_index, double p_time, double p_playback_speed, const Vector<int> &p_parents, const Vector<float> &p_rest_pose, const Vector<float> &p_bind_pose) {
	GodotProfileZone("BoneVatBatch::sync_skeleton");
	RuntimeProfileZone(RuntimeProfiler::SUB_BONEVAT_SYNC_SKELETON);
	if (p_skeleton == nullptr || p_asset.is_null() || !p_asset_rid.is_valid() || p_clip_index < 0 || p_clip_index >= p_asset->clips.size()) {
		deactivate_skeleton(p_skeleton);
		return false;
	}
	const double duration = p_asset->clips[p_clip_index].duration > 0.0 ? p_asset->clips[p_clip_index].duration : 1.0;
	const float phase = float(Math::fposmod(p_time / duration, 1.0));
	const float phase_rate = float(p_playback_speed / duration);
	const SceneTree *tree = SceneTree::get_singleton();
	const double frame_time = g_batch_timeline_time + (tree != nullptr ? tree->get_process_time() : 0.0);
	const float phase_offset = float(Math::fposmod(double(phase) - frame_time * double(phase_rate), 1.0));
	// Steady-state fast path: skeleton registration, asset identity, entry
	// visibility and world-transform refreshes are maintained through their
	// own change notifications. Normal linear playback only keeps the shared
	// batch timeline uniform advancing (no per-frame MultiMesh uploads); seek,
	// clip and speed changes queue an O(entries) custom-data refresh.
	if (p_skeleton->bonevat_is_batch_registered() && p_skeleton->bonevat_is_batch_active()) {
		const bool timeline_changed = p_skeleton->bonevat_get_batch_clip_index() != p_clip_index ||
				Math::abs(p_skeleton->bonevat_get_batch_phase_rate() - phase_rate) > 1e-6f;
		float offset_delta = Math::abs(p_skeleton->bonevat_get_batch_phase_offset() - phase_offset);
		if (offset_delta > 0.5f) {
			offset_delta = 1.0f - offset_delta;
		}
		const bool offset_changed = offset_delta > 1e-4f;
		if (timeline_changed || offset_changed) {
			p_skeleton->bonevat_set_batch_timeline(phase_offset, phase_rate, p_clip_index);
			g_pending_skeleton_custom.push_back(p_skeleton->get_instance_id());
		}
		p_skeleton->bonevat_set_batch_pose(phase, p_clip_index);
		return true;
	}
	if (!p_skeleton->is_inside_tree() || p_skeleton->get_world_3d().is_null()) {
		deactivate_skeleton(p_skeleton);
		return false;
	}
	initialize();
	const ObjectID skeleton_id = p_skeleton->get_instance_id();
	const Transform3D skeleton_xform = p_skeleton->get_global_transform();
	if (SkeletonState *existing = g_skeleton_states.getptr(skeleton_id)) {
		if (existing->asset_rid == p_asset_rid) {
			const bool skeleton_moved = !existing->has_last_skeleton_xform || skeleton_xform != existing->last_skeleton_xform;
			if (skeleton_moved) {
				existing->last_skeleton_xform = skeleton_xform;
				existing->has_last_skeleton_xform = true;
			}
			existing->clip_index = p_clip_index;
			existing->active = true;
			p_skeleton->bonevat_set_batch_active(true);
			p_skeleton->bonevat_set_batch_pose(phase, p_clip_index);
			p_skeleton->bonevat_set_batch_timeline(phase_offset, phase_rate, p_clip_index);
			const bool skeleton_visible = p_skeleton->is_visible_in_tree();
			for (uint32_t i = 0; i < existing->bindings.size(); i++) {
				Binding &binding = existing->bindings[i];
				BatchEntry *entry = binding.entry;
				if (entry == nullptr || binding.batch == nullptr || entry->mesh_instance == nullptr) {
					continue;
				}
				entry->phase_offset = phase_offset;
				entry->phase_rate = phase_rate;
				entry->clip_index = p_clip_index;
				if (skeleton_moved) {
					entry->xform = skeleton_xform * entry->mesh_local_xform;
				}
				if (skeleton_visible && entry->mesh_instance->is_visible_in_tree()) {
					if (!entry->active) {
						_activate_entry(entry);
					}
				} else if (entry->active) {
					_deactivate_entry(entry);
				}
			}
			g_buffers_dirty = true;
			return !existing->bindings.is_empty();
		}
		unregister_skeleton(p_skeleton);
	}

	SkeletonState state;
	state.asset_rid = p_asset_rid;
	state.clip_index = p_clip_index;
	state.active = true;
	state.last_skeleton_xform = skeleton_xform;
	state.has_last_skeleton_xform = true;
	const int bone_count = int(p_parents.size());
	RID scenario = p_skeleton->get_world_3d()->get_scenario();
	const uint64_t pose_hash = _hash_pose_data(p_parents, p_rest_pose, p_bind_pose);
	const String palette_key = vformat("%d|%d|%d", int64_t(p_asset_rid.get_id()), bone_count, int64_t(pose_hash));
	Ref<Texture2D> palette;
	if (g_palette_cache.has(palette_key)) {
		palette = g_palette_cache[palette_key].texture;
	} else {
		PaletteCacheEntry palette_entry;
		palette_entry.texture = _build_palette_texture(p_asset, bone_count, p_parents, p_rest_pose, p_bind_pose, palette_entry.width, palette_entry.height);
		palette_entry.bone_count = bone_count;
		if (palette_entry.texture.is_valid()) {
			g_palette_cache[palette_key] = palette_entry;
			palette = palette_entry.texture;
		}
	}
	if (palette.is_null()) {
		g_skeleton_states[skeleton_id] = state;
		return false;
	}

	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs == nullptr) {
		g_skeleton_states[skeleton_id] = state;
		return false;
	}
	LocalVector<MeshInstance3D *> candidates;
	_collect_skinned_meshes(p_skeleton, candidates);
	for (uint32_t c = 0; c < candidates.size(); c++) {
		MeshInstance3D *mesh_instance = candidates[c];
		Ref<BaseMaterial3D> source_material;
		if (!_is_mesh_compatible(mesh_instance, source_material)) {
			continue;
		}
		Ref<Mesh> mesh = mesh_instance->get_mesh();
		const RID mesh_rid = mesh->get_rid();
		if (!mesh_rid.is_valid()) {
			continue;
		}
		const uint64_t mesh_rid_id = uint64_t(mesh_rid.get_id());
		const uint64_t material_rid_id = source_material.is_valid() && source_material->get_rid().is_valid() ? uint64_t(source_material->get_rid().get_id()) : 0;
		const String batch_key = vformat("%d|%d|%d|%d", int64_t(mesh_rid_id), int64_t(p_asset_rid.get_id()), int64_t(pose_hash), int64_t(material_rid_id));
		Batch *batch = g_batches.has(batch_key) ? g_batches[batch_key] : nullptr;
		if (batch == nullptr) {
			batch = memnew(Batch);
			batch->key = batch_key;
			batch->mesh_rid = mesh_rid;
			batch->mesh_rid_id = mesh_rid_id;
			batch->asset_rid_id = uint64_t(p_asset_rid.get_id());
			batch->material_rid_id = material_rid_id;
			batch->bone_count = bone_count;
			batch->palette = palette;
			batch->material = _create_batch_material(source_material, palette);
			batch->multimesh = rs->multimesh_create();
			if (batch->multimesh.is_valid()) {
				rs->multimesh_allocate_data(batch->multimesh, 0, RSE::MULTIMESH_TRANSFORM_3D, false, true);
				rs->multimesh_set_mesh(batch->multimesh, mesh_rid);
				batch->instance = rs->instance_create2(batch->multimesh, scenario);
				if (batch->instance.is_valid()) {
					batch->cast_setting = int(mesh_instance->get_cast_shadows_setting());
					rs->instance_geometry_set_cast_shadows_setting(batch->instance, RSE::ShadowCastingSetting(batch->cast_setting));
					if (batch->material.is_valid()) {
						rs->instance_geometry_set_material_override(batch->instance, batch->material->get_rid());
					}
					rs->instance_set_visible(batch->instance, true);
				}
			}
			if (!batch->multimesh.is_valid() || !batch->instance.is_valid()) {
				_free_batch(batch);
				continue;
			}
			g_batches[batch_key] = batch;
		}
		BatchEntry *entry = memnew(BatchEntry);
		entry->skeleton = p_skeleton;
		entry->mesh_instance = mesh_instance;
		entry->batch = batch;
		entry->original_visible = mesh_instance->is_visible_in_tree();
		entry->mesh_id = mesh_instance->get_instance_id();
		entry->mesh_local_xform = skeleton_xform.affine_inverse() * mesh_instance->get_global_transform();
		entry->xform = mesh_instance->get_global_transform();
		entry->phase_offset = phase_offset;
		entry->phase_rate = phase_rate;
		entry->clip_index = p_clip_index;
		entry->active = false;
		entry->batch_index = int(batch->entries.size());
		batch->entries.push_back(entry);
		batch->topology_dirty = true;
		batch->buffer_dirty = true;
		g_entries_by_mesh[entry->mesh_id] = entry;
		_activate_entry(entry);
		Binding binding;
		binding.batch = batch;
		binding.entry = entry;
		state.bindings.push_back(binding);
	}
	g_skeleton_states[skeleton_id] = state;
	p_skeleton->bonevat_set_batch_pose(phase, p_clip_index);
	p_skeleton->bonevat_set_batch_timeline(phase_offset, phase_rate, p_clip_index);
	p_skeleton->bonevat_set_batch_registered(!state.bindings.is_empty());
	p_skeleton->bonevat_set_batch_active(!state.bindings.is_empty());
	if (OS::get_singleton() != nullptr && OS::get_singleton()->has_environment("BONEVAT_BATCH_DEBUG")) {
		print_line(vformat("BoneVAT_BATCH register skeleton=%d bindings=%d groups=%d active_instances=%d", int64_t(skeleton_id), int(state.bindings.size()), int(g_batches.size()), get_active_batch_instance_count()));
	}
	return !state.bindings.is_empty();
}

void deactivate_skeleton(Skeleton3D *p_skeleton) {
	if (p_skeleton == nullptr) {
		return;
	}
	const ObjectID skeleton_id = p_skeleton->get_instance_id();
	SkeletonState *state = g_skeleton_states.getptr(skeleton_id);
	if (state == nullptr || !state->active) {
		return;
	}
	state->active = false;
	p_skeleton->bonevat_set_batch_active(false);
	if (p_skeleton->bonevat_get_passive_player() != nullptr) {
		AnimationPlayer::wake_passive_vat_for_skeleton(p_skeleton);
	}
	for (uint32_t i = 0; i < state->bindings.size(); i++) {
		Binding &binding = state->bindings[i];
		if (binding.entry != nullptr) {
			_deactivate_entry(binding.entry);
		}
	}
}

void unregister_skeleton(Skeleton3D *p_skeleton) {
	if (p_skeleton == nullptr) {
		return;
	}
	const ObjectID skeleton_id = p_skeleton->get_instance_id();
	if (!g_skeleton_states.has(skeleton_id)) {
		return;
	}
	SkeletonState state = g_skeleton_states[skeleton_id];
	g_skeleton_states.erase(skeleton_id);
	p_skeleton->bonevat_set_batch_registered(false);
	p_skeleton->bonevat_set_batch_active(false);
	if (OS::get_singleton() != nullptr && OS::get_singleton()->has_environment("BONEVAT_BATCH_DEBUG")) {
		print_line(vformat("BoneVAT_BATCH unregister skeleton=%d bindings=%d", int64_t(skeleton_id), int(state.bindings.size())));
	}
	for (uint32_t i = 0; i < state.bindings.size(); i++) {
		Binding &binding = state.bindings[i];
		if (binding.entry != nullptr) {
			_destroy_or_remove_batch_entry(binding.entry);
			binding.entry = nullptr;
		}
	}
}

bool is_batched(const Skeleton3D *p_skeleton) {
	if (p_skeleton == nullptr) {
		return false;
	}
	const ObjectID skeleton_id = p_skeleton->get_instance_id();
	const SkeletonState *state = g_skeleton_states.getptr(skeleton_id);
	if (state == nullptr || !state->active) {
		return false;
	}
	return !state->bindings.is_empty();
}

int get_batched_skeleton_count() {
	int count = 0;
	for (const KeyValue<ObjectID, SkeletonState> &entry : g_skeleton_states) {
		if (entry.value.active && !entry.value.bindings.is_empty()) {
			count++;
		}
	}
	return count;
}

int get_batch_group_count() {
	return g_batches.size();
}

int get_batch_instance_count() {
	int total = 0;
	for (const KeyValue<String, Batch *> &entry : g_batches) {
		if (entry.value != nullptr) {
			total += int(entry.value->entries.size());
		}
	}
	return total;
}

int get_active_batch_instance_count() {
	int total = 0;
	for (const KeyValue<String, Batch *> &entry : g_batches) {
		if (entry.value != nullptr) {
			total += entry.value->active_count;
		}
	}
	return total;
}

} // namespace BoneVatBatch
