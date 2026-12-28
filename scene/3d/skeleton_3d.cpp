/**************************************************************************/
/*  skeleton_3d.cpp                                                       */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#include "skeleton_3d.h"

#include "scene/3d/bonevat_batch.h"
#include "scene/animation/animation_player.h"

namespace {
struct BoneVatRendererAssetRef {
	RID rid;
	int refs = 0;
};
HashMap<String, BoneVatRendererAssetRef> g_bonevat_renderer_assets;
}
#include "skeleton_3d.compat.inc"

#include "core/config/project_settings.h"
#include "core/goddem/gpi/gpi.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "core/object/worker_thread_pool.h"
#include "core/os/thread.h"
#include "core/profiling/profiling.h"
#include "main/runtime_profiler.h"
#include "scene/3d/bone_attachment_3d.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/skeleton_modifier_3d.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"
#if !defined(DISABLE_DEPRECATED) && !defined(PHYSICS_3D_DISABLED)
#include "scene/3d/physics/physical_bone_simulator_3d.h"
#endif // _DISABLE_DEPRECATED && PHYSICS_3D_DISABLED
#include "servers/rendering/rendering_server.h"

#include <cmath>

// Local inline transform helpers for the skeleton update hot path. Transform3D
// operator* and Basis::set_quaternion_scale live in core/math/*.cpp, so calling
// them per bone turns the FK/skin loops into out-of-line calls across 10k rigs.
// These replicate their exact arithmetic (same operand order) so results are
// bit-identical while staying inline.
static _FORCE_INLINE_ Transform3D _skeleton_compose_affine(const Transform3D &p_a, const Transform3D &p_b) {
Transform3D r;
	r.basis.rows[0][0] = (p_a.basis.rows[0][0] * p_b.basis.rows[0][0] + p_a.basis.rows[0][1] * p_b.basis.rows[1][0]) + p_a.basis.rows[0][2] * p_b.basis.rows[2][0];
	r.basis.rows[0][1] = (p_a.basis.rows[0][0] * p_b.basis.rows[0][1] + p_a.basis.rows[0][1] * p_b.basis.rows[1][1]) + p_a.basis.rows[0][2] * p_b.basis.rows[2][1];
	r.basis.rows[0][2] = (p_a.basis.rows[0][0] * p_b.basis.rows[0][2] + p_a.basis.rows[0][1] * p_b.basis.rows[1][2]) + p_a.basis.rows[0][2] * p_b.basis.rows[2][2];
	r.origin.x = ((p_a.basis.rows[0][0] * p_b.origin.x + p_a.basis.rows[0][1] * p_b.origin.y) + p_a.basis.rows[0][2] * p_b.origin.z) + p_a.origin.x;
	r.basis.rows[1][0] = (p_a.basis.rows[1][0] * p_b.basis.rows[0][0] + p_a.basis.rows[1][1] * p_b.basis.rows[1][0]) + p_a.basis.rows[1][2] * p_b.basis.rows[2][0];
	r.basis.rows[1][1] = (p_a.basis.rows[1][0] * p_b.basis.rows[0][1] + p_a.basis.rows[1][1] * p_b.basis.rows[1][1]) + p_a.basis.rows[1][2] * p_b.basis.rows[2][1];
	r.basis.rows[1][2] = (p_a.basis.rows[1][0] * p_b.basis.rows[0][2] + p_a.basis.rows[1][1] * p_b.basis.rows[1][2]) + p_a.basis.rows[1][2] * p_b.basis.rows[2][2];
	r.origin.y = ((p_a.basis.rows[1][0] * p_b.origin.x + p_a.basis.rows[1][1] * p_b.origin.y) + p_a.basis.rows[1][2] * p_b.origin.z) + p_a.origin.y;
	r.basis.rows[2][0] = (p_a.basis.rows[2][0] * p_b.basis.rows[0][0] + p_a.basis.rows[2][1] * p_b.basis.rows[1][0]) + p_a.basis.rows[2][2] * p_b.basis.rows[2][0];
	r.basis.rows[2][1] = (p_a.basis.rows[2][0] * p_b.basis.rows[0][1] + p_a.basis.rows[2][1] * p_b.basis.rows[1][1]) + p_a.basis.rows[2][2] * p_b.basis.rows[2][1];
	r.basis.rows[2][2] = (p_a.basis.rows[2][0] * p_b.basis.rows[0][2] + p_a.basis.rows[2][1] * p_b.basis.rows[1][2]) + p_a.basis.rows[2][2] * p_b.basis.rows[2][2];
	r.origin.z = ((p_a.basis.rows[2][0] * p_b.origin.x + p_a.basis.rows[2][1] * p_b.origin.y) + p_a.basis.rows[2][2] * p_b.origin.z) + p_a.origin.z;
	return r;
}

// Skeletons whose deferred NOTIFICATION_UPDATE_SKELETON is queued in the
// current thread's process-group call queue. Their pure FK pass can be run in
// one batched pre-pass (parallel across skeletons) before the queue flushes.
static thread_local LocalVector<ObjectID> _pending_skeleton_fk_batch;

struct PendingFKChunkData {
	Skeleton3D **items = nullptr;
	uint32_t count = 0;
	uint32_t chunk_count = 0;
};

struct GdrChainChunkData {
	Skeleton3D **items = nullptr;
	uint32_t count = 0;
	uint32_t chunk_count = 0;
};

void SkinReference::_skin_changed() {
	if (skeleton_node) {
		skeleton_node->_make_dirty();
	}
	skeleton_version = 0;
}

void Skeleton3D::_register_bone_attachment(BoneAttachment3D *p_attachment) {
	if (!bone_attachments.has(p_attachment)) {
		bone_attachments.push_back(p_attachment);
	}
	if (p_attachment != nullptr) {
		p_attachment->gdr_set_gpu_owned(false);
	}
	_gdr_invalidate_gpu_anim_structure();
	if (gdr_attachment_props_gpu_registered) {
		gdr_attachment_structure_changed();
	} else {
		gdr_cpu_mask_valid = false;
		gdr_attachment_props_gpu_eligible = false;
	}
}

void Skeleton3D::_unregister_bone_attachment(BoneAttachment3D *p_attachment) {
	const int64_t idx = bone_attachments.find(p_attachment);
	if (idx >= 0) {
		bone_attachments.remove_at((uint32_t)idx);
	}
	if (p_attachment != nullptr) {
		p_attachment->gdr_set_gpu_owned(false);
	}
	_gdr_invalidate_gpu_anim_structure();
	if (gdr_attachment_props_gpu_registered) {
		gdr_attachment_structure_changed();
	} else {
		gdr_cpu_mask_valid = false;
		gdr_attachment_props_gpu_eligible = false;
	}
}

/**
 * Invalidates cached attachment/prop GPU mapping after a structural change.
 *
 * Purpose: Unregisters renderer attachment metadata before the attachment list
 * or prop children change, clears eligibility and forces the CPU bone mask to
 * rebuild on the next GPU animation queue so unsupported structures fall back
 * exactly to the existing BoneAttachment chain path.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Disables registered GPU prop mappings, clears eligibility and
 * marks the CPU bone mask invalid.
 * Thread safety: Main thread only.
 * Performance: O(registered props); structural changes only.
 * Limitations: Does not retroactively fix a mid-frame render; next queue
 * re-evaluates and either re-registers or uses CPU chain updates.
 */
void Skeleton3D::gdr_attachment_structure_changed() {
	if (gdr_attachment_props_gpu_registered) {
		_gdr_unregister_attachment_props();
	}
	gdr_attachment_props_gpu_eligible = false;
	gdr_cpu_mask_valid = false;
	if (bonevat_passive_player != nullptr) {
		AnimationPlayer::wake_passive_vat_for_skeleton(this);
	}
}

void Skeleton3D::_emit_skeleton_updated() {
	if (is_blocking_signals()) {
		return;
	}
	// Fully GPU-owned attachments skip the CPU callback loop entirely. Mixed
	// skeletons keep a CPU update for attachments containing any CPU-only prop
	// (such as alpha-blended smoke), while fully GPU-owned attachments in the
	// same skeleton are skipped by their cached per-attachment flag.
	const bool all_gpu_owned = gdr_are_attachment_props_gpu_owned();
	if (!all_gpu_owned) {
		for (uint32_t i = 0; i < bone_attachments.size(); i++) {
			BoneAttachment3D *attachment = bone_attachments[i];
			if (attachment != nullptr && !attachment->gdr_is_gpu_owned()) {
				attachment->on_skeleton_update();
			}
		}
	}
	if (has_connections_fast(SceneStringName(skeleton_updated))) {
		emit_signal(SceneStringName(skeleton_updated));
	}
}

void SkinReference::_bind_methods() {
	ClassDB::bind_method(D_METHOD("get_skeleton"), &SkinReference::get_skeleton);
	ClassDB::bind_method(D_METHOD("get_skin"), &SkinReference::get_skin);
}

RID SkinReference::get_skeleton() const {
	return skeleton;
}

Ref<Skin> SkinReference::get_skin() const {
	return skin;
}

SkinReference::~SkinReference() {
	ERR_FAIL_NULL(RenderingServer::get_singleton());
	if (skeleton_node) {
		skeleton_node->_gdr_invalidate_gpu_anim_structure();
		skeleton_node->skin_bindings.erase(this);
	}
	RS::get_singleton()->free_rid(skeleton);
}

void Skeleton3D::_ensure_pose_capacity(int p_bone_count) {
	if (p_bone_count <= (int)pose_capacity) {
		return;
	}
	uint32_t new_capacity = MAX<uint32_t>(4, pose_capacity);
	while (new_capacity < (uint32_t)p_bone_count) {
		new_capacity *= 2;
	}
	const uint32_t old_capacity = pose_capacity;
	const int old_count = bones.size();

	LocalVector<float> new_pose;
	new_pose.resize(POSE_COMPONENT_COUNT * new_capacity);
	LocalVector<float> new_local;
	new_local.resize(AFF_COMPONENT_COUNT * new_capacity);
	LocalVector<float> new_global;
	new_global.resize(AFF_COMPONENT_COUNT * new_capacity);
	for (int c = 0; c < POSE_COMPONENT_COUNT; c++) {
		for (int b = 0; b < old_count; b++) {
			new_pose[(uint64_t)c * new_capacity + b] = pose_soa[(uint64_t)c * old_capacity + b];
		}
	}
	for (int c = 0; c < AFF_COMPONENT_COUNT; c++) {
		for (int b = 0; b < old_count; b++) {
			new_local[(uint64_t)c * new_capacity + b] = local_affine_soa[(uint64_t)c * old_capacity + b];
			new_global[(uint64_t)c * new_capacity + b] = global_affine_soa[(uint64_t)c * old_capacity + b];
		}
	}
	LocalVector<uint8_t> new_dirty;
	new_dirty.resize(new_capacity);
	LocalVector<int32_t> new_parents;
	new_parents.resize(new_capacity);
	LocalVector<uint8_t> new_enabled;
	new_enabled.resize(new_capacity);
	LocalVector<int32_t> new_offsets;
	new_offsets.resize(new_capacity);
	LocalVector<int32_t> new_spans;
	new_spans.resize(new_capacity);
	if (old_count > 0) {
		memcpy(new_dirty.ptr(), bone_local_affine_dirty.ptr(), (size_t)old_count * sizeof(uint8_t));
		memcpy(new_parents.ptr(), bone_parents.ptr(), (size_t)old_count * sizeof(int32_t));
		memcpy(new_enabled.ptr(), bone_enabled_flags.ptr(), (size_t)old_count * sizeof(uint8_t));
		memcpy(new_offsets.ptr(), bone_nested_offsets.ptr(), (size_t)old_count * sizeof(int32_t));
		memcpy(new_spans.ptr(), bone_nested_spans.ptr(), (size_t)old_count * sizeof(int32_t));
	}

	pose_capacity = new_capacity;
	pose_soa = std::move(new_pose);
	local_affine_soa = std::move(new_local);
	global_affine_soa = std::move(new_global);
	bone_local_affine_dirty = std::move(new_dirty);
	bone_parents = std::move(new_parents);
	bone_enabled_flags = std::move(new_enabled);
	bone_nested_offsets = std::move(new_offsets);
	bone_nested_spans = std::move(new_spans);
}

void Skeleton3D::_init_pose_slot(int p_bone) {
	bone_parents[p_bone] = -1;
	bone_enabled_flags[p_bone] = 1;
	bone_nested_offsets[p_bone] = 0;
	bone_nested_spans[p_bone] = 0;
	_pose_ref(POSE_PX, p_bone) = 0.0f;
	_pose_ref(POSE_PY, p_bone) = 0.0f;
	_pose_ref(POSE_PZ, p_bone) = 0.0f;
	_pose_ref(POSE_QX, p_bone) = 0.0f;
	_pose_ref(POSE_QY, p_bone) = 0.0f;
	_pose_ref(POSE_QZ, p_bone) = 0.0f;
	_pose_ref(POSE_QW, p_bone) = 1.0f;
	_pose_ref(POSE_SX, p_bone) = 1.0f;
	_pose_ref(POSE_SY, p_bone) = 1.0f;
	_pose_ref(POSE_SZ, p_bone) = 1.0f;
	bone_local_affine_dirty[p_bone] = 1;
	for (int c = 0; c < AFF_COMPONENT_COUNT; c++) {
		const float identity = (c == AFF_M00 || c == AFF_M11 || c == AFF_M22) ? 1.0f : 0.0f;
		_affine_ref(local_affine_soa, c, p_bone) = identity;
		_affine_ref(global_affine_soa, c, p_bone) = identity;
	}
}

void Skeleton3D::_ensure_local_affine(int p_bone) const {
	if (!bone_local_affine_dirty[p_bone]) {
		return;
	}
	Quaternion q;
	q.x = _pose_get(POSE_QX, p_bone);
	q.y = _pose_get(POSE_QY, p_bone);
	q.z = _pose_get(POSE_QZ, p_bone);
	q.w = _pose_get(POSE_QW, p_bone);
	const Vector3 s(_pose_get(POSE_SX, p_bone), _pose_get(POSE_SY, p_bone), _pose_get(POSE_SZ, p_bone));
	const real_t d = q.length_squared();
	const real_t scale = 2.0f / d;
	const real_t xs = q.x * scale, ys = q.y * scale, zs = q.z * scale;
	const real_t wx = q.w * xs, wy = q.w * ys, wz = q.w * zs;
	const real_t xx = q.x * xs, xy = q.x * ys, xz = q.x * zs;
	const real_t yy = q.y * ys, yz = q.y * zs, zz = q.z * zs;
	_affine_ref(local_affine_soa, AFF_M00, p_bone) = (1.0f - (yy + zz)) * s.x;
	_affine_ref(local_affine_soa, AFF_M01, p_bone) = (xy - wz) * s.y;
	_affine_ref(local_affine_soa, AFF_M02, p_bone) = (xz + wy) * s.z;
	_affine_ref(local_affine_soa, AFF_TX, p_bone) = _pose_get(POSE_PX, p_bone);
	_affine_ref(local_affine_soa, AFF_M10, p_bone) = (xy + wz) * s.x;
	_affine_ref(local_affine_soa, AFF_M11, p_bone) = (1.0f - (xx + zz)) * s.y;
	_affine_ref(local_affine_soa, AFF_M12, p_bone) = (yz - wx) * s.z;
	_affine_ref(local_affine_soa, AFF_TY, p_bone) = _pose_get(POSE_PY, p_bone);
	_affine_ref(local_affine_soa, AFF_M20, p_bone) = (xz - wy) * s.x;
	_affine_ref(local_affine_soa, AFF_M21, p_bone) = (yz + wx) * s.y;
	_affine_ref(local_affine_soa, AFF_M22, p_bone) = (1.0f - (xx + yy)) * s.z;
	_affine_ref(local_affine_soa, AFF_TZ, p_bone) = _pose_get(POSE_PZ, p_bone);
	bone_local_affine_dirty[p_bone] = 0;
}

///////////////////////////////////////

bool Skeleton3D::_set(const StringName &p_path, const Variant &p_value) {
#if !defined(DISABLE_DEPRECATED) && !defined(PHYSICS_3D_DISABLED)
	if (p_path == SNAME("animate_physical_bones")) {
		set_animate_physical_bones(p_value);
		return true;
	}
#endif // _DISABLE_DEPRECATED && PHYSICS_3D_DISABLED
	String path = p_path;

	if (!path.begins_with("bones/")) {
		return false;
	}

	uint32_t which = path.get_slicec('/', 1).to_int();
	String what = path.get_slicec('/', 2);

	if (which == bones.size() && what == "name") {
		add_bone(p_value);
		return true;
	}

	ERR_FAIL_UNSIGNED_INDEX_V(which, bones.size(), false);

	if (what == "parent") {
		set_bone_parent(which, p_value);
	} else if (what == "rest") {
		set_bone_rest(which, p_value);
	} else if (what == "enabled") {
		set_bone_enabled(which, p_value);
	} else if (what == "position") {
		set_bone_pose_position(which, p_value);
	} else if (what == "rotation") {
		set_bone_pose_rotation(which, p_value);
	} else if (what == "scale") {
		set_bone_pose_scale(which, p_value);
	} else if (what == "skin_scale") {
		set_bone_skin_scale(which, p_value);
	} else if (what == "bone_meta") {
		set_bone_meta(which, path.get_slicec('/', 3), p_value);
#ifndef DISABLE_DEPRECATED
	} else if (what == "pose" || what == "bound_children") {
		// Kept for compatibility from 3.x to 4.x.
		WARN_DEPRECATED_MSG("Skeleton uses old pose format, which is deprecated (and loads slower). Consider re-importing or re-saving the scene." +
				(is_inside_tree() ? vformat(" Path: \"%s\"", get_path()) : String()));
		if (what == "pose") {
			// Old Skeleton poses were relative to rest, new ones are absolute, so we need to recompute the pose.
			// Skeleton3D nodes were always written with rest before pose, so this *SHOULD* work...
			Transform3D rest = get_bone_rest(which);
			Transform3D pose = rest * (Transform3D)p_value;
			set_bone_pose_position(which, pose.origin);
			set_bone_pose_rotation(which, pose.basis.get_rotation_quaternion());
			set_bone_pose_scale(which, pose.basis.get_scale());
		} else { // bound_children
			// This handles the case where the pose was set to the rest position; the pose property would == Transform() and would not be saved to the scene by default.
			// However, the bound_children property was always saved regardless of value, and it was always saved after both pose and rest.
			// We don't do anything else with bound_children, as it's not present on Skeleton3D.
			Vector3 pos = get_bone_pose_position(which);
			Quaternion rot = get_bone_pose_rotation(which);
			Vector3 scale = get_bone_pose_scale(which);
			Transform3D rest = get_bone_rest(which);
			if (rest != Transform3D() && pos == Vector3() && rot == Quaternion() && scale == Vector3(1, 1, 1)) {
				set_bone_pose_position(which, rest.origin);
				set_bone_pose_rotation(which, rest.basis.get_rotation_quaternion());
				set_bone_pose_scale(which, rest.basis.get_scale());
			}
		}
#endif
	} else {
		return false;
	}

	return true;
}

bool Skeleton3D::_get(const StringName &p_path, Variant &r_ret) const {
#if !defined(DISABLE_DEPRECATED) && !defined(PHYSICS_3D_DISABLED)
	if (p_path == SNAME("animate_physical_bones")) {
		r_ret = get_animate_physical_bones();
		return true;
	}
#endif // _DISABLE_DEPRECATED && PHYSICS_3D_DISABLED
	String path = p_path;

	if (!path.begins_with("bones/")) {
		return false;
	}

	uint32_t which = path.get_slicec('/', 1).to_int();
	String what = path.get_slicec('/', 2);

	ERR_FAIL_UNSIGNED_INDEX_V(which, bones.size(), false);

	if (what == "name") {
		r_ret = get_bone_name(which);
	} else if (what == "parent") {
		r_ret = get_bone_parent(which);
	} else if (what == "rest") {
		r_ret = get_bone_rest(which);
	} else if (what == "enabled") {
		r_ret = is_bone_enabled(which);
	} else if (what == "position") {
		r_ret = get_bone_pose_position(which);
	} else if (what == "rotation") {
		r_ret = get_bone_pose_rotation(which);
	} else if (what == "scale") {
		r_ret = get_bone_pose_scale(which);
	} else if (what == "skin_scale") {
		r_ret = get_bone_skin_scale(which);
	} else if (what == "bone_meta") {
		r_ret = get_bone_meta(which, path.get_slicec('/', 3));
	} else {
		return false;
	}

	return true;
}

bool Skeleton3D::_property_can_revert(const StringName &p_name) const {
	String path = p_name;
	if (!path.begins_with("bones/")) {
		return false;
	}
	uint32_t which = path.get_slicec('/', 1).to_int();
	if (which >= bones.size()) {
		return false;
	}
	String what = path.get_slicec('/', 2);
	if (what == "skin_scale") {
		return bones[which].skin_scale != DEFAULT_SKIN_SCALE;
	}
	return false;
}

bool Skeleton3D::_property_get_revert(const StringName &p_name, Variant &r_property) const {
	String path = p_name;
	if (!path.begins_with("bones/")) {
		return false;
	}
	uint32_t which = path.get_slicec('/', 1).to_int();
	if (which >= bones.size()) {
		return false;
	}
	String what = path.get_slicec('/', 2);
	if (what == "skin_scale") {
		r_property = DEFAULT_SKIN_SCALE;
		return true;
	}
	return false;
}

void Skeleton3D::_get_property_list(List<PropertyInfo> *p_list) const {
	for (uint32_t i = 0; i < bones.size(); i++) {
		const String prep = vformat("%s/%d/", "bones", i);

		int enabled_usage = PROPERTY_USAGE_NO_EDITOR;
		int xform_usage = PROPERTY_USAGE_NO_EDITOR;
		if (is_show_rest_only()) {
			enabled_usage |= PROPERTY_USAGE_READ_ONLY;
			xform_usage |= PROPERTY_USAGE_READ_ONLY;
		} else if (!is_bone_enabled(i)) {
			xform_usage |= PROPERTY_USAGE_READ_ONLY;
		}

		p_list->push_back(PropertyInfo(Variant::STRING, prep + "name", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NO_EDITOR));
		p_list->push_back(PropertyInfo(Variant::INT, prep + "parent", PROPERTY_HINT_RANGE, "-1," + itos(bones.size() - 1) + ",1", PROPERTY_USAGE_NO_EDITOR));
		p_list->push_back(PropertyInfo(Variant::TRANSFORM3D, prep + "rest", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NO_EDITOR | PROPERTY_USAGE_READ_ONLY));
		p_list->push_back(PropertyInfo(Variant::BOOL, prep + "enabled", PROPERTY_HINT_NONE, "", enabled_usage));
		p_list->push_back(PropertyInfo(Variant::VECTOR3, prep + "position", PROPERTY_HINT_NONE, "", xform_usage));
		p_list->push_back(PropertyInfo(Variant::QUATERNION, prep + "rotation", PROPERTY_HINT_NONE, "", xform_usage));
		p_list->push_back(PropertyInfo(Variant::VECTOR3, prep + "scale", PROPERTY_HINT_NONE, "", xform_usage));
		p_list->push_back(PropertyInfo(Variant::VECTOR3, prep + "skin_scale", PROPERTY_HINT_NONE, "", xform_usage));

		for (const KeyValue<StringName, Variant> &K : bones[i].metadata) {
			PropertyInfo pi = PropertyInfo(bones[i].metadata[K.key].get_type(), prep + "bone_meta/" + K.key, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NO_EDITOR);
			p_list->push_back(pi);
		}
	}
}

void Skeleton3D::_update_process_order() const {
	if (!process_order_dirty) {
		return;
	}
	GodotProfileZone("Skeleton3D::_update_process_order");

	Bone *bonesptr = bones.ptr();
	int len = bones.size();

	parentless_bones.clear();

	for (int i = 0; i < len; i++) {
		bonesptr[i].child_bones.clear();
	}

	for (int i = 0; i < len; i++) {
		if (bone_parents[i] >= len) {
			// Validate this just in case.
			ERR_PRINT("Bone " + itos(i) + " has invalid parent: " + itos(bone_parents[i]));
			bone_parents[i] = -1;
		}

		if (bone_parents[i] != -1) {
			int parent_bone_idx = bone_parents[i];

			// Check to see if this node is already added to the parent.
			if (!bonesptr[parent_bone_idx].child_bones.has(i)) {
				// Add the child node.
				bonesptr[parent_bone_idx].child_bones.push_back(i);
			} else {
				ERR_PRINT("Skeleton3D parenthood graph is cyclic");
			}
		} else {
			parentless_bones.push_back(i);
		}
	}

	concatenated_bone_names = StringName();

	_update_bones_nested_set();

	process_order_dirty = false;

	const_cast<Skeleton3D *>(this)->emit_signal("bone_list_changed");
}

void Skeleton3D::_update_bone_names() const {
	String names;
	for (uint32_t i = 0; i < bones.size(); i++) {
		if (i > 0) {
			names += ",";
		}
		names += bones[i].name;
	}
	concatenated_bone_names = StringName(names);
}

StringName Skeleton3D::get_concatenated_bone_names() const {
	if (concatenated_bone_names == StringName()) {
		_update_bone_names();
	}
	return concatenated_bone_names;
}

#if !defined(DISABLE_DEPRECATED) && !defined(PHYSICS_3D_DISABLED)
void Skeleton3D::setup_simulator() {
	if (simulator && simulator->get_parent() == this) {
		remove_child(simulator);
		simulator->queue_free();
	}
	PhysicalBoneSimulator3D *sim = memnew(PhysicalBoneSimulator3D);
	simulator = sim;
	sim->is_compat = true;
	sim->set_active(false); // Don't run unneeded process.
	add_child(simulator, false, INTERNAL_MODE_BACK);
	set_animate_physical_bones(animate_physical_bones);
}
#endif // _DISABLE_DEPRECATED && PHYSICS_3D_DISABLED

void Skeleton3D::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			_process_changed();
#if !defined(DISABLE_DEPRECATED) && !defined(PHYSICS_3D_DISABLED)
			setup_simulator();
#endif // _DISABLE_DEPRECATED && PHYSICS_3D_DISABLED
		} break;
		case NOTIFICATION_POST_ENTER_TREE: {
			_make_dirty();
			_make_modifiers_dirty();
			force_update_all_dirty_bones();
			update_flags |= UPDATE_FLAG_POSE;
			_notification(NOTIFICATION_UPDATE_SKELETON);
		} break;
#ifdef TOOLS_ENABLED
		case NOTIFICATION_EDITOR_PRE_SAVE: {
			saving = true;
		} break;
		case NOTIFICATION_EDITOR_POST_SAVE: {
			saving = false;
		} break;
#endif // TOOLS_ENABLED
		case NOTIFICATION_UPDATE_SKELETON: {
			GodotProfileZone("Skeleton3D::update_skeleton");
			RuntimeProfileZone(RuntimeProfiler::SUB_SCENE_TREE_SKELETON_UPDATE);
			if (gdr_gpu_animation_active && !rest_dirty && !show_rest_only && modifiers.is_empty() && !modifiers_dirty &&
					(update_flags & UPDATE_FLAG_MODIFIER) == 0 && !updating && !modifier_updating &&
					!has_connections_fast(SceneStringName(pose_updated))) {
				// GPU animation already wrote the skeleton atlas this frame;
				// CPU poses were only computed for BoneAttachment chains.
				// MeshStorage::gdr_animation_evaluate_batch() marks the
				// renderer skeleton GPU-owned in the same batch.
				dirty = false;
				pose_precomputed = false;
				update_flags = UPDATE_FLAG_NONE;
				updating = true;
				if (!bone_attachments.is_empty() || has_connections_fast(SceneStringName(skeleton_updated))) {
					GodotProfileZone("Skeleton3D::emit_updated");
					RuntimeProfileZone(RuntimeProfiler::SUB_SKELETON_EMIT_UPDATED);
					_emit_skeleton_updated();
				}
				updating = false;
				break;
			}
			if (gdr_gpu_animation_active) {
				gdr_gpu_animation_active = false;
			} else {
				// Legacy CPU/fallback update: suspend engine batch drawing and
				// restore the original MeshInstance3D draws. Keep the cached
				// registration so returning to VAT does not rebuild topology.
				BoneVatBatch::deactivate_skeleton(this);
			}
			if (gdr_attachment_props_gpu_registered) {
				_gdr_unregister_attachment_props();
			}
			// Update bone transforms to apply unprocessed poses.
			{
				GodotProfileZone("Skeleton3D::global_pose");
				RuntimeProfileZone(RuntimeProfiler::SUB_SKELETON_GLOBAL_POSE);
				force_update_all_dirty_bones();
			}

			updating = true;

			Bone *bonesptr = bones.ptr();
			int len = bones.size();

			LocalVector<bool> bone_global_pose_dirty_backup;

			// Process modifiers.

			LocalVector<float> pose_soa_backup;
			LocalVector<float> local_affine_soa_backup;
			LocalVector<float> global_affine_soa_backup;
			LocalVector<uint8_t> local_affine_dirty_backup;
			_find_modifiers();
			if (!modifiers.is_empty()) {
				GodotProfileZone("Skeleton3D::modifiers");
				RuntimeProfileZone(RuntimeProfiler::SUB_SKELETON_MODIFIERS);
				// Store unmodified poses/affines and dirty flags.
				pose_soa_backup = pose_soa;
				local_affine_soa_backup = local_affine_soa;
				global_affine_soa_backup = global_affine_soa;
				local_affine_dirty_backup = bone_local_affine_dirty;
				bone_global_pose_dirty_backup = bone_global_pose_dirty;

				if (update_flags & UPDATE_FLAG_MODIFIER) {
					_process_modifiers();
				}
			}

			// Abort if pose is not changed.
			if (!(update_flags & UPDATE_FLAG_POSE)) {
				updating = false;
				update_flags = UPDATE_FLAG_NONE;
				return;
			}

			{
				GodotProfileZone("Skeleton3D::emit_updated");
				RuntimeProfileZone(RuntimeProfiler::SUB_SKELETON_EMIT_UPDATED);
				_emit_skeleton_updated();
			}

			// Update skins.
			RenderingServer *rs = RenderingServer::get_singleton();
			// Adjacent bindings sharing (skeleton RID, Skin) write byte-identical bone
			// transforms — every mesh instance of one rig registers its own binding
			// against the same skeleton, so a rig with N meshes otherwise writes its
			// skeleton N times per frame (Plan A Phase 1.4). Bindings of one rig are
			// registered consecutively, so a one-entry cache removes most duplicates;
			// a binding whose skin or skeleton differs always writes.
			RID last_written_skeleton;
			const Skin *last_written_skin = nullptr;
			// Shared scratch buffers: all skeleton updates run back-to-back on the
			// main thread, so reusing one hot L1-resident buffer is both smaller
			// (avoids ~1 KB per skeleton retained heap) and cache-friendlier than
			// per-skeleton arrays.
			static thread_local Vector<Transform3D> skin_write_transforms;
			static thread_local LocalVector<float> skin_write_soa;
			static thread_local LocalVector<float> skin_write_gather;
			GodotProfileZone("Skeleton3D::skin_write");
			RuntimeProfileZone(RuntimeProfiler::SUB_SKELETON_SKIN_WRITE);
			for (SkinReference *E : skin_bindings) {
				const Skin *skin = E->skin.operator->();
				RID skeleton = E->skeleton;
				uint32_t bind_count = skin->get_bind_count();

				if (E->bind_count != bind_count) {
					RS::get_singleton()->skeleton_allocate_data(skeleton, bind_count);
					E->bind_count = bind_count;
					E->skin_bone_indices.resize(bind_count);
					E->skin_bone_indices_ptrs = E->skin_bone_indices.ptrw();
				}

				if (E->skeleton_version != version) {
					bool identity_bind = bind_count <= (uint32_t)len;
					for (uint32_t i = 0; i < bind_count; i++) {
						StringName bind_name = skin->get_bind_name(i);

						if (bind_name != StringName()) {
							// Bind name used, use this.
							bool found = false;
							for (int j = 0; j < len; j++) {
								if (bonesptr[j].name == bind_name) {
									E->skin_bone_indices_ptrs[i] = j;
									found = true;
									break;
								}
							}

							if (!found) {
								ERR_PRINT("Skin bind #" + itos(i) + " contains named bind '" + String(bind_name) + "' but Skeleton3D has no bone by that name.");
								E->skin_bone_indices_ptrs[i] = 0;
							}
						} else if (skin->get_bind_bone(i) >= 0) {
							int bind_index = skin->get_bind_bone(i);
							if (bind_index >= len) {
								ERR_PRINT("Skin bind #" + itos(i) + " contains bone index bind: " + itos(bind_index) + " , which is greater than the skeleton bone count: " + itos(len) + ".");
								E->skin_bone_indices_ptrs[i] = 0;
							} else {
								E->skin_bone_indices_ptrs[i] = bind_index;
							}
						} else {
							ERR_PRINT("Skin bind #" + itos(i) + " does not contain a name nor a bone index.");
							E->skin_bone_indices_ptrs[i] = 0;
						}
						if (E->skin_bone_indices_ptrs[i] != i) {
							identity_bind = false;
						}
					}

					E->skin_identity_bind = identity_bind;
					E->skeleton_version = version;
				}

				if (skeleton == last_written_skeleton && skin == last_written_skin) {
					continue;
				}

				const bool any_skin_scaled = skin_scaled_bone_count > 0;
				bool wrote_batch = false;
				if (bind_count > 0 && !any_skin_scaled) {
					const uint32_t bcount = bind_count;
					GPI::TransformBatchView a_view;
					bool all_valid = true;
					if (E->skin_identity_bind) {
						// Global affine SoA is component-major with stride pose_capacity,
						// and bind bone i reads bone i, so each component is contiguous
						// for the first bind_count bones.
						const float *gb = global_affine_soa.ptr();
						const uint32_t stride = pose_capacity;
						a_view.m00 = { gb + AFF_M00 * stride, 1 };
						a_view.m01 = { gb + AFF_M01 * stride, 1 };
						a_view.m02 = { gb + AFF_M02 * stride, 1 };
						a_view.tx = { gb + AFF_TX * stride, 1 };
						a_view.m10 = { gb + AFF_M10 * stride, 1 };
						a_view.m11 = { gb + AFF_M11 * stride, 1 };
						a_view.m12 = { gb + AFF_M12 * stride, 1 };
						a_view.ty = { gb + AFF_TY * stride, 1 };
						a_view.m20 = { gb + AFF_M20 * stride, 1 };
						a_view.m21 = { gb + AFF_M21 * stride, 1 };
						a_view.m22 = { gb + AFF_M22 * stride, 1 };
						a_view.tz = { gb + AFF_TZ * stride, 1 };
					} else {
						skin_write_gather.resize((uint64_t)AFF_COMPONENT_COUNT * bcount);
						float *gather = skin_write_gather.ptr();
						const uint32_t *indices = E->skin_bone_indices_ptrs;
						for (uint32_t i = 0; i < bcount; i++) {
							const uint32_t bone_index = indices[i];
							if (unlikely(bone_index >= (uint32_t)len)) {
								all_valid = false;
								break;
							}
							const float *gb = global_affine_soa.ptr();
							const uint32_t stride = pose_capacity;
							gather[0 * bcount + i] = gb[AFF_M00 * stride + bone_index];
							gather[1 * bcount + i] = gb[AFF_M01 * stride + bone_index];
							gather[2 * bcount + i] = gb[AFF_M02 * stride + bone_index];
							gather[3 * bcount + i] = gb[AFF_TX * stride + bone_index];
							gather[4 * bcount + i] = gb[AFF_M10 * stride + bone_index];
							gather[5 * bcount + i] = gb[AFF_M11 * stride + bone_index];
							gather[6 * bcount + i] = gb[AFF_M12 * stride + bone_index];
							gather[7 * bcount + i] = gb[AFF_TY * stride + bone_index];
							gather[8 * bcount + i] = gb[AFF_M20 * stride + bone_index];
							gather[9 * bcount + i] = gb[AFF_M21 * stride + bone_index];
							gather[10 * bcount + i] = gb[AFF_M22 * stride + bone_index];
							gather[11 * bcount + i] = gb[AFF_TZ * stride + bone_index];
						}
						if (all_valid) {
							a_view.m00 = { gather + 0 * bcount, 1 };
							a_view.m01 = { gather + 1 * bcount, 1 };
							a_view.m02 = { gather + 2 * bcount, 1 };
							a_view.tx = { gather + 3 * bcount, 1 };
							a_view.m10 = { gather + 4 * bcount, 1 };
							a_view.m11 = { gather + 5 * bcount, 1 };
							a_view.m12 = { gather + 6 * bcount, 1 };
							a_view.ty = { gather + 7 * bcount, 1 };
							a_view.m20 = { gather + 8 * bcount, 1 };
							a_view.m21 = { gather + 9 * bcount, 1 };
							a_view.m22 = { gather + 10 * bcount, 1 };
							a_view.tz = { gather + 11 * bcount, 1 };
						}
					}
					if (likely(all_valid)) {
						GPI::TransformBatchView b_view;
						b_view.m00 = { skin->get_bind_pose_soa_ptr(Skin::BIND_M00), 1 };
						b_view.m01 = { skin->get_bind_pose_soa_ptr(Skin::BIND_M01), 1 };
						b_view.m02 = { skin->get_bind_pose_soa_ptr(Skin::BIND_M02), 1 };
						b_view.tx = { skin->get_bind_pose_soa_ptr(Skin::BIND_TX), 1 };
						b_view.m10 = { skin->get_bind_pose_soa_ptr(Skin::BIND_M10), 1 };
						b_view.m11 = { skin->get_bind_pose_soa_ptr(Skin::BIND_M11), 1 };
						b_view.m12 = { skin->get_bind_pose_soa_ptr(Skin::BIND_M12), 1 };
						b_view.ty = { skin->get_bind_pose_soa_ptr(Skin::BIND_TY), 1 };
						b_view.m20 = { skin->get_bind_pose_soa_ptr(Skin::BIND_M20), 1 };
						b_view.m21 = { skin->get_bind_pose_soa_ptr(Skin::BIND_M21), 1 };
						b_view.m22 = { skin->get_bind_pose_soa_ptr(Skin::BIND_M22), 1 };
						b_view.tz = { skin->get_bind_pose_soa_ptr(Skin::BIND_TZ), 1 };

						skin_write_soa.resize((uint64_t)AFF_COMPONENT_COUNT * bcount);
						float *out = skin_write_soa.ptr();
						GPI::TransformBatchWriter out_view;
						out_view.m00 = { out + 0 * bcount, 1 };
						out_view.m01 = { out + 1 * bcount, 1 };
						out_view.m02 = { out + 2 * bcount, 1 };
						out_view.tx = { out + 3 * bcount, 1 };
						out_view.m10 = { out + 4 * bcount, 1 };
						out_view.m11 = { out + 5 * bcount, 1 };
						out_view.m12 = { out + 6 * bcount, 1 };
						out_view.ty = { out + 7 * bcount, 1 };
						out_view.m20 = { out + 8 * bcount, 1 };
						out_view.m21 = { out + 9 * bcount, 1 };
						out_view.m22 = { out + 10 * bcount, 1 };
						out_view.tz = { out + 11 * bcount, 1 };

						GPI::compose_affines(a_view, b_view, out_view, bcount);

						skin_write_transforms.resize(bcount);
						Transform3D *dst = skin_write_transforms.ptrw();
						for (uint32_t i = 0; i < bcount; i++) {
							Transform3D &t = dst[i];
							t.basis.rows[0][0] = out[0 * bcount + i];
							t.basis.rows[0][1] = out[1 * bcount + i];
							t.basis.rows[0][2] = out[2 * bcount + i];
							t.origin.x = out[3 * bcount + i];
							t.basis.rows[1][0] = out[4 * bcount + i];
							t.basis.rows[1][1] = out[5 * bcount + i];
							t.basis.rows[1][2] = out[6 * bcount + i];
							t.origin.y = out[7 * bcount + i];
							t.basis.rows[2][0] = out[8 * bcount + i];
							t.basis.rows[2][1] = out[9 * bcount + i];
							t.basis.rows[2][2] = out[10 * bcount + i];
							t.origin.z = out[11 * bcount + i];
						}
						if (bone_batch_upload) {
							rs->skeleton_bone_set_transforms(skeleton, skin_write_transforms);
						} else {
							for (uint32_t i = 0; i < bcount; i++) {
								rs->skeleton_bone_set_transform(skeleton, i, dst[i]);
							}
						}
						wrote_batch = true;
					}
				}

				if (!wrote_batch) {
					if (bone_batch_upload) {
						skin_write_transforms.resize(bind_count);
						Transform3D *dst = skin_write_transforms.ptrw();
						bool all_valid = true;
						for (uint32_t i = 0; i < bind_count; i++) {
							uint32_t bone_index = E->skin_bone_indices_ptrs[i];
							if (unlikely(bone_index >= (uint32_t)len)) {
								all_valid = false;
								break;
							}
							Transform3D bind_pose_transform = skin->get_bind_pose(i);
							if (unlikely(any_skin_scaled) && bonesptr[bone_index].is_skin_scaled) {
								bind_pose_transform = bind_pose_transform.scaled(bonesptr[bone_index].skin_scale);
							}
							dst[i] = _skeleton_compose_affine(_get_global_affine(bone_index), bind_pose_transform);
						}
						if (likely(all_valid)) {
							rs->skeleton_bone_set_transforms(skeleton, skin_write_transforms);
						} else {
							for (uint32_t i = 0; i < bind_count; i++) {
								uint32_t bone_index = E->skin_bone_indices_ptrs[i];
								ERR_CONTINUE(bone_index >= (uint32_t)len);
								Transform3D bind_pose_transform = skin->get_bind_pose(i);
								if (unlikely(any_skin_scaled) && bonesptr[bone_index].is_skin_scaled) {
									bind_pose_transform = bind_pose_transform.scaled(bonesptr[bone_index].skin_scale);
								}
								rs->skeleton_bone_set_transform(skeleton, i, _skeleton_compose_affine(_get_global_affine(bone_index), bind_pose_transform));
							}
						}
					} else {
						for (uint32_t i = 0; i < bind_count; i++) {
							uint32_t bone_index = E->skin_bone_indices_ptrs[i];
							ERR_CONTINUE(bone_index >= (uint32_t)len);
							Transform3D bind_pose_transform = skin->get_bind_pose(i);
							if (unlikely(any_skin_scaled) && bonesptr[bone_index].is_skin_scaled) {
								bind_pose_transform = bind_pose_transform.scaled(bonesptr[bone_index].skin_scale);
							}
							rs->skeleton_bone_set_transform(skeleton, i, _skeleton_compose_affine(_get_global_affine(bone_index), bind_pose_transform));
						}
					}
				}
				last_written_skeleton = skeleton;
				last_written_skin = skin;
			}

			if (!modifiers.is_empty()) {
				// Restore unmodified bone poses.
				pose_soa = std::move(pose_soa_backup);
				local_affine_soa = std::move(local_affine_soa_backup);
				global_affine_soa = std::move(global_affine_soa_backup);
				bone_local_affine_dirty = std::move(local_affine_dirty_backup);
				// Restore dirty flags for global bone poses.
				bone_global_pose_dirty = bone_global_pose_dirty_backup;
			}

			updating = false;
			update_flags = UPDATE_FLAG_NONE;
		} break;
		case NOTIFICATION_INTERNAL_PROCESS: {
			advance(get_process_delta_time());
		} break;
		case NOTIFICATION_INTERNAL_PHYSICS_PROCESS: {
			advance(get_physics_process_delta_time());
		} break;
		case NOTIFICATION_EXIT_TREE: {
			if (bonevat_passive_player != nullptr) {
				AnimationPlayer::wake_passive_vat_for_skeleton(this);
			}
			BoneVatBatch::unregister_skeleton(this);
			if (gdr_attachment_props_gpu_registered) {
				_gdr_unregister_attachment_props();
			}
		} break;
		case NOTIFICATION_TRANSFORM_CHANGED: {
			BoneVatBatch::notify_skeleton_transform(this);
			if (gdr_attachment_props_gpu_registered) {
				_gdr_refresh_attachment_prop_transforms();
			}
		} break;
	}
}

void Skeleton3D::advance(double p_delta) {
	_find_modifiers();
	if (!modifiers.is_empty()) {
		update_delta += p_delta; // Accumulate delta for manual advance as it needs to process in deferred update.
		_update_deferred(UPDATE_FLAG_MODIFIER);
	}
}

void Skeleton3D::set_modifier_callback_mode_process(Skeleton3D::ModifierCallbackModeProcess p_mode) {
	if (modifier_callback_mode_process == p_mode) {
		return;
	}
	modifier_callback_mode_process = p_mode;
	_process_changed();
}

Skeleton3D::ModifierCallbackModeProcess Skeleton3D::get_modifier_callback_mode_process() const {
	return modifier_callback_mode_process;
}

void Skeleton3D::_process_changed() {
	if (modifier_callback_mode_process == MODIFIER_CALLBACK_MODE_PROCESS_IDLE) {
		set_process_internal(true);
		set_physics_process_internal(false);
	} else if (modifier_callback_mode_process == MODIFIER_CALLBACK_MODE_PROCESS_PHYSICS) {
		set_process_internal(false);
		set_physics_process_internal(true);
	} else {
		set_process_internal(false);
		set_physics_process_internal(false);
	}
}

void Skeleton3D::_make_modifiers_dirty() {
	modifiers_dirty = true;
	_gdr_invalidate_gpu_anim_structure();
	_update_deferred(UPDATE_FLAG_MODIFIER);
}

void Skeleton3D::_update_bones_nested_set() const {
	nested_set_offset_to_bone_index.resize(bones.size());
	bone_global_pose_dirty.resize(bones.size());
	_make_bone_global_poses_dirty();

	int offset = 0;
	for (int bone : parentless_bones) {
		offset += _update_bone_nested_set(bone, offset);
	}
}

int Skeleton3D::_update_bone_nested_set(int p_bone, int p_offset) const {
	Bone &bone = bones[p_bone];
	int offset = p_offset + 1;
	int span = 1;

	for (int child_bone : bone.child_bones) {
		int subspan = _update_bone_nested_set(child_bone, offset);
		offset += subspan;
		span += subspan;
	}

	nested_set_offset_to_bone_index[p_offset] = p_bone;
	bone_nested_offsets[p_bone] = p_offset;
	bone_nested_spans[p_bone] = span;

	return span;
}

void Skeleton3D::_make_bone_global_poses_dirty() const {
	pose_precomputed = false;
	for (uint32_t i = 0; i < bone_global_pose_dirty.size(); i++) {
		bone_global_pose_dirty[i] = true;
	}
}

void Skeleton3D::_make_bone_global_pose_subtree_dirty(int p_bone) const {
	pose_precomputed = false;
	if (process_order_dirty) {
		return;
	}

	int span_offset = bone_nested_offsets[p_bone];
	// No need to make subtree dirty when bone is already dirty.
	if (bone_global_pose_dirty[span_offset]) {
		return;
	}

	// Make global poses of subtree dirty.
	int span_end = span_offset + bone_nested_spans[p_bone];
	for (int i = span_offset; i < span_end; i++) {
		bone_global_pose_dirty[i] = true;
	}
}

void Skeleton3D::_update_bone_global_pose(int p_bone) const {
	GodotProfileZone("Skeleton3D::_update_bone_global_pose");
	const int bone_size = bones.size();
	ERR_FAIL_INDEX(p_bone, bone_size);

	_update_process_order();

	// Global pose is already calculated.
	int nested_set_offset = bone_nested_offsets[p_bone];
	if (!bone_global_pose_dirty[nested_set_offset]) {
		return;
	}

	thread_local LocalVector<int> bone_list;
	bone_list.clear();
	Transform3D global_pose;

	// Create list of parent bones for which the global pose needs to be recalculated.
	for (int bone = p_bone; bone >= 0; bone = bone_parents[bone]) {
		int offset = bone_nested_offsets[bone];
		// Stop searching when global pose is not dirty.
		if (!bone_global_pose_dirty[offset]) {
			global_pose = _get_global_affine(bone);
			break;
		}

		bone_list.push_back(bone);
	}

	// Calculate global poses for all parent bones and the current bone.
	for (int i = bone_list.size() - 1; i >= 0; i--) {
		int bone_idx = bone_list[i];
		Bone &bone = bones[bone_idx];
		bool bone_enabled = bone_enabled_flags[bone_idx] && !show_rest_only;
		Transform3D bone_pose = bone_enabled ? get_bone_pose(bone_idx) : get_bone_rest(bone_idx);

		global_pose = _skeleton_compose_affine(global_pose, bone_pose);
#ifndef DISABLE_DEPRECATED
		if (bone.global_pose_override_amount >= CMP_EPSILON) {
			global_pose = global_pose.interpolate_with(bone.global_pose_override, bone.global_pose_override_amount);
		}
#endif // _DISABLE_DEPRECATED

		_set_global_affine(bone_idx, global_pose);
		bone_global_pose_dirty[bone_nested_offsets[bone_idx]] = false;
	}
}

Transform3D Skeleton3D::get_bone_global_pose(int p_bone) const {
	GodotProfileZone("Skeleton3D::get_bone_global_pose");
	const int bone_size = bones.size();
	ERR_FAIL_INDEX_V(p_bone, bone_size, Transform3D());
	// Fast path for the common case where process order and the requested
	// bone's global pose are already valid (for example GPU-animated
	// attachment chains computed in parallel before BoneAttachment updates).
	if (likely(!process_order_dirty && !bone_global_pose_dirty[bone_nested_offsets[p_bone]])) {
		return _get_global_affine(p_bone);
	}
	_update_bone_global_pose(p_bone);
	return _get_global_affine(p_bone);
}

void Skeleton3D::set_bone_global_pose(int p_bone, const Transform3D &p_pose) {
	const int bone_size = bones.size();
	ERR_FAIL_INDEX(p_bone, bone_size);

	Transform3D pt;
	if (bone_parents[p_bone] >= 0) {
		pt = get_bone_global_pose(bone_parents[p_bone]);
	}
	Transform3D t = pt.affine_inverse() * p_pose;
	set_bone_pose(p_bone, t);
}

void Skeleton3D::set_motion_scale(float p_motion_scale) {
	if (p_motion_scale <= 0) {
		motion_scale = 1;
		ERR_FAIL_MSG("Motion scale must be larger than 0.");
	}
	motion_scale = p_motion_scale;
}

float Skeleton3D::get_motion_scale() const {
	ERR_FAIL_COND_V(motion_scale <= 0, 1);
	return motion_scale;
}

// Skeleton creation api

uint64_t Skeleton3D::get_version() const {
	return version;
}

int Skeleton3D::add_bone(const String &p_name) {
	ERR_FAIL_COND_V_MSG(p_name.is_empty() || p_name.contains_char(':') || p_name.contains_char('/'), -1, vformat("Bone name cannot be empty or contain ':' or '/'.", p_name));
	ERR_FAIL_COND_V_MSG(name_to_bone_index.has(p_name), -1, vformat("Skeleton3D \"%s\" already has a bone with name \"%s\".", to_string(), p_name));

	Bone b;
	b.name = p_name;
	_ensure_pose_capacity(bones.size() + 1);
	bones.push_back(b);
	int new_idx = bones.size() - 1;
	_init_pose_slot(new_idx);
	name_to_bone_index.insert(p_name, new_idx);
	process_order_dirty = true;
	version++;
	rest_dirty = true;
	_gdr_invalidate_gpu_anim_structure();
	_make_dirty();
	update_gizmos();
	return new_idx;
}

int Skeleton3D::find_bone(const String &p_name) const {
	const int *bone_index_ptr = name_to_bone_index.getptr(p_name);
	return bone_index_ptr != nullptr ? *bone_index_ptr : -1;
}

String Skeleton3D::get_bone_name(int p_bone) const {
	const int bone_size = bones.size();
	ERR_FAIL_INDEX_V(p_bone, bone_size, "");
	return bones[p_bone].name;
}

void Skeleton3D::set_bone_name(int p_bone, const String &p_name) {
	const int bone_size = bones.size();
	ERR_FAIL_INDEX(p_bone, bone_size);

	const int *bone_index_ptr = name_to_bone_index.getptr(p_name);
	if (bone_index_ptr != nullptr) {
		ERR_FAIL_COND_MSG(*bone_index_ptr != p_bone, "Skeleton3D: '" + get_name() + "', bone name:  '" + p_name + "' already exists.");
		return; // No need to rename, the bone already has the given name.
	}

	name_to_bone_index.erase(bones[p_bone].name);
	bones[p_bone].name = p_name;
	name_to_bone_index.insert(p_name, p_bone);

	version++;
}

Variant Skeleton3D::get_bone_meta(int p_bone, const StringName &p_key) const {
	const int bone_size = bones.size();
	ERR_FAIL_INDEX_V(p_bone, bone_size, Variant());

	if (!bones[p_bone].metadata.has(p_key)) {
		return Variant();
	}
	return bones[p_bone].metadata[p_key];
}

TypedArray<StringName> Skeleton3D::_get_bone_meta_list_bind(int p_bone) const {
	const int bone_size = bones.size();
	ERR_FAIL_INDEX_V(p_bone, bone_size, TypedArray<StringName>());

	TypedArray<StringName> _metaret;
	for (const KeyValue<StringName, Variant> &K : bones[p_bone].metadata) {
		_metaret.push_back(K.key);
	}
	return _metaret;
}

void Skeleton3D::get_bone_meta_list(int p_bone, List<StringName> *p_list) const {
	const int bone_size = bones.size();
	ERR_FAIL_INDEX(p_bone, bone_size);

	for (const KeyValue<StringName, Variant> &K : bones[p_bone].metadata) {
		p_list->push_back(K.key);
	}
}

bool Skeleton3D::has_bone_meta(int p_bone, const StringName &p_key) const {
	const int bone_size = bones.size();
	ERR_FAIL_INDEX_V(p_bone, bone_size, false);

	return bones[p_bone].metadata.has(p_key);
}

void Skeleton3D::set_bone_meta(int p_bone, const StringName &p_key, const Variant &p_value) {
	const int bone_size = bones.size();
	ERR_FAIL_INDEX(p_bone, bone_size);

	if (p_value.get_type() == Variant::NIL) {
		if (bones[p_bone].metadata.has(p_key)) {
			bones[p_bone].metadata.erase(p_key);
		}
		return;
	}

	bones[p_bone].metadata.insert(p_key, p_value, false);
}

bool Skeleton3D::is_bone_parent_of(int p_bone, int p_parent_bone_id) const {
	int parent_of_bone = get_bone_parent(p_bone);

	if (-1 == parent_of_bone) {
		return false;
	}

	if (parent_of_bone == p_parent_bone_id) {
		return true;
	}

	return is_bone_parent_of(parent_of_bone, p_parent_bone_id);
}

int Skeleton3D::get_bone_count() const {
	return bones.size();
}

void Skeleton3D::set_bone_parent(int p_bone, int p_parent) {
	const int bone_size = bones.size();
	ERR_FAIL_INDEX(p_bone, bone_size);
	ERR_FAIL_COND(p_parent != -1 && (p_parent < 0));
	ERR_FAIL_COND(p_bone == p_parent);

	bone_parents[p_bone] = p_parent;
	process_order_dirty = true;
	rest_dirty = true;
	_gdr_invalidate_gpu_anim_structure();
	_make_dirty();
}

void Skeleton3D::unparent_bone_and_rest(int p_bone) {
	const int bone_size = bones.size();
	ERR_FAIL_INDEX(p_bone, bone_size);

	_update_process_order();

	int parent = bone_parents[p_bone];
	while (parent >= 0) {
		bones[p_bone].rest = bones[parent].rest * bones[p_bone].rest;
		parent = bone_parents[parent];
	}

	bone_parents[p_bone] = -1;
	process_order_dirty = true;

	rest_dirty = true;
	_gdr_invalidate_gpu_anim_structure();
	_make_dirty();
}

int Skeleton3D::get_bone_parent(int p_bone) const {
	const int bone_size = bones.size();
	ERR_FAIL_INDEX_V(p_bone, bone_size, -1);
	if (process_order_dirty) {
		_update_process_order();
	}
	return bone_parents[p_bone];
}

Vector<int> Skeleton3D::get_bone_children(int p_bone) const {
	const int bone_size = bones.size();
	ERR_FAIL_INDEX_V(p_bone, bone_size, Vector<int>());
	if (process_order_dirty) {
		_update_process_order();
	}
	return bones[p_bone].child_bones;
}

Vector<int> Skeleton3D::get_parentless_bones() const {
	if (process_order_dirty) {
		_update_process_order();
	}
	return parentless_bones;
}

void Skeleton3D::set_bone_rest(int p_bone, const Transform3D &p_rest) {
	const int bone_size = bones.size();
	ERR_FAIL_INDEX(p_bone, bone_size);

	bones[p_bone].rest = p_rest;
	rest_dirty = true;
	_gdr_invalidate_gpu_anim_structure();
	_make_dirty();
	_make_bone_global_pose_subtree_dirty(p_bone);
}
Transform3D Skeleton3D::get_bone_rest(int p_bone) const {
	const int bone_size = bones.size();
	ERR_FAIL_INDEX_V(p_bone, bone_size, Transform3D());

	return bones[p_bone].rest;
}
Transform3D Skeleton3D::get_bone_global_rest(int p_bone) const {
	const int bone_size = bones.size();
	ERR_FAIL_INDEX_V(p_bone, bone_size, Transform3D());
	if (rest_dirty) {
		_force_update_all_bone_transforms();
	}
	return bones[p_bone].global_rest;
}

void Skeleton3D::set_bone_enabled(int p_bone, bool p_enabled) {
	const int bone_size = bones.size();
	ERR_FAIL_INDEX(p_bone, bone_size);

	const bool was_enabled = bone_enabled_flags[p_bone] != 0;
	if (was_enabled != p_enabled) {
		if (p_enabled) {
			if (disabled_bone_count > 0) {
				disabled_bone_count--;
			}
		} else {
			disabled_bone_count++;
		}
		bone_enabled_flags[p_bone] = p_enabled ? 1 : 0;
		_gdr_invalidate_gpu_anim_structure();
	}
	emit_signal(SceneStringName(bone_enabled_changed), p_bone);
	_make_dirty();
	_make_bone_global_pose_subtree_dirty(p_bone);
}

bool Skeleton3D::is_bone_enabled(int p_bone) const {
	const int bone_size = bones.size();
	ERR_FAIL_INDEX_V(p_bone, bone_size, false);
	return bone_enabled_flags[p_bone] != 0;
}

void Skeleton3D::set_show_rest_only(bool p_enabled) {
	show_rest_only = p_enabled;
	_gdr_invalidate_gpu_anim_structure();
	emit_signal(SceneStringName(show_rest_only_changed));
	_make_dirty();
	_make_bone_global_poses_dirty();
}

bool Skeleton3D::is_show_rest_only() const {
	return show_rest_only;
}

void Skeleton3D::clear_bones() {
	bones.clear();
	pose_soa.clear();
	local_affine_soa.clear();
	global_affine_soa.clear();
	bone_local_affine_dirty.clear();
	bone_parents.clear();
	bone_enabled_flags.clear();
	bone_nested_offsets.clear();
	bone_nested_spans.clear();
	pose_capacity = 0;
	disabled_bone_count = 0;
	skin_scaled_bone_count = 0;
	global_pose_override_active = 0;
	name_to_bone_index.clear();

	// All these structures contain references to now invalid bone indices.
	skin_bindings.clear();
	bone_global_pose_dirty.clear();
	parentless_bones.clear();
	nested_set_offset_to_bone_index.clear();

	process_order_dirty = true;
	version++;
	_gdr_invalidate_gpu_anim_structure();
	_make_dirty();
}

// Posing api

void Skeleton3D::set_bone_pose(int p_bone, const Transform3D &p_pose) {
	const int bone_size = bones.size();
	ERR_FAIL_INDEX(p_bone, bone_size);
	if (modifier_updating) {
		bones[p_bone].modifier_applied = true;
		bones[p_bone].modifier_pose_cache = _get_local_affine_raw(p_bone);
	}
	const Vector3 pos = p_pose.origin;
	const Quaternion rot = p_pose.basis.get_rotation_quaternion();
	const Vector3 scl = p_pose.basis.get_scale();
	_pose_ref(POSE_PX, p_bone) = pos.x;
	_pose_ref(POSE_PY, p_bone) = pos.y;
	_pose_ref(POSE_PZ, p_bone) = pos.z;
	_pose_ref(POSE_QX, p_bone) = rot.x;
	_pose_ref(POSE_QY, p_bone) = rot.y;
	_pose_ref(POSE_QZ, p_bone) = rot.z;
	_pose_ref(POSE_QW, p_bone) = rot.w;
	_pose_ref(POSE_SX, p_bone) = scl.x;
	_pose_ref(POSE_SY, p_bone) = scl.y;
	_pose_ref(POSE_SZ, p_bone) = scl.z;
	bone_local_affine_dirty[p_bone] = 1;
	if (is_inside_tree()) {
		_make_dirty();
		_make_bone_global_pose_subtree_dirty(p_bone);
	}
}

void Skeleton3D::set_bone_pose_position(int p_bone, const Vector3 &p_position) {
	const int bone_size = bones.size();
	ERR_FAIL_INDEX(p_bone, bone_size);
	if (modifier_updating) {
		bones[p_bone].modifier_applied = true;
		bones[p_bone].modifier_pose_cache = _get_local_affine_raw(p_bone);
	}
	_pose_ref(POSE_PX, p_bone) = p_position.x;
	_pose_ref(POSE_PY, p_bone) = p_position.y;
	_pose_ref(POSE_PZ, p_bone) = p_position.z;
	bone_local_affine_dirty[p_bone] = 1;
	if (is_inside_tree()) {
		_make_dirty();
		_make_bone_global_pose_subtree_dirty(p_bone);
	}
}
void Skeleton3D::set_bone_pose_rotation(int p_bone, const Quaternion &p_rotation) {
	const int bone_size = bones.size();
	ERR_FAIL_INDEX(p_bone, bone_size);
	if (modifier_updating) {
		bones[p_bone].modifier_applied = true;
		bones[p_bone].modifier_pose_cache = _get_local_affine_raw(p_bone);
	}
	_pose_ref(POSE_QX, p_bone) = p_rotation.x;
	_pose_ref(POSE_QY, p_bone) = p_rotation.y;
	_pose_ref(POSE_QZ, p_bone) = p_rotation.z;
	_pose_ref(POSE_QW, p_bone) = p_rotation.w;
	bone_local_affine_dirty[p_bone] = 1;
	if (is_inside_tree()) {
		_make_dirty();
		_make_bone_global_pose_subtree_dirty(p_bone);
	}
}
void Skeleton3D::set_bone_pose_scale(int p_bone, const Vector3 &p_scale) {
	const int bone_size = bones.size();
	ERR_FAIL_INDEX(p_bone, bone_size);
	if (modifier_updating) {
		bones[p_bone].modifier_applied = true;
		bones[p_bone].modifier_pose_cache = _get_local_affine_raw(p_bone);
	}
	_pose_ref(POSE_SX, p_bone) = p_scale.x;
	_pose_ref(POSE_SY, p_bone) = p_scale.y;
	_pose_ref(POSE_SZ, p_bone) = p_scale.z;
	bone_local_affine_dirty[p_bone] = 1;
	if (is_inside_tree()) {
		_make_dirty();
		_make_bone_global_pose_subtree_dirty(p_bone);
	}
}

void Skeleton3D::set_bone_pose_components(int p_bone, const Vector3 &p_position, const Quaternion &p_rotation, const Vector3 &p_scale, bool p_position_used, bool p_rotation_used, bool p_scale_used) {
	const int bone_size = bones.size();
	ERR_FAIL_INDEX(p_bone, bone_size);
	if (!p_position_used && !p_rotation_used && !p_scale_used) {
		return;
	}
	if (modifier_updating) {
		bones[p_bone].modifier_applied = true;
		bones[p_bone].modifier_pose_cache = _get_local_affine_raw(p_bone);
	}
	if (p_position_used) {
		_pose_ref(POSE_PX, p_bone) = p_position.x;
		_pose_ref(POSE_PY, p_bone) = p_position.y;
		_pose_ref(POSE_PZ, p_bone) = p_position.z;
	}
	if (p_rotation_used) {
		_pose_ref(POSE_QX, p_bone) = p_rotation.x;
		_pose_ref(POSE_QY, p_bone) = p_rotation.y;
		_pose_ref(POSE_QZ, p_bone) = p_rotation.z;
		_pose_ref(POSE_QW, p_bone) = p_rotation.w;
	}
	if (p_scale_used) {
		_pose_ref(POSE_SX, p_bone) = p_scale.x;
		_pose_ref(POSE_SY, p_bone) = p_scale.y;
		_pose_ref(POSE_SZ, p_bone) = p_scale.z;
	}
	bone_local_affine_dirty[p_bone] = 1;
	if (is_inside_tree()) {
		_make_dirty();
		_make_bone_global_pose_subtree_dirty(p_bone);
	}
}

void Skeleton3D::apply_bone_pose_updates(const BonePoseUpdate *p_updates, uint32_t p_count) {
	if (p_count == 0) {
		return;
	}
	if (!gdr_gpu_animation_pending && gdr_gpu_animation_active) {
		gdr_gpu_animation_active = false;
	}
	if (!gdr_gpu_animation_pending && !gdr_gpu_animation_active && gdr_cpu_pose_frames < 4) {
		gdr_cpu_pose_frames++;
	}
	const int bone_size = bones.size();
	const bool in_tree = is_inside_tree();
	// GPU animation queues only attachment-chain updates; the parallel chain
	// global pass computes their global affines directly and clears the dirty
	// flags, so marking each updated bone's subtree dirty is redundant.
	const bool gpu_chain_only = gdr_gpu_animation_pending;
	if (in_tree) {
		_make_dirty();
	}
	for (uint32_t i = 0; i < p_count; i++) {
		const BonePoseUpdate &u = p_updates[i];
		const int p_bone = u.bone;
		if (unlikely(p_bone < 0 || p_bone >= bone_size)) {
			ERR_FAIL_INDEX(p_bone, bone_size);
			continue;
		}
		if (u.components_mask == 0) {
			continue;
		}
		if (unlikely(modifier_updating)) {
			bones[p_bone].modifier_applied = true;
			bones[p_bone].modifier_pose_cache = _get_local_affine_raw(p_bone);
		}
		if (u.components_mask & 1) {
			_pose_ref(POSE_PX, p_bone) = u.position.x;
			_pose_ref(POSE_PY, p_bone) = u.position.y;
			_pose_ref(POSE_PZ, p_bone) = u.position.z;
		}
		if (u.components_mask & 2) {
			_pose_ref(POSE_QX, p_bone) = u.rotation.x;
			_pose_ref(POSE_QY, p_bone) = u.rotation.y;
			_pose_ref(POSE_QZ, p_bone) = u.rotation.z;
			_pose_ref(POSE_QW, p_bone) = u.rotation.w;
		}
		if (u.components_mask & 4) {
			_pose_ref(POSE_SX, p_bone) = u.scale.x;
			_pose_ref(POSE_SY, p_bone) = u.scale.y;
			_pose_ref(POSE_SZ, p_bone) = u.scale.z;
		}
		bone_local_affine_dirty[p_bone] = 1;
		if (in_tree && !gpu_chain_only) {
			_make_bone_global_pose_subtree_dirty(p_bone);
		}
	}
}

Vector3 Skeleton3D::get_bone_pose_position(int p_bone) const {
	const int bone_size = bones.size();
	ERR_FAIL_INDEX_V(p_bone, bone_size, Vector3());
	return Vector3(_pose_get(POSE_PX, p_bone), _pose_get(POSE_PY, p_bone), _pose_get(POSE_PZ, p_bone));
}

Quaternion Skeleton3D::get_bone_pose_rotation(int p_bone) const {
	const int bone_size = bones.size();
	ERR_FAIL_INDEX_V(p_bone, bone_size, Quaternion());
	Quaternion q;
	q.x = _pose_get(POSE_QX, p_bone);
	q.y = _pose_get(POSE_QY, p_bone);
	q.z = _pose_get(POSE_QZ, p_bone);
	q.w = _pose_get(POSE_QW, p_bone);
	return q;
}

Vector3 Skeleton3D::get_bone_pose_scale(int p_bone) const {
	const int bone_size = bones.size();
	ERR_FAIL_INDEX_V(p_bone, bone_size, Vector3());
	return Vector3(_pose_get(POSE_SX, p_bone), _pose_get(POSE_SY, p_bone), _pose_get(POSE_SZ, p_bone));
}

void Skeleton3D::set_bone_skin_scale(int p_bone, const Vector3 &p_skin_scale) {
	const int bone_size = bones.size();
	ERR_FAIL_INDEX(p_bone, bone_size);
	const bool was_scaled = bones[p_bone].is_skin_scaled;
	bones[p_bone].skin_scale = p_skin_scale;
	bones[p_bone].is_skin_scaled = !bones[p_bone].skin_scale.is_equal_approx(DEFAULT_SKIN_SCALE);
	if (was_scaled != bones[p_bone].is_skin_scaled) {
		if (bones[p_bone].is_skin_scaled) {
			skin_scaled_bone_count++;
		} else {
			skin_scaled_bone_count--;
		}
		_gdr_invalidate_gpu_anim_structure();
	}
	if (is_inside_tree()) {
		_make_dirty();
	}
}

Vector3 Skeleton3D::get_bone_skin_scale(int p_bone) const {
	const int bone_size = bones.size();
	ERR_FAIL_INDEX_V(p_bone, bone_size, Vector3());
	return bones[p_bone].skin_scale;
}

void Skeleton3D::reset_bone_pose(int p_bone, bool p_reset_bone_skin_scale) {
	const int bone_size = bones.size();
	ERR_FAIL_INDEX(p_bone, bone_size);
	set_bone_pose_position(p_bone, bones[p_bone].rest.origin);
	set_bone_pose_rotation(p_bone, bones[p_bone].rest.basis.get_rotation_quaternion());
	set_bone_pose_scale(p_bone, bones[p_bone].rest.basis.get_scale());
	if (!p_reset_bone_skin_scale) {
		return;
	}
	set_bone_skin_scale(p_bone, DEFAULT_SKIN_SCALE);
}

void Skeleton3D::reset_bone_poses(bool p_reset_bone_skin_scale) {
	for (uint32_t i = 0; i < bones.size(); i++) {
		reset_bone_pose(i, p_reset_bone_skin_scale);
	}
}

Transform3D Skeleton3D::get_bone_pose(int p_bone) const {
	const int bone_size = bones.size();
	ERR_FAIL_INDEX_V(p_bone, bone_size, Transform3D());
	_ensure_local_affine(p_bone);
	return _get_local_affine_raw(p_bone);
}

void Skeleton3D::_make_dirty(bool p_gdr_direct) {
	// Any later pose/rest/skin change invalidates a precomputed batch FK pass.
	pose_precomputed = false;
	if (!gdr_gpu_animation_pending) {
		gdr_pose_change_serial++;
		if (gdr_gpu_animation_active) {
			gdr_gpu_animation_active = false;
		}
	}
	if (dirty) {
		return;
	}
	dirty = true;
	_update_deferred(modifiers.is_empty() ? UPDATE_FLAG_POSE : (UpdateFlag)(UPDATE_FLAG_POSE | UPDATE_FLAG_MODIFIER), p_gdr_direct);
}

void Skeleton3D::_update_deferred(UpdateFlag p_update_flag, bool p_gdr_direct) {
	if (is_inside_tree()) {
#ifdef TOOLS_ENABLED
		if (saving) {
			update_flags |= p_update_flag;
			_notification(NOTIFICATION_UPDATE_SKELETON);
			return;
		}
#endif // TOOLS_ENABLED
		if (update_flags == UPDATE_FLAG_NONE && !updating) {
			if (p_gdr_direct && p_update_flag == UPDATE_FLAG_POSE && gdr_gpu_animation_pending) {
				// Idle GPU queue with no observable skeleton callback work:
				// flush_pending_pose_updates() completes the GPU-active fast
				// path directly, saving one deferred call per skeleton per
				// evaluated frame. Any fallback re-queues the notification.
				gdr_gpu_update_direct_pending = true;
			} else {
				notify_deferred_thread_group(NOTIFICATION_UPDATE_SKELETON); // It must never be called more than once in a single frame.
			}
		}
		update_flags |= p_update_flag;
		if (!pending_fk_batch && p_update_flag == UPDATE_FLAG_POSE && (update_flags & UPDATE_FLAG_MODIFIER) == 0 && modifiers.is_empty() && !modifiers_dirty && !updating && !pose_precomputed && Thread::is_main_thread()) {
			pending_fk_batch = true;
			_pending_skeleton_fk_batch.push_back(get_instance_id());
		}
	}
}

void Skeleton3D::localize_rests() {
	Vector<int> bones_to_process = get_parentless_bones();
	while (bones_to_process.size() > 0) {
		int current_bone_idx = bones_to_process[0];
		bones_to_process.erase(current_bone_idx);

		if (bone_parents[current_bone_idx] >= 0) {
			set_bone_rest(current_bone_idx, bones[bone_parents[current_bone_idx]].rest.affine_inverse() * bones[current_bone_idx].rest);
		}

		// Add the bone's children to the list of bones to be processed.
		int child_bone_size = bones[current_bone_idx].child_bones.size();
		for (int i = 0; i < child_bone_size; i++) {
			bones_to_process.push_back(bones[current_bone_idx].child_bones[i]);
		}
	}
}

void Skeleton3D::_skin_changed() {
	_make_dirty();
}

Ref<Skin> Skeleton3D::create_skin_from_rest_transforms() {
	Ref<Skin> skin;

	skin.instantiate();
	skin->set_bind_count(bones.size());

	// Pose changed, rebuild cache of inverses.
	const Bone *bonesptr = bones.ptr();
	uint32_t len = bones.size();

	// Calculate global rests and invert them.
	LocalVector<int> bones_to_process;
	bones_to_process = get_parentless_bones();
	while (bones_to_process.size() > 0) {
		int current_bone_idx = bones_to_process[0];
		const Bone &b = bonesptr[current_bone_idx];
		bones_to_process.erase(current_bone_idx);
		LocalVector<int> child_bones_vector;
		child_bones_vector = get_bone_children(current_bone_idx);
		int child_bones_size = child_bones_vector.size();
		if (bone_parents[current_bone_idx] < 0) {
			skin->set_bind_pose(current_bone_idx, b.rest);
		}
		for (int i = 0; i < child_bones_size; i++) {
			int child_bone_idx = child_bones_vector[i];
			const Bone &cb = bonesptr[child_bone_idx];
			skin->set_bind_pose(child_bone_idx, skin->get_bind_pose(current_bone_idx) * cb.rest);
			// Add the bone's children to the list of bones to be processed.
			bones_to_process.push_back(child_bones_vector[i]);
		}
	}

	for (uint32_t i = 0; i < len; i++) {
		// The inverse is what is actually required.
		skin->set_bind_bone(i, i);
		skin->set_bind_pose(i, skin->get_bind_pose(i).affine_inverse());
	}

	return skin;
}

Ref<SkinReference> Skeleton3D::register_skin(const Ref<Skin> &p_skin) {
	ERR_FAIL_COND_V(p_skin.is_null(), Ref<SkinReference>());

	for (const SkinReference *E : skin_bindings) {
		if (E->skin == p_skin) {
			return Ref<SkinReference>(E);
		}
	}

	Ref<SkinReference> skin_ref;
	skin_ref.instantiate();

	skin_ref->skeleton_node = this;
	skin_ref->bind_count = 0;
	skin_ref->skeleton = RenderingServer::get_singleton()->skeleton_create();
	skin_ref->skeleton_node = this;
	skin_ref->skin = p_skin;

	skin_bindings.insert(skin_ref.operator->());
	_gdr_invalidate_gpu_anim_structure();

	skin_ref->skin->connect_changed(callable_mp(skin_ref.operator->(), &SkinReference::_skin_changed));

	_make_dirty(); // Skin needs to be updated, so update skeleton.

	return skin_ref;
}

void Skeleton3D::force_update_deferred() {
	_make_dirty();
}

void Skeleton3D::force_update_all_dirty_bones() {
	_force_update_all_dirty_bones();
}

void Skeleton3D::_force_update_all_dirty_bones() const {
	if (!dirty) {
		return;
	}
	GodotProfileZone("Skeleton3D::_force_update_all_dirty_bones");
	if (pose_precomputed) {
		pose_precomputed = false;
		_finalize_bone_transforms();
		return;
	}
	_force_update_all_bone_transforms();
}

void Skeleton3D::force_update_all_bone_transforms() {
	_force_update_all_bone_transforms();
}

void Skeleton3D::_force_update_all_bone_transforms() const {
	GodotProfileZone("Skeleton3D::_force_update_all_bone_transforms");
	_compute_all_bone_transforms();
	_finalize_bone_transforms();
}

void Skeleton3D::_compute_all_bone_transforms() const {
	_update_process_order();
	for (int i = 0; i < parentless_bones.size(); i++) {
		_force_update_bone_children_transforms(parentless_bones[i]);
	}
}

void Skeleton3D::_finalize_bone_transforms() const {
	if (rest_dirty) {
		rest_dirty = false;
		const_cast<Skeleton3D *>(this)->_gdr_invalidate_gpu_anim_structure();
		const_cast<Skeleton3D *>(this)->emit_signal(SNAME("rest_updated"));
	} else {
		rest_dirty = false;
	}
	dirty = false;
	if (updating) {
		return;
	}
	const_cast<Skeleton3D *>(this)->emit_signal(SceneStringName(pose_updated));
}

void Skeleton3D::_compute_all_bone_transforms_for_batch() const {
	_compute_all_bone_transforms();
	pose_precomputed = true;
}

void Skeleton3D::_compute_pending_fk_chunk(void *p_userdata, uint32_t p_chunk_index) {
	PendingFKChunkData *data = static_cast<PendingFKChunkData *>(p_userdata);
	const uint32_t begin = uint32_t((uint64_t)p_chunk_index * data->count / data->chunk_count);
	const uint32_t end = uint32_t((uint64_t)(p_chunk_index + 1) * data->count / data->chunk_count);
	for (uint32_t i = begin; i < end; i++) {
		data->items[i]->_compute_all_bone_transforms_for_batch();
	}
}

void Skeleton3D::flush_pending_pose_updates() {
	if (_pending_skeleton_fk_batch.is_empty()) {
		return;
	}
	GodotProfileZone("Skeleton3D::flush_pending_pose_updates");
	RuntimeProfileZone(RuntimeProfiler::SUB_SKELETON_GLOBAL_POSE);

	static thread_local LocalVector<Skeleton3D *> gpu_items;
	static thread_local LocalVector<Skeleton3D *> eligible;
	gpu_items.clear();
	eligible.clear();
	eligible.reserve(_pending_skeleton_fk_batch.size());
	for (const ObjectID &id : _pending_skeleton_fk_batch) {
		Skeleton3D *sk = ObjectDB::get_instance<Skeleton3D>(id);
		if (!sk) {
			continue;
		}
		sk->pending_fk_batch = false;
		if (!sk->dirty || sk->updating || !sk->is_inside_tree()) {
			if (sk->gdr_gpu_update_direct_pending) {
				sk->gdr_gpu_update_direct_pending = false;
				sk->notify_deferred_thread_group(NOTIFICATION_UPDATE_SKELETON);
			}
			if (sk->gdr_gpu_animation_pending) {
				sk->gdr_gpu_animation_pending = false;
				sk->gdr_gpu_animation_active = false;
			}
			continue;
		}
		if (sk->gdr_gpu_animation_pending) {
			if (sk->gdr_anim_instance.is_valid() && sk->gdr_anim_binding != nullptr) {
				gpu_items.push_back(sk);
				continue;
			}
			if (sk->gdr_gpu_update_direct_pending) {
				sk->gdr_gpu_update_direct_pending = false;
				sk->notify_deferred_thread_group(NOTIFICATION_UPDATE_SKELETON);
			}
			sk->gdr_gpu_animation_pending = false;
			sk->gdr_gpu_animation_active = false;
		}
		if (sk->pose_precomputed) {
			continue;
		}
		if (sk->modifiers_dirty || !sk->modifiers.is_empty() || (sk->update_flags & UPDATE_FLAG_MODIFIER) != 0) {
			continue;
		}
		eligible.push_back(sk);
	}
	_pending_skeleton_fk_batch.clear();

	if (!gpu_items.is_empty()) {
		_flush_gdr_gpu_animation(gpu_items);
	}

	const uint32_t count = eligible.size();
	if (count == 0) {
		return;
	}
#ifdef THREADS_ENABLED
	WorkerThreadPool *pool = WorkerThreadPool::get_singleton();
	if (count >= 32 && pool != nullptr && pool->get_thread_count() > 1) {
		const uint32_t workers = uint32_t(pool->get_thread_count());
		const uint32_t chunk_count = MIN(count, MAX(workers * 2u, 1u));
		const uint32_t task_count = MIN(chunk_count, MAX(workers, 1u));
		PendingFKChunkData data;
		data.items = eligible.ptr();
		data.count = count;
		data.chunk_count = chunk_count;
		WorkerThreadPool::GroupID id = pool->add_native_group_task(&Skeleton3D::_compute_pending_fk_chunk, &data, int(chunk_count), int(task_count), true, "Skeleton3DFK");
		pool->wait_for_group_task_completion(id);
		return;
	}
#endif
	for (uint32_t i = 0; i < count; i++) {
		eligible[i]->_compute_all_bone_transforms_for_batch();
	}
}

/**
 * Invalidates the cached structural GPU-animation eligibility result.
 *
 * Purpose: Marks structural eligibility inputs (bone count/capacity, skin
 * bindings, bone attachments, modifier list, rest/override/skin-scale
 * blockers, disabled bones, show-rest state) dirty so the next eligibility
 * query recomputes them. Called only from setters and registration paths that
 * mutate those inputs.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Increments gdr_gpu_anim_structure_version (skipping zero so the
 * initial cached version 0 never matches).
 * Thread safety: Main thread only.
 * Performance: O(1), two integer operations.
 * Limitations: Callers must cover every structural mutation that can change
 * _gdr_gpu_anim_structure_eligible_cached(); dynamic per-frame blockers stay
 * uncached in _gdr_can_use_gpu_animation().
 */
void Skeleton3D::_gdr_invalidate_gpu_anim_structure() const {
	gdr_gpu_anim_structure_version++;
	if (unlikely(gdr_gpu_anim_structure_version == 0)) {
		gdr_gpu_anim_structure_version = 1;
	}
	if (bonevat_passive_player != nullptr) {
		AnimationPlayer::wake_passive_vat_for_skeleton(const_cast<Skeleton3D *>(this));
	}
}

/**
 * Returns cached structural GPU-animation eligibility for this skeleton.
 *
 * Purpose: Avoids re-walking skin bindings, bone attachments and modifier
 * state on every animation callback in the 10K crowd workload. The result is
 * recomputed only when a structural setter/registration path bumps the version.
 * Parameters: None (reads skeleton state).
 * Returns: true when bone count/capacity, single skin binding, attachments,
 * modifiers, rest/override/skin-scale/disabled-bone state permit GPU animation.
 * Side effects: Refreshes the modifier list when modifiers_dirty is set; caches
 * the result and the single skin binding's renderer skeleton RID.
 * Thread safety: Main thread only.
 * Performance: One version compare on cache hit; O(attachments + bindings) on
 * invalidation only.
 * Limitations: Structural mutations must call _gdr_invalidate_gpu_anim_structure();
 * dynamic blockers (stage readiness, tree membership, updating flags, signal
 * connections, update_flags modifier bit) are checked by the caller every time.
 */
bool Skeleton3D::_gdr_gpu_anim_structure_eligible_cached() {
	if (gdr_gpu_anim_structure_cached_version == gdr_gpu_anim_structure_version) {
		return gdr_gpu_anim_structure_eligible;
	}
	bool eligible = true;
	gdr_gpu_anim_structure_skeleton_rid = RID();
	const uint32_t bone_count = bones.size();
	if (bone_count == 0 || bone_count > GDR::ANIMATION_MAX_BONES || pose_capacity < bone_count) {
		eligible = false;
	}
	if (eligible && (show_rest_only || rest_dirty)) {
		eligible = false;
	}
	if (eligible && (global_pose_override_active > 0 || skin_scaled_bone_count > 0)) {
		eligible = false;
	}
	if (eligible && skin_bindings.size() != 1) {
		eligible = false;
	}
	if (eligible) {
		for (SkinReference *E : skin_bindings) {
			gdr_gpu_anim_structure_skeleton_rid = E->skeleton;
			break;
		}
		if (!gdr_gpu_anim_structure_skeleton_rid.is_valid()) {
			eligible = false;
		}
	}
	if (eligible) {
		for (uint32_t i = 0; i < bone_attachments.size(); i++) {
			BoneAttachment3D *attachment = bone_attachments[i];
			if (attachment == nullptr || attachment->get_override_pose()) {
				eligible = false;
				break;
			}
		}
	}
	if (eligible) {
		if (modifiers_dirty) {
			_find_modifiers();
		}
		if (!modifiers.is_empty()) {
			eligible = false;
		}
	}
	if (eligible && disabled_bone_count > 0) {
		eligible = false;
	}
	gdr_gpu_anim_structure_eligible = eligible;
	gdr_gpu_anim_structure_cached_version = gdr_gpu_anim_structure_version;
	return eligible;
}

/**
 * Checks whether this skeleton can use the GPU animation path.
 *
 * Purpose: Guards the GPU sampling/FK/skin path so skeletons with modifiers,
 * overrides, rest-only display, disabled bones, multiple skin bindings, skin
 * scaling, external pose signal consumers or too many bones keep the exact CPU
 * path. Also requires the GPU culling/spatial path to be ready so GPU-computed
 * skinned bounds drive visibility and LOD. Structural checks are cached and
 * version-invalidated; only cheap dynamic blockers run per callback.
 * Parameters: p_stage_ready_prechecked - true when the caller already verified
 * the GPU animation stage is enabled and the renderer is ready for this callback.
 * Returns: true when the skeleton may be queued for GPU animation.
 * Side effects: May refresh the modifier list when modifiers_dirty is set.
 * Thread safety: Main thread only.
 * Performance: O(1) on cache hit; no attachment/binding iteration per call.
 * Limitations: Does not inspect the animation clip itself; structural setters
 * must keep the version cache coherent.
 */
bool Skeleton3D::_gdr_can_use_gpu_animation(bool p_stage_ready_prechecked) {
	if (!p_stage_ready_prechecked) {
		if (!GDR::is_stage_enabled(GDR::STAGE_GPU_ANIMATION) || !GDR::is_gpu_animation_ready()) {
			return false;
		}
	}
	if (!is_inside_tree() || !Thread::is_main_thread()) {
		return false;
	}
	if (gdr_cpu_pose_frames < 2) {
		return false;
	}
	if (updating || modifier_updating || (update_flags & UPDATE_FLAG_MODIFIER) != 0) {
		return false;
	}
	if (has_connections_fast(SceneStringName(skeleton_updated)) || has_connections_fast(SceneStringName(pose_updated))) {
		return false;
	}
	return _gdr_gpu_anim_structure_eligible_cached();
}

/**
 * Checks whether one MeshInstance3D descendant can run as a GPU attachment prop.
 *
 * Purpose: Conservative visual-only leaf test for M2 GPU attachment props.
 * Rejects skinned/skeleton-bound instances, custom AABBs, GeometryInstance3D
 * fade transparency, overlay materials, child nodes, scripts and top-level
 * transforms. BaseMaterial3D alpha blending is allowed because the attachment
 * path only updates the instance transform; it does not alter materials or
 * transparency sorting. An ineligible leaf stays on the exact CPU propagation
 * path; eligible sibling leaves under the same attachment may still be
 * registered on the GPU.
 * Parameters: p_prop - candidate prop MeshInstance3D (must be non-null).
 * Returns: true when the prop is eligible for GPU transform/AABB derivation.
 * Side effects: None.
 * Thread safety: Main thread only.
 * Performance: O(surface count); runs on mask rebuild/registration transitions.
 * Limitations: Assumes materials/visibility do not change without a structural
 * notification during GPU ownership.
 */
bool Skeleton3D::_gdr_check_attachment_prop_gpu_eligible(MeshInstance3D *p_prop) const {
	if (p_prop == nullptr || p_prop->get_child_count() != 0 || p_prop->get_script_instance() != nullptr) {
		return false;
	}
	if (p_prop->is_set_as_top_level() || !p_prop->is_inside_tree() || !p_prop->get_instance().is_valid()) {
		return false;
	}
	if (!p_prop->get_skin_reference().is_null() || p_prop->get_skin().is_valid() || !p_prop->get_skeleton_path().is_empty()) {
		return false;
	}
	// Alpha-blended materials (for example the human-priest smoke prop) still
	// use the standard instance transform path, so material transparency does
	// not prevent GPU-owned attachment transforms. GeometryInstance3D fade
	// transparency/custom-AABB/overlay paths remain on CPU propagation.
	if (p_prop->get_transparency() != 0.0f || p_prop->get_custom_aabb() != AABB() || p_prop->get_material_overlay().is_valid() ||
			p_prop->get_visibility_range_fade_mode() != GeometryInstance3D::VISIBILITY_RANGE_FADE_DISABLED) {
		return false;
	}
	Ref<Mesh> mesh = p_prop->get_mesh();
	if (mesh.is_null()) {
		return false;
	}
	const int surface_count = mesh->get_surface_count();
	if (surface_count <= 0) {
		return false;
	}
	for (int s = 0; s < surface_count; s++) {
		Ref<Material> material = p_prop->get_active_material(s);
		if (material.is_null()) {
			return false;
		}
		BaseMaterial3D *base_material = Object::cast_to<BaseMaterial3D>(material.ptr());
		if (base_material == nullptr) {
			return false;
		}
	}
	return true;
}

/**
 * Recursively classifies one BoneAttachment3D subtree for mixed ownership.
 *
 * Purpose: Walks nested Node3D wrapper chains (for example the imported
 * "attach-held-*" slots between BoneAttachment3D and prop MeshInstance3D
 * leaves) and marks each leaf GPU-eligible or CPU-only via the per-prop gate.
 * Non-Node3D helpers, scripts and top-level wrappers make the whole attachment
 * structural-CPU so unsupported subtrees remain on exact CPU propagation.
 * Parameters: p_parent - attachment or wrapper node to scan; r_eligibility -
 * accumulated classification; structural failures stop the walk.
 * Returns: Nothing.
 * Side effects: Updates r_eligibility fields; no allocations.
 * Thread safety: Main thread only.
 * Performance: O(subtree nodes + prop surfaces) on transitions only.
 * Limitations: Does not recurse into MeshInstance3D children; an ineligible
 * leaf and its subtree stay CPU-owned.
 */
void Skeleton3D::_gdr_classify_attachment_subtree(const Node *p_parent, GdrAttachmentEligibility &r_eligibility) const {
	const int child_count = p_parent->get_child_count();
	for (int c = 0; c < child_count; c++) {
		Node *child = p_parent->get_child(c);
		if (child == nullptr || child->get_script_instance() != nullptr) {
			r_eligibility.structural_cpu = true;
			return;
		}
		MeshInstance3D *mi = Object::cast_to<MeshInstance3D>(child);
		if (mi != nullptr) {
			r_eligibility.has_prop = true;
			if (_gdr_check_attachment_prop_gpu_eligible(mi)) {
				r_eligibility.has_gpu_prop = true;
			} else {
				r_eligibility.has_cpu_prop = true;
			}
			continue;
		}
		Node3D *wrapper = Object::cast_to<Node3D>(child);
		if (wrapper == nullptr || wrapper->is_set_as_top_level()) {
			r_eligibility.structural_cpu = true;
			return;
		}
		_gdr_classify_attachment_subtree(wrapper, r_eligibility);
		if (r_eligibility.structural_cpu) {
			return;
		}
	}
}

/**
 * Classifies one BoneAttachment3D for mixed CPU/GPU prop ownership.
 *
 * Purpose: Validates attachment header requirements (direct local non-override
 * non-external script-free child bound to a valid bone) and scans descendant
 * leaves so the skeleton can register GPU-eligible props while retaining CPU
 * updates for ineligible leaves and their attachment chain. Structural
 * failures reject the whole attachment (and collect no GPU props from it).
 * Parameters: p_attachment - attachment to classify; r_eligibility - overwritten
 * classification result.
 * Returns: Nothing.
 * Side effects: Writes r_eligibility; scans descendants/surfaces.
 * Thread safety: Main thread only.
 * Performance: O(attachments * subtree nodes + surfaces) on transitions only.
 * Limitations: Assumes prop materials/children and wrapper/prop local
 * transforms stay static while GPU-owned; runtime changes need a structure
 * notification or fallback.
 */
void Skeleton3D::_gdr_classify_attachment(const BoneAttachment3D *p_attachment, GdrAttachmentEligibility &r_eligibility) const {
	r_eligibility = GdrAttachmentEligibility();
	if (p_attachment == nullptr || p_attachment->get_override_pose() || p_attachment->get_use_external_skeleton() ||
			p_attachment->get_script_instance() != nullptr || p_attachment->get_parent() != this || p_attachment->is_set_as_top_level()) {
		r_eligibility.structural_cpu = true;
		return;
	}
	const int bone = p_attachment->get_bone_idx();
	if (bone < 0 || bone >= int(bones.size()) || !p_attachment->is_inside_tree()) {
		r_eligibility.structural_cpu = true;
		return;
	}
	_gdr_classify_attachment_subtree(p_attachment, r_eligibility);
	if (r_eligibility.structural_cpu) {
		// Reject every GPU prop under an attachment with unsupported structure;
		// the exact CPU path owns the whole subtree.
		r_eligibility.has_gpu_prop = false;
		r_eligibility.has_cpu_prop = true;
	}
}

/**
 * Computes a prop's local transform relative to its BoneAttachment3D.
 *
 * Purpose: Composes the static local transforms of the Node3D wrapper chain
 * between the BoneAttachment3D (whose transform is replaced by the bone pose)
 * and the prop MeshInstance3D, matching the CPU global transform chain
 * skeleton_world * bone_global_pose * wrapper * ... * prop_local.
 * Parameters: p_prop - prop MeshInstance3D; p_attachment - owning
 * BoneAttachment3D ancestor; r_mesh_local - receives the composed transform.
 * Returns: true when the chain reaches p_attachment without a top-level or
 * non-Node3D/script-free break; false otherwise (output untouched).
 * Side effects: Writes r_mesh_local on success.
 * Thread safety: Main thread only.
 * Performance: O(wrapper chain depth).
 * Limitations: Uses current local transforms; runtime local changes are only
 * picked up when this helper is called (registration or skeleton world move).
 */
bool Skeleton3D::_gdr_get_attachment_mesh_local(const Node3D *p_prop, const Node *p_attachment, Transform3D &r_mesh_local) const {
	Transform3D xform;
	const Node3D *current = p_prop;
	while (current != nullptr && current != p_attachment) {
		if (current->is_set_as_top_level()) {
			return false;
		}
		xform = current->get_transform() * xform;
		const Node *parent = current->get_parent();
		if (parent == p_attachment) {
			r_mesh_local = xform;
			return true;
		}
		current = Object::cast_to<Node3D>(parent);
	}
	return false;
}

/**
 * Recursively registers one BoneAttachment3D subtree's GPU prop mappings.
 *
 * Purpose: Collects each GPU-eligible prop MeshInstance3D under nested wrapper
 * Node3Ds and sends the skeleton renderer RID, bone, skeleton world transform
 * and composed local transform to the renderer attachment metadata path.
 * Ineligible leaves (for example alpha-blended props) are skipped so their CPU
 * transform path stays exact. Eligible leaves have CPU transform notifications
 * disabled while GPU-owned so mixed-attachment CPU propagation only reaches
 * CPU-only descendants.
 * Parameters: p_rs - active RenderingServer; p_skeleton_rid - renderer skeleton
 * RID; p_skeleton_world - skeleton node global transform; p_attachment - owning
 * BoneAttachment3D (bone index source); p_parent - subtree root being walked;
 * p_parent_xform - composed transform from the attachment down to p_parent.
 * Returns: Nothing.
 * Side effects: Appends eligible props to gdr_attachment_props, disables each
 * registered leaf's CPU transform notifications, and queues
 * instance_set_gdr_attachment(enabled=true) for live prop instances.
 * Thread safety: Main thread only.
 * Performance: O(descendant nodes + prop surfaces) on registration only.
 * Limitations: Caller must have rejected structural-CPU attachments before
 * calling; skips non-live/invalid prop instances.
 */
void Skeleton3D::_gdr_collect_attachment_props(RenderingServer *p_rs, RID p_skeleton_rid, const Transform3D &p_skeleton_world, BoneAttachment3D *p_attachment, Node *p_parent, const Transform3D &p_parent_xform) {
	const int child_count = p_parent->get_child_count();
	for (int c = 0; c < child_count; c++) {
		Node *child = p_parent->get_child(c);
		if (child == nullptr) {
			continue;
		}
		MeshInstance3D *mi = Object::cast_to<MeshInstance3D>(child);
		if (mi != nullptr) {
			if (!_gdr_check_attachment_prop_gpu_eligible(mi) || !mi->is_inside_tree() || !mi->get_instance().is_valid()) {
				continue;
			}
			GdrAttachmentProp prop;
			prop.node_id = mi->get_instance_id();
			prop.attachment_id = p_attachment->get_instance_id();
			prop.bone_index = p_attachment->get_bone_idx();
			prop.mesh_local = p_parent_xform * mi->get_transform();
			prop.notify_transform_was_enabled = mi->is_transform_notification_enabled();
			if (prop.notify_transform_was_enabled) {
				mi->set_notify_transform(false);
			}
			gdr_attachment_props.push_back(prop);
			p_rs->instance_set_gdr_attachment(mi->get_instance(), p_skeleton_rid, prop.bone_index, p_skeleton_world, prop.mesh_local, true);
			continue;
		}
		Node3D *wrapper = Object::cast_to<Node3D>(child);
		if (wrapper != nullptr) {
			_gdr_collect_attachment_props(p_rs, p_skeleton_rid, p_skeleton_world, p_attachment, wrapper, p_parent_xform * wrapper->get_transform());
		}
	}
}

/**
 * Returns true when GPU-owned BoneAttachment prop transforms can actually be
 * applied by the renderer.
 *
 * Purpose: VAT animation can run independently of GDR stages, but the only
 * renderer path that applies GPU attachment transforms lives in the GDR
 * anim-AABB pass. Keep VAT attachments on CPU unless every required GDR stage
 * and the renderer readiness handshake are active.
 * Parameters: None.
 * Returns: true for legacy GPU animation (queued only when ready), or for VAT
 * when the GDR anim-AABB attachment path is active; false otherwise.
 * Side effects: None.
 * Thread safety: Main thread only; reads atomic GDR state.
 * Performance: O(1) stage mask and readiness checks.
 * Limitations: Readiness can flip between frames; callers re-sync the mask.
 */
bool Skeleton3D::_gdr_gpu_attachment_transform_ready() const {
	if (!gdr_anim_setup_is_vat) {
		return true;
	}
	return GDR::is_stage_enabled(GDR::STAGE_GPU_ANIMATION) &&
			GDR::is_stage_enabled(GDR::STAGE_GPU_SPATIAL_PROCESSING) &&
			GDR::is_stage_enabled(GDR::STAGE_GPU_CULLING) &&
			GDR::is_stage_enabled(GDR::STAGE_GPU_INDIRECT_DRAW) &&
			GDR::is_stage_enabled(GDR::STAGE_GPU_INSTANCE_PREP) &&
			GDR::is_gpu_animation_ready();
}

/**
 * Rebuilds the CPU attachment-chain mask when GPU attachment availability flips.
 *
 * Purpose: Prevents VAT BoneAttachment props from staying GPU-owned after the
 * GDR anim-AABB path becomes unavailable (GDR disabled or not ready), and moves
 * them back to GPU ownership when the path becomes ready.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Unregisters existing GPU attachment props on transition,
 * updates the cached readiness flag and invalidates the CPU bone mask.
 * Thread safety: Main thread only.
 * Performance: O(1) common path; O(registered props + attachments) on flip.
 * Limitations: VAT-only; legacy GPU animation already gates on readiness.
 */
void Skeleton3D::_gdr_sync_attachment_gpu_readiness() {
	if (!gdr_anim_setup_is_vat) {
		return;
	}
	const bool ready_now = _gdr_gpu_attachment_transform_ready();
	if (ready_now == gdr_attachment_gpu_transform_ready) {
		return;
	}
	if (gdr_attachment_props_gpu_registered) {
		_gdr_unregister_attachment_props();
	}
	gdr_attachment_gpu_transform_ready = ready_now;
	gdr_cpu_mask_valid = false;
}

/**
 * Registers this skeleton's GPU-eligible BoneAttachment props.
 *
 * Purpose: Sends the skeleton renderer RID/bone/static transform mapping for
 * each eligible prop MeshInstance3D once when GPU animation takes ownership,
 * allowing the GDR attachment pass to derive prop transforms from the
 * global-pose mirror. Fully GPU-owned attachments are marked to skip CPU
 * updates; mixed attachments stay on CPU so ineligible leaves (such as
 * alpha-blended props) keep exact transforms while their eligible siblings are
 * GPU-driven.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Records registered prop nodes, disables their CPU transform
 * notifications, sets per-attachment GPU ownership flags and queues
 * RenderingServer instance_set_gdr_attachment(enabled=true) commands.
 * Thread safety: Main thread only.
 * Performance: O(attachments * subtree nodes + surfaces); only on transition
 * into GPU ownership.
 * Limitations: Requires valid renderer skeleton RID and prior classification.
 */
void Skeleton3D::_gdr_register_attachment_props() {
	if (gdr_attachment_props_gpu_registered || !gdr_attachment_props_gpu_eligible ||
			!gdr_anim_binding_skeleton.is_valid() || !is_inside_tree()) {
		return;
	}
	if (gdr_anim_setup_is_vat && !_gdr_gpu_attachment_transform_ready()) {
		// VAT animation is independent of GDR stages; if the GDR anim-AABB
		// pass cannot update prop transforms this frame, keep BoneAttachment
		// props on the exact CPU path instead of freezing them GPU-owned.
		gdr_cpu_mask_valid = false;
		return;
	}
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs == nullptr) {
		return;
	}
	const Transform3D skeleton_world = get_global_transform();
	gdr_attachment_props.clear();
	bool all_attachments_gpu_owned = !bone_attachments.is_empty();
	for (uint32_t i = 0; i < bone_attachments.size(); i++) {
		BoneAttachment3D *attachment = bone_attachments[i];
		if (attachment == nullptr) {
			all_attachments_gpu_owned = false;
			continue;
		}
		GdrAttachmentEligibility eligibility;
		_gdr_classify_attachment(attachment, eligibility);
		if (eligibility.structural_cpu || !eligibility.has_gpu_prop) {
			attachment->gdr_set_gpu_owned(false);
			all_attachments_gpu_owned = false;
			continue;
		}
		_gdr_collect_attachment_props(rs, gdr_anim_binding_skeleton, skeleton_world, attachment, attachment, Transform3D());
		const bool attachment_fully_gpu = !eligibility.has_cpu_prop;
		attachment->gdr_set_gpu_owned(attachment_fully_gpu);
		if (!attachment_fully_gpu) {
			all_attachments_gpu_owned = false;
		}
	}
	gdr_attachment_prop_skeleton_world = skeleton_world;
	gdr_attachment_props_gpu_registered = !gdr_attachment_props.is_empty();
	gdr_attachment_all_props_gpu_owned = gdr_attachment_props_gpu_registered && all_attachments_gpu_owned;
	uint64_t bone_mask = 0;
	for (uint32_t i = 0; i < gdr_attachment_props.size(); i++) {
		const int bone_index = gdr_attachment_props[i].bone_index;
		if (bone_index >= 0 && bone_index < 64) {
			bone_mask |= (uint64_t(1) << bone_index);
		}
	}
	gdr_attachment_gpu_bone_mask = bone_mask;
	if (gdr_anim_instance.is_valid()) {
		rs->gdr_animation_instance_set_attachment_mask(gdr_anim_instance, bone_mask);
	}
}

/**
 * Disables renderer GPU attachment metadata for all registered props.
 *
 * Purpose: Restores exact CPU transform ownership when the skeleton falls back
 * to CPU animation, exits the tree or changes attachment structure. Also
 * clears per-attachment GPU ownership flags and re-enables CPU transform
 * notifications on prop leaves that were GPU-driven.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Queues instance_set_gdr_attachment(enabled=false) for live
 * registered prop nodes, restores notify_transform flags, clears all
 * BoneAttachment3D GPU ownership flags and clears registration state.
 * Thread safety: Main thread only.
 * Performance: O(registered props + attachments); transition-only.
 * Limitations: Nodes already freed or outside the tree are skipped.
 */
void Skeleton3D::_gdr_unregister_attachment_props() {
	if (gdr_attachment_props_gpu_registered) {
		RenderingServer *rs = RenderingServer::get_singleton();
		for (uint32_t i = 0; i < gdr_attachment_props.size(); i++) {
			const GdrAttachmentProp &prop = gdr_attachment_props[i];
			MeshInstance3D *mi = ObjectDB::get_instance<MeshInstance3D>(prop.node_id);
			if (mi == nullptr) {
				continue;
			}
			if (prop.notify_transform_was_enabled) {
				mi->set_notify_transform(true);
			}
			if (rs != nullptr && mi->is_inside_tree() && mi->get_instance().is_valid()) {
				rs->instance_set_gdr_attachment(mi->get_instance(), RID(), -1, Transform3D(), Transform3D(), false);
			}
		}
	}
	for (uint32_t i = 0; i < bone_attachments.size(); i++) {
		if (bone_attachments[i] != nullptr) {
			bone_attachments[i]->gdr_set_gpu_owned(false);
		}
	}
	if (gdr_attachment_gpu_bone_mask != 0 && gdr_anim_instance.is_valid()) {
		RenderingServer *rs = RenderingServer::get_singleton();
		if (rs != nullptr) {
			rs->gdr_animation_instance_set_attachment_mask(gdr_anim_instance, 0);
		}
	}
	gdr_attachment_gpu_bone_mask = 0;
	gdr_attachment_props.clear();
	gdr_attachment_props_gpu_registered = false;
	gdr_attachment_all_props_gpu_owned = false;
}

RID Skeleton3D::bonevat_get_gpu_attachment_instance() const {
	if (!gdr_anim_setup_is_vat || !gdr_attachment_props_gpu_registered || gdr_attachment_gpu_bone_mask == 0 || !gdr_anim_instance.is_valid()) {
		return RID();
	}
	return gdr_anim_instance;
}

/**
 * Refreshes registered prop static transforms after skeleton world changes.
 *
 * Purpose: Keeps the GPU attachment base matrices in sync when the skeleton
 * node (or ancestor) moves, while avoiding per-frame RenderingServer calls.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Queues updated attachment mappings when the skeleton world or
 * child local transform changed.
 * Thread safety: Main thread only.
 * Performance: O(registered props * wrapper chain depth); only when the
 * skeleton transform changes.
 * Limitations: Nested wrapper/prop local transform changes alone are not
 * observed until the next skeleton transform/setup refresh (static visual-only
 * props are assumed while GPU-owned).
 */
void Skeleton3D::_gdr_refresh_attachment_prop_transforms() {
	if (!gdr_attachment_props_gpu_registered || !gdr_anim_binding_skeleton.is_valid() || !is_inside_tree()) {
		return;
	}
	const Transform3D skeleton_world = get_global_transform();
	if (skeleton_world == gdr_attachment_prop_skeleton_world) {
		return;
	}
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs == nullptr) {
		return;
	}
	for (uint32_t i = 0; i < gdr_attachment_props.size(); i++) {
		GdrAttachmentProp &prop = gdr_attachment_props[i];
		MeshInstance3D *mi = ObjectDB::get_instance<MeshInstance3D>(prop.node_id);
		if (mi == nullptr || !mi->is_inside_tree() || !mi->get_instance().is_valid()) {
			continue;
		}
		BoneAttachment3D *attachment = ObjectDB::get_instance<BoneAttachment3D>(prop.attachment_id);
		if (attachment == nullptr) {
			continue;
		}
		Transform3D mesh_local;
		if (!_gdr_get_attachment_mesh_local(mi, attachment, mesh_local)) {
			continue;
		}
		prop.mesh_local = mesh_local;
		rs->instance_set_gdr_attachment(mi->get_instance(), gdr_anim_binding_skeleton, prop.bone_index, skeleton_world, prop.mesh_local, true);
	}
	gdr_attachment_prop_skeleton_world = skeleton_world;
}

/**
 * Builds the CPU attachment-chain bone mask for GPU animation.
 *
 * Purpose: Marks each BoneAttachment3D bone and all ancestors whose subtree
 * contains any CPU-required prop leaf (ineligible props or no props) so CPU
 * sampling/FK can provide exact global transforms for those attachments while
 * the GPU evaluates the full skeleton and drives fully eligible props. Pure
 * GPU-owned attachments leave their bones out of the mask, so an all-GPU
 * skeleton keeps an empty mask and skips CPU attachment sampling entirely.
 * Parameters: None (reads bone_attachments, descendant props and bone_parents).
 * Returns: Nothing.
 * Side effects: Resizes/fills gdr_cpu_bone_mask and gdr_cpu_bone_count; caches
 * whether any prop is GPU eligible; bumps gdr_cpu_mask_serial.
 * Thread safety: Main thread only.
 * Performance: O(attachments * (subtree + chain length)) on mask rebuilds.
 * Limitations: Bone indices outside the skeleton are ignored; structural
 * changes must invalidate the mask.
 */
void Skeleton3D::_gdr_build_cpu_bone_mask() {
	const uint32_t bone_count = bones.size();
	gdr_attachment_props_gpu_eligible = false;
	gdr_cpu_bone_mask.resize(bone_count);
	gdr_cpu_bone_order.clear();
	gdr_cpu_bone_count = 0;
	gdr_cpu_mask_serial++;
	gdr_cpu_mask_valid = true;
	if (bone_count == 0) {
		return;
	}
	const bool allow_gpu_attachments = _gdr_gpu_attachment_transform_ready();
	gdr_attachment_gpu_transform_ready = allow_gpu_attachments;
	memset(gdr_cpu_bone_mask.ptr(), 0, bone_count);
	for (uint32_t i = 0; i < bone_attachments.size(); i++) {
		BoneAttachment3D *attachment = bone_attachments[i];
		if (attachment == nullptr) {
			continue;
		}
		GdrAttachmentEligibility eligibility;
		_gdr_classify_attachment(attachment, eligibility);
		if (eligibility.has_gpu_prop && allow_gpu_attachments) {
			gdr_attachment_props_gpu_eligible = true;
		}
		// Attachments that still contain a CPU-required leaf (or have no
		// eligible GPU props at all, or the renderer attachment transform pass
		// is unavailable) keep their bone chain on CPU. Mixed attachments
		// update their CPU leaf through exact propagation while eligible
		// siblings are registered on the GPU path when it is active.
		const bool attachment_fully_gpu = allow_gpu_attachments && eligibility.has_gpu_prop && !eligibility.has_cpu_prop && !eligibility.structural_cpu;
		if (attachment_fully_gpu) {
			continue;
		}
		int bone = attachment->get_bone_idx();
		int guard = 0;
		while (bone >= 0 && bone < int(bone_count) && guard <= int(bone_count)) {
			if (gdr_cpu_bone_mask[bone]) {
				break;
			}
			gdr_cpu_bone_mask[bone] = 1;
			gdr_cpu_bone_count++;
			bone = bone_parents[bone];
			guard++;
		}
	}
	if (gdr_cpu_bone_count > 0) {
		_update_process_order();
		const int *order = nested_set_offset_to_bone_index.ptr();
		gdr_cpu_bone_order.reserve(gdr_cpu_bone_count);
		for (uint32_t offset = 0; offset < bone_count; offset++) {
			const int bone = order[offset];
			if (gdr_cpu_bone_mask[bone]) {
				gdr_cpu_bone_order.push_back(bone);
			}
		}
	}
}

/**
 * Returns whether a bone's local pose must be sampled on CPU this frame.
 *
 * Purpose: Lets AnimationMixer restrict CPU sampling to bones required for
 * BoneAttachment3D global transforms while the GPU evaluates the full skeleton
 * for skinning.
 * Parameters: p_bone - bone index.
 * Returns: true when the bone is in the attachment-chain mask.
 * Side effects: None.
 * Thread safety: Main thread only.
 * Performance: O(1) byte lookup.
 * Limitations: Returns false for out-of-range bones.
 */
bool Skeleton3D::gdr_should_sample_cpu_bone(int p_bone) const {
	if (p_bone < 0 || p_bone >= int(gdr_cpu_bone_mask.size())) {
		return false;
	}
	return gdr_cpu_bone_mask[p_bone] != 0;
}

/**
 * Ensures the renderer-side GPU animation setup matches this skeleton/clip.
 *
 * Purpose: Builds and uploads parents, track indices, initial pose components,
 * skin bind poses and atlas target when the skeleton, clip, revision or binding
 * changes; on cache hits verifies non-animated pose components still match the
 * cached initial pose.
 * Parameters: p_clip - clip RID; p_clip_revision - clip revision; p_bindings -
 * per-bone track mapping and initial pose from the mixer cache.
 * Returns: true when setup is valid and ready to queue.
 * Side effects: May create gdr_anim_instance, cache mirror arrays and call
 * RenderingServer::gdr_animation_instance_setup().
 * Thread safety: Main thread only.
 * Performance: O(1) steady-state fast path; O(bones) rebuild on change.
 * Limitations: Requires exactly one identity skin binding and atlas mode.
 */
bool Skeleton3D::_gdr_ensure_gpu_animation_setup(RID p_clip, uint64_t p_clip_revision, const LocalVector<GDR::AnimationBoneTrack> &p_bindings) {
	const uint32_t bone_count = bones.size();
	// Steady-state fast path: same skeleton version/pose serial, clip and single
	// skin binding as the cached setup. Avoids the RenderingServer lookup and
	// setup validation branch on every queued skeleton every frame.
	if (gdr_anim_instance.is_valid() && !gdr_anim_setup_is_vat && gdr_anim_binding != nullptr &&
			skin_bindings.size() == 1 && skin_bindings.has(gdr_anim_binding) &&
			gdr_anim_binding->skin.is_valid() && gdr_anim_binding->skeleton.is_valid() &&
			gdr_anim_binding_skeleton == gdr_anim_binding->skeleton &&
			gdr_anim_setup_skeleton_version == version &&
			gdr_anim_setup_pose_serial == gdr_pose_change_serial &&
			gdr_anim_clip == p_clip &&
			gdr_anim_clip_revision == p_clip_revision &&
			gdr_anim_track_ids.size() == bone_count * 3 &&
			gdr_anim_init_pose.size() == bone_count * 10) {
		return true;
	}
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs == nullptr) {
		return false;
	}
	if (!gdr_anim_instance.is_valid()) {
		gdr_anim_instance = rs->gdr_animation_instance_create();
		if (!gdr_anim_instance.is_valid()) {
			return false;
		}
		gdr_anim_setup_skeleton_version = 0;
	}
	if (skin_bindings.size() != 1) {
		return false;
	}
	SkinReference *binding = nullptr;
	for (SkinReference *E : skin_bindings) {
		binding = E;
		break;
	}
	if (binding == nullptr || !binding->skin.is_valid() || !binding->skeleton.is_valid()) {
		return false;
	}
	const Skin *skin = binding->skin.operator->();
	if (skin->get_bind_count() != int(bone_count)) {
		return false;
	}

	const bool same_setup = !gdr_anim_setup_is_vat &&
			gdr_anim_setup_skeleton_version == version &&
			gdr_anim_setup_pose_serial == gdr_pose_change_serial &&
			gdr_anim_clip == p_clip &&
			gdr_anim_clip_revision == p_clip_revision &&
			gdr_anim_binding == binding &&
			gdr_anim_binding_skeleton == binding->skeleton &&
			gdr_anim_track_ids.size() == bone_count * 3 &&
			gdr_anim_init_pose.size() == bone_count * 10;
	if (same_setup) {
		return true;
	}

	// Only identity skin bindings are handled by the GPU skin compose path;
	// any other mapping keeps the exact CPU skin_write path.
	const Bone *bones_ptr = bones.ptr();
	for (uint32_t b = 0; b < bone_count; b++) {
		int resolved = -1;
		const StringName bind_name = skin->get_bind_name(int(b));
		if (bind_name != StringName()) {
			for (uint32_t j = 0; j < bone_count; j++) {
				if (bones_ptr[j].name == bind_name) {
					resolved = int(j);
					break;
				}
			}
		} else {
			const int bind_bone = skin->get_bind_bone(int(b));
			if (bind_bone >= 0 && bind_bone < int(bone_count)) {
				resolved = bind_bone;
			}
		}
		if (resolved != int(b)) {
			return false;
		}
	}

	Vector<int> parents;
	parents.resize(bone_count);
	Vector<int> track_ids;
	track_ids.resize(bone_count * 3);
	track_ids.fill(-1);
	Vector<float> init_pose;
	init_pose.resize(bone_count * 10);
	for (uint32_t b = 0; b < bone_count; b++) {
		parents.set(b, bone_parents[b]);
		const int base = int(b * 10);
		init_pose.set(base + 0, _pose_get(POSE_PX, b));
		init_pose.set(base + 1, _pose_get(POSE_PY, b));
		init_pose.set(base + 2, _pose_get(POSE_PZ, b));
		init_pose.set(base + 3, _pose_get(POSE_QX, b));
		init_pose.set(base + 4, _pose_get(POSE_QY, b));
		init_pose.set(base + 5, _pose_get(POSE_QZ, b));
		init_pose.set(base + 6, _pose_get(POSE_QW, b));
		init_pose.set(base + 7, _pose_get(POSE_SX, b));
		init_pose.set(base + 8, _pose_get(POSE_SY, b));
		init_pose.set(base + 9, _pose_get(POSE_SZ, b));
	}

	for (const GDR::AnimationBoneTrack &e : p_bindings) {
		const int b = e.bone_idx;
		if (b < 0 || b >= int(bone_count)) {
			continue;
		}
		const int track = b * 3;
		const int base = b * 10;
		if ((e.components_mask & 1) && e.pos_track >= 0) {
			track_ids.set(track + 0, e.pos_track);
			init_pose.set(base + 0, e.init_loc.x);
			init_pose.set(base + 1, e.init_loc.y);
			init_pose.set(base + 2, e.init_loc.z);
		}
		if ((e.components_mask & 2) && e.rot_track >= 0) {
			track_ids.set(track + 1, e.rot_track);
			init_pose.set(base + 3, e.init_rot.x);
			init_pose.set(base + 4, e.init_rot.y);
			init_pose.set(base + 5, e.init_rot.z);
			init_pose.set(base + 6, e.init_rot.w);
		}
		if ((e.components_mask & 4) && e.scale_track >= 0) {
			track_ids.set(track + 2, e.scale_track);
			init_pose.set(base + 7, e.init_scale.x);
			init_pose.set(base + 8, e.init_scale.y);
			init_pose.set(base + 9, e.init_scale.z);
		}
	}

	Vector<float> bind_pose;
	bind_pose.resize(bone_count * 12);
	float *bind_ptr = bind_pose.ptrw();
	for (uint32_t b = 0; b < bone_count; b++) {
		const Transform3D t = skin->get_bind_pose(int(b));
		float *dst = bind_ptr + b * 12;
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
	}

	rs->gdr_animation_instance_setup(gdr_anim_instance, p_clip, int(bone_count), parents, track_ids, init_pose, binding->skeleton, bind_pose);

	gdr_anim_track_ids.resize(bone_count * 3);
	memcpy(gdr_anim_track_ids.ptr(), track_ids.ptr(), bone_count * 3 * sizeof(int));
	gdr_anim_init_pose.resize(bone_count * 10);
	memcpy(gdr_anim_init_pose.ptr(), init_pose.ptr(), bone_count * 10 * sizeof(float));
	gdr_anim_setup_is_vat = false;
	gdr_anim_clip = p_clip;
	gdr_anim_clip_revision = p_clip_revision;
	gdr_anim_setup_skeleton_version = version;
	gdr_anim_setup_pose_serial = gdr_pose_change_serial;
	gdr_anim_binding = binding;
	gdr_anim_binding_skeleton = binding->skeleton;
	gdr_anim_lod_slot = GDR::animation_lod_get_or_create_slot(binding->skeleton);
	if (gdr_attachment_props_gpu_registered) {
		_gdr_unregister_attachment_props();
	}
	gdr_cpu_mask_valid = false;
	return true;
}

void Skeleton3D::_bonevat_clear_asset() {
	if (bonevat_passive_player != nullptr) {
		AnimationPlayer::wake_passive_vat_for_skeleton(this);
	}
	BoneVatBatch::unregister_skeleton(this);
	if (!bonevat_asset_path.is_empty() && g_bonevat_renderer_assets.has(bonevat_asset_path)) {
		BoneVatRendererAssetRef &entry = g_bonevat_renderer_assets[bonevat_asset_path];
		entry.refs--;
		if (entry.refs <= 0) {
			RenderingServer *rs = RenderingServer::get_singleton();
			if (rs != nullptr && entry.rid.is_valid()) {
				rs->free_rid(entry.rid);
			}
			g_bonevat_renderer_assets.erase(bonevat_asset_path);
		}
	}
	bonevat_asset_rid = RID();
	bonevat_asset = Ref<BoneVAT::BoneVatAsset>();
	bonevat_asset_path = String();
	bonevat_anim_clip_index = -1;
	bonevat_cached_clip_name = StringName();
	bonevat_cached_clip_index = -1;
	if (gdr_anim_setup_is_vat) {
		gdr_anim_setup_is_vat = false;
	}
}

void Skeleton3D::bonevat_set_asset_path(const String &p_path) {
	if (bonevat_asset_path == p_path && bonevat_asset.is_valid() && bonevat_asset_rid.is_valid()) {
		return;
	}
	_bonevat_clear_asset();
	if (p_path.is_empty()) {
		return;
	}
	String error;
	Ref<BoneVAT::BoneVatAsset> asset = BoneVAT::load_asset(p_path, error);
	if (asset.is_null()) {
		ERR_PRINT(vformat("BoneVAT: failed to load '%s': %s", p_path, error));
		return;
	}
	Vector<String> bone_names;
	Vector<int> parents;
	bone_names.resize(bones.size());
	parents.resize(bones.size());
	for (uint32_t i = 0; i < bones.size(); i++) {
		bone_names.set(int(i), String(bones[i].name));
		parents.set(int(i), bone_parents[i]);
	}
	const String signature = BoneVAT::compute_compatibility_signature(bone_names, parents);
	if (signature != asset->skeleton_signature) {
		ERR_PRINT(vformat("BoneVAT: skeleton signature mismatch for '%s' (skeleton '%s' vs asset '%s').", p_path, signature, asset->skeleton_signature));
		return;
	}
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs == nullptr) {
		return;
	}
	RID asset_rid;
	if (g_bonevat_renderer_assets.has(p_path)) {
		BoneVatRendererAssetRef &entry = g_bonevat_renderer_assets[p_path];
		entry.refs++;
		asset_rid = entry.rid;
	} else {
		asset_rid = rs->bonevat_asset_create();
		if (!asset_rid.is_valid()) {
			ERR_PRINT("BoneVAT: renderer asset allocation failed.");
			return;
		}
		Vector<int> row_offsets;
		Vector<int> frame_counts;
		Vector<float> sample_rates;
		Vector<int> looping;
		row_offsets.resize(asset->clips.size());
		frame_counts.resize(asset->clips.size());
		sample_rates.resize(asset->clips.size());
		looping.resize(asset->clips.size());
		for (int i = 0; i < asset->clips.size(); i++) {
			const BoneVAT::Clip &clip = asset->clips[i];
			row_offsets.set(i, clip.row_offset);
			frame_counts.set(i, clip.frame_count);
			sample_rates.set(i, float(clip.sample_rate));
			looping.set(i, clip.looping ? 1 : 0);
		}
		rs->bonevat_asset_update(asset_rid, asset->width, asset->height, asset->texels, row_offsets, frame_counts, sample_rates, looping);
		BoneVatRendererAssetRef entry;
		entry.rid = asset_rid;
		entry.refs = 1;
		g_bonevat_renderer_assets[p_path] = entry;
	}
	bonevat_asset_path = p_path;
	bonevat_asset = asset;
	bonevat_asset_rid = asset_rid;
	bonevat_anim_clip_index = -1;
	bonevat_cached_clip_name = StringName();
	bonevat_cached_clip_index = -1;
	gdr_anim_setup_is_vat = false;
}

/**
 * Resolves a VAT clip name using a one-entry cache per skeleton.
 *
 * Purpose: Every per-frame VAT callback resolves the same clip several times
 * (eligibility, skipped-frame sync, queue setup, timeline update). Caching the
 * last name/index pair removes repeated linear clip scans in large crowds.
 * Parameters: p_clip_name - clip name to resolve.
 * Returns: Clip index in the bound VAT asset, or -1.
 * Side effects: Updates the cached name/index pair on a miss.
 * Thread safety: Main thread only.
 * Performance: One StringName comparison on a hit.
 * Limitations: Asset changes must clear the cache (done on bind/clear).
 */
int Skeleton3D::_bonevat_resolve_clip_index(const StringName &p_clip_name) const {
	if (p_clip_name == bonevat_cached_clip_name) {
		return bonevat_cached_clip_index;
	}
	const int clip_index = bonevat_asset.is_valid() ? bonevat_asset->find_clip(p_clip_name) : -1;
	bonevat_cached_clip_name = p_clip_name;
	bonevat_cached_clip_index = clip_index;
	return clip_index;
}

void Skeleton3D::bonevat_set_resolver_mode(const String &p_mode) {
	BoneVAT::ResolverMode mode = BoneVAT::RESOLVER_INHERIT;
	if (!BoneVAT::parse_resolver_mode(p_mode, mode)) {
		ERR_PRINT(vformat("BoneVAT: unknown resolver mode '%s' (expected inherit, legacy or vat).", p_mode));
		return;
	}
	if (bonevat_passive_player != nullptr) {
		AnimationPlayer::wake_passive_vat_for_skeleton(this);
	}
	bonevat_resolver_mode = mode;
	if (!BoneVAT::is_vat_requested(mode)) {
		BoneVatBatch::deactivate_skeleton(this);
	}
}

bool Skeleton3D::bonevat_is_batched() const {
	return BoneVatBatch::is_batched(this);
}

void Skeleton3D::bonevat_update_timeline(const StringName &p_clip_name, double p_time, double p_duration, bool p_looping, double p_playback_speed, bool p_playing, const StringName &p_source) {
	if (p_clip_name == StringName()) {
		return;
	}
	int clip_index = -1;
	double duration = p_duration;
	bool looping = p_looping;
	if (bonevat_asset.is_valid()) {
		const int index = _bonevat_resolve_clip_index(p_clip_name);
		if (index >= 0) {
			clip_index = index;
			duration = bonevat_asset->clips[index].duration;
			looping = bonevat_asset->clips[index].looping;
		}
	}
	bonevat_timeline.clip = p_clip_name;
	bonevat_timeline.clip_index = clip_index;
	bonevat_timeline.time = p_time;
	bonevat_timeline.duration = duration;
	bonevat_timeline.looping = looping;
	bonevat_timeline.playback_speed = p_playback_speed;
	bonevat_timeline.playing = p_playing;
	bonevat_timeline.blend_state = 0;
	bonevat_timeline.procedural = false;
	if (bonevat_timeline_source != p_source) {
		bonevat_timeline_source = p_source;
	}
}

void Skeleton3D::bonevat_set_sat_asset_path(const String &p_path) {
	bonevat_sat_asset_path = String();
	bonevat_sat_asset = Ref<BoneVAT::SatSdfAsset>();
	bonevat_sat_texture = Ref<ImageTexture>();
	bonevat_sat_status = "unbound";
	if (p_path.is_empty()) {
		return;
	}
	String error;
	Ref<BoneVAT::SatSdfAsset> asset = BoneVAT::load_sat_sdf_asset(p_path, error);
	if (asset.is_null()) {
		bonevat_sat_status = "failed:" + error;
		ERR_PRINT(vformat("BoneVAT: failed to load SAT asset '%s': %s", p_path, error));
		return;
	}
	if (bonevat_asset.is_valid()) {
		const int clip_index = bonevat_asset->find_clip(StringName(asset->clip));
		if (clip_index < 0) {
			bonevat_sat_status = "failed:clip_missing_in_vat_asset";
			ERR_PRINT(vformat("BoneVAT: SAT asset '%s' clip '%s' not found in bound VAT asset.", p_path, asset->clip));
			return;
		}
		const double asset_duration = bonevat_asset->clips[clip_index].duration;
		const double tolerance = std::max(0.05, std::fabs(asset_duration) * 0.02);
		if (std::fabs(asset_duration - asset->duration) > tolerance) {
			bonevat_sat_status = "failed:duration_mismatch";
			ERR_PRINT(vformat("BoneVAT: SAT asset '%s' duration %.4f differs from VAT clip '%s' duration %.4f.", p_path, asset->duration, asset->clip, asset_duration));
			return;
		}
	}
	Ref<ImageTexture> texture = ImageTexture::create_from_image(asset->image);
	if (texture.is_null()) {
		bonevat_sat_status = "failed:texture_create";
		ERR_PRINT(vformat("BoneVAT: failed to create SAT atlas texture for '%s'.", p_path));
		return;
	}
	bonevat_sat_asset_path = p_path;
	bonevat_sat_asset = asset;
	bonevat_sat_texture = texture;
	bonevat_sat_status = "bound";
}

Dictionary Skeleton3D::bonevat_get_sat_asset_info() const {
	return BoneVAT::sat_asset_to_dictionary(bonevat_sat_asset);
}

void Skeleton3D::bonevat_set_temporal_sat_asset_path(const String &p_path) {
	bonevat_temporal_sat_asset_path = String();
	bonevat_temporal_sat_asset = Ref<BoneVAT::TemporalSdfAsset>();
	bonevat_temporal_sat_texture = Ref<ImageTexture>();
	bonevat_temporal_sat_status = "unbound";
	if (p_path.is_empty()) {
		return;
	}
	String error;
	Ref<BoneVAT::TemporalSdfAsset> asset = BoneVAT::load_temporal_sdf_asset(p_path, error);
	if (asset.is_null()) {
		bonevat_temporal_sat_status = "failed:" + error;
		ERR_PRINT(vformat("BoneVAT: failed to load temporal SAT asset '%s': %s", p_path, error));
		return;
	}
	if (bonevat_asset.is_valid()) {
		const int clip_index = bonevat_asset->find_clip(StringName(asset->clip));
		if (clip_index < 0) {
			bonevat_temporal_sat_status = "failed:clip_missing_in_vat_asset";
			ERR_PRINT(vformat("BoneVAT: temporal SAT asset '%s' clip '%s' not found in bound VAT asset.", p_path, asset->clip));
			return;
		}
		const BoneVAT::Clip &clip = bonevat_asset->clips[clip_index];
		const double tolerance = std::max(0.05, std::fabs(clip.duration) * 0.02);
		if (std::fabs(clip.duration - asset->duration) > tolerance) {
			bonevat_temporal_sat_status = "failed:duration_mismatch";
			ERR_PRINT(vformat("BoneVAT: temporal SAT asset '%s' duration %.4f differs from VAT clip '%s' duration %.4f.", p_path, asset->duration, asset->clip, clip.duration));
			return;
		}
		if (clip.looping != asset->looping) {
			bonevat_temporal_sat_status = "failed:looping_mismatch";
			ERR_PRINT(vformat("BoneVAT: temporal SAT asset '%s' looping differs from VAT clip '%s'.", p_path, asset->clip));
			return;
		}
	}
	Ref<ImageTexture> texture = ImageTexture::create_from_image(asset->image);
	if (texture.is_null()) {
		bonevat_temporal_sat_status = "failed:texture_create";
		ERR_PRINT(vformat("BoneVAT: failed to create temporal SAT atlas texture for '%s'.", p_path));
		return;
	}
	bonevat_temporal_sat_asset_path = p_path;
	bonevat_temporal_sat_asset = asset;
	bonevat_temporal_sat_texture = texture;
	bonevat_temporal_sat_status = "bound";
}

Dictionary Skeleton3D::bonevat_get_temporal_sat_asset_info() const {
	return BoneVAT::temporal_asset_to_dictionary(bonevat_temporal_sat_asset);
}

Dictionary Skeleton3D::bonevat_get_timeline_state() const {
	if (bonevat_passive_player != nullptr) {
		AnimationPlayer::sync_passive_vat_for_skeleton(const_cast<Skeleton3D *>(this));
	}
	Dictionary state;
	const bool available = bonevat_timeline_source != "none" && bonevat_timeline.clip != StringName();
	const double phase = available ? BoneVAT::get_timeline_phase(bonevat_timeline) : 0.0;
	state["available"] = available;
	state["clip"] = String(bonevat_timeline.clip);
	state["clip_index"] = bonevat_timeline.clip_index;
	state["time"] = bonevat_timeline.time;
	state["duration"] = bonevat_timeline.duration;
	state["phase"] = phase;
	state["playback_speed"] = bonevat_timeline.playback_speed;
	state["looping"] = bonevat_timeline.looping;
	state["playing"] = bonevat_timeline.playing;
	state["paused"] = !bonevat_timeline.playing;
	state["blend_state"] = bonevat_timeline.blend_state;
	state["procedural"] = bonevat_timeline.procedural;
	state["source"] = String(bonevat_timeline_source);
	state["effective_resolver"] = bonevat_get_effective_resolver();
	state["queue_count"] = int(bonevat_queue_count);
	state["last_status"] = bonevat_last_status;
	return state;
}

double Skeleton3D::bonevat_get_timeline_phase() const {
	if (bonevat_passive_player != nullptr) {
		AnimationPlayer::sync_passive_vat_for_skeleton(const_cast<Skeleton3D *>(this));
	}
	if (bonevat_timeline_source == "none" || bonevat_timeline.clip == StringName()) {
		return 0.0;
	}
	return BoneVAT::get_timeline_phase(bonevat_timeline);
}

Dictionary Skeleton3D::bonevat_sample_timeline(int p_sample_count) const {
	if (bonevat_passive_player != nullptr) {
		AnimationPlayer::sync_passive_vat_for_skeleton(const_cast<Skeleton3D *>(this));
	}
	const BoneVAT::TimelineSample sample = BoneVAT::compute_timeline_sample(bonevat_timeline, p_sample_count);
	Dictionary result;
	result["valid"] = sample.valid;
	result["clip"] = String(sample.clip);
	result["phase"] = sample.phase;
	result["time"] = sample.time;
	result["index0"] = sample.index0;
	result["index1"] = sample.index1;
	result["alpha"] = sample.alpha;
	result["sample_count"] = sample.sample_count;
	return result;
}

Dictionary Skeleton3D::bonevat_query_shadow_timeline() const {
	Dictionary result = bonevat_get_timeline_state();
	const String clip_name = String(bonevat_timeline.clip);
	const bool sat_bound = bonevat_sat_asset.is_valid();
	const String sat_clip = sat_bound ? bonevat_sat_asset->clip : String();
	const bool sat_clip_match = sat_bound && sat_clip == clip_name;
	result["sat_bound"] = sat_bound;
	result["sat_status"] = bonevat_sat_status;
	result["sat_clip"] = sat_clip;
	result["sat_clip_match"] = sat_clip_match;
	result["sat_frames"] = sat_bound ? bonevat_sat_asset->frames : 0;
	if (sat_clip_match) {
		const double phase = double(result["phase"]);
		int sat_frame = int(std::floor(phase * double(bonevat_sat_asset->frames)));
		if (sat_frame < 0) {
			sat_frame = 0;
		} else if (sat_frame >= bonevat_sat_asset->frames) {
			sat_frame = bonevat_sat_asset->frames - 1;
		}
		result["sat_frame"] = sat_frame;
	} else {
		result["sat_frame"] = 0;
	}
	const bool temporal_bound = bonevat_temporal_sat_asset.is_valid();
	const String temporal_clip = temporal_bound ? bonevat_temporal_sat_asset->clip : String();
	const bool temporal_clip_match = temporal_bound && temporal_clip == clip_name;
	result["temporal_bound"] = temporal_bound;
	result["temporal_status"] = bonevat_temporal_sat_status;
	result["temporal_clip"] = temporal_clip;
	result["temporal_clip_match"] = temporal_clip_match;
	result["temporal_frames"] = temporal_bound ? bonevat_temporal_sat_asset->frames : 0;
	result["sample_status"] = "no_asset";
	result["sample_count"] = 0;
	result["sample_index0"] = 0;
	result["sample_index1"] = 0;
	result["sample_alpha"] = 0.0;
	if (!temporal_bound) {
		return result;
	}
	if (!temporal_clip_match) {
		result["sample_status"] = "clip_mismatch";
		return result;
	}
	if (!bool(result["available"])) {
		result["sample_status"] = "no_timeline";
		return result;
	}
	const BoneVAT::TimelineSample sample = BoneVAT::compute_timeline_sample(bonevat_timeline, bonevat_temporal_sat_asset->frames);
	if (!sample.valid) {
		result["sample_status"] = "invalid_timeline";
		return result;
	}
	result["sample_status"] = "ok";
	result["sample_count"] = sample.sample_count;
	result["sample_index0"] = sample.index0;
	result["sample_index1"] = sample.index1;
	result["sample_alpha"] = sample.alpha;
	return result;
}

bool Skeleton3D::bonevat_can_use_vat(const StringName &p_clip_name) const {
	if (!BoneVAT::is_vat_requested(bonevat_resolver_mode)) {
		return false;
	}
	if (bonevat_asset.is_null() || !bonevat_asset_rid.is_valid()) {
		return false;
	}
	if (p_clip_name == StringName() || _bonevat_resolve_clip_index(p_clip_name) < 0) {
		return false;
	}
	return true;
}

bool Skeleton3D::_bonevat_ensure_gpu_setup(int p_clip_index) {
	const uint32_t bone_count = bones.size();
	if (bone_count == 0 || bone_count > GDR::ANIMATION_MAX_BONES || pose_capacity < bone_count) {
		return false;
	}
	if (skin_bindings.size() != 1) {
		return false;
	}
	SkinReference *binding = nullptr;
	for (SkinReference *E : skin_bindings) {
		binding = E;
		break;
	}
	if (binding == nullptr || !binding->skin.is_valid() || !binding->skeleton.is_valid()) {
		return false;
	}
	const Skin *skin = binding->skin.operator->();
	if (skin->get_bind_count() != int(bone_count)) {
		return false;
	}
	const bool same_setup = gdr_anim_instance.is_valid() && gdr_anim_setup_is_vat &&
			gdr_anim_setup_skeleton_version == version &&
			gdr_anim_setup_pose_serial == gdr_pose_change_serial &&
			bonevat_anim_clip_index == p_clip_index &&
			gdr_anim_binding == binding &&
			gdr_anim_binding_skeleton == binding->skeleton;
	if (same_setup) {
		return true;
	}
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs == nullptr) {
		return false;
	}
	if (!gdr_anim_instance.is_valid()) {
		gdr_anim_instance = rs->gdr_animation_instance_create();
		if (!gdr_anim_instance.is_valid()) {
			return false;
		}
		gdr_anim_setup_skeleton_version = 0;
	}
	const Bone *bones_ptr = bones.ptr();
	for (uint32_t b = 0; b < bone_count; b++) {
		int resolved = -1;
		const StringName bind_name = skin->get_bind_name(int(b));
		if (bind_name != StringName()) {
			for (uint32_t j = 0; j < bone_count; j++) {
				if (bones_ptr[j].name == bind_name) {
					resolved = int(j);
					break;
				}
			}
		} else {
			const int bind_bone = skin->get_bind_bone(int(b));
			if (bind_bone >= 0 && bind_bone < int(bone_count)) {
				resolved = bind_bone;
			}
		}
		if (resolved != int(b)) {
			return false;
		}
	}
	Vector<int> parents;
	Vector<float> rest_pose;
	Vector<float> bind_pose;
	parents.resize(bone_count);
	rest_pose.resize(bone_count * 10);
	bind_pose.resize(bone_count * 12);
	for (uint32_t b = 0; b < bone_count; b++) {
		parents.set(b, bone_parents[b]);
		const Transform3D &rest = bones_ptr[b].rest;
		const int base = int(b * 10);
		rest_pose.set(base + 0, rest.origin.x);
		rest_pose.set(base + 1, rest.origin.y);
		rest_pose.set(base + 2, rest.origin.z);
		const Quaternion q = rest.basis.get_rotation_quaternion();
		rest_pose.set(base + 3, q.x);
		rest_pose.set(base + 4, q.y);
		rest_pose.set(base + 5, q.z);
		rest_pose.set(base + 6, q.w);
		const Vector3 s = rest.basis.get_scale();
		rest_pose.set(base + 7, s.x);
		rest_pose.set(base + 8, s.y);
		rest_pose.set(base + 9, s.z);
		const Transform3D t = skin->get_bind_pose(int(b));
		const int bind_base = int(b * 12);
		bind_pose.set(bind_base + 0, t.basis.rows[0][0]);
		bind_pose.set(bind_base + 1, t.basis.rows[0][1]);
		bind_pose.set(bind_base + 2, t.basis.rows[0][2]);
		bind_pose.set(bind_base + 3, t.origin.x);
		bind_pose.set(bind_base + 4, t.basis.rows[1][0]);
		bind_pose.set(bind_base + 5, t.basis.rows[1][1]);
		bind_pose.set(bind_base + 6, t.basis.rows[1][2]);
		bind_pose.set(bind_base + 7, t.origin.y);
		bind_pose.set(bind_base + 8, t.basis.rows[2][0]);
		bind_pose.set(bind_base + 9, t.basis.rows[2][1]);
		bind_pose.set(bind_base + 10, t.basis.rows[2][2]);
		bind_pose.set(bind_base + 11, t.origin.z);
	}
	bonevat_gpu_parents = parents;
	bonevat_gpu_rest_pose = rest_pose;
	bonevat_gpu_bind_pose = bind_pose;
	rs->bonevat_animation_instance_setup(gdr_anim_instance, bonevat_asset_rid, p_clip_index, int(bone_count), parents, rest_pose, binding->skeleton, bind_pose);
	gdr_anim_setup_is_vat = true;
	bonevat_anim_clip_index = p_clip_index;
	gdr_anim_clip = RID();
	gdr_anim_clip_revision = 0;
	gdr_anim_setup_skeleton_version = version;
	gdr_anim_setup_pose_serial = gdr_pose_change_serial;
	gdr_anim_binding = binding;
	gdr_anim_binding_skeleton = binding->skeleton;
	gdr_anim_lod_slot = GDR::animation_lod_get_or_create_slot(binding->skeleton);
	if (gdr_attachment_props_gpu_registered) {
		_gdr_unregister_attachment_props();
	}
	gdr_cpu_mask_valid = false;
	return true;
}

bool Skeleton3D::bonevat_passive_queue_gpu_frame(int p_clip_index, double p_time, bool p_attachment_gpu_ready) {
	GodotProfileZone("Skeleton3D::bonevat_passive_queue_gpu_frame");
	RuntimeProfileZone(RuntimeProfiler::SUB_BONEVAT_QUEUE_GPU);
#ifndef REAL_T_IS_DOUBLE
	const uint32_t bone_count = bones.size();
	if (bone_count == 0 || bone_count > GDR::ANIMATION_MAX_BONES || pose_capacity < bone_count || skin_bindings.size() != 1) {
		return false;
	}
	if (gdr_cpu_pose_frames < 2 || updating || modifier_updating || (update_flags & UPDATE_FLAG_MODIFIER) != 0 || !modifiers.is_empty() || disabled_bone_count > 0) {
		return false;
	}
	if (show_rest_only || rest_dirty || global_pose_override_active > 0 || skin_scaled_bone_count > 0) {
		return false;
	}
	if (has_connections_fast(SceneStringName(skeleton_updated)) || has_connections_fast(SceneStringName(pose_updated))) {
		return false;
	}
	if (!gdr_anim_instance.is_valid() || !gdr_anim_setup_is_vat || gdr_anim_setup_skeleton_version != version ||
			gdr_anim_setup_pose_serial != gdr_pose_change_serial || bonevat_anim_clip_index != p_clip_index) {
		return false;
	}
	if (!gdr_cpu_mask_valid) {
		return false;
	}
	if (gdr_anim_setup_is_vat && gdr_attachment_gpu_transform_ready != p_attachment_gpu_ready) {
		if (gdr_attachment_props_gpu_registered) {
			_gdr_unregister_attachment_props();
		}
		gdr_attachment_gpu_transform_ready = p_attachment_gpu_ready;
		gdr_cpu_mask_valid = false;
		return false;
	}
	// Passive queue validation already proved there are no skeleton_updated or
	// pose_updated listeners. Complete GPU updates and attachment-chain emits
	// directly in flush_pending_pose_updates(); queueing a deferred notification
	// per due skeleton only adds a call-queue entry and per-skeleton dispatch.
	gdr_anim_time = p_time;
	gdr_gpu_animation_pending = true;
	gdr_gpu_animation_active = false;
	_make_dirty(true);
	bonevat_queue_count++;
	if (bonevat_last_status != "queued") {
		bonevat_last_status = "queued";
	}
	return true;
#else
	(void)p_clip_index;
	(void)p_time;
	return false;
#endif
}

bool Skeleton3D::bonevat_queue_gpu_animation(const StringName &p_clip_name, double p_time, bool p_idle_callback, double p_playback_speed, bool p_playing) {
#ifndef REAL_T_IS_DOUBLE
	struct BoneVatBatchGuard {
		Skeleton3D *skeleton;
		bool keep = false;
		~BoneVatBatchGuard() {
			if (!keep) {
				BoneVatBatch::deactivate_skeleton(skeleton);
			}
		}
	} batch_guard{ this };
	if (bonevat_asset.is_null() || !bonevat_asset_rid.is_valid()) {
		bonevat_last_status = "no_asset";
		return false;
	}
	if (!BoneVAT::is_vat_requested(bonevat_resolver_mode)) {
		bonevat_last_status = "legacy_mode";
		return false;
	}
	const int clip_index = _bonevat_resolve_clip_index(p_clip_name);
	if (clip_index < 0) {
		bonevat_last_status = "clip_missing";
		return false;
	}
	if (!is_inside_tree() || !Thread::is_main_thread()) {
		return false;
	}
	if (gdr_cpu_pose_frames < 2) {
		bonevat_last_status = "warmup";
		return false;
	}
	if (updating || modifier_updating || (update_flags & UPDATE_FLAG_MODIFIER) != 0) {
		return false;
	}
	if (show_rest_only || rest_dirty || global_pose_override_active > 0 || skin_scaled_bone_count > 0) {
		return false;
	}
	if (modifiers_dirty) {
		_find_modifiers();
	}
	if (!modifiers.is_empty() || disabled_bone_count > 0) {
		return false;
	}
	if (bones.size() == 0 || uint32_t(bones.size()) > GDR::ANIMATION_MAX_BONES || pose_capacity < bones.size()) {
		return false;
	}
	if (skin_bindings.size() != 1) {
		bonevat_last_status = "skin_bindings_" + itos(skin_bindings.size());
		return false;
	}
	if (has_connections_fast(SceneStringName(skeleton_updated)) || has_connections_fast(SceneStringName(pose_updated))) {
		bonevat_last_status = "signal_connected";
		return false;
	}
	if (!_bonevat_ensure_gpu_setup(clip_index)) {
		bonevat_last_status = "setup_failed";
		return false;
	}
	_gdr_sync_attachment_gpu_readiness();
	if (!gdr_cpu_mask_valid) {
		_gdr_build_cpu_bone_mask();
	}
	gdr_anim_time = p_time;
	gdr_gpu_animation_pending = true;
	gdr_gpu_animation_active = false;
	const bool direct_idle_update = p_idle_callback && !gdr_has_cpu_bone_mask() &&
			(bone_attachments.is_empty() || gdr_are_attachment_props_gpu_owned()) &&
			!has_connections_fast(SceneStringName(skeleton_updated));
	_make_dirty(direct_idle_update);
	batch_guard.keep = true;
	BoneVatBatch::sync_skeleton(this, bonevat_asset_rid, bonevat_asset, clip_index, p_time, p_playback_speed, bonevat_gpu_parents, bonevat_gpu_rest_pose, bonevat_gpu_bind_pose);
	bonevat_queue_count++;
	if (bonevat_last_status != "queued") {
		bonevat_last_status = "queued";
	}
	const BoneVAT::Clip &clip = bonevat_asset->clips[clip_index];
	bonevat_update_timeline(p_clip_name, p_time, clip.duration, clip.looping, p_playback_speed, p_playing, "vat");
	return true;
#else
	(void)p_clip_name;
	(void)p_time;
	(void)p_idle_callback;
	(void)p_playback_speed;
	(void)p_playing;
	return false;
#endif
}

bool Skeleton3D::bonevat_can_sync_skipped_frame(const StringName &p_clip_name) const {
	if (!BoneVAT::is_vat_requested(bonevat_resolver_mode)) {
		return false;
	}
	if (bonevat_asset.is_null() || !bonevat_asset_rid.is_valid() || bonevat_gpu_parents.is_empty()) {
		return false;
	}
	if (p_clip_name == StringName() || _bonevat_resolve_clip_index(p_clip_name) < 0) {
		return false;
	}
	return true;
}

bool Skeleton3D::bonevat_sync_skipped_frame(const StringName &p_clip_name, double p_time, double p_playback_speed, bool p_playing) {
	if (!bonevat_can_sync_skipped_frame(p_clip_name)) {
		return false;
	}
	const int clip_index = _bonevat_resolve_clip_index(p_clip_name);
	if (clip_index < 0) {
		return false;
	}
	BoneVatBatch::sync_skeleton(this, bonevat_asset_rid, bonevat_asset, clip_index, p_time, p_playback_speed, bonevat_gpu_parents, bonevat_gpu_rest_pose, bonevat_gpu_bind_pose);
	const BoneVAT::Clip &clip = bonevat_asset->clips[clip_index];
	bonevat_update_timeline(p_clip_name, p_time, clip.duration, clip.looping, p_playback_speed, p_playing, "vat");
	return true;
}

/**
 * Queues this skeleton for GPU animation evaluation in the current batch.
 *
 * Purpose: Called by AnimationMixer::_try_fast_single_animation() when the
 * GDR gpu_animation stage is enabled. On success the skeleton's full pose/FK
 * and skin compose are produced on the GPU into the skeleton atlas, while the
 * CPU only samples/finalizes BoneAttachment chains.
 * Parameters: p_clip - registered clip RID; p_clip_revision - clip revision;
 * p_time - clip time in seconds; p_bindings - per-bone track mapping/initial
 * pose from AnimationMixer.
 * Returns: true when queued; false to run the exact CPU path.
 * Side effects: May allocate/update GPU setup, builds the CPU bone mask, marks
 * the skeleton dirty and queues its deferred skeleton update notification.
 * Thread safety: Main thread only.
 * Performance: O(bones) validation; setup upload only on change.
 * Limitations: Safe subset only (see _gdr_can_use_gpu_animation()).
 */
bool Skeleton3D::gdr_queue_gpu_animation(RID p_clip, uint64_t p_clip_revision, double p_time, const LocalVector<GDR::AnimationBoneTrack> &p_bindings, bool p_prevalidated, bool p_idle_callback) {
#ifndef REAL_T_IS_DOUBLE
	if (!p_prevalidated) {
		if (!GDR::is_stage_enabled(GDR::STAGE_GPU_ANIMATION)) {
			return false;
		}
		if (!_gdr_can_use_gpu_animation()) {
			return false;
		}
	}
	if (!_gdr_ensure_gpu_animation_setup(p_clip, p_clip_revision, p_bindings)) {
		return false;
	}
	if (!gdr_cpu_mask_valid) {
		_gdr_build_cpu_bone_mask();
	}
	gdr_anim_time = p_time;
	gdr_gpu_animation_pending = true;
	gdr_gpu_animation_active = false;
	// When every attachment is already GPU-owned (or there are none) and no
	// skeleton_updated listener exists, the deferred notification's GPU-active
	// fast path only clears internal dirty/update flags and emits nothing. Let
	// flush_pending_pose_updates() do that directly and skip the per-skeleton
	// deferred call, which is only queued for idle internal-process callbacks
	// where the enclosing process group is guaranteed to flush this batch.
	const bool direct_idle_update = p_idle_callback && !gdr_has_cpu_bone_mask() &&
			(bone_attachments.is_empty() || gdr_are_attachment_props_gpu_owned()) &&
			!has_connections_fast(SceneStringName(skeleton_updated));
	_make_dirty(direct_idle_update);
	return true;
#else
	return false;
#endif
}

/**
 * See skeleton_3d.h: clears the animation LOD scheduler state.
 *
 * Purpose: Forces the next eligible callback to evaluate immediately after a
 * fallback/disable transition or stage change, preventing stale schedule state
 * from suppressing required pose updates.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Resets scheduler schedule state in the scheduler module while
 * preserving the permanent phase identity.
 * Thread safety: Main thread only.
 * Performance: O(1).
 * Limitations: Does not modify playback time, pose data or GPU animation setup.
 */
void Skeleton3D::gdr_animation_lod_reset() {
	GDR::animation_scheduler_reset_state(gdr_anim_lod_sched);
}

/**
 * See skeleton_3d.h: decides whether to skip GPU animation evaluation this
 * callback.
 *
 * Purpose: Implements the proof-of-concept scheduler: animation LOD is driven
 * by the renderer-published effective mesh LOD level (minimum selected mesh LOD
 * across visible instances bound to this skeleton); off-screen mapped
 * skeletons use the profile's lowest frequency, level 0 stays unthrottled, and
 * unknown/ineligible paths keep the exact existing full-rate behaviour.
 * Parameters: p_clip - registered GPU clip RID; p_clip_revision - clip revision;
 * p_time - current absolute playback time; p_delta - callback delta; p_allow_lod
 * - true only for idle internal process callbacks; p_prevalidated - true when
 * the caller already checked stage/readiness/scheduler preconditions.
 * Returns: true to skip GPU animation queueing/pose apply for this callback;
 * false when evaluation is due or exact fallback is required.
 * Side effects: Updates scheduler timers/state for this skeleton.
 * Thread safety: Main thread only.
 * Performance: O(1) plus one snapshot lookup; no allocation.
 * Limitations: POC fast path only; requires _gdr_can_use_gpu_animation() and
 * single skin binding; does not weaken any existing eligibility guard.
 */
bool Skeleton3D::gdr_animation_lod_should_skip(RID p_clip, uint64_t p_clip_revision, double p_time, double p_delta, bool p_allow_lod, bool p_prevalidated, bool *r_gpu_eligible) {
#ifndef REAL_T_IS_DOUBLE
	if (r_gpu_eligible != nullptr) {
		*r_gpu_eligible = false;
	}
	GDR::record_animation_lod_check();
	if (!p_allow_lod) {
		GDR::record_animation_lod_fallback(1);
		gdr_animation_lod_reset();
		return false;
	}
	if (!p_prevalidated) {
		if (!GDR::is_stage_enabled(GDR::STAGE_GPU_ANIMATION_LOD) ||
				!GDR::is_stage_enabled(GDR::STAGE_GPU_ANIMATION) || !GDR::animation_scheduler_is_enabled()) {
			GDR::record_animation_lod_fallback(1);
			gdr_animation_lod_reset();
			return false;
		}
		if (!GDR::is_gpu_animation_ready()) {
			// Transient renderer readiness loss falls back to exact existing
			// full-rate processing, but keep the last schedule so a brief
			// readiness flicker does not force every returning frame due.
			GDR::record_animation_lod_fallback(4);
			return false;
		}
	}
	if (!_gdr_can_use_gpu_animation(p_prevalidated)) {
		GDR::record_animation_lod_fallback(2);
		gdr_animation_lod_reset();
		return false;
	}
	const RID &skeleton_rid = gdr_gpu_anim_structure_skeleton_rid;
	if (!skeleton_rid.is_valid()) {
		gdr_animation_lod_reset();
		return false;
	}
	if (r_gpu_eligible != nullptr) {
		*r_gpu_eligible = true;
	}

	const GDR::AnimationLodProfile profile = GDR::get_animation_lod_profile();
	const uint8_t profile_id = uint8_t(profile);
	const uint8_t max_level = uint8_t(GDR::get_animation_lod_max_level());
	uint8_t snapshot_level = 0;
	if (gdr_anim_lod_slot == UINT32_MAX) {
		gdr_anim_lod_slot = GDR::animation_lod_get_or_create_slot(skeleton_rid);
		gdr_anim_lod_slot_handle = GDR::animation_lod_get_slot_handle(gdr_anim_lod_slot);
	} else if (gdr_anim_lod_slot_handle == nullptr) {
		gdr_anim_lod_slot_handle = GDR::animation_lod_get_slot_handle(gdr_anim_lod_slot);
	}
	const uint64_t snapshot_epoch = GDR::animation_scheduler_frame_animation_lod_epoch();
	const GDR::AnimationLodVisibility visibility = (snapshot_epoch != 0 && gdr_anim_lod_slot_handle != nullptr) ?
			GDR::animation_lod_read_slot_snapshot(gdr_anim_lod_slot_handle, snapshot_epoch, snapshot_level) :
			GDR::get_animation_lod_visibility(gdr_anim_lod_slot, snapshot_level);
	uint8_t level = 0;
	if (visibility == GDR::ANIMATION_LOD_VISIBILITY_VISIBLE) {
		level = MIN(snapshot_level, max_level);
	} else if (visibility == GDR::ANIMATION_LOD_VISIBILITY_OFFSCREEN) {
		// Keep off-screen animations alive at the profile's lowest frequency so
		// playback remains temporally consistent when the camera looks back.
		level = max_level;
	} else {
		// Not yet classified by the renderer: conservative full-rate fallback.
		level = 0;
	}
	const bool is_offscreen = visibility == GDR::ANIMATION_LOD_VISIBILITY_OFFSCREEN;

	const double hz = GDR::get_animation_lod_update_hz(level);
	const double interval = hz > 0.0 ? 1.0 / hz : 0.0;

	GDR::AnimationSchedulerRequest req;
	req.stable_id = uint64_t(get_instance_id());
	req.playback_time = p_time;
	req.lod_interval = interval;
	req.level = level;
	req.profile = profile_id;
	req.clip = p_clip;
	req.clip_revision = p_clip_revision;
	req.is_offscreen = is_offscreen;
	// p_delta is intentionally not used for scheduling intervals: the module
	// uses the monotonic frame clock and current playback time for sampling.
	(void)p_delta;

	const GDR::AnimationSchedulerDecision decision = GDR::animation_scheduler_should_skip(gdr_anim_lod_sched, req);
	return decision != GDR::ANIMATION_SCHEDULER_EVALUATE;
#else
	return false;
#endif
}

/**
 * Computes CPU global affines for bones in the attachment-chain mask.
 *
 * Purpose: Replaces full CPU FK for GPU-animated skeletons while keeping exact
 * global transforms for BoneAttachment3D bones and their ancestors.
 * Parameters: None (reads pose/local state and gdr_cpu_bone_mask).
 * Returns: Nothing.
 * Side effects: Updates local/global affine SoA and clears nested-set dirty
 * flags for masked bones.
 * Thread safety: Main thread only.
 * Performance: O(bones) scan in topological order; O(chain) math.
 * Limitations: Mask must include every ancestor of each masked bone.
 */
void Skeleton3D::_gdr_compute_cpu_chain_globals() {
	if (gdr_cpu_bone_order.is_empty()) {
		return;
	}
	const uint32_t cap = pose_capacity;
	const float *pose_ptr = pose_soa.ptr();
	float *local_ptr = local_affine_soa.ptr();
	float *global_ptr = global_affine_soa.ptr();
	uint8_t *local_dirty = bone_local_affine_dirty.ptr();
	for (const int bone : gdr_cpu_bone_order) {
		if (local_dirty[bone]) {
			const float qx = pose_ptr[POSE_QX * cap + bone];
			const float qy = pose_ptr[POSE_QY * cap + bone];
			const float qz = pose_ptr[POSE_QZ * cap + bone];
			const float qw = pose_ptr[POSE_QW * cap + bone];
			const float d = qx * qx + qy * qy + qz * qz + qw * qw;
			const float quat_scale = 2.0f / d;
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
			const float sx = pose_ptr[POSE_SX * cap + bone];
			const float sy = pose_ptr[POSE_SY * cap + bone];
			const float sz = pose_ptr[POSE_SZ * cap + bone];
			local_ptr[AFF_M00 * cap + bone] = (1.0f - (yy + zz)) * sx;
			local_ptr[AFF_M01 * cap + bone] = (xy - wz) * sy;
			local_ptr[AFF_M02 * cap + bone] = (xz + wy) * sz;
			local_ptr[AFF_TX * cap + bone] = pose_ptr[POSE_PX * cap + bone];
			local_ptr[AFF_M10 * cap + bone] = (xy + wz) * sx;
			local_ptr[AFF_M11 * cap + bone] = (1.0f - (xx + zz)) * sy;
			local_ptr[AFF_M12 * cap + bone] = (yz - wx) * sz;
			local_ptr[AFF_TY * cap + bone] = pose_ptr[POSE_PY * cap + bone];
			local_ptr[AFF_M20 * cap + bone] = (xz - wy) * sx;
			local_ptr[AFF_M21 * cap + bone] = (yz + wx) * sy;
			local_ptr[AFF_M22 * cap + bone] = (1.0f - (xx + yy)) * sz;
			local_ptr[AFF_TZ * cap + bone] = pose_ptr[POSE_PZ * cap + bone];
			local_dirty[bone] = 0;
		}
		const float l00 = local_ptr[AFF_M00 * cap + bone];
		const float l01 = local_ptr[AFF_M01 * cap + bone];
		const float l02 = local_ptr[AFF_M02 * cap + bone];
		const float ltx = local_ptr[AFF_TX * cap + bone];
		const float l10 = local_ptr[AFF_M10 * cap + bone];
		const float l11 = local_ptr[AFF_M11 * cap + bone];
		const float l12 = local_ptr[AFF_M12 * cap + bone];
		const float lty = local_ptr[AFF_TY * cap + bone];
		const float l20 = local_ptr[AFF_M20 * cap + bone];
		const float l21 = local_ptr[AFF_M21 * cap + bone];
		const float l22 = local_ptr[AFF_M22 * cap + bone];
		const float ltz = local_ptr[AFF_TZ * cap + bone];
		const int parent = bone_parents[bone];
		if (parent >= 0) {
			const float pa00 = global_ptr[AFF_M00 * cap + parent];
			const float pa01 = global_ptr[AFF_M01 * cap + parent];
			const float pa02 = global_ptr[AFF_M02 * cap + parent];
			const float patx = global_ptr[AFF_TX * cap + parent];
			const float pa10 = global_ptr[AFF_M10 * cap + parent];
			const float pa11 = global_ptr[AFF_M11 * cap + parent];
			const float pa12 = global_ptr[AFF_M12 * cap + parent];
			const float paty = global_ptr[AFF_TY * cap + parent];
			const float pa20 = global_ptr[AFF_M20 * cap + parent];
			const float pa21 = global_ptr[AFF_M21 * cap + parent];
			const float pa22 = global_ptr[AFF_M22 * cap + parent];
			const float patz = global_ptr[AFF_TZ * cap + parent];
			global_ptr[AFF_M00 * cap + bone] = (pa00 * l00 + pa01 * l10) + pa02 * l20;
			global_ptr[AFF_M01 * cap + bone] = (pa00 * l01 + pa01 * l11) + pa02 * l21;
			global_ptr[AFF_M02 * cap + bone] = (pa00 * l02 + pa01 * l12) + pa02 * l22;
			global_ptr[AFF_TX * cap + bone] = ((pa00 * ltx + pa01 * lty) + pa02 * ltz) + patx;
			global_ptr[AFF_M10 * cap + bone] = (pa10 * l00 + pa11 * l10) + pa12 * l20;
			global_ptr[AFF_M11 * cap + bone] = (pa10 * l01 + pa11 * l11) + pa12 * l21;
			global_ptr[AFF_M12 * cap + bone] = (pa10 * l02 + pa11 * l12) + pa12 * l22;
			global_ptr[AFF_TY * cap + bone] = ((pa10 * ltx + pa11 * lty) + pa12 * ltz) + paty;
			global_ptr[AFF_M20 * cap + bone] = (pa20 * l00 + pa21 * l10) + pa22 * l20;
			global_ptr[AFF_M21 * cap + bone] = (pa20 * l01 + pa21 * l11) + pa22 * l21;
			global_ptr[AFF_M22 * cap + bone] = (pa20 * l02 + pa21 * l12) + pa22 * l22;
			global_ptr[AFF_TZ * cap + bone] = ((pa20 * ltx + pa21 * lty) + pa22 * ltz) + patz;
		} else {
			global_ptr[AFF_M00 * cap + bone] = l00;
			global_ptr[AFF_M01 * cap + bone] = l01;
			global_ptr[AFF_M02 * cap + bone] = l02;
			global_ptr[AFF_TX * cap + bone] = ltx;
			global_ptr[AFF_M10 * cap + bone] = l10;
			global_ptr[AFF_M11 * cap + bone] = l11;
			global_ptr[AFF_M12 * cap + bone] = l12;
			global_ptr[AFF_TY * cap + bone] = lty;
			global_ptr[AFF_M20 * cap + bone] = l20;
			global_ptr[AFF_M21 * cap + bone] = l21;
			global_ptr[AFF_M22 * cap + bone] = l22;
			global_ptr[AFF_TZ * cap + bone] = ltz;
		}
		bone_global_pose_dirty[bone_nested_offsets[bone]] = false;
	}
}

void Skeleton3D::_gdr_compute_cpu_chain_chunk(void *p_userdata, uint32_t p_chunk_index) {
	GdrChainChunkData *data = static_cast<GdrChainChunkData *>(p_userdata);
	const uint32_t begin = uint32_t((uint64_t)p_chunk_index * data->count / data->chunk_count);
	const uint32_t end = uint32_t((uint64_t)(p_chunk_index + 1) * data->count / data->chunk_count);
	for (uint32_t i = begin; i < end; i++) {
		data->items[i]->_gdr_compute_cpu_chain_globals();
	}
}

/**
 * Flushes queued GPU animation skeletons as one compute batch.
 *
 * Purpose: Dispatches GPU sampling/FK/skin compose into the skeleton atlas
 * (asynchronous, no readback), computes CPU global poses for the
 * BoneAttachment chains and marks each skeleton active so its deferred update
 * notification skips CPU FK/skin_write.
 * Parameters: p_items - skeletons queued for GPU animation this batch.
 * Returns: Nothing.
 * Side effects: Records one compute dispatch, marks skeletons GPU-owned in
 * the renderer dirty pass, updates CPU attachment-chain globals, completes
 * direct passive GPU updates by emitting attachment updates synchronously
 * after chain globals are ready, clears pending flags and sets
 * gdr_gpu_animation_active.
 * Thread safety: Main thread only.
 * Performance: One asynchronous dispatch and one parallel chain-global pass
 * for all items; per-thread scratch vectors are reused across frames.
 * Limitations: Requires valid setup instances; invalid entries fall back to
 * CPU FK on the existing pose.
 */
void Skeleton3D::_flush_gdr_gpu_animation(const LocalVector<Skeleton3D *> &p_items) {
	if (p_items.is_empty()) {
		return;
	}
	// Reuse per-thread scratch across frames: this runs once per frame on the
	// main thread and avoids reallocating the 10K-element RID/time arrays.
	static thread_local Vector<RID> ids;
	static thread_local Vector<float> times;
	static thread_local LocalVector<Skeleton3D *> chain_items;
	ids.clear();
	times.clear();
	ids.reserve(p_items.size());
	times.reserve(p_items.size());
	int valid_count = 0;
	for (uint32_t i = 0; i < p_items.size(); i++) {
		Skeleton3D *sk = p_items[i];
		if (!sk->gdr_gpu_animation_pending || !sk->gdr_anim_instance.is_valid()) {
			if (sk->gdr_gpu_update_direct_pending) {
				sk->gdr_gpu_update_direct_pending = false;
				sk->notify_deferred_thread_group(NOTIFICATION_UPDATE_SKELETON);
			}
			sk->gdr_gpu_animation_pending = false;
			sk->gdr_gpu_animation_active = false;
			continue;
		}
		ids.push_back(sk->gdr_anim_instance);
		times.push_back(float(sk->gdr_anim_time));
		valid_count++;
	}
	if (valid_count == 0) {
		return;
	}
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs != nullptr) {
		rs->gdr_animation_evaluate_batch(ids, times);
	}
	chain_items.clear();
	chain_items.reserve(p_items.size());
	for (uint32_t i = 0; i < p_items.size(); i++) {
		Skeleton3D *sk = p_items[i];
		if (!sk->gdr_gpu_animation_pending) {
			continue;
		}
		sk->gdr_gpu_animation_pending = false;
		sk->gdr_gpu_animation_active = true;
		sk->pose_precomputed = true;
		if (!sk->dirty) {
			sk->dirty = true;
		}
		sk->_gdr_register_attachment_props();
		if (sk->gdr_gpu_update_direct_pending && !sk->gdr_has_cpu_bone_mask()) {
			// Direct idle completion mirrors the NOTIFICATION_UPDATE_SKELETON
			// GPU-active fast path: clear flags and emit nothing because the
			// queueing check proved all attachments are GPU-owned (or absent)
			// and no skeleton_updated listener exists.
			sk->gdr_gpu_update_direct_pending = false;
			sk->dirty = false;
			sk->pose_precomputed = false;
			sk->update_flags = UPDATE_FLAG_NONE;
		}
		if (sk->gdr_has_cpu_bone_mask()) {
			// Direct passive entries with a CPU attachment-chain mask keep their
			// direct flag until chain globals are computed, then emit attachments
			// synchronously without a deferred skeleton notification.
			chain_items.push_back(sk);
		}
	}
	const uint32_t chain_count = chain_items.size();
	if (chain_count == 0) {
		return;
	}
#ifdef THREADS_ENABLED
	WorkerThreadPool *pool = WorkerThreadPool::get_singleton();
	if (chain_count >= 32 && pool != nullptr && pool->get_thread_count() > 1) {
		const uint32_t workers = uint32_t(pool->get_thread_count());
		const uint32_t chunk_count = MIN(chain_count, MAX(workers * 2u, 1u));
		// One task per chunk lets workers pick up remaining chunks as they
		// finish instead of serialising two chunks per task.
		const uint32_t task_count = chunk_count;
		GdrChainChunkData data;
		data.items = chain_items.ptr();
		data.count = chain_count;
		data.chunk_count = chunk_count;
		WorkerThreadPool::GroupID id = pool->add_native_group_task(&Skeleton3D::_gdr_compute_cpu_chain_chunk, &data, int(chunk_count), int(task_count), true, "Skeleton3DGPUChain");
		pool->wait_for_group_task_completion(id);
	} else
#endif
	{
		for (uint32_t i = 0; i < chain_count; i++) {
			chain_items[i]->_gdr_compute_cpu_chain_globals();
		}
	}
	for (uint32_t i = 0; i < chain_count; i++) {
		Skeleton3D *sk = chain_items[i];
		if (!sk->gdr_gpu_update_direct_pending) {
			continue;
		}
		sk->gdr_gpu_update_direct_pending = false;
		sk->dirty = false;
		sk->pose_precomputed = false;
		sk->update_flags = UPDATE_FLAG_NONE;
		if (sk->bone_attachments.is_empty() && !sk->has_connections_fast(SceneStringName(skeleton_updated))) {
			continue;
		}
		sk->updating = true;
		{
			GodotProfileZone("Skeleton3D::emit_updated");
			RuntimeProfileZone(RuntimeProfiler::SUB_SKELETON_EMIT_UPDATED);
			sk->_emit_skeleton_updated();
		}
		sk->updating = false;
	}
}

void Skeleton3D::force_update_bone_children_transforms(int p_bone_idx) {
	_force_update_bone_children_transforms(p_bone_idx);
}

void Skeleton3D::_force_update_bone_children_transforms(int p_bone_idx) const {
	GodotProfileZone("Skeleton3D::_force_update_bone_children_transforms");
	const int bone_size = bones.size();
	ERR_FAIL_INDEX(p_bone_idx, bone_size);

	_update_process_order();

	Bone *bonesptr = bones.ptr();

#ifndef DISABLE_DEPRECATED
	// When no bone has an active global pose override the deprecated no-override pose is
	// identical to the regular global pose; skip the second transform chain in that case.
	// The active override count is maintained by the override setters/reset path so
	// the common animated rig does not scan every bone twice per frame.
	bool has_pose_overrides = global_pose_override_active > 0;
	pose_global_no_override_valid = has_pose_overrides;
#else
	const bool has_pose_overrides = false;
#endif // _DISABLE_DEPRECATED
	const bool rest_now = rest_dirty;
	const bool rest_only = show_rest_only;
	const int *order = nested_set_offset_to_bone_index.ptr();

	// Full-skeleton fast path: when every parentless root is dirty, the whole
	// skeleton is dirty by the subtree-dirty invariant. Normal animated rigs hit
	// this every frame, so skip per-bone dirty tests and rest/dirty bookkeeping.
	if (!has_pose_overrides) {
		bool full_dirty = true;
		for (int i = 0; i < (int)parentless_bones.size(); i++) {
			if (!bone_global_pose_dirty[bone_nested_offsets[parentless_bones[i]]]) {
				full_dirty = false;
				break;
			}
		}
		if (full_dirty) {
			float *pose_ptr = pose_soa.ptr();
			float *local_ptr = local_affine_soa.ptr();
			float *global_ptr = global_affine_soa.ptr();
			uint8_t *local_dirty = bone_local_affine_dirty.ptr();
			const uint32_t cap = pose_capacity;
			for (int offset = 0; offset < bone_size; offset++) {
				const int current_bone_idx = order[offset];
				Bone &b = bonesptr[current_bone_idx];
				const int parent = bone_parents[current_bone_idx];
				if (rest_now) {
					b.global_rest = parent >= 0 ? bonesptr[parent].global_rest * b.rest : b.rest;
				}
				real_t l00, l01, l02, ltx, l10, l11, l12, lty, l20, l21, l22, ltz;
				if (bone_enabled_flags[current_bone_idx] && !rest_only) {
					if (local_dirty[current_bone_idx]) {
						const real_t qx = pose_ptr[POSE_QX * cap + current_bone_idx];
						const real_t qy = pose_ptr[POSE_QY * cap + current_bone_idx];
						const real_t qz = pose_ptr[POSE_QZ * cap + current_bone_idx];
						const real_t qw = pose_ptr[POSE_QW * cap + current_bone_idx];
						const real_t d = qx * qx + qy * qy + qz * qz + qw * qw;
						const real_t quat_scale = 2.0f / d;
						const real_t xs = qx * quat_scale, ys = qy * quat_scale, zs = qz * quat_scale;
						const real_t wx = qw * xs, wy = qw * ys, wz = qw * zs;
						const real_t xx = qx * xs, xy = qx * ys, xz = qx * zs;
						const real_t yy = qy * ys, yz = qy * zs, zz = qz * zs;
						const real_t sx = pose_ptr[POSE_SX * cap + current_bone_idx];
						const real_t sy = pose_ptr[POSE_SY * cap + current_bone_idx];
						const real_t sz = pose_ptr[POSE_SZ * cap + current_bone_idx];
						local_ptr[AFF_M00 * cap + current_bone_idx] = (1.0f - (yy + zz)) * sx;
						local_ptr[AFF_M01 * cap + current_bone_idx] = (xy - wz) * sy;
						local_ptr[AFF_M02 * cap + current_bone_idx] = (xz + wy) * sz;
						local_ptr[AFF_TX * cap + current_bone_idx] = pose_ptr[POSE_PX * cap + current_bone_idx];
						local_ptr[AFF_M10 * cap + current_bone_idx] = (xy + wz) * sx;
						local_ptr[AFF_M11 * cap + current_bone_idx] = (1.0f - (xx + zz)) * sy;
						local_ptr[AFF_M12 * cap + current_bone_idx] = (yz - wx) * sz;
						local_ptr[AFF_TY * cap + current_bone_idx] = pose_ptr[POSE_PY * cap + current_bone_idx];
						local_ptr[AFF_M20 * cap + current_bone_idx] = (xz - wy) * sx;
						local_ptr[AFF_M21 * cap + current_bone_idx] = (yz + wx) * sy;
						local_ptr[AFF_M22 * cap + current_bone_idx] = (1.0f - (xx + yy)) * sz;
						local_ptr[AFF_TZ * cap + current_bone_idx] = pose_ptr[POSE_PZ * cap + current_bone_idx];
						local_dirty[current_bone_idx] = 0;
					}
					l00 = local_ptr[AFF_M00 * cap + current_bone_idx];
					l01 = local_ptr[AFF_M01 * cap + current_bone_idx];
					l02 = local_ptr[AFF_M02 * cap + current_bone_idx];
					ltx = local_ptr[AFF_TX * cap + current_bone_idx];
					l10 = local_ptr[AFF_M10 * cap + current_bone_idx];
					l11 = local_ptr[AFF_M11 * cap + current_bone_idx];
					l12 = local_ptr[AFF_M12 * cap + current_bone_idx];
					lty = local_ptr[AFF_TY * cap + current_bone_idx];
					l20 = local_ptr[AFF_M20 * cap + current_bone_idx];
					l21 = local_ptr[AFF_M21 * cap + current_bone_idx];
					l22 = local_ptr[AFF_M22 * cap + current_bone_idx];
					ltz = local_ptr[AFF_TZ * cap + current_bone_idx];
				} else {
					l00 = b.rest.basis.rows[0][0];
					l01 = b.rest.basis.rows[0][1];
					l02 = b.rest.basis.rows[0][2];
					ltx = b.rest.origin.x;
					l10 = b.rest.basis.rows[1][0];
					l11 = b.rest.basis.rows[1][1];
					l12 = b.rest.basis.rows[1][2];
					lty = b.rest.origin.y;
					l20 = b.rest.basis.rows[2][0];
					l21 = b.rest.basis.rows[2][1];
					l22 = b.rest.basis.rows[2][2];
					ltz = b.rest.origin.z;
				}
				if (parent >= 0) {
					const real_t pa00 = global_ptr[AFF_M00 * cap + parent];
					const real_t pa01 = global_ptr[AFF_M01 * cap + parent];
					const real_t pa02 = global_ptr[AFF_M02 * cap + parent];
					const real_t patx = global_ptr[AFF_TX * cap + parent];
					const real_t pa10 = global_ptr[AFF_M10 * cap + parent];
					const real_t pa11 = global_ptr[AFF_M11 * cap + parent];
					const real_t pa12 = global_ptr[AFF_M12 * cap + parent];
					const real_t paty = global_ptr[AFF_TY * cap + parent];
					const real_t pa20 = global_ptr[AFF_M20 * cap + parent];
					const real_t pa21 = global_ptr[AFF_M21 * cap + parent];
					const real_t pa22 = global_ptr[AFF_M22 * cap + parent];
					const real_t patz = global_ptr[AFF_TZ * cap + parent];
					global_ptr[AFF_M00 * cap + current_bone_idx] = (pa00 * l00 + pa01 * l10) + pa02 * l20;
					global_ptr[AFF_M01 * cap + current_bone_idx] = (pa00 * l01 + pa01 * l11) + pa02 * l21;
					global_ptr[AFF_M02 * cap + current_bone_idx] = (pa00 * l02 + pa01 * l12) + pa02 * l22;
					global_ptr[AFF_TX * cap + current_bone_idx] = ((pa00 * ltx + pa01 * lty) + pa02 * ltz) + patx;
					global_ptr[AFF_M10 * cap + current_bone_idx] = (pa10 * l00 + pa11 * l10) + pa12 * l20;
					global_ptr[AFF_M11 * cap + current_bone_idx] = (pa10 * l01 + pa11 * l11) + pa12 * l21;
					global_ptr[AFF_M12 * cap + current_bone_idx] = (pa10 * l02 + pa11 * l12) + pa12 * l22;
					global_ptr[AFF_TY * cap + current_bone_idx] = ((pa10 * ltx + pa11 * lty) + pa12 * ltz) + paty;
					global_ptr[AFF_M20 * cap + current_bone_idx] = (pa20 * l00 + pa21 * l10) + pa22 * l20;
					global_ptr[AFF_M21 * cap + current_bone_idx] = (pa20 * l01 + pa21 * l11) + pa22 * l21;
					global_ptr[AFF_M22 * cap + current_bone_idx] = (pa20 * l02 + pa21 * l12) + pa22 * l22;
					global_ptr[AFF_TZ * cap + current_bone_idx] = ((pa20 * ltx + pa21 * lty) + pa22 * ltz) + patz;
				} else {
					global_ptr[AFF_M00 * cap + current_bone_idx] = l00;
					global_ptr[AFF_M01 * cap + current_bone_idx] = l01;
					global_ptr[AFF_M02 * cap + current_bone_idx] = l02;
					global_ptr[AFF_TX * cap + current_bone_idx] = ltx;
					global_ptr[AFF_M10 * cap + current_bone_idx] = l10;
					global_ptr[AFF_M11 * cap + current_bone_idx] = l11;
					global_ptr[AFF_M12 * cap + current_bone_idx] = l12;
					global_ptr[AFF_TY * cap + current_bone_idx] = lty;
					global_ptr[AFF_M20 * cap + current_bone_idx] = l20;
					global_ptr[AFF_M21 * cap + current_bone_idx] = l21;
					global_ptr[AFF_M22 * cap + current_bone_idx] = l22;
					global_ptr[AFF_TZ * cap + current_bone_idx] = ltz;
				}
				bone_global_pose_dirty[offset] = false;
			}
			return;
		}
	}

	// Loop through nested set.
	for (int offset = 0; offset < bone_size; offset++) {
		const int current_bone_idx = order[offset];
		Bone &b = bonesptr[current_bone_idx];
		const int parent = bone_parents[current_bone_idx];
		if (rest_now) {
			b.global_rest = parent >= 0 ? bonesptr[parent].global_rest * b.rest : b.rest; // Rest needs update apert from pose.
		}

		if (!bone_global_pose_dirty[offset]) {
#ifndef DISABLE_DEPRECATED
			if (has_pose_overrides) {
				b.pose_global_no_override = _get_global_affine(current_bone_idx);
			}
#endif // _DISABLE_DEPRECATED
			continue;
		}

		const bool bone_enabled = bone_enabled_flags[current_bone_idx] && !rest_only;
		Transform3D pose;
		if (bone_enabled) {
			_ensure_local_affine(current_bone_idx);
			pose = _get_local_affine_raw(current_bone_idx);
		} else {
			pose = b.rest;
		}
		Transform3D global_pose;
		if (parent >= 0) {
			global_pose = _skeleton_compose_affine(_get_global_affine(parent), pose);
		} else {
			global_pose = pose;
		}

#ifndef DISABLE_DEPRECATED
		if (has_pose_overrides) {
			if (parent >= 0) {
				b.pose_global_no_override = _skeleton_compose_affine(bonesptr[parent].pose_global_no_override, pose);
			} else {
				b.pose_global_no_override = pose;
			}
			if (b.global_pose_override_amount >= CMP_EPSILON) {
				global_pose = global_pose.interpolate_with(b.global_pose_override, b.global_pose_override_amount);
			}
			if (b.global_pose_override_reset) {
				if (b.global_pose_override_amount >= CMP_EPSILON && global_pose_override_active > 0) {
					global_pose_override_active--;
					_gdr_invalidate_gpu_anim_structure();
				}
				b.global_pose_override_amount = 0.0;
				b.global_pose_override_reset = false;
			}
		}
#endif // _DISABLE_DEPRECATED

		_set_global_affine(current_bone_idx, global_pose);
		bone_global_pose_dirty[offset] = false;
	}
}

void Skeleton3D::_find_modifiers() {
	if (!modifiers_dirty) {
		return;
	}
	modifiers.clear();
	for (int i = 0; i < get_child_count(); i++) {
		SkeletonModifier3D *c = Object::cast_to<SkeletonModifier3D>(get_child(i));
		// Inactive modifiers perform no work; keeping them out of the list avoids the
		// per-update bone pose backup/restore and modifier dispatch for them.
		if (c && c->is_active()) {
			modifiers.push_back(c->get_instance_id());
		}
	}
	modifiers_dirty = false;
	_gdr_invalidate_gpu_anim_structure();
}

void Skeleton3D::_process_modifiers() {
	for (const ObjectID &oid : modifiers) {
		Object *t_obj = ObjectDB::get_instance(oid);
		if (!t_obj) {
			continue;
		}
		SkeletonModifier3D *mod = cast_to<SkeletonModifier3D>(t_obj);
		if (!mod) {
			continue;
		}
#ifdef TOOLS_ENABLED
		if (saving && !mod->is_processed_on_saving()) {
			continue;
		}
#endif // TOOLS_ENABLED
		real_t influence = mod->get_influence();
		if (influence < 1.0) {
			modifier_updating = true;
			mod->process_modification(update_delta);
			modifier_updating = false;
			for (int i = 0; i < get_bone_count(); i++) {
				if (!bones[i].modifier_applied) {
					continue; // Avoid unneeded calculation.
				}
				const Transform3D modified_pose = get_bone_pose(i); // Update new pose which is 100% of modified result.
				if (modified_pose == bones[i].modifier_pose_cache) {
					continue; // Avoid unneeded calculation.
				}
				set_bone_pose(i, bones[i].modifier_pose_cache.interpolate_with(modified_pose, influence)); // Interpolation by infuluence.
				bones[i].modifier_applied = false;
			}
		} else {
			mod->process_modification(update_delta);
		}
		force_update_all_dirty_bones();
	}
	// Reset accumulated delta.
	update_delta = 0;
}

void Skeleton3D::add_child_notify(Node *p_child) {
	if (Object::cast_to<SkeletonModifier3D>(p_child)) {
		_make_modifiers_dirty();
	}
}

void Skeleton3D::move_child_notify(Node *p_child) {
	if (Object::cast_to<SkeletonModifier3D>(p_child)) {
		_make_modifiers_dirty();
	}
}

void Skeleton3D::remove_child_notify(Node *p_child) {
	if (Object::cast_to<SkeletonModifier3D>(p_child)) {
		_make_modifiers_dirty();
	}
}

void Skeleton3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("add_bone", "name"), &Skeleton3D::add_bone);
	ClassDB::bind_method(D_METHOD("bonevat_set_asset_path", "path"), &Skeleton3D::bonevat_set_asset_path);
	ClassDB::bind_method(D_METHOD("bonevat_get_asset_path"), &Skeleton3D::bonevat_get_asset_path);
	ClassDB::bind_method(D_METHOD("bonevat_set_resolver_mode", "mode"), &Skeleton3D::bonevat_set_resolver_mode);
	ClassDB::bind_method(D_METHOD("bonevat_get_resolver_mode"), &Skeleton3D::bonevat_get_resolver_mode);
	ClassDB::bind_method(D_METHOD("bonevat_get_effective_resolver"), &Skeleton3D::bonevat_get_effective_resolver);
	ClassDB::bind_method(D_METHOD("bonevat_can_use_vat", "clip_name"), &Skeleton3D::bonevat_can_use_vat);
	ClassDB::bind_method(D_METHOD("bonevat_get_queue_count"), &Skeleton3D::bonevat_get_queue_count);
	ClassDB::bind_method(D_METHOD("bonevat_get_last_status"), &Skeleton3D::bonevat_get_last_status);
	ClassDB::bind_method(D_METHOD("bonevat_get_cpu_bone_count"), &Skeleton3D::bonevat_get_cpu_bone_count);
	ClassDB::bind_method(D_METHOD("bonevat_get_attachments_gpu_owned"), &Skeleton3D::bonevat_get_attachments_gpu_owned);
	ClassDB::bind_method(D_METHOD("bonevat_is_batched"), &Skeleton3D::bonevat_is_batched);
	ClassDB::bind_method(D_METHOD("bonevat_get_batch_status"), &Skeleton3D::bonevat_get_batch_status);
	ClassDB::bind_method(D_METHOD("bonevat_set_sat_asset_path", "path"), &Skeleton3D::bonevat_set_sat_asset_path);
	ClassDB::bind_method(D_METHOD("bonevat_get_sat_asset_path"), &Skeleton3D::bonevat_get_sat_asset_path);
	ClassDB::bind_method(D_METHOD("bonevat_get_sat_status"), &Skeleton3D::bonevat_get_sat_status);
	ClassDB::bind_method(D_METHOD("bonevat_get_sat_asset_info"), &Skeleton3D::bonevat_get_sat_asset_info);
	ClassDB::bind_method(D_METHOD("bonevat_get_sat_texture"), &Skeleton3D::bonevat_get_sat_texture);
	ClassDB::bind_method(D_METHOD("bonevat_set_temporal_sat_asset_path", "path"), &Skeleton3D::bonevat_set_temporal_sat_asset_path);
	ClassDB::bind_method(D_METHOD("bonevat_get_temporal_sat_asset_path"), &Skeleton3D::bonevat_get_temporal_sat_asset_path);
	ClassDB::bind_method(D_METHOD("bonevat_get_temporal_sat_status"), &Skeleton3D::bonevat_get_temporal_sat_status);
	ClassDB::bind_method(D_METHOD("bonevat_get_temporal_sat_asset_info"), &Skeleton3D::bonevat_get_temporal_sat_asset_info);
	ClassDB::bind_method(D_METHOD("bonevat_get_temporal_sat_texture"), &Skeleton3D::bonevat_get_temporal_sat_texture);
	ClassDB::bind_method(D_METHOD("bonevat_get_timeline_state"), &Skeleton3D::bonevat_get_timeline_state);
	ClassDB::bind_method(D_METHOD("bonevat_get_timeline_phase"), &Skeleton3D::bonevat_get_timeline_phase);
	ClassDB::bind_method(D_METHOD("bonevat_sample_timeline", "sample_count"), &Skeleton3D::bonevat_sample_timeline);
	ClassDB::bind_method(D_METHOD("bonevat_query_shadow_timeline"), &Skeleton3D::bonevat_query_shadow_timeline);
	ClassDB::bind_method(D_METHOD("find_bone", "name"), &Skeleton3D::find_bone);
	ClassDB::bind_method(D_METHOD("get_bone_name", "bone_idx"), &Skeleton3D::get_bone_name);
	ClassDB::bind_method(D_METHOD("set_bone_name", "bone_idx", "name"), &Skeleton3D::set_bone_name);

	ClassDB::bind_method(D_METHOD("get_bone_meta", "bone_idx", "key"), &Skeleton3D::get_bone_meta);
	ClassDB::bind_method(D_METHOD("get_bone_meta_list", "bone_idx"), &Skeleton3D::_get_bone_meta_list_bind);
	ClassDB::bind_method(D_METHOD("has_bone_meta", "bone_idx", "key"), &Skeleton3D::has_bone_meta);
	ClassDB::bind_method(D_METHOD("set_bone_meta", "bone_idx", "key", "value"), &Skeleton3D::set_bone_meta);

	ClassDB::bind_method(D_METHOD("get_concatenated_bone_names"), &Skeleton3D::get_concatenated_bone_names);

	ClassDB::bind_method(D_METHOD("get_bone_parent", "bone_idx"), &Skeleton3D::get_bone_parent);
	ClassDB::bind_method(D_METHOD("set_bone_parent", "bone_idx", "parent_idx"), &Skeleton3D::set_bone_parent);

	ClassDB::bind_method(D_METHOD("get_bone_count"), &Skeleton3D::get_bone_count);
	ClassDB::bind_method(D_METHOD("get_version"), &Skeleton3D::get_version);

	ClassDB::bind_method(D_METHOD("unparent_bone_and_rest", "bone_idx"), &Skeleton3D::unparent_bone_and_rest);

	ClassDB::bind_method(D_METHOD("get_bone_children", "bone_idx"), &Skeleton3D::get_bone_children);

	ClassDB::bind_method(D_METHOD("get_parentless_bones"), &Skeleton3D::get_parentless_bones);

	ClassDB::bind_method(D_METHOD("get_bone_rest", "bone_idx"), &Skeleton3D::get_bone_rest);
	ClassDB::bind_method(D_METHOD("set_bone_rest", "bone_idx", "rest"), &Skeleton3D::set_bone_rest);
	ClassDB::bind_method(D_METHOD("get_bone_global_rest", "bone_idx"), &Skeleton3D::get_bone_global_rest);

	ClassDB::bind_method(D_METHOD("create_skin_from_rest_transforms"), &Skeleton3D::create_skin_from_rest_transforms);
	ClassDB::bind_method(D_METHOD("register_skin", "skin"), &Skeleton3D::register_skin);

	ClassDB::bind_method(D_METHOD("localize_rests"), &Skeleton3D::localize_rests);

	ClassDB::bind_method(D_METHOD("clear_bones"), &Skeleton3D::clear_bones);

	ClassDB::bind_method(D_METHOD("get_bone_pose", "bone_idx"), &Skeleton3D::get_bone_pose);
	ClassDB::bind_method(D_METHOD("set_bone_pose", "bone_idx", "pose"), &Skeleton3D::set_bone_pose);
	ClassDB::bind_method(D_METHOD("set_bone_pose_position", "bone_idx", "position"), &Skeleton3D::set_bone_pose_position);
	ClassDB::bind_method(D_METHOD("set_bone_pose_rotation", "bone_idx", "rotation"), &Skeleton3D::set_bone_pose_rotation);
	ClassDB::bind_method(D_METHOD("set_bone_pose_scale", "bone_idx", "scale"), &Skeleton3D::set_bone_pose_scale);

	ClassDB::bind_method(D_METHOD("get_bone_pose_position", "bone_idx"), &Skeleton3D::get_bone_pose_position);
	ClassDB::bind_method(D_METHOD("get_bone_pose_rotation", "bone_idx"), &Skeleton3D::get_bone_pose_rotation);
	ClassDB::bind_method(D_METHOD("get_bone_pose_scale", "bone_idx"), &Skeleton3D::get_bone_pose_scale);

	ClassDB::bind_method(D_METHOD("set_bone_skin_scale", "bone_idx", "skin_scale"), &Skeleton3D::set_bone_skin_scale);
	ClassDB::bind_method(D_METHOD("get_bone_skin_scale", "bone_idx"), &Skeleton3D::get_bone_skin_scale);

	ClassDB::bind_method(D_METHOD("reset_bone_pose", "bone_idx", "reset_bone_skin_scale"), &Skeleton3D::reset_bone_pose, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("reset_bone_poses", "reset_bone_skin_scale"), &Skeleton3D::reset_bone_poses, DEFVAL(false));

	ClassDB::bind_method(D_METHOD("is_bone_enabled", "bone_idx"), &Skeleton3D::is_bone_enabled);
	ClassDB::bind_method(D_METHOD("set_bone_enabled", "bone_idx", "enabled"), &Skeleton3D::set_bone_enabled, DEFVAL(true));

	ClassDB::bind_method(D_METHOD("get_bone_global_pose", "bone_idx"), &Skeleton3D::get_bone_global_pose);
	ClassDB::bind_method(D_METHOD("set_bone_global_pose", "bone_idx", "pose"), &Skeleton3D::set_bone_global_pose);

	ClassDB::bind_method(D_METHOD("force_update_all_bone_transforms"), &Skeleton3D::force_update_all_bone_transforms);
	ClassDB::bind_method(D_METHOD("force_update_bone_child_transform", "bone_idx"), &Skeleton3D::force_update_bone_children_transforms);

	ClassDB::bind_method(D_METHOD("set_motion_scale", "motion_scale"), &Skeleton3D::set_motion_scale);
	ClassDB::bind_method(D_METHOD("get_motion_scale"), &Skeleton3D::get_motion_scale);

	ClassDB::bind_method(D_METHOD("set_show_rest_only", "enabled"), &Skeleton3D::set_show_rest_only);
	ClassDB::bind_method(D_METHOD("is_show_rest_only"), &Skeleton3D::is_show_rest_only);

	ClassDB::bind_method(D_METHOD("set_modifier_callback_mode_process", "mode"), &Skeleton3D::set_modifier_callback_mode_process);
	ClassDB::bind_method(D_METHOD("get_modifier_callback_mode_process"), &Skeleton3D::get_modifier_callback_mode_process);

	ClassDB::bind_method(D_METHOD("advance", "delta"), &Skeleton3D::advance);

	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "motion_scale", PROPERTY_HINT_RANGE, "0.001,10,0.001,or_greater"), "set_motion_scale", "get_motion_scale");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "show_rest_only"), "set_show_rest_only", "is_show_rest_only");

	ADD_GROUP("Modifier", "modifier_");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "modifier_callback_mode_process", PROPERTY_HINT_ENUM, "Physics,Idle,Manual"), "set_modifier_callback_mode_process", "get_modifier_callback_mode_process");

	ADD_SIGNAL(MethodInfo("rest_updated"));
	ADD_SIGNAL(MethodInfo("pose_updated"));
	ADD_SIGNAL(MethodInfo("skeleton_updated"));
	ADD_SIGNAL(MethodInfo("bone_enabled_changed", PropertyInfo(Variant::INT, "bone_idx")));
	ADD_SIGNAL(MethodInfo("bone_list_changed"));
	ADD_SIGNAL(MethodInfo("show_rest_only_changed"));

	BIND_CONSTANT(NOTIFICATION_UPDATE_SKELETON);
	BIND_ENUM_CONSTANT(MODIFIER_CALLBACK_MODE_PROCESS_PHYSICS);
	BIND_ENUM_CONSTANT(MODIFIER_CALLBACK_MODE_PROCESS_IDLE);
	BIND_ENUM_CONSTANT(MODIFIER_CALLBACK_MODE_PROCESS_MANUAL);

#ifndef DISABLE_DEPRECATED
	ClassDB::bind_method(D_METHOD("clear_bones_global_pose_override"), &Skeleton3D::clear_bones_global_pose_override);
	ClassDB::bind_method(D_METHOD("set_bone_global_pose_override", "bone_idx", "pose", "amount", "persistent"), &Skeleton3D::set_bone_global_pose_override, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("get_bone_global_pose_override", "bone_idx"), &Skeleton3D::get_bone_global_pose_override);
	ClassDB::bind_method(D_METHOD("get_bone_global_pose_no_override", "bone_idx"), &Skeleton3D::get_bone_global_pose_no_override);

#ifndef PHYSICS_3D_DISABLED
	ClassDB::bind_method(D_METHOD("set_animate_physical_bones", "enabled"), &Skeleton3D::set_animate_physical_bones);
	ClassDB::bind_method(D_METHOD("get_animate_physical_bones"), &Skeleton3D::get_animate_physical_bones);
	ClassDB::bind_method(D_METHOD("physical_bones_stop_simulation"), &Skeleton3D::physical_bones_stop_simulation);
	ClassDB::bind_method(D_METHOD("physical_bones_start_simulation", "bones"), &Skeleton3D::physical_bones_start_simulation_on, DEFVAL(Array()));
	ClassDB::bind_method(D_METHOD("physical_bones_add_collision_exception", "exception"), &Skeleton3D::physical_bones_add_collision_exception);
	ClassDB::bind_method(D_METHOD("physical_bones_remove_collision_exception", "exception"), &Skeleton3D::physical_bones_remove_collision_exception);

	ADD_GROUP("Deprecated", "");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "animate_physical_bones"), "set_animate_physical_bones", "get_animate_physical_bones");
#endif // PHYSICS_3D_DISABLED
#endif // _DISABLE_DEPRECATED
}

#ifndef DISABLE_DEPRECATED
void Skeleton3D::clear_bones_global_pose_override() {
	for (uint32_t i = 0; i < bones.size(); i += 1) {
		bones[i].global_pose_override_amount = 0;
		bones[i].global_pose_override_reset = true;
	}
	global_pose_override_active = 0;
	_gdr_invalidate_gpu_anim_structure();
	_make_dirty();
	_make_bone_global_poses_dirty();
}

void Skeleton3D::set_bone_global_pose_override(int p_bone, const Transform3D &p_pose, real_t p_amount, bool p_persistent) {
	const int bone_size = bones.size();
	ERR_FAIL_INDEX(p_bone, bone_size);
	const bool was_active = bones[p_bone].global_pose_override_amount >= CMP_EPSILON;
	bones[p_bone].global_pose_override_amount = p_amount;
	const bool is_active = p_amount >= CMP_EPSILON;
	if (was_active != is_active) {
		if (is_active) {
			global_pose_override_active++;
		} else if (global_pose_override_active > 0) {
			global_pose_override_active--;
		}
		_gdr_invalidate_gpu_anim_structure();
	}
	bones[p_bone].global_pose_override = p_pose;
	bones[p_bone].global_pose_override_reset = !p_persistent;
	_make_dirty();
	_make_bone_global_pose_subtree_dirty(p_bone);
}

Transform3D Skeleton3D::get_bone_global_pose_override(int p_bone) const {
	const int bone_size = bones.size();
	ERR_FAIL_INDEX_V(p_bone, bone_size, Transform3D());
	return bones[p_bone].global_pose_override;
}

Transform3D Skeleton3D::get_bone_global_pose_no_override(int p_bone) const {
	const int bone_size = bones.size();
	ERR_FAIL_INDEX_V(p_bone, bone_size, Transform3D());
	_force_update_all_dirty_bones();
#ifndef DISABLE_DEPRECATED
	if (!pose_global_no_override_valid) {
		return _get_global_affine(p_bone);
	}
	return bones[p_bone].pose_global_no_override;
#else
	return _get_global_affine(p_bone);
#endif // _DISABLE_DEPRECATED
}

#ifndef PHYSICS_3D_DISABLED
Node *Skeleton3D::get_simulator() {
	return simulator;
}

void Skeleton3D::set_animate_physical_bones(bool p_enabled) {
	animate_physical_bones = p_enabled;
	PhysicalBoneSimulator3D *sim = cast_to<PhysicalBoneSimulator3D>(simulator);
	if (!sim) {
		return;
	}
	sim->set_active((animate_physical_bones && sim->has_physical_bones()) || sim->is_simulating_physics());
}

bool Skeleton3D::get_animate_physical_bones() const {
	return animate_physical_bones;
}

void Skeleton3D::physical_bones_stop_simulation() {
	PhysicalBoneSimulator3D *sim = cast_to<PhysicalBoneSimulator3D>(simulator);
	if (!sim) {
		return;
	}
	sim->physical_bones_stop_simulation();
	sim->set_active((animate_physical_bones && sim->has_physical_bones()) || sim->is_simulating_physics());
}

void Skeleton3D::physical_bones_start_simulation_on(const TypedArray<StringName> &p_bones) {
	PhysicalBoneSimulator3D *sim = cast_to<PhysicalBoneSimulator3D>(simulator);
	if (!sim) {
		return;
	}
	sim->set_active(true);
	sim->physical_bones_start_simulation_on(p_bones);
}

void Skeleton3D::physical_bones_add_collision_exception(RID p_exception) {
	PhysicalBoneSimulator3D *sim = cast_to<PhysicalBoneSimulator3D>(simulator);
	if (!sim) {
		return;
	}
	sim->physical_bones_add_collision_exception(p_exception);
}

void Skeleton3D::physical_bones_remove_collision_exception(RID p_exception) {
	PhysicalBoneSimulator3D *sim = cast_to<PhysicalBoneSimulator3D>(simulator);
	if (!sim) {
		return;
	}
	sim->physical_bones_remove_collision_exception(p_exception);
}
#endif // PHYSICS_3D_DISABLED
#endif // _DISABLE_DEPRECATED

Skeleton3D::Skeleton3D() {
	bone_batch_upload = GLOBAL_GET("rendering/skinning/bone_batch_upload");
	// Needed for GPU-driven BoneAttachment prop skeleton_world refreshes when
	// the skeleton node (or an ancestor) moves.
	set_notify_transform(true);
}

Skeleton3D::~Skeleton3D() {
	_bonevat_clear_asset();
	RenderingServer *rs = RenderingServer::get_singleton();
	GDR::animation_skip_skeleton_token_release(uint64_t(get_instance_id()));
	if (rs != nullptr && gdr_attachment_props_gpu_registered) {
		_gdr_unregister_attachment_props();
	}
	if (rs != nullptr && gdr_anim_instance.is_valid()) {
		rs->free_rid(gdr_anim_instance);
	}
	// Detach direct BoneAttachment listeners. They may outlive an external
	// skeleton; clear their registration so they never hold a dangling pointer.
	for (uint32_t i = 0; i < bone_attachments.size(); i++) {
		bone_attachments[i]->_on_skeleton_destroyed(this);
	}
	bone_attachments.clear();
	// Some skins may remain bound.
	for (SkinReference *E : skin_bindings) {
		E->skeleton_node = nullptr;
	}
}
