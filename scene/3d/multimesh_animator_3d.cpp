/**************************************************************************/
/*  multimesh_animator_3d.cpp                                            */
/**************************************************************************/
/* Project Goddem - MultiMeshAnimator population node.                    */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#include "scene/3d/multimesh_animator_3d.h"

#include "core/goddem/gdr/gdr.h"
#include "core/object/class_db.h"
#include "core/object/worker_thread_pool.h"
#include "core/math/math_funcs.h"
#include "core/os/os.h"
#include "core/goddem/sat/sat_shadow_config.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/light_3d.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/multimesh_animator_renderer.h"
#include "scene/3d/sat_shadow_renderer.h"
#include "scene/3d/sdf_impostor_renderer.h"
#include "scene/3d/shadow_light_context.h"
#include "scene/3d/terrain_heightfield.h"
#include "scene/main/viewport.h"
#include "scene/resources/3d/world_3d.h"

#include <cmath>

namespace {

constexpr int MAX_ANIM_BONES = int(GDR::ANIMATION_MAX_BONES);

float _sample_vat_texel(const BoneVAT::BoneVatAsset &p_asset, int p_x, int p_y, int p_component) {
	const int index = (p_y * p_asset.width + p_x) * 4 + p_component;
	if (index < 0 || index >= p_asset.texels.size()) {
		return 0.0f;
	}
	return p_asset.texels[index];
}

void _split_transition_alphas(float p_progress, float &r_incoming, float &r_outgoing) {
	// Quantise once so both representation shaders use the same 8-bit weight
	// and their complementary dither thresholds sum exactly to one.
	const int alpha_byte = int(CLAMP(p_progress, 0.0f, 1.0f) * 255.0f + 0.5f);
	r_incoming = float(alpha_byte) / 255.0f;
	r_outgoing = float(255 - alpha_byte) / 255.0f;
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

void _clip_sample_rows(const BoneVAT::Clip &p_clip, float p_sample_rate, double p_time, int &r_row0, int &r_row1, float &r_alpha) {
	const float frame_count = float(p_clip.frame_count);
	const float position = float(p_time) * p_sample_rate;
	if (p_clip.looping) {
		const float wrapped = position - Math::floor(position / frame_count) * frame_count;
		int index0 = int(Math::floor(wrapped));
		if (index0 >= p_clip.frame_count) {
			index0 = 0;
		}
		if (index0 < 0) {
			index0 = 0;
		}
		const int index1 = (index0 + 1) % p_clip.frame_count;
		r_row0 = p_clip.row_offset + index0;
		r_row1 = p_clip.row_offset + index1;
		r_alpha = wrapped - Math::floor(wrapped);
		return;
	}
	const float clamped = CLAMP(position, 0.0f, MAX(frame_count - 1.0f, 0.0f));
	const int index0 = CLAMP(int(Math::floor(clamped)), 0, MAX(p_clip.frame_count - 1, 0));
	const int index1 = MIN(index0 + 1, MAX(p_clip.frame_count - 1, 0));
	r_row0 = p_clip.row_offset + index0;
	r_row1 = p_clip.row_offset + index1;
	r_alpha = clamped - Math::floor(clamped);
}

void _sample_vat_delta(const BoneVAT::BoneVatAsset &p_asset, int p_row0, int p_row1, float p_alpha, int p_bone,
		float r_delta_rot[4], Vector3 &r_delta_pos, float &r_delta_scale) {
	const int base_x = p_bone * 2;
	float q0[4];
	float q1[4];
	for (int c = 0; c < 4; c++) {
		q0[c] = _sample_vat_texel(p_asset, base_x, p_row0, c);
		q1[c] = _sample_vat_texel(p_asset, base_x, p_row1, c);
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
	const float trs0x = _sample_vat_texel(p_asset, base_x + 1, p_row0, 0);
	const float trs0y = _sample_vat_texel(p_asset, base_x + 1, p_row0, 1);
	const float trs0z = _sample_vat_texel(p_asset, base_x + 1, p_row0, 2);
	const float trs0w = _sample_vat_texel(p_asset, base_x + 1, p_row0, 3);
	const float trs1x = _sample_vat_texel(p_asset, base_x + 1, p_row1, 0);
	const float trs1y = _sample_vat_texel(p_asset, base_x + 1, p_row1, 1);
	const float trs1z = _sample_vat_texel(p_asset, base_x + 1, p_row1, 2);
	const float trs1w = _sample_vat_texel(p_asset, base_x + 1, p_row1, 3);
	r_delta_pos = Vector3(trs0x + (trs1x - trs0x) * p_alpha, trs0y + (trs1y - trs0y) * p_alpha, trs0z + (trs1z - trs0z) * p_alpha);
	r_delta_scale = trs0w + (trs1w - trs0w) * p_alpha;
}

Transform3D _transform_from_row_floats(const float *p_rows) {
	Transform3D result;
	result.basis.rows[0][0] = p_rows[0];
	result.basis.rows[0][1] = p_rows[1];
	result.basis.rows[0][2] = p_rows[2];
	result.origin.x = p_rows[3];
	result.basis.rows[1][0] = p_rows[4];
	result.basis.rows[1][1] = p_rows[5];
	result.basis.rows[1][2] = p_rows[6];
	result.origin.y = p_rows[7];
	result.basis.rows[2][0] = p_rows[8];
	result.basis.rows[2][1] = p_rows[9];
	result.basis.rows[2][2] = p_rows[10];
	result.origin.z = p_rows[11];
	return result;
}

Transform3D _transform_from_affine(const float p_rows[12]) {
	Transform3D result;
	result.basis.rows[0][0] = p_rows[0];
	result.basis.rows[0][1] = p_rows[1];
	result.basis.rows[0][2] = p_rows[2];
	result.origin.x = p_rows[3];
	result.basis.rows[1][0] = p_rows[4];
	result.basis.rows[1][1] = p_rows[5];
	result.basis.rows[1][2] = p_rows[6];
	result.origin.y = p_rows[7];
	result.basis.rows[2][0] = p_rows[8];
	result.basis.rows[2][1] = p_rows[9];
	result.basis.rows[2][2] = p_rows[10];
	result.origin.z = p_rows[11];
	return result;
}

void _write_local_affine_from_pose(const float p_pose[10], float r_rows[12]) {
	const Vector3 position(p_pose[0], p_pose[1], p_pose[2]);
	float rotation[4] = { p_pose[3], p_pose[4], p_pose[5], p_pose[6] };
	_normalize_quat(rotation);
	const Vector3 scale(p_pose[7], p_pose[8], p_pose[9]);
	_build_local_affine(position, rotation, scale, r_rows);
}

constexpr uint32_t LOD_PARALLEL_ENTITY_THRESHOLD = 16384;
constexpr int LOD_MAX_TASKS = 8;
constexpr int LOD_MAX_CHUNKS = LOD_MAX_TASKS + 1;

struct LodClassificationTaskStats {
	uint32_t evaluated = 0;
	uint32_t tiers[9] = {};
	uint32_t shadow_counts[9] = {};
	uint32_t animation_counts[9] = {};
};

const Color LOD_DEBUG_PALETTE[9] = {
	Color(1.0f, 0.15f, 0.15f), Color(0.15f, 0.9f, 0.3f), Color(0.2f, 0.4f, 1.0f),
	Color(0.95f, 0.85f, 0.15f), Color(0.9f, 0.2f, 0.9f), Color(0.15f, 0.9f, 0.9f),
	Color(1.0f, 0.5f, 0.1f), Color(1.0f, 1.0f, 1.0f), Color(0.65f, 0.3f, 1.0f)
};

struct LodClassificationJob {
	const SdfLodCameraContext *context = nullptr;
	const Transform3D *transforms = nullptr;
	const float *thresholds = nullptr;
	const float *entity_heights = nullptr;
	const int32_t *animation_ids = nullptr;
	const uint32_t *rig_indices = nullptr;
	const uint32_t *impostor_indices = nullptr;
	const uint8_t *alive = nullptr;
	const uint8_t *representations = nullptr;
	const uint32_t *capabilities = nullptr;
	const uint8_t *interactive = nullptr;
	const uint8_t *physics = nullptr;
	const uint8_t *previous_shadow_levels = nullptr;
	const uint8_t *previous_animation_levels = nullptr;
	uint8_t *actions = nullptr;
	uint8_t *tiers = nullptr;
	uint8_t *shadow_levels = nullptr;
	uint8_t *animation_levels = nullptr;
	LodClassificationTaskStats *task_stats = nullptr;
	uint32_t capacity = 0;
	uint32_t rig_count = 0;
	uint32_t chunk_count = 1;
	float hysteresis = 0.15f;
};

void _classify_lod_range(const LodClassificationJob &p_job, uint32_t p_begin, uint32_t p_end,
		LodClassificationTaskStats &r_stats) {
	const SdfLodCameraContext &ctx = *p_job.context;
	for (uint32_t i = p_begin; i < p_end; i++) {
		const int previous_level = p_job.tiers[i] == 255 ? -1 : int(p_job.tiers[i]);
		p_job.actions[i] = 0;
		p_job.tiers[i] = 255;
		p_job.shadow_levels[i] = 255;
		p_job.animation_levels[i] = 255;
		if (!p_job.alive[i]) {
			continue;
		}
		const Transform3D &transform = p_job.transforms[i];
		const SdfLodEntityMetrics metrics = SdfLodSelector::compute_metrics(ctx, transform.origin);
		// Canonical ring level is shared verbatim by mesh, shadow and animation.
		const int ring_level = CLAMP(SdfLodSelector::evaluate_canonical_level(ctx, metrics, previous_level,
				p_job.hysteresis), 0, 8);
		p_job.tiers[i] = uint8_t(ring_level);
		p_job.shadow_levels[i] = uint8_t(ring_level);
		p_job.animation_levels[i] = uint8_t(ring_level);
		r_stats.tiers[ring_level]++;
		r_stats.shadow_counts[ring_level]++;
		r_stats.animation_counts[ring_level]++;

		const uint8_t representation = p_job.representations[i];
		if (representation != uint8_t(MultiMeshAnimator3D::REPRESENTATION_BONEVAT_BATCH) &&
				representation != uint8_t(MultiMeshAnimator3D::REPRESENTATION_SDF_IMPOSTOR)) {
			continue;
		}
		const float threshold = p_job.thresholds[i];
		const int split_level = SdfLodSelector::canonical_mesh_split_level(ctx, threshold);
		if (split_level <= 0) {
			continue;
		}
		if (p_job.capabilities[i] != 0 || p_job.interactive[i] != 0 || p_job.physics[i] != 0) {
			continue;
		}
		if (p_job.rig_indices[i] >= p_job.rig_count || p_job.impostor_indices[i] == UINT32_MAX) {
			continue;
		}
		const bool is_vat = representation == uint8_t(MultiMeshAnimator3D::REPRESENTATION_BONEVAT_BATCH);
		if (is_vat && p_job.animation_ids[i] < 0) {
			continue;
		}
		r_stats.evaluated++;
		if (is_vat && ring_level >= split_level) {
			p_job.actions[i] = 1;
		} else if (!is_vat && ring_level < split_level) {
			p_job.actions[i] = 2;
		}
	}
}

void _classify_lod_group_task(void *p_userdata, uint32_t p_work_index) {
	// The main thread handles chunk 0; worker work items map to chunks 1..N.
	LodClassificationJob &job = *static_cast<LodClassificationJob *>(p_userdata);
	const uint32_t chunk = p_work_index + 1;
	const uint32_t chunk_count = MAX(job.chunk_count, 1u);
	const uint32_t begin = uint32_t((uint64_t(job.capacity) * chunk) / chunk_count);
	const uint32_t end = uint32_t((uint64_t(job.capacity) * (chunk + 1)) / chunk_count);
	LodClassificationTaskStats &stats = job.task_stats[chunk];
	stats = LodClassificationTaskStats();
	_classify_lod_range(job, begin, end, stats);
}

} // namespace

MultiMeshAnimator3D::MultiMeshAnimator3D() {
	renderer = memnew(MultiMeshAnimatorRenderer);
	impostor_renderer = memnew(SdfImpostorRenderer);
	impostor_renderer->set_impostor_shade(impostor_shade);
	sat_shadow_renderer = memnew(SatShadowRenderer);
	shadow_light_context = memnew(ShadowLightContext);
	terrain_heightfield = memnew(TerrainHeightfield);
	lod_settings = Ref<SdfLodSettings>(memnew(SdfLodSettings));
	set_process_internal(false);
}

MultiMeshAnimator3D::~MultiMeshAnimator3D() {
	if (renderer != nullptr) {
		memdelete(renderer);
		renderer = nullptr;
	}
	if (impostor_renderer != nullptr) {
		impostor_renderer->shutdown();
		memdelete(impostor_renderer);
		impostor_renderer = nullptr;
	}
	if (sat_shadow_renderer != nullptr) {
		sat_shadow_renderer->shutdown();
		memdelete(sat_shadow_renderer);
		sat_shadow_renderer = nullptr;
	}
	if (shadow_light_context != nullptr) {
		memdelete(shadow_light_context);
		shadow_light_context = nullptr;
	}
	if (terrain_heightfield != nullptr) {
		memdelete(terrain_heightfield);
		terrain_heightfield = nullptr;
	}
}

bool MultiMeshAnimator3D::_decode_entity(EntityID p_entity, uint32_t &r_slot) const {
	if (p_entity <= 0) {
		return false;
	}
	const uint64_t raw = uint64_t(p_entity);
	const uint32_t slot = uint32_t(raw & 0xFFFFFFFFu);
	const uint32_t generation = uint32_t(raw >> 32u);
	if (slot >= entity_alive.size()) {
		return false;
	}
	if (!entity_alive[slot]) {
		return false;
	}
	if (entity_generations[slot] != generation) {
		return false;
	}
	r_slot = slot;
	return true;
}

void MultiMeshAnimator3D::_initialize_entity_slot(uint32_t p_slot) {
	entity_transforms[p_slot] = Transform3D();
	entity_velocities[p_slot] = Vector3();
	entity_times[p_slot] = 0.0;
	entity_durations[p_slot] = 0.0;
	entity_speeds[p_slot] = 1.0f;
	entity_animation_ids[p_slot] = -1;
	entity_rig_indices[p_slot] = UINT32_MAX;
	entity_impostor_indices[p_slot] = UINT32_MAX;
	entity_sat_shadow_atlases[p_slot] = UINT32_MAX;
	entity_sat_shadow_locals[p_slot] = UINT32_MAX;
	entity_impostor_clips[p_slot] = 0;
	entity_palette_ids[p_slot] = 0;
	entity_shadow_coverages[p_slot] = 0.0f;
	entity_shadow_tiers[p_slot] = 0;
	entity_lod_distances[p_slot] = 0.0f;
	entity_lod_heights[p_slot] = 0.0f;
	entity_lod_tiers[p_slot] = 255;
	entity_lod_shadow_levels[p_slot] = 255;
	entity_lod_animation_levels[p_slot] = 255;
	entity_lod_debug_levels[p_slot] = 0;
	lod_batch_actions[p_slot] = 0;
	lod_batch_shadow_levels[p_slot] = 255;
	lod_batch_animation_levels[p_slot] = 255;
	lod_batch_renderer_changed[p_slot] = 0;
	entity_transition_render_indices[p_slot] = UINT32_MAX;
	entity_transition_representations[p_slot] = uint8_t(REPRESENTATION_BONEVAT_BATCH);
	entity_transition_elapsed[p_slot] = 0.0;
	entity_representations[p_slot] = REPRESENTATION_BONEVAT_BATCH;
	entity_shadow_modes[p_slot] = SHADOW_MODE_FULL_GEOMETRY;
	entity_visible[p_slot] = 1;
	entity_playing[p_slot] = 0;
	entity_interactive[p_slot] = 0;
	entity_physics[p_slot] = 0;
	entity_capabilities[p_slot] = 0;
	entity_render_indices[p_slot] = UINT32_MAX;
	entity_alive[p_slot] = 0;
}

void MultiMeshAnimator3D::_resize_entity_arrays(uint32_t p_new_size) {
	const uint32_t old_size = entity_alive.size();
	entity_transforms.resize(p_new_size);
	entity_velocities.resize(p_new_size);
	entity_times.resize(p_new_size);
	entity_durations.resize(p_new_size);
	entity_speeds.resize(p_new_size);
	entity_animation_ids.resize(p_new_size);
	entity_rig_indices.resize(p_new_size);
	entity_impostor_indices.resize(p_new_size);
	entity_sat_shadow_atlases.resize(p_new_size);
	entity_sat_shadow_locals.resize(p_new_size);
	entity_impostor_clips.resize(p_new_size);
	entity_palette_ids.resize(p_new_size);
	entity_shadow_coverages.resize(p_new_size);
	entity_shadow_tiers.resize(p_new_size);
	entity_lod_distances.resize(p_new_size);
	entity_lod_heights.resize(p_new_size);
	entity_lod_tiers.resize(p_new_size);
	entity_lod_shadow_levels.resize(p_new_size);
	entity_lod_animation_levels.resize(p_new_size);
	entity_lod_debug_levels.resize(p_new_size);
	lod_batch_actions.resize(p_new_size);
	lod_batch_shadow_levels.resize(p_new_size);
	lod_batch_animation_levels.resize(p_new_size);
	lod_batch_renderer_changed.resize(p_new_size);
	entity_transition_render_indices.resize(p_new_size);
	entity_transition_representations.resize(p_new_size);
	entity_transition_elapsed.resize(p_new_size);
	entity_generations.resize(p_new_size);
	entity_representations.resize(p_new_size);
	entity_shadow_modes.resize(p_new_size);
	entity_visible.resize(p_new_size);
	entity_playing.resize(p_new_size);
	entity_interactive.resize(p_new_size);
	entity_physics.resize(p_new_size);
	entity_capabilities.resize(p_new_size);
	entity_render_indices.resize(p_new_size);
	entity_alive.resize(p_new_size);
	for (uint32_t i = old_size; i < p_new_size; i++) {
		_initialize_entity_slot(i);
		entity_generations[i] = 0;
	}
}

uint32_t MultiMeshAnimator3D::_allocate_entity_slot() {
	uint32_t slot = UINT32_MAX;
	if (!free_slots.is_empty()) {
		slot = free_slots[free_slots.size() - 1];
		free_slots.resize(free_slots.size() - 1);
	} else {
		const uint32_t new_size = entity_alive.size() + 1;
		_resize_entity_arrays(new_size);
		slot = new_size - 1;
	}
	_initialize_entity_slot(slot);
	uint32_t generation = entity_generations[slot] + 1;
	if (generation == 0 || generation > 0x7FFFFFFFu) {
		generation = 1;
	}
	entity_generations[slot] = generation;
	entity_alive[slot] = 1;
	return slot;
}

uint32_t MultiMeshAnimator3D::_acquire_rig(const Ref<MultiMeshAnimatorRig> &p_rig, String &r_error) {
	if (p_rig.is_null()) {
		r_error = "rig is null";
		return UINT32_MAX;
	}
	if (!p_rig->is_valid()) {
		r_error = p_rig->get_validation_error();
		return UINT32_MAX;
	}
	const ObjectID rig_id = p_rig->get_instance_id();
	uint32_t *existing = rig_lookup.getptr(rig_id);
	if (existing != nullptr) {
		rig_ref_counts[*existing]++;
		return *existing;
	}
	const uint32_t index = rigs.size();
	rigs.push_back(p_rig);
	rig_ref_counts.push_back(1);
	rig_object_ids.push_back(rig_id);
	rig_lookup[rig_id] = index;
	return index;
}

void MultiMeshAnimator3D::_release_rig(uint32_t p_rig_index) {
	if (p_rig_index >= rigs.size()) {
		return;
	}
	if (rig_ref_counts[p_rig_index] > 1) {
		rig_ref_counts[p_rig_index]--;
		return;
	}
	const uint32_t last = rigs.size() - 1;
	const ObjectID removed_id = rig_object_ids[p_rig_index];
	rig_lookup.erase(removed_id);
	if (p_rig_index != last) {
		const ObjectID moved_id = rig_object_ids[last];
		rigs[p_rig_index] = rigs[last];
		rig_ref_counts[p_rig_index] = rig_ref_counts[last];
		rig_object_ids[p_rig_index] = moved_id;
		rig_lookup[moved_id] = p_rig_index;
		for (uint32_t i = 0; i < entity_alive.size(); i++) {
			if (entity_alive[i] && entity_rig_indices[i] == last) {
				entity_rig_indices[i] = p_rig_index;
			}
		}
	}
	rigs.resize(last);
	rig_ref_counts.resize(last);
	rig_object_ids.resize(last);
	if (renderer != nullptr) {
		renderer->release_rig(removed_id);
	}
}

bool MultiMeshAnimator3D::_acquire_impostor(const String &p_manifest_path, uint32_t &r_index, String &r_error) {
	if (impostor_renderer == nullptr) {
		r_error = "impostor renderer unavailable";
		return false;
	}
	uint32_t renderer_index = UINT32_MAX;
	if (!impostor_renderer->acquire_archetype(p_manifest_path, renderer_index, r_error)) {
		return false;
	}
	if (impostor_manifest_paths.size() <= renderer_index) {
		const uint32_t old_size = impostor_manifest_paths.size();
		impostor_manifest_paths.resize(renderer_index + 1);
		impostor_ref_counts.resize(renderer_index + 1);
		for (uint32_t i = old_size; i <= renderer_index; i++) {
			impostor_ref_counts[i] = 0;
		}
	}
	impostor_manifest_paths[renderer_index] = p_manifest_path;
	impostor_ref_counts[renderer_index]++;
	r_index = renderer_index;
	return true;
}

void MultiMeshAnimator3D::_release_impostor(uint32_t p_index) {
	if (p_index >= impostor_ref_counts.size() || impostor_ref_counts[p_index] == 0) {
		return;
	}
	impostor_ref_counts[p_index]--;
	if (impostor_renderer != nullptr) {
		impostor_renderer->release_archetype(p_index);
	}
}

bool MultiMeshAnimator3D::_is_impostor_entity(uint32_t p_slot) const {
	return entity_representations[p_slot] == uint8_t(REPRESENTATION_SDF_IMPOSTOR);
}

uint32_t MultiMeshAnimator3D::_add_impostor_render_entry(uint32_t p_slot, String &r_error) {
	if (impostor_renderer == nullptr) {
		r_error = "impostor renderer unavailable";
		return UINT32_MAX;
	}
	const uint32_t archetype_index = entity_impostor_indices[p_slot];
	if (archetype_index == UINT32_MAX) {
		r_error = "entity has no bound impostor archetype";
		return UINT32_MAX;
	}
	const float rate = _entity_phase_rate(p_slot);
	const float offset = _entity_phase_offset(p_slot, rate);
	const uint32_t local_index = impostor_renderer->add_entity(archetype_index, entity_transforms[p_slot], offset,
			entity_impostor_clips[p_slot], rate, entity_palette_ids[p_slot], entity_visible[p_slot] != 0, r_error);
	if (local_index != UINT32_MAX) {
		impostor_renderer->set_entity_shadow(archetype_index, local_index, entity_shadow_coverages[p_slot], entity_shadow_tiers[p_slot]);
		_set_entity_renderer_lod(p_slot, uint8_t(REPRESENTATION_SDF_IMPOSTOR), local_index);
	}
	return local_index;
}

void MultiMeshAnimator3D::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			_update_shadow_context();
			const Ref<World3D> world = get_world_3d();
			const RID world_scenario = world.is_valid() ? world->get_scenario() : RID();
			if (renderer != nullptr) {
				renderer->set_scenario(world_scenario);
				renderer->set_active(true);
				renderer->flush(batch_timeline_time);
			}
			if (impostor_renderer != nullptr) {
				impostor_renderer->set_scenario(world_scenario);
				impostor_renderer->set_active(true);
				impostor_renderer->flush(batch_timeline_time);
			}
			if (sat_shadow_renderer != nullptr) {
				sat_shadow_renderer->set_scenario(world_scenario);
				sat_shadow_renderer->set_active(sat_shadows_enabled);
				sat_shadow_renderer->flush(batch_timeline_time);
			}
			set_process_internal(true);
		} break;
		case NOTIFICATION_EXIT_TREE: {
			set_process_internal(false);
			if (renderer != nullptr) {
				renderer->set_active(false);
				renderer->set_scenario(RID());
			}
			if (impostor_renderer != nullptr) {
				impostor_renderer->set_active(false);
				impostor_renderer->set_scenario(RID());
			}
			if (sat_shadow_renderer != nullptr) {
				sat_shadow_renderer->set_active(false);
				sat_shadow_renderer->set_scenario(RID());
			}
		} break;
		case NOTIFICATION_INTERNAL_PROCESS: {
			const double delta = get_process_delta_time();
			_update_shadow_context();
			_update_lod_transitions(delta);
			_update_automatic_lod();
			_advance_population(delta);
			if (renderer != nullptr) {
				renderer->flush(batch_timeline_time);
			}
			if (impostor_renderer != nullptr) {
				impostor_renderer->flush(batch_timeline_time);
			}
			if (sat_shadow_renderer != nullptr) {
				sat_shadow_renderer->flush(batch_timeline_time);
			}
		} break;
	}
}

float MultiMeshAnimator3D::_entity_phase_rate(uint32_t p_slot) const {
	if (!entity_playing[p_slot]) {
		return 0.0f;
	}
	const double duration = entity_durations[p_slot];
	if (duration <= 0.0) {
		return 0.0f;
	}
	return float(double(entity_speeds[p_slot]) / duration);
}

float MultiMeshAnimator3D::_entity_phase_offset(uint32_t p_slot, float p_phase_rate) const {
	const double duration = entity_durations[p_slot];
	if (duration <= 0.0) {
		return 0.0f;
	}
	const double phase = Math::fposmod(entity_times[p_slot] / duration, 1.0);
	return float(Math::fposmod(phase - batch_timeline_time * double(p_phase_rate), 1.0));
}

void MultiMeshAnimator3D::_sync_entity_animation_to_renderer(uint32_t p_slot) {
	_sync_entity_sat_shadow_animation(p_slot);
	if (entity_render_indices[p_slot] == UINT32_MAX) {
		return;
	}
	const float rate = _entity_phase_rate(p_slot);
	const float offset = _entity_phase_offset(p_slot, rate);
	if (_is_impostor_entity(p_slot)) {
		if (impostor_renderer == nullptr) {
			return;
		}
		const uint32_t archetype_index = entity_impostor_indices[p_slot];
		if (archetype_index == UINT32_MAX) {
			return;
		}
		impostor_renderer->set_entity_animation(archetype_index, entity_render_indices[p_slot], offset,
				float(entity_impostor_clips[p_slot]), rate);
		return;
	}
	if (renderer == nullptr) {
		return;
	}
	const uint32_t rig_index = entity_rig_indices[p_slot];
	if (rig_index >= rigs.size()) {
		return;
	}
	const float clip_row = float(entity_animation_ids[p_slot]);
	renderer->set_entity_animation(rigs[rig_index]->get_instance_id(), entity_render_indices[p_slot], offset, clip_row, rate);
}

void MultiMeshAnimator3D::_remove_render_entry(uint32_t p_slot, uint8_t p_representation, uint32_t p_render_index) {
	if (p_render_index == UINT32_MAX) {
		return;
	}
	if (p_representation == uint8_t(REPRESENTATION_SDF_IMPOSTOR)) {
		const uint32_t archetype_index = entity_impostor_indices[p_slot];
		if (impostor_renderer != nullptr && archetype_index != UINT32_MAX) {
			impostor_renderer->remove_entity(archetype_index, p_render_index);
		}
		return;
	}
	if (p_representation != uint8_t(REPRESENTATION_BONEVAT_BATCH) || renderer == nullptr) {
		return;
	}
	const uint32_t rig_index = entity_rig_indices[p_slot];
	if (rig_index < rigs.size()) {
		renderer->remove_entity(rigs[rig_index]->get_instance_id(), p_render_index);
	}
}

void MultiMeshAnimator3D::_remove_entity_from_renderer(uint32_t p_slot) {
	const uint32_t outgoing_index = entity_transition_render_indices[p_slot];
	if (outgoing_index != UINT32_MAX) {
		_remove_render_entry(p_slot, entity_transition_representations[p_slot], outgoing_index);
		entity_transition_render_indices[p_slot] = UINT32_MAX;
		entity_transition_elapsed[p_slot] = 0.0;
		if (active_lod_transition_count > 0) {
			active_lod_transition_count--;
		}
	}
	_remove_render_entry(p_slot, entity_representations[p_slot], entity_render_indices[p_slot]);
	entity_render_indices[p_slot] = UINT32_MAX;
}

void MultiMeshAnimator3D::_set_entity_transition_alpha(uint32_t p_slot, uint8_t p_representation, uint32_t p_render_index, float p_alpha) {
	if (p_render_index == UINT32_MAX) {
		return;
	}
	if (p_representation == uint8_t(REPRESENTATION_SDF_IMPOSTOR)) {
		const uint32_t archetype_index = entity_impostor_indices[p_slot];
		if (impostor_renderer != nullptr && archetype_index != UINT32_MAX) {
			impostor_renderer->set_entity_transition_alpha(archetype_index, p_render_index, p_alpha);
		}
		return;
	}
	if (p_representation != uint8_t(REPRESENTATION_BONEVAT_BATCH) || renderer == nullptr) {
		return;
	}
	const uint32_t rig_index = entity_rig_indices[p_slot];
	if (rig_index < rigs.size()) {
		renderer->set_entity_transition_alpha(rigs[rig_index]->get_instance_id(), p_render_index, p_alpha);
	}
}

void MultiMeshAnimator3D::_finish_entity_lod_transition(uint32_t p_slot) {
	const uint32_t outgoing_index = entity_transition_render_indices[p_slot];
	if (outgoing_index == UINT32_MAX) {
		return;
	}
	_set_entity_transition_alpha(p_slot, entity_representations[p_slot], entity_render_indices[p_slot], 1.0f);
	_remove_render_entry(p_slot, entity_transition_representations[p_slot], outgoing_index);
	entity_transition_render_indices[p_slot] = UINT32_MAX;
	entity_transition_elapsed[p_slot] = 0.0;
	if (active_lod_transition_count > 0) {
		active_lod_transition_count--;
	}
}

void MultiMeshAnimator3D::_reverse_entity_lod_transition(uint32_t p_slot, uint8_t p_new_representation) {
	if (p_slot >= entity_alive.size() || !entity_alive[p_slot]) {
		return;
	}
	if (entity_transition_render_indices[p_slot] == UINT32_MAX || entity_transition_representations[p_slot] != p_new_representation) {
		return;
	}
	const bool reverse_to_vat = p_new_representation == uint8_t(REPRESENTATION_BONEVAT_BATCH);
	const bool reverse_to_impostor = p_new_representation == uint8_t(REPRESENTATION_SDF_IMPOSTOR);
	if (!reverse_to_vat && !reverse_to_impostor) {
		return;
	}
	if (reverse_to_vat && entity_rig_indices[p_slot] >= rigs.size()) {
		return;
	}
	if (reverse_to_impostor && (impostor_renderer == nullptr || entity_impostor_indices[p_slot] == UINT32_MAX)) {
		return;
	}
	// Promote the outgoing entry and demote the current target without
	// removing/re-adding either one, preserving the current visual weights.
	const double old_duration = entity_durations[p_slot];
	const double normalized_phase = old_duration > 0.0 ? Math::fposmod(entity_times[p_slot] / old_duration, 1.0) : 0.0;
	const float old_progress = lod_transition_duration > 0.0f
			? float(CLAMP(entity_transition_elapsed[p_slot] / double(lod_transition_duration), 0.0, 1.0))
			: 1.0f;
	const uint8_t previous_target_representation = entity_representations[p_slot];
	const uint32_t previous_target_index = entity_render_indices[p_slot];
	const uint32_t previous_outgoing_index = entity_transition_render_indices[p_slot];
	entity_representations[p_slot] = p_new_representation;
	entity_transition_representations[p_slot] = previous_target_representation;
	entity_render_indices[p_slot] = previous_outgoing_index;
	entity_transition_render_indices[p_slot] = previous_target_index;
	if (reverse_to_vat) {
		const int32_t animation_id = entity_animation_ids[p_slot];
		const double new_duration = animation_id >= 0 ? rigs[entity_rig_indices[p_slot]]->get_animation_duration(animation_id) : 0.0;
		entity_durations[p_slot] = new_duration;
		entity_times[p_slot] = normalized_phase * new_duration;
	} else {
		const uint32_t archetype_index = entity_impostor_indices[p_slot];
		const double new_duration = impostor_renderer->get_duration(archetype_index);
		entity_durations[p_slot] = new_duration;
		entity_times[p_slot] = normalized_phase * new_duration;
		if (impostor_renderer->is_static(archetype_index)) {
			entity_playing[p_slot] = 0;
		}
		if (entity_rig_indices[p_slot] >= rigs.size()) {
			entity_animation_ids[p_slot] = entity_impostor_clips[p_slot];
		}
	}
	const float target_progress = 1.0f - old_progress;
	entity_transition_elapsed[p_slot] = lod_transition_duration > 0.0f ? double(target_progress) * double(lod_transition_duration) : 0.0;
	float incoming_alpha = 1.0f;
	float outgoing_alpha = 0.0f;
	_split_transition_alphas(target_progress, incoming_alpha, outgoing_alpha);
	_set_entity_transition_alpha(p_slot, entity_representations[p_slot], entity_render_indices[p_slot], incoming_alpha);
	_set_entity_transition_alpha(p_slot, entity_transition_representations[p_slot], entity_transition_render_indices[p_slot], outgoing_alpha);
	_sync_entity_animation_to_renderer(p_slot);
}

bool MultiMeshAnimator3D::_prepare_representation_switch(uint32_t p_slot, uint32_t &r_old_render_index, uint8_t &r_old_representation) {
	if (entity_transition_render_indices[p_slot] != UINT32_MAX) {
		_finish_entity_lod_transition(p_slot);
	}
	r_old_render_index = entity_render_indices[p_slot];
	r_old_representation = entity_representations[p_slot];
	if (lod_transition_duration > 0.0f && r_old_render_index != UINT32_MAX) {
		return true;
	}
	_remove_entity_from_renderer(p_slot);
	return false;
}

void MultiMeshAnimator3D::_commit_representation_switch(uint32_t p_slot, bool p_smooth, uint32_t p_old_render_index, uint8_t p_old_representation) {
	if (!p_smooth) {
		return;
	}
	entity_transition_render_indices[p_slot] = p_old_render_index;
	entity_transition_representations[p_slot] = p_old_representation;
	entity_transition_elapsed[p_slot] = 0.0;
	active_lod_transition_count++;
	_set_entity_transition_alpha(p_slot, entity_representations[p_slot], entity_render_indices[p_slot], 0.0f);
	_set_entity_transition_alpha(p_slot, p_old_representation, p_old_render_index, 1.0f);
}

void MultiMeshAnimator3D::_sync_entity_transition_transform(uint32_t p_slot, const Transform3D &p_transform) {
	const uint32_t outgoing_index = entity_transition_render_indices[p_slot];
	if (outgoing_index == UINT32_MAX) {
		return;
	}
	const uint8_t representation = entity_transition_representations[p_slot];
	if (representation == uint8_t(REPRESENTATION_SDF_IMPOSTOR)) {
		const uint32_t archetype_index = entity_impostor_indices[p_slot];
		if (impostor_renderer != nullptr && archetype_index != UINT32_MAX) {
			impostor_renderer->set_entity_transform(archetype_index, outgoing_index, p_transform);
		}
		return;
	}
	if (representation != uint8_t(REPRESENTATION_BONEVAT_BATCH) || renderer == nullptr) {
		return;
	}
	const uint32_t rig_index = entity_rig_indices[p_slot];
	if (rig_index < rigs.size()) {
		renderer->set_entity_transform(rigs[rig_index]->get_instance_id(), outgoing_index, p_transform);
	}
}

void MultiMeshAnimator3D::_sync_entity_shadow_to_renderer(uint32_t p_slot) {
	if (impostor_renderer == nullptr) {
		return;
	}
	const uint32_t archetype_index = entity_impostor_indices[p_slot];
	if (archetype_index == UINT32_MAX) {
		return;
	}
	if (_is_impostor_entity(p_slot) && entity_render_indices[p_slot] != UINT32_MAX) {
		impostor_renderer->set_entity_shadow(archetype_index, entity_render_indices[p_slot],
				entity_shadow_coverages[p_slot], entity_shadow_tiers[p_slot]);
	}
	if (entity_transition_render_indices[p_slot] != UINT32_MAX &&
			entity_transition_representations[p_slot] == uint8_t(REPRESENTATION_SDF_IMPOSTOR)) {
		impostor_renderer->set_entity_shadow(archetype_index, entity_transition_render_indices[p_slot],
				entity_shadow_coverages[p_slot], entity_shadow_tiers[p_slot]);
	}
}

void MultiMeshAnimator3D::_sync_entity_transition_visibility(uint32_t p_slot, bool p_visible) {
	const uint32_t outgoing_index = entity_transition_render_indices[p_slot];
	if (outgoing_index == UINT32_MAX) {
		return;
	}
	const uint8_t representation = entity_transition_representations[p_slot];
	if (representation == uint8_t(REPRESENTATION_SDF_IMPOSTOR)) {
		const uint32_t archetype_index = entity_impostor_indices[p_slot];
		if (impostor_renderer != nullptr && archetype_index != UINT32_MAX) {
			impostor_renderer->set_entity_visibility(archetype_index, outgoing_index, p_visible);
		}
		return;
	}
	if (representation != uint8_t(REPRESENTATION_BONEVAT_BATCH) || renderer == nullptr) {
		return;
	}
	const uint32_t rig_index = entity_rig_indices[p_slot];
	if (rig_index < rigs.size()) {
		renderer->set_entity_visibility(rigs[rig_index]->get_instance_id(), outgoing_index, p_visible);
	}
}

void MultiMeshAnimator3D::_update_lod_transitions(double p_delta) {
	if (active_lod_transition_count <= 0 || entity_alive.is_empty()) {
		return;
	}
	for (uint32_t i = 0; i < entity_alive.size(); i++) {
		if (!entity_alive[i] || entity_transition_render_indices[i] == UINT32_MAX) {
			continue;
		}
		entity_transition_elapsed[i] += MAX(p_delta, 0.0);
		const float progress = lod_transition_duration > 0.0f
				? float(CLAMP(entity_transition_elapsed[i] / double(lod_transition_duration), 0.0, 1.0))
				: 1.0f;
		float incoming_alpha = 1.0f;
		float outgoing_alpha = 0.0f;
		_split_transition_alphas(progress, incoming_alpha, outgoing_alpha);
		_set_entity_transition_alpha(i, entity_representations[i], entity_render_indices[i], incoming_alpha);
		_set_entity_transition_alpha(i, entity_transition_representations[i], entity_transition_render_indices[i], outgoing_alpha);
		if (progress >= 1.0f) {
			_finish_entity_lod_transition(i);
		}
	}
}

float MultiMeshAnimator3D::_query_lod_terrain_height(float p_x, float p_z) {
	const float fallback = lod_settings.is_valid() ? lod_settings->get_reference_ground_height() : 0.0f;
	if (!lod_terrain_height_callable.is_valid()) {
		if (terrain_heightfield != nullptr && terrain_heightfield->is_valid()) {
			lod_total_terrain_height_queries++;
			bool sample_valid = false;
			const float height_value = terrain_heightfield->sample_height(p_x, p_z, &sample_valid);
			if (sample_valid) {
				return height_value;
			}
		}
		return fallback;
	}
	lod_total_terrain_height_queries++;
	const Variant result = lod_terrain_height_callable.call(Vector2(p_x, p_z));
	if (result.get_type() == Variant::FLOAT || result.get_type() == Variant::INT) {
		const float value = float(result);
		if (std::isfinite(value)) {
			return value;
		}
	}
	return fallback;
}

bool MultiMeshAnimator3D::_resolve_lod_ground_focus(const Vector3 &p_ray_origin,
		const Vector3 &p_ray_direction) {
	if (lod_terrain_focus_callable.is_valid()) {
		lod_total_terrain_focus_queries++;
		const Variant result = lod_terrain_focus_callable.call(p_ray_origin, p_ray_direction);
		if (result.get_type() != Variant::VECTOR3) {
			return false;
		}
		lod_cached_focus_point = result;
		lod_has_cached_focus = true;
		return true;
	}
	if (terrain_heightfield != nullptr && terrain_heightfield->is_valid()) {
		lod_total_terrain_focus_queries++;
		Vector3 hit;
		if (terrain_heightfield->raycast_focus(p_ray_origin, p_ray_direction, hit)) {
			lod_cached_focus_point = hit;
			lod_has_cached_focus = true;
			return true;
		}
	}
	const float ground_height = lod_settings.is_valid() ? lod_settings->get_reference_ground_height() : 0.0f;
	if (std::fabs(p_ray_direction.y) <= 1e-6f) {
		return false;
	}
	const float distance = (ground_height - p_ray_origin.y) / p_ray_direction.y;
	if (!std::isfinite(distance) || distance <= 1e-5f) {
		return false;
	}
	lod_cached_focus_point = p_ray_origin + p_ray_direction * distance;
	lod_has_cached_focus = true;
	return true;
}

void MultiMeshAnimator3D::_push_impostor_lighting() {
	if (impostor_renderer == nullptr) {
		return;
	}
	bool want_enabled = impostor_lighting_enabled && shadow_light_context != nullptr && shadow_light_context->is_valid();
	Vector3 direction = want_enabled ? shadow_light_context->get_direction() : Vector3(0.0f, -1.0f, 0.0f);
	Color color = want_enabled ? shadow_light_context->get_color() : Color(1.0f, 1.0f, 1.0f, 1.0f);
	float energy = want_enabled ? shadow_light_context->get_energy() : 1.0f;
	if (want_enabled == applied_impostor_lighting_enabled &&
			(!want_enabled || (direction.is_equal_approx(applied_light_direction) &&
									  color.is_equal_approx(applied_light_color) &&
									  Math::is_equal_approx(energy, applied_light_energy)))) {
		if (Math::is_equal_approx(impostor_light_ambient, applied_light_ambient) &&
				Math::is_equal_approx(impostor_light_orientation_strength, applied_light_orientation_strength)) {
			return;
		}
	}
	if (want_enabled) {
		applied_light_direction = direction;
		applied_light_color = color;
		applied_light_energy = energy;
	}
	applied_impostor_lighting_enabled = want_enabled;
	applied_light_ambient = impostor_light_ambient;
	applied_light_orientation_strength = impostor_light_orientation_strength;
	impostor_renderer->set_lighting_state(want_enabled, direction, color, energy, impostor_light_ambient,
			impostor_light_wrap, impostor_light_vertical_strength, impostor_light_orientation_strength);
}

void MultiMeshAnimator3D::_update_shadow_context() {
	if (shadow_light_context != nullptr) {
		shadow_light_context->update();
	}
	if (terrain_heightfield != nullptr) {
		terrain_heightfield->update_if_needed();
	}
	_push_impostor_lighting();
	_update_sat_shadow_context();
}

void MultiMeshAnimator3D::_update_sat_shadow_context() {
	if (sat_shadow_renderer == nullptr) {
		return;
	}
	const bool light_ok = shadow_light_context != nullptr && shadow_light_context->is_valid();
	const Vector3 direction = light_ok ? shadow_light_context->get_direction() : Vector3(0.0f, -1.0f, 0.0f);
	const float softness = light_ok ? shadow_light_context->get_softness_texels() : SatShadowRenderer::DEFAULT_SOFTNESS_TEXELS;
	sat_shadow_renderer->set_light_state(light_ok, direction, softness);
	const float solar_scale = shadow_light_context != nullptr ? shadow_light_context->get_solar_softness_scale() : SatShadowRenderer::DEFAULT_SOLAR_SOFTNESS_SCALE;
	const float caster_height = shadow_light_context != nullptr ? shadow_light_context->get_penumbra_caster_height() : SatShadowRenderer::DEFAULT_PENUMBRA_CASTER_HEIGHT;
	const float max_world_width = shadow_light_context != nullptr ? shadow_light_context->get_max_penumbra_world_width() : SatShadowRenderer::DEFAULT_MAX_PENUMBRA_WORLD_WIDTH;
	const float tan_elevation = shadow_light_context != nullptr ? shadow_light_context->get_elevation_tangent() : 0.0f;
	const Vector2 travel_horizontal = shadow_light_context != nullptr ? shadow_light_context->get_travel_horizontal() : Vector2();
	const bool sun_above_horizon = shadow_light_context != nullptr ? shadow_light_context->is_sun_above_horizon() : true;
	const float opacity_scale = shadow_light_context != nullptr ? shadow_light_context->get_opacity_scale() : 1.0f;
	sat_shadow_renderer->set_solar_penumbra_state(sat_penumbra_mode, solar_scale, caster_height, max_world_width,
			tan_elevation, travel_horizontal, opacity_scale, sat_penumbra_height_gradient_enabled, sun_above_horizon);
	if (terrain_heightfield != nullptr && terrain_heightfield->is_valid() && terrain_heightfield->get_height_texture().is_valid()) {
		sat_shadow_renderer->set_terrain_state(terrain_heightfield->get_height_texture(), terrain_heightfield->get_min_xz(),
				terrain_heightfield->get_size_xz(), terrain_heightfield->get_cell_size(), terrain_heightfield->get_cells_x(),
				terrain_heightfield->get_cells_z(), sat_shadow_terrain_bias);
	} else {
		sat_shadow_renderer->clear_terrain_state();
	}
}

void MultiMeshAnimator3D::set_shadow_light(Light3D *p_light) {
	if (shadow_light_context == nullptr) {
		return;
	}
	shadow_light_context->set_light(p_light);
	shadow_light_context->update();
	_push_impostor_lighting();
	_update_sat_shadow_context();
}

Light3D *MultiMeshAnimator3D::get_shadow_light() const {
	return shadow_light_context != nullptr ? shadow_light_context->get_light() : nullptr;
}

void MultiMeshAnimator3D::set_terrain_receiver(MeshInstance3D *p_receiver) {
	if (terrain_heightfield == nullptr) {
		return;
	}
	terrain_heightfield->set_receiver(p_receiver);
	terrain_heightfield->update_if_needed();
	_update_sat_shadow_context();
}

MeshInstance3D *MultiMeshAnimator3D::get_terrain_receiver() const {
	return terrain_heightfield != nullptr ? terrain_heightfield->get_receiver() : nullptr;
}

void MultiMeshAnimator3D::refresh_shadow_terrain() {
	if (terrain_heightfield == nullptr) {
		return;
	}
	terrain_heightfield->mark_dirty();
	terrain_heightfield->update_if_needed();
	_update_sat_shadow_context();
}

void MultiMeshAnimator3D::set_impostor_lighting_enabled(bool p_enabled) {
	impostor_lighting_enabled = p_enabled;
	_push_impostor_lighting();
}

void MultiMeshAnimator3D::set_impostor_light_ambient(float p_ambient) {
	if (!std::isfinite(p_ambient)) {
		return;
	}
	impostor_light_ambient = CLAMP(p_ambient, 0.0f, 1.0f);
	_push_impostor_lighting();
}

void MultiMeshAnimator3D::set_impostor_light_wrap(float p_wrap) {
	if (!std::isfinite(p_wrap)) {
		return;
	}
	impostor_light_wrap = CLAMP(p_wrap, 0.0f, 1.0f);
	applied_light_energy = -1.0f;
	_push_impostor_lighting();
}

void MultiMeshAnimator3D::set_impostor_light_vertical_strength(float p_strength) {
	if (!std::isfinite(p_strength)) {
		return;
	}
	impostor_light_vertical_strength = CLAMP(p_strength, 0.0f, 1.0f);
	applied_light_energy = -1.0f;
	_push_impostor_lighting();
}

void MultiMeshAnimator3D::set_impostor_light_orientation_strength(float p_strength) {
	if (!std::isfinite(p_strength)) {
		return;
	}
	impostor_light_orientation_strength = CLAMP(p_strength, 0.0f, 1.0f);
	_push_impostor_lighting();
}

void MultiMeshAnimator3D::set_sat_penumbra_mode(int p_mode) {
	sat_penumbra_mode = CLAMP(p_mode, int(SAT_PENUMBRA_HARD), int(SAT_PENUMBRA_PHYSICAL));
	_update_sat_shadow_context();
}

void MultiMeshAnimator3D::set_sat_penumbra_height_gradient_enabled(bool p_enabled) {
	sat_penumbra_height_gradient_enabled = p_enabled;
	_update_sat_shadow_context();
}

void MultiMeshAnimator3D::set_sat_sun_angular_diameter(float p_radians) {
	if (shadow_light_context == nullptr) {
		return;
	}
	shadow_light_context->set_sun_angular_diameter(p_radians);
	_update_sat_shadow_context();
}

float MultiMeshAnimator3D::get_sat_sun_angular_diameter() const {
	return shadow_light_context != nullptr ? shadow_light_context->get_sun_angular_diameter() : ShadowLightContext::DEFAULT_SUN_ANGULAR_DIAMETER;
}

void MultiMeshAnimator3D::set_sat_min_elevation_squared(float p_value) {
	if (shadow_light_context == nullptr) {
		return;
	}
	shadow_light_context->set_min_elevation_squared(p_value);
	_update_sat_shadow_context();
}

float MultiMeshAnimator3D::get_sat_min_elevation_squared() const {
	return shadow_light_context != nullptr ? shadow_light_context->get_min_elevation_squared() : ShadowLightContext::DEFAULT_MIN_ELEVATION_SQUARED;
}

void MultiMeshAnimator3D::set_sat_max_penumbra_world_width(float p_width) {
	if (shadow_light_context == nullptr) {
		return;
	}
	shadow_light_context->set_max_penumbra_world_width(p_width);
	_update_sat_shadow_context();
}

float MultiMeshAnimator3D::get_sat_max_penumbra_world_width() const {
	return shadow_light_context != nullptr ? shadow_light_context->get_max_penumbra_world_width() : ShadowLightContext::DEFAULT_MAX_PENUMBRA_WORLD_WIDTH;
}

void MultiMeshAnimator3D::set_sat_penumbra_caster_height(float p_height) {
	if (shadow_light_context == nullptr) {
		return;
	}
	shadow_light_context->set_penumbra_caster_height(p_height);
	_update_sat_shadow_context();
}

float MultiMeshAnimator3D::get_sat_penumbra_caster_height() const {
	return shadow_light_context != nullptr ? shadow_light_context->get_penumbra_caster_height() : ShadowLightContext::DEFAULT_PENUMBRA_CASTER_HEIGHT;
}

void MultiMeshAnimator3D::set_sat_low_sun_opacity_scale(float p_scale) {
	if (shadow_light_context == nullptr) {
		return;
	}
	shadow_light_context->set_low_sun_opacity_scale(p_scale);
	_update_sat_shadow_context();
}

float MultiMeshAnimator3D::get_sat_low_sun_opacity_scale() const {
	return shadow_light_context != nullptr ? shadow_light_context->get_low_sun_opacity_scale() : ShadowLightContext::DEFAULT_LOW_SUN_OPACITY_SCALE;
}

void MultiMeshAnimator3D::set_sat_high_sun_opacity_scale(float p_scale) {
	if (shadow_light_context == nullptr) {
		return;
	}
	shadow_light_context->set_high_sun_opacity_scale(p_scale);
	_update_sat_shadow_context();
}

float MultiMeshAnimator3D::get_sat_high_sun_opacity_scale() const {
	return shadow_light_context != nullptr ? shadow_light_context->get_high_sun_opacity_scale() : ShadowLightContext::DEFAULT_HIGH_SUN_OPACITY_SCALE;
}

float MultiMeshAnimator3D::get_shadow_penumbra_world_width() const {
	return shadow_light_context != nullptr ? shadow_light_context->get_penumbra_world_width() : 0.0f;
}

float MultiMeshAnimator3D::get_shadow_solar_softness_scale() const {
	return shadow_light_context != nullptr ? shadow_light_context->get_solar_softness_scale() : ShadowLightContext::DEFAULT_SUN_ANGULAR_DIAMETER;
}

float MultiMeshAnimator3D::get_shadow_opacity_scale() const {
	return shadow_light_context != nullptr ? shadow_light_context->get_opacity_scale() : 1.0f;
}

void MultiMeshAnimator3D::set_sat_low_sun_elevation_degrees(float p_degrees) {
	if (shadow_light_context != nullptr) {
		shadow_light_context->set_low_sun_elevation_degrees(p_degrees);
	}
}

float MultiMeshAnimator3D::get_sat_low_sun_elevation_degrees() const {
	return shadow_light_context != nullptr ? shadow_light_context->get_low_sun_elevation_degrees() : ShadowLightContext::DEFAULT_LOW_SUN_ELEVATION_DEGREES;
}

void MultiMeshAnimator3D::set_sat_high_sun_elevation_degrees(float p_degrees) {
	if (shadow_light_context != nullptr) {
		shadow_light_context->set_high_sun_elevation_degrees(p_degrees);
	}
}

float MultiMeshAnimator3D::get_sat_high_sun_elevation_degrees() const {
	return shadow_light_context != nullptr ? shadow_light_context->get_high_sun_elevation_degrees() : ShadowLightContext::DEFAULT_HIGH_SUN_ELEVATION_DEGREES;
}

void MultiMeshAnimator3D::set_sat_low_sun_softness(float p_softness) {
	if (shadow_light_context != nullptr) {
		shadow_light_context->set_low_sun_softness(p_softness);
	}
}

float MultiMeshAnimator3D::get_sat_low_sun_softness() const {
	return shadow_light_context != nullptr ? shadow_light_context->get_low_sun_softness() : ShadowLightContext::DEFAULT_LOW_SUN_SOFTNESS;
}

void MultiMeshAnimator3D::set_sat_high_sun_softness(float p_softness) {
	if (shadow_light_context != nullptr) {
		shadow_light_context->set_high_sun_softness(p_softness);
	}
}

float MultiMeshAnimator3D::get_sat_high_sun_softness() const {
	return shadow_light_context != nullptr ? shadow_light_context->get_high_sun_softness() : ShadowLightContext::DEFAULT_HIGH_SUN_SOFTNESS;
}

float MultiMeshAnimator3D::get_shadow_softness_for_elevation(float p_elevation_degrees) const {
	return shadow_light_context != nullptr ? shadow_light_context->get_softness_for_elevation(p_elevation_degrees) : 0.0f;
}

float MultiMeshAnimator3D::get_shadow_softness_texels() const {
	if (shadow_light_context == nullptr || !shadow_light_context->is_valid()) {
		return 0.0f;
	}
	return shadow_light_context->get_softness_texels();
}

void MultiMeshAnimator3D::set_terrain_target_cell_size(float p_cell_size) {
	if (terrain_heightfield != nullptr) {
		terrain_heightfield->set_target_cell_size(p_cell_size);
	}
}

float MultiMeshAnimator3D::get_terrain_target_cell_size() const {
	return terrain_heightfield != nullptr ? terrain_heightfield->get_target_cell_size() : TerrainHeightfield::DEFAULT_TARGET_CELL_SIZE;
}

void MultiMeshAnimator3D::set_terrain_heightfield_resolution(int p_resolution) {
	if (terrain_heightfield != nullptr) {
		terrain_heightfield->set_requested_resolution(p_resolution);
	}
}

int MultiMeshAnimator3D::get_terrain_heightfield_resolution() const {
	return terrain_heightfield != nullptr ? terrain_heightfield->get_requested_resolution() : 0;
}

bool MultiMeshAnimator3D::is_shadow_light_valid() const {
	return shadow_light_context != nullptr && shadow_light_context->is_valid();
}

Vector3 MultiMeshAnimator3D::get_shadow_light_direction() const {
	return shadow_light_context != nullptr ? shadow_light_context->get_direction() : Vector3(0.0f, -1.0f, 0.0f);
}

Dictionary MultiMeshAnimator3D::get_shadow_light_info() const {
	return shadow_light_context != nullptr ? shadow_light_context->get_info() : Dictionary();
}

bool MultiMeshAnimator3D::is_shadow_terrain_valid() const {
	return terrain_heightfield != nullptr && terrain_heightfield->is_valid();
}

float MultiMeshAnimator3D::sample_shadow_terrain_height(float p_x, float p_z) const {
	if (terrain_heightfield == nullptr) {
		return 0.0f;
	}
	return terrain_heightfield->sample_height(p_x, p_z);
}

bool MultiMeshAnimator3D::is_shadow_terrain_height_valid(float p_x, float p_z) const {
	if (terrain_heightfield == nullptr || !terrain_heightfield->is_valid()) {
		return false;
	}
	bool sample_valid = false;
	terrain_heightfield->sample_height(p_x, p_z, &sample_valid);
	return sample_valid;
}

Variant MultiMeshAnimator3D::raycast_shadow_terrain(const Vector3 &p_ray_origin, const Vector3 &p_ray_direction) const {
	if (terrain_heightfield == nullptr || !terrain_heightfield->is_valid()) {
		return Variant();
	}
	Vector3 hit;
	if (!terrain_heightfield->raycast_focus(p_ray_origin, p_ray_direction, hit)) {
		return Variant();
	}
	return hit;
}

Ref<Texture2D> MultiMeshAnimator3D::get_shadow_terrain_height_texture() const {
	return terrain_heightfield != nullptr ? terrain_heightfield->get_height_texture() : Ref<Texture2D>();
}

Dictionary MultiMeshAnimator3D::get_shadow_terrain_info() const {
	return terrain_heightfield != nullptr ? terrain_heightfield->get_info() : Dictionary();
}

void MultiMeshAnimator3D::_add_sat_shadow_entry(uint32_t p_slot) {
	if (sat_shadow_renderer == nullptr) {
		return;
	}
	const uint32_t atlas_index = entity_sat_shadow_atlases[p_slot];
	if (atlas_index == UINT32_MAX) {
		entity_sat_shadow_locals[p_slot] = UINT32_MAX;
		return;
	}
	const float rate = _entity_phase_rate(p_slot);
	const float offset = _entity_phase_offset(p_slot, rate);
	const int tier = entity_lod_shadow_levels[p_slot] == 255 ? 0 : CLAMP(int(entity_lod_shadow_levels[p_slot]), 0, 8);
	const bool visible = entity_visible[p_slot] != 0;
	String error;
	const uint32_t local_index = sat_shadow_renderer->add_entity(atlas_index, entity_transforms[p_slot], offset, rate, tier, visible, error);
	if (local_index == UINT32_MAX) {
		ERR_PRINT(vformat("MultiMeshAnimator3D: failed to add SAT shadow entry: %s", error));
		entity_sat_shadow_locals[p_slot] = UINT32_MAX;
		return;
	}
	entity_sat_shadow_locals[p_slot] = local_index;
}

void MultiMeshAnimator3D::_remove_sat_shadow_entry(uint32_t p_slot) {
	if (sat_shadow_renderer == nullptr) {
		return;
	}
	const uint32_t atlas_index = entity_sat_shadow_atlases[p_slot];
	const uint32_t local_index = entity_sat_shadow_locals[p_slot];
	if (atlas_index != UINT32_MAX && local_index != UINT32_MAX) {
		sat_shadow_renderer->remove_entity(atlas_index, local_index);
	}
	entity_sat_shadow_locals[p_slot] = UINT32_MAX;
}

void MultiMeshAnimator3D::_sync_entity_sat_shadow_transform(uint32_t p_slot) {
	if (sat_shadow_renderer == nullptr) {
		return;
	}
	const uint32_t atlas_index = entity_sat_shadow_atlases[p_slot];
	const uint32_t local_index = entity_sat_shadow_locals[p_slot];
	if (atlas_index != UINT32_MAX && local_index != UINT32_MAX) {
		sat_shadow_renderer->set_entity_transform(atlas_index, local_index, entity_transforms[p_slot]);
	}
}

void MultiMeshAnimator3D::_sync_entity_sat_shadow_visibility(uint32_t p_slot) {
	if (sat_shadow_renderer == nullptr) {
		return;
	}
	const uint32_t atlas_index = entity_sat_shadow_atlases[p_slot];
	const uint32_t local_index = entity_sat_shadow_locals[p_slot];
	if (atlas_index != UINT32_MAX && local_index != UINT32_MAX) {
		sat_shadow_renderer->set_entity_visibility(atlas_index, local_index, entity_visible[p_slot] != 0);
	}
}

void MultiMeshAnimator3D::_sync_entity_sat_shadow_animation(uint32_t p_slot) {
	if (sat_shadow_renderer == nullptr) {
		return;
	}
	const uint32_t atlas_index = entity_sat_shadow_atlases[p_slot];
	const uint32_t local_index = entity_sat_shadow_locals[p_slot];
	if (atlas_index == UINT32_MAX || local_index == UINT32_MAX) {
		return;
	}
	const float rate = _entity_phase_rate(p_slot);
	const float offset = _entity_phase_offset(p_slot, rate);
	sat_shadow_renderer->set_entity_animation(atlas_index, local_index, offset, rate);
}

void MultiMeshAnimator3D::_sync_entity_sat_shadow_tier(uint32_t p_slot) {
	if (sat_shadow_renderer == nullptr) {
		return;
	}
	const uint32_t atlas_index = entity_sat_shadow_atlases[p_slot];
	const uint32_t local_index = entity_sat_shadow_locals[p_slot];
	if (atlas_index == UINT32_MAX || local_index == UINT32_MAX) {
		return;
	}
	const int tier = entity_lod_shadow_levels[p_slot] == 255 ? 0 : CLAMP(int(entity_lod_shadow_levels[p_slot]), 0, 8);
	sat_shadow_renderer->set_entity_tier(atlas_index, local_index, tier);
}

void MultiMeshAnimator3D::set_entity_sat_shadow(EntityID p_entity, const String &p_atlas_json_path) {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		ERR_PRINT("MultiMeshAnimator3D: set_entity_sat_shadow received an invalid or stale EntityID.");
		return;
	}
	if (p_atlas_json_path.is_empty()) {
		clear_entity_sat_shadow(p_entity);
		return;
	}
	if (sat_shadow_renderer == nullptr) {
		ERR_PRINT("MultiMeshAnimator3D: SAT shadow renderer unavailable.");
		return;
	}
	String error;
	uint32_t new_atlas_index = UINT32_MAX;
	if (!sat_shadow_renderer->acquire_atlas(p_atlas_json_path, new_atlas_index, error)) {
		ERR_PRINT(vformat("MultiMeshAnimator3D: could not acquire SAT shadow atlas '%s': %s", p_atlas_json_path, error));
		return;
	}
	const uint32_t old_atlas_index = entity_sat_shadow_atlases[slot];
	_remove_sat_shadow_entry(slot);
	if (old_atlas_index != UINT32_MAX && sat_shadow_renderer != nullptr) {
		sat_shadow_renderer->release_atlas(old_atlas_index);
	}
	entity_sat_shadow_atlases[slot] = new_atlas_index;
	_add_sat_shadow_entry(slot);
}

void MultiMeshAnimator3D::clear_entity_sat_shadow(EntityID p_entity) {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		ERR_PRINT("MultiMeshAnimator3D: clear_entity_sat_shadow received an invalid or stale EntityID.");
		return;
	}
	const uint32_t old_atlas_index = entity_sat_shadow_atlases[slot];
	_remove_sat_shadow_entry(slot);
	entity_sat_shadow_atlases[slot] = UINT32_MAX;
	if (old_atlas_index != UINT32_MAX && sat_shadow_renderer != nullptr) {
		sat_shadow_renderer->release_atlas(old_atlas_index);
	}
}

String MultiMeshAnimator3D::get_entity_sat_shadow(EntityID p_entity) const {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		return String();
	}
	const uint32_t atlas_index = entity_sat_shadow_atlases[slot];
	if (atlas_index == UINT32_MAX || sat_shadow_renderer == nullptr) {
		return String();
	}
	return sat_shadow_renderer->get_atlas_path(atlas_index);
}

void MultiMeshAnimator3D::set_sat_shadows_enabled(bool p_enabled) {
	sat_shadows_enabled = p_enabled;
	if (sat_shadow_renderer != nullptr) {
		sat_shadow_renderer->set_active(sat_shadows_enabled && is_inside_tree());
	}
}

void MultiMeshAnimator3D::set_sat_shadow_terrain_bias(float p_bias) {
	if (!std::isfinite(p_bias)) {
		return;
	}
	sat_shadow_terrain_bias = CLAMP(p_bias, 0.0f, 5.0f);
	_update_sat_shadow_context();
}

Dictionary MultiMeshAnimator3D::get_sat_shadow_info() const {
	return sat_shadow_renderer != nullptr ? sat_shadow_renderer->get_statistics() : Dictionary();
}

bool MultiMeshAnimator3D::_build_lod_camera_context(Camera3D *p_camera, Viewport *p_viewport) {
	lod_context.context_valid = false;
	if (p_camera == nullptr || p_viewport == nullptr || !lod_settings.is_valid()) {
		return false;
	}
	const SdfLodSettings *settings = lod_settings.ptr();
	const SdfLodSettings::LodSelectionMode mode = settings->get_selection_mode();
	const bool use_projected_size = settings->is_using_projected_size();
	const bool needs_projection = mode != SdfLodSettings::LOD_SELECTION_CAMERA_DISTANCE || use_projected_size;
	const Transform3D camera_transform = p_camera->get_camera_transform();

	lod_context.mode = mode;
	lod_context.needs_projection = needs_projection;
	lod_context.use_projected_size = use_projected_size;
	lod_context.orthographic = p_camera->get_projection() == Camera3D::PROJECTION_ORTHOGONAL;
	lod_context.camera_position = camera_transform.origin;
	lod_context.lod_origin = camera_transform.origin;
	lod_context.lod_origin_forward_offset = 0.0f;
	lod_context.use_forward_shifted_ladder = false;
	lod_context.canonical_forward_radii.clear();
	lod_context.camera_altitude = 0.0f;
	lod_context.camera_down_degrees = 0.0f;
	lod_context.altitude_component_blend = 0.0f;
	lod_context.tilt_component_blend = 0.0f;
	lod_context.altitude_raw_blend = 0.0f;
	lod_context.eccentricity_blend = 0.0f;
	lod_context.focus_valid = false;
	lod_context.focus_point = Vector3();
	lod_context.eccentricity_inner = settings->get_eccentricity_inner_radius();
	lod_context.eccentricity_middle = settings->get_eccentricity_middle_radius();
	lod_context.eccentricity_outer = settings->get_eccentricity_outer_radius();
	lod_context.continuous_eccentricity = settings->is_continuous_eccentricity();
	lod_context.ground_focus_boundary = settings->get_ground_focus_boundary();
	lod_context.ground_focus_thresholds.clear();
	const PackedFloat32Array thresholds = settings->get_ground_focus_thresholds();
	for (int i = 0; i < thresholds.size(); i++) {
		lod_context.ground_focus_thresholds.push_back(thresholds[i]);
	}
	lod_context.projected_size_threshold_pixels = settings->get_projected_size_threshold_pixels();

	if (needs_projection) {
		lod_context.camera_projection = p_camera->get_camera_projection();
		lod_context.world_to_view = camera_transform.affine_inverse();
		lod_context.view_projection = lod_context.camera_projection * Projection(lod_context.world_to_view);
		const Vector2 viewport_size = p_viewport->get_visible_rect().size;
		lod_context.viewport_size = Vector2(viewport_size.x > 0.0f ? viewport_size.x : 1280.0f,
				viewport_size.y > 0.0f ? viewport_size.y : 720.0f);
		lod_context.viewport_center = lod_context.viewport_size * 0.5f;
		lod_context.viewport_height = lod_context.viewport_size.y;
		lod_context.viewport_aspect = lod_context.viewport_size.x / lod_context.viewport_height;
		lod_context.projection_yy = lod_context.camera_projection[1][1];
	}

	// Canonical eight-ring ladder shared by mesh, shadows and animation.
	lod_context.canonical_fps_distances.clear();
	lod_context.canonical_fov_radii.clear();
	const PackedFloat32Array fps_distances = settings->get_fps_lod_distances();
	const PackedFloat32Array fov_radii = settings->get_fov_lod_radii();
	for (int i = 0; i < fps_distances.size(); i++) {
		lod_context.canonical_fps_distances.push_back(fps_distances[i]);
	}
	for (int i = 0; i < fov_radii.size(); i++) {
		lod_context.canonical_fov_radii.push_back(fov_radii[i]);
	}
	lod_context.canonical_lod_level_count = CLAMP(int(fps_distances.size()) + 1, 1, 9);

	// AdaptiveHybrid uses one forward-shifted origin for every LOD level in full 3D.
	// The origin sits a full LOD0 distance ahead along the camera's actual forward vector,
	// so with unchanged canonical radii the camera lies on the LOD0 boundary.
	if (mode == SdfLodSettings::LOD_SELECTION_ADAPTIVE_HYBRID) {
		const Vector3 camera_forward = -camera_transform.basis.get_column(2);
		const float lod0_distance = lod_context.canonical_fps_distances.size() > 0
				? lod_context.canonical_fps_distances[0] : 0.0f;
		const float forward_offset = lod0_distance;
		lod_context.lod_origin_forward_offset = forward_offset;
		lod_context.lod_origin = camera_transform.origin + camera_forward.normalized() * forward_offset;
		lod_context.use_forward_shifted_ladder = true;
		for (uint32_t i = 0; i < lod_context.canonical_fps_distances.size(); i++) {
			lod_context.canonical_forward_radii.push_back(lod_context.canonical_fps_distances[i]);
		}
	}

	// Shared system ladders. Shadow camera/ground ladders come from SAT config;
	// animation ladders come from settings; all resolve through the same mode.
	const SAT::ShadowLodConfig sat_config = SAT::get_config();
	lod_context.shadow_level_count = MAX(1, int(sat_config.lod_atlas_map.size()));
	lod_context.shadow_hysteresis = sat_config.hysteresis;
	lod_context.shadow_camera_boundaries.clear();
	lod_context.shadow_ground_boundaries.clear();
	for (int i = 0; i < sat_config.lod_distances.size(); i++) {
		lod_context.shadow_camera_boundaries.push_back(sat_config.lod_distances[i]);
		lod_context.shadow_ground_boundaries.push_back(sat_config.lod_distances[i]);
	}
	lod_context.shadow_eccentricity_boundaries.clear();
	const PackedFloat32Array shadow_ecc = settings->get_shadow_eccentricity_boundaries();
	if (shadow_ecc.size() == lod_context.shadow_level_count - 1) {
		for (int i = 0; i < shadow_ecc.size(); i++) {
			lod_context.shadow_eccentricity_boundaries.push_back(shadow_ecc[i]);
		}
	} else {
		for (int i = 1; i < lod_context.shadow_level_count; i++) {
			const float t = float(i) / float(lod_context.shadow_level_count);
			lod_context.shadow_eccentricity_boundaries.push_back(
					lod_context.eccentricity_inner + (lod_context.eccentricity_outer - lod_context.eccentricity_inner) * t);
		}
	}

	const PackedInt32Array animation_strides = settings->get_animation_sample_strides();
	lod_context.animation_level_count = MAX(1, animation_strides.size());
	lod_context.animation_hysteresis = lod_hysteresis;
	lod_context.animation_sample_strides.clear();
	for (int i = 0; i < animation_strides.size(); i++) {
		lod_context.animation_sample_strides.push_back(animation_strides[i]);
	}
	lod_context.animation_camera_boundaries.clear();
	const PackedFloat32Array anim_camera = settings->get_animation_camera_thresholds();
	for (int i = 0; i < anim_camera.size(); i++) {
		lod_context.animation_camera_boundaries.push_back(anim_camera[i]);
	}
	lod_context.animation_ground_boundaries.clear();
	const PackedFloat32Array anim_ground = settings->get_animation_ground_focus_thresholds();
	for (int i = 0; i < anim_ground.size(); i++) {
		lod_context.animation_ground_boundaries.push_back(anim_ground[i]);
	}
	lod_context.animation_eccentricity_boundaries.clear();
	const PackedFloat32Array anim_ecc = settings->get_animation_eccentricity_boundaries();
	if (anim_ecc.size() == lod_context.animation_level_count - 1) {
		for (int i = 0; i < anim_ecc.size(); i++) {
			lod_context.animation_eccentricity_boundaries.push_back(anim_ecc[i]);
		}
	} else {
		for (int i = 1; i < lod_context.animation_level_count; i++) {
			const float t = float(i) / float(lod_context.animation_level_count);
			lod_context.animation_eccentricity_boundaries.push_back(
					lod_context.eccentricity_inner + (lod_context.eccentricity_outer - lod_context.eccentricity_inner) * t);
		}
	}

	if (mode == SdfLodSettings::LOD_SELECTION_GROUND_FOCUS && needs_projection) {
		const Point2 center = lod_context.viewport_center;
		const Vector3 ray_origin = p_camera->project_ray_origin(center);
		const Vector3 ray_direction = p_camera->project_ray_normal(center);
		const bool resolved = _resolve_lod_ground_focus(ray_origin, ray_direction);
		if (resolved || lod_has_cached_focus) {
			lod_context.focus_valid = true;
			lod_context.focus_point = lod_cached_focus_point;
		}
	}

	lod_context.context_valid = true;
	return true;
}

void MultiMeshAnimator3D::_classify_lod_entities(const SdfLodCameraContext &p_context) {
	const uint32_t capacity = uint32_t(entity_alive.size());
	if (capacity == 0 || entity_transforms.size() != capacity || entity_lod_distances.size() != capacity ||
			entity_lod_heights.size() != capacity || entity_lod_tiers.size() != capacity ||
			entity_lod_shadow_levels.size() != capacity || entity_lod_animation_levels.size() != capacity ||
			lod_batch_actions.size() != capacity || lod_batch_shadow_levels.size() != capacity ||
			lod_batch_animation_levels.size() != capacity) {
		return;
	}
	LodClassificationJob job;
	job.context = &p_context;
	job.transforms = entity_transforms.ptr();
	job.thresholds = entity_lod_distances.ptr();
	job.entity_heights = entity_lod_heights.ptr();
	job.animation_ids = entity_animation_ids.ptr();
	job.rig_indices = entity_rig_indices.ptr();
	job.impostor_indices = entity_impostor_indices.ptr();
	job.alive = entity_alive.ptr();
	job.representations = entity_representations.ptr();
	job.capabilities = entity_capabilities.ptr();
	job.interactive = entity_interactive.ptr();
	job.physics = entity_physics.ptr();
	job.previous_shadow_levels = entity_lod_shadow_levels.ptr();
	job.previous_animation_levels = entity_lod_animation_levels.ptr();
	job.actions = lod_batch_actions.ptr();
	job.tiers = entity_lod_tiers.ptr();
	job.shadow_levels = lod_batch_shadow_levels.ptr();
	job.animation_levels = lod_batch_animation_levels.ptr();
	job.capacity = capacity;
	job.rig_count = uint32_t(rigs.size());
	job.hysteresis = lod_hysteresis;

	LodClassificationTaskStats task_stats[LOD_MAX_CHUNKS];
	for (int i = 0; i < LOD_MAX_CHUNKS; i++) {
		task_stats[i] = LodClassificationTaskStats();
	}
	job.task_stats = task_stats;
	const uint64_t start_usec = OS::get_singleton()->get_ticks_usec();
	WorkerThreadPool *pool = WorkerThreadPool::get_singleton();
	const int thread_count = pool != nullptr ? pool->get_thread_count() : 1;
	const bool use_parallel = capacity >= LOD_PARALLEL_ENTITY_THRESHOLD && thread_count > 1;
	int task_count = 1;
	int chunk_count = 1;
	if (use_parallel) {
		task_count = MIN(LOD_MAX_TASKS, thread_count);
		chunk_count = task_count + 1;
		job.chunk_count = uint32_t(chunk_count);
		const WorkerThreadPool::GroupID group = pool->add_native_group_task(
				&_classify_lod_group_task, &job, task_count, task_count, true, "SdfLodClassify");
		// The main thread contributes one chunk while workers take chunks 1..N.
		const uint32_t chunk_zero_end = capacity / uint32_t(chunk_count);
		_classify_lod_range(job, 0, chunk_zero_end, task_stats[0]);
		pool->wait_for_group_task_completion(group);
	} else {
		job.chunk_count = 1;
		_classify_lod_range(job, 0, capacity, task_stats[0]);
	}

	uint32_t evaluated = 0;
	uint32_t tier_counts[9] = {};
	uint32_t shadow_counts[9] = {};
	uint32_t animation_counts[9] = {};
	for (int i = 0; i < chunk_count; i++) {
		evaluated += task_stats[i].evaluated;
		for (int tier = 0; tier < 9; tier++) {
			tier_counts[tier] += task_stats[i].tiers[tier];
			shadow_counts[tier] += task_stats[i].shadow_counts[tier];
			animation_counts[tier] += task_stats[i].animation_counts[tier];
		}
	}
	lod_last_evaluated = evaluated;
	for (int tier = 0; tier < 9; tier++) {
		lod_last_tier_counts[tier] = tier_counts[tier];
		lod_last_shadow_counts[tier] = shadow_counts[tier];
		lod_last_animation_counts[tier] = animation_counts[tier];
	}
	lod_last_parallel = use_parallel;
	lod_last_tasks = task_count;
	lod_last_classify_usec = OS::get_singleton()->get_ticks_usec() - start_usec;
}

void MultiMeshAnimator3D::_apply_lod_batch() {
	const uint64_t start_usec = OS::get_singleton()->get_ticks_usec();
	uint64_t switches = 0;
	const uint32_t capacity = uint32_t(lod_batch_actions.size());
	for (uint32_t i = 0; i < capacity; i++) {
		const uint8_t action = lod_batch_actions[i];
		if (action == 0) {
			continue;
		}
		if (!entity_alive[i]) {
			continue;
		}
		const uint64_t raw = (uint64_t(entity_generations[i]) << 32u) | uint64_t(i);
		if (action == 1) {
			set_entity_representation(EntityID(raw), REPRESENTATION_SDF_IMPOSTOR);
			switches++;
		} else if (action == 2) {
			set_entity_representation(EntityID(raw), REPRESENTATION_BONEVAT_BATCH);
			switches++;
		}
	}
	lod_last_switches = switches;
	lod_total_switches += switches;
	lod_last_apply_usec = OS::get_singleton()->get_ticks_usec() - start_usec;
}

void MultiMeshAnimator3D::_set_entity_renderer_lod(uint32_t p_slot, uint8_t p_representation, uint32_t p_render_index) {
	if (p_render_index == UINT32_MAX) {
		return;
	}
	// Animation-rate floor: mesh/VAT and SDF impostors must never refresh slower than the
	// SAT/VAT reference animation. This build's reference is full-rate (stride 1), so every
	// LOD samples animation_lod 0; shared ring levels stay in entity_lod_animation_levels
	// for diagnostics/tinting.
	const int animation_lod = 0;
	const int debug_level = int(entity_lod_debug_levels[p_slot]);
	if (p_representation == uint8_t(REPRESENTATION_SDF_IMPOSTOR)) {
		const uint32_t archetype_index = entity_impostor_indices[p_slot];
		if (impostor_renderer != nullptr && archetype_index != UINT32_MAX) {
			impostor_renderer->set_entity_lod(archetype_index, p_render_index, animation_lod, debug_level);
		}
		return;
	}
	if (p_representation != uint8_t(REPRESENTATION_BONEVAT_BATCH) || renderer == nullptr) {
		return;
	}
	const uint32_t rig_index = entity_rig_indices[p_slot];
	if (rig_index < rigs.size()) {
		renderer->set_entity_lod(rigs[rig_index]->get_instance_id(), p_render_index, animation_lod, debug_level);
	}
}

void MultiMeshAnimator3D::_sync_entity_lod_renderer_state(uint32_t p_slot) {
	if (!entity_alive[p_slot]) {
		return;
	}
	_set_entity_renderer_lod(p_slot, entity_representations[p_slot], entity_render_indices[p_slot]);
	if (entity_transition_render_indices[p_slot] != UINT32_MAX) {
		_set_entity_renderer_lod(p_slot, entity_transition_representations[p_slot], entity_transition_render_indices[p_slot]);
	}
}

void MultiMeshAnimator3D::_apply_lod_system_levels() {
	const uint32_t capacity = uint32_t(lod_batch_shadow_levels.size());
	if (lod_batch_shadow_levels.size() != entity_lod_shadow_levels.size() ||
			lod_batch_animation_levels.size() != entity_lod_animation_levels.size() ||
			lod_batch_renderer_changed.size() != entity_lod_debug_levels.size()) {
		return;
	}
	for (uint32_t i = 0; i < capacity; i++) {
		lod_batch_renderer_changed[i] = 0;
		if (!entity_alive[i]) {
			continue;
		}
		const uint8_t new_shadow = lod_batch_shadow_levels[i];
		if (new_shadow != 255 && new_shadow != entity_lod_shadow_levels[i]) {
			entity_lod_shadow_levels[i] = new_shadow;
			_sync_entity_sat_shadow_tier(i);
		}
		const uint8_t new_animation = lod_batch_animation_levels[i];
		if (new_animation != 255 && new_animation != entity_lod_animation_levels[i]) {
			entity_lod_animation_levels[i] = new_animation;
			lod_batch_renderer_changed[i] = 1;
		}
		uint8_t debug_level = 0;
		if (lod_debug_track == 1) {
			if (entity_lod_tiers[i] != 255) {
				debug_level = entity_lod_tiers[i];
			} else {
				debug_level = entity_representations[i] == uint8_t(REPRESENTATION_SDF_IMPOSTOR) ? 2 : 0;
			}
		} else if (lod_debug_track == 2) {
			debug_level = entity_lod_animation_levels[i] == 255 ? 0 : entity_lod_animation_levels[i];
		}
		if (debug_level != entity_lod_debug_levels[i]) {
			entity_lod_debug_levels[i] = debug_level;
			lod_batch_renderer_changed[i] = 1;
		}
	}
	for (uint32_t i = 0; i < capacity; i++) {
		if (lod_batch_renderer_changed[i] != 0) {
			_sync_entity_lod_renderer_state(i);
		}
	}
}

void MultiMeshAnimator3D::_update_automatic_lod() {
	Viewport *viewport = get_viewport();
	Camera3D *camera = viewport != nullptr ? viewport->get_camera_3d() : nullptr;
	if (camera == nullptr) {
		return;
	}
	const uint64_t frame_start = OS::get_singleton()->get_ticks_usec();
	if (!_build_lod_camera_context(camera, viewport)) {
		return;
	}
	lod_last_context_usec = OS::get_singleton()->get_ticks_usec() - frame_start;
	if (lod_context.mode == SdfLodSettings::LOD_SELECTION_GROUND_FOCUS && !lod_context.focus_valid) {
		lod_last_evaluated = 0;
		lod_last_switches = 0;
		lod_last_classify_usec = 0;
		lod_last_apply_usec = 0;
		for (int tier = 0; tier < 9; tier++) {
			lod_last_tier_counts[tier] = 0;
			lod_last_shadow_counts[tier] = 0;
			lod_last_animation_counts[tier] = 0;
		}
		lod_total_frames++;
		return;
	}
	_classify_lod_entities(lod_context);
	_apply_lod_batch();
	_apply_lod_system_levels();
	lod_total_frames++;
}

void MultiMeshAnimator3D::_advance_population(double p_delta) {
	if (p_delta <= 0.0) {
		return;
	}
	batch_timeline_time += p_delta;
	if (entity_alive.is_empty()) {
		return;
	}
	for (uint32_t i = 0; i < entity_alive.size(); i++) {
		if (!entity_alive[i] || !entity_playing[i]) {
			continue;
		}
		if (_is_impostor_entity(i)) {
			const uint32_t archetype_index = entity_impostor_indices[i];
			if (impostor_renderer == nullptr || archetype_index == UINT32_MAX || impostor_renderer->is_static(archetype_index)) {
				continue;
			}
			const double duration = entity_durations[i];
			if (duration <= 0.0) {
				continue;
			}
			const double speed = double(entity_speeds[i]);
			const double advanced = entity_times[i] + p_delta * speed;
			if (impostor_renderer->is_looping(archetype_index)) {
				entity_times[i] = Math::fposmod(advanced, duration);
				continue;
			}
			const bool at_end = (speed > 0.0 && advanced >= duration) || (speed < 0.0 && advanced <= 0.0);
			entity_times[i] = CLAMP(advanced, 0.0, duration);
			if (at_end) {
				entity_playing[i] = 0;
				_finish_entity_lod_transition(i);
				_sync_entity_animation_to_renderer(i);
			}
			continue;
		}
		const uint32_t rig_index = entity_rig_indices[i];
		if (rig_index >= rigs.size()) {
			continue;
		}
		const int32_t animation_id = entity_animation_ids[i];
		if (animation_id < 0) {
			continue;
		}
		const double duration = entity_durations[i];
		if (duration <= 0.0) {
			continue;
		}
		const double speed = double(entity_speeds[i]);
		const double advanced = entity_times[i] + p_delta * speed;
		const MultiMeshAnimatorRig *rig = rigs[rig_index].ptr();
		if (rig != nullptr && rig->is_animation_looping(animation_id)) {
			entity_times[i] = Math::fposmod(advanced, duration);
			continue;
		}
		const bool at_end = (speed > 0.0 && advanced >= duration) || (speed < 0.0 && advanced <= 0.0);
		entity_times[i] = CLAMP(advanced, 0.0, duration);
		if (at_end) {
			entity_playing[i] = 0;
			_finish_entity_lod_transition(i);
			_sync_entity_animation_to_renderer(i);
		}
	}
}

MultiMeshAnimator3D::EntityID MultiMeshAnimator3D::add_entity(const Transform3D &p_transform, Ref<MultiMeshAnimatorRig> p_rig, int p_animation_id) {
	if (p_rig.is_null()) {
		ERR_PRINT("MultiMeshAnimator3D: add_entity requires a non-null MultiMeshAnimatorRig.");
		return 0;
	}
	if (!p_rig->compile()) {
		ERR_PRINT(vformat("MultiMeshAnimator3D: rig validation failed: %s", p_rig->get_validation_error()));
		return 0;
	}
	if (p_animation_id < -1) {
		ERR_PRINT(vformat("MultiMeshAnimator3D: invalid animation_id %d.", p_animation_id));
		return 0;
	}
	const int animation_count = p_rig->get_animation_count();
	if (p_animation_id >= animation_count) {
		ERR_PRINT(vformat("MultiMeshAnimator3D: animation_id %d is out of range for rig '%s' (%d clips).", p_animation_id, p_rig->get_profile_id(), animation_count));
		return 0;
	}
	if (p_animation_id < 0 && !p_rig->get_compiled_mesh_parts().is_empty()) {
		ERR_PRINT(vformat("MultiMeshAnimator3D: rig '%s' has renderable mesh parts and requires a valid animation_id.", p_rig->get_profile_id()));
		return 0;
	}
	String rig_error;
	const uint32_t rig_index = _acquire_rig(p_rig, rig_error);
	if (rig_index == UINT32_MAX) {
		ERR_PRINT(vformat("MultiMeshAnimator3D: could not acquire rig: %s", rig_error));
		return 0;
	}
	const ObjectID rig_id = p_rig->get_instance_id();
	if (renderer != nullptr && !renderer->acquire_rig(rig_id, p_rig, rig_error)) {
		ERR_PRINT(vformat("MultiMeshAnimator3D: could not create render batches for rig '%s': %s", p_rig->get_profile_id(), rig_error));
		_release_rig(rig_index);
		return 0;
	}
	const uint32_t slot = _allocate_entity_slot();
	entity_transforms[slot] = p_transform;
	entity_animation_ids[slot] = p_animation_id;
	entity_rig_indices[slot] = rig_index;
	if (p_animation_id >= 0) {
		entity_durations[slot] = p_rig->get_animation_duration(p_animation_id);
		entity_times[slot] = 0.0;
		entity_playing[slot] = 1;
	}
	entity_speeds[slot] = 1.0f;
	entity_shadow_modes[slot] = SHADOW_MODE_FULL_GEOMETRY;
	entity_representations[slot] = REPRESENTATION_BONEVAT_BATCH;
	entity_visible[slot] = 1;
	if (renderer != nullptr) {
		const float rate = _entity_phase_rate(slot);
		const float offset = _entity_phase_offset(slot, rate);
		const float clip_row = float(p_animation_id);
		const uint32_t local_index = renderer->add_entity(rig_id, p_transform, offset, clip_row, rate, true, rig_error);
		if (local_index == UINT32_MAX) {
			ERR_PRINT(vformat("MultiMeshAnimator3D: failed to add entity render entry: %s", rig_error));
			entity_alive[slot] = 0;
			_initialize_entity_slot(slot);
			free_slots.push_back(slot);
			_release_rig(rig_index);
			return 0;
		}
		entity_render_indices[slot] = local_index;
		_set_entity_renderer_lod(slot, uint8_t(REPRESENTATION_BONEVAT_BATCH), local_index);
	}
	entity_count++;
	const uint64_t raw = (uint64_t(entity_generations[slot]) << 32u) | uint64_t(slot);
	return EntityID(raw);
}

MultiMeshAnimator3D::EntityID MultiMeshAnimator3D::add_impostor_entity(const Transform3D &p_transform, const String &p_manifest_path, int p_clip_id) {
	if (impostor_renderer == nullptr) {
		ERR_PRINT("MultiMeshAnimator3D: impostor renderer unavailable.");
		return 0;
	}
	if (p_clip_id < 0) {
		ERR_PRINT(vformat("MultiMeshAnimator3D: invalid impostor clip id %d.", p_clip_id));
		return 0;
	}
	String impostor_error;
	uint32_t archetype_index = UINT32_MAX;
	if (!_acquire_impostor(p_manifest_path, archetype_index, impostor_error)) {
		ERR_PRINT(vformat("MultiMeshAnimator3D: could not acquire impostor archetype '%s': %s", p_manifest_path, impostor_error));
		return 0;
	}
	const uint32_t slot = _allocate_entity_slot();
	entity_transforms[slot] = p_transform;
	entity_rig_indices[slot] = UINT32_MAX;
	entity_impostor_indices[slot] = archetype_index;
	entity_lod_heights[slot] = MAX(impostor_renderer->get_archetype_world_size(archetype_index).y, 0.0f);
	entity_impostor_clips[slot] = p_clip_id;
	entity_palette_ids[slot] = 0;
	entity_durations[slot] = impostor_renderer->get_duration(archetype_index);
	entity_times[slot] = 0.0;
	entity_speeds[slot] = 1.0f;
	const bool animated = !impostor_renderer->is_static(archetype_index);
	entity_playing[slot] = animated ? 1 : 0;
	entity_animation_ids[slot] = animated ? p_clip_id : -1;
	entity_representations[slot] = uint8_t(REPRESENTATION_SDF_IMPOSTOR);
	entity_shadow_modes[slot] = SHADOW_MODE_NONE;
	entity_visible[slot] = 1;
	const uint32_t local_index = _add_impostor_render_entry(slot, impostor_error);
	if (local_index == UINT32_MAX) {
		ERR_PRINT(vformat("MultiMeshAnimator3D: failed to add impostor render entry: %s", impostor_error));
		entity_alive[slot] = 0;
		_initialize_entity_slot(slot);
		free_slots.push_back(slot);
		_release_impostor(archetype_index);
		return 0;
	}
	entity_render_indices[slot] = local_index;
	entity_count++;
	const uint64_t raw = (uint64_t(entity_generations[slot]) << 32u) | uint64_t(slot);
	return EntityID(raw);
}

void MultiMeshAnimator3D::set_entity_impostor_archetype(EntityID p_entity, const String &p_manifest_path, int p_clip_id) {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		ERR_PRINT("MultiMeshAnimator3D: set_entity_impostor_archetype received an invalid or stale EntityID.");
		return;
	}
	if (p_clip_id < 0) {
		ERR_PRINT(vformat("MultiMeshAnimator3D: invalid impostor clip id %d.", p_clip_id));
		return;
	}
	String impostor_error;
	uint32_t new_index = UINT32_MAX;
	if (!_acquire_impostor(p_manifest_path, new_index, impostor_error)) {
		ERR_PRINT(vformat("MultiMeshAnimator3D: could not acquire impostor archetype '%s': %s", p_manifest_path, impostor_error));
		return;
	}
	if (entity_transition_render_indices[slot] != UINT32_MAX) {
		_finish_entity_lod_transition(slot);
	}
	const uint32_t old_index = entity_impostor_indices[slot];
	const bool active_impostor = _is_impostor_entity(slot);
	if (active_impostor) {
		_remove_entity_from_renderer(slot);
	}
	entity_impostor_indices[slot] = new_index;
	entity_lod_heights[slot] = MAX(impostor_renderer->get_archetype_world_size(new_index).y, 0.0f);
	entity_impostor_clips[slot] = p_clip_id;
	if (active_impostor) {
		entity_durations[slot] = impostor_renderer->get_duration(new_index);
		entity_times[slot] = 0.0;
		const bool animated = !impostor_renderer->is_static(new_index);
		entity_playing[slot] = animated ? 1 : 0;
		entity_animation_ids[slot] = animated ? p_clip_id : -1;
		const uint32_t local_index = _add_impostor_render_entry(slot, impostor_error);
		if (local_index == UINT32_MAX) {
			ERR_PRINT(vformat("MultiMeshAnimator3D: failed to rebuild impostor render entry: %s", impostor_error));
		} else {
			entity_render_indices[slot] = local_index;
		}
	}
	if (old_index != UINT32_MAX) {
		_release_impostor(old_index);
	}
}

void MultiMeshAnimator3D::set_entity_palette(EntityID p_entity, int p_palette_id) {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		ERR_PRINT("MultiMeshAnimator3D: set_entity_palette received an invalid or stale EntityID.");
		return;
	}
	if (p_palette_id < 0) {
		ERR_PRINT("MultiMeshAnimator3D: palette id must be non-negative.");
		return;
	}
	const uint32_t archetype_index = entity_impostor_indices[slot];
	int palette_rows = 0;
	if (impostor_renderer != nullptr && archetype_index != UINT32_MAX) {
		palette_rows = impostor_renderer->get_palette_rows(archetype_index);
	}
	if (p_palette_id > 0 && palette_rows <= 0) {
		ERR_PRINT("MultiMeshAnimator3D: entity has no palette rows.");
		return;
	}
	if (palette_rows > 0 && p_palette_id >= palette_rows) {
		ERR_PRINT(vformat("MultiMeshAnimator3D: palette id %d is outside [0, %d).", p_palette_id, palette_rows));
		return;
	}
	entity_palette_ids[slot] = p_palette_id;
	if (impostor_renderer == nullptr || archetype_index == UINT32_MAX) {
		return;
	}
	if (_is_impostor_entity(slot) && entity_render_indices[slot] != UINT32_MAX) {
		impostor_renderer->set_entity_palette(archetype_index, entity_render_indices[slot], p_palette_id);
	}
	if (entity_transition_render_indices[slot] != UINT32_MAX &&
			entity_transition_representations[slot] == uint8_t(REPRESENTATION_SDF_IMPOSTOR)) {
		impostor_renderer->set_entity_palette(archetype_index, entity_transition_render_indices[slot], p_palette_id);
	}
}

int MultiMeshAnimator3D::get_entity_palette(EntityID p_entity) const {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		ERR_FAIL_V_MSG(-1, "MultiMeshAnimator3D: get_entity_palette received an invalid or stale EntityID.");
	}
	return entity_palette_ids[slot];
}

void MultiMeshAnimator3D::set_entity_shadow_coverage(EntityID p_entity, float p_coverage) {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		ERR_PRINT("MultiMeshAnimator3D: set_entity_shadow_coverage received an invalid or stale EntityID.");
		return;
	}
	if (!std::isfinite(p_coverage) || p_coverage < 0.0f || p_coverage > 1.0f) {
		ERR_PRINT("MultiMeshAnimator3D: shadow coverage must be finite and in [0, 1].");
		return;
	}
	entity_shadow_coverages[slot] = p_coverage;
	_sync_entity_shadow_to_renderer(slot);
}

float MultiMeshAnimator3D::get_entity_shadow_coverage(EntityID p_entity) const {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		ERR_FAIL_V_MSG(0.0f, "MultiMeshAnimator3D: get_entity_shadow_coverage received an invalid or stale EntityID.");
	}
	return entity_shadow_coverages[slot];
}

void MultiMeshAnimator3D::set_entity_shadow_tier(EntityID p_entity, int p_tier) {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		ERR_PRINT("MultiMeshAnimator3D: set_entity_shadow_tier received an invalid or stale EntityID.");
		return;
	}
	if (p_tier < 0 || p_tier > 7) {
		ERR_PRINT("MultiMeshAnimator3D: shadow tier must be in [0, 7].");
		return;
	}
	entity_shadow_tiers[slot] = p_tier;
	_sync_entity_shadow_to_renderer(slot);
}

int MultiMeshAnimator3D::get_entity_shadow_tier(EntityID p_entity) const {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		ERR_FAIL_V_MSG(0, "MultiMeshAnimator3D: get_entity_shadow_tier received an invalid or stale EntityID.");
	}
	return entity_shadow_tiers[slot];
}

void MultiMeshAnimator3D::set_entity_lod_distance(EntityID p_entity, float p_distance) {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		ERR_PRINT("MultiMeshAnimator3D: set_entity_lod_distance received an invalid or stale EntityID.");
		return;
	}
	if (!std::isfinite(p_distance) || p_distance < 0.0f) {
		ERR_PRINT("MultiMeshAnimator3D: lod distance must be finite and non-negative.");
		return;
	}
	if (p_distance > 0.0f) {
		if (entity_rig_indices[slot] >= rigs.size() || entity_impostor_indices[slot] == UINT32_MAX) {
			ERR_PRINT("MultiMeshAnimator3D: automatic LOD requires both a VAT rig and a bound SDF impostor archetype.");
			return;
		}
	}
	entity_lod_distances[slot] = p_distance;
}

float MultiMeshAnimator3D::get_entity_lod_distance(EntityID p_entity) const {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		ERR_FAIL_V_MSG(0.0f, "MultiMeshAnimator3D: get_entity_lod_distance received an invalid or stale EntityID.");
	}
	return entity_lod_distances[slot];
}

void MultiMeshAnimator3D::set_all_entity_lod_distances(float p_distance) {
	if (!std::isfinite(p_distance) || p_distance < 0.0f) {
		ERR_PRINT("MultiMeshAnimator3D: lod distance must be finite and non-negative.");
		return;
	}
	for (uint32_t i = 0; i < entity_alive.size(); i++) {
		if (!entity_alive[i]) {
			continue;
		}
		if (p_distance > 0.0f && (entity_rig_indices[i] >= rigs.size() || entity_impostor_indices[i] == UINT32_MAX)) {
			continue;
		}
		entity_lod_distances[i] = p_distance;
	}
}

void MultiMeshAnimator3D::set_lod_settings(const Ref<SdfLodSettings> &p_settings) {
	if (p_settings.is_valid()) {
		lod_settings = p_settings;
	} else {
		lod_settings = Ref<SdfLodSettings>(memnew(SdfLodSettings));
	}
	lod_has_cached_focus = false;
	lod_cached_focus_point = Vector3();
	for (int tier = 0; tier < 9; tier++) {
		lod_last_tier_counts[tier] = 0;
	}
}

void MultiMeshAnimator3D::set_lod_selection_mode(SdfLodSettings::LodSelectionMode p_mode) {
	if (!lod_settings.is_valid()) {
		lod_settings = Ref<SdfLodSettings>(memnew(SdfLodSettings));
	}
	const SdfLodSettings::LodSelectionMode old_mode = lod_settings->get_selection_mode();
	lod_settings->set_selection_mode(p_mode);
	if (old_mode != p_mode) {
		lod_has_cached_focus = false;
		lod_cached_focus_point = Vector3();
	}
}

SdfLodSettings::LodSelectionMode MultiMeshAnimator3D::get_lod_selection_mode() const {
	return lod_settings.is_valid() ? lod_settings->get_selection_mode() : SdfLodSettings::LOD_SELECTION_CAMERA_DISTANCE;
}

void MultiMeshAnimator3D::set_lod_terrain_height_callable(const Callable &p_callable) {
	lod_terrain_height_callable = p_callable;
}

void MultiMeshAnimator3D::set_lod_terrain_focus_callable(const Callable &p_callable) {
	lod_terrain_focus_callable = p_callable;
	lod_has_cached_focus = false;
	lod_cached_focus_point = Vector3();
}

int MultiMeshAnimator3D::get_entity_lod_tier(EntityID p_entity) const {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		return -1;
	}
	return entity_lod_tiers[slot] == 255 ? -1 : int(entity_lod_tiers[slot]);
}

int MultiMeshAnimator3D::get_entity_lod_shadow_level(EntityID p_entity) const {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		return -1;
	}
	return entity_lod_shadow_levels[slot] == 255 ? -1 : int(entity_lod_shadow_levels[slot]);
}

int MultiMeshAnimator3D::get_entity_lod_animation_level(EntityID p_entity) const {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		return -1;
	}
	return entity_lod_animation_levels[slot] == 255 ? -1 : int(entity_lod_animation_levels[slot]);
}

PackedInt32Array MultiMeshAnimator3D::get_lod_shadow_levels_aligned(const PackedInt64Array &p_entities) const {
	PackedInt32Array result;
	result.resize(p_entities.size());
	for (int i = 0; i < p_entities.size(); i++) {
		uint32_t slot;
		if (!_decode_entity(EntityID(p_entities[i]), slot) || entity_lod_shadow_levels[slot] == 255) {
			result.set(i, -1);
		} else {
			result.set(i, int(entity_lod_shadow_levels[slot]));
		}
	}
	return result;
}

void MultiMeshAnimator3D::set_lod_debug_track(int p_track) {
	if (p_track < 0 || p_track > 2) {
		ERR_PRINT("MultiMeshAnimator3D: lod_debug_track must be 0 (off), 1 (mesh) or 2 (animation).");
		return;
	}
	const bool was_enabled = lod_debug_track != 0;
	lod_debug_track = p_track;
	const bool enabled = lod_debug_track != 0;
	if (renderer != nullptr && (enabled || was_enabled)) {
		renderer->set_lod_debug_tint(enabled, LOD_DEBUG_PALETTE);
	}
	if (impostor_renderer != nullptr && (enabled || was_enabled)) {
		impostor_renderer->set_lod_debug_tint(enabled, LOD_DEBUG_PALETTE);
	}
	if (was_enabled != enabled || p_track != 0) {
		for (uint32_t i = 0; i < entity_alive.size(); i++) {
			if (entity_alive[i]) {
				entity_lod_debug_levels[i] = 255;
			}
		}
	}
}

Dictionary MultiMeshAnimator3D::get_lod_debug_info() const {
	Dictionary info;
	const SdfLodSettings::LodSelectionMode mode = get_lod_selection_mode();
	static const char *MODE_NAMES[] = {
		"CameraDistance", "ScreenEccentricity", "GroundFocus", "AdaptiveHybrid"
	};
	info["selection_mode"] = int(mode);
	info["selection_mode_name"] = MODE_NAMES[CLAMP(int(mode), 0, 3)];
	info["context_valid"] = lod_context.context_valid;
	info["camera_position"] = lod_context.camera_position;
	info["lod_origin"] = lod_context.lod_origin;
	info["lod_origin_forward_offset"] = lod_context.lod_origin_forward_offset;
	info["use_forward_shifted_ladder"] = lod_context.use_forward_shifted_ladder;
	info["camera_altitude"] = lod_context.camera_altitude;
	info["camera_down_degrees"] = lod_context.camera_down_degrees;
	info["altitude_component_blend"] = lod_context.altitude_component_blend;
	info["tilt_component_blend"] = lod_context.tilt_component_blend;
	info["altitude_blend"] = lod_context.altitude_raw_blend;
	info["mode_blend"] = lod_context.altitude_raw_blend;
	info["eccentricity_blend"] = lod_context.eccentricity_blend;
	info["shadow_level_count"] = lod_context.shadow_level_count;
	info["animation_level_count"] = lod_context.animation_level_count;
	info["lod_debug_track"] = lod_debug_track;
	info["focus_valid"] = lod_context.focus_valid;
	info["focus_point"] = lod_context.focus_point;
	info["viewport_size"] = lod_context.viewport_size;
	info["viewport_center"] = lod_context.viewport_center;
	info["eccentricity_inner"] = lod_context.eccentricity_inner;
	info["eccentricity_middle"] = lod_context.eccentricity_middle;
	info["eccentricity_outer"] = lod_context.eccentricity_outer;
	info["continuous_eccentricity"] = lod_context.continuous_eccentricity;
	info["orthographic"] = lod_context.orthographic;
	info["ground_focus_boundary"] = lod_context.ground_focus_boundary;
	PackedFloat32Array focus_thresholds;
	for (uint32_t i = 0; i < lod_context.ground_focus_thresholds.size(); i++) {
		focus_thresholds.push_back(lod_context.ground_focus_thresholds[i]);
	}
	info["ground_focus_thresholds"] = focus_thresholds;
	info["projected_size_threshold_pixels"] = lod_context.projected_size_threshold_pixels;
	info["evaluated_entities"] = lod_last_evaluated;
	Array tier_counts;
	Array shadow_counts;
	Array animation_counts;
	for (int level = 0; level < 9; level++) {
		tier_counts.push_back(lod_last_tier_counts[level]);
		shadow_counts.push_back(lod_last_shadow_counts[level]);
		animation_counts.push_back(lod_last_animation_counts[level]);
	}
	info["tier_counts"] = tier_counts;
	info["shadow_level_counts"] = shadow_counts;
	info["animation_level_counts"] = animation_counts;
	PackedFloat32Array fps_rings;
	PackedFloat32Array fov_rings;
	for (uint32_t i = 0; i < lod_context.canonical_fps_distances.size(); i++) {
		fps_rings.push_back(lod_context.canonical_fps_distances[i]);
	}
	for (uint32_t i = 0; i < lod_context.canonical_fov_radii.size(); i++) {
		fov_rings.push_back(lod_context.canonical_fov_radii[i]);
	}
	info["fps_lod_distances"] = fps_rings;
	info["fov_lod_radii"] = fov_rings;
	PackedFloat32Array forward_radii;
	for (uint32_t i = 0; i < lod_context.canonical_forward_radii.size(); i++) {
		forward_radii.push_back(lod_context.canonical_forward_radii[i]);
	}
	info["forward_lod_radii"] = forward_radii;
	info["canonical_lod_level_count"] = lod_context.canonical_lod_level_count;
	info["canonical_lod_distances"] = fps_rings;
	info["last_switch_count"] = int(lod_last_switches);
	info["total_switch_count"] = int(lod_total_switches);
	info["last_context_usec"] = int(lod_last_context_usec);
	info["last_classify_usec"] = int(lod_last_classify_usec);
	info["last_apply_usec"] = int(lod_last_apply_usec);
	info["last_parallel"] = lod_last_parallel;
	info["last_tasks"] = lod_last_tasks;
	info["total_frames"] = int(lod_total_frames);
	info["terrain_height_queries"] = int(lod_total_terrain_height_queries);
	info["terrain_focus_queries"] = int(lod_total_terrain_focus_queries);
	if (lod_settings.is_valid()) {
		info["hybrid_start_altitude"] = lod_settings->get_hybrid_start_altitude();
		info["hybrid_full_altitude"] = lod_settings->get_hybrid_full_altitude();
		info["hybrid_tilt_start_degrees"] = lod_settings->get_hybrid_tilt_start_degrees();
		info["hybrid_tilt_full_degrees"] = lod_settings->get_hybrid_tilt_full_degrees();
		info["use_automatic_altitude_blend"] = lod_settings->is_using_automatic_altitude_blend();
		info["hybrid_manual_blend"] = lod_settings->get_hybrid_manual_blend();
		info["camera_distance_weight"] = lod_settings->get_camera_distance_weight();
		info["screen_eccentricity_weight"] = lod_settings->get_screen_eccentricity_weight();
		info["use_projected_size"] = lod_settings->is_using_projected_size();
		info["debug_visualization_enabled"] = lod_settings->is_debug_visualization_enabled();
	}
	return info;
}

void MultiMeshAnimator3D::set_impostor_shade(float p_shade) {
	if (!std::isfinite(p_shade) || p_shade < 0.0f || p_shade > 2.0f) {
		ERR_PRINT("MultiMeshAnimator3D: impostor_shade must be in [0, 2].");
		return;
	}
	impostor_shade = p_shade;
	if (impostor_renderer != nullptr) {
		impostor_renderer->set_impostor_shade(impostor_shade);
	}
}

void MultiMeshAnimator3D::set_lod_hysteresis(float p_hysteresis) {
	if (!std::isfinite(p_hysteresis) || p_hysteresis < 0.0f || p_hysteresis > 0.5f) {
		ERR_PRINT("MultiMeshAnimator3D: lod hysteresis must be in [0, 0.5].");
		return;
	}
	lod_hysteresis = p_hysteresis;
}

void MultiMeshAnimator3D::set_lod_transition_duration(float p_duration) {
	if (!std::isfinite(p_duration) || p_duration < 0.0f || p_duration > 2.0f) {
		ERR_PRINT("MultiMeshAnimator3D: lod transition duration must be in [0, 2] seconds.");
		return;
	}
	lod_transition_duration = p_duration;
}

void MultiMeshAnimator3D::remove_entity(EntityID p_entity) {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		ERR_PRINT("MultiMeshAnimator3D: remove_entity received an invalid or stale EntityID.");
		return;
	}
	const uint32_t rig_index = entity_rig_indices[slot];
	const uint32_t impostor_index = entity_impostor_indices[slot];
	const uint32_t sat_atlas_index = entity_sat_shadow_atlases[slot];
	_remove_entity_from_renderer(slot);
	_remove_sat_shadow_entry(slot);
	entity_sat_shadow_atlases[slot] = UINT32_MAX;
	if (sat_atlas_index != UINT32_MAX && sat_shadow_renderer != nullptr) {
		sat_shadow_renderer->release_atlas(sat_atlas_index);
	}
	entity_alive[slot] = 0;
	entity_count--;
	free_slots.push_back(slot);
	if (rig_index != UINT32_MAX) {
		entity_rig_indices[slot] = UINT32_MAX;
		_release_rig(rig_index);
	}
	if (impostor_index != UINT32_MAX) {
		entity_impostor_indices[slot] = UINT32_MAX;
		_release_impostor(impostor_index);
	}
}

bool MultiMeshAnimator3D::has_entity(EntityID p_entity) const {
	uint32_t slot;
	return _decode_entity(p_entity, slot);
}

void MultiMeshAnimator3D::set_entity_transform(EntityID p_entity, const Transform3D &p_transform) {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		ERR_PRINT("MultiMeshAnimator3D: set_entity_transform received an invalid or stale EntityID.");
		return;
	}
	entity_transforms[slot] = p_transform;
	if (entity_render_indices[slot] != UINT32_MAX) {
		if (_is_impostor_entity(slot)) {
			const uint32_t archetype_index = entity_impostor_indices[slot];
			if (impostor_renderer != nullptr && archetype_index != UINT32_MAX) {
				impostor_renderer->set_entity_transform(archetype_index, entity_render_indices[slot], p_transform);
			}
		} else if (renderer != nullptr) {
			const uint32_t rig_index = entity_rig_indices[slot];
			if (rig_index < rigs.size()) {
				renderer->set_entity_transform(rigs[rig_index]->get_instance_id(), entity_render_indices[slot], p_transform);
			}
		}
	}
	_sync_entity_transition_transform(slot, p_transform);
	_sync_entity_sat_shadow_transform(slot);
}

int MultiMeshAnimator3D::set_entity_transforms(const PackedInt64Array &p_entities, const PackedFloat32Array &p_transforms) {
	const int count = int(p_entities.size());
	if (count <= 0) {
		return 0;
	}
	if (int(p_transforms.size()) != count * 12) {
		ERR_PRINT(vformat("MultiMeshAnimator3D: set_entity_transforms expects %d transform floats (12 per entity), got %d.", count * 12, int(p_transforms.size())));
		return 0;
	}
	if (bulk_local_indices.size() < rigs.size()) {
		bulk_local_indices.resize(rigs.size());
		bulk_transforms.resize(rigs.size());
	}
	if (bulk_impostor_local_indices.size() < impostor_manifest_paths.size()) {
		bulk_impostor_local_indices.resize(impostor_manifest_paths.size());
		bulk_impostor_transforms.resize(impostor_manifest_paths.size());
	}
	bulk_used_rigs.clear();
	bulk_used_impostors.clear();
	const int64_t *entities = p_entities.ptr();
	const float *rows = p_transforms.ptr();
	int applied = 0;
	for (int i = 0; i < count; i++) {
		uint32_t slot = 0;
		if (!_decode_entity(entities[i], slot)) {
			continue;
		}
		const Transform3D transform = _transform_from_row_floats(rows + i * 12);
		entity_transforms[slot] = transform;
		applied++;
		_sync_entity_sat_shadow_transform(slot);
		if (active_lod_transition_count > 0 && entity_transition_render_indices[slot] != UINT32_MAX) {
			_sync_entity_transition_transform(slot, transform);
		}
		if (entity_render_indices[slot] == UINT32_MAX) {
			continue;
		}
		if (_is_impostor_entity(slot)) {
			if (impostor_renderer == nullptr) {
				continue;
			}
			const uint32_t archetype_index = entity_impostor_indices[slot];
			if (archetype_index >= impostor_manifest_paths.size() || archetype_index >= bulk_impostor_local_indices.size()) {
				continue;
			}
			LocalVector<uint32_t> &local_indices = bulk_impostor_local_indices[archetype_index];
			LocalVector<Transform3D> &transforms = bulk_impostor_transforms[archetype_index];
			if (local_indices.is_empty()) {
				bulk_used_impostors.push_back(archetype_index);
			}
			local_indices.push_back(entity_render_indices[slot]);
			transforms.push_back(transform);
			continue;
		}
		if (renderer == nullptr) {
			continue;
		}
		const uint32_t rig_index = entity_rig_indices[slot];
		if (rig_index >= rigs.size() || rig_index >= bulk_local_indices.size()) {
			continue;
		}
		LocalVector<uint32_t> &local_indices = bulk_local_indices[rig_index];
		LocalVector<Transform3D> &transforms = bulk_transforms[rig_index];
		if (local_indices.is_empty()) {
			bulk_used_rigs.push_back(rig_index);
		}
		local_indices.push_back(entity_render_indices[slot]);
		transforms.push_back(transform);
	}
	if (renderer != nullptr) {
		for (uint32_t i = 0; i < bulk_used_rigs.size(); i++) {
			const uint32_t rig_index = bulk_used_rigs[i];
			LocalVector<uint32_t> &local_indices = bulk_local_indices[rig_index];
			LocalVector<Transform3D> &transforms = bulk_transforms[rig_index];
			if (rig_index < rigs.size() && !local_indices.is_empty()) {
				renderer->set_entity_transforms(rigs[rig_index]->get_instance_id(), local_indices.ptr(), transforms.ptr(), int(local_indices.size()));
			}
			local_indices.clear();
			transforms.clear();
		}
	}
	if (impostor_renderer != nullptr) {
		for (uint32_t i = 0; i < bulk_used_impostors.size(); i++) {
			const uint32_t archetype_index = bulk_used_impostors[i];
			LocalVector<uint32_t> &local_indices = bulk_impostor_local_indices[archetype_index];
			LocalVector<Transform3D> &transforms = bulk_impostor_transforms[archetype_index];
			if (!local_indices.is_empty()) {
				impostor_renderer->set_entity_transforms(archetype_index, local_indices.ptr(), transforms.ptr(), int(local_indices.size()));
			}
			local_indices.clear();
			transforms.clear();
		}
	}
	bulk_used_rigs.clear();
	bulk_used_impostors.clear();
	return applied;
}

Transform3D MultiMeshAnimator3D::get_entity_transform(EntityID p_entity) const {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		ERR_FAIL_V_MSG(Transform3D(), "MultiMeshAnimator3D: get_entity_transform received an invalid or stale EntityID.");
	}
	return entity_transforms[slot];
}

void MultiMeshAnimator3D::set_entity_velocity(EntityID p_entity, const Vector3 &p_velocity) {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		ERR_PRINT("MultiMeshAnimator3D: set_entity_velocity received an invalid or stale EntityID.");
		return;
	}
	entity_velocities[slot] = p_velocity;
}

Vector3 MultiMeshAnimator3D::get_entity_velocity(EntityID p_entity) const {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		ERR_FAIL_V_MSG(Vector3(), "MultiMeshAnimator3D: get_entity_velocity received an invalid or stale EntityID.");
	}
	return entity_velocities[slot];
}

void MultiMeshAnimator3D::play(EntityID p_entity, int p_animation_id) {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		ERR_PRINT("MultiMeshAnimator3D: play received an invalid or stale EntityID.");
		return;
	}
	if (_is_impostor_entity(slot)) {
		const uint32_t archetype_index = entity_impostor_indices[slot];
		if (impostor_renderer == nullptr || archetype_index == UINT32_MAX) {
			ERR_PRINT("MultiMeshAnimator3D: play has no valid impostor archetype for entity.");
			return;
		}
		if (impostor_renderer->is_static(archetype_index)) {
			ERR_PRINT("MultiMeshAnimator3D: cannot play a static impostor archetype.");
			return;
		}
		if (p_animation_id < 0 || p_animation_id > 0) {
			ERR_PRINT(vformat("MultiMeshAnimator3D: impostor archetype supports clip id 0 in this slice, got %d.", p_animation_id));
			return;
		}
		_finish_entity_lod_transition(slot);
		entity_impostor_clips[slot] = p_animation_id;
		if (entity_rig_indices[slot] >= rigs.size()) {
			entity_animation_ids[slot] = p_animation_id;
		}
		entity_durations[slot] = impostor_renderer->get_duration(archetype_index);
		entity_times[slot] = 0.0;
		entity_playing[slot] = 1;
		_sync_entity_animation_to_renderer(slot);
		return;
	}
	const uint32_t rig_index = entity_rig_indices[slot];
	if (rig_index >= rigs.size()) {
		ERR_PRINT("MultiMeshAnimator3D: play has no valid rig for entity.");
		return;
	}
	const Ref<MultiMeshAnimatorRig> &rig = rigs[rig_index];
	const int animation_count = rig->get_animation_count();
	if (p_animation_id < 0 || p_animation_id >= animation_count) {
		ERR_PRINT(vformat("MultiMeshAnimator3D: play animation_id %d is out of range (rig clips=%d).", p_animation_id, animation_count));
		return;
	}
	_finish_entity_lod_transition(slot);
	entity_animation_ids[slot] = p_animation_id;
	entity_durations[slot] = rig->get_animation_duration(p_animation_id);
	entity_times[slot] = 0.0;
	entity_playing[slot] = 1;
	_sync_entity_animation_to_renderer(slot);
}

void MultiMeshAnimator3D::stop(EntityID p_entity) {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		ERR_PRINT("MultiMeshAnimator3D: stop received an invalid or stale EntityID.");
		return;
	}
	_finish_entity_lod_transition(slot);
	entity_playing[slot] = 0;
	_sync_entity_animation_to_renderer(slot);
}

void MultiMeshAnimator3D::seek(EntityID p_entity, double p_time) {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		ERR_PRINT("MultiMeshAnimator3D: seek received an invalid or stale EntityID.");
		return;
	}
	_finish_entity_lod_transition(slot);
	entity_times[slot] = p_time;
	_sync_entity_animation_to_renderer(slot);
}

void MultiMeshAnimator3D::set_animation_speed(EntityID p_entity, float p_speed) {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		ERR_PRINT("MultiMeshAnimator3D: set_animation_speed received an invalid or stale EntityID.");
		return;
	}
	if (!std::isfinite(p_speed)) {
		ERR_PRINT("MultiMeshAnimator3D: set_animation_speed received a non-finite speed.");
		return;
	}
	_finish_entity_lod_transition(slot);
	entity_speeds[slot] = p_speed;
	_sync_entity_animation_to_renderer(slot);
}

void MultiMeshAnimator3D::set_animation_phase(EntityID p_entity, float p_phase) {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		ERR_PRINT("MultiMeshAnimator3D: set_animation_phase received an invalid or stale EntityID.");
		return;
	}
	double duration = 0.0;
	int32_t animation_id = entity_animation_ids[slot];
	if (_is_impostor_entity(slot)) {
		const uint32_t archetype_index = entity_impostor_indices[slot];
		if (impostor_renderer == nullptr || archetype_index == UINT32_MAX || impostor_renderer->is_static(archetype_index)) {
			ERR_PRINT("MultiMeshAnimator3D: set_animation_phase requires an animated impostor archetype.");
			return;
		}
		duration = impostor_renderer->get_duration(archetype_index);
		animation_id = entity_impostor_clips[slot];
	} else {
		const uint32_t rig_index = entity_rig_indices[slot];
		if (rig_index >= rigs.size()) {
			ERR_PRINT("MultiMeshAnimator3D: set_animation_phase has no valid rig for entity.");
			return;
		}
		duration = rigs[rig_index]->get_animation_duration(animation_id);
	}
	if (animation_id < 0 || duration <= 0.0) {
		ERR_PRINT("MultiMeshAnimator3D: set_animation_phase requires an active animation clip.");
		return;
	}
	_finish_entity_lod_transition(slot);
	const double phase = Math::fposmod(double(p_phase), 1.0);
	entity_times[slot] = phase * duration;
	_sync_entity_animation_to_renderer(slot);
}

double MultiMeshAnimator3D::get_entity_animation_time(EntityID p_entity) const {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		ERR_FAIL_V_MSG(0.0, "MultiMeshAnimator3D: get_entity_animation_time received an invalid or stale EntityID.");
	}
	return entity_times[slot];
}

float MultiMeshAnimator3D::get_entity_animation_phase(EntityID p_entity) const {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		ERR_FAIL_V_MSG(0.0f, "MultiMeshAnimator3D: get_entity_animation_phase received an invalid or stale EntityID.");
	}
	const double duration = entity_durations[slot];
	if (duration <= 0.0) {
		return 0.0f;
	}
	return float(Math::fposmod(entity_times[slot] / duration, 1.0));
}

int MultiMeshAnimator3D::get_entity_animation_id(EntityID p_entity) const {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		ERR_FAIL_V_MSG(-1, "MultiMeshAnimator3D: get_entity_animation_id received an invalid or stale EntityID.");
	}
	return entity_animation_ids[slot];
}

float MultiMeshAnimator3D::get_entity_animation_speed(EntityID p_entity) const {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		ERR_FAIL_V_MSG(0.0f, "MultiMeshAnimator3D: get_entity_animation_speed received an invalid or stale EntityID.");
	}
	return entity_speeds[slot];
}

bool MultiMeshAnimator3D::is_entity_playing(EntityID p_entity) const {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		ERR_FAIL_V_MSG(false, "MultiMeshAnimator3D: is_entity_playing received an invalid or stale EntityID.");
	}
	return entity_playing[slot] != 0;
}

void MultiMeshAnimator3D::set_shadow_casting_enabled(bool p_enabled) {
	if (renderer != nullptr) {
		renderer->set_shadow_casting_enabled(p_enabled);
	}
}

bool MultiMeshAnimator3D::is_shadow_casting_enabled() const {
	return renderer != nullptr ? renderer->is_shadow_casting_enabled() : true;
}

void MultiMeshAnimator3D::set_spatial_shard_cell_size(float p_cell_size) {
	if (renderer != nullptr) {
		renderer->set_spatial_shard_cell_size(p_cell_size);
	}
	if (impostor_renderer != nullptr) {
		impostor_renderer->set_spatial_shard_cell_size(p_cell_size);
	}
}

float MultiMeshAnimator3D::get_spatial_shard_cell_size() const {
	return renderer != nullptr ? renderer->get_spatial_shard_cell_size() : MultiMeshAnimatorRenderer::DEFAULT_SPATIAL_SHARD_CELL_SIZE;
}

void MultiMeshAnimator3D::set_entity_visible(EntityID p_entity, bool p_visible) {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		ERR_PRINT("MultiMeshAnimator3D: set_entity_visible received an invalid or stale EntityID.");
		return;
	}
	entity_visible[slot] = p_visible ? 1 : 0;
	if (entity_render_indices[slot] != UINT32_MAX) {
		if (_is_impostor_entity(slot)) {
			const uint32_t archetype_index = entity_impostor_indices[slot];
			if (impostor_renderer != nullptr && archetype_index != UINT32_MAX) {
				impostor_renderer->set_entity_visibility(archetype_index, entity_render_indices[slot], p_visible);
			}
		} else if (renderer != nullptr) {
			const uint32_t rig_index = entity_rig_indices[slot];
			if (rig_index < rigs.size()) {
				renderer->set_entity_visibility(rigs[rig_index]->get_instance_id(), entity_render_indices[slot], p_visible);
			}
		}
	}
	_sync_entity_transition_visibility(slot, p_visible);
	_sync_entity_sat_shadow_visibility(slot);
}

bool MultiMeshAnimator3D::is_entity_visible(EntityID p_entity) const {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		return false;
	}
	return entity_visible[slot] != 0;
}

void MultiMeshAnimator3D::set_entity_representation(EntityID p_entity, Representation p_representation) {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		ERR_PRINT("MultiMeshAnimator3D: set_entity_representation received an invalid or stale EntityID.");
		return;
	}
	if (p_representation == get_entity_representation(p_entity)) {
		return;
	}
	if (entity_transition_render_indices[slot] != UINT32_MAX && uint8_t(p_representation) == entity_transition_representations[slot]) {
		_reverse_entity_lod_transition(slot, uint8_t(p_representation));
		return;
	}
	if (p_representation == REPRESENTATION_BONEVAT_BATCH) {
		const uint32_t rig_index = entity_rig_indices[slot];
		if (rig_index >= rigs.size()) {
			ERR_PRINT("MultiMeshAnimator3D: entity has no rig for REPRESENTATION_BONEVAT_BATCH.");
			return;
		}
		const double old_duration = entity_durations[slot];
		const double normalized_phase = old_duration > 0.0 ? Math::fposmod(entity_times[slot] / old_duration, 1.0) : 0.0;
		uint32_t old_render_index = UINT32_MAX;
		uint8_t old_representation = uint8_t(REPRESENTATION_BONEVAT_BATCH);
		const bool smooth = _prepare_representation_switch(slot, old_render_index, old_representation);
		entity_representations[slot] = uint8_t(REPRESENTATION_BONEVAT_BATCH);
		const int32_t animation_id = entity_animation_ids[slot];
		entity_durations[slot] = animation_id >= 0 ? rigs[rig_index]->get_animation_duration(animation_id) : 0.0;
		entity_times[slot] = normalized_phase * entity_durations[slot];
		if (renderer != nullptr) {
			String error;
			const float rate = _entity_phase_rate(slot);
			const float offset = _entity_phase_offset(slot, rate);
			const uint32_t local_index = renderer->add_entity(rigs[rig_index]->get_instance_id(), entity_transforms[slot],
					offset, float(animation_id), rate, entity_visible[slot] != 0, error);
			if (local_index == UINT32_MAX) {
				ERR_PRINT(vformat("MultiMeshAnimator3D: failed to restore VAT render entry: %s", error));
				if (smooth) {
					_remove_render_entry(slot, old_representation, old_render_index);
				}
				entity_render_indices[slot] = UINT32_MAX;
				return;
			}
			entity_render_indices[slot] = local_index;
			_set_entity_renderer_lod(slot, uint8_t(REPRESENTATION_BONEVAT_BATCH), local_index);
		}
		_commit_representation_switch(slot, smooth, old_render_index, old_representation);
		return;
	}
	if (p_representation == REPRESENTATION_SDF_IMPOSTOR) {
		const uint32_t archetype_index = entity_impostor_indices[slot];
		if (impostor_renderer == nullptr || archetype_index == UINT32_MAX) {
			ERR_PRINT("MultiMeshAnimator3D: entity has no bound SDF impostor archetype.");
			return;
		}
		const double old_duration = entity_durations[slot];
		const double normalized_phase = old_duration > 0.0 ? Math::fposmod(entity_times[slot] / old_duration, 1.0) : 0.0;
		uint32_t old_render_index = UINT32_MAX;
		uint8_t old_representation = uint8_t(REPRESENTATION_BONEVAT_BATCH);
		const bool smooth = _prepare_representation_switch(slot, old_render_index, old_representation);
		entity_representations[slot] = uint8_t(REPRESENTATION_SDF_IMPOSTOR);
		entity_durations[slot] = impostor_renderer->get_duration(archetype_index);
		entity_times[slot] = normalized_phase * entity_durations[slot];
		if (impostor_renderer->is_static(archetype_index)) {
			entity_playing[slot] = 0;
		}
		if (entity_rig_indices[slot] >= rigs.size()) {
			entity_animation_ids[slot] = entity_impostor_clips[slot];
		}
		String error;
		const uint32_t local_index = _add_impostor_render_entry(slot, error);
		if (local_index == UINT32_MAX) {
			ERR_PRINT(vformat("MultiMeshAnimator3D: failed to add SDF impostor render entry: %s", error));
			if (smooth) {
				_remove_render_entry(slot, old_representation, old_render_index);
			}
			entity_render_indices[slot] = UINT32_MAX;
			return;
		}
		entity_render_indices[slot] = local_index;
		_commit_representation_switch(slot, smooth, old_render_index, old_representation);
		return;
	}
	ERR_PRINT("MultiMeshAnimator3D: promoted/static representations are not implemented in this slice; only VAT and SDF impostor are available.");
}

MultiMeshAnimator3D::Representation MultiMeshAnimator3D::get_entity_representation(EntityID p_entity) const {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		ERR_FAIL_V_MSG(REPRESENTATION_BONEVAT_BATCH, "MultiMeshAnimator3D: get_entity_representation received an invalid or stale EntityID.");
	}
	return Representation(entity_representations[slot]);
}

void MultiMeshAnimator3D::set_entity_shadow_mode(EntityID p_entity, ShadowMode p_mode) {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		ERR_PRINT("MultiMeshAnimator3D: set_entity_shadow_mode received an invalid or stale EntityID.");
		return;
	}
	if (p_mode < SHADOW_MODE_FULL_GEOMETRY || p_mode > SHADOW_MODE_NONE) {
		ERR_PRINT(vformat("MultiMeshAnimator3D: invalid shadow mode %d.", int(p_mode)));
		return;
	}
	entity_shadow_modes[slot] = uint8_t(p_mode);
	_sync_entity_sat_shadow_visibility(slot);
}

MultiMeshAnimator3D::ShadowMode MultiMeshAnimator3D::get_entity_shadow_mode(EntityID p_entity) const {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		ERR_FAIL_V_MSG(SHADOW_MODE_FULL_GEOMETRY, "MultiMeshAnimator3D: get_entity_shadow_mode received an invalid or stale EntityID.");
	}
	return ShadowMode(entity_shadow_modes[slot]);
}

void MultiMeshAnimator3D::promote_entity(EntityID p_entity, uint32_t p_reason_flags) {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		ERR_PRINT("MultiMeshAnimator3D: promote_entity received an invalid or stale EntityID.");
		return;
	}
	if (p_reason_flags == 0) {
		ERR_PRINT("MultiMeshAnimator3D: promote_entity requires at least one capability/reason flag.");
		return;
	}
	ERR_PRINT("MultiMeshAnimator3D: promotion/proxy materialization is not implemented in Stage 1.");
}

void MultiMeshAnimator3D::demote_entity(EntityID p_entity) {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		ERR_PRINT("MultiMeshAnimator3D: demote_entity received an invalid or stale EntityID.");
		return;
	}
	if (entity_representations[slot] == REPRESENTATION_BONEVAT_BATCH) {
		return;
	}
	if (entity_representations[slot] == REPRESENTATION_SDF_IMPOSTOR) {
		set_entity_representation(p_entity, REPRESENTATION_BONEVAT_BATCH);
		return;
	}
	ERR_PRINT("MultiMeshAnimator3D: demotion is not implemented for this representation in this slice.");
}

void MultiMeshAnimator3D::set_entity_interactive(EntityID p_entity, bool p_enabled) {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		ERR_PRINT("MultiMeshAnimator3D: set_entity_interactive received an invalid or stale EntityID.");
		return;
	}
	entity_interactive[slot] = p_enabled ? 1 : 0;
}

void MultiMeshAnimator3D::set_entity_physics_enabled(EntityID p_entity, bool p_enabled) {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		ERR_PRINT("MultiMeshAnimator3D: set_entity_physics_enabled received an invalid or stale EntityID.");
		return;
	}
	entity_physics[slot] = p_enabled ? 1 : 0;
}

bool MultiMeshAnimator3D::_evaluate_entity_pose(uint32_t p_slot, Vector<float> &r_local_pose,
		Vector<float> &r_global_pose, Vector<float> &r_skin_matrices) const {
	const uint32_t rig_index = entity_rig_indices[p_slot];
	if (rig_index >= rigs.size()) {
		return false;
	}
	const MultiMeshAnimatorRig *rig = rigs[rig_index].ptr();
	if (rig == nullptr || !rig->is_valid()) {
		return false;
	}
	const int bone_count = int(rig->bone_parents.size());
	r_local_pose.resize(bone_count * 10);
	r_global_pose.resize(bone_count * 12);
	r_skin_matrices.resize(bone_count * 12);
	if (bone_count == 0) {
		return true;
	}
	const Ref<BoneVAT::BoneVatAsset> &vat_asset = rig->vat_asset;
	const int32_t animation_id = entity_animation_ids[p_slot];
	const bool use_vat = vat_asset.is_valid() && animation_id >= 0 && animation_id < vat_asset->clips.size();
	int row0 = 0;
	int row1 = 0;
	float alpha = 0.0f;
	if (use_vat) {
		const BoneVAT::BoneVatAsset &asset = *vat_asset.ptr();
		const BoneVAT::Clip &clip = asset.clips[animation_id];
		const float sample_rate = float(clip.sample_rate > 0.0 ? clip.sample_rate : asset.sample_rate);
		_clip_sample_rows(clip, sample_rate, entity_times[p_slot], row0, row1, alpha);
	}
	LocalVector<float> local_affines;
	local_affines.resize(bone_count * 12);
	const float *rest = rig->rest_pose.ptr();
	const float *bind = rig->bind_pose.ptr();
	const int32_t *parents = rig->bone_parents.ptr();
	for (int b = 0; b < bone_count; b++) {
		const int rest_base = b * 10;
		Vector3 position(rest[rest_base + 0], rest[rest_base + 1], rest[rest_base + 2]);
		float rotation[4] = { rest[rest_base + 3], rest[rest_base + 4], rest[rest_base + 5], rest[rest_base + 6] };
		Vector3 scale(rest[rest_base + 7], rest[rest_base + 8], rest[rest_base + 9]);
		if (use_vat) {
			float delta_rot[4];
			Vector3 delta_pos;
			float delta_scale = 1.0f;
			_sample_vat_delta(*vat_asset.ptr(), row0, row1, alpha, b, delta_rot, delta_pos, delta_scale);
			float animated_rot[4];
			_quat_mul(rotation, delta_rot, animated_rot);
			_normalize_quat(animated_rot);
			for (int i = 0; i < 4; i++) {
				rotation[i] = animated_rot[i];
			}
			position += delta_pos;
			scale *= delta_scale;
		}
		float *local_pose = r_local_pose.ptrw() + b * 10;
		local_pose[0] = position.x;
		local_pose[1] = position.y;
		local_pose[2] = position.z;
		local_pose[3] = rotation[0];
		local_pose[4] = rotation[1];
		local_pose[5] = rotation[2];
		local_pose[6] = rotation[3];
		local_pose[7] = scale.x;
		local_pose[8] = scale.y;
		local_pose[9] = scale.z;
		_build_local_affine(position, rotation, scale, local_affines.ptr() + b * 12);
	}
	const float *local_data = local_affines.ptr();
	for (int b = 0; b < bone_count; b++) {
		int chain[MAX_ANIM_BONES];
		int chain_len = 0;
		int current = b;
		while (current >= 0 && current < bone_count && chain_len < MAX_ANIM_BONES) {
			chain[chain_len++] = current;
			current = parents[current];
		}
		float global_rows[12] = {};
		if (chain_len > 0) {
			const float *root_local = local_data + chain[chain_len - 1] * 12;
			for (int i = 0; i < 12; i++) {
				global_rows[i] = root_local[i];
			}
			for (int c = chain_len - 1; c > 0; c--) {
				const float *child_local = local_data + chain[c - 1] * 12;
				float next_rows[12];
				_compose_affine(global_rows, child_local, next_rows);
				for (int i = 0; i < 12; i++) {
					global_rows[i] = next_rows[i];
				}
			}
		}
		float skin_rows[12];
		_compose_affine(global_rows, bind + b * 12, skin_rows);
		for (int i = 0; i < 12; i++) {
			r_global_pose.ptrw()[b * 12 + i] = global_rows[i];
			r_skin_matrices.ptrw()[b * 12 + i] = skin_rows[i];
		}
	}
	return true;
}

Transform3D MultiMeshAnimator3D::query_entity_bone_transform(EntityID p_entity, int p_bone, bool p_global_space) const {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		ERR_FAIL_V_MSG(Transform3D(), "MultiMeshAnimator3D: query_entity_bone_transform received an invalid or stale EntityID.");
	}
	const uint32_t rig_index = entity_rig_indices[slot];
	if (rig_index >= rigs.size()) {
		ERR_FAIL_V_MSG(Transform3D(), "MultiMeshAnimator3D: entity has no rig.");
	}
	const int bone_count = rigs[rig_index]->get_bone_count();
	if (p_bone < 0 || p_bone >= bone_count) {
		ERR_FAIL_V_MSG(Transform3D(), vformat("MultiMeshAnimator3D: bone index %d is out of range (bone_count=%d).", p_bone, bone_count));
	}
	Vector<float> local_pose;
	Vector<float> global_pose;
	Vector<float> skin_matrices;
	if (!_evaluate_entity_pose(slot, local_pose, global_pose, skin_matrices)) {
		ERR_FAIL_V_MSG(Transform3D(), "MultiMeshAnimator3D: rig is not valid for pose evaluation.");
	}
	if (p_global_space) {
		return _transform_from_affine(global_pose.ptr() + p_bone * 12);
	}
	float rows[12];
	_write_local_affine_from_pose(local_pose.ptr() + p_bone * 10, rows);
	return _transform_from_affine(rows);
}

Transform3D MultiMeshAnimator3D::query_entity_attachment_transform(EntityID p_entity, int p_attachment_index, bool p_world_space) const {
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		ERR_FAIL_V_MSG(Transform3D(), "MultiMeshAnimator3D: query_entity_attachment_transform received an invalid or stale EntityID.");
	}
	const uint32_t rig_index = entity_rig_indices[slot];
	if (rig_index >= rigs.size()) {
		ERR_FAIL_V_MSG(Transform3D(), "MultiMeshAnimator3D: entity has no rig.");
	}
	const MultiMeshAnimatorRig *rig = rigs[rig_index].ptr();
	if (rig == nullptr) {
		ERR_FAIL_V_MSG(Transform3D(), "MultiMeshAnimator3D: entity rig is unavailable.");
	}
	const LocalVector<MultiMeshAnimatorRig::AttachmentPart> &attachments = rig->get_compiled_attachment_parts();
	if (p_attachment_index < 0 || p_attachment_index >= int(attachments.size())) {
		ERR_FAIL_V_MSG(Transform3D(), vformat("MultiMeshAnimator3D: attachment index %d is out of range (attachment_count=%d).",
				p_attachment_index, int(attachments.size())));
	}
	const MultiMeshAnimatorRig::AttachmentPart &attachment = attachments[p_attachment_index];
	Vector<float> local_pose;
	Vector<float> global_pose;
	Vector<float> skin_matrices;
	if (!_evaluate_entity_pose(slot, local_pose, global_pose, skin_matrices)) {
		ERR_FAIL_V_MSG(Transform3D(), "MultiMeshAnimator3D: rig is not valid for attachment pose evaluation.");
	}
	const Transform3D bone_global = _transform_from_affine(global_pose.ptr() + attachment.bone_index * 12);
	const Transform3D attachment_entity_local = bone_global * attachment.local_transform;
	if (!p_world_space) {
		return attachment_entity_local;
	}
	return entity_transforms[slot] * attachment_entity_local;
}

Dictionary MultiMeshAnimator3D::query_entity_pose(EntityID p_entity) const {
	Dictionary result;
	uint32_t slot;
	if (!_decode_entity(p_entity, slot)) {
		result["valid"] = false;
		return result;
	}
	Vector<float> local_pose;
	Vector<float> global_pose;
	Vector<float> skin_matrices;
	if (!_evaluate_entity_pose(slot, local_pose, global_pose, skin_matrices)) {
		result["valid"] = false;
		return result;
	}
	result["valid"] = true;
	result["bone_count"] = int(rigs[entity_rig_indices[slot]]->get_bone_count());
	result["local_pose"] = local_pose;
	result["global_pose"] = global_pose;
	result["skin_matrices"] = skin_matrices;
	return result;
}

Dictionary MultiMeshAnimator3D::get_population_statistics() const {
	Dictionary stats;
	stats["entity_count"] = entity_count;
	stats["slot_capacity"] = int(entity_alive.size());
	stats["rig_count"] = int(rigs.size());
	Dictionary representation_counts;
	Dictionary shadow_mode_counts;
	int visible_count = 0;
	int playing_count = 0;
	int promoted_count = 0;
	int interactive_count = 0;
	int physics_count = 0;
	int active_transition_count = 0;
	for (uint32_t i = 0; i < entity_alive.size(); i++) {
		if (!entity_alive[i]) {
			continue;
		}
		const String repr_key = itos(int(entity_representations[i]));
		representation_counts[repr_key] = int(representation_counts.get(repr_key, 0)) + 1;
		const String shadow_key = itos(int(entity_shadow_modes[i]));
		shadow_mode_counts[shadow_key] = int(shadow_mode_counts.get(shadow_key, 0)) + 1;
		if (entity_visible[i]) {
			visible_count++;
		}
		if (entity_playing[i]) {
			playing_count++;
		}
		if (entity_representations[i] != REPRESENTATION_BONEVAT_BATCH) {
			promoted_count++;
		}
		if (entity_interactive[i]) {
			interactive_count++;
		}
		if (entity_physics[i]) {
			physics_count++;
		}
		if (entity_transition_render_indices[i] != UINT32_MAX) {
			active_transition_count++;
		}
	}
	stats["visible_count"] = visible_count;
	stats["playing_count"] = playing_count;
	stats["promoted_count"] = promoted_count;
	stats["interactive_count"] = interactive_count;
	stats["physics_count"] = physics_count;
	stats["representation_counts"] = representation_counts;
	stats["shadow_mode_counts"] = shadow_mode_counts;
	Dictionary lod_stats;
	lod_stats["active_transition_count"] = active_transition_count;
	lod_stats["transition_duration"] = lod_transition_duration;
	lod_stats["hysteresis"] = lod_hysteresis;
	lod_stats["selection_mode"] = int(get_lod_selection_mode());
	lod_stats["selection_mode_name"] = get_lod_debug_info().get("selection_mode_name", "");
	lod_stats["camera_altitude"] = lod_context.camera_altitude;
	lod_stats["altitude_blend"] = lod_context.altitude_raw_blend;
	lod_stats["eccentricity_blend"] = lod_context.eccentricity_blend;
	lod_stats["focus_valid"] = lod_context.focus_valid;
	lod_stats["focus_point"] = lod_context.focus_point;
	lod_stats["evaluated_count"] = lod_last_evaluated;
	Array tier_counts;
	for (int level = 0; level < 9; level++) {
		tier_counts.push_back(lod_last_tier_counts[level]);
	}
	lod_stats["tier_counts"] = tier_counts;
	lod_stats["last_switch_count"] = int(lod_last_switches);
	lod_stats["total_switch_count"] = int(lod_total_switches);
	lod_stats["last_context_usec"] = int(lod_last_context_usec);
	lod_stats["last_classify_usec"] = int(lod_last_classify_usec);
	lod_stats["last_apply_usec"] = int(lod_last_apply_usec);
	lod_stats["parallel"] = lod_last_parallel;
	lod_stats["worker_tasks"] = lod_last_tasks;
	lod_stats["terrain_height_queries"] = int(lod_total_terrain_height_queries);
	lod_stats["terrain_focus_queries"] = int(lod_total_terrain_focus_queries);
	stats["lod"] = lod_stats;
	if (renderer != nullptr) {
		stats["render"] = renderer->get_statistics();
	}
	if (impostor_renderer != nullptr) {
		stats["impostor"] = impostor_renderer->get_statistics();
	}
	if (sat_shadow_renderer != nullptr) {
		stats["sat_shadow"] = sat_shadow_renderer->get_statistics();
	}
	return stats;
}

void MultiMeshAnimator3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("add_entity", "transform", "rig", "animation_id"), &MultiMeshAnimator3D::add_entity);
	ClassDB::bind_method(D_METHOD("add_impostor_entity", "transform", "manifest_path", "clip_id"), &MultiMeshAnimator3D::add_impostor_entity, DEFVAL(0));
	ClassDB::bind_method(D_METHOD("set_entity_impostor_archetype", "entity", "manifest_path", "clip_id"), &MultiMeshAnimator3D::set_entity_impostor_archetype, DEFVAL(0));
	ClassDB::bind_method(D_METHOD("set_entity_palette", "entity", "palette_id"), &MultiMeshAnimator3D::set_entity_palette);
	ClassDB::bind_method(D_METHOD("get_entity_palette", "entity"), &MultiMeshAnimator3D::get_entity_palette);
	ClassDB::bind_method(D_METHOD("set_entity_shadow_coverage", "entity", "coverage"), &MultiMeshAnimator3D::set_entity_shadow_coverage);
	ClassDB::bind_method(D_METHOD("get_entity_shadow_coverage", "entity"), &MultiMeshAnimator3D::get_entity_shadow_coverage);
	ClassDB::bind_method(D_METHOD("set_entity_shadow_tier", "entity", "tier"), &MultiMeshAnimator3D::set_entity_shadow_tier);
	ClassDB::bind_method(D_METHOD("get_entity_shadow_tier", "entity"), &MultiMeshAnimator3D::get_entity_shadow_tier);
	ClassDB::bind_method(D_METHOD("set_entity_lod_distance", "entity", "distance"), &MultiMeshAnimator3D::set_entity_lod_distance);
	ClassDB::bind_method(D_METHOD("get_entity_lod_distance", "entity"), &MultiMeshAnimator3D::get_entity_lod_distance);
	ClassDB::bind_method(D_METHOD("set_all_entity_lod_distances", "distance"), &MultiMeshAnimator3D::set_all_entity_lod_distances);
	ClassDB::bind_method(D_METHOD("set_lod_settings", "settings"), &MultiMeshAnimator3D::set_lod_settings);
	ClassDB::bind_method(D_METHOD("get_lod_settings"), &MultiMeshAnimator3D::get_lod_settings);
	ClassDB::bind_method(D_METHOD("set_lod_selection_mode", "mode"), &MultiMeshAnimator3D::set_lod_selection_mode);
	ClassDB::bind_method(D_METHOD("get_lod_selection_mode"), &MultiMeshAnimator3D::get_lod_selection_mode);
	ClassDB::bind_method(D_METHOD("set_lod_terrain_height_callable", "callable"), &MultiMeshAnimator3D::set_lod_terrain_height_callable);
	ClassDB::bind_method(D_METHOD("get_lod_terrain_height_callable"), &MultiMeshAnimator3D::get_lod_terrain_height_callable);
	ClassDB::bind_method(D_METHOD("set_lod_terrain_focus_callable", "callable"), &MultiMeshAnimator3D::set_lod_terrain_focus_callable);
	ClassDB::bind_method(D_METHOD("get_lod_terrain_focus_callable"), &MultiMeshAnimator3D::get_lod_terrain_focus_callable);
	ClassDB::bind_method(D_METHOD("set_shadow_light", "light"), &MultiMeshAnimator3D::set_shadow_light);
	ClassDB::bind_method(D_METHOD("get_shadow_light"), &MultiMeshAnimator3D::get_shadow_light);
	ClassDB::bind_method(D_METHOD("set_terrain_receiver", "receiver"), &MultiMeshAnimator3D::set_terrain_receiver);
	ClassDB::bind_method(D_METHOD("get_terrain_receiver"), &MultiMeshAnimator3D::get_terrain_receiver);
	ClassDB::bind_method(D_METHOD("refresh_shadow_terrain"), &MultiMeshAnimator3D::refresh_shadow_terrain);
	ClassDB::bind_method(D_METHOD("set_impostor_lighting_enabled", "enabled"), &MultiMeshAnimator3D::set_impostor_lighting_enabled);
	ClassDB::bind_method(D_METHOD("is_impostor_lighting_enabled"), &MultiMeshAnimator3D::is_impostor_lighting_enabled);
	ClassDB::bind_method(D_METHOD("set_impostor_light_ambient", "ambient"), &MultiMeshAnimator3D::set_impostor_light_ambient);
	ClassDB::bind_method(D_METHOD("get_impostor_light_ambient"), &MultiMeshAnimator3D::get_impostor_light_ambient);
	ClassDB::bind_method(D_METHOD("set_impostor_light_wrap", "wrap"), &MultiMeshAnimator3D::set_impostor_light_wrap);
	ClassDB::bind_method(D_METHOD("get_impostor_light_wrap"), &MultiMeshAnimator3D::get_impostor_light_wrap);
	ClassDB::bind_method(D_METHOD("set_impostor_light_vertical_strength", "strength"), &MultiMeshAnimator3D::set_impostor_light_vertical_strength);
	ClassDB::bind_method(D_METHOD("get_impostor_light_vertical_strength"), &MultiMeshAnimator3D::get_impostor_light_vertical_strength);
	ClassDB::bind_method(D_METHOD("set_impostor_light_orientation_strength", "strength"), &MultiMeshAnimator3D::set_impostor_light_orientation_strength);
	ClassDB::bind_method(D_METHOD("get_impostor_light_orientation_strength"), &MultiMeshAnimator3D::get_impostor_light_orientation_strength);
	ClassDB::bind_method(D_METHOD("set_sat_penumbra_mode", "mode"), &MultiMeshAnimator3D::set_sat_penumbra_mode);
	ClassDB::bind_method(D_METHOD("get_sat_penumbra_mode"), &MultiMeshAnimator3D::get_sat_penumbra_mode);
	ClassDB::bind_method(D_METHOD("set_sat_penumbra_height_gradient_enabled", "enabled"), &MultiMeshAnimator3D::set_sat_penumbra_height_gradient_enabled);
	ClassDB::bind_method(D_METHOD("is_sat_penumbra_height_gradient_enabled"), &MultiMeshAnimator3D::is_sat_penumbra_height_gradient_enabled);
	ClassDB::bind_method(D_METHOD("set_sat_sun_angular_diameter", "radians"), &MultiMeshAnimator3D::set_sat_sun_angular_diameter);
	ClassDB::bind_method(D_METHOD("get_sat_sun_angular_diameter"), &MultiMeshAnimator3D::get_sat_sun_angular_diameter);
	ClassDB::bind_method(D_METHOD("set_sat_min_elevation_squared", "value"), &MultiMeshAnimator3D::set_sat_min_elevation_squared);
	ClassDB::bind_method(D_METHOD("get_sat_min_elevation_squared"), &MultiMeshAnimator3D::get_sat_min_elevation_squared);
	ClassDB::bind_method(D_METHOD("set_sat_max_penumbra_world_width", "width"), &MultiMeshAnimator3D::set_sat_max_penumbra_world_width);
	ClassDB::bind_method(D_METHOD("get_sat_max_penumbra_world_width"), &MultiMeshAnimator3D::get_sat_max_penumbra_world_width);
	ClassDB::bind_method(D_METHOD("set_sat_penumbra_caster_height", "height"), &MultiMeshAnimator3D::set_sat_penumbra_caster_height);
	ClassDB::bind_method(D_METHOD("get_sat_penumbra_caster_height"), &MultiMeshAnimator3D::get_sat_penumbra_caster_height);
	ClassDB::bind_method(D_METHOD("set_sat_low_sun_opacity_scale", "scale"), &MultiMeshAnimator3D::set_sat_low_sun_opacity_scale);
	ClassDB::bind_method(D_METHOD("get_sat_low_sun_opacity_scale"), &MultiMeshAnimator3D::get_sat_low_sun_opacity_scale);
	ClassDB::bind_method(D_METHOD("set_sat_high_sun_opacity_scale", "scale"), &MultiMeshAnimator3D::set_sat_high_sun_opacity_scale);
	ClassDB::bind_method(D_METHOD("get_sat_high_sun_opacity_scale"), &MultiMeshAnimator3D::get_sat_high_sun_opacity_scale);
	ClassDB::bind_method(D_METHOD("get_shadow_penumbra_world_width"), &MultiMeshAnimator3D::get_shadow_penumbra_world_width);
	ClassDB::bind_method(D_METHOD("get_shadow_solar_softness_scale"), &MultiMeshAnimator3D::get_shadow_solar_softness_scale);
	ClassDB::bind_method(D_METHOD("get_shadow_opacity_scale"), &MultiMeshAnimator3D::get_shadow_opacity_scale);
	ClassDB::bind_method(D_METHOD("set_sat_low_sun_elevation_degrees", "degrees"), &MultiMeshAnimator3D::set_sat_low_sun_elevation_degrees);
	ClassDB::bind_method(D_METHOD("get_sat_low_sun_elevation_degrees"), &MultiMeshAnimator3D::get_sat_low_sun_elevation_degrees);
	ClassDB::bind_method(D_METHOD("set_sat_high_sun_elevation_degrees", "degrees"), &MultiMeshAnimator3D::set_sat_high_sun_elevation_degrees);
	ClassDB::bind_method(D_METHOD("get_sat_high_sun_elevation_degrees"), &MultiMeshAnimator3D::get_sat_high_sun_elevation_degrees);
	ClassDB::bind_method(D_METHOD("set_sat_low_sun_softness", "softness"), &MultiMeshAnimator3D::set_sat_low_sun_softness);
	ClassDB::bind_method(D_METHOD("get_sat_low_sun_softness"), &MultiMeshAnimator3D::get_sat_low_sun_softness);
	ClassDB::bind_method(D_METHOD("set_sat_high_sun_softness", "softness"), &MultiMeshAnimator3D::set_sat_high_sun_softness);
	ClassDB::bind_method(D_METHOD("get_sat_high_sun_softness"), &MultiMeshAnimator3D::get_sat_high_sun_softness);
	ClassDB::bind_method(D_METHOD("get_shadow_softness_for_elevation", "elevation_degrees"), &MultiMeshAnimator3D::get_shadow_softness_for_elevation);
	ClassDB::bind_method(D_METHOD("get_shadow_softness_texels"), &MultiMeshAnimator3D::get_shadow_softness_texels);
	ClassDB::bind_method(D_METHOD("set_terrain_target_cell_size", "cell_size"), &MultiMeshAnimator3D::set_terrain_target_cell_size);
	ClassDB::bind_method(D_METHOD("get_terrain_target_cell_size"), &MultiMeshAnimator3D::get_terrain_target_cell_size);
	ClassDB::bind_method(D_METHOD("set_terrain_heightfield_resolution", "resolution"), &MultiMeshAnimator3D::set_terrain_heightfield_resolution);
	ClassDB::bind_method(D_METHOD("get_terrain_heightfield_resolution"), &MultiMeshAnimator3D::get_terrain_heightfield_resolution);
	ClassDB::bind_method(D_METHOD("is_shadow_light_valid"), &MultiMeshAnimator3D::is_shadow_light_valid);
	ClassDB::bind_method(D_METHOD("get_shadow_light_direction"), &MultiMeshAnimator3D::get_shadow_light_direction);
	ClassDB::bind_method(D_METHOD("get_shadow_light_info"), &MultiMeshAnimator3D::get_shadow_light_info);
	ClassDB::bind_method(D_METHOD("is_shadow_terrain_valid"), &MultiMeshAnimator3D::is_shadow_terrain_valid);
	ClassDB::bind_method(D_METHOD("sample_shadow_terrain_height", "x", "z"), &MultiMeshAnimator3D::sample_shadow_terrain_height);
	ClassDB::bind_method(D_METHOD("is_shadow_terrain_height_valid", "x", "z"), &MultiMeshAnimator3D::is_shadow_terrain_height_valid);
	ClassDB::bind_method(D_METHOD("raycast_shadow_terrain", "ray_origin", "ray_direction"), &MultiMeshAnimator3D::raycast_shadow_terrain);
	ClassDB::bind_method(D_METHOD("get_shadow_terrain_height_texture"), &MultiMeshAnimator3D::get_shadow_terrain_height_texture);
	ClassDB::bind_method(D_METHOD("get_shadow_terrain_info"), &MultiMeshAnimator3D::get_shadow_terrain_info);
	ClassDB::bind_method(D_METHOD("set_entity_sat_shadow", "entity", "atlas_json_path"), &MultiMeshAnimator3D::set_entity_sat_shadow);
	ClassDB::bind_method(D_METHOD("clear_entity_sat_shadow", "entity"), &MultiMeshAnimator3D::clear_entity_sat_shadow);
	ClassDB::bind_method(D_METHOD("get_entity_sat_shadow", "entity"), &MultiMeshAnimator3D::get_entity_sat_shadow);
	ClassDB::bind_method(D_METHOD("set_sat_shadows_enabled", "enabled"), &MultiMeshAnimator3D::set_sat_shadows_enabled);
	ClassDB::bind_method(D_METHOD("are_sat_shadows_enabled"), &MultiMeshAnimator3D::are_sat_shadows_enabled);
	ClassDB::bind_method(D_METHOD("set_sat_shadow_terrain_bias", "bias"), &MultiMeshAnimator3D::set_sat_shadow_terrain_bias);
	ClassDB::bind_method(D_METHOD("get_sat_shadow_terrain_bias"), &MultiMeshAnimator3D::get_sat_shadow_terrain_bias);
	ClassDB::bind_method(D_METHOD("get_sat_shadow_info"), &MultiMeshAnimator3D::get_sat_shadow_info);
	ClassDB::bind_method(D_METHOD("get_entity_lod_tier", "entity"), &MultiMeshAnimator3D::get_entity_lod_tier);
	ClassDB::bind_method(D_METHOD("get_entity_lod_shadow_level", "entity"), &MultiMeshAnimator3D::get_entity_lod_shadow_level);
	ClassDB::bind_method(D_METHOD("get_entity_lod_animation_level", "entity"), &MultiMeshAnimator3D::get_entity_lod_animation_level);
	ClassDB::bind_method(D_METHOD("get_lod_shadow_levels_aligned", "entities"), &MultiMeshAnimator3D::get_lod_shadow_levels_aligned);
	ClassDB::bind_method(D_METHOD("set_lod_debug_track", "track"), &MultiMeshAnimator3D::set_lod_debug_track);
	ClassDB::bind_method(D_METHOD("get_lod_debug_track"), &MultiMeshAnimator3D::get_lod_debug_track);
	ClassDB::bind_method(D_METHOD("get_lod_debug_info"), &MultiMeshAnimator3D::get_lod_debug_info);
	ClassDB::bind_method(D_METHOD("set_impostor_shade", "shade"), &MultiMeshAnimator3D::set_impostor_shade);
	ClassDB::bind_method(D_METHOD("get_impostor_shade"), &MultiMeshAnimator3D::get_impostor_shade);
	ClassDB::bind_method(D_METHOD("set_lod_hysteresis", "hysteresis"), &MultiMeshAnimator3D::set_lod_hysteresis);
	ClassDB::bind_method(D_METHOD("get_lod_hysteresis"), &MultiMeshAnimator3D::get_lod_hysteresis);
	ClassDB::bind_method(D_METHOD("set_lod_transition_duration", "duration"), &MultiMeshAnimator3D::set_lod_transition_duration);
	ClassDB::bind_method(D_METHOD("get_lod_transition_duration"), &MultiMeshAnimator3D::get_lod_transition_duration);
	ClassDB::bind_method(D_METHOD("remove_entity", "entity"), &MultiMeshAnimator3D::remove_entity);
	ClassDB::bind_method(D_METHOD("has_entity", "entity"), &MultiMeshAnimator3D::has_entity);
	ClassDB::bind_method(D_METHOD("get_entity_count"), &MultiMeshAnimator3D::get_entity_count);
	ClassDB::bind_method(D_METHOD("set_entity_transform", "entity", "transform"), &MultiMeshAnimator3D::set_entity_transform);
	ClassDB::bind_method(D_METHOD("set_entity_transforms", "entities", "transforms"), &MultiMeshAnimator3D::set_entity_transforms);
	ClassDB::bind_method(D_METHOD("get_entity_transform", "entity"), &MultiMeshAnimator3D::get_entity_transform);
	ClassDB::bind_method(D_METHOD("set_entity_velocity", "entity", "velocity"), &MultiMeshAnimator3D::set_entity_velocity);
	ClassDB::bind_method(D_METHOD("get_entity_velocity", "entity"), &MultiMeshAnimator3D::get_entity_velocity);
	ClassDB::bind_method(D_METHOD("play", "entity", "animation_id"), &MultiMeshAnimator3D::play);
	ClassDB::bind_method(D_METHOD("stop", "entity"), &MultiMeshAnimator3D::stop);
	ClassDB::bind_method(D_METHOD("seek", "entity", "time"), &MultiMeshAnimator3D::seek);
	ClassDB::bind_method(D_METHOD("set_animation_speed", "entity", "speed"), &MultiMeshAnimator3D::set_animation_speed);
	ClassDB::bind_method(D_METHOD("set_animation_phase", "entity", "phase"), &MultiMeshAnimator3D::set_animation_phase);
	ClassDB::bind_method(D_METHOD("get_entity_animation_time", "entity"), &MultiMeshAnimator3D::get_entity_animation_time);
	ClassDB::bind_method(D_METHOD("get_entity_animation_phase", "entity"), &MultiMeshAnimator3D::get_entity_animation_phase);
	ClassDB::bind_method(D_METHOD("get_entity_animation_id", "entity"), &MultiMeshAnimator3D::get_entity_animation_id);
	ClassDB::bind_method(D_METHOD("get_entity_animation_speed", "entity"), &MultiMeshAnimator3D::get_entity_animation_speed);
	ClassDB::bind_method(D_METHOD("is_entity_playing", "entity"), &MultiMeshAnimator3D::is_entity_playing);
	ClassDB::bind_method(D_METHOD("set_shadow_casting_enabled", "enabled"), &MultiMeshAnimator3D::set_shadow_casting_enabled);
	ClassDB::bind_method(D_METHOD("is_shadow_casting_enabled"), &MultiMeshAnimator3D::is_shadow_casting_enabled);
	ClassDB::bind_method(D_METHOD("set_spatial_shard_cell_size", "cell_size"), &MultiMeshAnimator3D::set_spatial_shard_cell_size);
	ClassDB::bind_method(D_METHOD("get_spatial_shard_cell_size"), &MultiMeshAnimator3D::get_spatial_shard_cell_size);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "spatial_shard_cell_size", PROPERTY_HINT_RANGE, "16,4096,1"), "set_spatial_shard_cell_size", "get_spatial_shard_cell_size");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "lod_hysteresis", PROPERTY_HINT_RANGE, "0,0.5,0.01"), "set_lod_hysteresis", "get_lod_hysteresis");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "lod_transition_duration", PROPERTY_HINT_RANGE, "0,2,0.01"), "set_lod_transition_duration", "get_lod_transition_duration");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "impostor_shade", PROPERTY_HINT_RANGE, "0,2,0.01"), "set_impostor_shade", "get_impostor_shade");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "shadow_light", PROPERTY_HINT_NODE_TYPE, "Light3D"), "set_shadow_light", "get_shadow_light");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "terrain_receiver", PROPERTY_HINT_NODE_TYPE, "MeshInstance3D"), "set_terrain_receiver", "get_terrain_receiver");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "impostor_lighting_enabled"), "set_impostor_lighting_enabled", "is_impostor_lighting_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "impostor_light_ambient", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_impostor_light_ambient", "get_impostor_light_ambient");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "impostor_light_wrap", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_impostor_light_wrap", "get_impostor_light_wrap");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "impostor_light_vertical_strength", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_impostor_light_vertical_strength", "get_impostor_light_vertical_strength");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "impostor_light_orientation_strength", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_impostor_light_orientation_strength", "get_impostor_light_orientation_strength");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "sat_penumbra_mode", PROPERTY_HINT_ENUM, "Hard,Legacy,Physical Solar"), "set_sat_penumbra_mode", "get_sat_penumbra_mode");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "sat_penumbra_height_gradient_enabled"), "set_sat_penumbra_height_gradient_enabled", "is_sat_penumbra_height_gradient_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sat_sun_angular_diameter", PROPERTY_HINT_RANGE, "0,0.1,0.0001"), "set_sat_sun_angular_diameter", "get_sat_sun_angular_diameter");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sat_min_elevation_squared", PROPERTY_HINT_RANGE, "0.0001,1,0.0001"), "set_sat_min_elevation_squared", "get_sat_min_elevation_squared");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sat_max_penumbra_world_width", PROPERTY_HINT_RANGE, "0,20,0.01"), "set_sat_max_penumbra_world_width", "get_sat_max_penumbra_world_width");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sat_penumbra_caster_height", PROPERTY_HINT_RANGE, "0,10,0.01"), "set_sat_penumbra_caster_height", "get_sat_penumbra_caster_height");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sat_low_sun_opacity_scale", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_sat_low_sun_opacity_scale", "get_sat_low_sun_opacity_scale");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sat_high_sun_opacity_scale", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_sat_high_sun_opacity_scale", "get_sat_high_sun_opacity_scale");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sat_low_sun_elevation_degrees", PROPERTY_HINT_RANGE, "0,89,0.5"), "set_sat_low_sun_elevation_degrees", "get_sat_low_sun_elevation_degrees");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sat_high_sun_elevation_degrees", PROPERTY_HINT_RANGE, "1,90,0.5"), "set_sat_high_sun_elevation_degrees", "get_sat_high_sun_elevation_degrees");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sat_low_sun_softness", PROPERTY_HINT_RANGE, "0,16,0.05"), "set_sat_low_sun_softness", "get_sat_low_sun_softness");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sat_high_sun_softness", PROPERTY_HINT_RANGE, "0,16,0.05"), "set_sat_high_sun_softness", "get_sat_high_sun_softness");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "terrain_target_cell_size", PROPERTY_HINT_RANGE, "0.05,64,0.05"), "set_terrain_target_cell_size", "get_terrain_target_cell_size");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "terrain_heightfield_resolution", PROPERTY_HINT_RANGE, "0,512,1"), "set_terrain_heightfield_resolution", "get_terrain_heightfield_resolution");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "sat_shadows_enabled"), "set_sat_shadows_enabled", "are_sat_shadows_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sat_shadow_terrain_bias", PROPERTY_HINT_RANGE, "0,5,0.005"), "set_sat_shadow_terrain_bias", "get_sat_shadow_terrain_bias");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "lod_settings", PROPERTY_HINT_RESOURCE_TYPE, "SdfLodSettings"), "set_lod_settings", "get_lod_settings");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "lod_selection_mode", PROPERTY_HINT_ENUM,
					 "Camera Distance,Screen Eccentricity,Ground Focus,Adaptive Hybrid"),
			"set_lod_selection_mode", "get_lod_selection_mode");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "lod_debug_track", PROPERTY_HINT_ENUM, "Off,Mesh,Animation"),
			"set_lod_debug_track", "get_lod_debug_track");
	ClassDB::bind_method(D_METHOD("set_entity_visible", "entity", "visible"), &MultiMeshAnimator3D::set_entity_visible);
	ClassDB::bind_method(D_METHOD("is_entity_visible", "entity"), &MultiMeshAnimator3D::is_entity_visible);
	ClassDB::bind_method(D_METHOD("set_entity_representation", "entity", "representation"), &MultiMeshAnimator3D::set_entity_representation);
	ClassDB::bind_method(D_METHOD("get_entity_representation", "entity"), &MultiMeshAnimator3D::get_entity_representation);
	ClassDB::bind_method(D_METHOD("set_entity_shadow_mode", "entity", "mode"), &MultiMeshAnimator3D::set_entity_shadow_mode);
	ClassDB::bind_method(D_METHOD("get_entity_shadow_mode", "entity"), &MultiMeshAnimator3D::get_entity_shadow_mode);
	ClassDB::bind_method(D_METHOD("promote_entity", "entity", "reason_flags"), &MultiMeshAnimator3D::promote_entity);
	ClassDB::bind_method(D_METHOD("demote_entity", "entity"), &MultiMeshAnimator3D::demote_entity);
	ClassDB::bind_method(D_METHOD("set_entity_interactive", "entity", "enabled"), &MultiMeshAnimator3D::set_entity_interactive);
	ClassDB::bind_method(D_METHOD("set_entity_physics_enabled", "entity", "enabled"), &MultiMeshAnimator3D::set_entity_physics_enabled);
	ClassDB::bind_method(D_METHOD("query_entity_bone_transform", "entity", "bone", "global_space"), &MultiMeshAnimator3D::query_entity_bone_transform, DEFVAL(true));
	ClassDB::bind_method(D_METHOD("query_entity_attachment_transform", "entity", "attachment_index", "world_space"), &MultiMeshAnimator3D::query_entity_attachment_transform, DEFVAL(true));
	ClassDB::bind_method(D_METHOD("query_entity_pose", "entity"), &MultiMeshAnimator3D::query_entity_pose);
	ClassDB::bind_method(D_METHOD("get_population_statistics"), &MultiMeshAnimator3D::get_population_statistics);

	BIND_ENUM_CONSTANT(REPRESENTATION_BONEVAT_BATCH);
	BIND_ENUM_CONSTANT(REPRESENTATION_GPU_SKELETAL);
	BIND_ENUM_CONSTANT(REPRESENTATION_CPU_SKELETAL);
	BIND_ENUM_CONSTANT(REPRESENTATION_STATIC_MESH);
	BIND_ENUM_CONSTANT(REPRESENTATION_RAGDOLL);
	BIND_ENUM_CONSTANT(REPRESENTATION_SDF_IMPOSTOR);

	BIND_ENUM_CONSTANT(SHADOW_MODE_FULL_GEOMETRY);
	BIND_ENUM_CONSTANT(SHADOW_MODE_SAT);
	BIND_ENUM_CONSTANT(SHADOW_MODE_NONE);

	BIND_ENUM_CONSTANT(SAT_PENUMBRA_HARD);
	BIND_ENUM_CONSTANT(SAT_PENUMBRA_LEGACY);
	BIND_ENUM_CONSTANT(SAT_PENUMBRA_PHYSICAL);

	BIND_BITFIELD_FLAG(PROMOTION_GAMEPLAY_QUERY);
	BIND_BITFIELD_FLAG(PROMOTION_PROCEDURAL);
	BIND_BITFIELD_FLAG(PROMOTION_IK);
	BIND_BITFIELD_FLAG(PROMOTION_PHYSICS);
	BIND_BITFIELD_FLAG(PROMOTION_RAGDOLL);
}
