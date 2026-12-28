/**************************************************************************/
/*  bone_attachment_3d.h                                                  */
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

#pragma once

#include "scene/3d/skeleton_3d.h"

class BoneAttachment3D : public Node3D {
	GDCLASS(BoneAttachment3D, Node3D);

	bool bound = false;
	Skeleton3D *bound_skeleton = nullptr;
	String bone_name;
	int bone_idx = -1;

	bool override_pose = false;
	bool _override_dirty = false;
	bool overriding = false;

	bool use_external_skeleton = false;
	NodePath external_skeleton_node;
	ObjectID external_skeleton_node_cache;
	bool gdr_gpu_owned = false; ///< True while Skeleton3D's GPU attachment path owns every prop in this subtree.

	void _check_bind();
	void _check_unbind();

	bool updating = false;
	void _transform_changed();
	void _update_external_skeleton_cache();
	struct GdrFastCpuNode {
		Node3D *node = nullptr; ///< Valid while tree_exiting invalidation is connected.
		int32_t parent_index = -1;
		Transform3D composed_local; ///< Static validated transform from attachment to this node.
		uint32_t local_serial = 0; ///< Local transform mutation serial at plan build.
		uint8_t kind = 0; ///< 0 = exact Node3D wrapper, 1 = exact MeshInstance3D visual.
	};
	Vector<GdrFastCpuNode> gdr_fast_cpu_nodes;
	bool gdr_fast_cpu_plan_valid = false;
	bool _gdr_try_fast_cpu_update(const Transform3D &p_bone_pose);
	bool _gdr_is_fast_cpu_node3d(const Node3D *p_node) const;
	bool _gdr_build_fast_cpu_plan();
	bool _gdr_build_fast_cpu_plan_children(Node *p_parent, int32_t p_parent_index);
	void _gdr_invalidate_fast_cpu_plan();

protected:
	void _validate_property(PropertyInfo &p_property) const;
	void _notification(int p_what);

	static void _bind_methods();
#ifndef DISABLE_DEPRECATED
	virtual void _on_bone_pose_update_bind_compat_90575(int p_bone_index);
	static void _bind_compatibility_methods();
#endif

public:
#ifdef TOOLS_ENABLED
	virtual void notify_skeleton_bones_renamed(Node *p_base_scene, Skeleton3D *p_skeleton, Dictionary p_rename_map);
#endif // TOOLS_ENABLED

	virtual PackedStringArray get_configuration_warnings() const override;

	/**
	 * Marks whether this attachment's visual props are fully GPU-driven.
	 *
	 * Purpose: Lets `on_skeleton_update()` skip CPU transform updates for an
	 * attachment whose entire prop subtree is owned by GDR's GPU attachment
	 * path, while mixed attachments stay on the CPU update path for any
	 * CPU-only prop leaves (for example alpha-blended props retained for exact
	 * depth sorting).
	 * Parameters: p_owned - true only while the bound skeleton has this
	 * attachment fully registered and no CPU-required descendant prop.
	 * Returns: Nothing.
	 * Side effects: Writes the cached per-attachment ownership flag.
	 * Thread safety: Main thread only.
	 * Performance: One byte store on transition only.
	 * Limitations: The flag is meaningful only while bound to a skeleton that
	 * set it; unbind clears it so a future binding starts on the exact CPU path.
	 */
	void gdr_set_gpu_owned(bool p_owned) { gdr_gpu_owned = p_owned; }

	/**
	 * Returns whether CPU skeleton updates should skip this attachment.
	 *
	 * Purpose: Cheap per-attachment guard used by `on_skeleton_update()` and
	 * Skeleton3D's attachment update loop instead of dereferencing the bound
	 * skeleton's global ownership state.
	 * Parameters: None.
	 * Returns: true when the attachment's full prop subtree is GPU-owned.
	 * Side effects: None.
	 * Thread safety: Main thread only.
	 * Performance: Inline bool load.
	 * Limitations: False for mixed attachments that still contain a CPU-only
	 * prop leaf; those attachments are updated on CPU so the leaf's transform
	 * chain remains exact.
	 */
	bool gdr_is_gpu_owned() const { return gdr_gpu_owned; }

	Skeleton3D *get_skeleton();

	void set_bone_name(const String &p_name);
	String get_bone_name() const;

	void set_bone_idx(const int &p_idx);
	int get_bone_idx() const;

	void set_override_pose(bool p_override_pose);
	bool get_override_pose() const;

	void set_use_external_skeleton(bool p_use_external_skeleton);
	bool get_use_external_skeleton() const;
	void set_external_skeleton(NodePath p_external_skeleton);
	NodePath get_external_skeleton() const;

	virtual void on_skeleton_update();
	/**
	 * Flushes queued fast-path BoneAttachment visual transform uploads.
	 *
	 * Purpose: Submits all transforms collected by the GPU-active attachment
	 * CPU-chain fast path in one RenderingServer bulk call. Called by SceneTree
	 * before the normal transform-notification list is flushed so later generic
	 * transform edits in the same frame still win.
	 * Parameters: None.
	 * Returns: Nothing.
	 * Side effects: Calls instance_set_transforms_bulk when the batch is
	 * non-empty and clears the active collection buffer.
	 * Thread safety: Main thread only.
	 * Performance: O(batch size) packed floats; one RenderingServer command.
	 * Limitations: Only includes visual instances that matched the fast path
	 * notification guards when queued.
	 */
	static void flush_fast_cpu_transform_batch();
	/// Clears the cached skeleton binding when the bound Skeleton3D is
	/// destroyed (notified directly by Skeleton3D before it frees its list).
	void _on_skeleton_destroyed(Skeleton3D *p_skeleton);

#ifdef TOOLS_ENABLED
	virtual void notify_rebind_required();
#endif

	BoneAttachment3D();
	~BoneAttachment3D();
};
