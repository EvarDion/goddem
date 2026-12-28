/**************************************************************************/
/*  mesh_storage.h                                                        */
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

#include "core/math/color.h"
#include "core/math/transform_2d.h"
#include "core/templates/local_vector.h"
#include "servers/rendering/rendering_server_enums.h"
#include "servers/rendering/rendering_server_types.h"
#include "servers/rendering/storage/utilities.h"

class RendererMeshStorage {
public:
	virtual ~RendererMeshStorage() {}

	/* MESH API */

	virtual RID mesh_allocate() = 0;
	virtual void mesh_initialize(RID p_rid) = 0;
	virtual void mesh_free(RID p_rid) = 0;

	virtual void mesh_set_blend_shape_count(RID p_mesh, int p_blend_shape_count) = 0;

	/// Returns stride
	virtual void mesh_add_surface(RID p_mesh, const RenderingServerTypes::SurfaceData &p_surface) = 0;

	virtual int mesh_get_blend_shape_count(RID p_mesh) const = 0;

	virtual void mesh_set_blend_shape_mode(RID p_mesh, RSE::BlendShapeMode p_mode) = 0;
	virtual RSE::BlendShapeMode mesh_get_blend_shape_mode(RID p_mesh) const = 0;

	virtual void mesh_surface_update_vertex_region(RID p_mesh, int p_surface, int p_offset, const Vector<uint8_t> &p_data) = 0;
	virtual void mesh_surface_update_attribute_region(RID p_mesh, int p_surface, int p_offset, const Vector<uint8_t> &p_data) = 0;
	virtual void mesh_surface_update_skin_region(RID p_mesh, int p_surface, int p_offset, const Vector<uint8_t> &p_data) = 0;
	virtual void mesh_surface_update_index_region(RID p_mesh, int p_surface, int p_offset, const Vector<uint8_t> &p_data) = 0;

	virtual void mesh_surface_set_material(RID p_mesh, int p_surface, RID p_material) = 0;
	virtual RID mesh_surface_get_material(RID p_mesh, int p_surface) const = 0;

	virtual RenderingServerTypes::SurfaceData mesh_get_surface(RID p_mesh, int p_surface) const = 0;

	virtual RID mesh_surface_get_vertex_buffer_rd_rid(RID p_mesh, int p_surface) const = 0;
	virtual RID mesh_surface_get_attribute_buffer_rd_rid(RID p_mesh, int p_surface) const = 0;
	virtual RID mesh_surface_get_skin_buffer_rd_rid(RID p_mesh, int p_surface) const = 0;
	virtual RID mesh_surface_get_index_buffer_rd_rid(RID p_mesh, int p_surface) const = 0;

	virtual int mesh_get_surface_count(RID p_mesh) const = 0;

	virtual void mesh_set_custom_aabb(RID p_mesh, const AABB &p_aabb) = 0;
	virtual AABB mesh_get_custom_aabb(RID p_mesh) const = 0;
	virtual AABB mesh_get_aabb(RID p_mesh, RID p_skeleton = RID()) = 0;

	// Batch form used by RendererSceneCull::update_dirty_instances() when the
	// parallel-execution gate is enabled. Default implementation is the exact
	// serial fallback; the RD backend overrides it with a worker-parallel path.
	struct MeshAABBBatchRequest {
		RID mesh; // Mesh RID to evaluate.
		RID skeleton; // Optional skeleton RID (invalid for static meshes).
		bool has_custom_aabb = false; // True to return custom_aabb without querying the mesh.
		AABB custom_aabb; // Caller-supplied custom bounds.
	};
	/// Returns whether this backend implements a parallel mesh_get_aabb_batch().
	virtual bool mesh_get_aabb_batch_parallel_supported() const { return false; }
	/// Evaluates p_count AABB requests, writing r_results[i] at the same index.
	/// Default implementation runs the serial mesh_get_aabb() per request.
	virtual void mesh_get_aabb_batch(const MeshAABBBatchRequest *p_requests, AABB *r_results, int p_count);

	virtual void mesh_set_path(RID p_mesh, const String &p_path) = 0;
	virtual String mesh_get_path(RID p_mesh) const = 0;

	virtual void mesh_set_shadow_mesh(RID p_mesh, RID p_shadow_mesh) = 0;

	virtual void mesh_surface_remove(RID p_mesh, int p_surface) = 0;
	virtual void mesh_clear(RID p_mesh) = 0;

	virtual void mesh_debug_usage(List<RenderingServerTypes::MeshInfo> *r_info) = 0;

	virtual bool mesh_needs_instance(RID p_mesh, bool p_has_skeleton) = 0;

	/* MESH INSTANCE */

	virtual RID mesh_instance_create(RID p_base) = 0;
	virtual void mesh_instance_free(RID p_rid) = 0;
	virtual void mesh_instance_set_skeleton(RID p_mesh_instance, RID p_skeleton) = 0;
	virtual void mesh_instance_set_blend_shape_weight(RID p_mesh_instance, int p_shape, float p_weight) = 0;
	virtual void mesh_instance_check_for_update(RID p_mesh_instance) = 0;
	virtual void mesh_instance_set_canvas_item_transform(RID p_mesh_instance, const Transform2D &p_transform) = 0;
	virtual void update_mesh_instances() = 0;

	/* MULTIMESH API */
	struct MultiMeshInterpolator {
		RSE::MultimeshTransformFormat _transform_format = RSE::MULTIMESH_TRANSFORM_3D;
		bool _use_colors = false;
		bool _use_custom_data = false;

		// The stride of the buffer in floats.
		int _stride = 0;

		// Vertex format sizes in floats.
		int _vf_size_xform = 0;
		int _vf_size_color = 0;
		int _vf_size_data = 0;

		// Set by allocate, can be used to prevent indexing out of range.
		int _num_instances = 0;

		// Quality determines whether to use lerp or slerp etc.
		int quality = 0;
		bool interpolated = false;
		bool on_interpolate_update_list = false;
		bool on_transform_update_list = false;

		Vector<float> _data_prev;
		Vector<float> _data_curr;
		Vector<float> _data_interpolated;
	};

	virtual RID multimesh_allocate();
	virtual void multimesh_initialize(RID p_rid);
	virtual void multimesh_free(RID p_rid);

	virtual void multimesh_allocate_data(RID p_multimesh, int p_instances, RSE::MultimeshTransformFormat p_transform_format, bool p_use_colors = false, bool p_use_custom_data = false, bool p_use_indirect = false);

	virtual int multimesh_get_instance_count(RID p_multimesh) const;

	virtual void multimesh_set_mesh(RID p_multimesh, RID p_mesh);
	virtual void multimesh_instance_set_transform(RID p_multimesh, int p_index, const Transform3D &p_transform);
	virtual void multimesh_instance_set_transform_2d(RID p_multimesh, int p_index, const Transform2D &p_transform);
	virtual void multimesh_instance_set_color(RID p_multimesh, int p_index, const Color &p_color);
	virtual void multimesh_instance_set_custom_data(RID p_multimesh, int p_index, const Color &p_color);

	virtual void multimesh_set_custom_aabb(RID p_multimesh, const AABB &p_aabb);
	virtual AABB multimesh_get_custom_aabb(RID p_multimesh) const;

	virtual RID multimesh_get_mesh(RID p_multimesh) const;

	virtual Transform3D multimesh_instance_get_transform(RID p_multimesh, int p_index) const;
	virtual Transform2D multimesh_instance_get_transform_2d(RID p_multimesh, int p_index) const;
	virtual Color multimesh_instance_get_color(RID p_multimesh, int p_index) const;
	virtual Color multimesh_instance_get_custom_data(RID p_multimesh, int p_index) const;

	virtual void multimesh_set_buffer(RID p_multimesh, const Vector<float> &p_buffer);
	virtual RID multimesh_get_command_buffer_rd_rid(RID p_multimesh) const;
	virtual RID multimesh_get_buffer_rd_rid(RID p_multimesh) const;
	virtual Vector<float> multimesh_get_buffer(RID p_multimesh) const;

	virtual void multimesh_set_buffer_interpolated(RID p_multimesh, const Vector<float> &p_buffer, const Vector<float> &p_buffer_prev);
	virtual void multimesh_set_physics_interpolated(RID p_multimesh, bool p_interpolated);
	virtual void multimesh_set_physics_interpolation_quality(RID p_multimesh, RSE::MultimeshPhysicsInterpolationQuality p_quality);
	virtual void multimesh_instance_reset_physics_interpolation(RID p_multimesh, int p_index);
	virtual void multimesh_instances_reset_physics_interpolation(RID p_multimesh);

	virtual void multimesh_set_visible_instances(RID p_multimesh, int p_visible);
	virtual int multimesh_get_visible_instances(RID p_multimesh) const;

	virtual AABB multimesh_get_aabb(RID p_multimesh);

	virtual RID _multimesh_allocate() = 0;
	virtual void _multimesh_initialize(RID p_rid) = 0;
	virtual void _multimesh_free(RID p_rid) = 0;

	virtual void _multimesh_allocate_data(RID p_multimesh, int p_instances, RSE::MultimeshTransformFormat p_transform_format, bool p_use_colors = false, bool p_use_custom_data = false, bool p_use_indirect = false) = 0;

	virtual int _multimesh_get_instance_count(RID p_multimesh) const = 0;

	virtual void _multimesh_set_mesh(RID p_multimesh, RID p_mesh) = 0;
	virtual void _multimesh_instance_set_transform(RID p_multimesh, int p_index, const Transform3D &p_transform) = 0;
	virtual void _multimesh_instance_set_transform_2d(RID p_multimesh, int p_index, const Transform2D &p_transform) = 0;
	virtual void _multimesh_instance_set_color(RID p_multimesh, int p_index, const Color &p_color) = 0;
	virtual void _multimesh_instance_set_custom_data(RID p_multimesh, int p_index, const Color &p_color) = 0;

	virtual void _multimesh_set_custom_aabb(RID p_multimesh, const AABB &p_aabb) = 0;
	virtual AABB _multimesh_get_custom_aabb(RID p_multimesh) const = 0;

	virtual RID _multimesh_get_mesh(RID p_multimesh) const = 0;

	virtual Transform3D _multimesh_instance_get_transform(RID p_multimesh, int p_index) const = 0;
	virtual Transform2D _multimesh_instance_get_transform_2d(RID p_multimesh, int p_index) const = 0;
	virtual Color _multimesh_instance_get_color(RID p_multimesh, int p_index) const = 0;
	virtual Color _multimesh_instance_get_custom_data(RID p_multimesh, int p_index) const = 0;

	virtual void _multimesh_set_buffer(RID p_multimesh, const Vector<float> &p_buffer) = 0;
	virtual RID _multimesh_get_command_buffer_rd_rid(RID p_multimesh) const = 0;
	virtual RID _multimesh_get_buffer_rd_rid(RID p_multimesh) const = 0;
	virtual Vector<float> _multimesh_get_buffer(RID p_multimesh) const = 0;

	virtual void _multimesh_set_visible_instances(RID p_multimesh, int p_visible) = 0;
	virtual int _multimesh_get_visible_instances(RID p_multimesh) const = 0;

	virtual AABB _multimesh_get_aabb(RID p_multimesh) = 0;

	// Multimesh is responsible for allocating / destroying a MultiMeshInterpolator object.
	// This allows shared functionality for interpolation across backends.
	virtual MultiMeshInterpolator *_multimesh_get_interpolator(RID p_multimesh) const = 0;

private:
	void _multimesh_add_to_interpolation_lists(RID p_multimesh, MultiMeshInterpolator &r_mmi);

public:
	/* SKELETON API */

	virtual RID skeleton_allocate() = 0;
	virtual void skeleton_initialize(RID p_rid) = 0;
	virtual void skeleton_free(RID p_rid) = 0;

	virtual void skeleton_allocate_data(RID p_skeleton, int p_bones, bool p_2d_skeleton = false) = 0;
	virtual int skeleton_get_bone_count(RID p_skeleton) const = 0;
	virtual void skeleton_bone_set_transform(RID p_skeleton, int p_bone, const Transform3D &p_transform) = 0;
	/// Bulk bone transform update; default forwards one by one so backends can
	/// override with a batched upload without changing callers.
	virtual void skeleton_bone_set_transforms(RID p_skeleton, const Vector<Transform3D> &p_transforms) {
		for (int i = 0; i < p_transforms.size(); i++) {
			skeleton_bone_set_transform(p_skeleton, i, p_transforms[i]);
		}
	}
	virtual Transform3D skeleton_bone_get_transform(RID p_skeleton, int p_bone) const = 0;
	virtual void skeleton_bone_set_transform_2d(RID p_skeleton, int p_bone, const Transform2D &p_transform) = 0;
	virtual Transform2D skeleton_bone_get_transform_2d(RID p_skeleton, int p_bone) const = 0;
	virtual void skeleton_set_base_transform_2d(RID p_skeleton, const Transform2D &p_base_transform) = 0;

	virtual void skeleton_update_dependency(RID p_base, DependencyTracker *p_instance) = 0;

	/**
	 * Marks a skeleton as GPU-animated for the dirty-skeleton pass.
	 * Purpose: Base hook for RenderingServer/RendererSceneCull; dummy and GLES3
	 * storages leave it as a no-op.
	 * Parameters: p_skeleton - renderer skeleton RID.
	 * Returns: Nothing.
	 * Side effects: Backend-specific; RD storage marks the atlas slot GPU-owned.
	 * Thread safety: Render-thread only.
	 * Performance: O(1).
	 * Limitations: Only implemented by the RD mesh storage.
	 */
	virtual void skeleton_mark_gpu_animated(RID p_skeleton) {}

	/**
	 * Returns whether a skeleton's atlas slot is GPU-animated.
	 * Purpose: Base query for dirty-instance GPU AABB skipping.
	 * Parameters: p_skeleton - renderer skeleton RID.
	 * Returns: true when GPU animation owns the skeleton (RD storage only).
	 * Side effects: None.
	 * Thread safety: Render-thread only.
	 * Performance: O(1).
	 * Limitations: Returns false for backends without GPU animation.
	 */
	virtual bool skeleton_is_gpu_animated(RID p_skeleton) const { return false; }

	/**
	 * Allocates an animation clip RID.
	 * Purpose: Base hook for RenderingServerDefault RID creation split.
	 * Parameters: None.
	 * Returns: Invalid RID on backends without GPU animation.
	 * Side effects: None.
	 * Thread safety: Caller thread.
	 * Performance: O(1).
	 * Limitations: RD storage only.
	 */
	virtual RID bonevat_asset_allocate() { return RID(); }
	virtual void bonevat_asset_initialize(RID p_rid) {}
	virtual void bonevat_asset_update(RID p_asset, int p_width, int p_height, const Vector<float> &p_texels, const Vector<int> &p_clip_row_offsets, const Vector<int> &p_clip_frame_counts, const Vector<float> &p_clip_sample_rates, const Vector<int> &p_clip_looping) {}
	virtual void bonevat_animation_instance_setup(RID p_instance, RID p_asset, int p_clip_index, int p_bone_count, const Vector<int> &p_parents, const Vector<float> &p_rest_pose, RID p_skeleton, const Vector<float> &p_bind_pose) {}
	virtual RID gdr_animation_clip_allocate() { return RID(); }

	/**
	 * Initializes an animation clip RID.
	 * Purpose: Base hook for RenderingServerDefault RID creation split.
	 * Parameters: p_rid - clip RID.
	 * Returns: Nothing.
	 * Side effects: Backend-specific.
	 * Thread safety: Render-thread only.
	 * Performance: O(1).
	 * Limitations: RD storage only.
	 */
	virtual void gdr_animation_clip_initialize(RID p_rid) {}

	/**
	 * Updates an animation clip's GPU data.
	 * Purpose: Base hook for GPU animation clip uploads.
	 * Parameters: p_clip - clip RID; p_track_count - track count; p_headers -
	 * packed track headers; p_keys - packed key data.
	 * Returns: Nothing.
	 * Side effects: Backend-specific.
	 * Thread safety: Render-thread only.
	 * Performance: Backend-specific.
	 * Limitations: RD storage only.
	 */
	virtual void gdr_animation_clip_update(RID p_clip, int p_track_count, const Vector<int> &p_headers, const Vector<float> &p_keys) {}

	/**
	 * Allocates a GPU animation instance RID.
	 * Purpose: Base hook for RenderingServerDefault RID creation split.
	 * Parameters: None.
	 * Returns: Invalid RID on backends without GPU animation.
	 * Side effects: None.
	 * Thread safety: Caller thread.
	 * Performance: O(1).
	 * Limitations: RD storage only.
	 */
	virtual RID gdr_animation_instance_allocate() { return RID(); }

	/**
	 * Initializes a GPU animation instance RID.
	 * Purpose: Base hook for RenderingServerDefault RID creation split.
	 * Parameters: p_rid - instance RID.
	 * Returns: Nothing.
	 * Side effects: Backend-specific.
	 * Thread safety: Render-thread only.
	 * Performance: O(1).
	 * Limitations: RD storage only.
	 */
	virtual void gdr_animation_instance_initialize(RID p_rid) {}

	/**
	 * Sets up a skeleton GPU animation instance.
	 * Purpose: Base hook for per-skeleton animation setup uploads.
	 * Parameters: See RendererRD::MeshStorage::gdr_animation_instance_setup().
	 * Returns: Nothing.
	 * Side effects: Backend-specific.
	 * Thread safety: Render-thread only.
	 * Performance: Backend-specific.
	 * Limitations: RD storage only.
	 */
	virtual void gdr_animation_instance_setup(RID p_instance, RID p_clip, int p_bone_count, const Vector<int> &p_parents, const Vector<int> &p_track_ids, const Vector<float> &p_init_pose, RID p_skeleton, const Vector<float> &p_bind_pose) {}

	/**
	 * Evaluates a batch of GPU-animated skeletons.
	 * Purpose: Base hook for per-frame GPU animation dispatch.
	 * Parameters: p_instances - animation instance RIDs; p_times - clip times.
	 * Returns: Nothing.
	 * Side effects: Backend-specific.
	 * Thread safety: Render-thread only.
	 * Performance: Backend-specific.
	 * Limitations: RD storage only.
	 */
	virtual void gdr_animation_evaluate_batch(const Vector<RID> &p_instances, const Vector<float> &p_times) {}

	/**
	 * Stores the attachment bone mask for a GPU animation instance.
	 * Purpose: Lets the renderer update only BoneAttachment-driven bones every
	 * frame from the VAT asset without evaluating the full skeleton.
	 * Parameters: p_instance - animation instance RID; p_bone_mask - bit mask
	 * of attachment bone indices (bits 0..63).
	 * Returns: Nothing.
	 * Side effects: Backend-specific; clears the mask when zero.
	 * Thread safety: Render-thread only.
	 * Performance: O(1).
	 * Limitations: Supports skeletons up to 64 bones.
	 */
	virtual void gdr_animation_instance_set_attachment_mask(RID p_instance, uint64_t p_bone_mask) {}

	/**
	 * Updates VAT attachment bones for all supplied animation instances.
	 * Purpose: Recomputes prop attachment transforms every frame from the
	 * current VAT playback time so props stay in sync with batched VAT avatars
	 * even when skeleton animation LOD skips full skeleton evaluation.
	 * Parameters: p_instances - VAT animation instance RIDs; p_times - current
	 * clip times in seconds.
	 * Returns: Nothing.
	 * Side effects: Backend-specific; writes the skeleton global-pose mirror
	 * entries for masked attachment bones.
	 * Thread safety: Render-thread only.
	 * Performance: Backend-specific.
	 * Limitations: RD storage only; only VAT instances with a non-zero mask are
	 * updated.
	 */
	virtual void gdr_animation_update_vat_attachments(const Vector<RID> &p_instances, const Vector<float> &p_times) {}

	/* INTERPOLATION */

	struct InterpolationData {
		void notify_free_multimesh(RID p_rid);
		LocalVector<RID> multimesh_interpolate_update_list;
		LocalVector<RID> multimesh_transform_update_lists[2];
		LocalVector<RID> *multimesh_transform_update_list_curr = &multimesh_transform_update_lists[0];
		LocalVector<RID> *multimesh_transform_update_list_prev = &multimesh_transform_update_lists[1];
	} _interpolation_data;

	void update_interpolation_tick(bool p_process = true);
	void update_interpolation_frame(bool p_process = true);
};
