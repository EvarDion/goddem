/**************************************************************************/
/*  bone_attachment_3d.cpp                                                */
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

#include "bone_attachment_3d.h"
#include "bone_attachment_3d.compat.inc"

#include "core/config/engine.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "core/profiling/profiling.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/main/scene_tree.h"
#include "servers/rendering/rendering_server.h"

// Double-buffered because RenderingServerDefault's command queue keeps a
// shared reference to the vectors while the render thread consumes them.
static thread_local Vector<int64_t> gdr_fast_attachment_batch_ids[2];
static thread_local Vector<float> gdr_fast_attachment_batch_transforms[2];
static thread_local uint32_t gdr_fast_attachment_batch_index = 0;

static void _queue_fast_attachment_transform(const RID &p_instance, const Transform3D &p_transform) {
	Vector<int64_t> &ids = gdr_fast_attachment_batch_ids[gdr_fast_attachment_batch_index];
	Vector<float> &floats = gdr_fast_attachment_batch_transforms[gdr_fast_attachment_batch_index];
	const int float_offset = floats.size();
	ids.push_back((int64_t)p_instance.get_id());
	floats.resize(float_offset + 12);
	float *dst = floats.ptrw() + float_offset;
	const Basis &basis = p_transform.basis;
	const Vector3 &origin = p_transform.origin;
	dst[0] = basis.rows[0][0];
	dst[1] = basis.rows[1][0];
	dst[2] = basis.rows[2][0];
	dst[3] = basis.rows[0][1];
	dst[4] = basis.rows[1][1];
	dst[5] = basis.rows[2][1];
	dst[6] = basis.rows[0][2];
	dst[7] = basis.rows[1][2];
	dst[8] = basis.rows[2][2];
	dst[9] = origin.x;
	dst[10] = origin.y;
	dst[11] = origin.z;
}

void BoneAttachment3D::_validate_property(PropertyInfo &p_property) const {
	if (Engine::get_singleton()->is_editor_hint() && p_property.name == "bone_name") {
		// Because it is a constant function, we cannot use the get_skeleton function.
		const Skeleton3D *parent = nullptr;
		if (use_external_skeleton) {
			if (external_skeleton_node_cache.is_valid()) {
				parent = ObjectDB::get_instance<Skeleton3D>(external_skeleton_node_cache);
			}
		} else {
			parent = Object::cast_to<Skeleton3D>(get_parent());
		}

		if (parent) {
			p_property.hint = PROPERTY_HINT_ENUM;
			p_property.hint_string = parent->get_concatenated_bone_names();
		} else {
			p_property.hint = PROPERTY_HINT_NONE;
			p_property.hint_string = "";
		}
		return;
	}

	if (p_property.name == "external_skeleton" && !use_external_skeleton) {
		p_property.usage = PROPERTY_USAGE_NONE;
	}

	// Don't save overridden `transform` to reduce VCS diffs.
	// BoneAttachment3D's transform is set dynamically,
	// so we don't need to store its actual `transform` property
	// to have it function the same way between editor and runtime.
	if (p_property.name == "transform" && !override_pose && bone_idx >= 0 && const_cast<BoneAttachment3D *>(this)->get_skeleton()) {
		p_property.usage &= ~PROPERTY_USAGE_STORAGE;
	}
}

PackedStringArray BoneAttachment3D::get_configuration_warnings() const {
	PackedStringArray warnings = Node3D::get_configuration_warnings();

	if (use_external_skeleton) {
		if (external_skeleton_node_cache.is_null()) {
			warnings.push_back(RTR("External Skeleton3D node not set! Please set a path to an external Skeleton3D node."));
		}
	} else {
		Skeleton3D *parent = Object::cast_to<Skeleton3D>(get_parent());
		if (!parent) {
			warnings.push_back(RTR("Parent node is not a Skeleton3D node! Please use an external Skeleton3D if you intend to use the BoneAttachment3D without it being a child of a Skeleton3D node."));
		}
	}

	if (bone_idx == -1) {
		warnings.push_back(RTR("BoneAttachment3D node is not bound to any bones! Please select a bone to attach this node."));
	}

	if (SceneTree::is_fti_enabled_in_project() && is_physics_interpolated()) {
		warnings.push_back(RTR("BoneAttachment3D should have physics_interpolation_mode set to OFF in order to avoid jitter."));
	}

	return warnings;
}

void BoneAttachment3D::_update_external_skeleton_cache() {
	external_skeleton_node_cache = ObjectID();
	if (has_node(external_skeleton_node)) {
		Node *node = get_node(external_skeleton_node);
		ERR_FAIL_NULL_MSG(node, "Cannot update external skeleton cache: Node cannot be found!");

		// Make sure it's a Skeleton3D.
		Skeleton3D *sk = Object::cast_to<Skeleton3D>(node);
		ERR_FAIL_NULL_MSG(sk, "Cannot update external skeleton cache: Skeleton3D Nodepath does not point to a Skeleton3D node!");

		external_skeleton_node_cache = node->get_instance_id();
	} else {
		if (external_skeleton_node.is_empty()) {
			BoneAttachment3D *parent_attachment = Object::cast_to<BoneAttachment3D>(get_parent());
			if (parent_attachment) {
				parent_attachment->_update_external_skeleton_cache();
				if (parent_attachment->has_node(parent_attachment->external_skeleton_node)) {
					Node *node = parent_attachment->get_node(parent_attachment->external_skeleton_node);
					ERR_FAIL_NULL_MSG(node, "Cannot update external skeleton cache: Parent's Skeleton3D node cannot be found!");

					// Make sure it's a Skeleton3D.
					Skeleton3D *sk = Object::cast_to<Skeleton3D>(node);
					ERR_FAIL_NULL_MSG(sk, "Cannot update external skeleton cache: Parent Skeleton3D Nodepath does not point to a Skeleton3D node!");

					external_skeleton_node_cache = node->get_instance_id();
					external_skeleton_node = get_path_to(node);
				}
			}
		}
	}
}

void BoneAttachment3D::_check_bind() {
	Skeleton3D *sk = get_skeleton();

	if (sk && !bound) {
		if (bone_idx <= -1) {
			bone_idx = sk->find_bone(bone_name);
		}
		if (bone_idx != -1) {
			sk->_register_bone_attachment(this);
			bound_skeleton = sk;
			bound = true;
			on_skeleton_update();
		}
	}
}

Skeleton3D *BoneAttachment3D::get_skeleton() {
	if (use_external_skeleton) {
		if (external_skeleton_node_cache.is_valid()) {
			return ObjectDB::get_instance<Skeleton3D>(external_skeleton_node_cache);
		} else {
			_update_external_skeleton_cache();
			if (external_skeleton_node_cache.is_valid()) {
				return ObjectDB::get_instance<Skeleton3D>(external_skeleton_node_cache);
			}
		}
	} else {
		return Object::cast_to<Skeleton3D>(get_parent());
	}
	return nullptr;
}

void BoneAttachment3D::_check_unbind() {
	if (bound) {
		Skeleton3D *sk = bound_skeleton ? bound_skeleton : get_skeleton();

		if (sk) {
			sk->_unregister_bone_attachment(this);
		}
		bound_skeleton = nullptr;
		bound = false;
	}
	gdr_gpu_owned = false;
	gdr_fast_cpu_plan_valid = false;
}

void BoneAttachment3D::_on_skeleton_destroyed(Skeleton3D *p_skeleton) {
	if (bound_skeleton == p_skeleton) {
		bound_skeleton = nullptr;
		bound = false;
	}
	gdr_gpu_owned = false;
}

void BoneAttachment3D::_transform_changed() {
	if (!is_inside_tree()) {
		return;
	}

	if (override_pose && !overriding) {
		Skeleton3D *sk = get_skeleton();

		ERR_FAIL_NULL_MSG(sk, "Cannot override pose: Skeleton not found!");
		ERR_FAIL_INDEX_MSG(bone_idx, sk->get_bone_count(), "Cannot override pose: Bone index is out of range!");

		Transform3D our_trans = get_transform();
		if (use_external_skeleton) {
			if (!sk->is_inside_tree()) {
				return;
			}
			our_trans = sk->get_global_transform().affine_inverse() * get_global_transform();
		}

		overriding = true;
		sk->set_bone_global_pose(bone_idx, our_trans);
		sk->force_update_all_dirty_bones();
	}
	overriding = false;
}

void BoneAttachment3D::set_bone_name(const String &p_name) {
	bone_name = p_name;
	Skeleton3D *sk = get_skeleton();
	if (sk) {
		set_bone_idx(sk->find_bone(bone_name));
	}
}

String BoneAttachment3D::get_bone_name() const {
	return bone_name;
}

void BoneAttachment3D::set_bone_idx(const int &p_idx) {
	if (is_inside_tree()) {
		_check_unbind();
	}

	bone_idx = p_idx;

	Skeleton3D *sk = get_skeleton();
	if (sk) {
		if (bone_idx <= -1 || bone_idx >= sk->get_bone_count()) {
			WARN_PRINT("Bone index " + itos(bone_idx) + " out of range! Cannot connect BoneAttachment to node!");
			bone_idx = -1;
		} else {
			bone_name = sk->get_bone_name(bone_idx);
		}
	}

	if (is_inside_tree()) {
		_check_bind();
	} else {
		on_skeleton_update();
	}

	notify_property_list_changed();
}

int BoneAttachment3D::get_bone_idx() const {
	return bone_idx;
}

void BoneAttachment3D::set_override_pose(bool p_override_pose) {
	if (override_pose == p_override_pose) {
		return;
	}

	override_pose = p_override_pose;
	if (bound_skeleton) {
		bound_skeleton->_gdr_invalidate_gpu_anim_structure();
	}
	set_notify_transform(override_pose);
	set_process_internal(override_pose);
	if (!override_pose && bone_idx >= 0) {
		Skeleton3D *sk = get_skeleton();
		if (sk) {
			sk->reset_bone_pose(bone_idx);
		}
	}

	notify_property_list_changed();
}

bool BoneAttachment3D::get_override_pose() const {
	return override_pose;
}

void BoneAttachment3D::set_use_external_skeleton(bool p_use_external_skeleton) {
	use_external_skeleton = p_use_external_skeleton;

	if (use_external_skeleton) {
		_check_unbind();
		_update_external_skeleton_cache();
		_check_bind();
		_transform_changed();
	}

	notify_property_list_changed();
}

bool BoneAttachment3D::get_use_external_skeleton() const {
	return use_external_skeleton;
}

void BoneAttachment3D::set_external_skeleton(NodePath p_external_skeleton) {
	external_skeleton_node = p_external_skeleton;
	_update_external_skeleton_cache();
	notify_property_list_changed();
}

NodePath BoneAttachment3D::get_external_skeleton() const {
	return external_skeleton_node;
}

void BoneAttachment3D::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			if (use_external_skeleton) {
				_update_external_skeleton_cache();
			}
			_check_bind();
		} break;

		case NOTIFICATION_EXIT_TREE: {
			_check_unbind();
		} break;

		case NOTIFICATION_TRANSFORM_CHANGED: {
			_transform_changed();
		} break;

		case NOTIFICATION_INTERNAL_PROCESS: {
			if (_override_dirty) {
				_override_dirty = false;
			}
		} break;

		case NOTIFICATION_CHILD_ORDER_CHANGED: {
			gdr_fast_cpu_plan_valid = false;
			if (bound_skeleton != nullptr) {
				bound_skeleton->gdr_attachment_structure_changed();
			}
		} break;
	}
}

/**
 * Applies the bound bone's global pose to this attachment node.
 *
 * Purpose: Preserves exact CPU BoneAttachment transform updates while skipping
 * them when this attachment's whole prop subtree is GPU-owned. Mixed
 * attachments (for example human-priest's RightHand with an alpha-blended
 * smoke leaf plus opaque GPU props) still run this CPU update so CPU-only
 * descendants receive exact transforms through normal Node3D propagation.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Sets this node's local/global transform on the CPU path; no-op
 * while this attachment is GPU-owned. Supports local non-override fast path
 * and generic fallback for external skeletons, override pose and dirty
 * override handling.
 * Thread safety: Main thread only.
 * Performance: O(1) on the common local non-override path, plus a single
 * cached bool check for GPU-owned attachments; fully GPU-owned attachments are
 * skipped outright.
 * Limitations: Fully GPU-owned attachments assume the prop children are
 * visual-only and do not read this node's transform from gameplay each frame.
 */
/**
 * Returns whether one descendant can join the cached fast attachment plan.
 *
 * Purpose: Restricts the plan to exact script-free Node3D wrappers (without
 * transform notifications) and exact script-free MeshInstance3D visuals, so
 * direct cached-global updates and bulk transform uploads preserve the exact
 * generic notification semantics for unsupported nodes.
 * Parameters: p_node - descendant Node3D to classify.
 * Returns: true when the node's transform behavior is fully covered by the
 * fast path; false so the plan rebuild falls back to generic propagation.
 * Side effects: None.
 * Thread safety: Main thread only.
 * Performance: O(1) on plan build only.
 * Limitations: Does not accept subclasses, scripts, editor gizmos, or custom
 * transform notifications.
 */
bool BoneAttachment3D::_gdr_is_fast_cpu_node3d(const Node3D *p_node) const {
	if (p_node == nullptr || p_node->get_script_instance() != nullptr) {
		return false;
	}
#ifdef TOOLS_ENABLED
	if (!p_node->get_gizmos().is_empty()) {
		return false;
	}
#endif
	const StringName &class_name = p_node->get_class_name();
	if (class_name == Node3D::get_class_static()) {
		// Exact Node3D wrappers only propagate transforms; a notification flag
		// must still take the generic SceneTree path so any observer is exact.
		return !p_node->is_transform_notification_enabled() && !p_node->is_local_transform_notification_enabled();
	}
	if (class_name == MeshInstance3D::get_class_static()) {
		return true;
	}
	return false;
}

void BoneAttachment3D::_gdr_invalidate_fast_cpu_plan() {
	gdr_fast_cpu_plan_valid = false;
}

/**
 * Builds the cached exact-class descendant plan for the fast CPU chain path.
 *
 * Purpose: Walks the attachment subtree once, rejecting scripted/unsupported
 * nodes and caching the preorder parent links and node kinds used by every
 * later GPU-active skeleton update without per-frame tree traversal or class
 * checks. It also caches each node's composed attachment-local transform and
 * local-mutation serial; any descendant local change or child-order/tree-exit
 * event invalidates the plan through the serial check or signal connections.
 * Parameters: None (walks this attachment's children).
 * Returns: true when the whole subtree is supported and the plan is valid.
 * Side effects: Replaces gdr_fast_cpu_nodes with composed local transforms and
 * serials, connects child_order_changed/tree_exiting invalidation handlers,
 * and clears the valid flag on failure.
 * Thread safety: Main thread only.
 * Performance: O(subtree nodes + child_count depth) on rebuild only.
 * Limitations: Exact Node3D wrappers without transform notifications and
 * exact script-free MeshInstance3D leaves; unsupported subtrees fall back to
 * generic SceneTree propagation.
 */
bool BoneAttachment3D::_gdr_build_fast_cpu_plan() {
	gdr_fast_cpu_nodes.clear();
	gdr_fast_cpu_plan_valid = false;
	if (!_gdr_build_fast_cpu_plan_children(this, -1)) {
		gdr_fast_cpu_nodes.clear();
		return false;
	}
	gdr_fast_cpu_plan_valid = true;
	return true;
}

bool BoneAttachment3D::_gdr_build_fast_cpu_plan_children(Node *p_parent, int32_t p_parent_index) {
	const int child_count = p_parent->get_child_count();
	for (int i = 0; i < child_count; i++) {
		Node3D *child = Object::cast_to<Node3D>(p_parent->get_child(i));
		if (child == nullptr) {
			continue;
		}
		if (child->is_set_as_top_level() || child->is_scale_disabled() || !child->is_inside_tree() || !_gdr_is_fast_cpu_node3d(child)) {
			return false;
		}
		GdrFastCpuNode entry;
		entry.node = child;
		entry.parent_index = p_parent_index;
		entry.kind = child->get_class_name() == MeshInstance3D::get_class_static() ? 1u : 0u;
		entry.local_serial = child->_fast_get_local_transform_serial();
		const Transform3D local = child->_fast_get_local_transform_snapshot();
		const Transform3D parent_composed = p_parent_index >= 0 ? gdr_fast_cpu_nodes[p_parent_index].composed_local : Transform3D();
		entry.composed_local = parent_composed * local;
		const int32_t index = int32_t(gdr_fast_cpu_nodes.size());
		gdr_fast_cpu_nodes.push_back(entry);
		Callable invalidate = callable_mp(this, &BoneAttachment3D::_gdr_invalidate_fast_cpu_plan);
		if (!child->is_connected(SNAME("child_order_changed"), invalidate)) {
			child->connect(SNAME("child_order_changed"), invalidate);
		}
		if (!child->is_connected(SNAME("tree_exiting"), invalidate)) {
			child->connect(SNAME("tree_exiting"), invalidate);
		}
		if (!_gdr_build_fast_cpu_plan_children(child, index)) {
			return false;
		}
	}
	return true;
}

/**
 * Attempts the direct CPU attachment-chain update for GPU-animated skeletons.
 *
 * Purpose: Avoids the two-pass generic transform propagation/notification
 * chain (attachment set_transform -> SceneTree flush) for the common mixed
 * BoneAttachment hierarchy while keeping exact global transforms for CPU-only
 * leaves such as alpha-blended props.
 * Parameters: p_bone_pose - bone global pose to apply as this attachment's local
 * transform.
 * Returns: true when the fast path completed the whole supported propagation;
 * false when the caller must use the generic set_transform path.
 * Side effects: On success updates this attachment and descendant cached
 * globals and submits visual transforms directly when eligible.
 * Thread safety: Main thread only.
 * Performance: O(attachment subtree).
 * Limitations: Only active for GPU-active skeleton updates, exact
 * BoneAttachment3D nodes without scripts/override/external skeleton, physics
 * interpolation disabled, and non-editor tool builds.
 */
bool BoneAttachment3D::_gdr_try_fast_cpu_update(const Transform3D &p_bone_pose) {
	if (bound_skeleton == nullptr || !bound_skeleton->gdr_gpu_animation_active) {
		return false;
	}
	if (override_pose || use_external_skeleton || !is_inside_tree() || is_set_as_top_level() || is_scale_disabled()) {
		return false;
	}
	if (get_script_instance() != nullptr || get_class_name() != BoneAttachment3D::get_class_static()) {
		return false;
	}
	if (is_transform_notification_enabled() || is_local_transform_notification_enabled()) {
		return false;
	}
	SceneTree *tree = get_tree();
	if (tree == nullptr || tree->is_physics_interpolation_enabled()) {
		return false;
	}
#ifdef TOOLS_ENABLED
	if (Engine::get_singleton()->is_editor_hint()) {
		return false;
	}
#endif
	if (!gdr_fast_cpu_plan_valid) {
		if (!_gdr_build_fast_cpu_plan()) {
			return false;
		}
	}
	const Transform3D parent_global = bound_skeleton->get_global_transform();
	_fast_set_local_transform_no_notify(p_bone_pose);
	const Transform3D root_global = _fast_update_cached_global_from_parent(parent_global);
	const uint32_t node_count = gdr_fast_cpu_nodes.size();
	for (uint32_t i = 0; i < node_count; i++) {
		const GdrFastCpuNode &entry = gdr_fast_cpu_nodes[i];
		Node3D *node = entry.node;
		if (node == nullptr || node->get_script_instance() != nullptr || node->is_set_as_top_level() || !node->is_inside_tree() ||
				node->_fast_get_local_transform_serial() != entry.local_serial) {
			_gdr_invalidate_fast_cpu_plan();
			return false;
		}
		if (entry.kind == 0u) {
			if (node->is_transform_notification_enabled() || node->is_local_transform_notification_enabled()) {
				_gdr_invalidate_fast_cpu_plan();
				return false;
			}
			node->_fast_mark_global_transform_dirty();
			continue;
		}
		if (!node->is_transform_notification_enabled() || node->_is_transform_notification_ignored()) {
			node->_fast_mark_global_transform_dirty();
			continue;
		}
		node->_fast_set_cached_global_transform(root_global * entry.composed_local);
		RID instance;
		Transform3D transform;
		if (static_cast<VisualInstance3D *>(node)->_fast_get_transform_upload(instance, transform)) {
			_queue_fast_attachment_transform(instance, transform);
		}
	}
	return true;
}

void BoneAttachment3D::flush_fast_cpu_transform_batch() {
	Vector<int64_t> &ids = gdr_fast_attachment_batch_ids[gdr_fast_attachment_batch_index];
	if (ids.is_empty()) {
		return;
	}
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs != nullptr) {
		rs->instance_set_transforms_bulk(ids, gdr_fast_attachment_batch_transforms[gdr_fast_attachment_batch_index]);
	}
	ids.clear();
	gdr_fast_attachment_batch_transforms[gdr_fast_attachment_batch_index].clear();
	gdr_fast_attachment_batch_index ^= 1u;
}

void BoneAttachment3D::on_skeleton_update() {
	GodotProfileZone("BoneAttachment3D::on_skeleton_update");
	if (gdr_gpu_owned) {
		return;
	}
	// Common local non-override attachment path: bound_skeleton is cached at
	// bind time, so avoid the generic unbind/external-skeleton branches.
	if (likely(!updating && !override_pose && !use_external_skeleton && bound_skeleton != nullptr && bone_idx >= 0)) {
		updating = true;
		const Transform3D bone_pose = bound_skeleton->get_bone_global_pose_fast(bone_idx);
		if (!_gdr_try_fast_cpu_update(bone_pose)) {
			set_transform(bone_pose);
		}
		updating = false;
		return;
	}
	if (updating) {
		return;
	}
	updating = true;
	if (bone_idx >= 0) {
		Skeleton3D *sk = bound_skeleton ? bound_skeleton : get_skeleton();
		if (sk) {
			if (!override_pose) {
				if (use_external_skeleton) {
					if (sk->is_inside_tree()) {
						set_global_transform(sk->get_global_transform() * sk->get_bone_global_pose(bone_idx));
						// Else, do nothing, the transform will be set when the skeleton enters the tree:
						// Skeleton3D::_notification(NOTIFICATION_ENTER_TREE) -> calls Skeleton3D::_notification(NOTIFICATION_UPDATE_SKELETON)
						// -> emits skeleton_updated signal -> connected to BoneAttachment3D::on_skeleton_update()
					}
				} else {
					set_transform(sk->get_bone_global_pose(bone_idx));
				}
			} else {
				if (!_override_dirty) {
					_transform_changed();
					_override_dirty = true;
				}
			}
		}
	}
	updating = false;
}

#ifdef TOOLS_ENABLED
void BoneAttachment3D::notify_skeleton_bones_renamed(Node *p_base_scene, Skeleton3D *p_skeleton, Dictionary p_rename_map) {
	const Skeleton3D *parent = nullptr;
	if (use_external_skeleton) {
		if (external_skeleton_node_cache.is_valid()) {
			parent = ObjectDB::get_instance<Skeleton3D>(external_skeleton_node_cache);
		}
	} else {
		parent = Object::cast_to<Skeleton3D>(get_parent());
	}
	if (parent && parent == p_skeleton) {
		StringName bn = p_rename_map[bone_name];
		if (bn) {
			set_bone_name(bn);
		}
	}
}

void BoneAttachment3D::notify_rebind_required() {
	// Ensures bindings are properly updated after a scene reload.
	_check_unbind();
	if (use_external_skeleton) {
		_update_external_skeleton_cache();
	}
	bone_idx = -1;
	_check_bind();
}
#endif // TOOLS_ENABLED

BoneAttachment3D::BoneAttachment3D() {
	set_physics_interpolation_mode(PHYSICS_INTERPOLATION_MODE_OFF);
}

BoneAttachment3D::~BoneAttachment3D() {
	_check_unbind();
}

void BoneAttachment3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("get_skeleton"), &BoneAttachment3D::get_skeleton);

	ClassDB::bind_method(D_METHOD("set_bone_name", "bone_name"), &BoneAttachment3D::set_bone_name);
	ClassDB::bind_method(D_METHOD("get_bone_name"), &BoneAttachment3D::get_bone_name);

	ClassDB::bind_method(D_METHOD("set_bone_idx", "bone_idx"), &BoneAttachment3D::set_bone_idx);
	ClassDB::bind_method(D_METHOD("get_bone_idx"), &BoneAttachment3D::get_bone_idx);

	ClassDB::bind_method(D_METHOD("on_skeleton_update"), &BoneAttachment3D::on_skeleton_update);

	ClassDB::bind_method(D_METHOD("set_override_pose", "override_pose"), &BoneAttachment3D::set_override_pose);
	ClassDB::bind_method(D_METHOD("get_override_pose"), &BoneAttachment3D::get_override_pose);

	ClassDB::bind_method(D_METHOD("set_use_external_skeleton", "use_external_skeleton"), &BoneAttachment3D::set_use_external_skeleton);
	ClassDB::bind_method(D_METHOD("get_use_external_skeleton"), &BoneAttachment3D::get_use_external_skeleton);
	ClassDB::bind_method(D_METHOD("set_external_skeleton", "external_skeleton"), &BoneAttachment3D::set_external_skeleton);
	ClassDB::bind_method(D_METHOD("get_external_skeleton"), &BoneAttachment3D::get_external_skeleton);

	ADD_PROPERTY(PropertyInfo(Variant::STRING_NAME, "bone_name"), "set_bone_name", "get_bone_name");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "bone_idx"), "set_bone_idx", "get_bone_idx");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "override_pose"), "set_override_pose", "get_override_pose");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "use_external_skeleton"), "set_use_external_skeleton", "get_use_external_skeleton");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "external_skeleton", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "Skeleton3D"), "set_external_skeleton", "get_external_skeleton");
}
