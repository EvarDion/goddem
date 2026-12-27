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
#include "core/object/class_db.h"
#include "core/object/object.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/skeleton_3d.h"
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

struct BatchEntry {
	Skeleton3D *skeleton = nullptr;
	MeshInstance3D *mesh_instance = nullptr;
	bool original_visible = true;
	Transform3D mesh_local_xform;
	Transform3D xform;
	float phase = 0.0f;
};

struct Batch {
	RID multimesh;
	RID instance;
	Ref<ShaderMaterial> material;
	Ref<Texture2D> palette;
	int bone_count = 0;
	RID mesh_rid;
	uint64_t mesh_rid_id = 0;
	uint64_t asset_rid_id = 0;
	int clip_index = -1;
	int cast_setting = 0;
	LocalVector<BatchEntry *> entries;
	Vector<float> buffer;
	bool topology_dirty = true;
	bool buffer_dirty = true;
};

struct Binding {
	Batch *batch = nullptr;
	BatchEntry *entry = nullptr;
};

struct SkeletonState {
	RID asset_rid;
	int clip_index = -1;
	Transform3D last_skeleton_xform;
	bool has_last_skeleton_xform = false;
	LocalVector<Binding> bindings;
};

struct PaletteCacheEntry {
	Ref<Texture2D> texture;
	int width = 0;
	int bone_count = 0;
};

HashMap<ObjectID, SkeletonState> g_skeleton_states;
HashMap<String, Batch *> g_batches;
HashMap<String, PaletteCacheEntry> g_palette_cache;
Ref<Shader> g_batch_shader;
bool g_initialized = false;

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
render_mode cull_disabled;

uniform sampler2D palette_tex : filter_nearest, repeat_disable;
uniform int phase_buckets = 64;
uniform vec3 tint : source_color = vec3(1.0);
uniform float roughness : hint_range(0.0, 1.0) = 0.85;
uniform float metallic : hint_range(0.0, 1.0) = 0.0;
uniform float specular : hint_range(0.0, 1.0) = 0.5;

void vertex() {
	float phase = fract(INSTANCE_CUSTOM.x);
	int bucket = int(floor(phase * float(phase_buckets) + 0.5)) % phase_buckets;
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
		r0 += texelFetch(palette_tex, ivec2(base_x + 0, bucket), 0) * weight;
		r1 += texelFetch(palette_tex, ivec2(base_x + 1, bucket), 0) * weight;
		r2 += texelFetch(palette_tex, ivec2(base_x + 2, bucket), 0) * weight;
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

Ref<Texture2D> _build_palette_texture(const Ref<BoneVAT::BoneVatAsset> &p_asset, int p_clip_index, int p_bone_count, const Vector<int> &p_parents, const Vector<float> &p_rest_pose, const Vector<float> &p_bind_pose, int &r_width) {
	r_width = 0;
	if (p_asset.is_null() || p_clip_index < 0 || p_clip_index >= p_asset->clips.size() || p_bone_count <= 0 ||
			p_parents.size() != p_bone_count || p_rest_pose.size() != p_bone_count * 10 || p_bind_pose.size() != p_bone_count * 12) {
		return Ref<Texture2D>();
	}
	const BoneVAT::BoneVatAsset &asset = *p_asset.ptr();
	const BoneVAT::Clip &clip = asset.clips[p_clip_index];
	const int width = p_bone_count * 3;
	const int height = PHASE_BUCKETS;
	Vector<uint8_t> data;
	data.resize(width * height * 16);
	float *out = reinterpret_cast<float *>(data.ptrw());
	const double duration = clip.duration > 0.0 ? clip.duration : 1.0;
	const float sample_rate = float(asset.sample_rate > 0.0 ? asset.sample_rate : clip.sample_rate);
	LocalVector<float> local_rows;
	local_rows.resize(p_bone_count * 12);
	LocalVector<float> global_rows;
	global_rows.resize(p_bone_count * 12);
	for (int bucket = 0; bucket < PHASE_BUCKETS; bucket++) {
		const double time = Math::fposmod((double(bucket) / double(PHASE_BUCKETS)) * duration, duration);
		const float position = float(time) * sample_rate;
		int row0 = clip.row_offset;
		int row1 = clip.row_offset;
		float alpha = 0.0f;
		if (clip.looping) {
			const float frame_count = float(clip.frame_count);
			const float wrapped = position - Math::floor(position / frame_count) * frame_count;
			int index0 = int(Math::floor(wrapped));
			if (index0 >= clip.frame_count) {
				index0 = 0;
			}
			const int index1 = (index0 + 1) % clip.frame_count;
			row0 = clip.row_offset + index0;
			row1 = clip.row_offset + index1;
			alpha = wrapped - Math::floor(wrapped);
		} else {
			const float frame_count = float(clip.frame_count);
			const float clamped = CLAMP(position, 0.0f, MAX(frame_count - 1.0f, 0.0f));
			const int index0 = CLAMP(int(Math::floor(clamped)), 0, MAX(clip.frame_count - 1, 0));
			const int index1 = MIN(index0 + 1, MAX(clip.frame_count - 1, 0));
			row0 = clip.row_offset + index0;
			row1 = clip.row_offset + index1;
			alpha = clamped - Math::floor(clamped);
		}
		for (int b = 0; b < p_bone_count; b++) {
			float delta_rot[4];
			Vector3 delta_pos;
			float delta_scale = 1.0f;
			_sample_delta(asset, row0, row1, alpha, b, delta_rot, delta_pos, delta_scale);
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
			int chain[64];
			int chain_len = 0;
			int current = b;
			while (current >= 0 && current < p_bone_count && chain_len < 64) {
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
		for (int b = 0; b < p_bone_count; b++) {
			const float *bind = p_bind_pose.ptr() + b * 12;
			float skin[12];
			_compose_affine(global_rows.ptr() + b * 12, bind, skin);
			for (int row = 0; row < 3; row++) {
				float *texel = out + ((bucket * width + b * 3 + row) * 4);
				texel[0] = skin[row * 4 + 0];
				texel[1] = skin[row * 4 + 1];
				texel[2] = skin[row * 4 + 2];
				texel[3] = skin[row * 4 + 3];
			}
		}
	}
	Ref<Image> image = Image::create_from_data(width, height, false, Image::FORMAT_RGBAF, data);
	if (image.is_null()) {
		return Ref<Texture2D>();
	}
	r_width = width;
	return ImageTexture::create_from_image(image);
}

Ref<ShaderMaterial> _create_batch_material(const Ref<BaseMaterial3D> &p_source, const Ref<Texture2D> &p_palette) {
	if (g_batch_shader.is_null() || p_palette.is_null()) {
		return Ref<ShaderMaterial>();
	}
	Ref<ShaderMaterial> material;
	material.instantiate();
	material->set_shader(g_batch_shader);
	material->set_shader_parameter("palette_tex", p_palette);
	material->set_shader_parameter("phase_buckets", PHASE_BUCKETS);
	material->set_shader_parameter("tint", p_source->get_albedo());
	material->set_shader_parameter("roughness", p_source->get_roughness());
	material->set_shader_parameter("metallic", p_source->get_metallic());
	material->set_shader_parameter("specular", p_source->get_specular());
	return material;
}

bool _is_mesh_compatible(MeshInstance3D *p_mesh_instance, Ref<BaseMaterial3D> &r_material) {
	if (p_mesh_instance == nullptr || !p_mesh_instance->is_inside_tree()) {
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

void _deactivate_batch_entry(BatchEntry *p_entry) {
	if (p_entry == nullptr || p_entry->mesh_instance == nullptr) {
		return;
	}
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs != nullptr && p_entry->mesh_instance->get_instance().is_valid()) {
		rs->instance_set_visible(p_entry->mesh_instance->get_instance(), p_entry->original_visible);
	}
}

} // namespace

void flush() {
	for (HashMap<String, Batch *>::Iterator it = g_batches.begin(); it != g_batches.end(); ++it) {
		Batch *batch = it->value;
		if (batch == nullptr) {
			continue;
		}
		RenderingServer *rs = RenderingServer::get_singleton();
		if (rs == nullptr || !batch->multimesh.is_valid() || !batch->instance.is_valid()) {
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
			batch->buffer_dirty = true;
		}
		if (!batch->buffer_dirty) {
			continue;
		}
		batch->buffer.resize(count * 16);
		float *w = batch->buffer.ptrw();
		int cast_setting = 0;
		for (int i = 0; i < count; i++) {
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
			dst[12] = entry->phase;
			dst[13] = 0.0f;
			dst[14] = 0.0f;
			dst[15] = 0.0f;
			if (entry->mesh_instance != nullptr) {
				const int cast = int(entry->mesh_instance->get_cast_shadows_setting());
				if (cast > cast_setting) {
					cast_setting = cast;
				}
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
	g_batch_shader.instantiate();
	g_batch_shader->set_code(BATCH_SHADER_CODE);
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
	g_palette_cache.clear();
	g_batch_shader.unref();
	g_initialized = false;
}

bool sync_skeleton(Skeleton3D *p_skeleton, RID p_asset_rid, const Ref<BoneVAT::BoneVatAsset> &p_asset, int p_clip_index, double p_time, const Vector<int> &p_parents, const Vector<float> &p_rest_pose, const Vector<float> &p_bind_pose) {
	if (p_skeleton == nullptr || p_asset.is_null() || !p_asset_rid.is_valid() || p_clip_index < 0 || p_clip_index >= p_asset->clips.size()) {
		unregister_skeleton(p_skeleton);
		return false;
	}
	if (!p_skeleton->is_inside_tree() || p_skeleton->get_world_3d().is_null()) {
		unregister_skeleton(p_skeleton);
		return false;
	}
	initialize();
	const ObjectID skeleton_id = p_skeleton->get_instance_id();
	if (SkeletonState *existing = g_skeleton_states.getptr(skeleton_id)) {
		SkeletonState &state = *existing;
		if (state.asset_rid == p_asset_rid && state.clip_index == p_clip_index) {
			const double duration = p_asset->clips[p_clip_index].duration > 0.0 ? p_asset->clips[p_clip_index].duration : 1.0;
			const float phase = float(Math::fposmod(p_time / duration, 1.0));
			const Transform3D skeleton_xform = p_skeleton->get_global_transform();
			const bool skeleton_moved = !state.has_last_skeleton_xform || skeleton_xform != state.last_skeleton_xform;
			if (skeleton_moved) {
				state.last_skeleton_xform = skeleton_xform;
				state.has_last_skeleton_xform = true;
			}
			for (uint32_t i = 0; i < state.bindings.size(); i++) {
				Binding &binding = state.bindings[i];
				if (binding.entry == nullptr || binding.batch == nullptr || binding.entry->mesh_instance == nullptr) {
					continue;
				}
				if (skeleton_moved) {
					binding.entry->xform = skeleton_xform * binding.entry->mesh_local_xform;
				}
				binding.entry->phase = phase;
				binding.batch->buffer_dirty = true;
			}
			return !state.bindings.is_empty();
		}
		unregister_skeleton(p_skeleton);
	}

	SkeletonState state;
	state.asset_rid = p_asset_rid;
	state.clip_index = p_clip_index;
	const int bone_count = int(p_parents.size());
	RID scenario = p_skeleton->get_world_3d()->get_scenario();
	const double duration = p_asset->clips[p_clip_index].duration > 0.0 ? p_asset->clips[p_clip_index].duration : 1.0;
	const float phase = float(Math::fposmod(p_time / duration, 1.0));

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
		const String batch_key = vformat("%d|%d|%d", int64_t(mesh_rid_id), int64_t(p_asset_rid.get_id()), p_clip_index);
		Batch *batch = g_batches.has(batch_key) ? g_batches[batch_key] : nullptr;
		if (batch == nullptr) {
			const uint64_t pose_hash = _hash_pose_data(p_parents, p_rest_pose, p_bind_pose);
			const String palette_key = vformat("%d|%d|%d|%d", int64_t(p_asset_rid.get_id()), p_clip_index, bone_count, int64_t(pose_hash));
			PaletteCacheEntry palette_entry;
			if (g_palette_cache.has(palette_key)) {
				palette_entry = g_palette_cache[palette_key];
			} else {
				palette_entry.texture = _build_palette_texture(p_asset, p_clip_index, bone_count, p_parents, p_rest_pose, p_bind_pose, palette_entry.width);
				palette_entry.bone_count = bone_count;
				if (palette_entry.texture.is_valid()) {
					g_palette_cache[palette_key] = palette_entry;
				}
			}
			if (palette_entry.texture.is_null()) {
				continue;
			}
			RenderingServer *rs = RenderingServer::get_singleton();
			batch = memnew(Batch);
			batch->mesh_rid = mesh_rid;
			batch->mesh_rid_id = mesh_rid_id;
			batch->asset_rid_id = uint64_t(p_asset_rid.get_id());
			batch->clip_index = p_clip_index;
			batch->bone_count = bone_count;
			batch->palette = palette_entry.texture;
			batch->material = _create_batch_material(source_material, batch->palette);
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
		entry->original_visible = mesh_instance->is_visible_in_tree();
		const Transform3D skeleton_xform = p_skeleton->get_global_transform();
		entry->mesh_local_xform = skeleton_xform.affine_inverse() * mesh_instance->get_global_transform();
		entry->xform = mesh_instance->get_global_transform();
		entry->phase = phase;
		state.last_skeleton_xform = skeleton_xform;
		state.has_last_skeleton_xform = true;
		batch->entries.push_back(entry);
		batch->topology_dirty = true;
		batch->buffer_dirty = true;
		Binding binding;
		binding.batch = batch;
		binding.entry = entry;
		state.bindings.push_back(binding);
		RenderingServer *rs = RenderingServer::get_singleton();
		if (rs != nullptr && mesh_instance->get_instance().is_valid()) {
			rs->instance_set_visible(mesh_instance->get_instance(), false);
		}
	}
	g_skeleton_states[skeleton_id] = state;
	if (OS::get_singleton() != nullptr && OS::get_singleton()->has_environment("BONEVAT_BATCH_DEBUG")) {
		print_line(vformat("BoneVAT_BATCH register skeleton=%d bindings=%d groups=%d instances=%d", int64_t(skeleton_id), int(state.bindings.size()), g_batches.size(), get_batch_instance_count()));
	}
	return !g_skeleton_states[skeleton_id].bindings.is_empty();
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
	if (OS::get_singleton() != nullptr && OS::get_singleton()->has_environment("BONEVAT_BATCH_DEBUG")) {
		print_line(vformat("BoneVAT_BATCH unregister skeleton=%d bindings=%d", int64_t(skeleton_id), int(state.bindings.size())));
	}
	for (uint32_t i = 0; i < state.bindings.size(); i++) {
		Binding &binding = state.bindings[i];
		_deactivate_batch_entry(binding.entry);
		if (binding.batch == nullptr) {
			continue;
		}
		binding.batch->entries.erase(binding.entry);
		memdelete(binding.entry);
		if (binding.batch->entries.is_empty()) {
			for (HashMap<String, Batch *>::Iterator it = g_batches.begin(); it != g_batches.end(); ++it) {
				if (it->value == binding.batch) {
					String key = it->key;
					g_batches.erase(key);
					_free_batch(binding.batch);
					break;
				}
			}
		} else {
			binding.batch->topology_dirty = true;
			binding.batch->buffer_dirty = true;
		}
	}
}

bool is_batched(const Skeleton3D *p_skeleton) {
	if (p_skeleton == nullptr) {
		return false;
	}
	const ObjectID skeleton_id = p_skeleton->get_instance_id();
	if (!g_skeleton_states.has(skeleton_id)) {
		return false;
	}
	return !g_skeleton_states[skeleton_id].bindings.is_empty();
}

int get_batched_skeleton_count() {
	return g_skeleton_states.size();
}

int get_batch_group_count() {
	return g_batches.size();
}

int get_batch_instance_count() {
	int total = 0;
	for (HashMap<String, Batch *>::Iterator it = g_batches.begin(); it != g_batches.end(); ++it) {
		if (it->value != nullptr) {
			total += int(it->value->entries.size());
		}
	}
	return total;
}

} // namespace BoneVatBatch
