/**************************************************************************/
/*  multimesh_animator_renderer.h                                         */
/**************************************************************************/
/* Project Goddem - MultiMeshAnimator population renderer.                */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#pragma once

#include "core/object/object_id.h"
#include "core/templates/hash_map.h"
#include "core/templates/local_vector.h"
#include "core/variant/variant.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"
#include "scene/resources/shader.h"
#include "scene/resources/texture.h"

class MultiMeshAnimatorRig;

/**
 * Population renderer for MultiMeshAnimator3D Stage 2.
 *
 * Purpose: Owns shared palette textures and engine MultiMesh batches for Level
 * 0 population visuals without creating per-entity scene nodes. Each rig mesh
 * part becomes a shared MultiMesh; entities are compact entries in batch
 * buffers. Normal linear playback advances only a shared timeline uniform;
 * transforms/animation custom data upload only when entries change.
 * Parameters: N/A (owned by one MultiMeshAnimator3D).
 * Returns: N/A.
 * Side effects: Creates/frees RenderingServer MultiMesh/instance RIDs and
 * ShaderMaterial/ImageTexture resources; flushes dirty buffers once per frame.
 * Thread safety: Main thread only.
 * Performance: Per-rig shared palette cache; per-batch buffers; no per-frame
 * buffer rebuild during static/linear playback.
 * Limitations: Stage 2A supports opaque single-surface vertex-colour
 * BaseMaterial3D skinned body parts; props/attachments, alpha/textured/custom
 * materials, spatial shards and promotion proxies are later slices. Palette
 * poses are quantised to 64 phase buckets per clip (matching M9).
 */
class MultiMeshAnimatorRenderer {
public:
	MultiMeshAnimatorRenderer();
	~MultiMeshAnimatorRenderer();

	bool acquire_rig(ObjectID p_rig_id, const Ref<MultiMeshAnimatorRig> &p_rig, String &r_error);
	void release_rig(ObjectID p_rig_id);

	uint32_t add_entity(ObjectID p_rig_id, const Transform3D &p_transform,
			float p_phase_offset, float p_clip_row, float p_phase_rate,
			bool p_visible, String &r_error);
	void remove_entity(ObjectID p_rig_id, uint32_t p_local_index);
	void set_entity_transform(ObjectID p_rig_id, uint32_t p_local_index, const Transform3D &p_transform);
	void set_entity_visibility(ObjectID p_rig_id, uint32_t p_local_index, bool p_visible);
	void set_entity_animation(ObjectID p_rig_id, uint32_t p_local_index,
			float p_phase_offset, float p_clip_row, float p_phase_rate);
	void set_scenario(RID p_scenario);
	void set_active(bool p_active);
	void flush(double p_timeline_time);
	Dictionary get_statistics() const;
	void shutdown();

private:
	struct BatchEntry {
		uint32_t local_index = UINT32_MAX;
		Transform3D transform;
		float phase_offset = 0.0f;
		float clip_row = 0.0f;
		float phase_rate = 0.0f;
		bool active = false;
	};

	struct Batch {
		RID multimesh;
		RID instance;
		Ref<ShaderMaterial> material;
		RID mesh_rid;
		Transform3D local_transform;
		int cast_shadows = 1;
		LocalVector<BatchEntry> entries;
		LocalVector<int32_t> local_to_dense;
		int active_count = 0;
		bool topology_dirty = true;
		bool buffer_dirty = true;
		bool visible_count_dirty = true;
		Vector<float> buffer;
	};

	struct RigState {
		ObjectID rig_id;
		Ref<MultiMeshAnimatorRig> rig;
		Ref<Texture2D> palette;
		LocalVector<Batch> batches;
		LocalVector<uint32_t> free_local_indices;
		uint32_t next_local_index = 0;
	};

	HashMap<ObjectID, RigState *> rig_states;
	LocalVector<RigState *> rig_state_list;
	Ref<Shader> shader_cull_back;
	Ref<Shader> shader_double_sided;
	RID scenario;
	bool active = true;

	void _ensure_shaders();
	RigState *_get_state(ObjectID p_rig_id) const;
	void _free_state(RigState *p_state);
	void _ensure_local_capacity(Batch &r_batch, uint32_t p_local_index);
	int32_t _find_dense(const Batch &p_batch, uint32_t p_local_index) const;
	void _activate_dense(Batch &r_batch, int32_t p_dense);
	void _deactivate_dense(Batch &r_batch, int32_t p_dense);
	void _remove_entry_dense(Batch &r_batch, uint32_t p_local_index);
	void _flush_batch(Batch &r_batch, double p_timeline_time);
	RID _create_batch_instance(const Batch &p_batch) const;
};
