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
#include "scene/resources/3d/multimesh_animator_rig.h"
#include "scene/resources/image_texture.h"
#include "servers/rendering/rendering_server.h"

namespace {

constexpr int PHASE_BUCKETS = 64;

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

Ref<Texture2D> _build_palette_texture(const MultiMeshAnimatorRig &p_rig, String &r_error) {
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
	const int width = bone_count * 3;
	const int height = asset_ref->clips.size() * PHASE_BUCKETS;
	Vector<uint8_t> data;
	data.resize(width * height * 16);
	float *out = reinterpret_cast<float *>(data.ptrw());
	const BoneVAT::BoneVatAsset &asset = *asset_ref.ptr();
	for (int clip_index = 0; clip_index < asset.clips.size(); clip_index++) {
		_build_palette_clip_rows(asset, asset.clips[clip_index], clip_index, bone_count,
				parents, rest_pose, bind_pose, width, out);
	}
	Ref<Image> image = Image::create_from_data(width, height, false, Image::FORMAT_RGBAF, data);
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

bool _resolve_batch_material(const Ref<Mesh> &p_mesh, const Ref<Material> &p_material, Ref<BaseMaterial3D> &r_base, String &r_error) {
	if (p_mesh.is_null()) {
		r_error = "mesh part has no mesh";
		return false;
	}
	if (p_mesh->get_surface_count() != 1) {
		r_error = "Stage 2A body batches require single-surface meshes";
		return false;
	}
	Ref<Material> material = p_material;
	if (material.is_null()) {
		material = p_mesh->surface_get_material(0);
	}
	Ref<BaseMaterial3D> base = material;
	if (base.is_null()) {
		r_error = "mesh part material is not a BaseMaterial3D";
		return false;
	}
	if (base->get_cull_mode() == BaseMaterial3D::CULL_FRONT) {
		r_error = "back-face/front-only materials are unsupported in Stage 2A";
		return false;
	}
	if (!base->get_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR) || base->get_texture(BaseMaterial3D::TEXTURE_ALBEDO).is_valid()) {
		r_error = "Stage 2A batches require opaque vertex-colour materials without albedo textures";
		return false;
	}
	if (base->get_transparency() != BaseMaterial3D::TRANSPARENCY_DISABLED) {
		r_error = "Stage 2A batches do not support transparent materials";
		return false;
	}
	if (base->get_shading_mode() == BaseMaterial3D::SHADING_MODE_UNSHADED) {
		r_error = "Stage 2A batches do not support unshaded materials";
		return false;
	}
	r_base = base;
	return true;
}

Ref<ShaderMaterial> _create_batch_material(const Ref<BaseMaterial3D> &p_source, const Ref<Texture2D> &p_palette, const Ref<Shader> &p_shader) {
	if (p_source.is_null() || p_palette.is_null() || p_shader.is_null()) {
		return Ref<ShaderMaterial>();
	}
	Ref<ShaderMaterial> material;
	material.instantiate();
	material->set_shader(p_shader);
	material->set_shader_parameter("palette_tex", p_palette);
	material->set_shader_parameter("phase_buckets", PHASE_BUCKETS);
	material->set_shader_parameter("timeline_time", 0.0);
	material->set_shader_parameter("tint", p_source->get_albedo());
	material->set_shader_parameter("roughness", p_source->get_roughness());
	material->set_shader_parameter("metallic", p_source->get_metallic());
	material->set_shader_parameter("specular", p_source->get_specular());
	return material;
}

} // namespace

MultiMeshAnimatorRenderer::MultiMeshAnimatorRenderer() {
	active = true;
}

MultiMeshAnimatorRenderer::~MultiMeshAnimatorRenderer() {
	shutdown();
}

void MultiMeshAnimatorRenderer::_ensure_shaders() {
	if (shader_cull_back.is_valid() && shader_double_sided.is_valid()) {
		return;
	}
	const String base_code = String(BATCH_SHADER_CODE);
	shader_cull_back.instantiate();
	shader_cull_back->set_code(base_code.replace("__CULL_MODE__", "cull_back"));
	shader_double_sided.instantiate();
	shader_double_sided->set_code(base_code.replace("__CULL_MODE__", "cull_disabled"));
}

MultiMeshAnimatorRenderer::RigState *MultiMeshAnimatorRenderer::_get_state(ObjectID p_rig_id) const {
	RigState *const *found = rig_states.getptr(p_rig_id);
	return found != nullptr ? *found : nullptr;
}

RID MultiMeshAnimatorRenderer::_create_batch_instance(const Batch &p_batch) const {
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs == nullptr || !p_batch.multimesh.is_valid()) {
		return RID();
	}
	RID instance = rs->instance_create2(p_batch.multimesh, scenario);
	if (!instance.is_valid()) {
		return RID();
	}
	rs->instance_geometry_set_cast_shadows_setting(instance, RSE::ShadowCastingSetting(p_batch.cast_shadows));
	if (p_batch.material.is_valid()) {
		rs->instance_geometry_set_material_override(instance, p_batch.material->get_rid());
	}
	rs->instance_set_visible(instance, active);
	return instance;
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
	const LocalVector<MultiMeshAnimatorRig::MeshPart> &parts = p_rig->get_compiled_mesh_parts();
	if (parts.is_empty()) {
		rig_states[p_rig_id] = state;
		rig_state_list.push_back(state);
		return true;
	}
	_ensure_shaders();
	state->palette = _build_palette_texture(*p_rig.ptr(), r_error);
	if (state->palette.is_null()) {
		memdelete(state);
		return false;
	}
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs == nullptr) {
		r_error = "RenderingServer is unavailable";
		_free_state(state);
		return false;
	}
	for (uint32_t i = 0; i < parts.size(); i++) {
		const MultiMeshAnimatorRig::MeshPart &part = parts[i];
		Ref<BaseMaterial3D> base;
		String part_error;
		if (!_resolve_batch_material(part.mesh, part.material, base, part_error)) {
			r_error = vformat("mesh part '%s': %s", String(part.name), part_error);
			_free_state(state);
			return false;
		}
		const bool double_sided = base->get_cull_mode() == BaseMaterial3D::CULL_DISABLED;
		Batch batch;
		batch.mesh_rid = part.mesh->get_rid();
		batch.local_transform = part.local_transform;
		batch.cast_shadows = part.cast_shadows;
		batch.material = _create_batch_material(base, state->palette, double_sided ? shader_double_sided : shader_cull_back);
		if (batch.material.is_null()) {
			r_error = vformat("mesh part '%s': failed to create batch material", String(part.name));
			_free_state(state);
			return false;
		}
		batch.multimesh = rs->multimesh_create();
		if (!batch.multimesh.is_valid()) {
			r_error = "failed to create MultiMesh";
			_free_state(state);
			return false;
		}
		batch.instance = _create_batch_instance(batch);
		if (!batch.instance.is_valid()) {
			rs->free_rid(batch.multimesh);
			r_error = "failed to create MultiMesh instance";
			_free_state(state);
			return false;
		}
		state->batches.push_back(batch);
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
		if (rs != nullptr) {
			if (batch.instance.is_valid()) {
				rs->free_rid(batch.instance);
			}
			if (batch.multimesh.is_valid()) {
				rs->free_rid(batch.multimesh);
			}
		}
		batch.instance = RID();
		batch.multimesh = RID();
	}
	memdelete(p_state);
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

void MultiMeshAnimatorRenderer::_ensure_local_capacity(Batch &r_batch, uint32_t p_local_index) {
	if (p_local_index < uint32_t(r_batch.local_to_dense.size())) {
		return;
	}
	uint32_t new_capacity = r_batch.local_to_dense.is_empty() ? 16u : uint32_t(r_batch.local_to_dense.size());
	while (new_capacity <= p_local_index) {
		new_capacity *= 2u;
	}
	const uint32_t old_size = r_batch.local_to_dense.size();
	r_batch.local_to_dense.resize(new_capacity);
	for (uint32_t i = old_size; i < new_capacity; i++) {
		r_batch.local_to_dense[i] = -1;
	}
}

int32_t MultiMeshAnimatorRenderer::_find_dense(const Batch &p_batch, uint32_t p_local_index) const {
	if (p_local_index >= uint32_t(p_batch.local_to_dense.size())) {
		return -1;
	}
	return p_batch.local_to_dense[p_local_index];
}

void MultiMeshAnimatorRenderer::_activate_dense(Batch &r_batch, int32_t p_dense) {
	if (p_dense < 0 || p_dense >= int(r_batch.entries.size())) {
		return;
	}
	if (r_batch.entries[p_dense].active) {
		return;
	}
	const int target = r_batch.active_count;
	if (p_dense != target) {
		BatchEntry temp = r_batch.entries[target];
		r_batch.entries[target] = r_batch.entries[p_dense];
		r_batch.entries[p_dense] = temp;
		r_batch.local_to_dense[r_batch.entries[target].local_index] = target;
		r_batch.local_to_dense[r_batch.entries[p_dense].local_index] = p_dense;
	}
	r_batch.entries[target].active = true;
	r_batch.active_count++;
	r_batch.visible_count_dirty = true;
	r_batch.buffer_dirty = true;
}

void MultiMeshAnimatorRenderer::_deactivate_dense(Batch &r_batch, int32_t p_dense) {
	if (p_dense < 0 || p_dense >= int(r_batch.entries.size())) {
		return;
	}
	if (!r_batch.entries[p_dense].active) {
		return;
	}
	const int last_active = r_batch.active_count - 1;
	if (p_dense != last_active) {
		BatchEntry temp = r_batch.entries[last_active];
		r_batch.entries[last_active] = r_batch.entries[p_dense];
		r_batch.entries[p_dense] = temp;
		r_batch.local_to_dense[r_batch.entries[last_active].local_index] = last_active;
		r_batch.local_to_dense[r_batch.entries[p_dense].local_index] = p_dense;
	}
	r_batch.entries[p_dense].active = false;
	r_batch.active_count--;
	r_batch.visible_count_dirty = true;
	r_batch.buffer_dirty = true;
}

void MultiMeshAnimatorRenderer::_remove_entry_dense(Batch &r_batch, uint32_t p_local_index) {
	int32_t dense = _find_dense(r_batch, p_local_index);
	if (dense < 0) {
		return;
	}
	if (r_batch.entries[dense].active) {
		_deactivate_dense(r_batch, dense);
		dense = _find_dense(r_batch, p_local_index);
	}
	const int last = int(r_batch.entries.size()) - 1;
	if (dense != last) {
		r_batch.entries[dense] = r_batch.entries[last];
		r_batch.local_to_dense[r_batch.entries[dense].local_index] = dense;
	}
	r_batch.entries.resize(last);
	r_batch.local_to_dense[p_local_index] = -1;
	r_batch.topology_dirty = true;
	r_batch.buffer_dirty = true;
	r_batch.visible_count_dirty = true;
}

uint32_t MultiMeshAnimatorRenderer::add_entity(ObjectID p_rig_id, const Transform3D &p_transform,
		float p_phase_offset, float p_clip_row, float p_phase_rate, bool p_visible, String &r_error) {
	RigState *state = _get_state(p_rig_id);
	if (state == nullptr) {
		r_error = "rig render state not acquired";
		return UINT32_MAX;
	}
	uint32_t local_index = 0;
	if (state->free_local_indices.is_empty()) {
		local_index = state->next_local_index++;
	} else {
		local_index = state->free_local_indices[state->free_local_indices.size() - 1];
		state->free_local_indices.resize(state->free_local_indices.size() - 1);
	}
	for (uint32_t i = 0; i < state->batches.size(); i++) {
		Batch &batch = state->batches[i];
		_ensure_local_capacity(batch, local_index);
		BatchEntry entry;
		entry.local_index = local_index;
		entry.transform = p_transform * batch.local_transform;
		entry.phase_offset = p_phase_offset;
		entry.clip_row = p_clip_row;
		entry.phase_rate = p_phase_rate;
		entry.active = false;
		const int dense = int(batch.entries.size());
		batch.entries.push_back(entry);
		batch.local_to_dense[local_index] = dense;
		batch.topology_dirty = true;
		batch.buffer_dirty = true;
		batch.visible_count_dirty = true;
		if (p_visible) {
			_activate_dense(batch, dense);
		}
	}
	return local_index;
}

void MultiMeshAnimatorRenderer::remove_entity(ObjectID p_rig_id, uint32_t p_local_index) {
	RigState *state = _get_state(p_rig_id);
	if (state == nullptr) {
		return;
	}
	for (uint32_t i = 0; i < state->batches.size(); i++) {
		_remove_entry_dense(state->batches[i], p_local_index);
	}
	state->free_local_indices.push_back(p_local_index);
}

void MultiMeshAnimatorRenderer::set_entity_transform(ObjectID p_rig_id, uint32_t p_local_index, const Transform3D &p_transform) {
	RigState *state = _get_state(p_rig_id);
	if (state == nullptr) {
		return;
	}
	for (uint32_t i = 0; i < state->batches.size(); i++) {
		Batch &batch = state->batches[i];
		const int32_t dense = _find_dense(batch, p_local_index);
		if (dense < 0) {
			continue;
		}
		batch.entries[dense].transform = p_transform * batch.local_transform;
		batch.buffer_dirty = true;
	}
}

void MultiMeshAnimatorRenderer::set_entity_visibility(ObjectID p_rig_id, uint32_t p_local_index, bool p_visible) {
	RigState *state = _get_state(p_rig_id);
	if (state == nullptr) {
		return;
	}
	for (uint32_t i = 0; i < state->batches.size(); i++) {
		Batch &batch = state->batches[i];
		const int32_t dense = _find_dense(batch, p_local_index);
		if (dense < 0) {
			continue;
		}
		if (p_visible) {
			_activate_dense(batch, dense);
		} else {
			_deactivate_dense(batch, dense);
		}
	}
}

void MultiMeshAnimatorRenderer::set_entity_animation(ObjectID p_rig_id, uint32_t p_local_index,
		float p_phase_offset, float p_clip_row, float p_phase_rate) {
	RigState *state = _get_state(p_rig_id);
	if (state == nullptr) {
		return;
	}
	for (uint32_t i = 0; i < state->batches.size(); i++) {
		Batch &batch = state->batches[i];
		const int32_t dense = _find_dense(batch, p_local_index);
		if (dense < 0) {
			continue;
		}
		batch.entries[dense].phase_offset = p_phase_offset;
		batch.entries[dense].clip_row = p_clip_row;
		batch.entries[dense].phase_rate = p_phase_rate;
		batch.buffer_dirty = true;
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
			if (state->batches[b].instance.is_valid()) {
				rs->instance_set_scenario(state->batches[b].instance, scenario);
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
			Batch &batch = state->batches[b];
			if (batch.instance.is_valid()) {
				rs->instance_set_visible(batch.instance, active);
			}
		}
	}
}

void MultiMeshAnimatorRenderer::_flush_batch(Batch &r_batch, double p_timeline_time) {
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs == nullptr || !r_batch.multimesh.is_valid() || !r_batch.instance.is_valid()) {
		return;
	}
	if (r_batch.topology_dirty) {
		const int count = int(r_batch.entries.size());
		rs->multimesh_allocate_data(r_batch.multimesh, count, RSE::MULTIMESH_TRANSFORM_3D, false, true);
		rs->multimesh_set_mesh(r_batch.multimesh, r_batch.mesh_rid);
		rs->instance_set_base(r_batch.instance, r_batch.multimesh);
		if (r_batch.material.is_valid()) {
			rs->instance_geometry_set_material_override(r_batch.instance, r_batch.material->get_rid());
		}
		rs->instance_geometry_set_cast_shadows_setting(r_batch.instance, RSE::ShadowCastingSetting(r_batch.cast_shadows));
		rs->instance_set_visible(r_batch.instance, active);
		r_batch.topology_dirty = false;
		r_batch.visible_count_dirty = true;
		r_batch.buffer_dirty = true;
	}
	if (r_batch.visible_count_dirty) {
		rs->multimesh_set_visible_instances(r_batch.multimesh, r_batch.active_count);
		r_batch.visible_count_dirty = false;
	}
	if (r_batch.buffer_dirty) {
		const int count = int(r_batch.entries.size());
		r_batch.buffer.resize(count * 16);
		float *out = r_batch.buffer.ptrw();
		for (int i = 0; i < r_batch.active_count; i++) {
			const BatchEntry &entry = r_batch.entries[i];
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
			dst[13] = entry.clip_row;
			dst[14] = entry.phase_rate;
			dst[15] = 0.0f;
		}
		for (int i = r_batch.active_count; i < count; i++) {
			float *dst = out + i * 16;
			for (int j = 0; j < 16; j++) {
				dst[j] = 0.0f;
			}
		}
		rs->multimesh_set_buffer(r_batch.multimesh, r_batch.buffer);
		r_batch.buffer_dirty = false;
	}
	if (r_batch.material.is_valid()) {
		r_batch.material->set_shader_parameter("timeline_time", float(p_timeline_time));
	}
}

void MultiMeshAnimatorRenderer::flush(double p_timeline_time) {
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
	int palette_count = 0;
	int entry_count = 0;
	int active_entry_count = 0;
	int upload_bytes = 0;
	int dirty_batches = 0;
	for (uint32_t i = 0; i < rig_state_list.size(); i++) {
		const RigState *state = rig_state_list[i];
		if (state->palette.is_valid()) {
			palette_count++;
		}
		for (uint32_t b = 0; b < state->batches.size(); b++) {
			const Batch &batch = state->batches[b];
			batch_count++;
			entry_count += int(batch.entries.size());
			active_entry_count += batch.active_count;
			upload_bytes += int(batch.entries.size()) * 16 * int(sizeof(float));
			if (batch.buffer_dirty) {
				dirty_batches++;
			}
		}
	}
	stats["rig_states"] = int(rig_state_list.size());
	stats["palette_textures"] = palette_count;
	stats["batches"] = batch_count;
	stats["batch_entries"] = entry_count;
	stats["active_batch_entries"] = active_entry_count;
	stats["batch_buffer_bytes"] = upload_bytes;
	stats["dirty_batches"] = dirty_batches;
	return stats;
}

void MultiMeshAnimatorRenderer::shutdown() {
	for (uint32_t i = 0; i < rig_state_list.size(); i++) {
		_free_state(rig_state_list[i]);
	}
	rig_state_list.clear();
	rig_states.clear();
	shader_cull_back.unref();
	shader_double_sided.unref();
}
